// Guest x86 state and instruction semantics used by generated code.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef union { u32 u[4]; s32 s[4]; float f[4]; u64 q[2]; double d[2]; u16 w[8]; s16 h[8]; u8 b[16]; } Xmm;
#include <setjmp.h>
// One per active call of a function that has catch blocks; a throw jumps back to it.
typedef struct EhFrame { struct EhFrame *prev; u32 esp, resume; jmp_buf jb; } EhFrame;
typedef struct Cpu {
  u32 r[8];                 // eax ecx edx ebx esp ebp esi edi
  u32 cf, zf, sf, of, pf;   // each 0 or 1
  u32 id;                   // EFLAGS.ID, toggled by code that probes for cpuid
  u32 fs;                   // guest address of the thread block
  double st[8]; u32 top; u16 fcw, fcc;  // fcc: C0, C2 and C3 of the status word
  Xmm x[8];
  u64 mm[8];                // MMX; not aliased with st[], which compilers never rely on
  EhFrame *eh;
  u8 *m;                    // host address of guest address 0
  u32 df;                   // set while string instructions run backwards
  struct Hot { u32 at; void (*fn)(struct Cpu *); } *hot;   // recently used targets of indirect calls, see dispatch
} Cpu;
#define I static inline __attribute__((always_inline))
#define MEM(T, n) I T R##n(Cpu *c, u32 a) { T v; memcpy(&v, c->m + a, sizeof v); return v; } \
                  I void W##n(Cpu *c, u32 a, T v) { memcpy(c->m + a, &v, sizeof v); }
MEM(u8, 8) MEM(u16, 16) MEM(u32, 32) MEM(u64, 64) MEM(float, F32) MEM(double, F64) MEM(Xmm, 128)
I void push(Cpu *c, u32 v) { c->r[4] -= 4; W32(c, c->r[4], v); }
I u32 pop(Cpu *c) { u32 v = R32(c, c->r[4]); c->r[4] += 4; return v; }
I u32 mask(int b) { return b == 32 ? ~0u : (1u << b) - 1; }
I void szp(Cpu *c, u32 v, int b) { v &= mask(b); c->zf = !v; c->sf = v >> (b - 1); c->pf = !(__builtin_popcount(v & 255) & 1); }
I u32 adc(Cpu *c, u32 a, u32 d, u32 in, int b) { a &= mask(b); d &= mask(b); u64 t = (u64)a + d + in; u32 v = (u32)t & mask(b);
  c->cf = (t >> b) & 1; c->of = ((a ^ v) & (d ^ v)) >> (b - 1) & 1; szp(c, v, b); return v; }
I u32 sbb(Cpu *c, u32 a, u32 d, u32 in, int b) { a &= mask(b); d &= mask(b); u32 v = (a - d - in) & mask(b);
  c->cf = (u64)a < (u64)d + in; c->of = ((a ^ d) & (a ^ v)) >> (b - 1) & 1; szp(c, v, b); return v; }
I u32 add(Cpu *c, u32 a, u32 d, int b) { return adc(c, a, d, 0, b); }
I u32 sub(Cpu *c, u32 a, u32 d, int b) { return sbb(c, a, d, 0, b); }
I u32 logic(Cpu *c, u32 v, int b) { c->cf = c->of = 0; szp(c, v, b); return v & mask(b); }
I u32 inc(Cpu *c, u32 a, int b) { u32 k = c->cf; a = add(c, a, 1, b); c->cf = k; return a; }
I u32 dec(Cpu *c, u32 a, int b) { u32 k = c->cf; a = sub(c, a, 1, b); c->cf = k; return a; }
I u32 shl(Cpu *c, u32 a, u32 n, int b) { n &= 31; a &= mask(b); if (!n) return a; u64 t = (u64)a << n; u32 v = (u32)t & mask(b);
  c->cf = (t >> b) & 1; c->of = (v >> (b - 1)) ^ c->cf; szp(c, v, b); return v; }
I u32 shr(Cpu *c, u32 a, u32 n, int b) { n &= 31; a &= mask(b); if (!n) return a; u32 v = a >> n;
  c->cf = (a >> (n - 1)) & 1; c->of = a >> (b - 1); szp(c, v, b); return v; }
I u32 sar(Cpu *c, u32 a, u32 n, int b) { n &= 31; a &= mask(b); if (!n) return a; s32 s = (s32)(a << (32 - b)) >> (32 - b); u32 v = (u32)(s >> n) & mask(b);
  c->cf = (s >> (n - 1)) & 1; c->of = 0; szp(c, v, b); return v; }
I u32 imul(Cpu *c, u32 a, u32 d, int b) { s64 t = b == 32 ? (s64)(s32)a * (s32)d : (s64)(s16)a * (s16)d; u32 v = (u32)t & mask(b);
  c->cf = c->of = t != (b == 32 ? (s64)(s32)v : (s64)(s16)v); return v; }
