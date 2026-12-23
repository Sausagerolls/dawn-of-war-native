// Windows and C runtime functions that Command & Conquer 3 imports and Red Alert 3 does not.
#include "host.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <wctype.h>
#define F(n) static u32 n(Cpu *c)
int host_path(const char *g, char *out, size_t cap); const char *narrow(Cpu *c, u32 p); void set_error(u32 e);
F(zero) { return 0; } F(one) { return 1; } F(all_ones) { return ~0u; } F(refuse) { set_error(5); return 0; } F(no_file) { set_error(2); return 0; }
static u32 wlen(Cpu *c, u32 p) { u32 n = 0; while (R16(c, p + 2 * n)) n++; return n; }
// ---- processes: the game cannot start other programs
F(no_process) { fprintf(stderr, "refused to start a program: %s\n", A(1) ? (R32(c, c->r[4]) && G[A(1)] && G[A(1) + 1] ? STR(A(1)) : narrow(c, A(1))) : "(unnamed)"); set_error(2); return 0; }
F(read_process) { u32 a = A(1); if (a < 0x10000 || a > 0x7e000000 - A(3)) { set_error(299); return 0; } memcpy(PTR(A(2)), PTR(a), A(3)); if (A(4)) W32(c, A(4), A(3)); return 1; }
F(exit_code) { W32(c, A(1), 259); return 1; } F(no_list) { if (A(2)) W32(c, A(2), 0); return 1; } F(heap_create) { return 1; } F(module_ex) { if (A(2)) W32(c, A(2), A(1) ? 0 : 0x400000); return A(1) == 0; } F(thread_locale) { return 0x409; }
F(environment) { static u32 p; if (!p) { p = guest_alloc(4, 0); W32(c, p, 0); } return p; }
F(mkdir_a) { char p[2048]; if (host_path(STR(A(0)), p, sizeof p)) return refuse(c); if (!mkdir(p, 0755)) return 1; struct stat s; set_error(stat(p, &s) ? 3 : 183); return 0; }
F(temp_name) { static u32 n; u32 v = A(2) ? A(2) : ++n; snprintf(STR(A(3)), 260, "%s\\%.3s%04X.tmp", STR(A(0)), STR(A(1)), v & 0xffff); return v; }
F(unhandled) { die(c, "unhandled exception"); }
// ---- dates and times as text
static struct tm when(Cpu *c, u32 p) { struct tm v = {0}; if (!p) { time_t t = time(0); localtime_r(&t, &v); return v; } v.tm_year = R16(c, p) - 1900; v.tm_mon = R16(c, p + 2) - 1; v.tm_wday = R16(c, p + 4); v.tm_mday = R16(c, p + 6); v.tm_hour = R16(c, p + 8); v.tm_min = R16(c, p + 10); v.tm_sec = R16(c, p + 12); return v; }
static u32 give(Cpu *c, const char *s, u32 out, u32 cap, int wide) { u32 n = strlen(s) + 1; if (!cap) return n; if (n > cap) { set_error(122); return 0; } for (u32 i = 0; i < n; i++) if (wide) W16(c, out + 2 * i, (u8)s[i]); else G[out + i] = s[i]; return n; }
static u32 date(Cpu *c, int wide) { struct tm t = when(c, A(2)); char b[64]; strftime(b, sizeof b, A(1) & 2 ? "%A, %B %d, %Y" : "%m/%d/%Y", &t); return give(c, b, A(4), A(5), wide); }
F(date_a) { return date(c, 0); } F(date_w) { return date(c, 1); }
F(time_w) { struct tm t = when(c, A(2)); char b[64]; strftime(b, sizeof b, A(1) & 2 ? "%I:%M %p" : "%I:%M:%S %p", &t); return give(c, *b == '0' ? b + 1 : b, A(4), A(5), 1); }
static u32 tm_out(Cpu *c, const struct tm *t) { static __thread u32 p; if (!p) p = guest_alloc(36, 0); int v[9] = {t->tm_sec, t->tm_min, t->tm_hour, t->tm_mday, t->tm_mon, t->tm_year, t->tm_wday, t->tm_yday, t->tm_isdst}; memcpy(PTR(p), v, 36); return p; }
F(time32) { u32 t = (u32)time(0); if (A(0)) W32(c, A(0), t); return t; } F(local32) { time_t t = (s32)R32(c, A(0)); struct tm r; localtime_r(&t, &r); return tm_out(c, &r); } F(gm32) { time_t t = (s32)R32(c, A(0)); struct tm r; gmtime_r(&t, &r); return tm_out(c, &r); }
F(mk32) { int v[9]; memcpy(v, PTR(A(0)), 36); struct tm t = {.tm_sec = v[0], .tm_min = v[1], .tm_hour = v[2], .tm_mday = v[3], .tm_mon = v[4], .tm_year = v[5], .tm_isdst = v[8]}; return (u32)mktime(&t); } F(diff32) { fpush(c, (double)(s32)A(0) - (s32)A(1)); return c->r[0]; }
// ---- wide and multibyte strings
static int wcmp(Cpu *c, u32 a, u32 b) { for (;; a += 2, b += 2) { int x = towlower(R16(c, a)), y = towlower(R16(c, b)); if (x != y || !x) return x - y; } }
F(wcsicmp_) { return wcmp(c, A(0), A(1)); } F(towupper_) { return towupper((u16)A(0)); } F(iswgraph_) { return iswgraph((u16)A(0)) != 0; } F(iswascii_) { return (u16)A(0) < 128; }
F(wcsdup_) { if (!A(0)) return 0; u32 n = 2 * wlen(c, A(0)) + 2, p = guest_alloc(n, 0); memcpy(PTR(p), PTR(A(0)), n); return p; }
F(wcsncpy_s_) { u32 n = 0; while (n < A(3) && R16(c, A(2) + 2 * n)) n++; if (n >= A(1)) { if (A(3) != ~0u) { if (A(1)) W16(c, A(0), 0); return 34; } n = A(1) - 1; } memmove(PTR(A(0)), PTR(A(2)), 2 * n); W16(c, A(0) + 2 * n, 0); return 0; }
F(wcstok_) { static __thread u32 k; u32 p = A(0) ? A(0) : k; if (!p) return 0; u32 d = A(1);
#define IS(v) ({ u32 q_ = d; while (R16(c, q_) && R16(c, q_) != (v)) q_ += 2; R16(c, q_) != 0; })
  while (R16(c, p) && IS(R16(c, p))) p += 2; if (!R16(c, p)) { k = 0; return 0; } u32 e = p; while (R16(c, e) && !IS(R16(c, e))) e += 2; if (R16(c, e)) { W16(c, e, 0); k = e + 2; } else k = e; return p; }
