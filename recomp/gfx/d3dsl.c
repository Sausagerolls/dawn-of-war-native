#include "d3dsl.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
const char sl_prelude[] =
  "#include <metal_stdlib>\nusing namespace metal;\n"
  "struct SlState { float2 half_pixel; int alpha_func; float alpha_ref; float4 fog; float4 fog_range; };\n"
  "struct Vary { float4 pos [[position]]; float4 c0 [[user(c0)]]; float4 c1 [[user(c1)]]; float4 fog [[user(fog)]];\n"
  " float4 t0 [[user(t0)]]; float4 t1 [[user(t1)]]; float4 t2 [[user(t2)]]; float4 t3 [[user(t3)]]; float4 t4 [[user(t4)]];\n"
  " float4 t5 [[user(t5)]]; float4 t6 [[user(t6)]]; float4 t7 [[user(t7)]]; float4 t8 [[user(t8)]]; float4 t9 [[user(t9)]]; };\n"
  "static inline float sl_rcp(float v) { return v == 0 ? FLT_MAX : 1 / v; }\n"
  "static inline float sl_rsq(float v) { return v == 0 ? FLT_MAX : rsqrt(abs(v)); }\n"
  "static inline float sl_log(float v) { return v == 0 ? -FLT_MAX : log2(abs(v)); }\n"
  "static inline float4 sl_nrm(float4 v) { return v * sl_rsq(dot(v.xyz, v.xyz)); }\n"
  "static inline float4 sl_lit(float4 v) { float p = clamp(v.w, -127.9961f, 127.9961f); return float4(1, max(v.x, 0.0f), v.x > 0 && v.y > 0 ? pow(v.y, p) : 0, 1); }\n"
  "static inline bool sl_alpha(float a, constant SlState &s) { switch (s.alpha_func) { case 1: return false; case 2: return a < s.alpha_ref; case 3: return a == s.alpha_ref;\n"
  " case 4: return a <= s.alpha_ref; case 5: return a > s.alpha_ref; case 6: return a != s.alpha_ref; case 7: return a >= s.alpha_ref; default: return true; } }\n"
  // fog.w: 0 none, 8 worked out for each vertex, else a formula (1 exp, 2 exp2, 3 linear) on the depth, plus 4 when the distance is used instead
  "static inline float4 sl_fog(float4 v, Vary in, constant SlState &s) { int m = int(s.fog.w); if (!m) return v; float d = m & 4 ? 1 / in.pos.w : in.pos.z, k = s.fog_range.z * d, f = m == 8 ? in.fog.x : (m & 3) == 3 ? (s.fog_range.y - d) / (s.fog_range.y - s.fog_range.x) : (m & 3) == 1 ? exp(-k) : exp(-k * k);\n"
  " return float4(mix(s.fog.xyz, v.xyz, saturate(f)), v.w); }\n"
  "#define sl_bits(v) as_type<float>(v)\n#define sl_lt(a, b) float4((a) < (b))\n#define sl_ge(a, b) float4((a) >= (b))\n#define sl_cmp(a, b, c) select(c, b, (a) >= 0)\n#define sl_neg(v) any((v) < 0)\n#define sl_bool(n) (cb[n] != 0)\n"
  "#define sl_tex(n, p) tex##n.sample(smp##n, p)\n#define sl_lod(n, p, l) tex##n.sample(smp##n, p, level(l))\n#define sl_bias(n, p, l) tex##n.sample(smp##n, p, bias(l))\n";
