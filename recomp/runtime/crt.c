// The parts of the Microsoft C runtime the program imports.
#include "clock.h"
#include "host.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define F(n) static u32 n(Cpu *c)
#define D(n) RF64(c, c->r[4] + 4 + 4 * (n))
static u32 cell(u32 v) { u32 p = guest_alloc(16, 0); *(u32 *)PTR(p) = v; return p; }
static u32 fret(Cpu *c, double v) { fpush(c, v); return c->r[0]; }

// ---- startup
F(zero) { return 0; } F(ident) { return A(0); }
F(v_acmdln) { static u32 p; return p ? p : (p = cell(guest_str("cnc3"))); } F(v_zero) { return cell(0); }
F(p_fmode) { static u32 p; return p ? p : (p = cell(0)); } F(p_commode) { static u32 p; return p ? p : (p = cell(0)); }
F(initterm) { for (u32 a = A(0), e = A(1); a < e; a += 4) { u32 f = R32(c, a); if (f) { if (getenv("TRACE_INIT")) fprintf(stderr, "init %08x\n", f); call_guest(c, f, 0, 0); } } return 0; }
F(initterm_e) { for (u32 a = A(0), e = A(1); a < e; a += 4) { u32 f = R32(c, a), r = f ? call_guest(c, f, 0, 0) : 0; if (r) return r; } return 0; }
F(getmainargs) { u32 v = guest_alloc(8, 0); W32(c, v, guest_str("w40k.exe")); W32(c, v + 4, 0); W32(c, A(0), 1); W32(c, A(1), v); W32(c, A(2), cell(0)); return 0; }
F(amsg) { die(c, "C runtime start-up error %d", A(0)); } F(c_exit) { fprintf(stderr, "program called exit(%d)\n", A(0)); exit(A(0)); }
u32 cxx_throw(Cpu *c);
F(errno_) { static u32 p; return p ? p : (p = cell(0)); }
F(controlfp) { u32 v = A(0), m = A(1); (void)v; (void)m; return 0x9001f; } F(controlfp_s) { if (A(0)) W32(c, A(0), 0x9001f); return 0; }

// ---- memory
F(c_malloc) { return guest_alloc(A(0), 0); } F(c_free) { guest_free(A(0)); return 0; }
F(c_calloc) { u64 n = (u64)A(0) * A(1); u32 p = n >> 31 ? 0 : guest_alloc((u32)n, 0); if (p) memset(PTR(p), 0, n); return p; }
static u32 regrow(u32 p, u32 n, u32 al) { if (!p) return guest_alloc(n, al); if (!n) { guest_free(p); return 0; } u32 q = guest_alloc(n, al), o = guest_size(p); if (q) { memcpy(PTR(q), PTR(p), o < n ? o : n); guest_free(p); } return q; }
F(c_realloc) { return regrow(A(0), A(1), 0); } F(al_malloc) { return guest_alloc(A(0), A(1)); } F(al_realloc) { return regrow(A(0), A(1), A(2)); }
F(c_memset) { memset(PTR(A(0)), A(1), A(2)); return A(0); } F(c_memcpy) { memmove(PTR(A(0)), PTR(A(1)), A(2)); return A(0); }
F(memmove_s_) { if (A(3) > A(1)) return 34; memmove(PTR(A(0)), PTR(A(2)), A(3)); return 0; }
F(c_memchr) { char *p = memchr(PTR(A(0)), A(1), A(2)); return p ? (u32)((u8 *)p - G) : 0; }

