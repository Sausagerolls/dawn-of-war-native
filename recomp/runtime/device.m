// IDirect3DDevice9 on Metal: resources, state, draw calls and presentation.
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include <os/proc.h>
static unsigned left_mb(void) { return os_proc_available_memory() >> 20; } // before iOS ends the app
#else
static unsigned left_mb(void) { return 0; }
#endif
#include "d3dstate.h"
#include "bc.h"
@interface Res : NSObject { @public int kind, level, face; u32 guest, w, h, d, levels, format, usage, pool, size, type; id<MTLTexture> tex, srgb; id<MTLBuffer> buf; Res *parent; u8 *blocks[6 * 16]; u32 lock, lockflags, lockat, lockn, shadow; u64 used; Element el[32]; int nel; u32 *code; char *text; size_t words; SlInfo info; NSMutableDictionary *fns; State *state; } @end
@implementation Res - (void)dealloc { free(code); free(text); free(state); for (int i = 0; i < 96; i++) free(blocks[i]); } @end
static NSMutableDictionary<NSNumber *, Res *> *all; static u32 next_id = 1; static NSMutableArray<Res *> *dying[4];
static id<MTLDevice> dev; static id<MTLCommandQueue> queue; static id<MTLCommandBuffer> cmd; static id<MTLRenderCommandEncoder> enc; static dispatch_semaphore_t slots; static u64 frame = 8;
static u32 self_, d3d_, params[14]; static Res *back, *depth0, *rt[4], *ds; static NSMutableDictionary *pipes, *depths, *samps; static id<MTLBuffer> zeros;
static int trace_d3d; static double started;
static Res *get(u32 id) { return id ? all[@(id)] : nil; }
#include "d3dobjects.h"
#include "fixed.h"

// ---- formats
typedef struct { u32 d3d; MTLPixelFormat mtl, srgb; u8 block, bytes; const char *swz; } Fmt;
#define CC(a, b, d, e) ((u32)(a) | (b) << 8 | (d) << 16 | (u32)(e) << 24)
static const Fmt formats[] = {
  {21, MTLPixelFormatBGRA8Unorm, MTLPixelFormatBGRA8Unorm_sRGB, 1, 4, 0}, {22, MTLPixelFormatBGRA8Unorm, MTLPixelFormatBGRA8Unorm_sRGB, 1, 4, "rgb1"}, {23, MTLPixelFormatB5G6R5Unorm, 0, 1, 2, 0}, {25, MTLPixelFormatBGR5A1Unorm, 0, 1, 2, 0}, {26, MTLPixelFormatABGR4Unorm, 0, 1, 2, "gbar"},
  {28, MTLPixelFormatA8Unorm, 0, 1, 1, 0}, {50, MTLPixelFormatR8Unorm, 0, 1, 1, "rrr1"}, {51, MTLPixelFormatRG8Unorm, 0, 1, 2, "rrrg"}, {60, MTLPixelFormatRG8Snorm, 0, 1, 2, "rg11"}, {63, MTLPixelFormatRGBA8Snorm, 0, 1, 4, 0}, {35, MTLPixelFormatBGR10A2Unorm, 0, 1, 4, 0}, {36, MTLPixelFormatRGBA16Unorm, 0, 1, 8, 0},
  {111, MTLPixelFormatR16Float, 0, 1, 2, "r111"}, {112, MTLPixelFormatRG16Float, 0, 1, 4, "rg11"}, {113, MTLPixelFormatRGBA16Float, 0, 1, 8, 0}, {114, MTLPixelFormatR32Float, 0, 1, 4, "r111"}, {115, MTLPixelFormatRG32Float, 0, 1, 8, "rg11"}, {116, MTLPixelFormatRGBA32Float, 0, 1, 16, 0},
  {CC('D', 'X', 'T', '1'), MTLPixelFormatBC1_RGBA, MTLPixelFormatBC1_RGBA_sRGB, 4, 8, 0}, {CC('D', 'X', 'T', '3'), MTLPixelFormatBC2_RGBA, MTLPixelFormatBC2_RGBA_sRGB, 4, 16, 0}, {CC('D', 'X', 'T', '5'), MTLPixelFormatBC3_RGBA, MTLPixelFormatBC3_RGBA_sRGB, 4, 16, 0},
  {81, MTLPixelFormatR16Unorm, 0, 1, 2, "rrr1"}, {32, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, 1, 4, 0}, {33, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, 1, 4, "rgb1"}, {34, MTLPixelFormatRG16Unorm, 0, 1, 4, "rg11"}, {24, MTLPixelFormatBGR5A1Unorm, 0, 1, 2, "rgb1"}, {64, MTLPixelFormatRG16Snorm, 0, 1, 4, "rg11"}, {110, MTLPixelFormatRGBA16Snorm, 0, 1, 8, 0}, {CC('D', 'X', 'T', '2'), MTLPixelFormatBC2_RGBA, 0, 4, 16, 0}, {CC('D', 'X', 'T', '4'), MTLPixelFormatBC3_RGBA, 0, 4, 16, 0},
  {71, MTLPixelFormatDepth32Float_Stencil8, 0, 1, 4, 0}, {75, MTLPixelFormatDepth32Float_Stencil8, 0, 1, 4, 0}, {77, MTLPixelFormatDepth32Float_Stencil8, 0, 1, 4, 0}, {80, MTLPixelFormatDepth32Float_Stencil8, 0, 1, 2, 0}};
static const Fmt *fmt(u32 f) { for (unsigned i = 0; i < sizeof formats / sizeof *formats; i++) if (formats[i].d3d == f) return &formats[i]; return 0; }
static u32 pitch(const Fmt *f, u32 w) { return (w + f->block - 1) / f->block * f->bytes; }
static u32 rows(const Fmt *f, u32 h) { return (h + f->block - 1) / f->block; }

// ---- objects
static Res *make(int kind) { Res *r = [Res new]; r->kind = kind; return r; }
static u32 wrap(Res *r, const Host *methods, u32 *vt) { @synchronized(all) { u32 id = next_id++; all[@(id)] = r; r->guest = com_new(methods, vt, id); } return r->guest; }

static void retire(u32 id) { Res *r = get(id);
  @synchronized(all) { int bound = 0; for (int i = TEX; i < STREAM + 64; i++) if (cur[i] == id) bound = 1; if (r) { r->guest = 0; if (r->shadow) { guest_free(r->shadow); r->shadow = 0; } if (!bound) { [dying[frame & 3] addObject:r]; [all removeObjectForKey:@(id)]; } } }  }
