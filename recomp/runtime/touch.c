// Touch controls: moves the game's camera directly and works out what a finger is on. Runs on the game's own thread, once a
// frame, because it calls functions of the game.
#include "host.h"
#include "game.h"
#include "touch.h"
#include "window.h"
#include <dispatch/dispatch.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
unsigned short screen_size[2]; extern int pointer_at[2];
// The battle variable points to an object that holds the camera. In the camera: the point it looks at (y is up), its angle around
// that point and above the ground, and its distance; also its place, directions, the tangent of half its angle of view and the part of
// the screen {left, right, top, bottom} that shows the battle. The functions that set them also keep them in the allowed range.
enum { CAMERA = 0x0c, EYE = 0x3c, AHEAD = 0x48, UP = 0x54, ANGLE = 0x68, LENS = 0x6c, FRAME = 0x70, TARGET = 0xbc, ORBIT = 0xec, DISTANCE = 0x104, COMMIT = 0x10 };
enum { PLAYER = 0x14, SELECTION = 0x28, CHOSEN = 0x3c, POINTED = 0xa4 };  // the way from the player's object to the selected units and to the unit under the pointer
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static float pans[64][4], zoom_ = 1, turn_; static int npan;
static u32 word(u32 a) { u32 v; memcpy(&v, G + a, 4); return v; } static float real(u32 a) { float v; memcpy(&v, G + a, 4); return v; }
static atomic_int battle; int touch_battle(void) { return battle; }
void touch_pan(float x0, float y0, float x1, float y1) { pthread_mutex_lock(&lock); if (npan == 64) npan = 0; float *p = pans[npan++]; p[0] = x0; p[1] = y0; p[2] = x1; p[3] = y1; pthread_mutex_unlock(&lock); }
void touch_zoom(float f) { pthread_mutex_lock(&lock); zoom_ *= f; pthread_mutex_unlock(&lock); }
void touch_turn(float r) { pthread_mutex_lock(&lock); turn_ += r; pthread_mutex_unlock(&lock); }

// ---- the game's own functions
static u32 ask(Cpu *c, u32 f, u32 self, int n, const u32 *args) { // calls a method and leaves the caller's registers alone
  Cpu keep = *c; c->r[1] = self; u32 r = call_guest(c, f, n, args); u32 low = c->r[4]; (void)low; *c = keep; return r;
}
static u32 ui(const char *name) { static const Module *m; if (!m) m = module_named("userinterface.dll"); return m ? module_symbol(m, name) : 0; }
static u32 screens(Cpu *c) { static u32 f; if (!f) f = ui("?i@ScreenManager@UI@@SGPAV12@XZ"); return f ? ask(c, f, 0, 0, 0) : 0; }
static const char *screen_name(Cpu *c, u32 screen) { static u32 f; if (!f) f = ui("?GetName@Screen@UI@@QBEPBDXZ"); u32 s = ask(c, f, screen, 0, 0); return s ? STR(s) : ""; }
// The screens on show, topmost first: a ring of {next, previous, screen}.
static int shown(Cpu *c, u32 out[8]) { u32 m = screens(c), head = m ? word(m + 0x10) : 0; int n = 0; if (head) for (u32 at = word(head + 4); at != head && n < 8; at = word(at + 4)) out[n++] = word(at + 8); return n; }
// The part of the interface under a point of the picture, by name; the names are the same in all four games. A widget keeps its
// rectangle {left, right, top, bottom} relative to its parent's corner, in fractions of the screen; the children that a group
// draws last lie on top.
static u32 hit_test, spot_; static char path_[400];
static u32 children(Cpu *c, u32 w, u32 *end);
static u32 deepest(Cpu *c, u32 w, const float *in, int depth) {
  if (!w) return 0; memcpy(PTR(spot_ + 8), in, 16); if (!(ask(c, hit_test, w, 2, (u32[]){spot_ + 8, spot_}) & 255)) return 0;
  float me[4]; memcpy(me, PTR(w + 0x48), 16); me[0] += in[0]; me[1] += in[0]; me[2] += in[2]; me[3] += in[2];
  u32 last = 0, first = depth < 12 ? children(c, w, &last) : 0;
  for (u32 at = last; at > first; at -= 4) { u32 r = deepest(c, word(at - 4), me, depth + 1); if (r) return r; }
  return w;
}
static u32 widget_at(Cpu *c, float x, float y, int w, int h) {
  static u32 root; if (!root) { root = ui("?GetRootWidget@Screen@UI@@QAEPAVWidget@2@XZ"); hit_test = ui("?HitTest@Widget@UI@@QBE_NABVRect2f@MathPrim@@ABVVector2f@Math@@@Z"); spot_ = guest_alloc(32, 0); }
  float at[2] = {x / w, y / h}, whole[4] = {0, 1, 0, 1}; memcpy(PTR(spot_), at, 8); u32 s[8]; int n = shown(c, s);
  for (int i = 0; i < n; i++) { u32 r = deepest(c, ask(c, root, s[i], 0, 0), whole, 0); if (r) return r; } return 0;
}
static const char *widget_name(Cpu *c, u32 w) { static u32 f; if (!f) f = ui("?GetName@Widget@UI@@QBEPBDXZ"); u32 s = w ? ask(c, f, w, 0, 0) : 0; return s ? STR(s) : ""; }
static const char *cursor_name(void) { u32 m = game->cursor ? word(game->cursor) : 0; if (!m) return ""; u32 list = word(m + 4), k = word(m + 0x1c); if (!list || k >= (word(m + 8) - list) / 40) return ""; u32 s = word(list + 40 * k); return s ? STR(s) : ""; }

