// Window functions: the game's window, hidden windows that only receive messages, and the message queues.
#include "host.h"
#include "window.h"
#include "game.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#define F(n) static u32 n(Cpu *c)
const char *narrow(Cpu *c, u32 p);
enum { WINDOW = 0x10010 };
static u8 keys[256]; static u32 cursor_x, cursor_y;
// Windows by handle. Player input goes to the last visible one, which is the game's.
enum { WINDOWS = 15 };
static struct { u32 proc, user, style, live; pthread_t thread; } wins[WINDOWS]; static u32 main_win = WINDOW, focus, new_proc; static pthread_t main_thread;
static int win_of(u32 h) { return h >= WINDOW && h < WINDOW + WINDOWS && wins[h - WINDOW].live ? (int)(h - WINDOW) : -1; }
typedef struct { u32 hwnd, msg, w, l; pthread_t to; } Msg; static Msg queue[256]; static unsigned count;
static pthread_mutex_t qm = PTHREAD_MUTEX_INITIALIZER;
static void post_to(u32 h, u32 m, u32 w, u32 l) { int k = win_of(h); pthread_mutex_lock(&qm); if (count < 256) queue[count++] = (Msg){h, m, w, l, k < 0 ? main_thread : wins[k].thread}; pthread_mutex_unlock(&qm); }
static void post(u32 m, u32 w, u32 l) { post_to(main_win, m, w, l); }
// The oldest message for this thread, and for one window and range of messages if they are given.
static int take(Msg *m, int keep, u32 h, u32 lo, u32 hi) {
  pthread_mutex_lock(&qm); int found = 0;
  for (unsigned i = 0; i < count && !found; i++) if ((!queue[i].to || pthread_equal(queue[i].to, pthread_self())) && (!h || queue[i].hwnd == h) && ((!lo && !hi) || (queue[i].msg >= lo && queue[i].msg <= hi) || queue[i].msg == 0x12)) { *m = queue[i]; found = 1; if (!keep) { memmove(queue + i, queue + i + 1, (count - i - 1) * sizeof *queue); count--; } }
  pthread_mutex_unlock(&qm); return found;
}
// Set 1 scan code for a virtual key, with bit 8 for extended keys, as Windows puts it in bits 16 to 24 of lParam.
static u32 scan(u32 k) {
  static const char row[] = "QWERTYUIOP\0\0\0\0ASDFGHJKL\0\0\0\0\0ZXCVBNM"; if (k >= 'A' && k <= 'Z') for (u32 i = 0; i < sizeof row; i++) if (row[i] == (char)k) return 0x10 + i;
  static const u8 pad[] = {0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49}; if (k >= 0x60 && k <= 0x69) return pad[k - 0x60]; if (k >= '1' && k <= '9') return k - '1' + 2; if (k >= 0x70 && k <= 0x79) return k - 0x70 + 0x3b;
  switch (k) { case '0': return 0x0b; case 0x1b: return 1; case 8: return 0x0e; case 9: return 0x0f; case 0x0d: return 0x1c; case 0x20: return 0x39; case 0x10: return 0x2a; case 0x11: return 0x1d; case 0x12: return 0x38; case 0x14: return 0x3a; case 0x7a: return 0x57; case 0x7b: return 0x58;
    case 0xbd: return 0x0c; case 0xbb: return 0x0d; case 0xdb: return 0x1a; case 0xdd: return 0x1b; case 0xba: return 0x27; case 0xde: return 0x28; case 0xc0: return 0x29; case 0xdc: return 0x2b; case 0xbc: return 0x33; case 0xbe: return 0x34; case 0xbf: return 0x35;
    case 0x24: return 0x147; case 0x26: return 0x148; case 0x21: return 0x149; case 0x25: return 0x14b; case 0x27: return 0x14d; case 0x23: return 0x14f; case 0x28: return 0x150; case 0x22: return 0x151; case 0x2d: return 0x152; case 0x2e: return 0x153; default: return 0; }
}
void dinput_key(u32 scan, int down);
int pointer_at[2];   // where the game was last told the mouse pointer is
void user_post(u32 m, u32 w, u32 l) {
  if (m == 0x200) { pointer_at[0] = (short)l; pointer_at[1] = (short)(l >> 16); }
  if (m == 0x100 || m == 0x101) { l |= scan(w) << 16; dinput_key(scan(w), m == 0x100); }
  switch (m) { case 0x100: keys[w & 255] = 1; break; case 0x101: keys[w & 255] = 0; break; case 0x201: case 0x203: keys[1] = 1; break; case 0x202: keys[1] = 0; break; case 0x204: keys[2] = 1; break; case 0x205: keys[2] = 0; break; }
  if (m >= 0x200 && m < 0x20a) { cursor_x = l & 0xffff; cursor_y = l >> 16; }
  post(m, w, l);
}
static u32 send(Cpu *c, u32 h, u32 m, u32 w, u32 l) { int k = win_of(h); return k >= 0 && wins[k].proc ? call_guest(c, wins[k].proc, 4, (u32[]){h, m, w, l}) : 0; }
F(imm) { if (getenv("TRACE_INPUT")) fprintf(stderr, "[ime] %08x %x from %08x\n", A(0), A(1), R32(c, c->r[4])); return 0; } F(zero) { return 0; } F(one) { return 1; } F(handle) { return 0x10020; } F(window) { return main_win; }
// Window classes by name. The class of the window that the game creates decides which procedure gets its messages.
static struct { char name[64]; u32 proc; } classes[32]; static u32 class_len;
static u32 class_add(const char *name, u32 proc) { if (class_len == 32) return 0; snprintf(classes[class_len].name, sizeof classes->name, "%s", name); classes[class_len].proc = proc; fprintf(stderr, "window class \"%s\" registered, procedure %08x\n", name, proc); return 0xc001 + class_len++; }
static void class_use(const char *name, u32 atom) { u32 k = atom - 0xc001; if (atom >= 0x10000) for (k = 0; k < class_len && strcasecmp(classes[k].name, name); k++) {} new_proc = k < class_len ? classes[k].proc : 0; }
F(reg_class) { return class_add(STR(R32(c, A(0) + 36)), R32(c, A(0) + 4)); } F(reg_class_w) { return class_add(narrow(c, R32(c, A(0) + 36)), R32(c, A(0) + 4)); } F(reg_class_ex) { return class_add(STR(R32(c, A(0) + 40)), R32(c, A(0) + 8)); }
F(class_info) { u32 n = A(1); if (n >= 0x10000) for (u32 k = 0; k < class_len; k++) if (!strcasecmp(classes[k].name, STR(n))) { W32(c, A(2) + 8, classes[k].proc); return 0xc001 + k; } return 0; }
static u32 create(Cpu *c, const char *title) {
  int k = 0; while (k < WINDOWS && wins[k].live) k++; if (k == WINDOWS) return 0;
  u32 h = WINDOW + k; int seen = (s32)A(6) >= 300 && (s32)A(7) >= 200; fprintf(stderr, "window \"%s\" %dx%d%s\n", title, (s32)A(6), (s32)A(7), seen ? "" : ", hidden");
  wins[k].proc = new_proc; wins[k].user = 0; wins[k].style = A(3); wins[k].thread = pthread_self(); wins[k].live = 1; if (!main_thread) main_thread = pthread_self();
  if (seen) { main_win = h; win_open(A(6), A(7), title); }
  u32 cs = guest_alloc(48, 0); u32 v[12] = {A(11), A(10), A(9), A(8), A(7), A(6), A(5), A(4), A(3), A(2), A(1), A(0)}; memcpy(PTR(cs), v, 48);
  u32 r = send(c, h, 0x81, 0, cs) ? send(c, h, 1, 0, cs) : ~0u; guest_free(cs); if (r == ~0u) { wins[k].live = 0; return 0; }
  if (seen) { post(0x1c, 1, 0); post(6, 1, 0); post(7, 0, 0); focus = h; } return h;
}
F(destroy) { int k = win_of(A(0)); if (k < 0) return 0; send(c, A(0), 2, 0, 0); send(c, A(0), 0x82, 0, 0); wins[k].live = 0; return 1; }
F(window_info) { int w = 0, h = 0, k = win_of(A(0)); if (k < 0) return 0; if (A(0) == main_win) win_size(&w, &h); u32 v[14] = {0, 0, w, h, 0, 0, w, h, wins[k].style, 0, 1}; memcpy(PTR(A(1) + 4), v, 56); return 1; }   // the picture fills the window; 1: in use
F(is_window) { return win_of(A(0)) >= 0; }
F(send_message) { return send(c, A(0), A(1), A(2), A(3)); }
F(send_timeout) { u32 v = send(c, A(0), A(1), A(2), A(3)); if (A(6)) W32(c, A(6), v); return 1; }
F(post_message) { if (A(0) == 0xffff) return 1; post_to(A(0), A(1), A(2), A(3)); return 1; }   // 0xffff: every window of every program
F(create_w) { class_use(A(1) >= 0x10000 ? narrow(c, A(1)) : "", A(1)); return create(c, A(2) ? narrow(c, A(2)) : ""); } F(create_a) { class_use(A(1) >= 0x10000 ? STR(A(1)) : "", A(1)); return create(c, A(2) ? STR(A(2)) : ""); }
F(set_long) { int k = win_of(A(0)); if (k < 0) return 0; u32 *p = (s32)A(1) == -16 ? &wins[k].style : (s32)A(1) == -4 ? &wins[k].proc : (s32)A(1) == -21 ? &wins[k].user : 0; if (!p) return 0; u32 o = *p; *p = A(2); return o; }
F(defproc) { switch (A(1)) { case 0x81: return 1; case 0x14: return 1; default: return 0; } }
F(rect) { int w, h; win_size(&w, &h); u32 v[4] = {0, 0, w, h}; memcpy(PTR(A(1)), v, 16); return 1; }
static void give(u32 p, const Msg *m) { u32 v[7] = {m->hwnd, m->msg, m->w, m->l, 0, cursor_x, cursor_y}; memcpy(PTR(p), v, 28); }
F(peek) { win_pump(); Msg m; if (!take(&m, !(A(4) & 1), A(1), A(2), A(3))) return 0; give(A(0), &m); return 1; }
F(get) { Msg m; while (win_pump(), !take(&m, 0, A(1), A(2), A(3))) usleep(1000); give(A(0), &m); return m.msg != 0x12; }
F(dispatch_) { u32 p = A(0); if (getenv("TRACE_INPUT") && R32(c, p + 4) != 0x200) fprintf(stderr, "message %x %x %x\n", R32(c, p + 4), R32(c, p + 8), R32(c, p + 12)); return send(c, R32(c, p), R32(c, p + 4), R32(c, p + 8), R32(c, p + 12)); }
F(key) { return A(0) < 256 && keys[A(0)] ? 0xffff8000u : 0; }
F(quit) { post(0x12, A(0), 0); return 0; } F(get_long) { int k = win_of(A(0)); if (k < 0) return 0; switch ((s32)A(1)) { case -16: return wins[k].style; case -4: return wins[k].proc; case -21: return wins[k].user; default: return 0; } }
F(focus_get) { return focus; } F(focus_set) { u32 o = focus; focus = A(0); return o; } F(dbl) { return 500; } F(layout) { return 0x04090409; } F(layouts) { if (A(0) && A(1)) W32(c, A(1), 0x04090409); return 1; }
const Host user_imports[] = {
  {"GetWindowInfo", 8, window_info},
  {"LoadIconA", 8, handle}, {"LoadCursorFromFileA", 4, handle}, {"SetCursor", 4, handle}, {"GetStockObject", 4, handle}, {"RegisterClassW", 4, reg_class_w}, {"RegisterClassExA", 4, reg_class_ex}, {"GetClassInfoExA", 12, class_info}, {"CreateWindowExW", 48, create_w}, {"CreateWindowExA", 48, create_a}, {"RegisterClassA", 4, reg_class}, {"SetWindowLongA", 12, set_long}, {"GetActiveWindow", 0, window}, {"DefWindowProcA", 16, defproc}, {"DefWindowProcW", 16, defproc}, {"IsWindowUnicode", 4, one}, {"GetWindowLongA", 8, get_long},
  {"ShowWindow", 8, one}, {"UpdateWindow", 4, one}, {"SetWindowPos", 28, one}, {"SetForegroundWindow", 4, one}, {"SetWindowTextA", 8, one}, {"SetWindowTextW", 8, one}, {"DrawMenuBar", 4, one}, {"GetSystemMenu", 8, zero}, {"DeleteMenu", 12, one}, {"IsIconic", 4, zero}, {"AdjustWindowRect", 12, one}, {"GetClientRect", 8, rect}, {"GetWindowRect", 8, rect},
  {"ClientToScreen", 8, one}, {"ScreenToClient", 8, one}, {"GetFocus", 0, focus_get}, {"SetFocus", 4, focus_set}, {"GetForegroundWindow", 0, window}, {"GetDesktopWindow", 0, handle}, {"PeekMessageA", 20, peek}, {"GetMessageA", 16, get}, {"TranslateMessage", 4, zero}, {"DispatchMessageA", 4, dispatch_}, {"PostQuitMessage", 4, quit}, {"PostMessageA", 16, post_message}, {"SendMessageA", 16, send_message}, {"SendMessageTimeoutA", 28, send_timeout}, {"DestroyWindow", 4, destroy}, {"IsWindow", 4, is_window},
  {"SetTimer", 16, one}, {"KillTimer", 8, one}, {"ClipCursor", 4, one}, {"GetKeyState", 4, key}, {"GetAsyncKeyState", 4, key}, {"GetDoubleClickTime", 0, dbl}, {"GetKeyboardLayout", 4, layout}, {"GetKeyboardLayoutList", 8, layouts}, {"EnumThreadWindows", 12, one}, {"EnumDisplayDevicesA", 16, zero},
  {"ImmGetContext", 4, zero}, {"ImmCreateContext", 0, zero}, {"ImmAssociateContext", 8, imm}, {"ImmReleaseContext", 8, one}, {"ImmDestroyContext", 4, one}, {0}};