// ---- strings
#define BACK(e) { char *p = (e); return p ? (u32)((u8 *)p - G) : 0; }
F(c_strchr) BACK(strchr(STR(A(0)), A(1))) F(c_strrchr) BACK(strrchr(STR(A(0)), A(1))) F(c_strstr) BACK(strstr(STR(A(0)), STR(A(1)))) F(c_strpbrk) BACK(strpbrk(STR(A(0)), STR(A(1))))
F(c_strncmp) { return strncmp(STR(A(0)), STR(A(1)), A(2)); } F(c_stricmp) { return strcasecmp(STR(A(0)), STR(A(1))); } F(c_strnicmp) { return strncasecmp(STR(A(0)), STR(A(1)), A(2)); }
F(c_strcoll) { return strcmp(STR(A(0)), STR(A(1))); } F(c_strspn) { return strspn(STR(A(0)), STR(A(1))); } F(c_strcspn) { return strcspn(STR(A(0)), STR(A(1))); }
F(c_strncpy) { strncpy(STR(A(0)), STR(A(1)), A(2)); return A(0); } F(c_strncat) { strncat(STR(A(0)), STR(A(1)), A(2)); return A(0); }
F(c_strlwr) { for (char *p = STR(A(0)); *p; p++) *p = tolower((u8)*p); return A(0); }
F(c_strcpy_s) { u32 n = strlen(STR(A(2))); if (n >= A(1)) return 34; memmove(PTR(A(0)), PTR(A(2)), n + 1); return 0; }
F(c_strcat_s) { u32 o = strlen(STR(A(0))), n = strlen(STR(A(2))); if (o + n >= A(1)) return 34; memcpy(PTR(A(0) + o), PTR(A(2)), n + 1); return 0; }
F(c_strncpy_s) { u32 n = strnlen(STR(A(2)), A(3)); if (n >= A(1)) { if (A(3) != ~0u) return 34; n = A(1) - 1; } memcpy(PTR(A(0)), PTR(A(2)), n); G[A(0) + n] = 0; return 0; }
F(c_atoi) { return atoi(STR(A(0))); } F(c_atof) { return fret(c, atof(STR(A(0)))); }
F(c_strtol) { char *e; s32 v = (s32)strtol(STR(A(0)), &e, A(2)); if (A(1)) W32(c, A(1), (u32)((u8 *)e - G)); return v; }
F(c_strtoul) { char *e; u32 v = (u32)strtoul(STR(A(0)), &e, A(2)); if (A(1)) W32(c, A(1), (u32)((u8 *)e - G)); return v; }
F(c_strtod) { char *e; double v = strtod(STR(A(0)), &e); if (A(1)) W32(c, A(1), (u32)((u8 *)e - G)); return fret(c, v); }
F(c_tolower) { return A(0) < 128 ? tolower(A(0)) : A(0); } F(c_toupper) { return A(0) < 128 ? toupper(A(0)) : A(0); }
#define CT(n) F(c_##n) { return A(0) < 128 && n(A(0)); }
CT(isalpha) CT(isdigit) CT(isalnum) CT(isspace) CT(isupper) CT(islower) CT(ispunct) CT(isprint) CT(iscntrl) CT(isxdigit)
F(c_wcschr) { for (u32 p = A(0);; p += 2) { u16 v = R16(c, p); if (v == (u16)A(1)) return p; if (!v) return 0; } }
F(c_wcsrchr) { u32 r = 0; for (u32 p = A(0);; p += 2) { u16 v = R16(c, p); if (v == (u16)A(1)) r = p; if (!v) return r; } }