const char sl_prelude_gl[] =
  "#version 300 es\nprecision highp float; precision highp int; precision highp sampler2D; precision highp sampler3D; precision highp samplerCube;\n"
  "#define float4 vec4\n#define float3 vec3\n#define float2 vec2\n#define int4 ivec4\n#define saturate(v) clamp(v, 0.0, 1.0)\n#define rint roundEven\n#define dfdx dFdx\n#define dfdy dFdy\n#define discard_fragment() discard\n"
  "#define sl_bits(v) uintBitsToFloat(v)\n#define sl_lt(a, b) vec4(lessThan(a, b))\n#define sl_ge(a, b) vec4(greaterThanEqual(a, b))\n#define sl_neg(v) any(lessThan(v, vec3(0.0)))\n#define sl_bool(n) (cb[(n) >> 2][(n) & 3] != 0u)\n"
  "#define sl_tex(n, p) texture(n, p)\n#define sl_lod(n, p, l) textureLod(n, p, l)\n#define sl_bias(n, p, l) texture(n, p, l)\n"
  "vec4 sl_cmp(vec4 a, vec4 b, vec4 c) { return mix(c, b, greaterThanEqual(a, vec4(0.0))); }\n"
  "float sl_rcp(float v) { return v == 0.0 ? 3.4e38 : 1.0 / v; }\nfloat sl_rsq(float v) { return v == 0.0 ? 3.4e38 : inversesqrt(abs(v)); }\nfloat sl_log(float v) { return v == 0.0 ? -3.4e38 : log2(abs(v)); }\n"
  "vec4 sl_nrm(vec4 v) { return v * sl_rsq(dot(v.xyz, v.xyz)); }\n"
  "vec4 sl_lit(vec4 v) { float p = clamp(v.w, -127.9961, 127.9961); return vec4(1.0, max(v.x, 0.0), v.x > 0.0 && v.y > 0.0 ? pow(v.y, p) : 0.0, 1.0); }\n"
  "bool sl_alpha(float a, vec4 s) { int f = int(s.z); return f == 1 ? false : f == 2 ? a < s.w : f == 3 ? abs(a - s.w) < 0.002 : f == 4 ? a <= s.w : f == 5 ? a > s.w : f == 6 ? abs(a - s.w) >= 0.002 : f == 7 ? a >= s.w : true; }\n";
