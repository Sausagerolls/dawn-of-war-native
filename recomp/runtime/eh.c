// Visual C++ exception handling: finds the catch block, unwinds guest frames and resumes there.
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static __thread u32 cur_obj, cur_info;
static u32 info_of(u32 h) { const Module *m = owner(h); if (!m) return 0; unsigned lo = 0, hi = m->eh_len; while (lo < hi) { unsigned k = (lo + hi) / 2; if (m->eh[k].handler < h) lo = k + 1; else hi = k; } return lo < m->eh_len && m->eh[lo].handler == h ? m->eh[lo].info : 0; }
static void funclet(Cpu *c, u32 fn, u32 ebp) { u32 keep = c->r[5]; c->r[5] = ebp; call_guest(c, fn, 0, 0); c->r[5] = keep; }
static void unwind(Cpu *c, u32 node, u32 info, s32 to) {
  for (s32 s = (s32)R32(c, node + 8); s != to && s >= 0;) { u32 e = R32(c, info + 8) + 8 * s, act = R32(c, e + 4); s = (s32)R32(c, e); W32(c, node + 8, s); if (act) { if (getenv("TRACE_THROW")) fprintf(stderr, "[throw]  frame %08x info %08x state %d: cleanup %08x\n", node, info, s, act); funclet(c, act, node + 12); } }
}
// Offset adjustment for simple base classes is applied; virtual bases are not supported.
static int match(Cpu *c, u32 h, u32 ti, u32 *obj, u32 *size) {
  u32 type = R32(c, h + 4); if (!type || !G[type + 8]) return 1;
  u32 arr = R32(c, ti + 12);
  for (u32 k = 0; k < R32(c, arr); k++) { u32 ct = R32(c, arr + 4 + 4 * k); if (!strcmp(STR(R32(c, ct + 4) + 8), STR(type + 8))) { if ((s32)R32(c, ct + 12) >= 0) die(c, "catch of a virtual base is not supported"); *obj += R32(c, ct + 8); *size = R32(c, ct + 20); return 1; } }
  return 0;
}
u32 cxx_raise(Cpu *c, u32 obj, u32 ti) {
  if (!ti) { obj = cur_obj; ti = cur_info; if (!ti) die(c, "rethrow without an active exception"); }
  static int trace = -1; if (trace < 0) trace = getenv("TRACE_THROW") != 0;
  const char *name = STR(R32(c, R32(c, R32(c, ti + 12) + 4) + 4) + 8);
  if (trace) fprintf(stderr, "[throw] %s object %08x info %08x from %08x esp %08x%s\n", name, obj, ti, R32(c, c->r[4]), c->r[4], A(1) ? "" : ", again");
  for (u32 node = R32(c, c->fs); node != ~0u; node = R32(c, node)) {
    u32 info = info_of(R32(c, node + 4)); if (!info) continue;       // __try frames only filter hardware faults here
    s32 st = (s32)R32(c, node + 8);
    for (u32 t = 0; t < R32(c, info + 12); t++) {
      u32 b = R32(c, info + 16) + 20 * t; s32 lo = R32(c, b), hi = R32(c, b + 4); if (st < lo || st > hi) continue;
      for (u32 k = 0; k < R32(c, b + 12); k++) {
        u32 h = R32(c, b + 16) + 16 * k, o = obj, size = 4; if (!match(c, h, ti, &o, &size)) continue;
        for (u32 n = R32(c, c->fs); n != node; n = R32(c, n)) { u32 i = info_of(R32(c, n + 4)); W32(c, c->fs, R32(c, n)); if (i) unwind(c, n, i, -1); }
        unwind(c, node, info, lo);
        s32 at = (s32)R32(c, h + 8); if (at) { if (R32(c, h) & 8) W32(c, node + 12 + at, o); else memcpy(PTR(node + 12 + at), PTR(o), size); }
        W32(c, node + 8, hi + 1); u32 po = cur_obj, pi = cur_info; cur_obj = obj; cur_info = ti;
        if (trace) fprintf(stderr, "[throw]  caught by %08x, frame %08x\n", R32(c, h + 12), node);
        funclet(c, R32(c, h + 12), node + 12); u32 resume = c->r[0]; cur_obj = po; cur_info = pi;
        EhFrame *e = c->eh; while (e && e->esp <= node) e = e->prev; if (!e) die(c, "no host frame for the catch of %s", name);
        c->eh = e; e->resume = resume; c->r[4] = R32(c, node - 4); c->r[5] = node + 12; _longjmp(e->jb, 1);
      }
    }
  }
  die(c, "uncaught C++ exception %s", name);
}
u32 cxx_throw(Cpu *c) { return cxx_raise(c, A(0), A(1)); }