// ---- formatted output: guest varargs are 32-bit slots, so each conversion is formatted separately
int utf8_put(char *o, u32 v);
int guest_format(Cpu *c, char *out, u32 cap, u32 fmt, u32 ap) {
  u32 n = 0; char tmp[2048];
#define PUT(s, len) { const char *q_ = (s); for (int k_ = 0, l_ = (len); k_ < l_; k_++) { if (n < cap) out[n] = q_[k_]; n++; } }
  for (const char *f = STR(fmt); *f; f++) {
    if (*f != '%') { PUT(f, 1); continue; }
    char spec[64]; int s = 0, wide = 0, big = 0; spec[s++] = '%'; f++;
    while (*f && strchr("-+ #0123456789.*", *f) && s < 40) { if (*f == '*') { s += snprintf(spec + s, 12, "%d", (s32)R32(c, ap)); ap += 4; } else spec[s++] = *f; f++; }
    for (;;) { if (!strncmp(f, "I64", 3)) { big = 1; f += 3; } else if (!strncmp(f, "I32", 3)) f += 3; else if (*f == 'l') { if (f[1] == 'l') { big = 1; f++; } else wide = 1; f++; } else if (*f == 'h' || *f == 'w') { wide = *f == 'w'; f++; } else if (*f == 'L') f++; else break; }
    int len = 0;
    switch (*f) {
      case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c': if (*f != 'c') { spec[s++] = 'l'; spec[s++] = 'l'; } spec[s++] = *f; spec[s] = 0;
        if (*f == 'c') len = snprintf(tmp, sizeof tmp, spec, R32(c, ap)); else { long long v = big ? (long long)R64(c, ap) : *f == 'd' || *f == 'i' ? (long long)(s32)R32(c, ap) : (long long)R32(c, ap); len = snprintf(tmp, sizeof tmp, spec, v); }
        ap += big ? 8 : 4; break;
      case 'p': len = snprintf(tmp, sizeof tmp, "%08X", R32(c, ap)); ap += 4; break;
      case 'e': case 'E': case 'f': case 'g': case 'G': spec[s++] = *f; spec[s] = 0; len = snprintf(tmp, sizeof tmp, spec, RF64(c, ap)); ap += 8; break;
      case 's': case 'S': { u32 p = R32(c, ap); ap += 4; char w[1024]; const char *str = p ? STR(p) : "(null)"; if (p && (wide || *f == 'S')) { int k = 0; for (u16 v; k < 1020 && (v = R16(c, p)); p += 2) k += utf8_put(w + k, v); w[k] = 0; str = w; }
        if (s == 1) { PUT(str, (int)strlen(str)); continue; } spec[s++] = 's'; spec[s] = 0; len = snprintf(tmp, sizeof tmp, spec, str); break; }
      case '%': tmp[0] = '%'; len = 1; break;
      default: die(c, "printf conversion '%c' not supported in \"%s\"", *f, STR(fmt));
    }
    PUT(tmp, len < (int)sizeof tmp ? len : (int)sizeof tmp - 1);
  }
  if (n < cap) out[n] = 0;
  return n;
}
F(c_sprintf) { return guest_format(c, STR(A(0)), 1 << 20, A(1), c->r[4] + 12); } F(c_vsprintf) { return guest_format(c, STR(A(0)), 1 << 20, A(1), A(2)); }
F(c_snprintf) { u32 n = guest_format(c, STR(A(0)), A(1), A(2), c->r[4] + 16); return n > A(1) ? ~0u : n; } F(c_vsnprintf) { u32 n = guest_format(c, STR(A(0)), A(1), A(2), A(3)); return n > A(1) ? ~0u : n; }
F(c_vsprintf_s) { return guest_format(c, STR(A(0)), A(1), A(2), A(3)); }
F(c_printf) { static char b[65536]; int n = guest_format(c, b, sizeof b - 1, A(0), c->r[4] + 8); fwrite(b, 1, n < 65535 ? n : 65535, stderr); return n; }

// ---- math and time
F(c_floor) { return fret(c, floor(D(0))); } F(c_ceil) { return fret(c, ceil(D(0))); } F(c_ldexp) { return fret(c, ldexp(D(0), (s32)A(2))); }
F(c_isnan) { return isnan(D(0)); } F(c_finite) { return isfinite(D(0)); }
F(cipow) { double y = fpop(c), x = fpop(c); return fret(c, pow(x, y)); } F(cifmod) { double y = fpop(c), x = fpop(c); return fret(c, fmod(x, y)); } F(ciasin) { return fret(c, asin(fpop(c))); } F(ciacos) { return fret(c, acos(fpop(c))); }
static u32 rs = 1; F(c_srand) { rs = A(0); return 0; } F(c_rand) { rs = rs * 214013 + 2531011; return rs >> 16 & 0x7fff; }
F(c_time64) { u64 t = time(0); if (A(0)) W64(c, A(0), t); c->r[2] = (u32)(t >> 32); return (u32)t; } F(c_clock) { return (u32)(now_ns() / 1000000); }
F(c_qsort) { u32 b = A(0), n = A(1), w = A(2), f = A(3); u8 *t = malloc(w);     // insertion sort keeps guest pointers valid during callbacks
  for (u32 i = 1; i < n; i++) for (u32 j = i; j && (s32)call_guest(c, f, 2, (u32[]){b + (j - 1) * w, b + j * w}) > 0; j--) { memcpy(t, PTR(b + j * w), w); memcpy(PTR(b + j * w), PTR(b + (j - 1) * w), w); memcpy(PTR(b + (j - 1) * w), t, w); } free(t); return 0; }
