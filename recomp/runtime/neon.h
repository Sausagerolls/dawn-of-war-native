// The packed operations of x86.h with ARM vector instructions. tests/packed.c compares both versions, and real x86 instructions.
#include <arm_neon.h>
I uint8x16_t vb(Xmm a) { return vld1q_u8(a.b); }
I Xmm vx(uint8x16_t v, int n) { Xmm r; if (n == 8) v = vcombine_u8(vget_low_u8(v), vdup_n_u8(0)); vst1q_u8(r.b, v); return r; }
#define V2(name, s, op) I Xmm name(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_##s(op(vreinterpretq_##s##_u8(vb(a)), vreinterpretq_##s##_u8(vb(b)))), n); }
#define VB(name, op) I Xmm name(Xmm a, Xmm b, int n) { return vx(op(vb(a), vb(b)), n); }
#define VC(name, s, r, op) I Xmm name(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_##r(op(vreinterpretq_##s##_u8(vb(a)), vreinterpretq_##s##_u8(vb(b)))), n); }
V2(paddsw, s16, vqaddq_s16) V2(psubsw, s16, vqsubq_s16) V2(paddw, u16, vaddq_u16) V2(psubw, u16, vsubq_u16) V2(paddd, u32, vaddq_u32) V2(psubd, u32, vsubq_u32) V2(paddq, u64, vaddq_u64)
VB(paddb, vaddq_u8) VB(psubb, vsubq_u8) VB(paddusb, vqaddq_u8) VB(psubusb, vqsubq_u8) VB(pminub, vminq_u8) VB(pmaxub, vmaxq_u8) VB(pcmpeqb, vceqq_u8) VB(pand, vandq_u8) VB(por, vorrq_u8) VB(pxor, veorq_u8)
V2(paddusw, u16, vqaddq_u16) V2(psubusw, u16, vqsubq_u16) V2(pcmpeqw, u16, vceqq_u16) V2(pcmpeqd, u32, vceqq_u32) V2(pminsw, s16, vminq_s16) V2(pmaxsw, s16, vmaxq_s16) V2(pmullw, u16, vmulq_u16)
I Xmm pcmpgtb(Xmm a, Xmm b, int n) { return vx(vcgtq_s8(vreinterpretq_s8_u8(vb(a)), vreinterpretq_s8_u8(vb(b))), n); } VC(pcmpgtw, s16, u16, vcgtq_s16) VC(pcmpgtd, s32, u32, vcgtq_s32)
I Xmm pandn(Xmm a, Xmm b, int n) { return vx(vbicq_u8(vb(b), vb(a)), n); }
#define S16(a) vreinterpretq_s16_u8(vb(a))
#define U16(a) vreinterpretq_u16_u8(vb(a))
I Xmm pmulhw(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_s16(vuzp2q_s16(vreinterpretq_s16_s32(vmull_s16(vget_low_s16(S16(a)), vget_low_s16(S16(b)))), vreinterpretq_s16_s32(vmull_high_s16(S16(a), S16(b))))), n); }
I Xmm pmulhuw(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_u16(vuzp2q_u16(vreinterpretq_u16_u32(vmull_u16(vget_low_u16(U16(a)), vget_low_u16(U16(b)))), vreinterpretq_u16_u32(vmull_high_u16(U16(a), U16(b))))), n); }
I Xmm pmaddwd(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_s32(vpaddq_s32(vmull_s16(vget_low_s16(S16(a)), vget_low_s16(S16(b))), vmull_high_s16(S16(a), S16(b)))), n); }
I Xmm pmuludq(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_u64(vmull_u32(vmovn_u64(vreinterpretq_u64_u8(vb(a))), vmovn_u64(vreinterpretq_u64_u8(vb(b))))), n); }
// Shifts: a count past the element's width gives 0, or copies of the sign.
#define SHIFT(name, s, e, bits, expr) I Xmm name(Xmm a, Xmm b, int n) { u64 k = b.q[0]; expr return vx(vreinterpretq_u8_##s(vshlq_##s(vreinterpretq_##s##_u8(vb(a)), vdupq_n_##e((e##_t_)k))), n); }
typedef s16 s16_t_; typedef s32 s32_t_; typedef s64 s64_t_;
#define ZERO(bits) if (k > bits - 1) return (Xmm){{0}};
SHIFT(psllw, u16, s16, 16, ZERO(16)) SHIFT(psrlw, u16, s16, 16, ZERO(16) k = -k;) SHIFT(psraw, s16, s16, 16, if (k > 15) k = 15; k = -k;)
SHIFT(pslld, u32, s32, 32, ZERO(32)) SHIFT(psrld, u32, s32, 32, ZERO(32) k = -k;) SHIFT(psrad, s32, s32, 32, if (k > 31) k = 31; k = -k;)
SHIFT(psllq, u64, s64, 64, ZERO(64)) SHIFT(psrlq, u64, s64, 64, ZERO(64) k = -k;)
I Xmm psrldq(Xmm a, Xmm b, int n) { if (b.u[0] > 15) return (Xmm){{0}}; unsigned __int128 v; memcpy(&v, &a, 16); v >>= 8 * b.u[0]; memcpy(&a, &v, 16); return a; }
I Xmm pslldq(Xmm a, Xmm b, int n) { if (b.u[0] > 15) return (Xmm){{0}}; unsigned __int128 v; memcpy(&v, &a, 16); v <<= 8 * b.u[0]; memcpy(&a, &v, 16); return a; }
// With 8-byte operands the upper half's elements are the upper half of the low 8 bytes.
#define UNPACK(name, s) I Xmm punpckl##name(Xmm a, Xmm b, int n) { return vx(vreinterpretq_u8_##s(vzip1q_##s(vreinterpretq_##s##_u8(vb(a)), vreinterpretq_##s##_u8(vb(b)))), n); } \
  I Xmm punpckh##name(Xmm a, Xmm b, int n) { uint8x16_t v; if (n == 8) { v = vreinterpretq_u8_##s(vzip1q_##s(vreinterpretq_##s##_u8(vb(a)), vreinterpretq_##s##_u8(vb(b)))); v = vextq_u8(v, v, 8); } else v = vreinterpretq_u8_##s(vzip2q_##s(vreinterpretq_##s##_u8(vb(a)), vreinterpretq_##s##_u8(vb(b)))); return vx(v, n); }
#define vreinterpretq_u8_u8(v) (v)
UNPACK(bw, u8) UNPACK(wd, u16) UNPACK(dq, u32) UNPACK(qdq, u64)
I uint8x16_t lows(Xmm a, Xmm b) { return vcombine_u8(vget_low_u8(vb(a)), vget_low_u8(vb(b))); }
#define NARROW(name, s, lo, hi, cast) I Xmm name(Xmm a, Xmm b, int n) { if (n == 8) return vx(cast(vcombine_##lo(hi(vreinterpretq_##s##_u8(lows(a, b))), vdup_n_##lo(0))), 16); return vx(cast(vcombine_##lo(hi(vreinterpretq_##s##_u8(vb(a))), hi(vreinterpretq_##s##_u8(vb(b))))), 16); }
NARROW(packuswb, s16, u8, vqmovun_s16, ) NARROW(packsswb, s16, s8, vqmovn_s16, vreinterpretq_u8_s8) NARROW(packssdw, s32, s16, vqmovn_s32, vreinterpretq_u8_s16)