static void buf_make(Res *r) { r->buf = [dev newBufferWithLength:r->size options:MTLResourceStorageModeShared]; }
// A buffer that queued work still reads is replaced.
static void buf_put(Res *r) { if (!(r->lockflags & 0x1000) && r->used + FRAMES >= frame) { r->buf = [dev newBufferWithBytes:PTR(r->shadow) length:r->size options:MTLResourceStorageModeShared]; r->used = 0; } else memcpy((u8 *)r->buf.contents + r->lockat, PTR(r->shadow + r->lockat), r->lockn); }
static void region(const double v[4], float near, float far, const s32 r[4]) { [enc setViewport:(MTLViewport){v[0], v[1], v[2], v[3], near, far}]; [enc setScissorRect:(MTLScissorRect){r[0], r[1], r[2] - r[0], r[3] - r[1]}]; }
static void peek(Res *t, u32 px[4]) { const Fmt *f = fmt(t->format); if (t->tex.storageMode == MTLStorageModeShared && t->kind == TEXTURE) [t->tex getBytes:px bytesPerRow:pitch(f, t->w) fromRegion:MTLRegionMake2D(0, 0, f->block, f->block) mipmapLevel:0]; }
static void screen_ready(u32 w, u32 h) { CAMetalLayer *l = (__bridge CAMetalLayer *)win_layer(); l.device = dev; l.pixelFormat = MTLPixelFormatBGRA8Unorm; l.drawableSize = CGSizeMake(w, h); l.framebufferOnly = YES; }
static id<MTLCommandBuffer> commands(void) { if (!cmd) cmd = [queue commandBuffer]; return cmd; }
static void end_pass(void) { if (enc) { [enc endEncoding]; enc = nil; } }
static void flush(int wait) { end_pass(); if (cmd) { [cmd commit]; if (wait) [cmd waitUntilCompleted]; cmd = nil; } }

static int no_bc; // set when the GPU cannot read DXT textures
static int decoded(const Fmt *f) { return no_bc && f->block == 4; }

static MTLTextureSwizzle swz(char k) { switch (k) { case 'r': return MTLTextureSwizzleRed; case 'g': return MTLTextureSwizzleGreen; case 'b': return MTLTextureSwizzleBlue; case 'a': return MTLTextureSwizzleAlpha; case '1': return MTLTextureSwizzleOne; default: return MTLTextureSwizzleZero; } }
static u32 create_tex(Cpu *c, Res *r) {
  const Fmt *f = fmt(r->format); if (!f || !r->w || !r->h) { fprintf(stderr, "[d3d] texture format %x (%ux%u) refused\n", r->format, r->w, r->h); return INVALIDCALL; }
  if (!r->levels) { u32 m = r->w > r->h ? r->w : r->h; if (r->d > m) m = r->d; while (m >> r->levels) r->levels++; if (r->usage & 0x400 || f->mtl == MTLPixelFormatDepth32Float_Stencil8) r->levels = 1; }
  MTLTextureDescriptor *t = [MTLTextureDescriptor new]; int target = (r->usage & 3) != 0; r->type = f->bytes;
  t.textureType = r->kind == CUBE ? MTLTextureTypeCube : r->kind == VOLUME ? MTLTextureType3D : MTLTextureType2D; t.pixelFormat = decoded(f) ? MTLPixelFormatRGBA8Unorm : f->mtl; t.width = r->w; t.height = r->h; t.depth = r->kind == VOLUME ? r->d : 1; t.mipmapLevelCount = r->levels;
  t.storageMode = target ? MTLStorageModePrivate : MTLStorageModeShared; t.usage = MTLTextureUsageShaderRead | (target ? MTLTextureUsageRenderTarget : 0) | (f->srgb ? MTLTextureUsagePixelFormatView : 0);
  if (f->swz && !target) t.swizzle = MTLTextureSwizzleChannelsMake(swz(f->swz[0]), swz(f->swz[1]), swz(f->swz[2]), swz(f->swz[3]));
  r->tex = [dev newTextureWithDescriptor:t]; if (!r->tex) { static int told; if (told++ < 20) fprintf(stderr, "[d3d] no texture %ux%u format %x: out of memory, %u MB left\n", (unsigned)t.width, (unsigned)t.height, r->format, left_mb()); return 0x8876017c; } if (f->srgb) r->srgb = [r->tex newTextureViewWithPixelFormat:decoded(f) ? MTLPixelFormatRGBA8Unorm_sRGB : f->srgb]; return 0;
}
// ---- locking: a guest copy of one level, written back on unlock
static u32 lock_level(Cpu *c, Res *r, int face, int level, u32 out, u32 rect, u32 flags, int box) {
  Res *t = r; const Fmt *f = fmt(t->format); u32 w = dim(t->w, level), h = dim(t->h, level), d = t->kind == VOLUME ? dim(t->d, level) : 1, p = pitch(f, w), n = p * rows(f, h); if (t->tex.storageMode == MTLStorageModePrivate) return INVALIDCALL;
  NSMutableDictionary *open = t->fns ? t->fns : (t->fns = [NSMutableDictionary new]); NSNumber *k = @(face * 32 + level); if (open[k]) return INVALIDCALL;
  u32 g = guest_alloc(n * d, 0); if (!g) return 0x8007000e;
  if (decoded(f)) { u8 *b = t->blocks[face * 16 + level]; if (b) memcpy(PTR(g), b, n * d); else memset(PTR(g), 0, n * d); }
  else if (!(flags & 0x2000)) [t->tex getBytes:PTR(g) bytesPerRow:p bytesPerImage:n fromRegion:MTLRegionMake3D(0, 0, 0, w, h, d) mipmapLevel:level slice:face];
  open[k] = @[ @(g), @(flags) ]; u32 at = g;
  if (rect) { if (box) at += R32(c, rect + 16) * n + R32(c, rect + 4) / f->block * p + R32(c, rect) / f->block * f->bytes; else at += R32(c, rect + 4) / f->block * p + R32(c, rect) / f->block * f->bytes; }
  W32(c, out, p); if (box) { W32(c, out + 4, n); W32(c, out + 8, at); } else W32(c, out + 4, at); return 0;
}
static u32 unlock_level(Res *t, int face, int level) {
  NSArray *a = t->fns[@(face * 32 + level)]; if (!a) return INVALIDCALL; [t->fns removeObjectForKey:@(face * 32 + level)]; u32 g = [a[0] unsignedIntValue]; const Fmt *f = fmt(t->format);
  u32 w = dim(t->w, level), h = dim(t->h, level), d = t->kind == VOLUME ? dim(t->d, level) : 1, p = pitch(f, w), n = p * rows(f, h);
  if (!([a[1] unsignedIntValue] & 0x10) && decoded(f)) {
    u8 **keep = &t->blocks[face * 16 + level]; if (!*keep) *keep = malloc(n * d); memcpy(*keep, PTR(g), n * d); u32 q; u8 *o = bc_decode(f->bytes, f->mtl == MTLPixelFormatBC3_RGBA, PTR(g), w, h, d, &q);
    [t->tex replaceRegion:MTLRegionMake3D(0, 0, 0, w, h, d) mipmapLevel:level slice:face withBytes:o bytesPerRow:q bytesPerImage:q * ((h + 3) / 4) * 4]; free(o);
  } else if (!([a[1] unsignedIntValue] & 0x10)) [t->tex replaceRegion:MTLRegionMake3D(0, 0, 0, w, h, d) mipmapLevel:level slice:face withBytes:PTR(g) bytesPerRow:p bytesPerImage:n]; guest_free(g); return 0;
}

