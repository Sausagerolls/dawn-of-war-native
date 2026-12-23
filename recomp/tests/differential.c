// Runs original x86 functions in the Unicorn emulator and their translated versions natively,
// from identical random states, and compares registers and memory.
// usage: differential <program> <slice> <slices> [address]
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unicorn/unicorn.h>
#include "table.h"

enum { HEAP = 0x20000000, HEAPN = 0x40000, STACK = 0x30000000, STACKN = 0x40000, TEB = 0x40000000, TEBN = 0x4000, STOP = 0x50000000, LIMIT = 200000 };
static u8 *G, *img, *before; static u32 base, size, wstart, wlen;
static sigjmp_buf out; static volatile int reason; static volatile u32 where;
static void leave(int why, u32 at) { reason = why; where = at; siglongjmp(out, 1); }
static void on_signal(int s) { leave(s == SIGALRM ? 3 : 1, 0); }
void unsupported(Cpu *c, u32 a) { leave(2, a); }
void cpuid(Cpu *c) { leave(2, 0); }
u64 guest_tsc(void) { leave(2, 0); return 0; }
void dispatch(Cpu *c, u32 t) { void (*f)(Cpu *) = find(&mod_game, t); if (!f) leave(1, t); f(c); }

static u32 seed; static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static u32 value(void) {
  float f; u32 v;
  switch (rnd() % 6) {
    case 0: case 1: return HEAP + 0x8000 + (rnd() % (HEAPN - 0x10000) & ~15u);
    case 2: return rnd() % 16;
    case 3: f = (float)(s32)(rnd() % 2001 - 1000) / 8; memcpy(&v, &f, 4); return v;
    case 4: f = (float)(rnd() % 1000) / 1000; memcpy(&v, &f, 4); return v;
    default: return rnd() % 4 ? 0 : rnd();
  }
}
static int near_float(u32 a, u32 b) { float x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4); if (a == b || (isnan(x) && isnan(y))) return 1; float d = fabsf(x - y); return d <= 1e-5f * fmaxf(fabsf(x), fabsf(y)) || d < 1e-6f; }
static int differ(const u8 *a, const u8 *b, u32 n, int *close, u32 *at) { int bad = 0; for (u32 i = 0; i < n; i += 4) { u32 x, y; memcpy(&x, a + i, 4); memcpy(&y, b + i, 4); if (x != y) { if (near_float(x, y)) *close = 1; else { if (!bad) *at = i; bad++; } } } return bad; }

int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
  fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); u8 *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) return 2;