F(wtof_) { fpush(c, atof(narrow(c, A(0)))); return c->r[0]; } F(strupr_) { for (char *p = STR(A(0)); *p; p++) *p = toupper((u8)*p); return A(0); }
F(memicmp_) { for (u32 i = 0; i < A(2); i++) { int d = tolower(G[A(0) + i]) - tolower(G[A(1) + i]); if (d) return d; } return 0; } F(mbslen_) { return strlen(STR(A(0))); } F(mbscmp_) { return strcmp(STR(A(0)), STR(A(1))); } F(mbsicmp_) { return strcasecmp(STR(A(0)), STR(A(1))); }
F(split_w) { char s[1024]; snprintf(s, sizeof s, "%s", narrow(c, A(0))); char *p = s, *dir, *dot; if (A(1)) W16(c, A(1), 0); if (s[0] && s[1] == ':') { if (A(1)) { W16(c, A(1), s[0]); W16(c, A(1) + 2, ':'); W16(c, A(1) + 4, 0); } p += 2; }
  dir = strrchr(p, '\\'); char *sl = strrchr(p, '/'); if (sl > dir) dir = sl; char *name = dir ? dir + 1 : p; dot = strrchr(name, '.'); if (!dot) dot = name + strlen(name);
#define PART(k, a, b) if (A(k)) { u32 n_ = (u32)((b) - (a)); for (u32 i = 0; i < n_; i++) W16(c, A(k) + 2 * i, (u8)(a)[i]); W16(c, A(k) + 2 * n_, 0); }
  PART(2, p, name) PART(3, name, dot) PART(4, dot, dot + strlen(dot)) return 0; }