static id<MTLFunction> function(Res *r, u32 ints) {
  if (!r->fns) r->fns = [NSMutableDictionary new]; NSNumber *k = @(ints); id f = r->fns[k]; if (f) return f == NSNull.null ? nil : f;
  static char text[1 << 19]; size_t n = r->text ? strlcpy(text, r->text, sizeof text) : sl_translate(r->code, r->words, "m", ints, text, sizeof text, &r->info); NSError *e; MTLCompileOptions *o = [MTLCompileOptions new]; o.mathMode = MTLMathModeSafe;
  if (n) { text[n] = 0; id<MTLLibrary> l = [dev newLibraryWithSource:[NSString stringWithFormat:@"%s%s", sl_prelude, text] options:o error:&e]; f = [l newFunctionWithName:@"m"]; if (!f) fprintf(stderr, "[d3d] shader compile: %s\n", e.localizedDescription.UTF8String); } else fprintf(stderr, "[d3d] shader translate: %s\n", r->info.error);
  r->fns[k] = f ? f : NSNull.null; return f;
}
// ---- render targets and passes
static MTLRenderPassDescriptor *pass(u32 flags, u32 color, float z, u32 stencil) {
  MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor new];
  for (int i = 0; i < 4; i++) if (rt[i]) { Res *t = texof(rt[i]); if (!t->tex || !(t->usage & 1)) continue; p.colorAttachments[i].texture = cur[RS + 194] && t->srgb ? t->srgb : t->tex; p.colorAttachments[i].level = rt[i]->level; p.colorAttachments[i].slice = rt[i]->face; p.colorAttachments[i].storeAction = MTLStoreActionStore;
    p.colorAttachments[i].loadAction = flags & 1 ? MTLLoadActionClear : MTLLoadActionLoad; p.colorAttachments[i].clearColor = MTLClearColorMake((color >> 16 & 255) / 255., (color >> 8 & 255) / 255., (color & 255) / 255., (color >> 24) / 255.); }
  if (ds) { id<MTLTexture> t = texof(ds)->tex; p.depthAttachment.texture = p.stencilAttachment.texture = t; p.depthAttachment.level = p.stencilAttachment.level = ds->level; p.depthAttachment.storeAction = p.stencilAttachment.storeAction = MTLStoreActionStore; p.depthAttachment.loadAction = flags & 2 ? MTLLoadActionClear : MTLLoadActionLoad; p.stencilAttachment.loadAction = flags & 4 ? MTLLoadActionClear : MTLLoadActionLoad; p.depthAttachment.clearDepth = z; p.stencilAttachment.clearStencil = stencil; }
  return p;
}
static int pass_srgb;
static void begin_pass(void) { if (enc && pass_srgb != (cur[RS + 194] != 0)) end_pass(); if (!enc) { pass_srgb = cur[RS + 194] != 0; enc = [commands() renderCommandEncoderWithDescriptor:pass(0, 0, 0, 0)]; } }
static id<MTLRenderPipelineState> clear_pipe(MTLRenderPassDescriptor *p, int color);
F(end_scene) { return 0; }
F(clear) {
  u32 n = A(1), rects = A(2), fl_ = A(3), col = A(4), st = A(6); float z = RF32(c, c->r[4] + 4 + 20); Res *t = texof(rt[0]); u32 w = dim(t->w, rt[0]->level), h = dim(t->h, rt[0]->level); u32 *v = cur + VIEW;
  int whole = !v[0] && !v[1] && v[2] >= w && v[3] >= h && !(n && rects) && !(cur[RS + 174] && (cur[SCISSOR] || cur[SCISSOR + 1] || cur[SCISSOR + 2] < w || cur[SCISSOR + 3] < h));
  if (whole) { end_pass(); pass_srgb = cur[RS + 194] != 0; enc = [commands() renderCommandEncoderWithDescriptor:pass(fl_, col, z, st)]; return 0; }
  // Partial clear: draw a rectangle that writes the requested planes.
  begin_pass(); MTLRenderPassDescriptor *p = pass(0, 0, 0, 0); id<MTLRenderPipelineState> ps = clear_pipe(p, fl_ & 1); if (!ps) return 0;
  MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new]; d.depthCompareFunction = MTLCompareFunctionAlways; d.depthWriteEnabled = (fl_ & 2) != 0; if (fl_ & 4) { MTLStencilDescriptor *s = [MTLStencilDescriptor new]; s.depthStencilPassOperation = MTLStencilOperationReplace; d.frontFaceStencil = d.backFaceStencil = s; }
  if (ds) [enc setDepthStencilState:[dev newDepthStencilStateWithDescriptor:d]]; [enc setStencilReferenceValue:st]; [enc setRenderPipelineState:ps]; [enc setCullMode:MTLCullModeNone]; [enc setTriangleFillMode:MTLTriangleFillModeFill]; [enc setDepthBias:0 slopeScale:0 clamp:0]; [enc setViewport:(MTLViewport){0, 0, w, h, 0, 1}];
  float args[5] = {(col >> 16 & 255) / 255.f, (col >> 8 & 255) / 255.f, (col & 255) / 255.f, (col >> 24) / 255.f, z}; [enc setVertexBytes:&args[4] length:4 atIndex:0]; [enc setFragmentBytes:args length:16 atIndex:0];
  for (u32 i = 0; i < (n && rects ? n : 1); i++) { s32 r[4] = {v[0], v[1], v[0] + v[2], v[1] + v[3]}; if (n && rects) { s32 q[4]; memcpy(q, PTR(rects + 16 * i), 16); for (int k = 0; k < 2; k++) { if (q[k] > r[k]) r[k] = q[k]; if (q[k + 2] < r[k + 2]) r[k + 2] = q[k + 2]; } } if (r[2] > (s32)w) r[2] = w; if (r[3] > (s32)h) r[3] = h; if (r[0] >= r[2] || r[1] >= r[3]) continue; [enc setScissorRect:(MTLScissorRect){r[0], r[1], r[2] - r[0], r[3] - r[1]}]; [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; }
  return 0;
}
static const char util_src[] = "#include <metal_stdlib>\nusing namespace metal;\nstruct V { float4 p [[position]]; float2 t; };\n"
  "vertex V fill(uint i [[vertex_id]], constant float &z [[buffer(0)]]) { float2 t(i == 1 ? 2 : 0, i == 2 ? 2 : 0); return {float4(t.x * 2 - 1, 1 - t.y * 2, z, 1), t}; }\n"
  "fragment float4 solid(V v [[stage_in]], constant float4 &c [[buffer(0)]]) { return c; }\n"
  "fragment float4 copy(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant float4 &r [[buffer(0)]]) { return t.sample(s, r.xy + v.t * r.zw); }\n";