// ---- units
static u32 sim(const char *name) { static const Module *m; if (!m) m = module_named("simengine.dll"); return m ? module_symbol(m, name) : 0; }
static u32 units(void) { u32 p = game->player_root ? word(game->player_root + 4) : 0; if (!p || !(p = word(p + game->player_field)) || !(p = word(p + PLAYER)) || !(p = word(p))) return 0; return word(p + SELECTION); }
static u32 first(Cpu *c, u32 group) {
  static u32 none, front; if (!none) { none = sim("?empty@?$EntityHolderGroup@VEntityHolderNonConst@@@@QBE_NXZ"); front = sim("?front@?$EntityHolderGroup@VEntityHolderNonConst@@@@QBEPAVEntity@@XZ"); }
  return !group || ask(c, none, group, 0, 0) & 255 ? 0 : ask(c, front, group, 0, 0);
}
static u32 owner_of(Cpu *c, u32 unit) { static u32 f; if (!f) f = sim("?GetOwner@Entity@@QBEPBVPlayer@@XZ"); return unit ? ask(c, f, unit, 0, 0) : 0; }
// After an order button was pressed, the game waits for a place or a target: then every click has to be the left one. It hides the
// description of the selected units meanwhile.
enum { STATE = 0x44, HIDDEN = 16 };
static u32 children(Cpu *c, u32 w, u32 *end) { static u32 qi; if (!qi) qi = ui("?QI@Widget@UI@@QAEPAVWidgetExtension@2@K@Z"); u32 g = w ? ask(c, qi, w, 1, (u32[]){1}) : 0; *end = g ? word(g + 0x10) : 0; return g ? word(g + 0xc) : 0; }
static u32 child(Cpu *c, u32 w, const char *name) { u32 end, at = children(c, w, &end); for (; at < end; at += 4) if (!strcmp(widget_name(c, word(at)), name)) return word(at); return 0; }
static u32 game_screen; // while a battle is on
static int waits(Cpu *c) {
  u32 end, at = children(c, child(c, child(c, game_screen, "grpBackground"), "grpTaskbar"), &end); if (!at) return 0;
  for (; at < end; at += 4) { u32 w = word(at); const char *n = widget_name(c, w); if (!(word(w + STATE) & HIDDEN) && strstr(n, "Selection") && strcmp(n, "grpStructureSelection")) return 0; } return 1;
}
static int gives_order(Cpu *c) {
  u32 u = units(), chosen = u ? first(c, u + CHOSEN) : 0; if (!chosen || waits(c)) return 0;
  u32 at = first(c, u + POINTED); if (!at || owner_of(c, at) != owner_of(c, chosen)) return 1; if (at == chosen) return 0;
  // Something of the player's own: normally a tap selects it. The game's pointer changes when the selected units can do something
  // with it, such as go on building it, repair it or get into it.
  static const char *const plain[] = {"", "default", "attack", "cover", "move"}; const char *n = cursor_name();
  for (unsigned i = 0; i < sizeof plain / sizeof *plain; i++) if (!strcmp(n, plain[i])) return 0; return strncmp(n, "select", 6) != 0;
}