F(c_getenv) { return 0; } F(iob) { static u32 p; if (!p) { p = guest_alloc(96, 0); memset(PTR(p), 0, 96); } return p; }

// ---- std::string (Visual C++ 2005 layout: +4 buffer or pointer, +20 size, +24 capacity)
static u32 sdata(Cpu *c, u32 s) { return R32(c, s + 24) >= 16 ? R32(c, s + 4) : s + 4; }
static void sinit(Cpu *c, u32 s) { W32(c, s + 20, 0); W32(c, s + 24, 15); W8(c, s + 4, 0); }
static void sreserve(Cpu *c, u32 s, u32 n) { if (n <= R32(c, s + 24)) return; u32 cap = n | 15, p = guest_alloc(cap + 1, 0), o = sdata(c, s); memcpy(PTR(p), PTR(o), R32(c, s + 20) + 1); if (R32(c, s + 24) >= 16) guest_free(o); W32(c, s + 4, p); W32(c, s + 24, cap); }
static void sappend(Cpu *c, u32 s, const char *d, u32 n) { char *t = malloc(n + 1); memcpy(t, d, n); u32 z = R32(c, s + 20); sreserve(c, s, z + n); u32 p = sdata(c, s); memcpy(PTR(p + z), t, n); G[p + z + n] = 0; W32(c, s + 20, z + n); free(t); }
static void sassign(Cpu *c, u32 s, const char *d, u32 n) { char *t = malloc(n + 1); memcpy(t, d, n); W32(c, s + 20, 0); sappend(c, s, t, n); free(t); }
#define SV(s) STR(sdata(c, s)), R32(c, (s) + 20)
#define CS(p) STR(p), (u32)strlen(STR(p))
F(s_ctor) { sinit(c, c->r[1]); return c->r[1]; } F(s_ctor_c) { sinit(c, c->r[1]); sappend(c, c->r[1], CS(A(0))); return c->r[1]; } F(s_ctor_s) { sinit(c, c->r[1]); sappend(c, c->r[1], SV(A(0))); return c->r[1]; }
F(s_dtor) { u32 s = c->r[1]; if (R32(c, s + 24) >= 16) guest_free(R32(c, s + 4)); sinit(c, s); return 0; }
F(s_set_c) { sassign(c, c->r[1], CS(A(0))); return c->r[1]; } F(s_set_s) { if (A(0) != c->r[1]) sassign(c, c->r[1], SV(A(0))); return c->r[1]; } F(s_add_c) { sappend(c, c->r[1], CS(A(0))); return c->r[1]; } F(s_reserve) { sreserve(c, c->r[1], A(0)); return 0; }
F(s_substr) { u32 s = c->r[1], z = R32(c, s + 20), o = A(1), n = A(2); if (o > z) die(c, "string position out of range"); if (n > z - o) n = z - o; sinit(c, A(0)); sappend(c, A(0), STR(sdata(c, s) + o), n); return A(0); }
F(s_ss) { sinit(c, A(0)); sappend(c, A(0), SV(A(1))); sappend(c, A(0), SV(A(2))); return A(0); } F(s_sc) { sinit(c, A(0)); sappend(c, A(0), SV(A(1))); sappend(c, A(0), CS(A(2))); return A(0); } F(s_cs) { sinit(c, A(0)); sappend(c, A(0), CS(A(1))); sappend(c, A(0), SV(A(2))); return A(0); }
#define BS "?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@"
#define PLUS "??$?HDU?$char_traits@D@std@@V?$allocator@D@1@@std@@YA?AV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@0@"