static id<MTLLibrary> util; 
static id<MTLRenderPipelineState> clear_pipe(MTLRenderPassDescriptor *p, int color) {
  NSMutableString *k = [NSMutableString stringWithFormat:@"clear%d", color]; for (int i = 0; i < 4; i++) [k appendFormat:@",%lu", (unsigned long)p.colorAttachments[i].texture.pixelFormat]; [k appendFormat:@",%d", ds != nil]; id s = pipes[k]; if (s) return s;
  MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = [util newFunctionWithName:@"fill"]; d.fragmentFunction = [util newFunctionWithName:@"solid"]; for (int i = 0; i < 4; i++) { d.colorAttachments[i].pixelFormat = p.colorAttachments[i].texture.pixelFormat; d.colorAttachments[i].writeMask = color ? MTLColorWriteMaskAll : 0; }
  if (ds) d.depthAttachmentPixelFormat = d.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8; NSError *e; s = [dev newRenderPipelineStateWithDescriptor:d error:&e]; if (!s) { fprintf(stderr, "[d3d] clear pipeline: %s\n", e.localizedDescription.UTF8String); return nil; } pipes[k] = s; return s;
}
static id<MTLRenderPipelineState> copy_pipe(MTLPixelFormat f) { NSString *k = [NSString stringWithFormat:@"copy%lu", (unsigned long)f]; id s = pipes[k]; if (s) return s; MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = [util newFunctionWithName:@"fill"]; d.fragmentFunction = [util newFunctionWithName:@"copy"]; d.colorAttachments[0].pixelFormat = f; s = [dev newRenderPipelineStateWithDescriptor:d error:nil]; if (s) pipes[k] = s; return s; }
static void copy_quad(id<MTLTexture> src, float *r, id<MTLTexture> dst, int level, int face, MTLViewport v, int linear) {
  end_pass(); MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor new]; p.colorAttachments[0].texture = dst; p.colorAttachments[0].level = level; p.colorAttachments[0].slice = face; p.colorAttachments[0].loadAction = MTLLoadActionLoad; p.colorAttachments[0].storeAction = MTLStoreActionStore; id<MTLRenderPipelineState> s = copy_pipe(dst.pixelFormat); if (!s) return;
  id<MTLRenderCommandEncoder> e = [commands() renderCommandEncoderWithDescriptor:p]; MTLSamplerDescriptor *q = [MTLSamplerDescriptor new]; if (linear) q.minFilter = q.magFilter = MTLSamplerMinMagFilterLinear; float z = 0; [e setRenderPipelineState:s]; [e setViewport:v]; [e setScissorRect:(MTLScissorRect){v.originX, v.originY, v.width, v.height}]; [e setVertexBytes:&z length:4 atIndex:0]; [e setFragmentBytes:r length:16 atIndex:0]; [e setFragmentTexture:src atIndex:0]; [e setFragmentSamplerState:[dev newSamplerStateWithDescriptor:q] atIndex:0]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; [e endEncoding];
}
F(stretch) {
  Res *s = obj(c, A(1)), *d = obj(c, A(3)); if (!s || !d) return INVALIDCALL; Res *st = texof(s), *dt = texof(d); u32 sw = dim(st->w, s->level), sh = dim(st->h, s->level), dw = dim(dt->w, d->level), dh = dim(dt->h, d->level); u32 a[4] = {0, 0, sw, sh}, b[4] = {0, 0, dw, dh}; if (A(2)) memcpy(a, PTR(A(2)), 16); if (A(4)) memcpy(b, PTR(A(4)), 16);
  if (st->tex.pixelFormat == dt->tex.pixelFormat && a[2] - a[0] == b[2] - b[0] && a[3] - a[1] == b[3] - b[1]) { end_pass(); id<MTLBlitCommandEncoder> e = [commands() blitCommandEncoder]; [e copyFromTexture:st->tex sourceSlice:s->face sourceLevel:s->level sourceOrigin:MTLOriginMake(a[0], a[1], 0) sourceSize:MTLSizeMake(a[2] - a[0], a[3] - a[1], 1) toTexture:dt->tex destinationSlice:d->face destinationLevel:d->level destinationOrigin:MTLOriginMake(b[0], b[1], 0)]; [e endEncoding]; return 0; }
  if (!(dt->usage & 1)) return INVALIDCALL; id<MTLTexture> src = s->level || s->face ? [st->tex newTextureViewWithPixelFormat:st->tex.pixelFormat textureType:MTLTextureType2D levels:NSMakeRange(s->level, 1) slices:NSMakeRange(s->face, 1)] : st->tex;
  float r[4] = {(float)a[0] / sw, (float)a[1] / sh, (float)(a[2] - a[0]) / sw, (float)(a[3] - a[1]) / sh}; copy_quad(src, r, dt->tex, d->level, d->face, (MTLViewport){b[0], b[1], b[2] - b[0], b[3] - b[1], 0, 1}, A(5) == 2); return 0;
}
static u32 copy_tex(Res *s, Res *d) { Res *st = texof(s), *dt = texof(d); if (st->tex.pixelFormat != dt->tex.pixelFormat) return INVALIDCALL; end_pass(); id<MTLBlitCommandEncoder> e = [commands() blitCommandEncoder]; [e copyFromTexture:st->tex sourceSlice:s->face sourceLevel:s->level sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(dim(st->w, s->level), dim(st->h, s->level), 1) toTexture:dt->tex destinationSlice:d->face destinationLevel:d->level destinationOrigin:MTLOriginMake(0, 0, 0)]; [e endEncoding]; return 0; }
F(read_target) { u32 e = copy_tex(obj(c, A(1)), obj(c, A(2))); flush(1); return e; }
F(update_surface) { Res *s = obj(c, A(1)), *d = obj(c, A(3)); if (A(2) || A(4)) { u32 r[4] = {0, 0, dim(texof(s)->w, s->level), dim(texof(s)->h, s->level)}, o[2] = {0, 0}; if (A(2)) memcpy(r, PTR(A(2)), 16); if (A(4)) memcpy(o, PTR(A(4)), 8); end_pass(); id<MTLBlitCommandEncoder> e = [commands() blitCommandEncoder]; [e copyFromTexture:texof(s)->tex sourceSlice:s->face sourceLevel:s->level sourceOrigin:MTLOriginMake(r[0], r[1], 0) sourceSize:MTLSizeMake(r[2] - r[0], r[3] - r[1], 1) toTexture:texof(d)->tex destinationSlice:d->face destinationLevel:d->level destinationOrigin:MTLOriginMake(o[0], o[1], 0)]; [e endEncoding]; return 0; } return copy_tex(s, d); }
F(update_texture) { Res *s = obj(c, A(1)), *d = obj(c, A(2)); if (s->tex.pixelFormat != d->tex.pixelFormat) return INVALIDCALL; end_pass(); u32 skip = 0; while (skip < s->levels && dim(s->w, skip) > d->w) skip++; id<MTLBlitCommandEncoder> e = [commands() blitCommandEncoder]; for (u32 l = 0; l < d->levels && l + skip < s->levels; l++) for (int k = 0; k < (d->kind == CUBE ? 6 : 1); k++) [e copyFromTexture:s->tex sourceSlice:k sourceLevel:l + skip sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(dim(d->w, l), dim(d->h, l), d->kind == VOLUME ? dim(d->d, l) : 1) toTexture:d->tex destinationSlice:k destinationLevel:l destinationOrigin:MTLOriginMake(0, 0, 0)]; [e endEncoding]; return 0; }
F(color_fill) { Res *r = obj(c, A(1)), *t = texof(r); if (!(t->usage & 1)) return 0; end_pass(); MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor new]; u32 k = A(3); p.colorAttachments[0].texture = t->tex; p.colorAttachments[0].level = r->level; p.colorAttachments[0].slice = r->face; p.colorAttachments[0].loadAction = MTLLoadActionClear; p.colorAttachments[0].storeAction = MTLStoreActionStore; p.colorAttachments[0].clearColor = MTLClearColorMake((k >> 16 & 255) / 255., (k >> 8 & 255) / 255., (k & 255) / 255., (k >> 24) / 255.); [[commands() renderCommandEncoderWithDescriptor:p] endEncoding]; return 0; }