I void fcmp(Cpu *c, double a, double d) { u32 un = isnan(a) || isnan(d); c->zf = un || a == d; c->pf = un; c->cf = un || a < d; c->of = c->sf = 0; }
I void fcom(Cpu *c, double a, double d) { c->fcc = isnan(a) || isnan(d) ? 0x4500 : a < d ? 0x0100 : a == d ? 0x4000 : 0; }
I u32 cvtt(double v) { return v > -2147483649.0 && v < 2147483648.0 ? (u32)(s32)v : 0x80000000u; }
I u32 cvtr(double v) { return cvtt(rint(v)); }
// x87 stack. Values are held as double; see README for the precision caveat.
#define ST(n) c->st[(c->top + (n)) & 7]
I void fpush(Cpu *c, double v) { c->top = (c->top - 1) & 7; c->st[c->top] = v; }
I double fpop(Cpu *c) { double v = c->st[c->top]; c->top = (c->top + 1) & 7; return v; }
I double fround(Cpu *c, double v) { switch (c->fcw >> 10 & 3) { case 1: return floor(v); case 2: return ceil(v); case 3: return trunc(v); default: return rint(v); } }
I u32 rol(Cpu *c, u32 a, u32 n, int b) { a &= mask(b); if (!(n & 31)) return a; n &= b - 1; u32 v = n ? (a << n | a >> (b - n)) & mask(b) : a; c->cf = v & 1; c->of = (v >> (b - 1)) ^ c->cf; return v; }
I u32 ror(Cpu *c, u32 a, u32 n, int b) { a &= mask(b); if (!(n & 31)) return a; n &= b - 1; u32 v = n ? (a >> n | a << (b - n)) & mask(b) : a; c->cf = v >> (b - 1); c->of = (v >> (b - 1) ^ v >> (b - 2)) & 1; return v; }
I u32 rcr(Cpu *c, u32 a, u32 n) { for (n &= 31; n; n--) { u32 k = a & 1; c->of = (a >> 31) ^ c->cf; a = a >> 1 | c->cf << 31; c->cf = k; } return a; }
I u32 shld(Cpu *c, u32 a, u32 d, u32 n) { n &= 31; if (!n) return a; u32 v = a << n | d >> (32 - n); c->cf = a >> (32 - n) & 1; c->of = (v ^ a) >> 31; szp(c, v, 32); return v; }
I u32 shrd(Cpu *c, u32 a, u32 d, u32 n) { n &= 31; if (!n) return a; u32 v = a >> n | d << (32 - n); c->cf = a >> (n - 1) & 1; c->of = (v ^ a) >> 31; szp(c, v, 32); return v; }
I u32 flags(Cpu *c) { return c->cf | 2 | c->pf << 2 | c->zf << 6 | c->sf << 7 | 0x200 | c->of << 11 | c->id << 21; }
I void setflags(Cpu *c, u32 v) { c->cf = v & 1; c->pf = v >> 2 & 1; c->zf = v >> 6 & 1; c->sf = v >> 7 & 1; c->of = v >> 11 & 1; c->id = v >> 21 & 1; }
// Locked operations: guest threads run on host threads, so these must be atomic.
#define ATOM(a) ((u32 *)(c->m + (a)))
I u32 cas(Cpu *c, u32 a, u32 v) { u32 e = c->r[0], old = e; __atomic_compare_exchange_n(ATOM(a), &old, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); sub(c, e, old, 32); c->r[0] = old; return old; }
I void cas8(Cpu *c, u32 a) { u64 e = (u64)c->r[2] << 32 | c->r[0], v = (u64)c->r[1] << 32 | c->r[3];
  c->zf = __atomic_compare_exchange_n((u64 *)(c->m + a), &e, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); c->r[0] = (u32)e; c->r[2] = (u32)(e >> 32); }
// x87 trigonometry leaves the operand alone when it is out of range (NaN is in range).
#define TRIG(v) (!(fabs(v) >= 0x1p63))
I double ld80(Cpu *c, u32 a) { u64 m = R64(c, a); u32 e = R16(c, a + 8); double v = (e & 0x7fff) == 0x7fff ? (m << 1 ? NAN : INFINITY) : ldexp((double)m, (int)(e & 0x7fff) - 16446); return e >> 15 ? -v : v; }
// The low bits of the 80-bit format are lost: values are doubles.
I void st80(Cpu *c, u32 a, double v) { u64 m; u32 e; if (isnan(v)) { m = 0xc000000000000000ull; e = 0x7fff; } else if (isinf(v)) { m = 1ull << 63; e = 0x7fff; } else if (v == 0) { m = 0; e = 0; } else { int x; double f = frexp(fabs(v), &x); m = (u64)ldexp(f, 64); e = x + 16382; }
  W64(c, a, m); W16(c, a + 8, e | (signbit(v) ? 0x8000 : 0)); }