// std::exception: vtable, message pointer, ownership flag
static u32 ex_vt(void) { static u32 v; if (!v) { v = guest_alloc(16, 0); *(u32 *)PTR(v) = host_import("ex_dtor"); *(u32 *)PTR(v + 4) = host_import("?what@exception@std@@UBEPBDXZ"); } return v; }
F(ex_ctor) { u32 t = c->r[1]; W32(c, t, ex_vt()); W32(c, t + 4, 0); W32(c, t + 8, 0); return t; }
F(ex_ctor_s) { u32 t = c->r[1]; W32(c, t, ex_vt()); W32(c, t + 4, guest_str(STR(R32(c, A(0))))); W32(c, t + 8, 1); return t; }
F(ex_copy) { u32 t = c->r[1], m = R32(c, A(0) + 4); W32(c, t, ex_vt()); W32(c, t + 4, m ? guest_str(STR(m)) : 0); W32(c, t + 8, m != 0); return t; }
F(ex_what) { u32 m = R32(c, c->r[1] + 4); static u32 d; return m ? m : d ? d : (d = guest_str("Unknown exception")); }
F(ex_dtor) { u32 t = c->r[1]; if (R32(c, t + 8)) guest_free(R32(c, t + 4)); W32(c, t + 4, 0); W32(c, t + 8, 0); return t; }
F(ex_del) { u32 t = ex_dtor(c); if (A(0) & 1) guest_free(t); return t; }
F(frexp_) { int e; double v = frexp(D(0), &e); W32(c, A(2), e); return fret(c, v); }

F(longjmp_) { SjFrame *s; memcpy(&s, PTR(A(0)), sizeof s); s->value = A(1) ? A(1) : 1; _longjmp(s->jb, 1); }