// ---- pipeline, depth and sampler objects
static MTLCompareFunction cmp(u32 v) { return v >= 1 && v <= 8 ? (MTLCompareFunction)(v - 1) : MTLCompareFunctionAlways; }
static MTLStencilOperation sop(u32 v) { static const MTLStencilOperation t[] = {0, MTLStencilOperationKeep, MTLStencilOperationZero, MTLStencilOperationReplace, MTLStencilOperationIncrementClamp, MTLStencilOperationDecrementClamp, MTLStencilOperationInvert, MTLStencilOperationIncrementWrap, MTLStencilOperationDecrementWrap}; return v < 9 ? t[v] : 0; }
static MTLBlendFactor factor(u32 v, int alpha) { switch (v) { case 1: return MTLBlendFactorZero; case 2: return MTLBlendFactorOne; case 3: return MTLBlendFactorSourceColor; case 4: return MTLBlendFactorOneMinusSourceColor; case 5: case 12: return MTLBlendFactorSourceAlpha; case 6: case 13: return MTLBlendFactorOneMinusSourceAlpha; case 7: return MTLBlendFactorDestinationAlpha; case 8: return MTLBlendFactorOneMinusDestinationAlpha; case 9: return MTLBlendFactorDestinationColor; case 10: return MTLBlendFactorOneMinusDestinationColor; case 11: return MTLBlendFactorSourceAlphaSaturated; case 14: return alpha ? MTLBlendFactorBlendAlpha : MTLBlendFactorBlendColor; case 15: return alpha ? MTLBlendFactorOneMinusBlendAlpha : MTLBlendFactorOneMinusBlendColor; default: return MTLBlendFactorOne; } }
static MTLBlendOperation bop(u32 v) { switch (v) { case 2: return MTLBlendOperationSubtract; case 3: return MTLBlendOperationReverseSubtract; case 4: return MTLBlendOperationMin; case 5: return MTLBlendOperationMax; default: return MTLBlendOperationAdd; } }
static const struct { MTLVertexFormat f; u8 n, i; } vtypes[] = {{MTLVertexFormatFloat, 4}, {MTLVertexFormatFloat2, 8}, {MTLVertexFormatFloat3, 12}, {MTLVertexFormatFloat4, 16}, {MTLVertexFormatUChar4Normalized_BGRA, 4}, {MTLVertexFormatUChar4, 4, 1}, {MTLVertexFormatShort2, 4, 2}, {MTLVertexFormatShort4, 8, 2}, {MTLVertexFormatUChar4Normalized, 4}, {MTLVertexFormatShort2Normalized, 4}, {MTLVertexFormatShort4Normalized, 8}, {MTLVertexFormatUShort2Normalized, 4}, {MTLVertexFormatUShort4Normalized, 8}, {0}, {0}, {MTLVertexFormatHalf2, 4}, {MTLVertexFormatHalf4, 8}};
static id<MTLRenderPipelineState> pipeline(Res *vs, Res *ps, Res *dc, const u32 *strides, u32 *streams) {
  struct { u32 vs, ps, dc, st[16], fr[16], rs[12], fmt[5]; } k; memset(&k, 0, sizeof k); k.vs = vs->text ? vs->type : cur[VS]; k.ps = ps->text ? ps->type : cur[PS]; k.dc = cur[DCL]; for (int i = 0; i < 16; i++) { k.st[i] = strides[i]; k.fr[i] = cur[STREAM + 4 * i + 3] >> 30; }
  static const u8 rs[] = {27, 19, 20, 171, 206, 207, 208, 209, 168, 190, 191, 192}; for (int i = 0; i < 12; i++) k.rs[i] = cur[RS + rs[i]]; if (!k.rs[0]) memset(k.rs + 1, 0, 28);
  for (int i = 0; i < 4; i++) if (rt[i]) { Res *t = texof(rt[i]); k.fmt[i] = (u32)(pass_srgb && t->srgb ? t->srgb : t->tex).pixelFormat; } k.fmt[4] = ds != nil;
  NSData *key = [NSData dataWithBytes:&k length:sizeof k]; id s = pipes[key]; if (s) return s == NSNull.null ? nil : s;
  // Integer vertex formats need a shader variant that reads them as integers.
  u32 ints = 0; if (!vs->info.input_count) function(vs, 0);
  for (int i = 0; i < vs->info.input_count; i++) for (int e = 0; e < dc->nel; e++) if (dc->el[e].usage == vs->info.input[i].usage && dc->el[e].index == vs->info.input[i].index && dc->el[e].type < 17 && vtypes[dc->el[e].type].i) { ints |= 1u << vs->info.input[i].reg; if (vtypes[dc->el[e].type].i == 2) ints |= 0x10000u << vs->info.input[i].reg; }
  MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = function(vs, ints); d.fragmentFunction = function(ps, 0); MTLVertexDescriptor *v = [MTLVertexDescriptor new];
  for (int i = 0; i < vs->info.input_count; i++) { SlInput in = vs->info.input[i]; int e = 0; while (e < dc->nel && !(dc->el[e].usage == in.usage && dc->el[e].index == in.index)) e++;
    if (e < dc->nel && dc->el[e].type < 17 && vtypes[dc->el[e].type].f && strides[dc->el[e].stream]) { Element *x = &dc->el[e]; v.attributes[in.reg].format = vtypes[x->type].f; v.attributes[in.reg].offset = x->offset; v.attributes[in.reg].bufferIndex = x->stream; v.layouts[x->stream].stride = strides[x->stream]; if (k.fr[x->stream] == 2) v.layouts[x->stream].stepFunction = MTLVertexStepFunctionPerInstance; }
    else { v.attributes[in.reg].format = ints >> in.reg & 1 ? (ints >> (in.reg + 16) & 1 ? MTLVertexFormatInt4 : MTLVertexFormatUInt4) : MTLVertexFormatFloat4; v.attributes[in.reg].bufferIndex = 20; v.layouts[20].stride = 16; v.layouts[20].stepFunction = MTLVertexStepFunctionConstant; v.layouts[20].stepRate = 0; } }
  if (!vs->info.input_count) { v.attributes[0].format = MTLVertexFormatFloat4; v.attributes[0].bufferIndex = 20; v.layouts[20].stride = 16; v.layouts[20].stepFunction = MTLVertexStepFunctionConstant; v.layouts[20].stepRate = 0; }
  d.vertexDescriptor = v; if (ds) d.depthAttachmentPixelFormat = d.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
  for (int i = 0; i < 4; i++) if (k.fmt[i]) { MTLRenderPipelineColorAttachmentDescriptor *a = d.colorAttachments[i]; a.pixelFormat = k.fmt[i]; u32 m = k.rs[8 + i]; a.writeMask = (m & 1 ? MTLColorWriteMaskRed : 0) | (m & 2 ? MTLColorWriteMaskGreen : 0) | (m & 4 ? MTLColorWriteMaskBlue : 0) | (m & 8 ? MTLColorWriteMaskAlpha : 0);
    if (k.rs[0]) { u32 sb = k.rs[1], db = k.rs[2]; if (sb == 12) db = 6; if (sb == 13) db = 5; a.blendingEnabled = YES; a.sourceRGBBlendFactor = factor(sb, 0); a.destinationRGBBlendFactor = factor(db, 0); a.rgbBlendOperation = bop(k.rs[3]); int sep = k.rs[4] != 0; a.sourceAlphaBlendFactor = factor(sep ? k.rs[5] : sb, 1); a.destinationAlphaBlendFactor = factor(sep ? k.rs[6] : db, 1); a.alphaBlendOperation = bop(sep ? k.rs[7] : k.rs[3]); } }
  NSError *e; s = d.vertexFunction && d.fragmentFunction ? [dev newRenderPipelineStateWithDescriptor:d error:&e] : nil; if (!s && d.vertexFunction && d.fragmentFunction) fprintf(stderr, "[d3d] pipeline: %s\n", e.localizedDescription.UTF8String); pipes[key] = s ? s : NSNull.null; return s;
}
static id<MTLDepthStencilState> depth_state(void) {
  u32 k[14]; static const u8 r[] = {7, 14, 23, 52, 53, 54, 55, 56, 58, 59, 185, 186, 187, 188}; for (int i = 0; i < 14; i++) k[i] = cur[RS + r[i]]; u32 f = cur[RS + 189]; NSMutableData *key = [NSMutableData dataWithBytes:k length:sizeof k]; [key appendBytes:&f length:4]; id s = depths[key]; if (s) return s;
  MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new]; if (k[0]) { d.depthCompareFunction = cmp(k[2]); d.depthWriteEnabled = k[1] != 0; } else d.depthCompareFunction = MTLCompareFunctionAlways;
  if (k[3]) { MTLStencilDescriptor *a = [MTLStencilDescriptor new]; a.stencilFailureOperation = sop(k[4]); a.depthFailureOperation = sop(k[5]); a.depthStencilPassOperation = sop(k[6]); a.stencilCompareFunction = cmp(k[7]); a.readMask = k[8]; a.writeMask = k[9]; d.frontFaceStencil = a; MTLStencilDescriptor *b = [a copy]; if (k[10]) { b.stencilFailureOperation = sop(k[11]); b.depthFailureOperation = sop(k[12]); b.depthStencilPassOperation = sop(k[13]); b.stencilCompareFunction = cmp(f); } d.backFaceStencil = b; }
  s = [dev newDepthStencilStateWithDescriptor:d]; depths[key] = s; return s;
}
static id<MTLSamplerState> sampler(const u32 *w, int cube) {
  NSMutableData *key = [NSMutableData dataWithBytes:w length:48]; [key appendBytes:&cube length:4]; id s = samps[key]; if (s) return s; MTLSamplerDescriptor *d = [MTLSamplerDescriptor new]; static const MTLSamplerAddressMode ad[] = {2, 2, 3, 0, 5, 1}; // wrap, mirror, clamp, border, mirror once
  d.sAddressMode = ad[w[1] < 6 ? w[1] : 1]; d.tAddressMode = ad[w[2] < 6 ? w[2] : 1]; d.rAddressMode = ad[w[3] < 6 ? w[3] : 1]; if (cube) d.sAddressMode = d.tAddressMode = d.rAddressMode = MTLSamplerAddressModeClampToEdge; d.borderColor = w[4] >> 24 ? (w[4] & 0xffffff ? MTLSamplerBorderColorOpaqueWhite : MTLSamplerBorderColorOpaqueBlack) : MTLSamplerBorderColorTransparentBlack;
  d.magFilter = w[5] >= 2 ? MTLSamplerMinMagFilterLinear : 0; d.minFilter = w[6] >= 2 ? MTLSamplerMinMagFilterLinear : 0; d.mipFilter = w[7] == 0 ? MTLSamplerMipFilterNotMipmapped : w[7] == 1 ? MTLSamplerMipFilterNearest : MTLSamplerMipFilterLinear; if (w[6] == 3 || w[5] == 3) d.maxAnisotropy = w[10] < 1 ? 1 : w[10] > 16 ? 16 : w[10]; d.lodMinClamp = w[9];
  s = [dev newSamplerStateWithDescriptor:d]; samps[key] = s; return s;
}
// ---- drawing
typedef struct { float half_pixel[2]; int func; float ref, fog[4], fog_range[4]; } Tail;
static int prepare(const u32 *strides, id<MTLBuffer> up, u32 upat) {
  Res *vs = get(cur[VS]), *ps = get(cur[PS]), *dc = get(cur[DCL]); if (!dc) { ONCE("draw skipped: no vertex declaration\n"); return 0; } if (!vs) vs = fixed_vs(dc, !ps); if (!ps) ps = fixed_ps();
  if (!rt[0]) return 0; begin_pass(); id<MTLRenderPipelineState> p = pipeline(vs, ps, dc, strides, 0); if (!p) return 0; [enc setRenderPipelineState:p]; if (ds) { [enc setDepthStencilState:depth_state()]; [enc setStencilReferenceValue:cur[RS + 57]]; }
  const u32 *v = cur + VIEW;
  [enc setFrontFacingWinding:MTLWindingClockwise]; [enc setCullMode:cur[RS + 22] == 3 ? MTLCullModeBack : cur[RS + 22] == 2 ? MTLCullModeFront : MTLCullModeNone]; [enc setTriangleFillMode:cur[RS + 8] == 2 ? MTLTriangleFillModeLines : MTLTriangleFillModeFill]; [enc setDepthBias:fl(cur[RS + 195]) * 16777216.f slopeScale:fl(cur[RS + 175]) clamp:0];
  u32 bf = cur[RS + 193]; [enc setBlendColorRed:(bf >> 16 & 255) / 255.f green:(bf >> 8 & 255) / 255.f blue:(bf & 255) / 255.f alpha:(bf >> 24) / 255.f];
  if (up) [enc setVertexBuffer:up offset:upat atIndex:0]; else for (int i = 0; i < 16; i++) { Res *b = get(cur[STREAM + 4 * i]); if (b && b->buf) { b->used = frame; [enc setVertexBuffer:b->buf offset:cur[STREAM + 4 * i + 1] atIndex:i]; } }
  [enc setVertexBuffer:zeros offset:0 atIndex:20]; Tail tail = {{1.f / v[2], 1.f / v[3]}, cur[RS + 15] ? (int)cur[RS + 25] : 0, (cur[RS + 24] & 255) / 255.f};
  if (cur[RS + 28]) { fx_color(tail.fog, cur[RS + 34]); const float *pj = (const float *)(cur + XF + 16); int eye = pj[3] || pj[7] || pj[11] || pj[15] != 1; tail.fog[3] = cur[RS + 35] ? cur[RS + 35] + (eye ? 4 : 0) : 8; for (int i = 0; i < 3; i++) tail.fog_range[i] = fl(cur[RS + 36 + i]); }
  u32 vb = 0, pb = 0; (void)vb; (void)pb; if (vs->text) { float k[FX_VS][4]; fixed_vs_consts(k); [enc setVertexBytes:k length:sizeof k atIndex:16]; } else [enc setVertexBytes:cur + VF length:4096 atIndex:16]; [enc setVertexBytes:cur + VI length:256 atIndex:17]; [enc setVertexBytes:cur + VB length:64 atIndex:18]; [enc setVertexBytes:&tail length:48 atIndex:19]; if (ps->text) { float k[FX_PS][4]; fixed_ps_consts(k); [enc setFragmentBytes:k length:sizeof k atIndex:16]; } else [enc setFragmentBytes:cur + PF length:3584 atIndex:16]; [enc setFragmentBytes:cur + PI_ length:256 atIndex:17]; [enc setFragmentBytes:cur + PB length:64 atIndex:18]; [enc setFragmentBytes:&tail length:48 atIndex:19];
  static id<MTLTexture> none[5]; for (int stage = 0; stage < 2; stage++) for (int i = 0; i < 16; i++) { int kind = (stage ? vs : ps)->info.sampler[i]; if (!kind) continue; int q = stage ? 16 + i : i; if (q > 19) continue; Res *x = get(cur[TEX + q]); id<MTLTexture> m = x ? (cur[SAMP + q * 16 + 11] && x->srgb ? x->srgb : x->tex) : nil; int want = kind == 3 ? CUBE : kind == 4 ? VOLUME : TEXTURE;
    if (!m || x->kind != want) { if (!none[kind]) { MTLTextureDescriptor *d = [MTLTextureDescriptor new]; d.textureType = kind == 3 ? MTLTextureTypeCube : kind == 4 ? MTLTextureType3D : MTLTextureType2D; d.pixelFormat = MTLPixelFormatRGBA8Unorm; d.width = d.height = 1; none[kind] = [dev newTextureWithDescriptor:d]; u32 black = 0xff000000; for (int k = 0; k < (kind == 3 ? 6 : 1); k++) [none[kind] replaceRegion:MTLRegionMake3D(0, 0, 0, 1, 1, 1) mipmapLevel:0 slice:k withBytes:&black bytesPerRow:4 bytesPerImage:4]; } m = none[kind]; }
    // Sampling the surface being drawn to is undefined; end the pass so earlier draws are visible.
    id<MTLSamplerState> s = sampler(cur + SAMP + q * 16, kind == 3); if (stage) { [enc setVertexTexture:m atIndex:i]; [enc setVertexSamplerState:s atIndex:i]; } else { [enc setFragmentTexture:m atIndex:i]; [enc setFragmentSamplerState:s atIndex:i]; } }
  return 1;
}
static MTLPrimitiveType ptype(u32 p) { static const MTLPrimitiveType t[] = {0, MTLPrimitiveTypePoint, MTLPrimitiveTypeLine, MTLPrimitiveTypeLineStrip, MTLPrimitiveTypeTriangle, MTLPrimitiveTypeTriangleStrip, MTLPrimitiveTypeTriangle}; return t[p < 7 ? p : 4]; }
static id<MTLBuffer> fan(u32 n, const void *idx, int wide) { id<MTLBuffer> b = [dev newBufferWithLength:12 * n options:0]; u32 *o = b.contents; for (u32 i = 0; i < n; i++) for (int k = 0; k < 3; k++) { u32 v = k ? i + k : 0; o[3 * i + k] = !idx ? v : wide ? ((const u32 *)idx)[v] : ((const u16 *)idx)[v]; } return b; }