// Packed operations. n is the operand size in bytes: 8 for MMX, 16 for SSE.
I s16 sat16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
#define PACK(name, cnt, expr) I Xmm name(Xmm a, Xmm b, int n) { Xmm v = {{0}}; for (int k = 0; k < n / (16 / cnt); k++) { expr; } return v; }
#if defined(__aarch64__) && !defined(PLAIN_PACKED)
#include "neon.h"
#else
PACK(paddsw, 8, v.h[k] = sat16(a.h[k] + b.h[k])) PACK(psubsw, 8, v.h[k] = sat16(a.h[k] - b.h[k]))
PACK(paddw, 8, v.w[k] = a.w[k] + b.w[k]) PACK(psubw, 8, v.w[k] = a.w[k] - b.w[k])
PACK(paddd, 4, v.u[k] = a.u[k] + b.u[k]) PACK(psubd, 4, v.u[k] = a.u[k] - b.u[k])
PACK(paddb, 16, v.b[k] = a.b[k] + b.b[k]) PACK(psubb, 16, v.b[k] = a.b[k] - b.b[k]) PACK(pandn, 4, v.u[k] = ~a.u[k] & b.u[k])
PACK(paddusb, 16, v.b[k] = a.b[k] + b.b[k] > 255 ? 255 : a.b[k] + b.b[k]) PACK(psubusb, 16, v.b[k] = a.b[k] < b.b[k] ? 0 : a.b[k] - b.b[k])
PACK(paddusw, 8, v.w[k] = a.w[k] + b.w[k] > 65535 ? 65535 : a.w[k] + b.w[k]) PACK(psubusw, 8, v.w[k] = a.w[k] < b.w[k] ? 0 : a.w[k] - b.w[k])
PACK(pcmpeqb, 16, v.b[k] = a.b[k] == b.b[k] ? 255 : 0) PACK(pcmpeqw, 8, v.w[k] = a.w[k] == b.w[k] ? 65535 : 0) PACK(pcmpeqd, 4, v.u[k] = a.u[k] == b.u[k] ? ~0u : 0)
PACK(pcmpgtb, 16, v.b[k] = (s8)a.b[k] > (s8)b.b[k] ? 255 : 0) PACK(pcmpgtw, 8, v.w[k] = a.h[k] > b.h[k] ? 65535 : 0) PACK(pcmpgtd, 4, v.u[k] = a.s[k] > b.s[k] ? ~0u : 0)
PACK(pmaddwd, 4, v.u[k] = (u32)(a.h[2 * k] * b.h[2 * k]) + (u32)(a.h[2 * k + 1] * b.h[2 * k + 1])) PACK(pmulhuw, 8, v.w[k] = (u32)a.w[k] * b.w[k] >> 16) PACK(pmuludq, 2, v.q[k] = (u64)a.u[2 * k] * b.u[2 * k])
PACK(psllw, 8, v.w[k] = b.q[0] > 15 ? 0 : a.w[k] << b.q[0]) PACK(psrlw, 8, v.w[k] = b.q[0] > 15 ? 0 : a.w[k] >> b.q[0]) PACK(psllq, 2, v.q[k] = b.q[0] > 63 ? 0 : a.q[k] << b.q[0]) PACK(paddq, 2, v.q[k] = a.q[k] + b.q[k])
PACK(pminub, 16, v.b[k] = a.b[k] < b.b[k] ? a.b[k] : b.b[k]) PACK(pmaxub, 16, v.b[k] = a.b[k] > b.b[k] ? a.b[k] : b.b[k]) PACK(pminsw, 8, v.h[k] = a.h[k] < b.h[k] ? a.h[k] : b.h[k]) PACK(pmaxsw, 8, v.h[k] = a.h[k] > b.h[k] ? a.h[k] : b.h[k])
I Xmm pslldq(Xmm a, Xmm b, int n) { Xmm v = {{0}}; for (u32 k = b.u[0]; k < 16; k++) v.b[k] = a.b[k - b.u[0]]; return v; }
I Xmm packssdw(Xmm a, Xmm b, int n) { Xmm v = {{0}}; int h = n / 4; for (int k = 0; k < h; k++) { v.h[k] = sat16(a.s[k]); v.h[h + k] = sat16(b.s[k]); } return v; }
PACK(pmulhw, 8, v.h[k] = (a.h[k] * b.h[k]) >> 16) PACK(pmullw, 8, v.w[k] = (u16)(a.h[k] * b.h[k]))
PACK(pand, 4, v.u[k] = a.u[k] & b.u[k]) PACK(por, 4, v.u[k] = a.u[k] | b.u[k]) PACK(pxor, 4, v.u[k] = a.u[k] ^ b.u[k])
PACK(psraw, 8, v.h[k] = a.h[k] >> (b.q[0] > 15 ? 15 : b.q[0])) PACK(psrad, 4, v.s[k] = a.s[k] >> (b.q[0] > 31 ? 31 : b.q[0]))
PACK(psrld, 4, v.u[k] = b.q[0] > 31 ? 0 : a.u[k] >> b.q[0]) PACK(pslld, 4, v.u[k] = b.q[0] > 31 ? 0 : a.u[k] << b.q[0])
PACK(psrlq, 2, v.q[k] = b.q[0] > 63 ? 0 : a.q[k] >> b.q[0])
I Xmm psrldq(Xmm a, Xmm b, int n) { Xmm v = {{0}}; for (u32 k = 0; k + b.u[0] < 16 && b.u[0] < 16; k++) v.b[k] = a.b[k + b.u[0]]; return v; }
#define UNPACK(name, f, cnt) I Xmm punpckl##name(Xmm a, Xmm b, int n) { Xmm v = {{0}}; int h = n / (16 / cnt) / 2; for (int k = 0; k < h; k++) { v.f[2 * k] = a.f[k]; v.f[2 * k + 1] = b.f[k]; } return v; } \
  I Xmm punpckh##name(Xmm a, Xmm b, int n) { Xmm v = {{0}}; int h = n / (16 / cnt) / 2; for (int k = 0; k < h; k++) { v.f[2 * k] = a.f[h + k]; v.f[2 * k + 1] = b.f[h + k]; } return v; }
