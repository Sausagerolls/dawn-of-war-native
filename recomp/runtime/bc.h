// Decodes DXT textures for graphics chips that cannot read them. Include after d3dstate.h.
static void bc_colour(const u8 *b, u8 *o, u32 stride, int one_bit) {
  u32 a = b[0] | b[1] << 8, d = b[2] | b[3] << 8, bits = b[4] | b[5] << 8 | b[6] << 16 | (u32)b[7] << 24, p[4][4];
  for (int i = 0; i < 2; i++) { u32 v = i ? d : a; p[i][0] = (v >> 11) * 255 / 31; p[i][1] = (v >> 5 & 63) * 255 / 63; p[i][2] = (v & 31) * 255 / 31; p[i][3] = 255; }
  int three = one_bit && a <= d; for (int k = 0; k < 3; k++) { p[2][k] = three ? (p[0][k] + p[1][k]) / 2 : (2 * p[0][k] + p[1][k]) / 3; p[3][k] = three ? 0 : (p[0][k] + 2 * p[1][k]) / 3; } p[2][3] = 255; p[3][3] = three ? 0 : 255;
  for (int i = 0; i < 16; i++) for (int k = 0; k < 4; k++) o[(i >> 2) * stride + (i & 3) * 4 + k] = p[bits >> 2 * i & 3][k];
}
static void bc_alpha(const u8 *b, u8 *o, u32 stride, int dxt5) {
  u64 v = 0; if (!dxt5) { memcpy(&v, b, 8); for (int i = 0; i < 16; i++) o[(i >> 2) * stride + (i & 3) * 4 + 3] = (v >> 4 * i & 15) * 17; return; }
  memcpy(&v, b, 8); v >>= 16; u32 p[8] = {b[0], b[1]}; if (p[0] > p[1]) for (int i = 1; i < 7; i++) p[i + 1] = ((7 - i) * p[0] + i * p[1]) / 7; else { for (int i = 1; i < 5; i++) p[i + 1] = ((5 - i) * p[0] + i * p[1]) / 5; p[6] = 0; p[7] = 255; }
  for (int i = 0; i < 16; i++) o[(i >> 2) * stride + (i & 3) * 4 + 3] = p[v >> 3 * i & 7];
}
static u8 *bc_decode(u32 bytes, int dxt5, const u8 *b, u32 w, u32 h, u32 d, u32 *pitch) { // returns whole blocks as RGBA8, to be freed by the caller
  u32 bw = (w + 3) / 4, bh = (h + 3) / 4, stride = bw * 16; u8 *o = malloc((size_t)stride * bh * 4 * d); *pitch = stride;
  for (u32 z = 0; z < d; z++) for (u32 y = 0; y < bh; y++) for (u32 x = 0; x < bw; x++, b += bytes) { u8 *q = o + ((size_t)z * bh * 4 + y * 4) * stride + x * 16; bc_colour(b + (bytes == 16 ? 8 : 0), q, stride, bytes == 8); if (bytes == 16) bc_alpha(b, q, stride, dxt5); }
  return o;
}