u32 wide_format(Cpu *c, u32 out, u32 cap, u32 fmt, u32 ap);
F(swprintf_s_) { return wide_format(c, A(0), A(1), A(2), c->r[4] + 16); } F(wsprintf_w) { return wide_format(c, A(0), 1024, A(1), c->r[4] + 12); }
F(file_name_w) { u32 r = A(0); for (u32 p = r; R16(c, p); p += 2) if ((R16(c, p) == '\\' || R16(c, p) == '/') && R16(c, p + 2)) r = p + 2; return r; }
F(log10_) { ST(0) = log10(ST(0)); return c->r[0]; }
// ---- files: struct _stat64i32 has a 32-bit size and 64-bit times
static u32 stat_out(Cpu *c, const char *g, u32 p) { char h[2048]; struct stat s; host_path(g, h, sizeof h); if (stat(h, &s)) return ~0u; memset(PTR(p), 0, 48); W16(c, p + 6, (S_ISDIR(s.st_mode) ? 0x4000 : 0x8000) | 0x1b6); W16(c, p + 8, 1); W32(c, p + 20, (u32)s.st_size); W64(c, p + 24, s.st_atime); W64(c, p + 32, s.st_mtime); W64(c, p + 40, s.st_ctime); return 0; }
F(stat_a) { return stat_out(c, STR(A(0)), A(1)); } F(stat_w) { return stat_out(c, narrow(c, A(0)), A(1)); }
F(fputc_) { fputc(A(0), stderr); return A(0); } F(puts_) { fprintf(stderr, "%s\n", STR(A(0))); return 0; } F(terminate_) { die(c, "terminate()"); } F(frame_handler) { return 1; }
F(end_thread) { die(c, "_endthreadex is not supported"); }
// ---- strings owned by OLE
F(sys_alloc) { if (!A(0)) return 0; u32 n = 2 * wlen(c, A(0)), p = guest_alloc(n + 6, 0); W32(c, p, n); memcpy(PTR(p + 4), PTR(A(0)), n + 2); return p + 4; } F(sys_free) { if (A(0)) guest_free(A(0) - 4); return 0; }
u32 dinput_create(Cpu *c);
F(no_class) { return 0x80040154; }
F(guid_text) { u32 g = A(0); char b[40]; snprintf(b, sizeof b, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", R32(c, g), R16(c, g + 4), R16(c, g + 6), G[g + 8], G[g + 9], G[g + 10], G[g + 11], G[g + 12], G[g + 13], G[g + 14], G[g + 15]); return give(c, b, A(1), A(2), 1); }
extern int pointer_at[2]; F(cursor_pos) { W32(c, A(0), pointer_at[0]); W32(c, A(0) + 4, pointer_at[1]); return 1; } F(cursor) { return 0x10020; }
static u32 no_cursor(Cpu *c) { return 0; }
const Host more_imports[] = {
  {"CreateProcessA", 40, no_process}, {"CreateProcessW", 40, no_process}, {"OpenProcess", 12, refuse}, {"ReadProcessMemory", 20, read_process}, {"GetExitCodeProcess", 8, exit_code}, {"EnumProcesses", 12, no_list}, {"EnumProcessModules", 16, refuse}, {"GetModuleBaseNameA", 16, zero}, {"HeapCreate", 12, heap_create}, {"GetModuleHandleExA", 12, module_ex}, {"GetThreadLocale", 0, thread_locale}, {"GetEnvironmentStrings", 0, environment},
  {"CreateDirectoryA", 8, mkdir_a}, {"GetTempFileNameA", 16, temp_name}, {"UnhandledExceptionFilter", 4, unhandled}, {"SetNamedPipeHandleState", 16, refuse}, {"QueueUserAPC", 12, zero}, {"TerminateThread", 8, one},
  {"SetConsoleTitleA", 4, one}, {"GetConsoleTitleA", 8, zero}, {"SetConsoleCursorInfo", 8, one}, {"SetConsoleMode", 8, one}, {"SetConsoleWindowInfo", 12, one}, {"SetConsoleScreenBufferSize", 8, one}, {"GetNumberOfConsoleInputEvents", 8, zero}, {"ReadConsoleInputA", 16, zero}, {"GetConsoleScreenBufferInfo", 8, zero}, {"WriteConsoleOutputA", 20, one},
  {"GetTimeFormatW", 24, time_w}, {"GetDateFormatW", 24, date_w}, {"GetDateFormatA", 24, date_a}, {"_time32", 0, time32}, {"_localtime32", 0, local32}, {"_gmtime32", 0, gm32}, {"_mktime32", 0, mk32}, {"_difftime32", 0, diff32},
  {"_wcsicmp", 0, wcsicmp_}, {"towupper", 0, towupper_}, {"iswgraph", 0, iswgraph_}, {"iswascii", 0, iswascii_}, {"_wcsdup", 0, wcsdup_}, {"wcsncpy_s", 0, wcsncpy_s_}, {"wcstok", 0, wcstok_}, {"_wtof", 0, wtof_}, {"_strupr", 0, strupr_}, {"_memicmp", 0, memicmp_}, {"_mbslen", 0, mbslen_}, {"_mbscmp", 0, mbscmp_}, {"_mbsicmp", 0, mbsicmp_}, {"_wsplitpath", 0, split_w}, {"swprintf_s", 0, swprintf_s_}, {"wsprintfW", 0, wsprintf_w}, {"PathFindFileNameW", 4, file_name_w}, {"_CIlog10", 0, log10_},
  {"_stat64i32", 0, stat_a}, {"_wstat64i32", 0, stat_w}, {"_fstat64i32", 0, all_ones}, {"_fileno", 0, all_ones}, {"?_open@@YAHPBDHH@Z", 0, all_ones}, {"_close", 0, all_ones}, {"freopen", 0, zero}, {"tmpnam", 0, zero}, {"system", 0, all_ones}, {"fputc", 0, fputc_}, {"puts", 0, puts_}, {"?terminate@@YAXXZ", 0, terminate_}, {"_endthreadex", 0, end_thread}, {"_crt_debugger_hook", 0, zero}, {"?_type_info_dtor_internal_method@type_info@@QAEXXZ", 0, zero}, {"_XcptFilter", 0, frame_handler}, {"_except_handler3", 0, frame_handler}, {"_except_handler4_common", 0, frame_handler},
  {"oleaut32.dll!#2", 4, sys_alloc}, {"oleaut32.dll!#6", 4, sys_free}, {"CoGetObject", 16, no_class}, {"OleRun", 4, no_class}, {"StringFromGUID2", 12, guid_text}, {"DirectInput8Create", 20, dinput_create}, {"InternetCrackUrlA", 16, zero}, {"ws2_32.dll!#13", 8, all_ones}, {"ws2_32.dll!#7", 20, all_ones},
  {"GetCursor", 0, no_cursor}, {"GetCursorPos", 4, cursor_pos}, {"SetCursorPos", 8, one}, {"LoadCursorA", 8, cursor}, {"EnableMenuItem", 12, zero}, {"SendDlgItemMessageA", 20, zero}, {"GetDlgItem", 8, zero}, {"EndDialog", 8, one}, {"DialogBoxIndirectParamA", 20, all_ones}, {0}};