F(draw) { u32 s[16]; strides_of(s); u32 p = A(1), at = A(2), n = A(3); if (!n) return 0; measure_stream(at, verts(p, n)); if (!prepare(s, nil, 0)) return 0; note(); if (skipped()) return 0; EACH if (p == 6) [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 * n indexType:MTLIndexTypeUInt32 indexBuffer:fan(n, 0, 0) indexBufferOffset:0 instanceCount:1 baseVertex:at baseInstance:0]; else [enc drawPrimitives:ptype(p) vertexStart:at vertexCount:verts(p, n)]; return 0; }
F(draw_indexed) { u32 s[16]; strides_of(s); u32 p = A(1), start = A(5), n = A(6); s32 bv = A(2); Res *ib = get(cur[IB]); if (!n || !ib) return 0; measure_stream(bv + A(3), A(4)); if (!prepare(s, nil, 0)) return 0; note(); if (skipped()) return 0; ib->used = frame; int wide = ib->format == 102; u32 at = start * (wide ? 4 : 2);
  EACH if (p == 6) [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 * n indexType:MTLIndexTypeUInt32 indexBuffer:fan(n, (u8 *)ib->buf.contents + at, wide) indexBufferOffset:0 instanceCount:instances() baseVertex:bv baseInstance:0]; else [enc drawIndexedPrimitives:ptype(p) indexCount:verts(p, n) indexType:wide ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16 indexBuffer:ib->buf indexBufferOffset:at instanceCount:instances() baseVertex:bv baseInstance:0]; return 0; }
