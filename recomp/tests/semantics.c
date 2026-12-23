// Compares runtime/x86.h with real x86 instructions. Build with -arch x86_64.
#include <stdio.h>
#include "../runtime/x86.h"
void dispatch(Cpu *c, u32 t) {} void unsupported(Cpu *c, u32 a) {}
static u32 edge[] = {0,1,2,0x7f,0x80,0xff,0x7fff,0x8000,0xffff,0x7fffffff,0x80000000,0xffffffff,0xfffffffe,0x12345678};
static u32 seed = 1; static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static long fails, runs;
static void check(const char *n, u32 a, u32 b, u32 in, u32 v, u32 w, u64 fl, Cpu *c, int of, int szp) {
  runs++; int bad = v != w || c->cf != (fl & 1) || (szp && (c->pf != (fl >> 2 & 1) || c->zf != (fl >> 6 & 1) || c->sf != (fl >> 7 & 1))) || (of && c->of != (fl >> 11 & 1));
  if (bad && fails++ < 20) printf("FAIL %s a=%x b=%x cf=%u got=%x want=%x flags=%llx cf%u zf%u sf%u of%u pf%u\n", n, a, b, in, v, w, (unsigned long long)fl, c->cf, c->zf, c->sf, c->of, c->pf); }
#define T2(name, insn, ty, bitsn, call, of, szp) { Cpu c = {0}; c.cf = in; ty w = (ty)a; u64 fl; \
  __asm__ volatile("btl $0,%3\n\t" insn "\n\tpushfq\n\tpopq %1" : "+q"(w), "=&r"(fl) : "c"((ty)b), "r"(in) : "cc"); \
  u32 v = call; check(name #bitsn, a, b, in, v & mask(bitsn), (u32)w, fl, &c, of, szp); }
#define ALL(n, call, B) T2(#n, #n " %2,%0", u32, 32, call(32), 1, 1) T2(#n, #n " %2,%0", u16, 16, call(16), 1, 1) T2(#n, #n " %2,%0", u8, 8, call(8), 1, 1)
#define SH(n, call) { u32 k = b & 31; if (k) { T2(#n, #n " %%cl,%0", u32, 32, call(32), k == 1, 1) if (k < 16) T2(#n, #n " %%cl,%0", u16, 16, call(16), k == 1, 1) if (k < 8) T2(#n, #n " %%cl,%0", u8, 8, call(8), k == 1, 1) } }
#define cADD(B) add(&c, a, b, B)
#define cSUB(B) sub(&c, a, b, B)
#define cADC(B) adc(&c, a, b, in, B)
#define cSBB(B) sbb(&c, a, b, in, B)
#define cAND(B) logic(&c, a & b, B)
#define cXOR(B) logic(&c, a ^ b, B)
#define cSHL(B) shl(&c, a, b, B)
#define cSHR(B) shr(&c, a, b, B)
#define cSAR(B) sar(&c, a, b, B)
#define cINC(B) inc(&c, a, B)
#define cDEC(B) dec(&c, a, B)
#define cNEG(B) sub(&c, 0, a, B)
static void one(u32 a, u32 b, u32 in) {
  ALL(add, cADD, 0) ALL(sub, cSUB, 0) ALL(adc, cADC, 0) ALL(sbb, cSBB, 0) ALL(and, cAND, 0) ALL(xor, cXOR, 0)
  SH(shl, cSHL) SH(shr, cSHR) SH(sar, cSAR)
  T2("inc", "inc %0", u32, 32, cINC(32), 1, 1) T2("dec", "dec %0", u32, 32, cDEC(32), 1, 1) T2("neg", "neg %0", u32, 32, cNEG(32), 1, 1) T2("neg", "neg %0", u8, 8, cNEG(8), 1, 1)
  T2("imul", "imul %2,%0", u32, 32, imul(&c, a, b, 32), 1, 0) T2("imul", "imul %2,%0", u16, 16, imul(&c, a, b, 16), 1, 0)
  { Cpu c = {0}; float x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4); u64 fl; __asm__ volatile("ucomiss %2,%1\n\tpushfq\n\tpopq %0" : "=r"(fl) : "x"(x), "x"(y) : "cc"); fcmp(&c, x, y); check("ucomiss", a, b, 0, 0, 0, fl, &c, 1, 1);
    u32 w; __asm__ volatile("cvttss2si %1,%0" : "=r"(w) : "x"(x)); c.cf = 0; check("cvttss2si", a, 0, 0, cvtt(x), w, 0, &c, 0, 0);
    __asm__ volatile("cvtss2si %1,%0" : "=r"(w) : "x"(x)); check("cvtss2si", a, 0, 0, cvtr(x), w, 0, &c, 0, 0); }
}
int main(void) {
  int n = sizeof edge / sizeof *edge;
  for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) for (u32 k = 0; k < 2; k++) one(edge[i], edge[j], k);
  for (int i = 0; i < 300000; i++) { u32 a = rnd(), b = rnd(); one(a, b, i & 1); }
  printf("%ld checks, %ld failures\n", runs, fails); return fails != 0;
}
