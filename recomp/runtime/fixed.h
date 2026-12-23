// Direct3D 9's fixed pipeline: when a game binds no shader, one is written from the state that is set, with the same inputs,
// outputs and buffers as the translated shaders in d3dsl.c, so either kind of vertex shader works with either kind of pixel shader.
#pragma once
#include <stdarg.h>
enum { FX_LIGHT = 63, FX_VS = FX_LIGHT + 8 * 7, FX_PS = 27 };           // sizes of the constant blocks, in vectors
static char fx_text[1 << 16]; static size_t fx_n;
static void fx(const char *f, ...) { va_list v; va_start(v, f); fx_n += vsnprintf(fx_text + fx_n, sizeof fx_text - fx_n, f, v); va_end(v); if (fx_n >= sizeof fx_text) fx_n = sizeof fx_text - 1; }
#define FX_RS(n) cur[RS + (n)]
#define FX_TSS(s, n) cur[TSS + (s) * 33 + (n)]
static int fx_find(const Res *d, int usage, int index) { for (int i = 0; i < d->nel; i++) if (d->el[i].usage == usage && d->el[i].index == index) return i; return -1; }
static int fx_dims(int type) { static const u8 n[] = {1, 2, 3, 4, 4, 4, 2, 4, 4, 2, 4, 2, 4, 3, 3, 2, 4}; return type < 17 ? n[type] : 4; }
static int fx_stages(void) { int n = 0; while (n < 8 && FX_TSS(n, 1) > 1) n++; return n; }

