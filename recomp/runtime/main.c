// Loads the user's program image, connects its imports and starts the translated entry point.
#include "game.h"
#include "clock.h"
#include "host.h"
#include <ctype.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
int host_path(const char *g, char *out, size_t cap);
u8 *G; __thread Cpu *cpu; const char *game_dir; char program_path[256], command_line[512]; u32 image_size;
enum { IMPORT = 0x7f000000, PAGES0 = 0x10000000, PAGES1 = 0x7e000000, HOT = 8192 };
static u8 pages[0x1000];              // module number plus one for every 64 KB below PAGES0
const Module *owner(u32 a) { u32 k = a < PAGES0 ? pages[a >> 16] : 0; return k && a - modules[k - 1]->base < modules[k - 1]->size ? modules[k - 1] : 0; }
static const Host *bound[8192]; static unsigned bound_len; static int trace;

// ---- guest memory: page ranges, with a small-block heap carved out of them
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct { u32 at, size; } Range;
static Range *ranges; static unsigned range_len, range_cap;           // in use, sorted by address
static u32 pages_locked(u32 size) {
  u32 at = PAGES0; unsigned i = 0;
  for (; i < range_len; i++) { if (ranges[i].at - at >= size) break; at = ranges[i].at + ranges[i].size; }
  if (at > PAGES1 || PAGES1 - at < size) return 0;
  if (range_len == range_cap) ranges = realloc(ranges, sizeof *ranges * (range_cap = range_cap * 2 + 64));
  memmove(ranges + i + 1, ranges + i, sizeof *ranges * (range_len++ - i)); ranges[i] = (Range){at, size}; return at;
}
u32 guest_pages(u32 size) { if (!size || size > PAGES1 - PAGES0) return 0; pthread_mutex_lock(&lock); u32 p = pages_locked((size + 0xffff) & ~0xffffu); pthread_mutex_unlock(&lock); return p; }
int guest_range(u32 a, u32 *at, u32 *size) { int r = 0; pthread_mutex_lock(&lock); for (unsigned i = 0; i < range_len; i++) if (a - ranges[i].at < ranges[i].size) { *at = ranges[i].at; *size = ranges[i].size; r = 1; break; } pthread_mutex_unlock(&lock); return r; }
int guest_unpages(u32 a) { int r = 0; pthread_mutex_lock(&lock); for (unsigned i = 0; i < range_len; i++) if (ranges[i].at == a) {
    mmap(G + a, ranges[i].size, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);   // reads as zero when reused
    memmove(ranges + i, ranges + i + 1, sizeof *ranges * (--range_len - i)); r = 1; break; } pthread_mutex_unlock(&lock); return r; }
static u32 chunk, chunk_end, freelist[20];
static u32 given[20]; static void where(Cpu *c);
static void no_room(u32 size) {          // told once: what fills the memory, and who asked last
  static int told; if (told++) return; fprintf(stderr, "[memory] no room for %u bytes; blocks by size:", size); for (int k = 5; k < 20; k++) fprintf(stderr, " %u:%u", 1u << k, given[k]);
  u32 big = 0; u64 sum = 0; for (unsigned i = 0; i < range_len; i++) { sum += ranges[i].size; if (ranges[i].size > ranges[big].size) big = i; }
  fprintf(stderr, "\n[memory] %u ranges, %llu MB, largest %u KB\n", range_len, sum >> 20, range_len ? ranges[big].size >> 10 : 0);
  for (unsigned i = 0, n = 0; i < range_len && n < 24; i += range_len / 24 + 1, n++) fprintf(stderr, " %08x+%x", ranges[i].at, ranges[i].size); fputc('\n', stderr); if (cpu) where(cpu);
}
enum { MAGIC = 0xa110ca7e };
// Blocks up to 512 KB come from power-of-two classes; larger ones get their own page range (class 0).
u32 guest_alloc(u32 size, u32 align) {
  if (align < 16) align = 16;
  u64 need = (u64)size + 16 + (align > 16 ? align : 0); u32 b, k = 5; while (k < 20 && (1ull << k) < need) k++;
  if (k == 20) { if (need > 0x7f000000 || !(b = guest_pages((u32)need))) { no_room(size); return 0; } k = 0; }
  else {
    pthread_mutex_lock(&lock); b = freelist[k];
    if (b) freelist[k] = *(u32 *)PTR(b);
    else { if (chunk_end - chunk < 1u << k) { chunk = pages_locked(4 << 20); chunk_end = chunk ? chunk + (4 << 20) : 0; } b = chunk; if (b) { chunk += 1u << k; given[k]++; } }
    pthread_mutex_unlock(&lock); if (!b) { no_room(size); return 0; }
  }
  u32 p = (b + 16 + align - 1) & ~(align - 1), *h = PTR(p - 16); h[0] = b; h[1] = k; h[2] = size; h[3] = MAGIC; return p;
}
void guest_free(u32 p) { if (!p) return; u32 *h = PTR(p - 16); if (h[3] != MAGIC) die(cpu, "free of bad pointer %08x", p); h[3] = 0; u32 b = h[0], k = h[1];
  if (!k) { guest_unpages(b); return; } pthread_mutex_lock(&lock); *(u32 *)PTR(b) = freelist[k]; freelist[k] = b; pthread_mutex_unlock(&lock); }
