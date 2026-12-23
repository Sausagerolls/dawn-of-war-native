// Windows functions that the Dawn of War games and their own copy of the C runtime import, and the other conversions do not.
#include "clock.h"
#include "host.h"
#include "window.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wctype.h>
#define F(n) static u32 n(Cpu *c)
int host_path(const char *g, char *out, size_t cap); const char *narrow(Cpu *c, u32 p); void set_error(u32 e); u32 wide_format(Cpu *c, u32 out, u32 cap, u32 fmt, u32 ap); int guest_format(Cpu *c, char *out, u32 cap, u32 fmt, u32 ap);
F(zero) { return 0; } F(one) { return 1; } F(all_ones) { return ~0u; } F(refuse) { set_error(5); return 0; } F(arg0) { return A(0); }
static u32 wlen(Cpu *c, u32 p) { u32 n = 0; while (R16(c, p + 2 * n)) n++; return n; }


// ---- heap: one heap for everything
F(heap_realloc) { u32 p = A(2), n = A(3), o = guest_size(p), q; if (n <= o && o - n < 4096) return p; if (A(1) & 0x10) return 0; q = guest_alloc(n, 0); if (!q) return 0; memcpy(PTR(q), PTR(p), o < n ? o : n); if (A(1) & 8 && n > o) memset(PTR(q + o), 0, n - o); guest_free(p); return q; }
F(heap_size) { return guest_size(A(2)); } F(heaps) { if (A(0)) W32(c, A(1), 1); return 1; }
F(protect) { if (A(3)) W32(c, A(3), 4); return 1; }
F(working_set) { W32(c, A(1), 200 << 10); W32(c, A(2), 1400 << 10); return 1; }

// ---- text: code page 1252 taken as Latin-1
static u32 types(u32 v) { u32 t = 0; if (v >= 256) return iswalpha(v) ? 0x100 | (iswupper(v) ? 1 : 2) : iswspace(v) ? 8 : iswpunct(v) ? 0x10 : 0; wint_t w = v; if (v < 128 ? isupper(v) : iswupper(w)) t |= 1; if (v < 128 ? islower(v) : iswlower(w)) t |= 2; if (v < 128 && isdigit(v)) t |= 4;
  if (v == ' ' || (v >= 9 && v < 14) || v == 0xa0) t |= 8; if (v < 128 ? ispunct(v) : iswpunct(w)) t |= 0x10; if (v < 32 || (v >= 127 && v < 160)) t |= 0x20; if (v == ' ' || v == 9 || v == 0xa0) t |= 0x40; if (v < 128 && isxdigit(v)) t |= 0x80; if (t & 3) t |= 0x100; return t; }
F(type_w) { u32 n = A(2) == ~0u ? wlen(c, A(1)) + 1 : A(2); for (u32 i = 0; i < n; i++) W16(c, A(3) + 2 * i, A(0) == 1 ? types(R16(c, A(1) + 2 * i)) : 0); return 1; }
F(type_a) { u32 n = A(3) == ~0u ? strlen(STR(A(2))) + 1 : A(3); for (u32 i = 0; i < n; i++) W16(c, A(4) + 2 * i, A(1) == 1 ? types(G[A(2) + i]) : 0); return 1; }
static u32 mapped(u32 v, u32 how) { return how & 0x100 ? towlower(v) : how & 0x200 ? towupper(v) : v; }
F(map_w) { u32 n = A(3) == ~0u ? wlen(c, A(2)) + 1 : A(3); if (A(1) & 0x400) { u32 need = 2 * n + 1; if (!A(5)) return need; if (A(5) < need) { set_error(122); return 0; } for (u32 i = 0; i < n; i++) { u32 v = towlower(R16(c, A(2) + 2 * i)); G[A(4) + 2 * i] = v >> 8; G[A(4) + 2 * i + 1] = v; } G[A(4) + 2 * n] = 0; return need; }
  if (!A(5)) return n; if (A(5) < n) { set_error(122); return 0; } for (u32 i = 0; i < n; i++) W16(c, A(4) + 2 * i, mapped(R16(c, A(2) + 2 * i), A(1))); return n; }
