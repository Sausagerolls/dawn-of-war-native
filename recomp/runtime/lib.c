// Functions needed by the translated d3dx9 library, and optional system services the game can run without.
#include "host.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#define F(n) static u32 n(Cpu *c)
#define D(n) RF64(c, c->r[4] + 4 + 4 * (n))
F(zero) { return 0; } F(one) { return 1; } F(all_ones) { return ~0u; }
F(version) { return 0x0a280105; } F(ansi) { return 1252; }
F(feature) { u32 f = A(0); return f == 3 || f == 6 || f == 8 || f == 10; } // MMX, SSE, cycle counter, SSE2
static u32 order(int d) { return d < 0 ? 1 : d > 0 ? 3 : 2; }
F(compare) { const char *a = STR(A(2)), *b = STR(A(4)); size_t n = (s32)A(3) < 0 ? strlen(a) : strnlen(a, A(3)), m = (s32)A(5) < 0 ? strlen(b) : strnlen(b, A(5)), k = n < m ? n : m; int d = A(1) & 1 ? strncasecmp(a, b, k) : strncmp(a, b, k); return order(d ? d : n < m ? -1 : n > m); }
F(icompare) { return strcasecmp(STR(A(0)), STR(A(1))); }
F(expand) { u32 n = strlen(STR(A(0))) + 1; if (n <= A(2)) memcpy(PTR(A(1)), PTR(A(0)), n); return n; }

// ---- C runtime
#define CI(n) F(ci_##n) { ST(0) = n(ST(0)); return c->r[0]; }
CI(sin) CI(cos) CI(tan) CI(atan) CI(exp) CI(log) CI(sqrt) CI(sinh) CI(cosh) CI(tanh)
F(ci_atan2) { double x = fpop(c); ST(0) = atan2(ST(0), x); return c->r[0]; }
F(fpclass_) { double v = D(0); int s = signbit(v) != 0; return isnan(v) ? 2 : isinf(v) ? (s ? 4 : 0x200) : v == 0 ? (s ? 0x20 : 0x40) : fpclassify(v) == FP_SUBNORMAL ? (s ? 0x10 : 0x80) : (s ? 8 : 0x100); }
F(modf_) { double i, r = modf(D(0), &i); memcpy(PTR(A(2)), &i, 8); fpush(c, r); return c->r[0]; }
F(strdup_) { return A(0) ? guest_str(STR(A(0))) : 0; }
F(new_) { return guest_alloc(A(0) ? A(0) : 1, 0); } F(delete_) { guest_free(A(0)); return 0; }
F(wcstombs_) { u32 n = 0; for (;; n++) { u16 w = R16(c, A(1) + 2 * n); if (A(0) && n >= A(2)) break; if (A(0)) G[A(0) + n] = w < 256 ? w : '?'; if (!w) break; } return n; }
F(wctomb_) { if (!A(0)) return 0; G[A(0)] = A(1) < 256 ? A(1) : '?'; return 1; }
F(wdigit) { return (u16)A(0) < 128 && isdigit((u16)A(0)); } F(wpunct) { return (u16)A(0) < 128 && ispunct((u16)A(0)); }
F(date_) { strcpy(STR(A(0)), "01/01/09"); return A(0); } F(time_) { strcpy(STR(A(0)), "00:00:00"); return A(0); }
F(table_) { static u32 p; if (!p) { p = guest_alloc(1024, 0); memset(PTR(p), 0, 1024); } return p; }
F(abort_) { die(c, "abort()"); } F(purecall) { die(c, "pure virtual call"); }

// ---- services reported as absent
F(no_key) { return 2; } F(no_class) { return 0x80040154; } F(no_pad) { return 1167; } F(no_token) { return 0; }