enum { TEMP, INPUT, CONST, ADDR, RAST, ATTR, OUT, CONSTI, COLOR, DEPTH, SAMPLER, BOOL = 14, LOOP = 15 };
typedef struct { char *out; size_t n, cap; SlInfo *in; int pixel, major; const char *i, *o; char vary_in[16][8], vary_out[16][8]; uint32_t defs[8], idefs; int gl, relc; uint32_t defv[256][4]; } Ctx;
static void put(Ctx *c, const char *f, ...) { va_list v; va_start(v, f); int k = vsnprintf(c->out + c->n, c->n < c->cap ? c->cap - c->n : 0, f, v); va_end(v); c->n += k; if (c->n >= c->cap) { c->n = c->cap - 1; snprintf(c->in->error, 128, "shader text too long"); } }
static void fail(Ctx *c, const char *w, unsigned v) { if (!c->in->error[0]) snprintf(c->in->error, 128, "%s %u", w, v); }
static int type_of(uint32_t t) { return (t >> 28 & 7) | (t >> 8 & 24); }
static int linkage(Ctx *c, int usage, int index, char *o) {
  switch (usage) { case 0: case 9: if (index) break; strcpy(o, "pos"); return 1; case 4: strcpy(o, "psize"); return 1; case 5: if (index > 9) break; sprintf(o, "t%d", index); return 1; case 10: if (index > 1) break; sprintf(o, "c%d", index); return 1; case 11: strcpy(o, "fog"); return 1; }
  fail(c, "unsupported varying", usage * 16 + index); return 0;
}
// `rel` is the address token that follows a relative source.
static int any_def(const Ctx *c) { for (int k = 0; k < 8; k++) if (c->defs[k]) return 1; return 0; }
// An indexed constant read sees the shader's own def constants, as Direct3D loads them into the constant registers; particle
// shaders look up their corner and random tables this way.
static void rel_helper(Ctx *c) {
  if (!c->relc || !any_def(c)) return;
  put(c, c->gl ? "vec4 sl_crel(int i) {\n  switch (i) {\n" : "static float4 sl_crel(constant float4 *c, int i) {\n  switch (i) {\n");
  for (int n = 0; n < 256; n++) if (c->defs[n >> 5] >> (n & 31) & 1) { put(c, "  case %d: return %s(", n, c->gl ? "vec4" : "float4"); for (int k = 0; k < 4; k++) put(c, "%ssl_bits(0x%08xu)", k ? ", " : "", c->defv[n][k]); put(c, ");\n"); }
  put(c, "  default: return c[i];\n  }\n}\n");
}
static void src(Ctx *c, char *o, uint32_t t, uint32_t rel) {
  int ty = type_of(t), n = t & 0x7ff; char b[96]; static const char xyzw[] = "xyzw";
  switch (ty) {
    case TEMP: sprintf(b, "r%d", n); break;
    case INPUT: if (t & 0x2000 && c->pixel && c->major == 3 && type_of(rel) == LOOP) { sprintf(b, "av[clamp(aL + %d, 0, 15)]", n); break; } if (!c->pixel) sprintf(b, "v%d", n); else if (c->major < 3) sprintf(b, "%sc%d", c->i, n); else sprintf(b, "%s%s", c->i, c->vary_in[n & 15]); break;
    case CONST:
      if (t & 0x2000) { char x = rel ? xyzw[rel >> 16 & 3] : 'x'; const char *f = !any_def(c) ? "c[" : c->gl ? "sl_crel(" : "sl_crel(c, ", *e = any_def(c) ? ")" : "]"; if (rel && type_of(rel) == LOOP) sprintf(b, "%sclamp(aL + %d, 0, 255)%s", f, n, e); else sprintf(b, "%sclamp(a0.%c + %d, 0, 255)%s", f, x, n, e); }
      else if (c->defs[n >> 5 & 7] >> (n & 31) & 1) sprintf(b, "k%d", n); else sprintf(b, "c[%d]", n);
      break;
    case ADDR: if (c->pixel && c->major == 1) sprintf(b, "p%d", n); else if (c->pixel) sprintf(b, "%st%d", c->i, n); else { fail(c, "address register as source", n); return; } break;
    default: fail(c, "source register type", ty); return;
  }
  if (t & 0x2000 && ty != CONST && !(ty == INPUT && c->pixel && type_of(rel) == LOOP)) fail(c, "relative register type", ty);
  char s[8]; for (int k = 0; k < 4; k++) s[k] = xyzw[t >> (16 + 2 * k) & 3]; s[4] = 0;
  char e[128]; if (strcmp(s, "xyzw")) sprintf(e, "%s.%s", b, s); else strcpy(e, b);
  switch (t >> 24 & 15) { case 0: strcpy(o, e); break; case 1: sprintf(o, "(-%s)", e); break; case 2: sprintf(o, "(%s - 0.5)", e); break; case 3: sprintf(o, "(0.5 - %s)", e); break; case 4: sprintf(o, "(%s * 2.0 - 1.0)", e); break; case 5: sprintf(o, "(1.0 - %s * 2.0)", e); break; case 6: sprintf(o, "(1.0 - %s)", e); break; case 7: sprintf(o, "(%s * 2.0)", e); break; case 8: sprintf(o, "(%s * -2.0)", e); break;
    case 9: sprintf(o, "(%s / %s.z)", e, b); break; case 10: sprintf(o, "(%s / %s.w)", e, b); break; case 11: sprintf(o, "abs(%s)", e); break; case 12: sprintf(o, "(-abs(%s))", e); break; default: fail(c, "source modifier", t >> 24 & 15); }
}
static void dst(Ctx *c, uint32_t t, const char *value) {
  int ty = type_of(t), n = t & 0x7ff; char b[32];
  switch (ty) {
    case TEMP: sprintf(b, "r%d", n); break; case ADDR: if (c->pixel) sprintf(b, "p%d", n); else strcpy(b, "a0"); break;
    case RAST: sprintf(b, "%s%s", n < 2 ? c->o : "", n == 0 ? "pos" : n == 1 ? "fog" : "psize"); break; case ATTR: sprintf(b, "%sc%d", c->o, n); break;
    case OUT: if (c->major < 3) sprintf(b, "%st%d", c->o, n); else sprintf(b, "%s%s", strcmp(c->vary_out[n & 15], "psize") ? c->o : "", c->vary_out[n & 15]); break;
    case COLOR: sprintf(b, "%so%d", c->o, n); break; case DEPTH: put(c, "  %s = (%s).x;\n", *c->o == 'v' ? "gl_FragDepth" : "o.depth", value); return;
    default: fail(c, "destination register type", ty); return;
  }
  char m[6]; int k = 0; for (int i = 0; i < 4; i++) if (t >> (16 + i) & 1) m[k++] = "xyzw"[i]; m[k] = 0; if (!k) return;
  int sat = t >> 20 & 1; char scaled[700]; int shift = t >> 24 & 15; if (shift) { snprintf(scaled, sizeof scaled, "(%s) * %s", value, shift == 1 ? "2.0" : shift == 2 ? "4.0" : shift == 3 ? "8.0" : shift == 13 ? "0.125" : shift == 14 ? "0.25" : "0.5"); value = scaled; }
  if (ty == RAST && n) strcpy(m, "x");                       // fog and point size are scalars whatever the mask says
  put(c, sat ? "  %s.%s = saturate(%s).%s;\n" : "  %s.%s = (%s).%s;\n", b, m, value, m);
}
// Shader model 1 instructions do not hold their length: operands are the tokens with the top bit set.
static int length_at(const uint32_t *w, size_t i, size_t words, int major) {
  uint32_t t = w[i], op = t & 0xffff; if (major > 1) return t >> 24 & 15; if (op == 81 || op == 48) return 5; if (op == 31) return 2;
  int n = 0; while (i + 1 + n < words && w[i + 1 + n] >> 31) n++; return n;
}
static size_t translate(const uint32_t *w, size_t words, const char *name, uint32_t ints, char *out, size_t cap, SlInfo *info, int gl, uint32_t bgra) {
  memset(info, 0, sizeof *info); Ctx x = {.out = out, .cap = cap, .in = info, .gl = gl, .i = gl ? "v_" : "in.", .o = gl ? "v_" : "o."}, *c = &x;
  c->pixel = info->pixel = w[0] >> 16 == 0xffff; c->major = info->major = w[0] >> 8 & 255; int old = c->major == 1 && c->pixel, v14 = old && (w[0] & 255) >= 4; if (c->major < 1 || c->major > 3) { fail(c, "shader model", c->major); return 0; }
  uint32_t temps = 0, colors = 0; int depth = 0, indexed = 0;
  // First pass: declarations, constants and which registers exist.
  for (size_t i = 1; i < words && w[i] != 0xffff;) {
    uint32_t t = w[i], op = t & 0xffff; if (op == 0xfffe) { i += 1 + (t >> 16 & 0x7fff); continue; } int len = length_at(w, i, words, c->major); if (i + len >= words) { fail(c, "truncated at", (unsigned)i); return 0; }
    if (op == 31) {
      uint32_t d = w[i + 1], r = w[i + 2]; int ty = type_of(r), n = r & 0x7ff;
      if (ty == SAMPLER) info->sampler[n & 15] = d >> 27 & 15;
      else if (ty == INPUT && !c->pixel) { if (info->input_count == 16) { fail(c, "too many inputs", 16); return 0; } info->input[info->input_count++] = (SlInput){n, d & 31, d >> 16 & 15}; }
      else if (ty == INPUT && c->major == 3) linkage(c, d & 31, d >> 16 & 15, c->vary_in[n & 15]);
      else if (ty == OUT && c->major == 3) linkage(c, d & 31, d >> 16 & 15, c->vary_out[n & 15]);
    } else if (op == 81) { uint32_t n = w[i + 1] & 0x7ff; if (n < 256) { c->defs[n >> 5] |= 1u << (n & 31); memcpy(c->defv[n], w + i + 2, 16); } }
    else if (op == 48) c->idefs |= 1u << (w[i + 1] & 15);
    else for (int k = 1; k <= len; k++) { int ty = type_of(w[i + k]), n = w[i + k] & 0x7ff; if (!(w[i + k] >> 31)) continue; if (ty == INPUT && w[i + k] & 0x2000) indexed = 1; if (ty == CONST && w[i + k] & 0x2000) c->relc = 1; if (ty == TEMP) temps |= 1u << (n & 31); if (ty == CONST && (w[i + k] & 0x2000 || n > 255 || !(c->defs[n >> 5] >> (n & 31) & 1))) { int top = w[i + k] & 0x2000 ? 256 : n + 1; if (top > info->float_count) info->float_count = top; } if (k == 1 && ty == COLOR) colors |= 1u << n; if (k == 1 && ty == DEPTH) depth = 1; }
    if (old && op >= 66 && op <= 79 && len) { int n = w[i + 1] & 15; if (!info->sampler[n]) info->sampler[n] = op == 74 || op == 76 || op == 77 ? 3 : 2; }   // the model does not say which kind of texture
    i += 1 + len;
  }
  if (old) temps |= 1;
  if (gl) {
    static const char *const vary[] = {"c0", "c1", "fog", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9"};
    if (c->pixel) put(c, "#define state p_state\n#define cb p_cb\n#define ci p_ci\n#define c p_c\n");
    put(c, "layout(std140) uniform %s { vec4 state; uvec4 cb[4]; ivec4 ci[16]; vec4 c[%d]; };\n", c->pixel ? "PixelBlock" : "VertexBlock", info->float_count ? info->float_count : 1);
    for (int k = 0; k < 13; k++) put(c, "%s vec4 v_%s;\n", c->pixel ? "in" : "out", vary[k]);
    for (int k = 0; k < 16; k++) if (info->sampler[k]) put(c, "uniform sampler%s tex%d;\n", info->sampler[k] == 3 ? "Cube" : info->sampler[k] == 4 ? "3D" : "2D", k);
    if (c->pixel) { for (int k = 0; k < 4; k++) if (colors >> k & 1 || !k) put(c, "layout(location = %d) out vec4 v_o%d;\n", k, k); }
    else for (int k = 0; k < info->input_count; k++) put(c, "layout(location = %d) in vec4 a_v%d;\n", info->input[k].reg, info->input[k].reg);
    rel_helper(c);
    put(c, "void main() {\n");
    if (c->pixel) { put(c, "  vec4 v_pos = gl_FragCoord;%s\n", depth ? " gl_FragDepth = 0.0;" : ""); for (int k = 0; k < 4; k++) if (colors >> k & 1 || !k) put(c, "  v_o%d = vec4(0);\n", k); }
    else { put(c, "  vec4 v_pos = vec4(0); ivec4 a0 = ivec4(0); vec4 psize = vec4(1);\n"); for (int k = 0; k < 13; k++) put(c, "  v_%s = vec4(0);\n", vary[k]); for (int k = 0; k < info->input_count; k++) put(c, "  vec4 v%d = a_v%d%s;\n", info->input[k].reg, info->input[k].reg, bgra >> info->input[k].reg & 1 ? ".bgra" : ""); }
  } else {
    rel_helper(c);
    if (c->pixel) { put(c, "struct %s_out {", name); for (int k = 0; k < 4; k++) if (colors >> k & 1 || !k) put(c, " float4 o%d [[color(%d)]];", k, k); if (depth) put(c, " float depth [[depth(any)]];"); put(c, " };\nfragment %s_out %s(Vary in [[stage_in]]", name, name); }
    else { put(c, "struct %s_in {", name); for (int k = 0; k < info->input_count; k++) put(c, " %s v%d [[attribute(%d)]];", ints >> info->input[k].reg & 1 ? (ints >> (info->input[k].reg + 16) & 1 ? "int4" : "uint4") : "float4", info->input[k].reg, info->input[k].reg); if (!info->input_count) put(c, " float4 none [[attribute(0)]];"); put(c, " };\nvertex Vary %s(%s_in in [[stage_in]]", name, name); }
    put(c, ", constant float4 *c [[buffer(16)]], constant int4 *ci [[buffer(17)]], constant uint *cb [[buffer(18)]], constant SlState &state [[buffer(19)]]");
    for (int k = 0; k < 16; k++) if (info->sampler[k]) put(c, ", texture%s<float> tex%d [[texture(%d)]], sampler smp%d [[sampler(%d)]]", info->sampler[k] == 3 ? "cube" : info->sampler[k] == 4 ? "3d" : "2d", k, k, k, k);
    if (c->pixel) put(c, ") {\n  %s_out o; o.o0 = 0;%s\n", name, depth ? " o.depth = 0;" : ""); else put(c, ") {\n  Vary o = {}; o.fog = 1; int4 a0 = 0; float4 psize = 1;\n");
    if (c->pixel) { for (int k = 1; k < 4; k++) if (colors >> k & 1) put(c, "  o.o%d = 0;\n", k); }
    else for (int k = 0; k < info->input_count; k++) put(c, "  float4 v%d = float4(in.v%d);\n", info->input[k].reg, info->input[k].reg);
  }
  for (int k = 0; k < 32; k++) if (temps >> k & 1) put(c, "  float4 r%d = float4(0);\n", k);
  if (old) for (int k = 0; k < (v14 ? 6 : 4); k++) put(c, "  float4 p%d = %st%d;\n", k, c->i, k);
  if (indexed && c->pixel) { put(c, "  float4 av[16];\n"); for (int k = 0; k < 16; k++) { if (c->vary_in[k][0]) put(c, "  av[%d] = %s%s;\n", k, c->i, c->vary_in[k]); else put(c, "  av[%d] = float4(0);\n", k); } }
  int level = 0; char row[160] = "";
  for (size_t i = 1; i < words && w[i] != 0xffff;) {
    uint32_t t = w[i], op = t & 0xffff; if (op == 0xfffe) { i += 1 + (t >> 16 & 0x7fff); continue; } int len = length_at(w, i, words, c->major), ctl = c->major > 1 ? t >> 16 & 255 : 0; const uint32_t *a = w + i + 1; i += 1 + len;
    char s[3][160] = {"", "", ""}, e[640] = ""; uint32_t d = len ? a[0] : 0;
    if (op == 31 || op == 0 || op == 0xfffd) continue;
    if (op == 81) { float f[4]; memcpy(f, a + 1, 16); put(c, "  const float4 k%d = float4(", d & 0x7ff); for (int k = 0; k < 4; k++) put(c, "%ssl_bits(0x%08xu)", k ? ", " : "", a[1 + k]); put(c, ");\n"); (void)f; continue; }
    if (op == 48) { put(c, "  const int4 ki%d = int4(%d, %d, %d, %d);\n", d & 15, (int)a[1], (int)a[2], (int)a[3], (int)a[4]); continue; }
    if (op == 38) { int n = d & 15; put(c, "  for (int n%d = 0; n%d < %s%d%s.x; n%d++) {\n", level, level, c->idefs >> n & 1 ? "ki" : "ci[", n, c->idefs >> n & 1 ? "" : "]", level); level++; continue; }
    if (op == 27) { int n = a[1] & 15, own = c->idefs >> n & 1; char q[16]; sprintf(q, own ? "ki%d" : "ci[%d]", n); put(c, "  for (int n%d = 0, aL = %s.y; n%d < %s.x; n%d++, aL += %s.z) {\n", level, q, level, q, level, q); level++; continue; }
    if (op == 44) { put(c, "  break;\n"); continue; }
    if (op == 41 || op == 45) { static const char *const how[] = {"!=", ">", "==", ">=", "<", "!=", "<=", "!="}; char p[2][160]; src(c, p[0], a[0], 0); src(c, p[1], a[1], 0); put(c, "  if ((%s).x %s (%s).x) %s\n", p[0], how[ctl & 7], p[1], op == 41 ? "{" : "break;"); continue; }
    if (op == 29 || op == 39) { level--; put(c, "  }\n"); continue; }
    if (op == 40) { if (type_of(d) != BOOL) fail(c, "if on register type", type_of(d)); put(c, "  if (%ssl_bool(%d)) {\n", (d >> 24 & 15) == 13 ? "!" : "", d & 0x7ff); continue; }
    if (op == 42) { put(c, "  } else {\n"); continue; } if (op == 43) { put(c, "  }\n"); continue; }
    if (op == 65) { char v[64]; if (type_of(d) == TEMP) sprintf(v, "r%d", d & 0x7ff); else if (c->major < 3) sprintf(v, "%st%d", c->i, d & 0x7ff); else sprintf(v, "%s%s", c->i, c->vary_in[d & 15]); put(c, "  if (sl_neg(%s.xyz)) discard_fragment();\n", v); continue; }
    for (int k = 1, q = 0; k < len && q < 3; k++, q++) { uint32_t v = a[k], rel = 0; if (v & 0x2000 && c->major > 1) rel = a[++k]; if (type_of(v) == SAMPLER) sprintf(s[q], "%d", v & 15); else src(c, s[q], v, rel); }
#define E(...) snprintf(e, sizeof e, __VA_ARGS__)
    switch (op) {
      case 1: if (!c->pixel && type_of(d) == ADDR) E("int4(floor(%s))", s[0]); else E("%s", s[0]); break;
      case 17: E("float4(1.0, %s.y * %s.y, %s.z, %s.w)", s[0], s[1], s[0], s[1]); break; case 78: E("float4(exp2(floor(%s.x)), fract(%s.x), exp2(%s.x), 1.0)", s[0], s[0], s[0]); break; case 79: E("float4(sl_log(%s.x))", s[0]); break;
      case 20: case 21: case 22: case 23: case 24: { // matrix products: the second operand names the first of several constants
        uint32_t m = a[2], rel = m & 0x2000 && c->major > 1 ? a[3] : 0; int rows = op == 20 || op == 22 ? 4 : op == 24 ? 2 : 3, wide = op == 20 || op == 21; char q[4][160] = {"0.0", "0.0", "0.0", "0.0"}; if (op == 22) rows = 4; if (op == 20) rows = 4;
        for (int k = 0; k < rows; k++) { char g[160]; src(c, g, m + k, rel); snprintf(q[k], sizeof q[k], wide ? "dot(%s, %s)" : "dot(%s.xyz, %s.xyz)", s[0], g); } E("float4(%s, %s, %s, %s)", q[0], q[1], q[2], q[3]); break; }
      case 64: if (len > 1) E("%s", s[0]); else E("saturate(p%d)", d & 7); break;
      case 80: E("sl_cmp(0.5 - %s, %s, %s)", s[0], s[2], s[1]); break; case 2: E("%s + %s", s[0], s[1]); break; case 3: E("%s - %s", s[0], s[1]); break; case 4: E("%s * %s + %s", s[0], s[1], s[2]); break; case 5: E("%s * %s", s[0], s[1]); break;
      case 6: E("float4(sl_rcp(%s.x))", s[0]); break; case 7: E("float4(sl_rsq(%s.x))", s[0]); break; case 8: E("float4(dot(%s.xyz, %s.xyz))", s[0], s[1]); break; case 9: E("float4(dot(%s, %s))", s[0], s[1]); break;
      case 10: E("min(%s, %s)", s[0], s[1]); break; case 11: E("max(%s, %s)", s[0], s[1]); break; case 12: E("sl_lt(%s, %s)", s[0], s[1]); break; case 13: E("sl_ge(%s, %s)", s[0], s[1]); break;
      case 14: E("float4(exp2(%s.x))", s[0]); break; case 15: E("float4(sl_log(%s.x))", s[0]); break; case 16: E("sl_lit(%s)", s[0]); break; case 18: E("mix(%s, %s, %s)", s[2], s[1], s[0]); break; case 19: E("fract(%s)", s[0]); break;
      case 32: E("float4(pow(abs(%s.x), %s.x))", s[0], s[1]); break; case 33: E("float4(cross(%s.xyz, %s.xyz), 0)", s[0], s[1]); break; case 35: E("abs(%s)", s[0]); break; case 36: E("sl_nrm(%s)", s[0]); break;
      case 37: E("float4(cos(%s.x), sin(%s.x), 0, 0)", s[0], s[0]); break; case 46: E("int4(rint(%s))", s[0]); break; case 88: E("sl_cmp(%s, %s, %s)", s[0], s[1], s[2]); break; case 90: E("float4(dot(%s.xy, %s.xy) + %s.x)", s[0], s[1], s[2]); break;
      case 91: E("dfdx(%s)", s[0]); break; case 92: E("dfdy(%s)", s[0]); break;
      case 67: case 68: E("sl_tex(%s%d, p%d.xy)", gl ? "tex" : "", d & 7, d & 7); break; // the bump offset itself is left out
      case 69: E("sl_tex(%s%d, %s.wx)", gl ? "tex" : "", d & 7, s[0]); break; case 70: E("sl_tex(%s%d, %s.yz)", gl ? "tex" : "", d & 7, s[0]); break;
      case 71: case 73: { char v[64]; snprintf(v, sizeof v, "%sdot(p%d.xyz, ", row[0] ? ", " : "", d & 7); size_t z = strlen(row); snprintf(row + z, sizeof row - z, "%s%s.xyz)", v, s[0]); continue; }
      case 72: E("sl_tex(%s%d, float2(%s, dot(p%d.xyz, %s.xyz)))", gl ? "tex" : "", d & 7, row, d & 7, s[0]); row[0] = 0; break;
      case 74: E("sl_tex(%s%d, float3(%s, dot(p%d.xyz, %s.xyz)))", gl ? "tex" : "", d & 7, row, d & 7, s[0]); row[0] = 0; break;
      case 66: case 95: {
        if (old) { if (v14) E("sl_tex(%s%d, (%s).xy)", gl ? "tex" : "", d & 7, s[0]); else E("sl_tex(%s%d, p%d.xy)", gl ? "tex" : "", d & 7, d & 7); break; }
        int n = a[2] & 15, k = info->sampler[n]; const char *sw = k == 2 ? "xy" : "xyz"; if (!k) { fail(c, "undeclared sampler", n); break; }
        if (op == 95) E("sl_lod(%s%d, (%s).%s, (%s).w)", gl ? "tex" : "", n, s[0], sw, s[0]);
        else if (!c->pixel) fail(c, "texld in vertex shader", n);
        else if (ctl & 1) E("sl_tex(%s%d, (%s).%s / (%s).w)", gl ? "tex" : "", n, s[0], sw, s[0]);
        else if (ctl & 2) E("sl_bias(%s%d, (%s).%s, (%s).w)", gl ? "tex" : "", n, s[0], sw, s[0]);
        else E("sl_tex(%s%d, (%s).%s)", gl ? "tex" : "", n, s[0], sw);
        break; }
      default: fail(c, "instruction", op);
    }
#undef E
    dst(c, d, e);
  }
  if (old) put(c, "  %so0 = r0;\n", c->o);
  if (gl) put(c, c->pixel ? "  if (!sl_alpha(v_o0.w, state)) discard;\n}\n" : "  v_pos.xy += vec2(state.x, -state.y) * v_pos.w;\n  gl_Position = vec4(v_pos.x, -v_pos.y, 2.0 * v_pos.z - v_pos.w, v_pos.w);\n}\n");
  else if (c->pixel) put(c, "%s  if (!sl_alpha(o.o0.w, state)) discard_fragment();\n  return o;\n}\n", c->major < 3 ? "  o.o0 = sl_fog(o.o0, in, state);\n" : "");
  else put(c, "  o.pos.xy += float2(state.half_pixel.x, -state.half_pixel.y) * o.pos.w;\n  return o;\n}\n");
  return info->error[0] ? 0 : c->n;
}

size_t sl_translate(const uint32_t *code, size_t words, const char *name, uint32_t ints, char *out, size_t cap, SlInfo *info) { return translate(code, words, name, ints, out, cap, info, 0, 0); }
size_t sl_translate_gl(const uint32_t *code, size_t words, uint32_t bgra, char *out, size_t cap, SlInfo *info) { return translate(code, words, "", 0, out, cap, info, 1, bgra); }
