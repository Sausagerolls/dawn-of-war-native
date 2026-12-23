#include "game.h"
// The parts of IDirect3DDevice9 that do not depend on the graphics library: objects, state, and where each draw lands.
// device.m (Metal) and gles.c (OpenGL ES) define Res and get(), then include this file, then supply the functions declared here.
#define M(n, args, f) {n, 4 * (args), f}
static Res *make(int kind); static u32 wrap(Res *r, const Host *methods, u32 *vt); static void retire(u32 id);
static u32 create_tex(Cpu *c, Res *r); static u32 lock_level(Cpu *c, Res *r, int face, int level, u32 out, u32 rect, u32 flags, int box); static u32 unlock_level(Res *t, int face, int level);
static void buf_make(Res *r), buf_put(Res *r);            // a new buffer; the guest's copy changed
static void end_pass(void), flush(int wait);
static void region(const double view[4], float near, float far, const s32 clip[4]); // clip: left, top, right, bottom
static void peek(Res *t, u32 px[4]);                       // the first bytes of a texture, for the draw list
static void screen_ready(u32 w, u32 h);
F(end_scene); F(clear); F(stretch); F(read_target); F(update_surface); F(update_texture); F(color_fill); F(draw); F(draw_indexed); F(draw_up); F(draw_iup); F(present);