UNPACK(bw, b, 16) UNPACK(wd, w, 8) UNPACK(dq, u, 4) UNPACK(qdq, q, 2)
I Xmm packuswb(Xmm a, Xmm b, int n) { Xmm v = {{0}}; int h = n / 2; for (int k = 0; k < h; k++) { s16 x = a.h[k], y = b.h[k]; v.b[k] = x < 0 ? 0 : x > 255 ? 255 : x; v.b[h + k] = y < 0 ? 0 : y > 255 ? 255 : y; } return v; }
I Xmm packsswb(Xmm a, Xmm b, int n) { Xmm v = {{0}}; int h = n / 2; for (int k = 0; k < h; k++) { s16 x = a.h[k], y = b.h[k]; v.b[k] = (u8)(x < -128 ? -128 : x > 127 ? 127 : x); v.b[h + k] = (u8)(y < -128 ? -128 : y > 127 ? 127 : y); } return v; }
#endif
PACK(pavgb, 16, v.b[k] = (a.b[k] + b.b[k] + 1) >> 1) PACK(pavgw, 8, v.w[k] = (a.w[k] + b.w[k] + 1) >> 1) PACK(psadbw, 16, { int d_ = a.b[k] - b.b[k]; v.q[k / 8] += d_ < 0 ? -d_ : d_; }) PACK(paddsb, 16, { int s_ = (s8)a.b[k] + (s8)b.b[k]; v.b[k] = s_ > 127 ? 127 : s_ < -128 ? -128 : s_; })
I u32 dcc(double a, double b, int p) { int r; switch (p & 3) { case 0: r = a == b; break; case 1: r = a < b; break; case 2: r = a <= b; break; default: r = isnan(a) || isnan(b); } return p & 4 ? !r : r; }
I u32 fcc(float a, float b, int p) { int r; switch (p & 3) { case 0: r = a == b; break; case 1: r = a < b; break; case 2: r = a <= b; break; default: r = isnan(a) || isnan(b); } return (p & 4 ? !r : r) ? ~0u : 0; }
// Runs `body`; if a throw lands in this call, continues at the address its catch block chose.
#define EH_ENTRY(body) EhFrame e; e.prev = c->eh; e.esp = c->r[4]; c->eh = &e; if (!_setjmp(e.jb)) body(c); else dispatch(c, e.resume); c->eh = e.prev;
// setjmp: the guest buffer holds a pointer to this host frame, which lives as long as the calling function.
typedef struct { jmp_buf jb; u32 r[8], chain, top, value; EhFrame *eh; } SjFrame;
I void sj_save(Cpu *c, SjFrame *s) { memcpy(s->r, c->r, sizeof s->r); s->chain = R32(c, c->fs); s->top = c->top; s->eh = c->eh; memcpy(c->m + R32(c, c->r[4]), &s, sizeof s); c->r[0] = 0; }
I void sj_restore(Cpu *c, SjFrame *s) { memcpy(c->r, s->r, sizeof s->r); W32(c, c->fs, s->chain); c->top = s->top; c->eh = s->eh; c->r[0] = s->value; }
void cpuid(Cpu *c);
u64 guest_tsc(void);
void dispatch(Cpu *c, u32 target);          // indirect calls and Windows imports
void unsupported(Cpu *c, u32 address);      // must not return