F(map_a) { u32 n = A(3) == ~0u ? strlen(STR(A(2))) + 1 : A(3); if (!A(5)) return n; if (A(5) < n) { set_error(122); return 0; } for (u32 i = 0; i < n; i++) { u32 v = mapped(G[A(2) + i], A(1)); G[A(4) + i] = v < 256 ? v : G[A(2) + i]; } return n; }
F(compare_w) { u32 a = A(2), b = A(4), n = A(3) == ~0u ? wlen(c, a) : A(3), m = A(5) == ~0u ? wlen(c, b) : A(5); for (u32 i = 0; i < n && i < m; i++) { int x = R16(c, a + 2 * i), y = R16(c, b + 2 * i); if (A(1) & 1) x = towlower(x), y = towlower(y); if (x != y) return x < y ? 1 : 3; } return n < m ? 1 : n > m ? 3 : 2; }
F(cp_info) { u32 p = A(1); memset(PTR(p), 0, 20); W32(c, p, 1); G[p + 4] = '?'; return 1; } F(acp) { return 1252; } F(lcid) { return 0x409; }
F(sl_cpy) { strcpy(STR(A(0)), STR(A(1))); return A(0); } F(sl_cat) { strcat(STR(A(0)), STR(A(1))); return A(0); } F(sl_cmp) { return strcmp(STR(A(0)), STR(A(1))); } F(sl_len) { return A(0) ? strlen(STR(A(0))) : 0; } F(sl_lenw) { return A(0) ? wlen(c, A(0)) : 0; }
F(sl_cpyn) { u32 n = A(2); if (n) { strncpy(STR(A(0)), STR(A(1)), n - 1); G[A(0) + n - 1] = 0; } return A(0); }
F(char_next) { return G[A(0)] ? A(0) + 1 : A(0); } F(char_prev) { return A(1) > A(0) ? A(1) - 1 : A(0); }
F(char_upper) { if (A(0) < 0x10000) return toupper(A(0)); for (char *p = STR(A(0)); *p; p++) *p = toupper((u8)*p); return A(0); }
F(vformat) { return guest_format(c, STR(A(0)), 1024, A(1), A(2)); }
F(outdbg_w) { fprintf(stderr, "[game] %s", narrow(c, A(0))); return 0; }
F(muldiv) { s64 d = (s32)A(2); return d ? (u32)(((s64)(s32)A(0) * (s32)A(1) + (((s64)(s32)A(0) * (s32)A(1) < 0) == (d < 0) ? d / 2 : -d / 2)) / d) : ~0u; }
F(set_err) { set_error(A(0)); return 0; }