static Res *obj(Cpu *c, u32 p) { return p ? get(ID(p)) : nil; }
static u32 idof(Cpu *c, u32 p) { return p ? ID(p) : 0; }
static void set(u32 i, u32 v) { if (rec) { rec->w[i] = v; rec->on[i] = 1; } else cur[i] = v; }
static float fl(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 bits(float f) { u32 v; memcpy(&v, &f, 4); return v; }
#define ONCE(...) do { static int done_; if (!done_++) fprintf(stderr, "[d3d] " __VA_ARGS__); } while (0)
static u32 dim(u32 v, u32 l) { v >>= l; return v ? v : 1; }

// ---- objects
// A released object can still be bound, so the host side lives for a few more frames.
F(release) { u32 p = THIS, n = __atomic_sub_fetch((u32 *)PTR(p + 4), 1, __ATOMIC_SEQ_CST); if (n) return n; retire(ID(p)); guest_free(p); return 0; }
F(ok) { return 0; } F(get_device) { W32(c, A(1), self_); __atomic_add_fetch((u32 *)PTR(self_ + 4), 1, __ATOMIC_SEQ_CST); return 0; } F(notfound) { return 0x88760866; } F(invalid) { return INVALIDCALL; }
F(type_) { static const u8 t[] = {0, 3, 5, 4, 1, 2, 6, 7}; return t[obj(c, THIS)->kind]; } F(levels_) { return obj(c, THIS)->levels; }
static void desc(Cpu *c, u32 p, Res *r, int level) { W32(c, p, r->format); W32(c, p + 4, 1); W32(c, p + 8, r->usage); W32(c, p + 12, r->pool); W32(c, p + 16, 0); W32(c, p + 20, 0); W32(c, p + 24, dim(r->w, level)); W32(c, p + 28, dim(r->h, level)); }

// ---- surfaces: one level and face of a texture
static Res *texof(Res *r) { return r->parent ? r->parent : r; }
F(sf_desc) { Res *r = obj(c, THIS); desc(c, A(1), texof(r), r->level); return 0; } F(sf_lock) { Res *r = obj(c, THIS); return lock_level(c, texof(r), r->face, r->level, A(1), A(2), A(3), 0); } F(sf_unlock) { Res *r = obj(c, THIS); return unlock_level(texof(r), r->face, r->level); }
F(sf_container) { Res *r = obj(c, THIS); if (!r->parent || !r->parent->guest) return 0x80004002; W32(c, A(2), r->parent->guest); __atomic_add_fetch((u32 *)PTR(r->parent->guest + 4), 1, __ATOMIC_SEQ_CST); return 0; }
#define BASE(t) M(t "::QueryInterface", 3, com_query), M(t "::AddRef", 1, com_addref), M(t "::Release", 1, release), M(t "::GetDevice", 2, get_device)
#define RESOURCE(t) BASE(t), M(t "::SetPrivateData", 5, ok), M(t "::GetPrivateData", 4, notfound), M(t "::FreePrivateData", 2, ok), M(t "::SetPriority", 2, ok), M(t "::GetPriority", 1, ok), M(t "::PreLoad", 1, ok), M(t "::GetType", 1, type_)
#define TEXBASE(t) RESOURCE(t), M(t "::SetLOD", 2, ok), M(t "::GetLOD", 1, ok), M(t "::GetLevelCount", 1, levels_), M(t "::SetAutoGenFilterType", 2, ok), M(t "::GetAutoGenFilterType", 1, ok), M(t "::GenerateMipSubLevels", 1, ok)
static const Host surface_m[] = {RESOURCE("Surface"), M("Surface::GetContainer", 3, sf_container), M("Surface::GetDesc", 2, sf_desc), M("Surface::LockRect", 4, sf_lock), M("Surface::UnlockRect", 1, sf_unlock), M("Surface::GetDC", 2, invalid), M("Surface::ReleaseDC", 2, invalid), {0}};
static u32 surface_vt; static u32 surface(Cpu *c, Res *t, int face, int level) { Res *s = make(SURFACE); s->parent = t; s->face = face; s->level = level; return wrap(s, surface_m, &surface_vt); }
F(tx_desc) { Res *r = obj(c, THIS); if (A(1) >= r->levels) return INVALIDCALL; desc(c, A(2), r, A(1)); return 0; }
F(tx_surface) { Res *r = obj(c, THIS); if (A(1) >= r->levels) return INVALIDCALL; W32(c, A(2), surface(c, r, 0, A(1))); return 0; }
F(tx_lock) { return lock_level(c, obj(c, THIS), 0, A(1), A(2), A(3), A(4), 0); } F(tx_unlock) { return unlock_level(obj(c, THIS), 0, A(1)); }
F(cb_surface) { W32(c, A(3), surface(c, obj(c, THIS), A(1), A(2))); return 0; } F(cb_lock) { return lock_level(c, obj(c, THIS), A(1), A(2), A(3), A(4), A(5), 0); } F(cb_unlock) { return unlock_level(obj(c, THIS), A(1), A(2)); }
static void vol_desc(Cpu *c, u32 p, Res *r, int l) { W32(c, p, r->format); W32(c, p + 4, 2); W32(c, p + 8, r->usage); W32(c, p + 12, r->pool); W32(c, p + 16, dim(r->w, l)); W32(c, p + 20, dim(r->h, l)); W32(c, p + 24, dim(r->d, l)); }
F(vt_desc) { vol_desc(c, A(2), obj(c, THIS), A(1)); return 0; } F(vt_lock) { return lock_level(c, obj(c, THIS), 0, A(1), A(2), A(3), A(4), 1); } F(vt_unlock) { return unlock_level(obj(c, THIS), 0, A(1)); }
F(vl_desc) { Res *r = obj(c, THIS); vol_desc(c, A(1), r->parent, r->level); return 0; } F(vl_lock) { Res *r = obj(c, THIS); return lock_level(c, r->parent, 0, r->level, A(1), A(2), A(3), 1); } F(vl_unlock) { Res *r = obj(c, THIS); return unlock_level(r->parent, 0, r->level); }
static const Host volume_m[] = {BASE("Volume"), M("Volume::SetPrivateData", 5, ok), M("Volume::GetPrivateData", 4, notfound), M("Volume::FreePrivateData", 2, ok), M("Volume::GetContainer", 3, sf_container), M("Volume::GetDesc", 2, vl_desc), M("Volume::LockBox", 4, vl_lock), M("Volume::UnlockBox", 1, vl_unlock), {0}};
F(vt_level) { static u32 vt; Res *s = make(VOLSURF); s->parent = obj(c, THIS); s->level = A(1); W32(c, A(2), wrap(s, volume_m, &vt)); return 0; }
static const Host texture_m[] = {TEXBASE("Texture"), M("Texture::GetLevelDesc", 3, tx_desc), M("Texture::GetSurfaceLevel", 3, tx_surface), M("Texture::LockRect", 5, tx_lock), M("Texture::UnlockRect", 2, tx_unlock), M("Texture::AddDirtyRect", 2, ok), {0}};
static const Host cube_m[] = {TEXBASE("CubeTexture"), M("CubeTexture::GetLevelDesc", 3, tx_desc), M("CubeTexture::GetCubeMapSurface", 4, cb_surface), M("CubeTexture::LockRect", 6, cb_lock), M("CubeTexture::UnlockRect", 3, cb_unlock), M("CubeTexture::AddDirtyRect", 3, ok), {0}};
static const Host voltex_m[] = {TEXBASE("VolumeTexture"), M("VolumeTexture::GetLevelDesc", 3, vt_desc), M("VolumeTexture::GetVolumeLevel", 3, vt_level), M("VolumeTexture::LockBox", 5, vt_lock), M("VolumeTexture::UnlockBox", 2, vt_unlock), M("VolumeTexture::AddDirtyBox", 2, ok), {0}};
static Res *plain(int kind, u32 w, u32 h, u32 d, u32 lv, u32 usage, u32 f, u32 pool) { Res *r = make(kind); r->w = w; r->h = h; r->d = d; r->levels = lv; r->usage = usage; r->format = f; r->pool = pool; return r; }
F(new_texture) { static u32 vt; Res *r = plain(TEXTURE, A(1), A(2), 1, A(3), A(4), A(5), A(6)); u32 e = create_tex(c, r); if (!e) W32(c, A(7), wrap(r, texture_m, &vt)); return e; }
F(new_volume) { static u32 vt; Res *r = plain(VOLUME, A(1), A(2), A(3), A(4), A(5), A(6), A(7)); u32 e = create_tex(c, r); if (!e) W32(c, A(8), wrap(r, voltex_m, &vt)); return e; }
F(new_cube) { static u32 vt; Res *r = plain(CUBE, A(1), A(1), 1, A(2), A(3), A(4), A(5)); u32 e = create_tex(c, r); if (!e) W32(c, A(6), wrap(r, cube_m, &vt)); return e; }
static u32 target(Cpu *c, u32 w, u32 h, u32 f, u32 usage, u32 pool, u32 out) { Res *r = plain(SURFACE, w, h, 1, 1, usage, f, pool); u32 e = create_tex(c, r); if (!e) W32(c, out, wrap(r, surface_m, &surface_vt)); return e; }
F(new_target) { return target(c, A(1), A(2), A(3), 1, 0, A(7)); } F(new_depth) { return target(c, A(1), A(2), A(3), 2, 0, A(7)); } F(new_plain) { return target(c, A(1), A(2), A(3), 0, A(4), A(5)); }

// ---- vertex and index buffers: the guest keeps a full copy; the GPU copy is replaced when still in use
F(bf_lock) { Res *r = obj(c, THIS); u32 o = A(1), n = A(2); if (!n) n = r->size - o; if (o + n > r->size) return INVALIDCALL; W32(c, A(3), r->shadow + o); if (r->lock) { u32 e = r->lockat + r->lockn > o + n ? r->lockat + r->lockn : o + n; if (o > r->lockat) o = r->lockat; n = e - o; static int told; if (!told++) fprintf(stderr, "[d3d] buffer locked twice; both ranges are kept\n"); r->lockflags &= A(4); } else r->lockflags = A(4); // Direct3D allows a second lock before the first is undone
  r->lockat = o; r->lockn = n; r->lock++; return 0; }
F(bf_unlock) { Res *r = obj(c, THIS); if (!r->lock) return 0; if (--r->lock) return 0; if (!(r->lockflags & 0x10)) buf_put(r); return 0; }
F(vb_desc) { Res *r = obj(c, THIS); u32 p = A(1); W32(c, p, 100); W32(c, p + 4, 6); W32(c, p + 8, r->usage); W32(c, p + 12, r->pool); W32(c, p + 16, r->size); W32(c, p + 20, r->format); return 0; } F(ib_desc) { Res *r = obj(c, THIS); u32 p = A(1); W32(c, p, r->format); W32(c, p + 4, 7); W32(c, p + 8, r->usage); W32(c, p + 12, r->pool); W32(c, p + 16, r->size); return 0; }
static const Host vb_m[] = {RESOURCE("VertexBuffer"), M("VertexBuffer::Lock", 5, bf_lock), M("VertexBuffer::Unlock", 1, bf_unlock), M("VertexBuffer::GetDesc", 2, vb_desc), {0}}, ib_m[] = {RESOURCE("IndexBuffer"), M("IndexBuffer::Lock", 5, bf_lock), M("IndexBuffer::Unlock", 1, bf_unlock), M("IndexBuffer::GetDesc", 2, ib_desc), {0}};
static u32 buffer(Cpu *c, int kind, const Host *m, u32 *vt) { u32 n = A(1); if (!n) return INVALIDCALL; Res *r = make(kind); r->size = n; r->usage = A(2); r->format = A(3); r->pool = A(4); r->shadow = guest_alloc(n + 16, 0); if (!r->shadow) return 0x8007000e; buf_make(r); W32(c, A(5), wrap(r, m, vt)); return 0; }
F(new_vb) { static u32 vt; return buffer(c, VBUF, vb_m, &vt); } F(new_ib) { static u32 vt; return buffer(c, IBUF, ib_m, &vt); }

// ---- declarations and shaders
F(dc_get) { Res *r = obj(c, THIS); if (A(1)) { memcpy(PTR(A(1)), r->el, 8 * r->nel); u8 end[8] = {0xff, 0, 0, 0, 17, 0, 0, 0}; memcpy(PTR(A(1) + 8 * r->nel), end, 8); } W32(c, A(2), r->nel + 1); return 0; }
static const Host decl_m[] = {BASE("VertexDeclaration"), M("VertexDeclaration::GetDeclaration", 3, dc_get), {0}};
F(new_decl) { static u32 vt; Res *r = make(DECL); for (u32 p = A(1); R16(c, p) != 0xff && r->nel < 32; p += 8) memcpy(&r->el[r->nel++], PTR(p), 8); W32(c, A(2), wrap(r, decl_m, &vt)); return 0; }
F(sh_code) { Res *r = obj(c, THIS); u32 n = r->words * 4; if (A(1)) memcpy(PTR(A(1)), r->code, n); W32(c, A(2), n); return 0; }
static const Host shader_m[] = {BASE("Shader"), M("Shader::GetFunction", 3, sh_code), {0}};
static u32 new_shader(Cpu *c, int kind) { static u32 vt; const u32 *w = PTR(A(1)); size_t n = 1; while (w[n] != 0xffff) n += (w[n] & 0xffff) == 0xfffe ? 1 + (w[n] >> 16 & 0x7fff) : (w[0] & 0xffff) >= 0x200 ? 1 + (w[n] >> 24 & 15) : 1; n++; Res *r = make(kind); r->code = malloc(4 * n); memcpy(r->code, w, 4 * n); r->words = n; W32(c, A(2), wrap(r, shader_m, &vt)); return 0; }
F(new_vs) { return new_shader(c, VSHADER); } F(new_ps) { return new_shader(c, PSHADER); }
// ---- queries and state blocks
F(q_type) { return obj(c, THIS)->type; } F(q_size) { return 4; } F(q_data) { if (A(1) && A(2) >= 4) W32(c, A(1), obj(c, THIS)->type == 9 ? 1000 : 1); return 0; }
static const Host query_m[] = {BASE("Query"), M("Query::GetType", 1, q_type), M("Query::GetDataSize", 1, q_size), M("Query::Issue", 2, ok), M("Query::GetData", 4, q_data), {0}};
F(new_query) { static u32 vt; if (A(1) != 8 && A(1) != 9) return NOTAVAILABLE; if (!A(2)) return 0; Res *r = make(QUERY); r->type = A(1); W32(c, A(2), wrap(r, query_m, &vt)); return 0; }
F(sb_capture) { State *s = obj(c, THIS)->state; for (int i = 0; i < WORDS; i++) if (s->on[i]) s->w[i] = cur[i]; return 0; } F(sb_apply) { State *s = obj(c, THIS)->state; for (int i = 0; i < WORDS; i++) if (s->on[i]) set(i, s->w[i]); return 0; }
static const Host block_m[] = {BASE("StateBlock"), M("StateBlock::Capture", 1, sb_capture), M("StateBlock::Apply", 1, sb_apply), {0}}; static u32 block_vt;
F(new_block) { Res *r = make(BLOCK); r->state = malloc(sizeof(State)); memcpy(r->state->w, cur, sizeof cur); memset(r->state->on, 1, WORDS); W32(c, A(2), wrap(r, block_m, &block_vt)); return 0; }
F(begin_block) { if (rec) return INVALIDCALL; rec = calloc(1, sizeof *rec); return 0; } F(end_block) { if (!rec) return INVALIDCALL; Res *r = make(BLOCK); r->state = rec; rec = 0; W32(c, A(1), wrap(r, block_m, &block_vt)); return 0; }

// ---- setters and getters
F(set_rs) { if (A(1) < 256) set(RS + A(1), A(2)); return 0; } F(get_rs) { W32(c, A(2), A(1) < 256 ? cur[RS + A(1)] : 0); return 0; }
static int slot(u32 s) { return s < 16 ? (int)s : s >= 257 && s <= 260 ? (int)(s - 241) : -1; }
F(set_samp) { int s = slot(A(1)); if (s >= 0 && A(2) < 16) set(SAMP + s * 16 + A(2), A(3)); return 0; } F(get_samp) { int s = slot(A(1)); W32(c, A(3), s >= 0 && A(2) < 16 ? cur[SAMP + s * 16 + A(2)] : 0); return 0; }
F(set_tss) { if (A(1) < 8 && A(2) < 33) set(TSS + A(1) * 33 + A(2), A(3)); return 0; } F(get_tss) { W32(c, A(3), A(1) < 8 && A(2) < 33 ? cur[TSS + A(1) * 33 + A(2)] : 0); return 0; }
F(set_tex) { int s = slot(A(1)); if (s >= 0) set(TEX + s, idof(c, A(2))); return 0; }
static u32 give(Cpu *c, u32 out, u32 id) { Res *r = get(id); u32 g = r ? r->guest : 0; if (g) __atomic_add_fetch((u32 *)PTR(g + 4), 1, __ATOMIC_SEQ_CST); W32(c, out, g); return 0; }
F(get_tex) { int s = slot(A(1)); return give(c, A(2), s >= 0 ? cur[TEX + s] : 0); }
#define BIND(n, w) F(set_##n) { set(w, idof(c, A(1))); return 0; } F(get_##n) { return give(c, A(1), cur[w]); }
BIND(vs, VS) BIND(ps, PS) BIND(decl, DCL) BIND(ib, IB)
// An old-style vertex format is turned into a declaration, one for each format.
F(set_fvf) {
  static struct { u32 fvf, id; } made[32]; static int n; u32 f = A(1); set(FVF, f); if (!f) return 0; for (int i = 0; i < n; i++) if (made[i].fvf == f) { set(DCL, made[i].id); return 0; }
  static const u8 sizes[] = {0, 12, 16, 16, 20, 24, 28, 32}; int p = f >> 1 & 7, at = 0, k = 0; if (n == 32 || !p) { ONCE("vertex format %x not supported\n", f); return 0; } static u32 vt; Res *r = make(DECL);
#define ADD(t, u, i, z) (r->el[k++] = (Element){0, at, t, 0, u, i}, at += z)
  if (p == 2) ADD(3, 9, 0, 16); else { ADD(2, 0, 0, 12); int w = (sizes[p] - 12) / 4; if (w) ADD(w - 1 > 3 ? 3 : w - 1, 1, 0, 4 * w); }
  if (f & 0x10) ADD(2, 3, 0, 12); if (f & 0x20) ADD(0, 4, 0, 4); if (f & 0x40) ADD(4, 10, 0, 4); if (f & 0x80) ADD(4, 10, 1, 4);
  for (u32 i = 0; i < (f >> 8 & 15); i++) { static const u8 dims[] = {2, 3, 4, 1}; int d = dims[f >> (16 + 2 * i) & 3]; ADD(d - 1, 5, i, 4 * d); }
  r->nel = k; made[n].fvf = f; made[n].id = ID(wrap(r, decl_m, &vt)); set(DCL, made[n++].id); return 0;
} F(get_fvf) { W32(c, A(1), cur[FVF]); return 0; }
F(set_stream) { if (A(1) < 16) { u32 k = STREAM + 4 * A(1); set(k, idof(c, A(2))); set(k + 1, A(3)); set(k + 2, A(4)); } return 0; } F(get_stream) { u32 k = STREAM + 4 * (A(1) & 15); W32(c, A(3), cur[k + 1]); W32(c, A(4), cur[k + 2]); return give(c, A(2), cur[k]); }
F(set_freq) { if (A(1) < 16) set(STREAM + 4 * A(1) + 3, A(2)); return 0; } F(get_freq) { W32(c, A(2), cur[STREAM + 4 * (A(1) & 15) + 3]); return 0; }
#define CONSTS(n, base, per, max) F(set_##n) { u32 s = A(1), k = A(3); if (s + k > max || k > max) return INVALIDCALL; const u32 *p = PTR(A(2)); if (rec) for (u32 i = 0; i < k * per; i++) set(base + s * per + i, p[i]); else memcpy(cur + base + s * per, p, 4 * per * k); return 0; } \
  F(get_##n) { u32 s = A(1), k = A(3); if (s + k > max || k > max) return INVALIDCALL; memcpy(PTR(A(2)), cur + base + s * per, 4 * per * k); return 0; }
CONSTS(vf, VF, 4, 256) CONSTS(vi, VI, 4, 16) CONSTS(vb, VB, 1, 16) CONSTS(pf, PF, 4, 224) CONSTS(pi, PI_, 4, 16) CONSTS(pb, PB, 1, 16)
static u32 words(Cpu *c, int at, int n) { for (int i = 0; i < n; i++) set(at + i, R32(c, A(1) + 4 * i)); return 0; } static u32 unwords(Cpu *c, int at, int n) { memcpy(PTR(A(1)), cur + at, 4 * n); return 0; }
F(set_view) { return words(c, VIEW, 6); } F(get_view) { return unwords(c, VIEW, 6); } F(set_scissor) { return words(c, SCISSOR, 4); } F(get_scissor) { return unwords(c, SCISSOR, 4); }
F(set_clip) { if (A(1) < 6) for (int i = 0; i < 4; i++) set(CLIP + 4 * A(1) + i, R32(c, A(2) + 4 * i)); return 0; } F(get_clip) { if (A(1) < 6) memcpy(PTR(A(2)), cur + CLIP + 4 * A(1), 16); return 0; }
static int matrix(u32 k) { return k == 2 ? 0 : k == 3 ? 1 : k >= 16 && k < 24 ? (int)k - 14 : k >= 256 && k < 260 ? (int)k - 246 : -1; }
F(set_xf) { int m = matrix(A(1)); if (m < 0) { ONCE("matrix %u not supported\n", A(1)); return 0; } for (int i = 0; i < 16; i++) set(XF + 16 * m + i, R32(c, A(2) + 4 * i)); return 0; }
F(get_xf) { int m = matrix(A(1)); if (m < 0) return INVALIDCALL; memcpy(PTR(A(2)), cur + XF + 16 * m, 64); return 0; }
F(mul_xf) { int m = matrix(A(1)); if (m < 0) return INVALIDCALL; float a[16], b[16]; memcpy(a, PTR(A(2)), 64); memcpy(b, cur + XF + 16 * m, 64); for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { float v = 0; for (int k = 0; k < 4; k++) v += a[4 * i + k] * b[4 * k + j]; set(XF + 16 * m + 4 * i + j, bits(v)); } return 0; }
F(set_mat) { for (int i = 0; i < 17; i++) set(MATERIAL + i, R32(c, A(1) + 4 * i)); return 0; } F(get_mat) { memcpy(PTR(A(1)), cur + MATERIAL, 68); return 0; }
F(set_light) { if (A(1) > 7) { ONCE("light %u not supported\n", A(1)); return 0; } for (int i = 0; i < 26; i++) set(LIGHTS + 26 * A(1) + i, R32(c, A(2) + 4 * i)); return 0; } F(get_light) { if (A(1) > 7) return INVALIDCALL; memcpy(PTR(A(2)), cur + LIGHTS + 26 * A(1), 104); return 0; }
F(light_on) { if (A(1) < 8) { u32 *l = cur + LIGHTS + 26 * A(1); if (A(2) && !*l) { l[0] = 3; l[1] = l[2] = l[3] = l[18] = bits(1); } set(LIGHTON + A(1), A(2) != 0); } return 0; } F(is_light_on) { W32(c, A(2), A(1) < 8 ? cur[LIGHTON + A(1)] : 0); return 0; }


// ---- render targets
static void full_view(Res *r) { Res *t = texof(r); u32 v[6] = {0, 0, dim(t->w, r->level), dim(t->h, r->level), 0, bits(1)}; memcpy(cur + VIEW, v, 24); u32 s[4] = {0, 0, v[2], v[3]}; memcpy(cur + SCISSOR, s, 16); }
F(set_rt) { u32 i = A(1); if (i > 3 || (!i && !A(2))) return INVALIDCALL; Res *r = obj(c, A(2)); if (rt[i] != r) { end_pass(); rt[i] = r; } if (!i) full_view(r); return 0; }
F(get_rt) { u32 i = A(1); if (i > 3 || !rt[i] || !rt[i]->guest) { W32(c, A(2), 0); return 0x88760866; } W32(c, A(2), rt[i]->guest); __atomic_add_fetch((u32 *)PTR(rt[i]->guest + 4), 1, __ATOMIC_SEQ_CST); return 0; }
// The games draw at most a 4:3 picture and leave the rest of a wider screen black. The program, the renderer and the window library each
// keep that limit as a constant; put this screen's shape in its place.
static void fill_screen(Cpu *c) {
  static u32 at[12]; static int n; float s = (float)screen_size[0] / screen_size[1], limit = 4 / 3.f; double limit2 = limit, s2; if (s < limit) s = limit; s2 = s;
  if (!n) for (int i = 0; i < 3; i++) {
    const Module *m = module_named(i == 0 ? game->program : i == 1 ? "spdx9.dll" : "platform.dll"); if (!m) continue;
    for (u32 a = m->base; a + 8 <= m->base + m->size && n < 12; a += 4) if (!memcmp(PTR(a), &limit, 4)) at[n++] = a; else if (!memcmp(PTR(a), &limit2, 8)) at[n++] = a | 1;
  }
  for (int i = 0; i < n; i++) if (at[i] & 1) memcpy(PTR(at[i] - 1), &s2, 8); else memcpy(PTR(at[i]), &s, 4);
  if (trace_d3d) for (int i = 0; i < n; i++) fprintf(stderr, "[d3d] shape limit at %08x\n", at[i]);
}
F(set_ds) { Res *r = obj(c, A(1)); if (r != ds) { end_pass(); ds = r; } return 0; } F(get_ds) { if (!ds || !ds->guest) { W32(c, A(1), 0); return 0x88760866; } W32(c, A(1), ds->guest); __atomic_add_fetch((u32 *)PTR(ds->guest + 4), 1, __ATOMIC_SEQ_CST); return 0; }

// ---- where a draw lands
// The interface is drawn with a point, a colour and two texture positions per vertex. Its shaders either place the point with
// the matrix in c0 to c3, which then only scales and moves, or take it as it is.
static float box[4]; // where the current draw lands on the screen, in pixels, if it belongs to the interface
static void measure(const u8 *v, u32 n, u32 stride) {
  box[0] = box[1] = 1e9; box[2] = box[3] = -1e9; Res *d = get(cur[DCL]), *vs = get(cur[VS]); if (!d || !vs || !vs->info.major || d->nel < 4 || d->nel > 5 || d->el[0].usage || d->el[0].type != 2 || d->el[d->nel - 3].usage != 10 || d->el[d->nel - 1].usage != 5 || rt[0] != back || !n || !stride) return;
  static const float same[8] = {1, 0, 0, 0, 0, 1, 0, 0}, flat[4] = {0, 0, 0, 1}; const float *m = same; if (vs->info.float_count) { m = (const float *)(cur + VF); if (memcmp(m + 12, flat, 16) || m[1] || m[2] || m[4] || m[6]) return; }
  for (u32 i = 0; i < n; i++, v += stride) { float p[2]; memcpy(p, v, 8); float x = cur[VIEW] + (m[0] * p[0] + m[3] + 1) * .5f * cur[VIEW + 2], y = cur[VIEW + 1] + (1 - m[5] * p[1] - m[7]) * .5f * cur[VIEW + 3];
    box[0] = fminf(box[0], x); box[1] = fminf(box[1], y); box[2] = fmaxf(box[2], x); box[3] = fmaxf(box[3], y); }
}
static u32 drawn_first, drawn_n; // the vertices of the current draw, for the X command
static void measure_stream(u32 first, u32 n) { drawn_first = first; drawn_n = n; Res *b = get(cur[STREAM]); u32 st = cur[STREAM + 2], at = cur[STREAM + 1] + first * st; if (b && b->shadow && at + (u64)n * st <= b->size) measure((u8 *)PTR(b->shadow + at), n, st); else box[2] = -1e9, box[0] = 1e9; }
static int area(const Place *p) { // sets the part of the picture a draw may touch, moved and enlarged for a battle panel
  Res *t = texof(rt[0]); u32 w = dim(t->w, rt[0]->level), h = dim(t->h, rt[0]->level), *v = cur + VIEW; double k = p ? p->s : 1, x = p ? p->x : 0, y = p ? p->y : 0; double view[4] = {k * v[0] + x, k * v[1] + y, k * v[2], k * v[3]};
  s32 r[4] = {0, 0, w, h}; if (cur[RS + 174]) for (int i = 0; i < 2; i++) { double o = i ? y : x; s32 a = floor(k * cur[SCISSOR + i] + o), b = ceil(k * cur[SCISSOR + i + 2] + o); if (a > r[i]) r[i] = a; if (b < r[i + 2]) r[i + 2] = b; }
  if (p) for (int i = 0; i < 2; i++) { if (p->clip[i] > r[i]) r[i] = p->clip[i]; if (p->clip[i + 2] < r[i + 2]) r[i + 2] = p->clip[i + 2]; }
  if (r[0] >= r[2] || r[1] >= r[3]) return 0; region(view, fl(v[4]), fl(v[5]), r); return 1;
}
// Runs the draw that follows once, or once for every battle panel it belongs to.
#define EACH Place place[4]; int places = panels_place(box, place); for (int i = 0; i < (places ? places : 1); i++) if (area(places ? place + i : 0))
static u32 verts(u32 prim, u32 n) { switch (prim) { case 1: return n; case 2: return 2 * n; case 3: return n + 1; case 4: return 3 * n; default: return n + 2; } }
static void strides_of(u32 *s) { for (int i = 0; i < 16; i++) s[i] = get(cur[STREAM + 4 * i]) ? cur[STREAM + 4 * i + 2] : 0; }
static u32 instances(void) { u32 f = cur[STREAM + 3]; return f >> 30 == 1 && (f & 0x3fffffff) ? f & 0x3fffffff : 1; }
static u64 draws;

// DUMP=n lists every draw of frame n with its shaders and textures.
static int skipped(void) { extern unsigned win_skip; return win_skip && cur[VS] == win_skip; }
static void show(void) { // X command: the translated shaders of one draw
  extern unsigned win_show; if (!win_show || cur[VS] != win_show) return; win_show = 0; static char t[1 << 19]; SlInfo info;
  for (int k = 0; k < 2; k++) { Res *r = get(cur[k ? PS : VS]); if (!r) continue; size_t n = sl_translate(r->code, r->words, "m", 0, t, sizeof t - 1, &info); t[n] = 0; fprintf(stderr, "[shader %u]\n%s\n[end]\n", cur[k ? PS : VS], n ? t : info.error); }
  fprintf(stderr, "[consts]"); for (int i = 0; i < 256; i++) fprintf(stderr, " %g", fl(cur[VF + i])); fputc(10, stderr);
  Res *b = get(cur[STREAM]); u32 st = cur[STREAM + 2], at = cur[STREAM + 1] + drawn_first * st, n = drawn_n < 64 ? drawn_n : 64;
  if (b && b->shadow && at + (u64)n * st <= b->size) { fprintf(stderr, "[verts] stride %u first %u count %u:", st, drawn_first, drawn_n); for (u32 i = 0; i < n * st / 4; i++) fprintf(stderr, " %g", ((float *)PTR(b->shadow + at))[i]); fputc(10, stderr); }
}
static void note(void) {
  show();
  draws++; static u64 want; extern int win_dump; if (!want) want = getenv("DUMP") ? atoll(getenv("DUMP")) : ~0ull; if (win_dump) { win_dump = 0; want = frame + 1; } if (frame != want) return; { Res *q = get(cur[DCL]); fprintf(stderr, "[box] %.0f %.0f %.0f %.0f, %d elements:", box[0], box[1], box[2], box[3], q ? q->nel : 0); for (int i = 0; q && i < q->nel; i++) fprintf(stderr, " %d/%d", q->el[i].usage, q->el[i].type); fputc(10, stderr); }
  fprintf(stderr, "[draw] vs %u ps %u target %ux%u blend %u/%u/%u mask %x", cur[VS], cur[PS], texof(rt[0])->w, texof(rt[0])->h, cur[RS + 27], cur[RS + 19], cur[RS + 20], cur[RS + 168]);
  if (!cur[PS]) { fprintf(stderr, " z %u/%u/%u test %u/%u/%u stencil %u light %u amb %08x", cur[RS + 7], cur[RS + 14], cur[RS + 23], cur[RS + 15], cur[RS + 25], cur[RS + 24], cur[RS + 52], cur[RS + 137], cur[RS + 139]); for (int i = 0; i < 8 && cur[TSS + 33 * i + 1] > 1; i++) { u32 *w = cur + TSS + 33 * i; fprintf(stderr, " [%u %x %x|%u %x %x|%u]", w[1], w[2], w[3], w[4], w[5], w[6], w[11]); } fprintf(stderr, " factor %08x fog %u at %.0f %.0f %.0f", cur[RS + 60], cur[RS + 28], fl(cur[XF + 172]), fl(cur[XF + 173]), fl(cur[XF + 174])); }
  Res *ps = get(cur[PS]); for (int i = 0; i < 16; i++) if (ps ? ps->info.sampler[i] : i < 8 && cur[TEX + i]) { Res *t = get(cur[TEX + i]); if (!t) { fprintf(stderr, " s%d none(id %u)", i, cur[TEX + i]); continue; } u32 px[4] = {0}; peek(t, px); fprintf(stderr, " s%d #%u %ux%u fmt %x usage %x [%08x %08x]", i, cur[TEX + i], t->w, t->h, t->format, t->usage, px[0], px[1]); }
  if (box[2] > box[0]) fprintf(stderr, " box %.0f %.0f %.0f %.0f", box[0], box[1], box[2], box[3]);
  fprintf(stderr, " c0 %.2f %.2f %.2f %.2f\n", fl(cur[PF]), fl(cur[PF + 1]), fl(cur[PF + 2]), fl(cur[PF + 3]));
}

// ---- the device
static u32 setup(Cpu *c, u32 pp) {
  memcpy(params, PTR(pp), 56); int w, h; win_size(&w, &h);
  // The game's first start switches to its detail preset's 1024x768 just before it makes the device; the screen's own shape is used instead.
  { int mode_offered(unsigned, unsigned); if (win_extra_mode[0] && !mode_offered(params[0], params[1])) { fprintf(stderr, "[d3d] %ux%u is not this screen's shape; using %ux%u\n", params[0], params[1], win_extra_mode[0], win_extra_mode[1]); params[0] = win_extra_mode[0]; params[1] = win_extra_mode[1]; } } if (!params[0]) params[0] = w; if (!params[1]) params[1] = h; if (!params[2]) params[2] = 22; if (!params[3]) params[3] = 1; memcpy(PTR(pp), params, 56); end_pass();
  back = plain(SURFACE, params[0], params[1], 1, 1, 1, params[2], 0); u32 e = create_tex(c, back); if (e) return e; wrap(back, surface_m, &surface_vt); depth0 = nil; if (params[9]) { depth0 = plain(SURFACE, params[0], params[1], 1, 1, 2, params[10], 0); if ((e = create_tex(c, depth0))) return e; wrap(depth0, surface_m, &surface_vt); }
  win_open(params[0], params[1], game->saves); screen_ready(params[0], params[1]); screen_size[0] = params[0]; screen_size[1] = params[1]; fill_screen(c); user_post(5, 0, params[0] | params[1] << 16);   // Windows tells a window its new size
  memset(cur, 0, sizeof cur); rt[0] = back; rt[1] = rt[2] = rt[3] = nil; ds = depth0; full_view(back); static const u32 init[][2] = {{7, 1}, {8, 3}, {9, 2}, {14, 1}, {16, 1}, {19, 2}, {20, 1}, {22, 3}, {23, 4}, {25, 8}, {53, 1}, {54, 1}, {55, 1}, {56, 8}, {58, ~0u}, {59, ~0u}, {60, ~0u}, {136, 1}, {137, 1}, {141, 1}, {145, 1}, {146, 2}, {161, 1}, {162, ~0u}, {168, 15}, {171, 1}, {186, 1}, {187, 1}, {188, 1}, {189, 8}, {190, 15}, {191, 15}, {192, 15}, {193, ~0u}, {207, 2}, {208, 1}, {209, 1}};
  for (unsigned i = 0; i < sizeof init / 8; i++) cur[RS + init[i][0]] = init[i][1]; cur[RS + 38] = bits(1); cur[RS + 154] = bits(1); for (int s = 0; s < 20; s++) { u32 *p = cur + SAMP + 16 * s; p[1] = p[2] = p[3] = 1; p[5] = p[6] = 1; p[10] = 1; } for (int i = 0; i < 16; i++) cur[STREAM + 4 * i + 3] = 1; for (int i = 0; i < 8; i++) { u32 *p = cur + TSS + 33 * i; p[1] = i ? 1 : 4; p[2] = p[5] = 2; p[3] = p[6] = 1; p[4] = i ? 1 : 2; p[11] = i; p[26] = p[27] = p[28] = 1; } for (int i = 0; i < 14; i++) for (int j = 0; j < 4; j++) cur[XF + 16 * i + 5 * j] = bits(1); for (int i = 0; i < 4; i++) cur[MATERIAL + i] = bits(1); return 0;
}
static u32 creation[4];
F(reset) { flush(1); return setup(c, A(1)); } F(get_back) { u32 o = A(4); W32(c, o, back->guest); __atomic_add_fetch((u32 *)PTR(back->guest + 4), 1, __ATOMIC_SEQ_CST); return 0; } F(mem) { return 512 << 20; }
F(get_d3d) { W32(c, A(1), d3d_); __atomic_add_fetch((u32 *)PTR(d3d_ + 4), 1, __ATOMIC_SEQ_CST); return 0; } void d3d_caps(Cpu *c, u32 p); F(caps) { d3d_caps(c, A(1)); return 0; } F(mode) { u32 p = A(2); W32(c, p, params[0]); W32(c, p + 4, params[1]); W32(c, p + 8, 60); W32(c, p + 12, 22); return 0; } F(create_params) { memcpy(PTR(A(1)), creation, 16); return 0; }
F(one) { return 1; } F(raster) { W32(c, A(2), 1); W32(c, A(2) + 4, 0); return 0; }
F(sc_back) { W32(c, A(3), back->guest); __atomic_add_fetch((u32 *)PTR(back->guest + 4), 1, __ATOMIC_SEQ_CST); return 0; } F(sc_mode) { u32 p = A(1); W32(c, p, params[0]); W32(c, p + 4, params[1]); W32(c, p + 8, 60); W32(c, p + 12, 22); return 0; } F(sc_params) { memcpy(PTR(A(1)), params, 56); return 0; }
static const Host chain_m[] = {M("SwapChain::QueryInterface", 3, com_query), M("SwapChain::AddRef", 1, com_addref), M("SwapChain::Release", 1, com_release), M("SwapChain::Present", 6, present), M("SwapChain::GetFrontBufferData", 2, invalid), M("SwapChain::GetBackBuffer", 4, sc_back), M("SwapChain::GetRasterStatus", 2, raster), M("SwapChain::GetDisplayMode", 2, sc_mode), M("SwapChain::GetDevice", 2, get_device), M("SwapChain::GetPresentParameters", 2, sc_params), {0}};
F(get_chain) { static u32 vt; W32(c, A(2), com_new(chain_m, &vt, 0)); return 0; }
F(validate) { W32(c, A(1), 1); return 0; }
static const Host device_methods[] = {
  {"Device::QueryInterface", 12, com_query}, {"Device::AddRef", 4, com_addref}, {"Device::Release", 4, com_release}, M("Device::TestCooperativeLevel", 1, ok), M("Device::GetAvailableTextureMem", 1, mem), M("Device::EvictManagedResources", 1, ok), M("Device::GetDirect3D", 2, get_d3d), M("Device::GetDeviceCaps", 2, caps), M("Device::GetDisplayMode", 3, mode), M("Device::GetCreationParameters", 2, create_params),
  M("Device::SetCursorProperties", 4, ok), M("Device::SetCursorPosition", 4, ok), M("Device::ShowCursor", 2, ok), M("Device::CreateAdditionalSwapChain", 3, 0), M("Device::GetSwapChain", 3, get_chain), M("Device::GetNumberOfSwapChains", 1, one), M("Device::Reset", 2, reset), M("Device::Present", 5, present), M("Device::GetBackBuffer", 5, get_back), M("Device::GetRasterStatus", 3, raster), M("Device::SetDialogBoxMode", 2, ok), M("Device::SetGammaRamp", 4, ok), M("Device::GetGammaRamp", 3, ok),
  M("Device::CreateTexture", 9, new_texture), M("Device::CreateVolumeTexture", 10, new_volume), M("Device::CreateCubeTexture", 8, new_cube), M("Device::CreateVertexBuffer", 7, new_vb), M("Device::CreateIndexBuffer", 7, new_ib), M("Device::CreateRenderTarget", 9, new_target), M("Device::CreateDepthStencilSurface", 9, new_depth), M("Device::UpdateSurface", 5, update_surface), M("Device::UpdateTexture", 3, update_texture), M("Device::GetRenderTargetData", 3, read_target), M("Device::GetFrontBufferData", 3, invalid), M("Device::StretchRect", 6, stretch), M("Device::ColorFill", 4, color_fill), M("Device::CreateOffscreenPlainSurface", 7, new_plain),
  M("Device::SetRenderTarget", 3, set_rt), M("Device::GetRenderTarget", 3, get_rt), M("Device::SetDepthStencilSurface", 2, set_ds), M("Device::GetDepthStencilSurface", 2, get_ds), M("Device::BeginScene", 1, ok), M("Device::EndScene", 1, end_scene), M("Device::Clear", 7, clear), M("Device::SetTransform", 3, set_xf), M("Device::GetTransform", 3, get_xf), M("Device::MultiplyTransform", 3, mul_xf), M("Device::SetViewport", 2, set_view), M("Device::GetViewport", 2, get_view), M("Device::SetMaterial", 2, set_mat), M("Device::GetMaterial", 2, get_mat), M("Device::SetLight", 3, set_light), M("Device::GetLight", 3, get_light), M("Device::LightEnable", 3, light_on), M("Device::GetLightEnable", 3, is_light_on), M("Device::SetClipPlane", 3, set_clip), M("Device::GetClipPlane", 3, get_clip),
  M("Device::SetRenderState", 3, set_rs), M("Device::GetRenderState", 3, get_rs), M("Device::CreateStateBlock", 3, new_block), M("Device::BeginStateBlock", 1, begin_block), M("Device::EndStateBlock", 2, end_block), M("Device::SetClipStatus", 2, ok), M("Device::GetClipStatus", 2, 0), M("Device::GetTexture", 3, get_tex), M("Device::SetTexture", 3, set_tex), M("Device::GetTextureStageState", 4, get_tss), M("Device::SetTextureStageState", 4, set_tss), M("Device::GetSamplerState", 4, get_samp), M("Device::SetSamplerState", 4, set_samp), M("Device::ValidateDevice", 2, validate), M("Device::SetPaletteEntries", 3, 0), M("Device::GetPaletteEntries", 3, 0), M("Device::SetCurrentTexturePalette", 2, 0), M("Device::GetCurrentTexturePalette", 2, 0),
  M("Device::SetScissorRect", 2, set_scissor), M("Device::GetScissorRect", 2, get_scissor), M("Device::SetSoftwareVertexProcessing", 2, ok), M("Device::GetSoftwareVertexProcessing", 1, ok), M("Device::SetNPatchMode", 2, ok), M("Device::GetNPatchMode", 1, ok), M("Device::DrawPrimitive", 4, draw), M("Device::DrawIndexedPrimitive", 7, draw_indexed), M("Device::DrawPrimitiveUP", 5, draw_up), M("Device::DrawIndexedPrimitiveUP", 9, draw_iup), M("Device::ProcessVertices", 7, 0), M("Device::CreateVertexDeclaration", 3, new_decl), M("Device::SetVertexDeclaration", 2, set_decl), M("Device::GetVertexDeclaration", 2, get_decl), M("Device::SetFVF", 2, set_fvf), M("Device::GetFVF", 2, get_fvf),
  M("Device::CreateVertexShader", 3, new_vs), M("Device::SetVertexShader", 2, set_vs), M("Device::GetVertexShader", 2, get_vs), M("Device::SetVertexShaderConstantF", 4, set_vf), M("Device::GetVertexShaderConstantF", 4, get_vf), M("Device::SetVertexShaderConstantI", 4, set_vi), M("Device::GetVertexShaderConstantI", 4, get_vi), M("Device::SetVertexShaderConstantB", 4, set_vb), M("Device::GetVertexShaderConstantB", 4, get_vb), M("Device::SetStreamSource", 5, set_stream), M("Device::GetStreamSource", 5, get_stream), M("Device::SetStreamSourceFreq", 3, set_freq), M("Device::GetStreamSourceFreq", 3, get_freq), M("Device::SetIndices", 2, set_ib), M("Device::GetIndices", 2, get_ib),
  M("Device::CreatePixelShader", 3, new_ps), M("Device::SetPixelShader", 2, set_ps), M("Device::GetPixelShader", 2, get_ps), M("Device::SetPixelShaderConstantF", 4, set_pf), M("Device::GetPixelShaderConstantF", 4, get_pf), M("Device::SetPixelShaderConstantI", 4, set_pi), M("Device::GetPixelShaderConstantI", 4, get_pi), M("Device::SetPixelShaderConstantB", 4, set_pb), M("Device::GetPixelShaderConstantB", 4, get_pb), M("Device::DrawRectPatch", 4, 0), M("Device::DrawTriPatch", 4, 0), M("Device::DeletePatch", 2, 0), M("Device::CreateQuery", 3, new_query), {0}};
F(create_device) {
  u32 pp = A(5); fprintf(stderr, "Direct3D device: %ux%u format %u, back buffers %u, samples %u, windowed %u, depth %u format %u, flags %x\n", R32(c, pp), R32(c, pp + 4), R32(c, pp + 8), R32(c, pp + 12), R32(c, pp + 16), R32(c, pp + 32), R32(c, pp + 36), R32(c, pp + 40), A(4));
  static u32 vt; W32(c, A(6), com_new(device_methods, &vt, 0)); return 0;
}
_Static_assert(sizeof device_methods / sizeof *device_methods == 120, "IDirect3DDevice9 has 119 methods");
