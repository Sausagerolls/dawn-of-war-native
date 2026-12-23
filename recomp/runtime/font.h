// Text drawing for gdi.c. font_apple.m uses Core Text; Android needs its own version.
#pragma once
typedef struct { int height, ascent, descent, internal, external, average, widest; } FontSize;
void *font_open(const char *face, int height, int weight, int italic);   // height as in CreateFont: negative is the em size, positive the cell height
int font_add(const char *path);   // makes the fonts in a file available by name; the file may be deleted afterwards. 1 if usable
void font_close(void *font);
void font_size(void *font, FontSize *out);
void font_glyphs(void *font, const unsigned short *text, int n, unsigned short *glyphs);   // 0xffff where the font has none
void font_widths(void *font, unsigned short glyph, int *before, int *black, int *after);   // the three parts of the advance
// Adds coverage (0 to 255) to a w by h picture whose first row is the top; x, y is the start of the baseline.
void font_draw(void *font, const unsigned short *glyphs, int n, int x, int y, unsigned char *cover, int w, int h);
