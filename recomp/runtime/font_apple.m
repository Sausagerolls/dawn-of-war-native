// Core Text version of font.h, for macOS and iOS.
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#include "font.h"
#include <math.h>
#include <stdlib.h>
typedef struct { CTFontRef f; FontSize size; } Font;
static CTFontRef named(const char *face, double em, int bold, int italic) {
  NSString *n = @(face ? face : ""); if (!n.length || [n hasPrefix:@"Arial Unicode"]) n = @"Arial";
  CTFontRef f = CTFontCreateWithName((__bridge CFStringRef)n, em, 0); CTFontSymbolicTraits t = (bold ? kCTFontTraitBold : 0) | (italic ? kCTFontTraitItalic : 0);
  if (t) { CTFontRef b = CTFontCreateCopyWithSymbolicTraits(f, em, 0, t, t); if (b) { CFRelease(f); f = b; } }
  return f;
}
int font_add(const char *path) {
  @autoreleasepool {
    NSData *d = [NSData dataWithContentsOfFile:@(path)]; if (!d) return 0; CGDataProviderRef p = CGDataProviderCreateWithCFData((__bridge CFDataRef)d); CGFontRef g = CGFontCreateWithDataProvider(p); CGDataProviderRelease(p); if (!g) return 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    bool ok = CTFontManagerRegisterGraphicsFont(g, 0);
#pragma clang diagnostic pop
    CGFontRelease(g); return ok;
  }
}
void *font_open(const char *face, int height, int weight, int italic) {
  @autoreleasepool {
    double em = height < 0 ? -height : height ? height : 12;
    if (height > 0) { CTFontRef t = named(face, 1000, weight >= 600, italic); double cell = CTFontGetAscent(t) + CTFontGetDescent(t); if (cell > 0) em = height * 1000 / cell; CFRelease(t); }
    Font *o = calloc(1, sizeof *o); o->f = named(face, em, weight >= 600, italic); FontSize *s = &o->size;
    s->ascent = ceil(CTFontGetAscent(o->f)); s->descent = ceil(CTFontGetDescent(o->f)); s->height = s->ascent + s->descent; s->internal = s->height - (int)lround(em); if (s->internal < 0) s->internal = 0; s->external = lround(CTFontGetLeading(o->f));
    UniChar x = 'x'; CGGlyph g = 0; CTFontGetGlyphsForCharacters(o->f, &x, &g, 1); s->average = lround(CTFontGetAdvancesForGlyphs(o->f, kCTFontOrientationHorizontal, &g, 0, 1)); s->widest = ceil(CTFontGetBoundingBox(o->f).size.width); return o;
  }
}
void font_close(void *p) { Font *o = p; if (o) { CFRelease(o->f); free(o); } }
void font_size(void *p, FontSize *out) { *out = ((Font *)p)->size; }
void font_glyphs(void *p, const unsigned short *t, int n, unsigned short *g) { CTFontGetGlyphsForCharacters(((Font *)p)->f, t, g, n); for (int i = 0; i < n; i++) if (!g[i]) g[i] = 0xffff; }
void font_widths(void *p, unsigned short g, int *a, int *b, int *c) {
  CTFontRef f = ((Font *)p)->f; CGGlyph k = g == 0xffff ? 0 : g; CGRect r = CTFontGetBoundingRectsForGlyphs(f, kCTFontOrientationHorizontal, &k, 0, 1); int w = lround(CTFontGetAdvancesForGlyphs(f, kCTFontOrientationHorizontal, &k, 0, 1));
  if (r.size.width <= 0) { *a = 0; *b = w > 0 ? w : 1; *c = 0; return; } *a = floor(r.origin.x); *b = ceil(CGRectGetMaxX(r)) - *a; if (*b < 1) *b = 1; *c = w - *a - *b;
}
void font_draw(void *p, const unsigned short *g, int n, int x, int y, unsigned char *cover, int w, int h) {
  CTFontRef f = ((Font *)p)->f; CGColorSpaceRef s = CGColorSpaceCreateDeviceGray(); CGContextRef c = CGBitmapContextCreate(cover, w, h, 8, w, s, kCGImageAlphaNone); CGColorSpaceRelease(s); if (!c) return;
  CGContextSetGrayFillColor(c, 1, 1); CGContextSetShouldSmoothFonts(c, false); double at = x;
  for (int i = 0; i < n; i++) { CGGlyph k = g[i] == 0xffff ? 0 : g[i]; CGPoint q = {at, h - y}; if (g[i] != 0xffff) CTFontDrawGlyphs(f, &k, &q, 1, c); at += lround(CTFontGetAdvancesForGlyphs(f, kCTFontOrientationHorizontal, &k, 0, 1)); }
  CGContextRelease(c);
}
