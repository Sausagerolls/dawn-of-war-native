// C file functions. A guest FILE* is a small block whose first 8 bytes hold the host FILE*.
#include "game.h"
#include "window.h"
#include "host.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#define F(n) static u32 n(Cpu *c)
int host_path(const char *g, char *out, size_t cap); const char *narrow(Cpu *c, u32 p); int guest_format(Cpu *c, char *out, u32 cap, u32 fmt, u32 ap);
static FILE *fp(u32 p) { FILE *f = p ? *(FILE **)PTR(p) : 0; return f ? f : stderr; }   // the three standard streams are zero-filled
static u32 open_(const char *g, const char *mode) {
  char p[2048], m[8]; int n = 0, ro = host_path(g, p, sizeof p); for (const char *q = mode; *q && n < 7; q++) if (strchr("rwa+b", *q)) m[n++] = *q; m[n] = 0;
  if (ro && strpbrk(m, "wa+")) return 0;                                    // the game folder is read only
  if (getenv("TRACE_FILES")) fprintf(stderr, "fopen %s (%s) -> %s\n", g, m, p);
  struct stat s; if (!stat(p, &s) && S_ISDIR(s.st_mode)) return 0;
  FILE *f = fopen(p, m); if (!f) return 0;
  u32 h = guest_alloc(32, 0); memset(PTR(h), 0, 32); *(FILE **)PTR(h) = f; return h;
}
F(o_a) { return open_(STR(A(0)), STR(A(1))); }
F(o_w) { char m[16]; snprintf(m, sizeof m, "%s", narrow(c, A(1))); return open_(narrow(c, A(0)), m); }
F(close_) { FILE *f = fp(A(0)); if (f == stderr) return 0; int r = fclose(f); guest_free(A(0)); return r; }
F(read_) { return A(1) && A(2) ? (u32)fread(PTR(A(0)), A(1), A(2), fp(A(3))) : 0; }
F(write_) { return A(1) && A(2) ? (u32)fwrite(PTR(A(0)), A(1), A(2), fp(A(3))) : 0; }
F(seek_) { return fseek(fp(A(0)), (s32)A(1), A(2)); } F(tell_) { return (u32)ftell(fp(A(0))); } F(rewind_) { rewind(fp(A(0))); return 0; }
F(eof_) { return feof(fp(A(0))) != 0; } F(err_) { return ferror(fp(A(0))) != 0; } F(flush_) { return fflush(A(0) ? fp(A(0)) : 0); }
F(gets_) { char *p = fgets(STR(A(0)), A(1), fp(A(2))); if (!p) return 0; size_t n = strlen(p); if (n > 1 && p[n - 1] == '\n' && p[n - 2] == '\r') { p[n - 2] = '\n'; p[n - 1] = 0; } return A(0); }
F(getc_) { return fgetc(fp(A(0))); } F(ungetc_) { return ungetc(A(0), fp(A(1))); } F(puts_) { return fputs(STR(A(0)), fp(A(1))); }
F(printf_) { char *b = malloc(1 << 16); int n = guest_format(c, b, 1 << 16, A(1), c->r[4] + 12); fwrite(b, 1, n < 1 << 16 ? n : 1 << 16, fp(A(0))); free(b); return n; }
// Supports the scanf conversions games use; anything else stops with a message.
static u32 scan(Cpu *c, const char *s, u32 fmt, u32 ap, int secure) {
  const char *b = s; u32 got = 0;
  for (const char *f = STR(fmt); *f; f++) {
    if (isspace((u8)*f)) { while (isspace((u8)*s)) s++; continue; }
    if (*f != '%') { if (*s != *f) return got; s++; continue; }
    f++; int skip = 0, w = 0, size = 4;
    if (*f == '*') { skip = 1; f++; }
    while (isdigit((u8)*f)) w = w * 10 + *f++ - '0';
    if (!strncmp(f, "I64", 3)) { size = 8; f += 3; }
    else if (*f == 'l') { f++; if (*f == 'l') { size = 8; f++; } else if (strchr("feg", *f)) size = 8; }
    else if (*f == 'h') { size = 2; f++; if (*f == 'h') { size = 1; f++; } }
    if (*f == '%') { if (*s++ != '%') return got; continue; }
    if (*f == 'n') { W32(c, R32(c, ap), (u32)(s - b)); ap += 4; continue; }
    if (*f == '[' || *f == 's' || *f == 'c') {
      char k = *f, set[256] = {0}; int n = 0;
      if (k == '[') {
        int inv = f[1] == '^'; f += 1 + inv;
        do { if (f[1] == '-' && f[2] && f[2] != ']') { for (int q = (u8)f[0]; q <= (u8)f[2]; q++) set[q] = 1; f += 3; } else set[(u8)*f++] = 1; } while (*f && *f != ']');
        if (inv) for (int q = 1; q < 256; q++) set[q] = !set[q];
      } else { if (k == 's') while (isspace((u8)*s)) s++; for (int q = 1; q < 256; q++) set[q] = k == 'c' || !isspace(q); if (k == 'c' && !w) w = 1; }
      if (!*s) return got ? got : ~0u;
      u32 d = 0, cap = ~0u; if (!skip) { d = R32(c, ap); ap += 4; if (secure) { cap = R32(c, ap); ap += 4; } }
      while (*s && set[(u8)*s] && (!w || n < w)) { if (d) { if ((u32)n >= cap) return got; G[d + n] = *s; } n++; s++; }
      if (!n) return got;
      if (d && k != 'c') { if ((u32)n >= cap) return got; G[d + n] = 0; }
      got += !skip; continue;
    }
    while (isspace((u8)*s)) s++;
    if (!*s) return got ? got : ~0u;
    char tmp[1024], *e; snprintf(tmp, w && w < 1023 ? w + 1 : sizeof tmp, "%s", s); u32 d = skip ? 0 : R32(c, ap);
    if (strchr("fegEG", *f)) { double v = strtod(tmp, &e); if (e == tmp) return got; if (d) { if (size == 8) WF64(c, d, v); else WF32(c, d, (float)v); } }
    else if (strchr("diuxX", *f)) { int r = *f == 'i' ? 0 : *f == 'x' || *f == 'X' ? 16 : 10; u64 v = *tmp == '-' ? (u64)strtoll(tmp, &e, r) : strtoull(tmp, &e, r); if (e == tmp) return got; if (d) memcpy(PTR(d), &v, size); }
    else die(c, "scanf conversion '%c' not supported", *f);
    if (!skip) { ap += 4; got++; }
    s += e - tmp;
  }
  return got;
}
F(sscanf_) { return scan(c, STR(A(0)), A(1), c->r[4] + 12, 0); } F(sscanf_s_) { return scan(c, STR(A(0)), A(1), c->r[4] + 12, 1); }
F(unlink_) { char p[2048]; return host_path(STR(A(0)), p, sizeof p) ? ~0u : (u32)unlink(p); }
F(rename_) { char a[2048], b[2048]; return host_path(STR(A(0)), a, sizeof a) || host_path(STR(A(1)), b, sizeof b) ? ~0u : (u32)rename(a, b); }
const Host stdio_imports[] = {
  {"fopen", 0, o_a}, {"_wfopen", 0, o_w}, {"fclose", 0, close_}, {"fread", 0, read_}, {"fwrite", 0, write_}, {"fseek", 0, seek_}, {"ftell", 0, tell_}, {"rewind", 0, rewind_}, {"feof", 0, eof_}, {"ferror", 0, err_}, {"fflush", 0, flush_}, {"fgets", 0, gets_}, {"fgetc", 0, getc_}, {"ungetc", 0, ungetc_}, {"fputs", 0, puts_}, {"fprintf", 0, printf_},
  {"sscanf", 0, sscanf_}, {"sscanf_s", 0, sscanf_s_}, {"remove", 0, unlink_}, {"_unlink", 0, unlink_}, {"rename", 0, rename_}, {0}};