// ---- vertices
typedef struct { u8 rhw, normal, col0, col1, light, unit, viewer, spec, weights, fog, range, src[4], lights[8], dims[8]; u16 tci[8]; } FxVs;
static void fx_vs_key(FxVs *k, const Res *d, int fixed_ps) {
  memset(k, 0, sizeof *k); k->rhw = fx_find(d, 9, 0) >= 0; k->normal = fx_find(d, 3, 0) >= 0; k->col0 = fx_find(d, 10, 0) >= 0; k->col1 = fx_find(d, 10, 1) >= 0;
  if (!k->rhw) {
    if (FX_RS(137)) { k->light = 1; k->spec = FX_RS(29) != 0; k->viewer = FX_RS(142) != 0; static const u8 from[] = {145, 148, 146, 147}; for (int i = 0; i < 4; i++) { u32 s = FX_RS(141) ? FX_RS(from[i]) : 0; k->src[i] = (s == 1 && k->col0) || (s == 2 && k->col1) ? s : 0; }
      for (int i = 0; i < 8; i++) if (cur[LIGHTON + i]) k->lights[i] = cur[LIGHTS + 26 * i]; }
    k->unit = FX_RS(143) != 0; if (fx_find(d, 1, 0) >= 0 && FX_RS(151) >= 1 && FX_RS(151) <= 3) k->weights = FX_RS(151);
    if (FX_RS(28) && !FX_RS(35)) { k->fog = FX_RS(140); k->range = FX_RS(48) != 0; }
  }
  int n = fixed_ps ? fx_stages() : 8;
  for (int i = 0; i < n; i++) { u32 t = FX_TSS(i, 11), e = fx_find(d, 5, t & 7); int mode = t >> 16; if (!mode && (s32)e < 0) continue; k->dims[i] = mode ? 3 : fx_dims(d->el[e].type); k->tci[i] = 0x8000 | (t & 7) | (mode & 7) << 3 | (k->rhw ? 0 : (FX_TSS(i, 24) & 0x107) << 6); }
}
static Res *fx_done(const void *key, size_t n, int kind) {
  static NSMutableDictionary *made[2]; NSMutableDictionary *m = made[kind == PSHADER]; if (!m) m = made[kind == PSHADER] = [NSMutableDictionary new]; NSData *k = [NSData dataWithBytes:key length:n]; Res *r = m[k]; if (r || !fx_n) return r;
  r = make(kind); r->text = strdup(fx_text); @synchronized(all) { r->type = next_id++; } m[k] = r; return r;
}
static Res *fixed_vs(const Res *d, int fixed_ps) {
  FxVs k; fx_vs_key(&k, d, fixed_ps); fx_n = 0; Res *r = fx_done(&k, sizeof k, VSHADER); if (r) return r; static const char *const xyzw[] = {"", "x", "xy", "xyz", "xyzw"};
  SlInfo info = {.major = 1, .float_count = FX_VS}; int reg = 0;
#define IN(u, i) (info.input[info.input_count++] = (SlInput){reg++, u, i})
  fx("struct m_in { float4 pos [[attribute(%d)]];", reg); IN(k.rhw ? 9 : 0, 0);
  if (k.normal) { fx(" float4 nrm [[attribute(%d)]];", reg); IN(3, 0); } if (k.weights) { fx(" float4 wgt [[attribute(%d)]];", reg); IN(1, 0); }
  if (k.col0) { fx(" float4 col0 [[attribute(%d)]];", reg); IN(10, 0); } if (k.col1) { fx(" float4 col1 [[attribute(%d)]];", reg); IN(10, 1); }
  int seen = 0; for (int i = 0; i < 8; i++) if (k.tci[i] && !(k.tci[i] >> 3 & 7) && !(seen >> (k.tci[i] & 7) & 1)) { int t = k.tci[i] & 7; seen |= 1 << t; fx(" float4 tex%d [[attribute(%d)]];", t, reg); IN(5, t); }
  fx(" };\nstatic float4 mul(float4 v, constant float4 *m) { return v.x * m[0] + v.y * m[1] + v.z * m[2] + v.w * m[3]; }\n"
     "vertex Vary m(m_in in [[stage_in]], constant float4 *c [[buffer(16)]], constant SlState &state [[buffer(19)]]) {\n  Vary o = {}; o.fog = 1; float3 p = 0, n = 0;\n");
  if (k.rhw) fx("  float w = in.pos.w == 0 ? 1 : 1 / in.pos.w; o.pos = float4((in.pos.x - c[61].x) / c[61].z * 2 - 1, 1 - (in.pos.y - c[61].y) / c[61].w * 2, (in.pos.z - c[62].x) / max(c[62].y - c[62].x, 1e-6), 1) * w;\n");
  else {
    if (k.weights) { fx("  float left = 1; float4 e = 0;\n"); for (int i = 0; i <= k.weights; i++) { if (i < k.weights) fx("  { float w = in.wgt[%d]; left -= w;", i); else fx("  { float w = left;"); fx(" e += w * mul(float4(in.pos.xyz, 1), c + %d);", 4 * i); if (k.normal) fx(" n += w * mul(float4(in.nrm.xyz, 0), c + %d).xyz;", 4 * i); fx(" }\n"); } }
    else { fx("  float4 e = mul(float4(in.pos.xyz, 1), c);\n"); if (k.normal) fx("  n = in.nrm.x * c[52].xyz + in.nrm.y * c[53].xyz + in.nrm.z * c[54].xyz;\n"); }
    fx("  p = e.xyz; o.pos = mul(e, c + 16);\n"); if (k.unit && k.normal) fx("  n = dot(n, n) > 0 ? normalize(n) : n;\n");
  }
  if (!k.light) fx("  o.c0 = %s; o.c1 = %s;\n", k.col0 ? "in.col0" : "float4(1)", k.col1 ? "in.col1" : "float4(0)");
  else {
    static const char *const mat[] = {"c[55]", "c[58]", "c[57]", "c[56]"}, *const name[] = {"md", "me", "ms", "ma"}; for (int i = 0; i < 4; i++) fx("  float4 %s = %s;\n", name[i], k.src[i] == 1 ? "in.col0" : k.src[i] == 2 ? "in.col1" : mat[i]);
    fx("  float3 amb = c[60].xyz, dif = 0, spc = 0;\n");
    if (k.spec) fx("  float3 eye = %s;\n", k.viewer ? "normalize(-p)" : "float3(0, 0, -1)");
    for (int i = 0; i < 8; i++) if (k.lights[i]) { int b = FX_LIGHT + 7 * i;
      if (k.lights[i] == 3) fx("  { float3 l = -c[%d].xyz; float a = 1;\n", b + 4);
      else { fx("  { float3 l = c[%d].xyz - p; float d = length(l), a = d <= c[%d].x ? 1 / max(c[%d].z + d * c[%d].w + d * d * c[%d].x, 1e-9) : 0; l /= max(d, 1e-9);\n", b + 3, b + 5, b + 5, b + 5, b + 6);
        if (k.lights[i] == 2) fx("    float s = dot(-l, c[%d].xyz); a *= s <= c[%d].z ? 0 : s >= c[%d].y ? 1 : pow(max((s - c[%d].z) / max(c[%d].y - c[%d].z, 1e-6), 0.0), c[%d].y);\n", b + 4, b + 6, b + 6, b + 6, b + 6, b + 6, b + 5); }
      fx("    float nl = max(dot(n, l), 0.0); amb += a * c[%d].xyz; dif += a * nl * c[%d].xyz;\n", b + 2, b);
      if (k.spec) fx("    float3 h = normalize(eye + l); float nh = dot(n, h); if (nl > 0 && nh > 0) spc += a * (c[59].x > 0 ? pow(nh, c[59].x) : 1) * c[%d].xyz;\n", b + 1);
      fx("  }\n"); }
    fx("  o.c0 = saturate(float4(me.xyz + ma.xyz * amb + md.xyz * dif, md.w)); o.c1 = saturate(float4(ms.xyz * spc, 0));\n");
  }
  if (k.fog) { fx("  { float d = %s;", k.range ? "length(p)" : "abs(p.z)"); fx(k.fog == 3 ? " o.fog = saturate((c[59].z - d) / (c[59].z - c[59].y)); }\n" : k.fog == 1 ? " o.fog = saturate(exp(-d * c[59].w)); }\n" : " o.fog = saturate(exp(-d * d * c[59].w * c[59].w)); }\n"); }
  else if (k.col1) fx("  o.fog = in.col1.w;\n");
  for (int i = 0; i < 8; i++) if (k.tci[i]) { int mode = k.tci[i] >> 3 & 7, f = k.tci[i] >> 6, count = f & 7, d = k.dims[i]; char in[80];
    // A short position gets a 1 after its last number, so that a matrix can move it.
    switch (mode) { case 0: snprintf(in, sizeof in, d == 4 ? "in.tex%d" : d == 3 ? "float4(in.tex%d.xyz, 1)" : d == 2 ? "float4(in.tex%d.xy, 1, 0)" : "float4(in.tex%d.x, 1, 0, 0)", k.tci[i] & 7); break; case 1: strcpy(in, "float4(n, 1)"); break; case 2: strcpy(in, "float4(p, 1)"); break;
      case 3: strcpy(in, "float4(reflect(normalize(p), n), 1)"); break; default: strcpy(in, "sphere(p, n)"); }
    if (mode > 3) fx("  { float3 r = reflect(normalize(p), n); float s = 2 * sqrt(r.x * r.x + r.y * r.y + (r.z - 1) * (r.z - 1)); float4 q = float4(r.x / s + 0.5, r.y / s + 0.5, 0, 1);"); else fx("  { float4 q = %s;", in);
    if (count) { fx(" q = mul(q, c + %d);", 20 + 4 * i); if (count < 4) fx(" q.w = %s;", f & 0x100 && count > 1 ? (count == 3 ? "q.z" : "q.y") : "1"); } else if (d < 4 || mode) fx(" q.w = 1;"); fx(" o.t%d = q; }\n", i); }
  fx("  o.pos.xy += float2(state.half_pixel.x, -state.half_pixel.y) * o.pos.w;\n  return o;\n}\n"); (void)xyzw;
  r = fx_done(&k, sizeof k, VSHADER); r->info = info; return r;
}
static void fx_mul(float *o, const float *a, const float *b) { float t[16]; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) t[4 * i + j] = a[4 * i] * b[j] + a[4 * i + 1] * b[4 + j] + a[4 * i + 2] * b[8 + j] + a[4 * i + 3] * b[12 + j]; memcpy(o, t, 64); }
static void fx_color(float *o, u32 v) { o[0] = (v >> 16 & 255) / 255.f; o[1] = (v >> 8 & 255) / 255.f; o[2] = (v & 255) / 255.f; o[3] = (v >> 24) / 255.f; }
static void fixed_vs_consts(float (*o)[4]) {
  const float *x = (const float *)(cur + XF), *view = x, *proj = x + 16; memset(o, 0, 16 * FX_VS); for (int i = 0; i < 4; i++) fx_mul(o[4 * i], x + 160 + 16 * i, view); memcpy(o[16], proj, 64); memcpy(o[20], x + 32, 512);
  { const float *m = o[0]; float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10], k = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g); k = k ? 1 / k : 0;
    float n[3][3] = {{(e * i - f * h) * k, (f * g - d * i) * k, (d * h - e * g) * k}, {(c * h - b * i) * k, (a * i - c * g) * k, (b * g - a * h) * k}, {(b * f - c * e) * k, (c * d - a * f) * k, (a * e - b * d) * k}}; for (int r = 0; r < 3; r++) memcpy(o[52 + r], n[r], 12); }
  const float *m = (const float *)(cur + MATERIAL); memcpy(o[55], m, 64); o[59][0] = m[16]; o[59][1] = fl(FX_RS(36)); o[59][2] = fl(FX_RS(37)); o[59][3] = fl(FX_RS(38)); fx_color(o[60], FX_RS(139));
  for (int i = 0; i < 4; i++) o[61][i] = cur[VIEW + i]; o[62][0] = fl(cur[VIEW + 4]); o[62][1] = fl(cur[VIEW + 5]);
  for (int i = 0; i < 8; i++) if (cur[LIGHTON + i]) { const float *l = (const float *)(cur + LIGHTS + 26 * i); float(*q)[4] = o + FX_LIGHT + 7 * i; memcpy(q, l + 1, 48); const float *p = l + 13, *d = l + 16; float dir[3], n = 0;
    for (int j = 0; j < 3; j++) { q[3][j] = p[0] * view[j] + p[1] * view[4 + j] + p[2] * view[8 + j] + view[12 + j]; dir[j] = d[0] * view[j] + d[1] * view[4 + j] + d[2] * view[8 + j]; n += dir[j] * dir[j]; } n = n > 0 ? 1 / sqrtf(n) : 0; for (int j = 0; j < 3; j++) q[4][j] = dir[j] * n;
    q[5][0] = l[19]; q[5][1] = l[20]; q[5][2] = l[21]; q[5][3] = l[22]; q[6][0] = l[23]; q[6][1] = cosf(l[24] / 2); q[6][2] = cosf(l[25] / 2); }
}