u32 guest_size(u32 p) { return ((u32 *)PTR(p - 16))[2]; }
u32 guest_str(const char *s) { u32 p = guest_alloc(strlen(s) + 1, 0); strcpy(STR(p), s); return p; }

// ---- calls
static void where(Cpu *c) {
  fprintf(stderr, "eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x\nreturn addresses:", c->r[0], c->r[1], c->r[2], c->r[3], c->r[4], c->r[5], c->r[6], c->r[7]);
  int n = 0; for (u32 a = c->r[4]; n < 14 && a < c->r[4] + 0x2000; a += 4) { u32 v = R32(c, a); if (owner(v) && (G[v - 5] == 0xe8 || G[v - 2] == 0xff || G[v - 3] == 0xff || G[v - 6] == 0xff)) { fprintf(stderr, " %08x", v); n++; } }
  fputc('\n', stderr);
}
// The last calls into the host, kept in memory because writing every call out slows the program many times over.
static struct { const char *name; u32 a[3], from, fs; } ring[256]; static u32 ring_at;
static void last_calls(int n) { for (u32 e = ring_at, i = e > (u32)n ? e - n : 0; i < e; i++) { typeof(ring[0]) *r = &ring[i & 255]; fprintf(stderr, "  [%x] %s(%x, %x, %x) from %08x\n", r->fs, r->name, r->a[0], r->a[1], r->a[2], r->from); } }
static void timeout_(int s) { fprintf(stderr, "\nTIME LIMIT\n"); last_calls(40); _exit(14); }
void die(Cpu *c, const char *fmt, ...) { va_list v; va_start(v, fmt); fflush(stdout); fprintf(stderr, "\nSTOP: "); vfprintf(stderr, fmt, v); fputc('\n', stderr); if (c) where(c); last_calls(12); _exit(3); }
void unsupported(Cpu *c, u32 a) { die(c, "untranslated code at %08x", a); }
const char *host_name(u32 a) { return a >= IMPORT && a < IMPORT + 4 * bound_len ? bound[(a - IMPORT) / 4]->name : ""; }
void dispatch(Cpu *c, u32 t) {
  if (t >= IMPORT && t < IMPORT + 4 * bound_len) {
    const Host *h = bound[(t - IMPORT) / 4];
    if (!h->fn) die(c, "Windows function not implemented yet: %s", h->name);
    if (trace) { typeof(ring[0]) *r = &ring[__atomic_fetch_add(&ring_at, 1, __ATOMIC_RELAXED) & 255]; r->name = h->name; r->a[0] = A(0); r->a[1] = A(1); r->a[2] = A(2); r->from = R32(c, c->r[4]); r->fs = c->fs; }
    u32 v = h->fn(c); c->r[0] = v; c->r[4] += 4 + h->pop; return;
  }
  // Most calls between libraries go to a few thousand functions, so each thread remembers where those are.
  struct Hot *h = &c->hot[(t ^ t >> 12) & (HOT - 1)]; if (h->at == t) { h->fn(c); return; }
  const Module *m = owner(t); void (*f)(Cpu *) = m ? find(m, t) : 0; if (!f) die(c, "jump to unknown address %08x (%s)", t, m ? m->name : "no module");
  h->at = t; h->fn = f; f(c);
}
u32 call_guest(Cpu *c, u32 fn, int n, const u32 *args) { u32 sp = c->r[4]; while (n) push(c, args[--n]); push(c, 0xdeadbeef); dispatch(c, fn); c->r[4] = sp; return c->r[0]; }
u32 guest_fn(const Host *h);
static const Host *const tables[] = {dow_imports, steam_imports, crt_imports, win_imports, sys_imports, misc_imports, user_imports, d3d_imports, lib_imports, gdi_imports, more_imports, sound_imports}; enum { TABLES = sizeof tables / sizeof *tables };
u32 module_symbol(const Module *m, const char *name) { for (const Symbol *x = m->exports; x->name; x++) if (!strcmp(x->name, name)) return x->at; return 0; }
static u8 absent[64];                 // libraries of a mod that is not in this game folder: Dawn of War works without Winter Assault's
const Module *module_named(const char *path) {
  const char *n = path; for (const char *p = path; *p; p++) if (*p == '\\' || *p == '/') n = p + 1;
  size_t len = strlen(n); if (len > 4 && (!strcasecmp(n + len - 4, ".dll") || !strcasecmp(n + len - 4, ".exe"))) len -= 4;
  for (unsigned k = 0; k < module_len; k++) if (!absent[k] && !strncasecmp(modules[k]->name, n, len) && modules[k]->name[len] == '.') return modules[k]; return 0;
}
// The C runtime is the game's own copy, translated like the rest. These are replaced: exceptions and long jumps work on host
// frames, and memory blocks and copies are faster in host code. All allocators end in the same heap, so they can be mixed.
static int runtime_override(const char *n) {
  static const char *const names[] = {"_CxxThrowException", "longjmp", "malloc", "free", "calloc", "realloc", "memset", "memcpy", "memmove", "_except_handler3", "_except_handler4_common", 0};
  for (int k = 0; names[k]; k++) if (!strcmp(names[k], n)) return 1; return 0;
}
static u32 bind_name(const char *full) {
  static struct { const char *name; u32 at; } *seen; static unsigned seen_len, cap;
  const char *name = strchr(full, '!') + 1; char dll[64]; snprintf(dll, sizeof dll, "%.*s", (int)(name - 1 - full), full);
  const Module *m = module_named(dll); int crt = !strncasecmp(dll, "msvcr", 5);
  if (m && !(crt && runtime_override(name))) { u32 at = module_symbol(m, name); if (at) return at; }
  if (*name == '#') { static char low[128]; snprintf(low, sizeof low, "%s", full); for (char *p = low; *p && *p != '!'; p++) *p = tolower(*p); name = low; }
  for (unsigned i = 0; i < seen_len; i++) if (!strcmp(seen[i].name, name)) return seen[i].at;
  const Host *h = 0; for (int k = 0; k < TABLES && !h; k++) for (const Host *t = tables[k]; t->name && !h; t++) if (!strcasecmp(t->name, name)) h = t;
  if (!h) { if (getenv("LIST_MISSING")) fprintf(stderr, "missing %s\n", full); Host *n = calloc(1, sizeof *n); n->name = strdup(full); h = n; }
  u32 at = h->pop == -1 ? h->fn(0) : guest_fn(h);               // -1 marks a variable: its address
  if (seen_len == cap) seen = realloc(seen, sizeof *seen * (cap = cap * 2 + 256)); seen[seen_len].name = strdup(name); seen[seen_len++].at = at; return at;
}
// Libraries start in the order Windows uses: first those that a library needs.
static u8 started[64]; static u16 users[64];   // `users` counts LoadLibrary calls and libraries that need this one
static int load_image(const char *path, const Module *m);
void module_start(Cpu *c, const Module *m) {
  unsigned k = 0; while (modules[k] != m) k++; users[k]++; if (started[k]) return; started[k] = 1;
  char last[64] = ""; for (const Symbol *i = m->imports; i->name; i++) { char d[64]; snprintf(d, sizeof d, "%.*s", (int)strcspn(i->name, "!"), i->name); if (!strcmp(d, last)) continue; strcpy(last, d); const Module *n = module_named(d); if (n && n != modules[0]) module_start(c, n); }
  if (!k) return;
  if (trace) fprintf(stderr, "[start] %s\n", m->name);
  if (m->entry != m->base && !call_guest(c, m->entry, 3, (u32[]){m->base, 1, 0})) die(c, "%s failed to start", m->name);
}
static int module_file(const Module *m) { char p[2048], g[300]; snprintf(g, sizeof g, "E:\\DOW\\%s", m->name); host_path(g, p, sizeof p); return load_image(p, m); }
static void module_bind(Cpu *c, const Module *m) { for (const Symbol *i = m->imports; i->name; i++) W32(c, i->at, bind_name(i->name)); }
// FreeLibrary. The games load every mod's library in turn to look at it; one that stayed would leave its script functions behind.
void module_stop(Cpu *c, const Module *m) {
  unsigned k = 0; while (modules[k] != m) k++; if (!k || !started[k] || !users[k] || --users[k]) return;
  if (trace) fprintf(stderr, "[stop] %s\n", m->name); if (m->entry != m->base) call_guest(c, m->entry, 3, (u32[]){m->base, 0, 0}); started[k] = 0;
  char last[64] = ""; for (const Symbol *i = m->imports; i->name; i++) { char d[64]; snprintf(d, sizeof d, "%.*s", (int)strcspn(i->name, "!"), i->name); if (!strcmp(d, last)) continue; strcpy(last, d); const Module *n = module_named(d); if (n) module_stop(c, n); }
  memset(G + m->base, 0, m->size); if (module_file(m)) die(c, "%s could not be loaded again", m->name); module_bind(c, m);   // as new, in case it is loaded again
}
u32 guest_fn(const Host *h) { if (bound_len == 8192) die(cpu, "too many host functions"); bound[bound_len] = h; return IMPORT + 4 * bound_len++; }
u32 host_import(const char *name) {
  for (unsigned i = 0; i < bound_len; i++) if (!strcmp(bound[i]->name, name) && bound[i]->fn) return IMPORT + 4 * i;
  for (int k = 0; k < TABLES; k++) for (const Host *t = tables[k]; t->name; t++) if (!strcmp(t->name, name)) return guest_fn(t);
  return 0;
}
void cpuid(Cpu *c) { u32 f = c->r[0]; u32 v[4] = {0, 0, 0, 0};              // a plain SSE2 single-core Pentium 4 class CPU
  if (f == 0) { v[0] = 1; memcpy(&v[1], "Genu", 4); memcpy(&v[3], "ineI", 4); memcpy(&v[2], "ntel", 4); } else if (f == 1) { v[0] = 0xf29; v[3] = 0x07808111 | 1 << 15; }
  c->r[0] = v[0]; c->r[3] = v[1]; c->r[1] = v[2]; c->r[2] = v[3]; }
