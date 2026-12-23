// Scripted input for tests, shared by the Mac and iOS windows.
#include "clock.h"
#include "touch.h"
#include "window.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <time.h>
void (*win_gesture)(const char *); // set by the iOS app
extern unsigned char *G; // guest memory
unsigned short win_extra_mode[2], win_screen[2];
static double now(void) { return now_ns() * 1e-9; }
// Unattended tests: INPUT="14k27,20m500x300,21c500x300" presses a key, moves or clicks at the given second.
void win_script(void) {
  static const char *p; static double start; static int up; static unsigned upk, upat; if (!start) { start = now(); p = getenv("INPUT"); }
  if (up && !--up) { if (upk) user_post(0x101, upk, 0xc0000001); else user_post(0x202, 0, upat); return; }
  int t, a, b = 0; char k; if (up || !p || sscanf(p, "%d%c%dx%d", &t, &k, &a, &b) < 3 || now() - start < t) return;
  unsigned at = a | b << 16; if (k == 'k') { user_post(0x100, a, 1); if (a >= 32 && a < 127) user_post(0x102, a, 1); upk = a; up = 6; } else { user_post(0x200, 0, at); if (k == 'c') { user_post(0x201, 1, at); upk = 0; upat = at; up = 6; } }
  p = strchr(p, ','); if (p) p++;
}
// Live tests: lines appended to the file named by CONTROL are carried out in order.
// h <key> <frames> (hold), z <wheel>, g <file> (guest memory), p <address> <count> (print), v <address> <value> (set a float), k <key>, t <text>, m <x> <y>, c <x> <y> (click), r <x> <y> (right click), d <x> <y> <x2> <y2> (drag), w <frames>, s <file> (capture)
char win_capture[512]; int win_dump; unsigned win_skip, win_show; // f: list the next frame's draws
void win_control(void) {
  static FILE *f; static int tick, wait; static double until; static const char *path; if (!tick++) path = getenv("CONTROL"); if (!path) return; // waits are in game frames of 1/30 s, not in calls, which come far more often on phones
  if (wait) { until = now() + wait / 30.; wait = 0; } if (now() < until) return;
  static struct { int n; unsigned m[3][3]; } todo; static int at;
  if (at < todo.n) { user_post(todo.m[at][0], todo.m[at][1], todo.m[at][2]); at++; wait = 8; return; }
  if (!f && !(f = fopen(path, "r"))) return; char l[600]; clearerr(f); long pos = ftell(f); if (!fgets(l, sizeof l, f)) { struct stat a, b; static int n; if (++n % 15 == 0 && !stat(path, &a) && !fstat(fileno(f), &b)) { if (a.st_ino != b.st_ino) { fclose(f); f = 0; } else if (b.st_size < pos) fseek(f, 0, SEEK_SET); } return; } // a file written again in place starts over // a replaced file is read from its start
  if (!strchr(l, '\n')) { fseek(f, pos, SEEK_SET); return; }
  int a = 0, b = 0, x = 0, y = 0; char k = l[0]; l[strcspn(l, "\n")] = 0; sscanf(l + 1, "%d %d %d %d", &a, &b, &x, &y); unsigned p = a | b << 16, q = x | y << 16; at = todo.n = 0; wait = 4;
#define DO(M, WP, LP) (todo.m[todo.n][0] = M, todo.m[todo.n][1] = WP, todo.m[todo.n++][2] = LP)
  if (k == 'c' && getenv("TRACE_SOUND")) fprintf(stderr, "[sound] click at %.3f\n", now_ns() * 1e-9);
  if (k == 'h') { user_post(0x100, a, 1); DO(0x101, a, 0xc0000001); wait = b; return; }
  if (k == 'z') { user_post(0x20a, (unsigned)a << 16, 512 | 384 << 16); return; }
  if (k == 'P' || k == 'T' || k == 'Z' || k == 'L' || k == 'C' || k == 'H') { // touch: P x y x2 y2 pans, T turns and Z zooms by hundredths, L finger left right top sets the panels, C x y taps and H x y points
    float gx, gy; if (k == 'P') touch_pan(a, b, x, y); else if (k == 'T') touch_turn(a / 100.f); else if (k == 'Z') touch_zoom(a / 100.f); else if (k == 'L') { int w, h; win_size(&w, &h); panels_setup(w, h, a, b, x, y); }
    else { gx = a; gy = b; unsigned g = (unsigned)gx | (unsigned)gy << 16; if (k == 'C') touch_tap(gx, gy, 0); else DO(0x200, 0, g); } return; }
  if (k == 'G' || k == 'V' || k == 'B') { if (win_gesture) win_gesture(l); return; } // fingers on the iPhone, see ios/gestures.m
  if (k == 'f') { win_dump = 1; return; }
  if (k == 'U') { extern int touch_list; touch_list = 1; return; } // U: list the visible parts of the interface
  if (k == 'X') { extern unsigned win_show; win_show = (unsigned)strtoul(l + 1, 0, 10); return; } // X <vertex shader id>: print its next draw's shaders as translated
  if (k == 'x') { extern unsigned win_skip; win_skip = (unsigned)strtoul(l + 1, 0, 10); return; } // x <vertex shader id>: leave out its draws, to find a faulty one; x 0 ends it
  if (k == 'g') { FILE *o = fopen(l + 2, "wb"); if (!o) return; static char in[1 << 18]; for (unsigned long long at = 1 << 20; at < 1ull << 32; at += 1 << 20) { mincore(G + at, 1 << 20, in); for (int i = 0; i < 64; i++) if (in[i] & 1) { unsigned g = (unsigned)at + i * 16384; fwrite(&g, 4, 1, o); fwrite(G + g, 1, 16384, o); } } fclose(o); fprintf(stderr, "[probe] memory written\n"); return; }
  if (k == 'o') { unsigned g = 0, v = 0; char t = 'u'; float x; if (sscanf(l + 1, "%x %c", &g, &t) == 2) { if (t == 'f') { sscanf(l + 1, "%x f %f", &g, &x); memcpy(G + g, &x, 4); } else if (t == 'b') { sscanf(l + 1, "%x b %x", &g, &v); G[g] = v; } else { sscanf(l + 1, "%x u %x", &g, &v); memcpy(G + g, &v, 4); } } return; } // writes a float, byte or word
  if (k == 'p') { unsigned g = 0, n = 1; sscanf(l + 1, "%x %u", &g, &n); for (unsigned i = 0; i < n; i++) { unsigned v; float f; memcpy(&v, G + g + 4 * i, 4); memcpy(&f, &v, 4); fprintf(stderr, "[probe] %08x: %08x %g\n", g + 4 * i, v, f); } return; }
  if (k == 'v') { unsigned g = 0; float f = 0; sscanf(l + 1, "%x %f", &g, &f); memcpy(G + g, &f, 4); return; }
  if (k == 'N') { float gx, gy, hx, hy; int what = panels_hit(a, b, &gx, &gy); panels_hit(x, y, &hx, &hy); unsigned g = (unsigned)gx | (unsigned)gy << 16, h = (unsigned)hx | (unsigned)hy << 16; if (what != ON_MINIMAP) return; panels_pointer(gx, gy); user_post(0x200, 0, g); DO(0x204, 2, g); DO(0x200, 2, h); DO(0x205, 0, h); return; } // N x y x2 y2: a finger dragged on the small map
  if (k == 'k') { DO(0x100, a, 1); DO(0x101, a, 0xc0000001); } else if (k == 't') { for (char *s = l + 2; *s; s++) user_post(0x102, (unsigned char)*s, 1); } else if (k == 'm') DO(0x200, 0, p); else if (k == 'c') { DO(0x200, 0, p); DO(0x201, 1, p); DO(0x202, 0, p); }
  else if (k == 'r') { DO(0x200, 0, p); DO(0x204, 2, p); DO(0x205, 0, p); } else if (k == 'd') { user_post(0x200, 0, p); DO(0x201, 1, p); DO(0x200, 1, q); DO(0x202, 0, q); } else if (k == 'w') wait = a; else if (k == 's') snprintf(win_capture, sizeof win_capture, "%s", l + 2);
}