F(draw_up) { u32 p = A(1), n = A(2), st = A(4), k = verts(p, n), s[16] = {st}; if (!n) return 0; id<MTLBuffer> b = [dev newBufferWithBytes:PTR(A(3)) length:k * st options:0]; measure(PTR(A(3)), k, st); if (prepare(s, b, 0)) { note(); if (skipped()) return 0; EACH if (p == 6) [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 * n indexType:MTLIndexTypeUInt32 indexBuffer:fan(n, 0, 0) indexBufferOffset:0]; else [enc drawPrimitives:ptype(p) vertexStart:0 vertexCount:k]; } memset(cur + STREAM, 0, 16); return 0; }
F(draw_iup) { u32 p = A(1), lo = A(2), nv = A(3), n = A(4), st = A(8), s[16] = {st}; int wide = A(6) == 102; if (!n) return 0; id<MTLBuffer> b = [dev newBufferWithBytes:PTR(A(7)) length:(lo + nv) * st options:0]; measure((u8 *)PTR(A(7)) + lo * st, nv, st); if (prepare(s, b, 0)) { note(); if (skipped()) return 0; EACH if (p == 6) [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 * n indexType:MTLIndexTypeUInt32 indexBuffer:fan(n, PTR(A(5)), wide) indexBufferOffset:0]; else [enc drawIndexedPrimitives:ptype(p) indexCount:verts(p, n) indexType:wide ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16 indexBuffer:[dev newBufferWithBytes:PTR(A(5)) length:verts(p, n) * (wide ? 4 : 2) options:0] indexBufferOffset:0]; } memset(cur + STREAM, 0, 16); cur[IB] = 0; return 0; }