#define D32(o) (*(u32 *)(d + (o)))
  u32 pe = D32(60), opt = pe + 24, tab = opt + *(u16 *)(d + pe + 20); base = D32(opt + 28); size = (D32(opt + 56) + 0xfff) & ~0xfffu;
  G = mmap(0, 1ull << 32, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
  mprotect(G + base, size, 3); mprotect(G + HEAP, HEAPN, 3); mprotect(G + STACK, STACKN, 3); mprotect(G + TEB, TEBN, 3);
  for (int i = 0; i < *(u16 *)(d + pe + 6); i++) { u32 q = tab + 40 * i, vs = D32(q + 8), rs = D32(q + 16); memcpy(G + base + D32(q + 12), d + D32(q + 20), rs < vs ? rs : vs);
    if (!strncmp((char *)d + q, ".data", 6)) { wstart = base + D32(q + 12); wlen = (vs + 0xfff) & ~0xfffu; } }
  // Import slots hold loader data on disk. Point them at unmapped memory so both sides stop there.
  for (u32 i = 0, a = base + D32(opt + 96 + 12 * 8); i < D32(opt + 100 + 12 * 8); i += 4) *(u32 *)(G + a + i) = 0x60000000 + i;
  img = malloc(size); memcpy(img, G + base, size);
  u8 *heap0 = malloc(HEAPN), *stack0 = malloc(STACKN), *teb0 = calloc(1, TEBN), *tmp = malloc(wlen > HEAPN ? wlen : HEAPN);
  uc_engine *uc; if (uc_open(UC_ARCH_X86, UC_MODE_32, &uc)) return 2;
  uc_mem_map(uc, base, size, UC_PROT_ALL); uc_mem_map(uc, HEAP, HEAPN, 3); uc_mem_map(uc, STACK, STACKN, 3); uc_mem_map(uc, TEB, TEBN, 3); uc_mem_map(uc, STOP, 0x1000, UC_PROT_ALL);
  uc_mem_write(uc, base, img, size);
  u64 cr4 = 0x600, cr0 = 0x11 | 2; uc_reg_write(uc, UC_X86_REG_CR4, &cr4); uc_reg_write(uc, UC_X86_REG_CR0, &cr0);
  static const int gpr[8] = {UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX, UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI};
  static u8 alt[65536]; stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt}; sigaltstack(&ss, 0);
  struct sigaction sa = {.sa_handler = on_signal, .sa_flags = SA_ONSTACK | SA_NODEFER}; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0); sigaction(SIGALRM, &sa, 0);
  int slice = atoi(argv[2]), slices = atoi(argv[3]); u32 only = argc > 4 ? strtoul(argv[4], 0, 16) : 0;
  long ran = 0, ok = 0, close_ok = 0, wrong = 0, trap = 0, fault = 0, slow = 0, covered = 0, skipped = 0; struct timeval t0, t; gettimeofday(&t0, 0);
  double budget = getenv("SECONDS_MAX") ? atof(getenv("SECONDS_MAX")) : 45;
  long mine = 0;
  for (unsigned k = slice; k < mod_game.table_len; k += slices) {
    if (only && mod_game.table[k].addr != only) continue;
    gettimeofday(&t, 0); if (t.tv_sec - t0.tv_sec > budget) break;
    int hit = 0; mine++;
    for (int trial = 0; trial < 6; trial++) {
      seed = mod_game.table[k].addr * 2654435761u + trial * 977 + 1; Cpu c = {0}; c.m = G; c.fcw = 0x27f; c.fs = TEB;
      for (u32 i = 0; i < HEAPN; i += 4) *(u32 *)(heap0 + i) = value();
      for (u32 i = 0; i < STACKN; i += 4) *(u32 *)(stack0 + i) = value();
      *(u32 *)(teb0) = 0xffffffff; for (int i = 0; i < 8; i++) { c.r[i] = value(); for (int j = 0; j < 4; j++) c.x[i].u[j] = value(); }
      c.r[1] = HEAP + 0x8000 + trial * 0x100; c.r[4] = STACK + STACKN - 0x4000; *(u32 *)(stack0 + STACKN - 0x4000) = STOP;
      memcpy(G + HEAP, heap0, HEAPN); memcpy(G + STACK, stack0, STACKN); memcpy(G + TEB, teb0, TEBN); memcpy(G + wstart, img + wstart - base, wlen);
      uc_mem_write(uc, HEAP, heap0, HEAPN); uc_mem_write(uc, STACK, stack0, STACKN); uc_mem_write(uc, TEB, teb0, TEBN); uc_mem_write(uc, wstart, img + wstart - base, wlen);
      for (int i = 0; i < 8; i++) { uc_reg_write(uc, gpr[i], &c.r[i]); uc_reg_write(uc, UC_X86_REG_XMM0 + i, &c.x[i]); }
      u32 fl = 2, fsb = TEB; u16 cw = 0x27f, sw = 0, tw = 0xffff; uc_reg_write(uc, UC_X86_REG_EFLAGS, &fl); uc_reg_write(uc, UC_X86_REG_FPCW, &cw); uc_reg_write(uc, UC_X86_REG_FPSW, &sw); uc_reg_write(uc, UC_X86_REG_FPTAG, &tw);
      uc_x86_msr msr = {0xC0000100, fsb}; uc_reg_write(uc, UC_X86_REG_MSR, &msr);
      uc_err e = uc_emu_start(uc, mod_game.table[k].addr, STOP, 0, LIMIT); u32 pc; uc_reg_read(uc, UC_X86_REG_EIP, &pc);
      if (e || pc != STOP) { skipped++; continue; }
      hit = 1; ran++; reason = 0; ualarm(400000, 0);
      if (!sigsetjmp(out, 1)) mod_game.table[k].fn(&c);
      ualarm(0, 0);
      if (reason) { if (reason == 2) trap++; else if (reason == 3) slow++; else fault++; printf("STOPPED %08x trial %d reason %d at %08x\n", mod_game.table[k].addr, trial, reason, where); continue; }
      int close = 0, bad = 0; char msg[256] = ""; u32 at;
      for (int i = 0; i < 8; i++) { u32 v; uc_reg_read(uc, gpr[i], &v); if (i != 1 && i != 2 && v != c.r[i]) { if (i == 0 && near_float(v, c.r[0])) close = 1; else { bad = 1; snprintf(msg, sizeof msg, "r%d want %08x got %08x", i, v, c.r[i]); } } }
#define CMP(a, len, nm) uc_mem_read(uc, a, tmp, len); if (differ(tmp, G + (a), len, &close, &at)) { bad = 1; snprintf(msg, sizeof msg, nm "+%x want %08x got %08x", at, *(u32 *)(tmp + at), R32(&c, (a) + at)); }
      CMP(HEAP, HEAPN, "heap") CMP(STACK, STACKN, "stack") CMP(wstart, wlen, "data")
      u16 sw2; uc_reg_read(uc, UC_X86_REG_FPSW, &sw2); if ((sw2 >> 11 & 7) != c.top) { bad = 1; snprintf(msg, sizeof msg, "x87 depth want %d got %d", sw2 >> 11 & 7, c.top); }
      if (bad) { wrong++; printf("WRONG %08x trial %d: %s\n", mod_game.table[k].addr, trial, msg); } else if (close) close_ok++; else ok++;
    }
    covered += hit;
  }
  fprintf(stderr, "SUM functions %ld exercised %ld runs %ld exact %ld rounding %ld wrong %ld fault %ld trap %ld slow %ld skipped %ld\n", mine, covered, ran, ok, close_ok, wrong, fault, trap, slow, skipped);
  return wrong || fault || trap || slow;
}
