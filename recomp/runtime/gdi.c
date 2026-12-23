// The part of Windows GDI that the game draws its text with: memory bitmaps, fonts and text output.
#include "font.h"
#include "host.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#define F(n) static u32 n(Cpu *c)
const char *narrow(Cpu *c, u32 p);
enum { DC = 1, FONT, BITMAP, BASE = 0x20000, MAX = 4096, DEFAULT_FONT = 0x10020 };
typedef struct { int kind; void *font; u32 bits; int w, h, up, depth, stride; u32 sel_font, sel_bitmap, ink, paper; int opaque; } Gdi; // up: the first row in memory is the bottom one
static Gdi *all[MAX]; static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER; static void *plain;
static u32 make(int kind, Gdi **o) { *o = calloc(1, sizeof **o); (*o)->kind = kind; pthread_mutex_lock(&mx); int i = 1; while (i < MAX && all[i]) i++; if (i == MAX) die(cpu, "out of GDI objects"); all[i] = *o; pthread_mutex_unlock(&mx); return BASE + 4 * i; }
static Gdi *get(u32 h, int kind) { u32 i = (h - BASE) / 4; Gdi *o = h >= BASE && i < MAX ? all[i] : 0; return o && o->kind == kind ? o : 0; }
static void *font_of(Gdi *d) { Gdi *f = d ? get(d->sel_font, FONT) : 0; if (f) return f->font; if (!plain) plain = font_open("Arial", -12, 400, 0); return plain; }
F(zero) { return 0; } F(one) { return 1; }
F(screen_dc) { static u32 h; Gdi *d; if (!h) { h = make(DC, &d); d->sel_font = DEFAULT_FONT; } return h; }
F(new_dc) { Gdi *d; u32 h = make(DC, &d); d->sel_font = DEFAULT_FONT; d->paper = 0xffffff; d->opaque = 1; return h; }
F(drop) { u32 i = (A(0) - BASE) / 4; if (A(0) < BASE || i >= MAX || !all[i]) return 1; pthread_mutex_lock(&mx); Gdi *o = all[i]; all[i] = 0; pthread_mutex_unlock(&mx); if (o->kind == FONT) font_close(o->font); if (o->kind == BITMAP) guest_free(o->bits); free(o); return 1; }
F(select_) { Gdi *d = get(A(0), DC); if (!d) return 0; u32 o; if (get(A(1), BITMAP)) { o = d->sel_bitmap; d->sel_bitmap = A(1); return o ? o : DEFAULT_FONT + 4; } if (get(A(1), FONT) || A(1) == DEFAULT_FONT) { o = d->sel_font; d->sel_font = A(1); return o; } if (A(1) == DEFAULT_FONT + 4) d->sel_bitmap = 0; return A(1); }
F(ink) { Gdi *d = get(A(0), DC); if (!d) return ~0u; u32 o = d->ink; d->ink = A(1); return o; } F(paper) { Gdi *d = get(A(0), DC); if (!d) return ~0u; u32 o = d->paper; d->paper = A(1); return o; } F(paper_mode) { Gdi *d = get(A(0), DC); if (!d) return 0; u32 o = d->opaque ? 2 : 1; d->opaque = A(1) == 2; return o; }
static u32 bitmap(int w, int h, int depth, u32 *bits) { Gdi *b; if (w <= 0 || !h || (depth != 24 && depth != 32 && depth != 16 && depth != 8)) return 0; u32 id = make(BITMAP, &b); b->w = w; b->up = h > 0; b->h = abs(h); b->depth = depth; b->stride = (w * depth / 8 + 3) & ~3; b->bits = guest_alloc(b->stride * b->h, 0); memset(PTR(b->bits), 0, b->stride * b->h); if (bits) *bits = b->bits; return id; }
F(section) { u32 i = A(1), at = 0, id = bitmap(R32(c, i + 4), R32(c, i + 8), R16(c, i + 14), &at); if (A(3)) W32(c, A(3), at); return id; }
F(di_bitmap) { u32 i = A(1); return bitmap(R32(c, i + 4), R32(c, i + 8), R16(c, i + 14), 0); }
static u32 font(const char *face, s32 h, int weight, int italic) { if (getenv("TRACE_FONT")) fprintf(stderr, "[font] %s %d weight %d\n", face, h, weight); Gdi *f; u32 id = make(FONT, &f); f->font = font_open(face, h, weight, italic); return id; }
F(font_a) { return font(A(13) ? STR(A(13)) : "", A(0), A(4), A(5)); } F(font_log) { u32 p = A(0); return font(STR(p + 28), R32(c, p), R32(c, p + 16), G[p + 20]); }
F(metrics) { FontSize s; font_size(font_of(get(A(0), DC)), &s); u32 p = A(1); memset(PTR(p), 0, 56); int v[11] = {s.height, s.ascent, s.descent, s.internal, s.external, s.average, s.widest, 400, 0, 96, 96}; memcpy(PTR(p), v, 44); G[p + 44] = 32; G[p + 45] = 255; G[p + 46] = 31; G[p + 47] = 32; G[p + 51] = 0x26; return 1; }
static int fetch(Cpu *c, u32 p, int n, u16 **out) { *out = malloc(2 * (n + 1)); for (int i = 0; i < n; i++) (*out)[i] = R16(c, p + 2 * i); return n; }
F(indices) { int n = A(2); u16 *t, *g = malloc(2 * (n + 1)); fetch(c, A(1), n, &t); font_glyphs(font_of(get(A(0), DC)), t, n, g); for (int i = 0; i < n; i++) W16(c, A(3) + 2 * i, g[i] == 0xffff && !(A(4) & 1) ? 0 : g[i]); free(t); free(g); return n; }
static void extent(Cpu *c, void *f, const u16 *g, int n, u32 out) { int x = 0, a, b, d; for (int i = 0; i < n; i++) { font_widths(f, g[i], &a, &b, &d); x += a + b + d; } FontSize s; font_size(f, &s); W32(c, out, x); W32(c, out + 4, s.height); }
F(extent_i) { u16 *g; void *f = font_of(get(A(0), DC)); int n = fetch(c, A(1), A(2), &g); extent(c, f, g, n, A(3)); free(g); return 1; }
F(extent_w) { u16 *t; void *f = font_of(get(A(0), DC)); int n = fetch(c, A(1), A(2), &t); u16 *g = malloc(2 * (n + 1)); font_glyphs(f, t, n, g); extent(c, f, g, n, A(3)); free(t); free(g); return 1; }
F(abc) { void *f = font_of(get(A(0), DC)); for (u32 i = 0; i < A(2); i++) { int w[3]; font_widths(f, A(3) ? R16(c, A(3) + 2 * i) : A(1) + i, &w[0], &w[1], &w[2]); memcpy(PTR(A(4) + 12 * i), w, 12); } return 1; }
// Blends one pixel towards the text colour. COLORREF is red first, bitmaps are blue first.
static void dot(u8 *p, int depth, u32 ink, int a) { int v[3] = {ink >> 16 & 255, ink >> 8 & 255, ink & 255}; if (depth >= 24) for (int k = 0; k < 3; k++) p[k] += (v[k] - p[k]) * a / 255; else if (depth == 8) p[0] += (v[1] - p[0]) * a / 255; else { u16 q; memcpy(&q, p, 2); int o[3] = {(q & 31) << 3, (q >> 5 & 31) << 3, (q >> 10 & 31) << 3}; for (int k = 0; k < 3; k++) o[k] += (v[k] - o[k]) * a / 255; q = o[0] >> 3 | o[1] >> 3 << 5 | o[2] >> 3 << 10; memcpy(p, &q, 2); } }
static void text(Gdi *d, int x, int y, u32 opts, const s32 *box, const u16 *g, int n) {
  Gdi *b = d ? get(d->sel_bitmap, BITMAP) : 0; if (!b) return; int l = 0, t = 0, r = b->w, e = b->h, by = b->depth / 8;
  if (box && opts & 6) { if (box[0] > l) l = box[0]; if (box[1] > t) t = box[1]; if (box[2] < r) r = box[2]; if (box[3] < e) e = box[3]; }
#define PIXEL(X, Y) ((u8 *)PTR(b->bits) + (b->up ? b->h - 1 - (Y) : (Y)) * b->stride + (X) * by)
  if (box && opts & 2) for (int j = t; j < e; j++) for (int i = l; i < r; i++) dot(PIXEL(i, j), b->depth, d->paper, 255);
  u8 *m = calloc(b->w, b->h); FontSize s; void *f = font_of(d); font_size(f, &s); font_draw(f, g, n, x, y + s.ascent, m, b->w, b->h);
  for (int j = t; j < e; j++) for (int i = l; i < r; i++) if (m[j * b->w + i]) dot(PIXEL(i, j), b->depth, d->ink, m[j * b->w + i]); free(m);
}
F(text_w) { Gdi *d = get(A(0), DC); int n = A(6); u16 *t, *g; fetch(c, A(5), n, &t); if (A(3) & 0x10) g = t; else { g = malloc(2 * (n + 1)); font_glyphs(font_of(d), t, n, g); } s32 r[4]; if (A(4)) memcpy(r, PTR(A(4)), 16); text(d, (s32)A(1), (s32)A(2), A(3), A(4) ? r : 0, g, n); if (g != t) free(g); free(t); return 1; }
F(text_a) { Gdi *d = get(A(0), DC); int n = A(4); u16 *t = malloc(2 * (n + 1)), *g = malloc(2 * (n + 1)); for (int i = 0; i < n; i++) t[i] = G[A(3) + i]; font_glyphs(font_of(d), t, n, g); text(d, (s32)A(1), (s32)A(2), 0, 0, g, n); free(t); free(g); return 1; }
F(blit) {
  Gdi *d = get(A(0), DC), *s = get(A(5), DC), *to = d ? get(d->sel_bitmap, BITMAP) : 0, *b = s ? get(s->sel_bitmap, BITMAP) : 0; if (!to || !b || to->depth != b->depth) return 1; int w = A(3), h = A(4), by = b->depth / 8;
  for (int j = 0; j < h; j++) { int y = (s32)A(2) + j, v = (s32)A(7) + j; if (y < 0 || y >= to->h || v < 0 || v >= b->h) continue; for (int i = 0; i < w; i++) { int x = (s32)A(1) + i, u = (s32)A(6) + i; if (x < 0 || x >= to->w || u < 0 || u >= b->w) continue; memcpy((u8 *)PTR(to->bits) + (to->up ? to->h - 1 - y : y) * to->stride + x * by, (u8 *)PTR(b->bits) + (b->up ? b->h - 1 - v : v) * b->stride + u * by, by); } } return 1;
}
// The games unpack their own font to a temporary file and add it here.
// The font code of these games draws one character at a time and reads its pixels back.
F(screen_bitmap) { return bitmap(A(1), -(s32)A(2), 32, 0); }
F(pixel) { Gdi *d = get(A(0), DC), *b = d ? get(d->sel_bitmap, BITMAP) : 0; int x = A(1), y = A(2), by; if (!b || x < 0 || y < 0 || x >= b->w || y >= b->h || (by = b->depth / 8) < 3) return ~0u; u8 *p = PIXEL(x, y); return p[2] | p[1] << 8 | p[0] << 16; }
F(char_widths) { void *f = font_of(get(A(0), DC)); for (u32 ch = A(1); ch <= A(2) && ch < 0x10000; ch++) { u16 t = ch, g; int w[3]; font_glyphs(f, &t, 1, &g); font_widths(f, g, &w[0], &w[1], &w[2]); W32(c, A(3) + 4 * (ch - A(1)), w[0] + w[1] + w[2]); } return 1; }
F(text_plain) { Gdi *d = get(A(0), DC); int n = A(4); u16 *t, *g = malloc(2 * (n + 1)); fetch(c, A(3), n, &t); font_glyphs(font_of(d), t, n, g); if (getenv("TRACE_FONT")) fprintf(stderr, "[text] %d characters, first %04x, at %d,%d\n", n, t[0], (s32)A(1), (s32)A(2)); text(d, (s32)A(1), (s32)A(2), 0, 0, g, n); free(t); free(g); return 1; }
int host_path(const char *g, char *out, size_t cap);
F(add_fonts) { char p[2048]; int n = host_path(STR(A(0)), p, sizeof p) ? 0 : font_add(p); fprintf(stderr, "font file %s: %s\n", STR(A(0)), n ? "added" : "could not be used"); return n; }
const Host gdi_imports[] = {
  {"AddFontResourceExA", 12, add_fonts}, {"RemoveFontResourceExA", 12, one},
  {"GetDC", 4, screen_dc}, {"ReleaseDC", 8, one}, {"CreateCompatibleDC", 4, new_dc}, {"DeleteDC", 4, drop}, {"DeleteObject", 4, drop}, {"SelectObject", 8, select_}, {"SetMapMode", 8, one}, {"SetBkMode", 8, paper_mode}, {"SetBkColor", 8, paper}, {"SetTextColor", 8, ink}, {"SetDeviceGammaRamp", 8, one},
  {"CreateDIBSection", 24, section}, {"CreateDIBitmap", 24, di_bitmap}, {"BitBlt", 36, blit}, {"CreateFontA", 56, font_a}, {"CreateFontIndirectA", 4, font_log}, {"GetTextMetricsA", 8, metrics}, {"GetGlyphIndicesW", 20, indices}, {"GetTextExtentPointI", 16, extent_i}, {"GetTextExtentPoint32W", 16, extent_w}, {"GetCharABCWidthsI", 20, abc},
  {"ExtTextOutW", 32, text_w}, {"TextOutA", 20, text_a}, {"TextOutW", 20, text_plain}, {"GetCharWidthW", 16, char_widths}, {"GetCharWidthA", 16, char_widths}, {"GetPixel", 12, pixel}, {"CreateCompatibleBitmap", 12, screen_bitmap}, {"SetTextAlign", 8, zero}, {"LPtoDP", 12, one}, {"CreateDCA", 16, new_dc}, {"CreateSolidBrush", 4, zero}, {"GetObjectA", 12, zero}, {"GetBitmapBits", 12, zero}, {"GetDIBits", 28, zero}, {0}};