int touch_list; static void list(Cpu *c, u32 w, int depth) { // TRACE_TOUCH: the visible parts of the interface
  if (word(w + STATE) & HIDDEN) return; u32 end, at = children(c, w, &end);
  fprintf(stderr, "[part] %*s%s %.3f %.3f %.3f %.3f\n", depth * 2, "", widget_name(c, w), real(w + 0x48), real(w + 0x4c), real(w + 0x50), real(w + 0x54)); for (; at < end; at += 4) list(c, word(at), depth + 1);
}
// ---- the camera
static int ground(u32 k, float drop, float x, float y, float *out) { // the point under a pixel, relative to the camera, on the level of the look-at point
  float ahead[3], up[3], right[3], part[4], lens = real(k + LENS); memcpy(ahead, G + k + AHEAD, 12); memcpy(up, G + k + UP, 12); memcpy(part, G + k + FRAME, 16);
  float w = (part[1] - part[0]) * screen_size[0], h = (part[3] - part[2]) * screen_size[1]; if (!(w > 1) || !(h > 1)) return 0;
  right[0] = up[1] * ahead[2] - up[2] * ahead[1]; right[1] = up[2] * ahead[0] - up[0] * ahead[2]; right[2] = up[0] * ahead[1] - up[1] * ahead[0];
  float a = (2 * (x - part[0] * screen_size[0]) / w - 1) * lens, b = (1 - 2 * (y - part[2] * screen_size[1]) / h) * lens * h / w, d[3]; for (int i = 0; i < 3; i++) d[i] = ahead[i] + a * right[i] + b * up[i];
  if (d[1] > -.15f) d[1] = -.15f;            // near the horizon the ground would run away
  out[0] = d[0] * drop / -d[1]; out[1] = d[2] * drop / -d[1]; return 1;
}
static void camera(Cpu *c, u32 k) {
  pthread_mutex_lock(&lock); float p[64][4], z = zoom_, t = turn_; int n = npan; memcpy(p, pans, sizeof p); npan = 0; zoom_ = 1; turn_ = 0; pthread_mutex_unlock(&lock);
  if ((!n && z == 1 && t == 0) || !battle) return; static u32 at; if (!at) at = guest_alloc(16, 0);
  float v[3], drop = real(k + EYE + 4) - real(k + TARGET + 4); memcpy(v, G + k + TARGET, 12); u32 w;
  if (n && drop > 1) { for (int i = 0; i < n; i++) { float a[2], b[2]; if (!ground(k, drop, p[i][0], p[i][1], a) || !ground(k, drop, p[i][2], p[i][3], b)) break; v[0] += a[0] - b[0]; v[2] += a[1] - b[1]; } memcpy(G + at, v, 12); ask(c, game->set_target, k, 1, &at); }
  if (z != 1) { float d = real(k + DISTANCE) / z; memcpy(&w, &d, 4); ask(c, game->set_distance, k, 1, &w); }
  if (t != 0) { float r = remainderf(real(k + ORBIT) + t, 2 * (float)M_PI); memcpy(&w, &r, 4); ask(c, game->set_orbit, k, 1, &w); }
  ask(c, word(word(k) + COMMIT), k, 0, 0);
}