const Host crt_imports[] = {
  {"longjmp", 0, longjmp_},
  {"??0exception@std@@QAE@XZ", 0, ex_ctor}, {"??0exception@std@@QAE@ABQBD@Z", 4, ex_ctor_s}, {"??0exception@std@@QAE@ABV01@@Z", 4, ex_copy}, {"?what@exception@std@@UBEPBDXZ", 0, ex_what}, {"??1exception@std@@UAE@XZ", 0, ex_dtor}, {"ex_dtor", 4, ex_del}, {"frexp", 0, frexp_},
  {"??0" BS "QAE@XZ", 0, s_ctor}, {"??0" BS "QAE@PBD@Z", 4, s_ctor_c}, {"??0" BS "QAE@ABV01@@Z", 4, s_ctor_s}, {"??1" BS "QAE@XZ", 0, s_dtor}, {"??4" BS "QAEAAV01@PBD@Z", 4, s_set_c}, {"??4" BS "QAEAAV01@ABV01@@Z", 4, s_set_s},
  {"??Y" BS "QAEAAV01@PBD@Z", 4, s_add_c}, {"?reserve@" BS "QAEXI@Z", 4, s_reserve}, {"?substr@" BS "QBE?AV12@II@Z", 12, s_substr}, {PLUS "ABV10@0@Z", 0, s_ss}, {PLUS "ABV10@PBD@Z", 0, s_sc}, {PLUS "PBDABV10@@Z", 0, s_cs},
  {"_acmdln", -1, v_acmdln}, {"_adjust_fdiv", -1, v_zero}, {"__set_app_type", 0, zero}, {"__p__fmode", 0, p_fmode}, {"__p__commode", 0, p_commode}, {"__setusermatherr", 0, zero}, {"_configthreadlocale", 0, zero}, {"_initterm", 0, initterm}, {"_initterm_e", 0, initterm_e},
  {"__getmainargs", 0, getmainargs}, {"_amsg_exit", 0, amsg}, {"exit", 0, c_exit}, {"_exit", 0, c_exit}, {"_cexit", 0, zero}, {"_encode_pointer", 0, ident}, {"_decode_pointer", 0, ident}, {"_onexit", 0, ident}, {"__dllonexit", 0, ident}, {"_lock", 0, zero}, {"_unlock", 0, zero}, {"_ismbblead", 0, zero},
  {"_CxxThrowException", 8, cxx_throw}, {"_errno", 0, errno_}, {"_controlfp", 0, controlfp}, {"_control87", 0, controlfp}, {"_controlfp_s", 0, controlfp_s}, {"_set_SSE2_enable", 0, ident}, {"_fpreset", 0, zero}, {"_statusfp", 0, zero}, {"setlocale", 0, zero},
  {"malloc", 0, c_malloc}, {"free", 0, c_free}, {"calloc", 0, c_calloc}, {"realloc", 0, c_realloc}, {"_aligned_malloc", 0, al_malloc}, {"_aligned_free", 0, c_free}, {"_aligned_realloc", 0, al_realloc}, {"memset", 0, c_memset}, {"memcpy", 0, c_memcpy}, {"memmove", 0, c_memcpy}, {"memmove_s", 0, memmove_s_}, {"memchr", 0, c_memchr},
  {"strchr", 0, c_strchr}, {"strrchr", 0, c_strrchr}, {"strstr", 0, c_strstr}, {"strpbrk", 0, c_strpbrk}, {"strncmp", 0, c_strncmp}, {"_stricmp", 0, c_stricmp}, {"_strnicmp", 0, c_strnicmp}, {"strcoll", 0, c_strcoll}, {"strspn", 0, c_strspn}, {"strcspn", 0, c_strcspn}, {"strncpy", 0, c_strncpy}, {"strncat", 0, c_strncat}, {"_strlwr", 0, c_strlwr},
  {"strcpy_s", 0, c_strcpy_s}, {"strcat_s", 0, c_strcat_s}, {"strncpy_s", 0, c_strncpy_s}, {"atoi", 0, c_atoi}, {"atol", 0, c_atoi}, {"atof", 0, c_atof}, {"strtol", 0, c_strtol}, {"strtoul", 0, c_strtoul}, {"strtod", 0, c_strtod}, {"tolower", 0, c_tolower}, {"toupper", 0, c_toupper},
  {"isalpha", 0, c_isalpha}, {"isdigit", 0, c_isdigit}, {"isalnum", 0, c_isalnum}, {"isspace", 0, c_isspace}, {"isupper", 0, c_isupper}, {"islower", 0, c_islower}, {"ispunct", 0, c_ispunct}, {"isprint", 0, c_isprint}, {"iscntrl", 0, c_iscntrl}, {"isxdigit", 0, c_isxdigit}, {"wcschr", 0, c_wcschr}, {"wcsrchr", 0, c_wcsrchr},
  {"sprintf", 0, c_sprintf}, {"vsprintf", 0, c_vsprintf}, {"_snprintf", 0, c_snprintf}, {"_vsnprintf", 0, c_vsnprintf}, {"vsprintf_s", 0, c_vsprintf_s}, {"printf", 0, c_printf}, {"floor", 0, c_floor}, {"ceil", 0, c_ceil}, {"ldexp", 0, c_ldexp}, {"_isnan", 0, c_isnan}, {"_finite", 0, c_finite}, {"_CIpow", 0, cipow}, {"_CIfmod", 0, cifmod}, {"_CIasin", 0, ciasin}, {"_CIacos", 0, ciacos},
  {"srand", 0, c_srand}, {"rand", 0, c_rand}, {"_time64", 0, c_time64}, {"clock", 0, c_clock}, {"qsort", 0, c_qsort}, {"getenv", 0, c_getenv}, {"__iob_func", 0, iob}, {0}};