// ---- files
static u32 attributes(const char *g) { char p[2048]; struct stat s; host_path(g, p, sizeof p); if (stat(p, &s)) { set_error(2); return ~0u; } return S_ISDIR(s.st_mode) ? 0x10 : 0x80; }
F(attr_a) { return attributes(STR(A(0))); } F(attr_w) { return attributes(narrow(c, A(0))); }
F(drive_type) { return !A(0) || strchr("CcEe", G[A(0)]) ? 3 : 1; }
F(setcwd_a) { u32 n = strlen(STR(A(0))), w = guest_alloc(2 * n + 2, 0); for (u32 i = 0; i <= n; i++) W16(c, w + 2 * i, G[A(0) + i]); static u32 f; if (!f) f = host_import("SetCurrentDirectoryW"); u32 r = call_guest(c, f, 1, &w); guest_free(w); return r; }
F(short_path) { u32 n = strlen(STR(A(0))); if (n < A(2)) memmove(PTR(A(1)), PTR(A(0)), n + 1); else n++; return n; }
F(sysdir) { const char *s = "C:\\Windows\\System32"; if (A(1) > strlen(s)) strcpy(STR(A(0)), s); return strlen(s); }
F(file_type) { return 1; }
F(section_names) { if (A(2) > 1) W16(c, A(1), 0); return 0; }
#define EPOCH 116444736000000000ull
static u64 to_file(Cpu *c, u32 p) { struct tm t = {.tm_year = R16(c, p) - 1900, .tm_mon = R16(c, p + 2) - 1, .tm_mday = R16(c, p + 6), .tm_hour = R16(c, p + 8), .tm_min = R16(c, p + 10), .tm_sec = R16(c, p + 12)}; return (u64)timegm(&t) * 10000000 + EPOCH + R16(c, p + 14) * 10000ull; }
F(sys_to_file) { W64(c, A(1), to_file(c, A(0))); return 1; }
F(file_to_sys) { u64 v = R64(c, A(0)); time_t s = v < EPOCH ? 0 : (v - EPOCH) / 10000000; struct tm t; gmtime_r(&s, &t); u16 o[8] = {t.tm_year + 1900, t.tm_mon + 1, t.tm_wday, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, v / 10000 % 1000}; memcpy(PTR(A(1)), o, 16); return 1; }
static s64 zone(void) { time_t n = time(0); struct tm t; localtime_r(&n, &t); return (s64)t.tm_gmtoff * 10000000; }
F(to_local) { W64(c, A(1), R64(c, A(0)) + zone()); return 1; } F(from_local) { W64(c, A(1), R64(c, A(0)) - zone()); return 1; }
F(file_compare) { u64 a = R64(c, A(0)), b = R64(c, A(1)); return a < b ? ~0u : a > b; }
u32 thread_exit(u32 code);
F(exit_thread) { return thread_exit(A(0)); }
F(load_lib_w) { u32 s = guest_str(narrow(c, A(0))); static u32 f; if (!f) f = host_import("LoadLibraryA"); u32 r = call_guest(c, f, 1, &s); guest_free(s); return r; } F(load_lib_ex) { static u32 f; if (!f) f = host_import("LoadLibraryA"); u32 a = A(0); return call_guest(c, f, 1, &a); }
F(unwind) { die(c, "a structured exception was raised"); }
F(version_w) { u32 p = A(0); W32(c, p + 4, 6); W32(c, p + 8, 1); W32(c, p + 12, 7601); W32(c, p + 16, 2); W16(c, p + 20, 0); return 1; }