// ---- fingers. The app's main thread asks and the game's thread answers in its next frame.
static struct { float x, y; int answer; atomic_int state; } query; static dispatch_semaphore_t answered;
static int kind(Cpu *c, float x, float y) { u32 w = widget_at(c, x, y, screen_size[0], screen_size[1]); const char *n = widget_name(c, w); return !w || !strcmp(n, "ctmSimVis") ? ON_MAP : !strcmp(n, "ctmMinimap") ? ON_MINIMAP : ON_PANEL; }
static struct { float x, y; int twice, step, right; } tap; static atomic_int tap_new; static struct { float x, y; int twice; } tap_in;
void touch_tap(float x, float y, int twice) { pthread_mutex_lock(&lock); tap_in.x = x; tap_in.y = y; tap_in.twice = twice; tap_new = 1; pthread_mutex_unlock(&lock); }
static void tapping(Cpu *c) { // the pointer goes there first, because the game looks at what lies under it once a frame
  if (!tap.step) { if (!tap_new) return; pthread_mutex_lock(&lock); tap.x = tap_in.x; tap.y = tap_in.y; tap.twice = tap_in.twice; tap_new = 0; pthread_mutex_unlock(&lock); }
  u32 at = (u32)tap.x | (u32)tap.y << 16;
  switch (++tap.step) {
    case 1: user_post(0x200, 0, at); break;
    case 6: tap.right = !tap.twice && battle && kind(c, tap.x, tap.y) == ON_MAP && gives_order(c); user_post(tap.right ? 0x204 : tap.twice ? 0x203 : 0x201, tap.right ? 2 : 1, at); break;
    case 8: user_post(tap.right ? 0x205 : 0x202, 0, at); tap.step = 0; break;
  }
}
// Positions are relative to the parent, in fractions of the screen: {left, right, top, bottom}.
static void place(Cpu *c, u32 w, float x0, float x1, float y0, float y1) { static u32 set, at; if (!set) { set = ui("?SetRect@Widget@UI@@QAEXABVRect2f@MathPrim@@@Z"); at = guest_alloc(16, 0); } float r[4] = {x0, x1, y0, y1}; memcpy(PTR(at), r, 16); ask(c, set, w, 1, &at); }
// Dawn of War and Winter Assault lay the interface out in 4:3 and centre it on a wider screen, with the map as large as that part and
// ending above the lower panels. During a battle let the map fill the screen, also beside and behind the panels; these keep their
// place and shape. The parent's corner moves, so its old distance is added to them.
static void widen(Cpu *c, u32 k) {
  float left = real(game_screen + 0x48); if (!(left > .001f)) return;
  // The angle is the horizontal one: without this the wider map would show less at its top and bottom.
  float lens = tanf(real(k + ANGLE) / 2) / (1 - 2 * left), angle = 2 * atanf(lens); memcpy(G + k + ANGLE, &angle, 4); memcpy(G + k + LENS, &lens, 4); ask(c, word(word(k) + COMMIT), k, 0, 0);
  u32 end, at = children(c, game_screen, &end); place(c, game_screen, 0, 1, real(game_screen + 0x50), real(game_screen + 0x54));
  for (; at < end; at += 4) { u32 w = word(at); if (!strcmp(widget_name(c, w), "ctmSimVis")) place(c, w, 0, 1, 0, 1); else place(c, w, real(w + 0x48) + left, real(w + 0x4c) + left, real(w + 0x50), real(w + 0x54)); }
}
// The menus of these two games have a live scene behind them: let that fill the screen, with the main menu at the right edge as designed.
static int holds(Cpu *c, u32 w, const char *name, int depth) { if (!strcmp(widget_name(c, w), name)) return 1; u32 end, at = children(c, w, &end); if (depth) for (; at < end; at += 4) if (holds(c, word(at), name, depth - 1)) return 1; return 0; }
static void spread(Cpu *c, u32 w, float left, float by) {
  u32 end, at = children(c, w, &end); place(c, w, 0, 1, real(w + 0x50), real(w + 0x54));
  for (; at < end; at += 4) {
    u32 x = word(at); int menu = !strcmp(widget_name(c, x), "grpMenu"); float y0 = real(x + 0x50), y1 = real(x + 0x54);
    if (menu || holds(c, x, "sceneBackground", 2)) spread(c, x, left, menu ? 2 * left : left);
    else if (real(x + 0x4c) - real(x + 0x48) > .95f * (1 - 2 * left)) place(c, x, 0, 1, y0, y1); // the line of help at the bottom
    else place(c, x, real(x + 0x48) + by, real(x + 0x4c) + by, y0, y1);
  }
}
// The button that starts a loaded battle is tiny, and lies where a finger swipes up to leave the app.
int touch_screen;
__attribute__((constructor)) static void fingers(void) { if (getenv("TOUCH_SCREEN")) touch_screen = 1; } // for tests on a Mac
static void start_button(Cpu *c, u32 top) {
  u32 w = child(c, top, "btnStart"); if (!w || real(w + 0x54) - real(w + 0x50) > .08f) return; u32 map = child(c, top, "artMap"); // drawn over the button in Dark Crusade and Soulstorm, so it goes above that
  float x = .5f - real(top + 0x48), y = (map ? real(map + 0x50) - .06f : .91f) - real(top + 0x50); place(c, w, x - .16f, x + .16f, y - .11f, y);
}
// The game takes text while a text box has its attention: then the app shows the keyboard, and again when the box is tapped.
static atomic_int tapped_; void touch_tapped(void) { tapped_ = 12; }
static int text_box(Cpu *c, u32 w) { const char *n = widget_name(c, w); return strcasestr(n, "edit") != 0; }
static u32 find_box(Cpu *c, u32 w, int depth) { if (!w || word(w + STATE) & HIDDEN) return 0; if (text_box(c, w)) return w; u32 end, at = depth < 12 ? children(c, w, &end) : (end = 0); for (; at < end; at += 4) { u32 r = find_box(c, word(at), depth + 1); if (r) return r; } return 0; }
static void typing(Cpu *c, u32 top) {
  static u32 f, at; if (!f) { const Module *m = module_named("platform.dll"); f = m ? module_symbol(m, "?GetTextInfo@Input@Plat@@YG_NPA_WIAAI@Z") : 0; at = guest_alloc(1040, 0); if (!f) return; }
  static int was; static u32 box; int on = (ask(c, f, 0, 3, (u32[]){at, 512, at + 1032}) & 255) != 0, again = 0;
  if (tapped_ && !--tapped_ && on) { u32 w = widget_at(c, pointer_at[0], pointer_at[1], screen_size[0], screen_size[1]); if (text_box(c, w)) { box = w; again = 1; } }
  if (on == was && !again) return; was = on; if (on && !again) box = find_box(c, top, 0);
  float y = .5f; if (on && box) { y = (real(box + 0x54) - real(box + 0x50)) / 2; for (u32 q = box; q; q = word(q + 0x60)) y += real(q + 0x50); } win_text(on ? 1 + (int)(y * screen_size[1]) : 0);
}
float touch_sides; // width of the strips beside the pause menu, as a part of the screen
void touch_apply(Cpu *c) {
  if (!screens(c)) return; u32 b = game->battle ? word(game->battle) : 0, k = b ? word(b + CAMERA) : 0, s[8]; int n = shown(c, s); battle = k && n && !strcmp(screen_name(c, s[0]), "GameScreen");
  static u32 root; if (!root) root = ui("?GetRootWidget@Screen@UI@@QAEPAVWidget@2@XZ"); game_screen = battle ? ask(c, root, s[0], 0, 0) : 0; if (game_screen) widen(c, k); if (touch_screen && n && !strcmp(screen_name(c, s[0]), "GameLoadScreen")) start_button(c, ask(c, root, s[0], 0, 0)); u32 top = n ? ask(c, root, s[0], 0, 0) : 0; typing(c, top);
  // A dialog darkens only the 4:3 part of the map or menu behind it.
  touch_sides = 0; for (int i = 0; i < n; i++) {
    u32 r = ask(c, root, s[i], 0, 0); const char *name = screen_name(c, s[i]); float left = r ? fmaxf(0, real(r + 0x48)) : 0;
    if (r && !battle && holds(c, r, "sceneBackground", 2)) { if (left > .001f) spread(c, r, left, left); if (i && top) touch_sides = fmaxf(0, real(top + 0x48)); }
    if (k && !strcmp(name, "PauseDialog")) touch_sides = left;
  }
  if (atomic_load(&query.state) == 1) { query.answer = kind(c, query.x, query.y); atomic_store(&query.state, 2); dispatch_semaphore_signal(answered); }
  tapping(c); if (k) camera(c, k);
  if (touch_list) { touch_list = 0; for (int i = 0; i < n; i++) list(c, ask(c, root, s[i], 0, 0), 0); }
  if (getenv("TRACE_TOUCH")) {
    static char was[1200]; char now[1200] = ""; for (int i = 0; i < n; i++) { strncat(now, screen_name(c, s[i]), 60); strcat(now, " "); }
    u32 over = screen_size[0] ? widget_at(c, pointer_at[0], pointer_at[1], screen_size[0], screen_size[1]) : 0; path_[0] = 0; for (u32 q = over; q; q = word(q + 0x60)) { strncat(path_, widget_name(c, q), 40); if (strlen(path_) > 300) break; strcat(path_, "<"); }
    u32 u = battle ? units() : 0, chosen = u ? first(c, u + CHOSEN) : 0, near = u ? first(c, u + POINTED) : 0;
    snprintf(now + strlen(now), 600, "| cursor %s | %s | battle %d, waits %d, selected %08x of %08x, pointed %08x of %08x, order %d", cursor_name(), path_, battle, battle ? waits(c) : 0, chosen, owner_of(c, chosen), near, owner_of(c, near), battle ? gives_order(c) : 0);
    if (strcmp(now, was)) { strcpy(was, now); fprintf(stderr, "[touch] %s at %d %d\n", now, pointer_at[0], pointer_at[1]); }
  }
}
float panels_scale; void panels_setup(int w, int h, float finger, float left, float right, float top) {} void panels_frame(void) {} void panels_pointer(float x, float y) {}
int panels_place(const float b[4], Place out[4]) { return 0; } int panels_hit(float x, float y, float *gx, float *gy) {
  *gx = x; *gy = y; if (!screen_size[0]) return ON_MAP; if (!answered) answered = dispatch_semaphore_create(0);
  while (!dispatch_semaphore_wait(answered, DISPATCH_TIME_NOW)); query.x = x; query.y = y; atomic_store(&query.state, 1);
  int late = dispatch_semaphore_wait(answered, dispatch_time(DISPATCH_TIME_NOW, 100000000)) != 0; int r = late ? ON_PANEL : query.answer; atomic_store(&query.state, 0); return r;
}