static u32 put_wide(Cpu *c, u32 p, u32 cap, const char *s) { u32 n = 0; if (!cap) return strlen(s) + 1; for (; s[n] && n + 1 < cap; n++) W16(c, p + 2 * n, (u8)s[n]); W16(c, p + 2 * n, 0); return n; }
F(key_name) {
  static const char *const plain[0x59] = {[1] = "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Backspace", "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "Enter", "Ctrl", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'", "`", "Shift", "\\", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "Right Shift", "Num *", "Alt", "Space", "Caps Lock", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Pause", "Scroll Lock", "Num 7", "Num 8", "Num 9", "Num -", "Num 4", "Num 5", "Num 6", "Num +", "Num 1", "Num 2", "Num 3", "Num 0", "Num Del", [0x57] = "F11", "F12"};
  u32 k = A(0) >> 16 & 255; const char *s = k < 0x59 ? plain[k] : 0;
  if (A(0) >> 24 & 1) switch (k) { case 0x47: s = "Home"; break; case 0x48: s = "Up"; break; case 0x49: s = "Page Up"; break; case 0x4b: s = "Left"; break; case 0x4d: s = "Right"; break; case 0x4f: s = "End"; break; case 0x50: s = "Down"; break; case 0x51: s = "Page Down"; break; case 0x52: s = "Insert"; break; case 0x53: s = "Delete"; break; case 0x1c: s = "Num Enter"; break; case 0x1d: s = "Right Ctrl"; break; case 0x38: s = "Right Alt"; break; case 0x35: s = "Num /"; break; }
  return s ? put_wide(c, A(1), A(2), s) : 0;
}
F(time_format) { u32 h, m, s; if (A(2)) h = R16(c, A(2) + 8), m = R16(c, A(2) + 10), s = R16(c, A(2) + 12); else { time_t t = time(0); struct tm v; localtime_r(&t, &v); h = v.tm_hour; m = v.tm_min; s = v.tm_sec; } char b[32]; int n = A(1) & 2 ? snprintf(b, 32, "%u:%02u %s", h % 12 ? h % 12 : 12, m, h < 12 ? "AM" : "PM") : snprintf(b, 32, "%u:%02u:%02u %s", h % 12 ? h % 12 : 12, m, s, h < 12 ? "AM" : "PM"); if (!A(5)) return n + 1; if ((u32)n >= A(5)) return 0; strcpy(STR(A(4)), b); return n + 1; }
F(locale_info) { const char *s; switch (A(1) & 0xffff) { case 0x0e: s = "."; break; case 0x0f: s = ","; break; case 0x1001: case 0x02: s = "English"; break; case 0x1004: s = "1252"; break; case 0x0b: s = "437"; break; case 0x59: s = "en"; break; case 0x5a: s = "US"; break; case 0x03: s = "ENU"; break; default: s = "0"; } u32 n = strlen(s) + 1; if (!A(3)) return n; if (n > A(3)) return 0; put_wide(c, A(2), A(3), s); return n; }
F(global_size) { return guest_size(A(0)); } F(global_realloc) { u32 q = guest_alloc(A(1), 0), o = guest_size(A(0)); if (!q) return 0; memcpy(PTR(q), PTR(A(0)), o < A(1) ? o : A(1)); guest_free(A(0)); return q; }
F(dos_to_file) { u32 d = A(0) & 0xffff, t = A(1) & 0xffff; struct tm v = {.tm_year = (d >> 9) + 80, .tm_mon = (d >> 5 & 15) - 1, .tm_mday = d & 31, .tm_hour = t >> 11, .tm_min = t >> 5 & 63, .tm_sec = (t & 31) * 2}; W64(c, A(2), (u64)timegm(&v) * 10000000 + 116444736000000000ull); return 1; }
F(file_to_dos) { time_t t = (R64(c, A(0)) - 116444736000000000ull) / 10000000; struct tm v; gmtime_r(&t, &v); if (v.tm_year < 80) return 0; W16(c, A(1), (v.tm_year - 80) << 9 | (v.tm_mon + 1) << 5 | v.tm_mday); W16(c, A(2), v.tm_hour << 11 | v.tm_min << 5 | v.tm_sec / 2); return 1; }
F(infinity_) { static u32 p; if (!p) { p = guest_alloc(16, 0); float f = INFINITY; memcpy(PTR(p), &f, 4); } return p; }
F(itow_) { char b[40]; u32 v = A(0), r = A(2), n = 40; int neg = r == 10 && (s32)v < 0; if (neg) v = -v; b[--n] = 0; do b[--n] = "0123456789abcdefghijklmnopqrstuvwxyz"[v % r]; while (v /= r); if (neg) b[--n] = '-'; put_wide(c, A(1), 40, b + n); return A(1); }
F(strncat_s_) { char *d = STR(A(0)); u32 o = strnlen(d, A(1)), n = strnlen(STR(A(2)), A(3)); if (o + n >= A(1)) { if (A(3) != ~0u || o >= A(1)) return 34; n = A(1) - 1 - o; } memcpy(d + o, STR(A(2)), n); d[o + n] = 0; return 0; }
F(strtoui64_) { char *e; u64 v = strtoull(STR(A(0)), &e, A(2)); if (A(1)) W32(c, A(1), (u32)((u8 *)e - G)); c->r[2] = (u32)(v >> 32); return (u32)v; }
F(end_process) { fprintf(stderr, "program ended itself, code %d\n", A(1)); exit(A(1)); } F(watson) { die(c, "invalid parameter in the C runtime"); } F(not_done) { return 0x80004001; }

// Dawn of War makes its DirectSound object this way; no other Windows component exists here.
u32 sound_object(Cpu *c, u32 out);
F(co_create) { static const u8 sound8[16] = {0x3f, 0xcc, 1, 0x39, 0xb5, 0x84, 0xa4, 0x4f, 0xba, 0x35, 0xaa, 0x81, 0x72, 0xb8, 0xa0, 0x9b}; W32(c, A(4), 0); return memcmp(PTR(A(0)), sound8, 16) ? 0x80040154 : sound_object(c, A(4)); }
const Host lib_imports[] = {
  {"GetKeyNameTextW", 12, key_name}, {"GetTimeFormatA", 24, time_format}, {"GetLocaleInfoW", 16, locale_info}, {"GlobalSize", 4, global_size}, {"GlobalReAlloc", 12, global_realloc}, {"DosDateTimeToFileTime", 12, dos_to_file}, {"FileTimeToDosDateTime", 12, file_to_dos}, {"_FInf", -1, infinity_}, {"_itow", 0, itow_}, {"strncat_s", 0, strncat_s_}, {"_strtoui64", 0, strtoui64_}, {"TerminateProcess", 8, end_process}, {"_invoke_watson", 0, watson},
  {"OpenClipboard", 4, zero}, {"CloseClipboard", 0, one}, {"EmptyClipboard", 0, one}, {"GetClipboardData", 4, zero}, {"SetClipboardData", 8, zero}, {"IsClipboardFormatAvailable", 4, zero}, {"ScriptItemize", 28, not_done}, {"ScriptBreak", 16, not_done}, {"ShellExecuteA", 24, zero}, {"ShellExecuteW", 24, zero}, {"CreateToolhelp32Snapshot", 8, all_ones}, {"Thread32First", 8, zero}, {"Thread32Next", 8, zero}, {"LookupPrivilegeValueA", 12, zero}, {"AdjustTokenPrivileges", 24, zero}, {"AllocConsole", 0, zero}, {"ImmGetCandidateListCountW", 8, zero}, {"ImmGetCandidateListW", 16, zero}, {"Netbios", 4, one},
  {"WS2_32.dll!#1", 12, all_ones}, {"WS2_32.dll!#2", 12, all_ones}, {"WS2_32.dll!#4", 12, all_ones}, {"WS2_32.dll!#5", 12, all_ones}, {"WS2_32.dll!#6", 12, all_ones}, {"WS2_32.dll!#16", 16, all_ones}, {"WS2_32.dll!#17", 24, all_ones}, {"WS2_32.dll!#19", 16, all_ones}, {"WS2_32.dll!#20", 24, all_ones}, {"WS2_32.dll!#21", 20, all_ones}, {"WS2_32.dll!#22", 8, all_ones}, {"WS2_32.dll!#151", 8, zero}, {"WSARecv", 28, all_ones}, {"WSARecvFrom", 36, all_ones}, {"WSAIoctl", 36, all_ones}, {"WSAGetOverlappedResult", 20, zero},
  {"GetVersion", 0, version}, {"GetACP", 0, ansi}, {"IsProcessorFeaturePresent", 4, feature}, {"CompareStringA", 24, compare}, {"lstrcmpiA", 8, icompare}, {"ExpandEnvironmentStringsA", 12, expand}, {"DisableThreadLibraryCalls", 4, one}, {"IsBadWritePtr", 8, zero}, {"IsDBCSLeadByte", 4, zero}, {"FormatMessageA", 28, zero}, {"FindResourceA", 12, zero}, {"FindResourceW", 12, zero},
  {"_CIsin", 0, ci_sin}, {"_CIcos", 0, ci_cos}, {"_CItan", 0, ci_tan}, {"_CIatan", 0, ci_atan}, {"_CIatan2", 0, ci_atan2}, {"_CIexp", 0, ci_exp}, {"_CIlog", 0, ci_log}, {"_CIsqrt", 0, ci_sqrt}, {"_CIsinh", 0, ci_sinh}, {"_CIcosh", 0, ci_cosh}, {"_CItanh", 0, ci_tanh},
  {"_fpclass", 0, fpclass_}, {"modf", 0, modf_}, {"_clearfp", 0, zero}, {"_strdup", 0, strdup_}, {"??2@YAPAXI@Z", 0, new_}, {"??3@YAXPAX@Z", 0, delete_}, {"wcstombs", 0, wcstombs_}, {"wctomb", 0, wctomb_}, {"iswdigit", 0, wdigit}, {"iswpunct", 0, wpunct}, {"isleadbyte", 0, zero}, {"_strdate", 0, date_}, {"_strtime", 0, time_},
  {"_iob", -1, table_}, {"__pioinfo", -1, table_}, {"__badioinfo", -1, table_}, {"abort", 0, abort_}, {"_purecall", 0, purecall},
  {"RegOpenKeyA", 12, no_key}, {"CoCreateInstance", 20, co_create}, {"XINPUT1_3.dll!#2", 8, no_pad},
  {"OpenProcessToken", 12, no_token}, {"OpenThreadToken", 16, no_token}, {"ImmGetProperty", 8, zero}, {"ImmSetOpenStatus", 8, zero}, {"ImmNotifyIME", 16, zero}, {"ImmGetCompositionStringW", 16, zero}, {"ImmGetIMEFileNameA", 12, zero},
  {0}};