// ---- identifiers
F(uuid_new) { arc4random_buf(PTR(A(0)), 16); return 0; } F(uuid_equal) { W32(c, A(2), 0); return !memcmp(PTR(A(0)), PTR(A(1)), 16); }
F(uuid_text) { u32 g = A(0); char b[40]; snprintf(b, sizeof b, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", R32(c, g), R16(c, g + 4), R16(c, g + 6), G[g + 8], G[g + 9], G[g + 10], G[g + 11], G[g + 12], G[g + 13], G[g + 14], G[g + 15]); W32(c, A(1), guest_str(b)); return 0; }
F(uuid_parse) { unsigned a, b, d, e[8]; if (!A(0)) { memset(PTR(A(1)), 0, 16); return 0; } if (sscanf(STR(A(0)), "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &a, &b, &d, e, e + 1, e + 2, e + 3, e + 4, e + 5, e + 6, e + 7) != 11) return 1705; W32(c, A(1), a); W16(c, A(1) + 4, b); W16(c, A(1) + 6, d); for (int i = 0; i < 8; i++) G[A(1) + 8 + i] = e[i]; return 0; }
F(rpc_free) { if (A(0)) { guest_free(R32(c, A(0))); W32(c, A(0), 0); } return 0; }
F(no_adapters) { return 232; }

// ---- multimedia timers are not used while the game is offline; a caller is told that none can be made
F(timer_caps) { W32(c, A(0), 1); W32(c, A(0) + 4, 1000000); return 0; }

// ---- windows: what user.c does not have
F(set_rect) { u32 v[4] = {A(1), A(2), A(3), A(4)}; memcpy(PTR(A(0)), v, 16); return 1; }
F(clip_rect) { int w, h; win_size(&w, &h); u32 v[4] = {0, 0, w, h}; memcpy(PTR(A(0)), v, 16); return 1; }
F(display_mode) { u32 p = A(2); if (A(1) < 0xfffffffe && A(1)) return 0; W32(c, p + 104, 32); W32(c, p + 108, win_extra_mode[0] ? win_extra_mode[0] : 1024); W32(c, p + 112, win_extra_mode[0] ? win_extra_mode[1] : 768); W32(c, p + 120, 60); return 1; }
F(call_proc) { u32 a[4] = {A(1), A(2), A(3), A(4)}; return A(0) ? call_guest(c, A(0), 4, a) : 0; }
F(scan_code) { return A(1) == 2 ? toupper(A(0)) : 0; }
F(begin_paint) { memset(PTR(A(1)), 0, 64); return 1; }
F(device_caps) { switch (A(1)) { case 8: return 1024; case 10: return 768; case 12: return 32; case 14: return 1; case 88: case 90: return 96; default: return 0; } }

// The games' crash reporter would send reports to the publisher. Here a crash is only written to the log.
F(this_) { return c->r[1]; }
F(crash_report) { fprintf(stderr, "The game reports a crash\n"); return 0; }

F(no_more) { return 259; } F(no_class) { return 0x80040154; } F(task_alloc) { return guest_alloc(A(0), 0); }
F(task_realloc) { u32 n = guest_alloc(A(1), 0), o = A(0); if (o) { u32 k = guest_size(o); memcpy(PTR(n), PTR(o), k < A(1) ? k : A(1)); guest_free(o); } return n; }
F(bstr_bytes) { return A(0) ? R32(c, A(0) - 4) : 0; } F(bstr_len) { return A(0) ? R32(c, A(0) - 4) / 2 : 0; }
F(bstr_len_new) { u32 n = A(1), p = guest_alloc(2 * n + 6, 0); memset(PTR(p), 0, 2 * n + 6); W32(c, p, 2 * n); if (A(0)) memcpy(PTR(p + 4), PTR(A(0)), 2 * n); return p + 4; }
F(variant_clear) { memset(PTR(A(0)), 0, 16); return 0; }
F(message_wait) { u32 ms = A(3); usleep(ms > 10 ? 10000 : ms * 1000); return A(0); }   // says that a message may have come: the caller looks for itself
// On Windows a separate tool, GraphicsConfig.exe, writes the first settings, and the games refuse to start before that. This does its work:
// the size of this screen and full detail. After that the file belongs to the game and its options menu.
int mode_offered(unsigned w, unsigned h);
// The games stop when a mod's folder "Data" is missing. It is empty in a normal installation, so copies of the game files lose it.
static void empty_folders(void) {
  static const char *const mods[] = {"Engine", "W40k", "WXP", "DXP2"}; for (int i = 0; i < 4; i++) {
    char g[64], p[2048]; snprintf(g, sizeof g, "E:\\DOW\\%s", mods[i]); host_path(g, p, sizeof p); DIR *d = opendir(p); if (!d) continue;
    int there = 0; for (struct dirent *e; (e = readdir(d));) there |= !strcasecmp(e->d_name, "Data"); closedir(d); if (!there) { strlcat(p, "/Data", sizeof p); mkdir(p, 0755); } }
}
void first_settings(void) {
  empty_folders();
  // The games leave this file behind when they are closed while starting, and then insist on 800x600, which a tablet does not offer.
  char p[2048]; host_path("E:\\DOW\\video_init.log", p, sizeof p); unlink(p);
  host_path("E:\\DOW\\Local.ini", p, sizeof p); FILE *f = fopen(p, "r");
  if (f) { char head[2048]; size_t n = fread(head, 1, sizeof head - 1, f); head[n] = 0; rewind(f); if (!strcasestr(head, "screendevice")) { fclose(f); f = 0; } }   // incomplete: the game would ignore it
  if (f) { // a size that does not fit this screen (from another device, or an older version) is replaced; everything else is kept
    static char all[1 << 16], out[(1 << 16) + 64]; size_t n = fread(all, 1, sizeof all - 1, f); fclose(f); all[n] = 0; char *w = strcasestr(all, "screenwidth"), *h = strcasestr(all, "screenheight"); int x = 0, y = 0;
    if (!win_extra_mode[0] || !w || !h || sscanf(w + 11, " = %d", &x) != 1 || sscanf(h + 12, " = %d", &y) != 1 || mode_offered(x, y)) return;
    int m = 0; for (char *l = all; *l;) { size_t k = strcspn(l, "\n"); if (l[k]) k++; if (!strncasecmp(l, "screenwidth", 11)) m += sprintf(out + m, "screenwidth = %d\r\n", win_extra_mode[0]); else if (!strncasecmp(l, "screenheight", 12)) m += sprintf(out + m, "screenheight = %d\r\n", win_extra_mode[1]); else { memcpy(out + m, l, k); m += k; } l += k; }
    if ((f = fopen(p, "w"))) { fwrite(out, 1, m, f); fclose(f); } return;
  }
  f = fopen(p, "w"); if (!f) { perror(p); return; }
  fprintf(f, "[global]\r\nscreendevice = Dx9 : Hardware TnL\r\nscreenadapter = 0\r\nscreenwidth = %d\r\nscreenheight = %d\r\nscreendepth = 32\r\nscreenrefresh = 0\r\nscreenwindowed = 0\r\nscreennovsync = 0\r\nscreengamma = 10\r\nscreenantialias = 0\r\ntexturedetail = 2\r\nmodeldetail = 2\r\nsound_quality = 2\r\n", win_extra_mode[0] ? win_extra_mode[0] : 1024, win_extra_mode[0] ? win_extra_mode[1] : 768); fclose(f);
}

// Keyboard repeat settings: without an answer the games compute the repeat step from whatever was on the stack.
F(system_info) {
  u32 what = A(0), at = A(2);
  switch (what) {
    case 0x0a: W32(c, at, 31); return 1;                       // SPI_GETKEYBOARDSPEED: about 30 a second
    case 0x16: W32(c, at, 1); return 1;                        // SPI_GETKEYBOARDDELAY: half a second
    case 0x10: case 0x72: W32(c, at, 0); return 1;             // screen saver: off, not running
    case 0x68: W32(c, at, 3); return 1;                        // SPI_GETWHEELSCROLLLINES
    case 0x0b: case 0x11: case 0x17: case 0x61: return 1;      // changes to those: accepted, no effect
  }
  static u32 told; if (told != what) fprintf(stderr, "SystemParametersInfo(%x): not provided\n", told = what); return 0;
}
const Host dow_imports[] = {
  {"??0MiniDmpSender@@QAE@PBD000K@Z", 20, this_}, {"??1MiniDmpSender@@UAE@XZ", 0, zero}, {"?getFlags@MiniDmpSender@@QBEKXZ", 0, zero}, {"?setFlags@MiniDmpSender@@QAE_NK@Z", 4, one},
  {"?resetVersionStringA@MiniDmpSender@@QAEXPBD@Z", 4, zero}, {"?resetAppIdentifierA@MiniDmpSender@@QAEXPBD@Z", 4, zero}, {"?setCallback@MiniDmpSender@@QAEXP6A_NIPAX0@Z@Z", 4, zero},
  {"?createReport@MiniDmpSender@@QAEXPAU_EXCEPTION_POINTERS@@@Z", 4, crash_report}, {"?createReportAndExit@MiniDmpSender@@QAEXXZ", 0, crash_report},
  {"HeapReAlloc", 16, heap_realloc}, {"HeapSize", 12, heap_size}, {"HeapDestroy", 4, one}, {"HeapCompact", 8, zero}, {"HeapLock", 4, one}, {"HeapUnlock", 4, one}, {"HeapValidate", 12, one}, {"HeapWalk", 8, refuse}, {"GetProcessHeaps", 8, heaps}, {"VirtualProtect", 16, protect}, {"GetProcessWorkingSetSize", 12, working_set},
  {"GetStringTypeW", 16, type_w}, {"GetStringTypeA", 20, type_a}, {"GetStringTypeExA", 20, type_a}, {"LCMapStringW", 24, map_w}, {"LCMapStringA", 24, map_a}, {"CompareStringW", 24, compare_w}, {"GetCPInfo", 8, cp_info}, {"GetACP", 0, acp}, {"GetOEMCP", 0, acp}, {"GetConsoleCP", 0, acp}, {"GetConsoleOutputCP", 0, acp},
  {"GetUserDefaultLCID", 0, lcid}, {"GetSystemDefaultLCID", 0, lcid}, {"IsValidLocale", 8, one}, {"IsValidCodePage", 4, one}, {"EnumSystemLocalesA", 8, one}, {"IsDBCSLeadByte", 4, zero}, {"IsDBCSLeadByteEx", 8, zero}, {"IsBadStringPtrA", 8, zero},
  {"lstrcpyA", 8, sl_cpy}, {"lstrcatA", 8, sl_cat}, {"lstrcmpA", 8, sl_cmp}, {"lstrlenA", 4, sl_len}, {"lstrlenW", 4, sl_lenw}, {"lstrcpynA", 12, sl_cpyn}, {"CharNextA", 4, char_next}, {"CharPrevA", 8, char_prev}, {"CharUpperA", 4, char_upper}, {"wvsprintfA", 12, vformat}, {"OutputDebugStringW", 4, outdbg_w},
  {"MulDiv", 12, muldiv}, {"SetLastError", 4, set_err}, {"SetLastErrorEx", 8, set_err}, {"Beep", 8, one}, {"DebugBreak", 0, zero}, {"GetVersionExW", 4, version_w}, {"RtlUnwind", 16, unwind}, {"_CorExeMain", 0, unwind},
  {"FreeEnvironmentStringsA", 4, one}, {"FreeEnvironmentStringsW", 4, one}, {"GetEnvironmentStringsW", 0, zero}, {"SetEnvironmentVariableW", 8, one},
  {"GetFileAttributesA", 4, attr_a}, {"GetFileAttributesW", 4, attr_w}, {"SetFileAttributesA", 8, one}, {"SetFileAttributesW", 8, one}, {"GetDriveTypeA", 4, drive_type}, {"GetDriveTypeW", 4, drive_type}, {"SetCurrentDirectoryA", 4, setcwd_a}, {"GetShortPathNameA", 12, short_path}, {"GetSystemDirectoryA", 8, sysdir}, {"GetFileType", 4, file_type}, {"SetHandleCount", 4, arg0}, {"SetStdHandle", 8, one},
  {"GetPrivateProfileSectionA", 16, section_names}, {"SystemTimeToFileTime", 8, sys_to_file}, {"FileTimeToSystemTime", 8, file_to_sys}, {"FileTimeToLocalFileTime", 8, to_local}, {"LocalFileTimeToFileTime", 8, from_local}, {"CompareFileTime", 8, file_compare}, {"SetLocalTime", 4, one}, {"LockFile", 20, one}, {"UnlockFile", 20, one},
  {"ExitThread", 4, exit_thread}, {"LoadLibraryExA", 12, load_lib_ex}, {"LoadLibraryW", 4, load_lib_w}, {"OpenThread", 12, refuse}, {"CreatePipe", 16, refuse}, {"PeekNamedPipe", 24, refuse}, {"CreateFileMappingA", 24, refuse}, {"MapViewOfFile", 20, refuse}, {"UnmapViewOfFile", 4, one}, {"CancelIo", 4, one}, {"ReadDirectoryChangesW", 32, refuse}, {"FlushInstructionCache", 12, one},
  {"GetConsoleMode", 8, zero}, {"FlushConsoleInputBuffer", 4, one}, {"PeekConsoleInputA", 16, zero}, {"ReadConsoleA", 20, zero}, {"ReadConsoleW", 20, zero}, {"ReadConsoleInputW", 16, zero}, {"WriteConsoleA", 20, one}, {"WriteConsoleW", 20, one}, {"LoadResource", 8, zero}, {"LockResource", 4, zero}, {"SizeofResource", 8, zero}, {"FindResourceA", 12, zero},
  {"RegisterEventSourceA", 8, zero}, {"DeregisterEventSource", 4, one}, {"ReportEventA", 36, one}, {"CryptAcquireContextA", 20, refuse}, {"RegDeleteKeyA", 8, zero}, {"RegDeleteValueA", 8, zero}, {"ShellExecuteExA", 4, refuse}, {"_getdrives", 0, zero},
  {"UuidCreate", 4, uuid_new}, {"UuidEqual", 12, uuid_equal}, {"UuidToStringA", 8, uuid_text}, {"UuidFromStringA", 8, uuid_parse}, {"RpcStringFreeA", 4, rpc_free}, {"GetAdaptersInfo", 8, no_adapters}, {"GetIpAddrTable", 12, no_adapters}, {"timeGetDevCaps", 8, timer_caps}, {"timeSetEvent", 20, zero}, {"timeKillEvent", 4, zero},
  // offline: sockets cannot be made, so the calls that need one are not reached
  {"WSASocketA", 24, all_ones}, {"WSAStringToAddressA", 20, all_ones}, {"wsock32.dll!#23", 12, all_ones}, {"wsock32.dll!#3", 4, zero}, {"wsock32.dll!#116", 0, zero}, {"wsock32.dll!#52", 4, zero}, {"wsock32.dll!#51", 12, zero}, {"ws2_32.dll!#51", 12, zero},
  {"SetRect", 20, set_rect}, {"GetClipCursor", 4, clip_rect}, {"EnumDisplaySettingsA", 12, display_mode}, {"CallWindowProcA", 20, call_proc}, {"MapVirtualKeyA", 8, scan_code}, {"GetKeyNameTextA", 12, zero}, {"BeginPaint", 8, begin_paint}, {"EndPaint", 8, one}, {"GetDeviceCaps", 8, device_caps},
  {"CryptCreateHash", 20, refuse}, {"CryptDestroyHash", 4, one}, {"CryptGetHashParam", 20, refuse}, {"CryptHashData", 16, refuse}, {"RegEnumKeyExA", 32, no_more}, {"RegQueryInfoKeyA", 48, no_more},
  {"Module32First", 8, refuse}, {"Module32Next", 8, refuse}, {"GetScrollInfo", 12, zero}, {"GetScrollPos", 8, zero}, {"GetScrollRange", 16, zero}, {"SetScrollPos", 16, zero}, {"SetScrollRange", 20, one}, {"EnableScrollBar", 12, one},
  {"MsgWaitForMultipleObjects", 20, message_wait}, {"ws2_32.dll!#112", 4, zero}, {"ws2_32.dll!#55", 8, zero}, {"ws2_32.dll!#56", 8, zero},
  // Soulstorm can show web pages in a window; here there is no browser to show them
  {"OleInitialize", 4, zero}, {"OleUninitialize", 0, zero}, {"CoGetClassObject", 20, no_class}, {"CLSIDFromProgID", 8, no_class}, {"CLSIDFromString", 8, no_class}, {"CoTaskMemAlloc", 4, task_alloc}, {"CoTaskMemRealloc", 8, task_realloc}, {"CreateStreamOnHGlobal", 12, no_class}, {"OleLockRunning", 12, zero},
  {"oleaut32.dll!#149", 4, bstr_bytes}, {"oleaut32.dll!#7", 4, bstr_len}, {"oleaut32.dll!#4", 8, bstr_len_new}, {"oleaut32.dll!#8", 4, variant_clear}, {"oleaut32.dll!#9", 4, variant_clear}, {"oleaut32.dll!#161", 8, no_class}, {"oleaut32.dll!#162", 20, no_class}, {"oleaut32.dll!#277", 24, no_class}, {"oleaut32.dll!#420", 24, no_class},
  {"CreateAcceleratorTableA", 8, zero}, {"DestroyAcceleratorTable", 4, one}, {"FillRect", 12, one}, {"GetClassNameA", 12, zero}, {"GetSysColor", 4, zero}, {"GetWindow", 8, zero}, {"GetWindowTextA", 12, zero}, {"GetWindowTextLengthA", 4, zero}, {"InvalidateRgn", 12, one}, {"IsChild", 8, zero}, {"RedrawWindow", 16, one},
  {"SetWindowsHookExA", 16, one}, {"UnhookWindowsHookEx", 4, one}, {"CallNextHookEx", 16, zero}, {"ShowCursor", 4, zero}, {"CreateCursor", 28, one}, {"DestroyCursor", 4, one}, {"SystemParametersInfoA", 16, system_info}, {"UnregisterClassA", 8, one}, {"UnregisterClassW", 8, one}, {"DestroyWindow", 4, one}, {"IsWindow", 4, one}, {"InvalidateRect", 12, one}, {"MoveWindow", 24, one}, {"AdjustWindowRectEx", 16, one}, {"BringWindowToTop", 4, one},
  {"SetActiveWindow", 4, zero}, {"GetParent", 4, zero}, {"GetProcessWindowStation", 0, zero}, {"GetUserObjectInformationW", 20, zero}, {"GetLastActivePopup", 4, arg0}, {"SetCapture", 4, zero}, {"ReleaseCapture", 0, one}, {0}};
