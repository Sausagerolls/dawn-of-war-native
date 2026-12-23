// Direct3D 9: adapter queries and device creation. The device's own methods arrive in stages.
#include "game.h"
#include "com.h"
#include "window.h"
#include <stdio.h>
#include <stdlib.h>
#define F(n) static u32 n(Cpu *c)
enum { INVALIDCALL = 0x8876086c, NOTAVAILABLE = 0x8876086a };
u32 com_new(const Host *m, u32 *vt, u32 id) {
  if (!*vt) { int n = 0; while (m[n].name) n++; u32 t = guest_alloc(4 * n, 0); for (int k = 0; k < n; k++) *(u32 *)PTR(t + 4 * k) = guest_fn(&m[k]); *vt = t; }
  u32 o = guest_alloc(16, 0); u32 v[4] = {*vt, 1, id, 0}; memcpy(PTR(o), v, 16); return o;
}
u32 com_addref(Cpu *c) { return __atomic_add_fetch((u32 *)PTR(THIS + 4), 1, __ATOMIC_SEQ_CST); }
u32 com_release(Cpu *c) { u32 n = __atomic_sub_fetch((u32 *)PTR(THIS + 4), 1, __ATOMIC_SEQ_CST); if (!n) guest_free(THIS); return n; }
const char *host_name(u32 a);
// An object answers only for its own interface and that interface's parents. In particular it is never one of the "Ex" interfaces.
u32 com_query(Cpu *c) {
  static const struct { u32 iid; const char *kinds; } known[] = {{0x00000000, 0}, {0x81bdcbca, "IDirect3D9:"}, {0xd0223b96, "Device:"}, {0x05eec05d, "Texture:CubeTexture:VolumeTexture:Surface:VertexBuffer:IndexBuffer:"}, {0x580ca87e, "Texture:CubeTexture:VolumeTexture:"}, {0x85c31227, "Texture:"}, {0xfff32f81, "CubeTexture:"}, {0x2518526c, "VolumeTexture:"}, {0xb64bb1b5, "VertexBuffer:"}, {0x7c9dd65e, "IndexBuffer:"}, {0x0cfbaf3a, "Surface:"}, {0x24f416e6, "Volume:"}, {0x794950f2, "SwapChain:"}, {0xdd13c59c, "VertexDeclaration:"}, {0xefc5557e, "Shader:"}, {0x6d3bdbdc, "Shader:"}, {0xb07c4fe5, "StateBlock:"}, {0xd9771460, "Query:"}};
  const char *n = host_name(R32(c, R32(c, THIS))); size_t k = strcspn(n, ":") + 1; u32 iid = R32(c, A(1));
  for (unsigned i = 0; i < sizeof known / sizeof *known; i++) if (known[i].iid == iid) { const char *q = known[i].kinds; while (q && *q && strncmp(q, n, k)) q += strcspn(q, ":") + 1; if (q && !*q) break; W32(c, A(2), THIS); com_addref(c); return 0; }
  W32(c, A(2), 0); return 0x80004002;
}

