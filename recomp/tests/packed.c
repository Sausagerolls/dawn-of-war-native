// Compares three versions of the packed operations: neon.h, the plain loops of x86.h, and real x86 instructions. All must print the same.
// cd recomp; clang -w -O2 tests/packed.c -o a; clang -w -O2 -DPLAIN_PACKED tests/packed.c -o b; clang -w -O2 -arch x86_64 -DREAL tests/packed.c -o c; ./a; ./b; ./c
#include <stdio.h>
#include "../runtime/x86.h"
#ifdef REAL
#include <immintrin.h>
#endif
static u32 seed = 1; static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static const u16 edge[] = {0, 1, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0xff80, 0x8001, 0xfffe};
static Xmm value(int n) { Xmm v = {{0}}; int kind = rnd() % 3; for (int i = 0; i < n / 2; i++) v.w[i] = kind ? rnd() : edge[rnd() % 12]; return v; }
static u64 sum; static void add_(Xmm v) { for (int i = 0; i < 2; i++) sum = (sum ^ v.q[i]) * 1099511628211ull; }
#ifdef REAL
#define RUN(name, sse, mmx) { __m128i a_, b_, r; memcpy(&a_, &a, 16); memcpy(&b_, &b, 16); Xmm v = {{0}}; if (n == 16) { r = sse(a_, b_); memcpy(&v, &r, 16); } else { __m64 c_, d_, q; memcpy(&c_, &a, 8); memcpy(&d_, &b, 8); q = mmx(c_, d_); memcpy(&v, &q, 8); } add_(v); }
#else
#define RUN(name, sse, mmx) add_(name(a, b, n));
#endif
#define TEST(name, sse, mmx, shift) { seed = 7; for (int n = 8; n <= 16; n += 8) { sum = 0; for (int i = 0; i < 200000; i++) { Xmm a = value(n), b = value(n); if (shift) b = (Xmm){.q = {rnd() % 16 ? rnd() % 70 : (u64)rnd() << 32}}; RUN(name, sse, mmx) } printf("%s %d %016llx\n", #name, n, (unsigned long long)sum); } }
#ifdef REAL
#define BYTES(name, op) { seed = 7; sum = 0; for (int i = 0; i < 4000; i++) { Xmm a = value(16), v = {{0}}; __m128i x; memcpy(&x, &a, 16); switch (i % 20) { BY(op, 0) BY(op, 1) BY(op, 2) BY(op, 3) BY(op, 4) BY(op, 5) BY(op, 6) BY(op, 7) BY(op, 8) BY(op, 9) BY(op, 10) BY(op, 11) BY(op, 12) BY(op, 13) BY(op, 14) BY(op, 15) BY(op, 16) BY(op, 17) BY(op, 18) BY(op, 19) } memcpy(&v, &x, 16); add_(v); } printf("%s %016llx\n", #name, (unsigned long long)sum); }
#define BY(op, k) case k: x = op(x, k); break;
#else
#define BYTES(name, op) { seed = 7; sum = 0; for (int i = 0; i < 4000; i++) { Xmm a = value(16); add_(name(a, (Xmm){.q = {i % 20}}, 16)); } printf("%s %016llx\n", #name, (unsigned long long)sum); }
#endif
int main(void) {
  TEST(paddsw, _mm_adds_epi16, _mm_adds_pi16, 0) TEST(psubsw, _mm_subs_epi16, _mm_subs_pi16, 0) TEST(paddw, _mm_add_epi16, _mm_add_pi16, 0) TEST(psubw, _mm_sub_epi16, _mm_sub_pi16, 0) TEST(paddd, _mm_add_epi32, _mm_add_pi32, 0) TEST(psubd, _mm_sub_epi32, _mm_sub_pi32, 0) TEST(paddq, _mm_add_epi64, _mm_add_si64, 0)
  TEST(paddb, _mm_add_epi8, _mm_add_pi8, 0) TEST(psubb, _mm_sub_epi8, _mm_sub_pi8, 0) TEST(paddusb, _mm_adds_epu8, _mm_adds_pu8, 0) TEST(psubusb, _mm_subs_epu8, _mm_subs_pu8, 0) TEST(paddusw, _mm_adds_epu16, _mm_adds_pu16, 0) TEST(psubusw, _mm_subs_epu16, _mm_subs_pu16, 0)
  TEST(pminub, _mm_min_epu8, _mm_min_pu8, 0) TEST(pmaxub, _mm_max_epu8, _mm_max_pu8, 0) TEST(pminsw, _mm_min_epi16, _mm_min_pi16, 0) TEST(pmaxsw, _mm_max_epi16, _mm_max_pi16, 0) TEST(pand, _mm_and_si128, _mm_and_si64, 0) TEST(por, _mm_or_si128, _mm_or_si64, 0) TEST(pxor, _mm_xor_si128, _mm_xor_si64, 0) TEST(pandn, _mm_andnot_si128, _mm_andnot_si64, 0)
  TEST(pcmpeqb, _mm_cmpeq_epi8, _mm_cmpeq_pi8, 0) TEST(pcmpeqw, _mm_cmpeq_epi16, _mm_cmpeq_pi16, 0) TEST(pcmpeqd, _mm_cmpeq_epi32, _mm_cmpeq_pi32, 0) TEST(pcmpgtb, _mm_cmpgt_epi8, _mm_cmpgt_pi8, 0) TEST(pcmpgtw, _mm_cmpgt_epi16, _mm_cmpgt_pi16, 0) TEST(pcmpgtd, _mm_cmpgt_epi32, _mm_cmpgt_pi32, 0)
  TEST(pmullw, _mm_mullo_epi16, _mm_mullo_pi16, 0) TEST(pmulhw, _mm_mulhi_epi16, _mm_mulhi_pi16, 0) TEST(pmulhuw, _mm_mulhi_epu16, _mm_mulhi_pu16, 0) TEST(pmaddwd, _mm_madd_epi16, _mm_madd_pi16, 0) TEST(pmuludq, _mm_mul_epu32, _mm_mul_su32, 0)
  TEST(psllw, _mm_sll_epi16, _mm_sll_pi16, 1) TEST(psrlw, _mm_srl_epi16, _mm_srl_pi16, 1) TEST(psraw, _mm_sra_epi16, _mm_sra_pi16, 1) TEST(pslld, _mm_sll_epi32, _mm_sll_pi32, 1) TEST(psrld, _mm_srl_epi32, _mm_srl_pi32, 1) TEST(psrad, _mm_sra_epi32, _mm_sra_pi32, 1) TEST(psllq, _mm_sll_epi64, _mm_sll_si64, 1) TEST(psrlq, _mm_srl_epi64, _mm_srl_si64, 1)
  TEST(packuswb, _mm_packus_epi16, _mm_packs_pu16, 0) TEST(packsswb, _mm_packs_epi16, _mm_packs_pi16, 0) TEST(packssdw, _mm_packs_epi32, _mm_packs_pi32, 0)
  TEST(punpcklbw, _mm_unpacklo_epi8, _mm_unpacklo_pi8, 0) TEST(punpckhbw, _mm_unpackhi_epi8, _mm_unpackhi_pi8, 0) TEST(punpcklwd, _mm_unpacklo_epi16, _mm_unpacklo_pi16, 0) TEST(punpckhwd, _mm_unpackhi_epi16, _mm_unpackhi_pi16, 0) TEST(punpckldq, _mm_unpacklo_epi32, _mm_unpacklo_pi32, 0) TEST(punpckhdq, _mm_unpackhi_epi32, _mm_unpackhi_pi32, 0)
  BYTES(psrldq, _mm_srli_si128) BYTES(pslldq, _mm_slli_si128)
}
