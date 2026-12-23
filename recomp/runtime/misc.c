// Wide strings, dates and small Windows queries.
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wctype.h>
#define F(n) static u32 n(Cpu *c)
int guest_format(Cpu *c, char *out, u32 cap, u32 fmt, u32 ap); const char *narrow(Cpu *c, u32 p); void set_error(u32 e);
F(zero) { return 0; } F(one) { return 1; } F(ident) { return A(0); }
static u32 wlen(Cpu *c, u32 p) { u32 n = 0; while (R16(c, p + 2 * n)) n++; return n; }
// Wide formatting goes through the narrow formatter. %s means a wide string there, %S a narrow one.
int utf8_put(char *o, u32 v); u32 utf8_get(const char **s);
u32 wide_format(Cpu *c, u32 out, u32 cap, u32 fmt, u32 ap) {
  char f[2048], b[8192]; int n = 0; for (u32 p = fmt; R16(c, p) && n < 2044; p += 2) { u16 v = R16(c, p); n += utf8_put(f + n, v); } f[n] = 0;
  for (char *q = f; (q = strchr(q, '%'));) { q++; int h = 0; while (*q && strchr("-+ #0123456789.*lhwI", *q)) { h |= *q == 'h'; q++; } if (!*q) break; if (*q == 's' && !h) *q = 'S'; else if (*q == 'S') *q = 's'; q++; }
  u32 g = guest_str(f); u32 len = guest_format(c, b, sizeof b, g, ap); guest_free(g); if (len >= sizeof b) len = sizeof b - 1;
  b[len] = 0; const char *q = b; u32 n16 = 0; while (*q) { u32 v = utf8_get(&q); if (n16 < cap) W16(c, out + 2 * n16, v); n16++; } len = n16; if (len < cap) W16(c, out + 2 * len, 0); return len > cap ? ~0u : len;
}
F(snw) { return wide_format(c, A(0), A(1), A(2), c->r[4] + 16); } F(vsnw) { return wide_format(c, A(0), A(1), A(2), A(3)); }
F(wcsncpy_) { u32 i = 0; for (; i < A(2); i++) { u16 v = R16(c, A(1) + 2 * i); W16(c, A(0) + 2 * i, v); if (!v) break; } for (; i < A(2); i++) W16(c, A(0) + 2 * i, 0); return A(0); }
F(wcsstr_) { u32 n = wlen(c, A(1)); for (u32 p = A(0);; p += 2) { u32 i = 0; while (i < n && R16(c, p + 2 * i) == R16(c, A(1) + 2 * i)) i++; if (i == n) return p; if (!R16(c, p)) return 0; } }
F(lstrcpyw) { u32 i = 0; do W16(c, A(0) + 2 * i, R16(c, A(1) + 2 * i)); while (R16(c, A(1) + 2 * i++)); return A(0); }
F(towlower_) { return towlower((u16)A(0)); } F(iswspace_) { return iswspace((u16)A(0)) != 0; } F(iswalpha_) { return iswalpha((u16)A(0)) != 0; } F(iswalnum_) { return iswalnum((u16)A(0)) != 0; } F(wtoi) { return atoi(narrow(c, A(0))); }
F(mbstowcs_) { u32 i = 0; for (; !A(0) || i < A(2); i++) { u8 v = G[A(1) + i]; if (A(0)) W16(c, A(0) + 2 * i, v); if (!v) break; } return i; }
static u32 tok(Cpu *c, u32 s, const char *d, u32 *save) { u32 p = s ? s : *save; if (!p) return 0; p += strspn(STR(p), d); if (!G[p]) { *save = 0; return 0; } u32 e = p + strcspn(STR(p), d); if (G[e]) { G[e] = 0; *save = e + 1; } else *save = e; return p; }
F(strtok_) { static __thread u32 k; return tok(c, A(0), STR(A(1)), &k); } F(strtok_s_) { u32 k = R32(c, A(2)), r = tok(c, A(0), STR(A(1)), &k); W32(c, A(2), k); return r; }
static u32 num(Cpu *c, long long v, u32 out, int r, int is_signed) { char t[70]; int n = 0, neg = is_signed && r == 10 && v < 0; u64 u = neg ? (u64)-v : (u64)v; do { t[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[u % r]; u /= r; } while (u); if (neg) t[n++] = '-'; for (int i = 0; i < n; i++) G[out + i] = t[n - 1 - i]; G[out + n] = 0; return out; }
F(itoa_) { return num(c, A(2) == 10 ? (s32)A(0) : (long long)A(0), A(1), A(2), 1); } F(ultoa_) { return num(c, A(0), A(1), A(2), 0); } F(i64toa_) { return num(c, R64(c, c->r[4] + 4), A(2), A(3), 1); } F(ui64toa_) { return num(c, R64(c, c->r[4] + 4), A(2), A(3), 0); }
static u32 r64(Cpu *c, u64 v) { c->r[2] = (u32)(v >> 32); return (u32)v; } F(atoi64_) { return r64(c, strtoll(STR(A(0)), 0, 10)); }
// ---- dates: guest struct tm is nine 32-bit fields
static u32 tm_out(Cpu *c, const struct tm *t) { static __thread u32 p; if (!p) p = guest_alloc(36, 0); int v[9] = {t->tm_sec, t->tm_min, t->tm_hour, t->tm_mday, t->tm_mon, t->tm_year, t->tm_wday, t->tm_yday, t->tm_isdst}; memcpy(PTR(p), v, 36); return p; }
static struct tm tm_in(u32 p) { int v[9]; memcpy(v, PTR(p), 36); return (struct tm){.tm_sec = v[0], .tm_min = v[1], .tm_hour = v[2], .tm_mday = v[3], .tm_mon = v[4], .tm_year = v[5], .tm_wday = v[6], .tm_yday = v[7], .tm_isdst = v[8]}; }
F(localtime_) { time_t t = R64(c, A(0)); struct tm r; localtime_r(&t, &r); return tm_out(c, &r); } F(gmtime__) { time_t t = R64(c, A(0)); struct tm r; gmtime_r(&t, &r); return tm_out(c, &r); }
F(mktime_) { struct tm t = tm_in(A(0)); return r64(c, mktime(&t)); } F(mkgmtime_) { struct tm t = tm_in(A(0)); return r64(c, timegm(&t)); } F(strftime_) { struct tm t = tm_in(A(3)); return strftime(STR(A(0)), A(1), STR(A(2)), &t); } F(asctime_) { static u32 p; if (!p) p = guest_alloc(64, 0); struct tm t = tm_in(A(0)); asctime_r(&t, STR(p)); return p; }
F(difftime_) { fpush(c, (double)(s64)(R64(c, c->r[4] + 4) - R64(c, c->r[4] + 12))); return c->r[0]; }
F(local_time) { struct timespec n; clock_gettime(CLOCK_REALTIME, &n); struct tm t; localtime_r(&n.tv_sec, &t); u16 v[8] = {t.tm_year + 1900, t.tm_mon + 1, t.tm_wday, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, n.tv_nsec / 1000000}; memcpy(PTR(A(0)), v, 16); return 0; }
F(timezone_) { memset(PTR(A(0)), 0, 172); return 0; }
// ---- queries: names are fixed so nothing about the user's machine reaches the game
F(computer) { strcpy(STR(A(0)), "PLAYER"); W32(c, A(1), 6); return 1; } F(user) { strcpy(STR(A(0)), "Player"); W32(c, A(1), 7); return 1; }
F(getenv_) { set_error(203); return 0; } F(affinity) { W32(c, A(1), 1); W32(c, A(2), 1); return 1; }
F(memex) { u32 p = A(0); W32(c, p + 4, 30); for (int k = 1; k < 7; k++) W64(c, p + 8 * k, k < 5 ? 2ull << 30 : 0x7ffe0000); W64(c, p + 56, 0); return 1; }
F(metrics) { switch (A(0)) { case 0: return 1280; case 1: return 720; case 80: return 1; default: return 0; } }
F(wsprintf_) { return guest_format(c, STR(A(0)), 1024, A(1), c->r[4] + 12); } F(reg_msg) { static u32 n = 0xc000; return ++n; }
F(msgbox) { fprintf(stderr, "[game message] %s: %s\n", A(2) ? STR(A(2)) : "", A(1) ? STR(A(1)) : ""); return 1; } F(msgbox_w) { fprintf(stderr, "[game message] %s: %s\n", A(2) ? narrow(c, A(2)) : "", A(1) ? narrow(c, A(1)) : ""); return 1; }
F(locale) { u32 n = A(3); if (n < 2) return 2; strcpy(STR(A(2)), "0"); return 2; }
F(disk) { W32(c, A(1), 8); W32(c, A(2), 512); W32(c, A(3), 5 << 20); W32(c, A(4), 10 << 20); return 1; }
F(file_name) { char *s = STR(A(0)), *p = strrchr(s, '\\'); return p ? (u32)((u8 *)p + 1 - G) : A(0); } F(strip_ext) { char *s = STR(A(0)), *p = strrchr(s, '.'); if (p && !strchr(p, '\\')) *p = 0; return 0; }
// ---- network: offline only. Address helpers work; every socket call reports "network is down".
F(ws_start) { u32 p = A(1); memset(PTR(p), 0, 400); W16(c, p, A(0)); W16(c, p + 2, 0x202); return 0; } F(ws_err) { return 10050; } F(ws_fail) { return ~0u; }
F(swap4) { return __builtin_bswap32(A(0)); } F(swap2) { return __builtin_bswap16((u16)A(0)); }
F(inet_addr_) { unsigned a, b, d, e; return sscanf(STR(A(0)), "%u.%u.%u.%u", &a, &b, &d, &e) == 4 && (a | b | d | e) < 256 ? a | b << 8 | d << 16 | e << 24 : ~0u; }
F(inet_ntoa_) { static __thread u32 p; if (!p) p = guest_alloc(16, 0); u32 v = A(0); snprintf(STR(p), 16, "%u.%u.%u.%u", v & 255, v >> 8 & 255, v >> 16 & 255, v >> 24); return p; }
F(hostname) { if (A(1) < 7) return ~0u; strcpy(STR(A(0)), "player"); return 0; }
const Host misc_imports[] = {
  {"ws2_32.dll!#115", 8, ws_start}, {"ws2_32.dll!#116", 0, zero}, {"ws2_32.dll!#111", 0, ws_err}, {"ws2_32.dll!#8", 4, swap4}, {"ws2_32.dll!#14", 4, swap4}, {"ws2_32.dll!#9", 4, swap2}, {"ws2_32.dll!#15", 4, swap2}, {"ws2_32.dll!#11", 4, inet_addr_}, {"ws2_32.dll!#12", 4, inet_ntoa_}, {"ws2_32.dll!#57", 8, hostname},
  {"ws2_32.dll!#52", 4, zero}, {"ws2_32.dll!#23", 12, ws_fail}, {"ws2_32.dll!#3", 4, zero}, {"ws2_32.dll!#10", 12, ws_fail}, {"ws2_32.dll!#18", 20, ws_fail},
  {"_snwprintf", 0, snw}, {"_vsnwprintf", 0, vsnw}, {"wcsncpy", 0, wcsncpy_}, {"wcsstr", 0, wcsstr_}, {"lstrcpyW", 8, lstrcpyw}, {"towlower", 0, towlower_}, {"iswspace", 0, iswspace_}, {"iswalpha", 0, iswalpha_}, {"iswalnum", 0, iswalnum_}, {"_wtoi", 0, wtoi}, {"mbstowcs", 0, mbstowcs_}, {"strtok", 0, strtok_}, {"strtok_s", 0, strtok_s_},
  {"_itoa", 0, itoa_}, {"_ultoa", 0, ultoa_}, {"_i64toa", 0, i64toa_}, {"_ui64toa", 0, ui64toa_}, {"_atoi64", 0, atoi64_}, {"_localtime64", 0, localtime_}, {"_gmtime64", 0, gmtime__}, {"_mktime64", 0, mktime_}, {"_mkgmtime64", 0, mkgmtime_}, {"strftime", 0, strftime_}, {"asctime", 0, asctime_}, {"_difftime64", 0, difftime_},
  {"GetLocalTime", 4, local_time}, {"GetTimeZoneInformation", 4, timezone_}, {"GetComputerNameA", 8, computer}, {"GetUserNameA", 8, user}, {"GetEnvironmentVariableA", 12, getenv_}, {"SetEnvironmentVariableA", 8, one}, {"GetProcessAffinityMask", 12, affinity}, {"SetProcessAffinityMask", 8, one}, {"GlobalMemoryStatusEx", 4, memex}, {"GetDiskFreeSpaceA", 20, disk}, {"GetLocaleInfoA", 16, locale},
  {"IsBadReadPtr", 8, zero}, {"IsBadCodePtr", 4, zero}, {"SetConsoleCtrlHandler", 8, one}, {"GetStdHandle", 4, zero}, {"FreeConsole", 0, one}, {"GetSystemMetrics", 4, metrics}, {"wsprintfA", 0, wsprintf_}, {"RegisterWindowMessageA", 4, reg_msg}, {"MessageBoxA", 16, msgbox}, {"MessageBoxW", 16, msgbox_w}, {"FindWindowA", 8, zero}, {"FindWindowW", 8, zero},
  {"CoInitialize", 4, zero}, {"CoUninitialize", 0, zero}, {"CoTaskMemFree", 4, zero}, {"PathFindFileNameA", 4, file_name}, {"PathRemoveExtensionA", 4, strip_ext}, {0}};