u64 guest_tsc(void) { return now_ns() * 2; }
static void on_fault(int s, siginfo_t *i, void *u) { u64 a = (u64)i->si_addr - (u64)G; if (a >> 32) die(cpu, "host fault at %p", i->si_addr); die(cpu, "bad guest memory access at %08llx", a); }

void thread_setup(Cpu *c, u32 stack) {
  static u32 tls_src, tls_len; const u32 *opt = PTR(0x400000 + *(u32 *)PTR(0x40003c) + 24); u32 dir = opt[(96 + 9 * 8) / 4];
  memset(c, 0, sizeof *c); c->hot = calloc(HOT, sizeof *c->hot); c->m = G; c->fcw = 0x27f; cpu = c;
  u32 top = guest_pages(stack) + stack, teb = guest_alloc(0x1000, 4096); memset(PTR(teb), 0, 0x1000); c->r[4] = top - 64; c->fs = teb;
  W32(c, teb, ~0u); W32(c, teb + 4, top); W32(c, teb + 8, top - stack); W32(c, teb + 0x18, teb);
  if (dir) { const u32 *t = PTR(0x400000 + dir); u32 n = t[1] - t[0], b = guest_alloc(n + t[4] + 16, 0), arr = guest_alloc(256, 0); memset(PTR(b), 0, n + t[4]); memcpy(PTR(b), PTR(t[0]), n); W32(c, arr + 4 * *(u32 *)PTR(t[2]), b); W32(c, teb + 0x2c, arr); }
}
static int load_image(const char *path, const Module *m) {
  FILE *f = fopen(path, "rb"); if (!f) { perror(path); return 1; }
  fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); u8 *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) return 1; fclose(f);