// ---- pixels
typedef struct { u8 n, spec; struct { u8 op, a0, a1, a2, aop, b0, b1, b2, to, kind, proj; } s[8]; } FxPs;
static void fx_ps_key(FxPs *k) {
  memset(k, 0, sizeof *k); k->spec = FX_RS(29) != 0; k->n = fx_stages();
  for (int i = 0; i < k->n; i++) { Res *t = get(cur[TEX + i]); u32 *w = &FX_TSS(i, 0); k->s[i].op = w[1]; k->s[i].a1 = w[2]; k->s[i].a2 = w[3]; k->s[i].aop = w[4]; k->s[i].b1 = w[5]; k->s[i].b2 = w[6]; k->s[i].a0 = w[26]; k->s[i].b0 = w[27]; k->s[i].to = w[28] == 5; k->s[i].kind = t ? t->kind == CUBE ? 3 : t->kind == VOLUME ? 4 : 2 : 0; k->s[i].proj = (w[24] & 0x100) != 0; }
}
static const char *fx_arg(char *o, int a, int stage, int kind, int alpha) {
  char b[32]; switch (a & 15) { case 0: strcpy(b, "in.c0"); break; case 2: strcpy(b, kind ? "tex" : "cur"); break; case 3: strcpy(b, "c[0]"); break; case 4: strcpy(b, "in.c1"); break; case 5: strcpy(b, "tmp"); break; case 6: snprintf(b, sizeof b, "c[%d]", 3 + stage); break; default: strcpy(b, "cur"); }
  sprintf(o, a & 16 ? "(1 - %s%s)" : "%s%s", b, a & 32 || alpha ? ".wwww" : ""); return o;
}
static void fx_op(char *o, int op, const char *a, const char *b, const char *c) {   // a and b are the first and second argument, c the third
  switch (op) {
    case 2: sprintf(o, "%s", a); break; case 3: sprintf(o, "%s", b); break; case 4: sprintf(o, "%s * %s", a, b); break; case 5: sprintf(o, "2 * %s * %s", a, b); break; case 6: sprintf(o, "4 * %s * %s", a, b); break; case 7: sprintf(o, "%s + %s", a, b); break; case 8: sprintf(o, "%s + %s - 0.5", a, b); break; case 9: sprintf(o, "2 * (%s + %s - 0.5)", a, b); break;
    case 10: sprintf(o, "%s - %s", a, b); break; case 11: sprintf(o, "%s + %s - %s * %s", a, b, a, b); break; case 12: sprintf(o, "mix(%s, %s, in.c0.w)", b, a); break; case 13: sprintf(o, "mix(%s, %s, tex.w)", b, a); break; case 14: sprintf(o, "mix(%s, %s, c[0].w)", b, a); break; case 15: sprintf(o, "%s + %s * (1 - tex.w)", a, b); break; case 16: sprintf(o, "mix(%s, %s, cur.w)", b, a); break;
    case 18: sprintf(o, "float4(%s.xyz + %s.w * %s.xyz, 1)", a, a, b); break; case 19: sprintf(o, "float4(%s.xyz * %s.xyz + %s.w, 1)", a, b, a); break; case 20: sprintf(o, "float4(%s.xyz + (1 - %s.w) * %s.xyz, 1)", a, a, b); break; case 21: sprintf(o, "float4((1 - %s.xyz) * %s.xyz + %s.w, 1)", a, b, a); break;
    case 24: sprintf(o, "float4(4 * dot(%s.xyz - 0.5, %s.xyz - 0.5))", a, b); break; case 25: sprintf(o, "%s + %s * %s", c, a, b); break; case 26: sprintf(o, "mix(%s, %s, %s)", b, a, c); break; default: strcpy(o, "cur"); }
}
static Res *fixed_ps(void) {
  FxPs k; fx_ps_key(&k); fx_n = 0; Res *r = fx_done(&k, sizeof k, PSHADER); if (r) return r; SlInfo info = {.pixel = 1, .major = 1, .float_count = FX_PS};
  fx("struct m_out { float4 o0 [[color(0)]]; };\nfragment m_out m(Vary in [[stage_in]], constant float4 *c [[buffer(16)]], constant SlState &state [[buffer(19)]]");
  for (int i = 0; i < k.n; i++) if (k.s[i].kind) { info.sampler[i] = k.s[i].kind; fx(", texture%s<float> tex%d [[texture(%d)]], sampler smp%d [[sampler(%d)]]", k.s[i].kind == 3 ? "cube" : k.s[i].kind == 4 ? "3d" : "2d", i, i, i, i); }
  fx(") {\n  m_out o; float4 cur = in.c0, tmp = 0, tex = 0; float2 bump = 0; float lum = 1;\n");
  for (int i = 0; i < k.n; i++) {
    int kind = k.s[i].kind, op = k.s[i].op; char a[40], b[40], d[40], e[400];
    if (kind) { fx("  { float4 t = in.t%d; ", i); if (k.s[i].proj && kind != 3) fx("t.xyz /= t.w; "); fx("t.xy += bump; tex = tex%d.sample(smp%d, t.%s); tex.xyz *= lum; }\n", i, i, kind == 2 ? "xy" : "xyz"); }
    fx("  bump = 0; lum = 1;\n"); if (op == 22 || op == 23) { fx("  bump = float2(dot(tex.xy, c[%d].xz), dot(tex.xy, c[%d].yw));%s\n", 11 + i, 11 + i, op == 23 ? "" : ""); if (op == 23) fx("  lum = saturate(tex.z * c[%d].x + c[%d].y);\n", 19 + i, 19 + i); continue; }
    fx_op(e, op, fx_arg(a, k.s[i].a1, i, kind, 0), fx_arg(b, k.s[i].a2, i, kind, 0), fx_arg(d, k.s[i].a0, i, kind, 0)); fx("  { float4 v = %s; ", e);
    if (k.s[i].aop <= 1) fx("v.w = cur.w; "); else if (op != 24) { fx_op(e, k.s[i].aop, fx_arg(a, k.s[i].b1, i, kind, 1), fx_arg(b, k.s[i].b2, i, kind, 1), fx_arg(d, k.s[i].b0, i, kind, 1)); fx("v.w = (%s).w; ", e); }
    fx("%s = saturate(v); }\n", k.s[i].to ? "tmp" : "cur");
  }
  if (k.spec) fx("  cur.xyz = saturate(cur.xyz + in.c1.xyz);\n");
  fx("  o.o0 = sl_fog(cur, in, state); if (!sl_alpha(o.o0.w, state)) discard_fragment();\n  return o;\n}\n");
  r = fx_done(&k, sizeof k, PSHADER); r->info = info; return r;
}
static void fixed_ps_consts(float (*o)[4]) { memset(o, 0, 16 * FX_PS); fx_color(o[0], FX_RS(60)); for (int i = 0; i < 8; i++) { fx_color(o[3 + i], FX_TSS(i, 32)); memcpy(o[11 + i], &FX_TSS(i, 7), 16); memcpy(o[19 + i], &FX_TSS(i, 22), 8); } }