enum { MODES = 10 };
static const u16 modes[][2] = {{800, 600}, {1024, 768}, {1280, 720}, {1280, 800}, {1440, 900}, {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1440}, {2560, 1600}};
// When the screen has its own mode, the game is offered that mode and larger ones of the same shape, up to the screen's own pixels
// (win_screen), so that the player can choose a sharper picture. Sizes of another shape would not fill the screen.
static u16 list[12][2]; static int listed;
static void make_list(void) {
  static const u16 heights[] = {720, 900, 1080, 1200, 1440, 1600, 1800, 2160};
  if (listed) return; listed = 1; list[0][0] = win_extra_mode[0]; list[0][1] = win_extra_mode[1];
  if (!win_screen[1]) return; double shape = (double)win_extra_mode[0] / win_extra_mode[1];
  for (unsigned i = 0; i < sizeof heights / sizeof *heights && listed < 11; i++) if (heights[i] > win_extra_mode[1] && heights[i] < win_screen[1]) { list[listed][0] = (u16)(heights[i] * shape) & ~7; list[listed++][1] = heights[i]; }
  if (win_screen[1] > win_extra_mode[1]) { list[listed][0] = win_screen[0] & ~7; list[listed++][1] = win_screen[1] & ~1; }
}
static int mode_total(void) { if (!win_extra_mode[0]) return MODES; make_list(); return listed; }
int mode_offered(unsigned w, unsigned h) { if (!win_extra_mode[0]) return 1; make_list(); for (int i = 0; i < listed; i++) if (list[i][0] == w && list[i][1] == h) return 1; return 0; }
enum { A8R8G8B8 = 21, X8R8G8B8 = 22, R5G6B5 = 23 };
static void mode(Cpu *c, u32 p, int k) { const u16 *m = !win_extra_mode[0] ? modes[k] : k < MODES ? list[k] : win_extra_mode; W32(c, p, m[0]); W32(c, p + 4, m[1]); W32(c, p + 8, 60); W32(c, p + 12, X8R8G8B8); }
F(count) { return 1; } F(mode_count) { return A(2) == X8R8G8B8 ? mode_total() : 0; } F(enum_mode) { if (A(2) != X8R8G8B8 || A(3) >= mode_total()) return INVALIDCALL; mode(c, A(4), A(3)); return 0; } F(cur_mode) { mode(c, A(2), win_extra_mode[0] ? MODES : 2); return 0; }
F(ident) { u32 p = A(3); memset(PTR(p), 0, 1100); strcpy(STR(p), "downative"); strcpy(STR(p + 512), "Graphics adapter"); strcpy(STR(p + 1024), "\\\\.\\DISPLAY1"); W32(c, p + 1056, 0x00090012); W32(c, p + 1060, 0x000e000b); W32(c, p + 1064, 0x10de); W32(c, p + 1068, 0x0611); W32(c, p + 1080, 1); return 0; }
F(dev_type) { return A(2) == 1 ? 0 : NOTAVAILABLE; }
#define CC(a, b, d, e) ((u32)(a) | (b) << 8 | (d) << 16 | (u32)(e) << 24)
// Formats the renderer will support: colour, float, depth and block-compressed.
static int known(u32 f, u32 usage) {
  switch (f) {
    case 21: case 22: case 35: case 36: case 111: case 112: case 113: case 114: case 115: case 116: return !(usage & 2);
    case 23: case 25: case 26: case 28: case 50: case 51: case 60: case 63: case 24: case 32: case 33: case 34: case 64: case 81: case 110: case CC('D', 'X', 'T', '2'): case CC('D', 'X', 'T', '4'): case CC('D', 'X', 'T', '1'): case CC('D', 'X', 'T', '3'): case CC('D', 'X', 'T', '5'): return !(usage & 3);
    case 71: case 75: case 77: case 80: return !(usage & 1); default: return 0;
  }
}
F(format) { int ok = known(A(6), A(4)); if (getenv("TRACE_D3D")) fprintf(stderr, "format %x usage %x type %u: %s\n", A(6), A(4), A(5), ok ? "yes" : "no"); return ok ? 0 : NOTAVAILABLE; }
// Multisampling is reported as unavailable: the renderer draws one sample per pixel.
F(samples) { u32 t = A(5); if (A(6)) W32(c, A(6), 1); return t ? NOTAVAILABLE : 0; } F(ok) { return 0; } F(monitor) { return 0x10030; }
void d3d_caps(Cpu *c, u32 p) {
  memset(PTR(p), 0, 304);
#define V(o, v) W32(c, p + (o), v)
#define FV(o, v) WF32(c, p + (o), v)
  V(0, 1); V(12, 0x60020000); V(16, 0x320); V(20, 0x80000001); V(24, 1); V(28, 0x1bbef0); V(32, 0x2fcef2); V(36, 0x07732191); V(40, 0xff); V(44, 0x3fff); V(48, 0x3fff); V(52, 0xff); V(56, 0x84208); V(60, 0x1ec45);
  V(64, 0x3030700); V(68, 0x3030700); V(72, 0x3030700); V(76, 0x3f); V(80, 0x3f); V(84, 0x1f); V(88, 8192); V(92, 8192); V(96, 2048); V(100, 8192); V(104, 8192); V(108, 16); FV(112, 1e10f); FV(116, -32768); FV(120, -32768); FV(124, 32768); FV(128, 32768);
  V(136, 0x1ff); V(140, 0x100008); V(144, 0x3feffff); V(148, 8); V(152, 8); V(156, 0x17b); V(160, 8); V(164, 6); V(168, 4); FV(176, 8192); V(180, 0xffffff); V(184, 0xffffff); V(188, 16); V(192, 508); V(196, 0xfffe0300); V(200, 256); V(204, 0xffff0300); FV(208, 3.4e38f);
  V(212, 0x51); V(232, 1); V(236, 0x30f); V(240, 4); V(244, 0x3000300); V(248, 1); V(252, 24); V(256, 32); V(260, 4); V(264, 0x1f); V(268, 24); V(272, 32); V(276, 4); V(280, 512); V(284, 0x3000300); V(288, 65535); V(292, 65535); V(296, 32768); V(300, 32768);
}
F(caps) { d3d_caps(c, A(3)); return 0; }
u32 device_create(Cpu *c, u32 d3d, u32 window, u32 flags, u32 pp, u32 out);
F(create_device) { return device_create(c, THIS, A(3), A(4), A(5), A(6)); }
static const Host d3d_methods[] = {
#define M(n, args, f) {"IDirect3D9::" n, 4 * (args), f}
  M("QueryInterface", 3, com_query), M("AddRef", 1, com_addref), M("Release", 1, com_release), M("RegisterSoftwareDevice", 2, ok), M("GetAdapterCount", 1, count), M("GetAdapterIdentifier", 4, ident), M("GetAdapterModeCount", 3, mode_count), M("EnumAdapterModes", 5, enum_mode), M("GetAdapterDisplayMode", 3, cur_mode),
  M("CheckDeviceType", 6, dev_type), M("CheckDeviceFormat", 7, format), M("CheckDeviceMultiSampleType", 7, samples), M("CheckDepthStencilMatch", 6, ok), M("CheckDeviceFormatConversion", 5, ok), M("GetDeviceCaps", 4, caps), M("GetAdapterMonitor", 2, monitor), M("CreateDevice", 7, create_device), {0}};
F(create9) { static u32 vt; fprintf(stderr, "Direct3DCreate9(%u)\n", A(0)); return com_new(d3d_methods, &vt, 0); }
const Host d3d_imports[] = {{"Direct3DCreate9", 4, create9}, {0}};
_Static_assert(sizeof d3d_methods / sizeof *d3d_methods == 18, "IDirect3D9 has 17 methods");