#define D32(o) (*(u32 *)(d + (o)))
  u32 pe = D32(60), tab = pe + 24 + *(u16 *)(d + pe + 20), delta = m->base - D32(pe + 52); memcpy(G + m->base, d, 0x1000);
  if (((D32(pe + 80) + 0xfff) & ~0xfffu) != ((m->size + 0xfff) & ~0xfffu)) { fprintf(stderr, "%s is not the file this program was built from\n", path); return 1; }
  for (int i = 0; i < *(u16 *)(d + pe + 6); i++) { u32 q = tab + 40 * i, vs = D32(q + 8), rs = D32(q + 16); memcpy(G + m->base + D32(q + 12), d + D32(q + 20), rs < vs ? rs : vs); }
  if (delta) for (u32 q = m->base + D32(pe + 160), end = q + D32(pe + 164); q < end;) { u32 page = *(u32 *)PTR(q), len = *(u32 *)PTR(q + 4); if (len < 8) break;
    for (u32 k = 8; k < len; k += 2) { u16 e = *(u16 *)PTR(q + k); if (e >> 12 == 3) { u32 v; memcpy(&v, PTR(m->base + page + (e & 0xfff)), 4); v += delta; memcpy(PTR(m->base + page + (e & 0xfff)), &v, 4); } } q += len; }
  for (const u32 *s = m->slots; *s; s += 2) memcpy(PTR(s[0]), &s[1], 4);
  free(d); return 0;
}
// DOW_SKIP_INTRO=1: the logos and the opening film are listed in a script. When the game cannot find that list, it goes straight to the
// menu; its other films still play. "-nomovies" would turn off some of those too.
static void skip_intro(void) {
  static const char list[] = "startup_movies.lua"; u32 at = modules[0]->base, end = at + modules[0]->size - sizeof list; int found = 0;
  for (; at < end; at++) if (!memcmp(G + at, list, sizeof list)) { G[at] = '-'; found = 1; }
  fprintf(stderr, found ? "opening films are skipped\n" : "the list of opening films was not found\n");
}
void first_settings(void);
int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s <your game folder> [options for the game]\n", argv[0]); return 2; }
  trace = getenv("TRACE") != 0; signal(SIGALRM, timeout_); if (getenv("LIMIT")) alarm(atoi(getenv("LIMIT"))); game_dir = argv[1];
  if (!game_choose(modules[0]->name)) { fprintf(stderr, "%s is not a game this program knows\n", modules[0]->name); return 2; }
  snprintf(program_path, sizeof program_path, "E:\\DOW\\%s", modules[0]->name);
  int n = snprintf(command_line, sizeof command_line, "\"%s\"", program_path); for (int i = 2; i < argc && n < (int)sizeof command_line; i++) n += snprintf(command_line + n, sizeof command_line - n, " %s", argv[i]);
  G = mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0); if (G == MAP_FAILED) { perror("mmap"); return 2; }
  mprotect(G, 0x10000, PROT_NONE);
  for (unsigned k = 0; k < module_len; k++) { const char *mod = strstr(modules[k]->name, "mod.dll"); char p[2048], g[300]; snprintf(g, sizeof g, "E:\\DOW\\%s", modules[k]->name); host_path(g, p, sizeof p); if (mod && access(p, F_OK)) { absent[k] = 1; continue; } if (module_file(modules[k])) return 2; for (u32 a = modules[k]->base >> 16; a <= (modules[k]->base + modules[k]->size - 1) >> 16; a++) pages[a] = k + 1; }
  image_size = modules[0]->size; if (getenv("DOW_SKIP_INTRO")) skip_intro();
  struct sigaction sa = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO}; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0);
  static Cpu c; thread_setup(&c, 1 << 20);
  for (unsigned k = 0; k < module_len; k++) if (!absent[k]) module_bind(&c, modules[k]);
  first_settings();
  module_start(&c, modules[0]);
  call_guest(&c, modules[0]->entry, 0, 0); return 0;
}