// ---- presentation
static void screenshot(id<MTLTexture> t) { // SHOT=path writes the newest frame every 60 frames as an uncompressed TGA
  NSString *name; const char *path = getenv("SHOT"); static char asked[512]; if (win_capture[0]) { strcpy(asked, win_capture); win_capture[0] = 0; path = asked; } else if (!path || frame % 60) return; else asked[0] = 0; static char keep[512]; if (!asked[0] && getenv("SHOTS")) { snprintf(keep, sizeof keep, "%s/%05llu.tga", getenv("SHOTS"), frame); path = keep; } name = @(path); end_pass(); u32 w = (u32)t.width, h = (u32)t.height; id<MTLBuffer> b = [dev newBufferWithLength:w * h * 4 options:0]; id<MTLBlitCommandEncoder> e = [commands() blitCommandEncoder]; [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1) toBuffer:b destinationOffset:0 destinationBytesPerRow:w * 4 destinationBytesPerImage:w * h * 4]; [e endEncoding];
  [commands() addCompletedHandler:^(id<MTLCommandBuffer> _) { FILE *f = fopen(name.UTF8String, "wb"); if (!f) return; u8 hd[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, w & 255, w >> 8, h & 255, h >> 8, 32, 0x20}; fwrite(hd, 1, 18, f); u8 *p = b.contents; for (u32 i = 3; i < w * h * 4; i += 4) p[i] = 255; fwrite(p, 1, w * h * 4, f); fclose(f); }];
}
// The menus are 4:3 and leave the sides of a wider screen alone, which would keep showing the last full-screen picture there. The games
// draw everything anew for each frame, so the next one starts black.
static void sides(void) { // black beside the pause menu, which darkens only its own 4:3 part of the map
  extern float touch_sides; u32 w = back->w, h = back->h, side = touch_sides * w + .5f; if (!side) return;
  end_pass(); Res *keep[4], *kd = ds; for (int i = 0; i < 4; i++) { keep[i] = rt[i]; rt[i] = i ? nil : back; } ds = nil; begin_pass(); id<MTLRenderPipelineState> ps = clear_pipe(pass(0, 0, 0, 0), 1);
  if (ps) {
    float black[4] = {0, 0, 0, 1}, z = 0; [enc setRenderPipelineState:ps]; [enc setCullMode:MTLCullModeNone]; [enc setTriangleFillMode:MTLTriangleFillModeFill]; [enc setViewport:(MTLViewport){0, 0, w, h, 0, 1}]; [enc setVertexBytes:&z length:4 atIndex:0]; [enc setFragmentBytes:black length:16 atIndex:0];
    for (int i = 0; i < 2; i++) { [enc setScissorRect:(MTLScissorRect){i ? w - side : 0, 0, side, h}]; [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; }
  }
  end_pass(); for (int i = 0; i < 4; i++) rt[i] = keep[i]; ds = kd;
}
static void wipe(void) {
  MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor new]; p.colorAttachments[0].texture = back->tex; p.colorAttachments[0].loadAction = MTLLoadActionClear; p.colorAttachments[0].storeAction = MTLStoreActionStore; p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
  [[commands() renderCommandEncoderWithDescriptor:p] endEncoding];
}
// The game's thread never returns to a run loop, so the objects Metal hands out while a frame is drawn are let go here, once a frame.
extern void *objc_autoreleasePoolPush(void); extern void objc_autoreleasePoolPop(void *);
F(present) {
  @autoreleasepool {
    sides(); screenshot(back->tex); end_pass(); CAMetalLayer *l = (__bridge CAMetalLayer *)win_layer(); id<CAMetalDrawable> d = [l nextDrawable]; if (d) { float r[4] = {0, 0, 1, 1}; copy_quad(back->tex, r, d.texture, 0, 0, (MTLViewport){0, 0, d.texture.width, d.texture.height, 0, 1}, 1); [commands() presentDrawable:d]; } wipe();
    dispatch_semaphore_t s = slots; [commands() addCompletedHandler:^(id<MTLCommandBuffer> b) { if (b.error) fprintf(stderr, "[d3d] GPU: %s\n", b.error.localizedDescription.UTF8String); dispatch_semaphore_signal(s); }]; flush(0); dispatch_semaphore_wait(slots, DISPATCH_TIME_FOREVER);
    @synchronized(all) { frame++; panels_frame(); touch_apply(c); [dying[frame & 3] removeAllObjects]; } if (trace_d3d && frame % 60 == 0) fprintf(stderr, "[d3d] frame %llu, %llu draws in last 60, %.1f s, %u MB left\n", frame, draws, clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9 - started, left_mb()); if (frame % 60 == 0) draws = 0; win_pump();
  }
  static __thread void *pool; if (pool) objc_autoreleasePoolPop(pool); pool = objc_autoreleasePoolPush();
  return 0;
}
u32 device_create(Cpu *c, u32 d3d, u32 window, u32 flags, u32 pp, u32 out) {
  dev = MTLCreateSystemDefaultDevice(); if (!dev) return NOTAVAILABLE; no_bc = !dev.supportsBCTextureCompression || getenv("NO_BC"); if (no_bc) fprintf(stderr, "[d3d] DXT textures are decoded on the CPU\n"); trace_d3d = getenv("TRACE_D3D") != 0; started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; all = [NSMutableDictionary new]; for (int i = 0; i < 4; i++) dying[i] = [NSMutableArray new]; queue = [dev newCommandQueue]; slots = dispatch_semaphore_create(FRAMES - 1); pipes = [NSMutableDictionary new]; depths = [NSMutableDictionary new]; samps = [NSMutableDictionary new];
  float z[4] = {0, 0, 0, 1}; zeros = [dev newBufferWithBytes:z length:16 options:0]; NSError *e; util = [dev newLibraryWithSource:@(util_src) options:nil error:&e]; if (!util) { fprintf(stderr, "[d3d] %s\n", e.localizedDescription.UTF8String); return NOTAVAILABLE; }
  u32 k[4] = {0, 1, window, flags}; memcpy(creation, k, 16); u32 p[14]; memcpy(p, PTR(pp), 56); fprintf(stderr, "Direct3D device: %ux%u format %u samples %u windowed %u depth %u flags %x on %s\n", p[0], p[1], p[2], p[4], p[8], p[10], flags, dev.name.UTF8String);
  static u32 vt; d3d_ = d3d; u32 r = setup(c, pp); if (r) return r; self_ = com_new(device_methods, &vt, 0); W32(c, out, self_); return 0;
}
