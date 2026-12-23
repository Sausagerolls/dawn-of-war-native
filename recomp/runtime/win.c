// Windows API functions used before the first window appears. Unknown calls stop the program by name.
#include "clock.h"
#include "host.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#define F(n) static u32 n(Cpu *c)
static u64 ns(void) { return now_ns(); }
static __thread u32 last_error, tls[256]; static u32 tls_used;
void set_error(u32 e) { last_error = e; }
F(zero) { return 0; } F(one) { return 1; } F(ident) { return A(0); }
F(filetime) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); W64(c, A(0), (u64)t.tv_sec * 10000000 + t.tv_nsec / 100 + 116444736000000000ull); return 0; }
F(qpc) { W64(c, A(0), ns()); return 1; } F(qpf) { W64(c, A(0), 1000000000); return 1; } F(ticks) { return (u32)(ns() / 1000000); }
static u32 thread_number(void) { static u32 next = 1000; static __thread u32 mine; if (!mine) mine = 4 * __atomic_add_fetch(&next, 1, __ATOMIC_SEQ_CST); return mine; }
F(pid) { return 1000; } F(tid) { return thread_number(); }
F(get_err) { return last_error; } F(sleep_) { usleep(A(0) * 1000); return 0; }
F(tls_alloc) { return __atomic_fetch_add(&tls_used, 1, __ATOMIC_SEQ_CST); } F(tls_get) { last_error = 0; return A(0) < 256 ? tls[A(0)] : 0; } F(tls_set) { if (A(0) >= 256) return 0; tls[A(0)] = A(1); return 1; }
F(xinc) { return __atomic_add_fetch((u32 *)PTR(A(0)), 1, __ATOMIC_SEQ_CST); } F(xdec) { return __atomic_sub_fetch((u32 *)PTR(A(0)), 1, __ATOMIC_SEQ_CST); }
F(xchg) { return __atomic_exchange_n((u32 *)PTR(A(0)), A(1), __ATOMIC_SEQ_CST); } F(xadd) { return __atomic_fetch_add((u32 *)PTR(A(0)), A(1), __ATOMIC_SEQ_CST); }
F(xcmp) { u32 e = A(2); __atomic_compare_exchange_n((u32 *)PTR(A(0)), &e, A(1), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return e; }
// Critical sections: the 24-byte guest structure holds a host mutex pointer.
static pthread_mutex_t *cs(Cpu *c, u32 p) { pthread_mutex_t *m = *(pthread_mutex_t **)PTR(p + 8); if (!m) die(c, "use of uninitialised critical section %08x", p); return m; }
F(cs_init) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_t *m = malloc(sizeof *m); pthread_mutex_init(m, &a); memset(PTR(A(0)), 0, 24); *(pthread_mutex_t **)PTR(A(0) + 8) = m; return 1; }
F(cs_enter) { pthread_mutex_lock(cs(c, A(0))); return 0; } F(cs_leave) { pthread_mutex_unlock(cs(c, A(0))); return 0; } F(cs_try) { return !pthread_mutex_trylock(cs(c, A(0))); } F(cs_del) { free(cs(c, A(0))); W64(c, A(0) + 8, 0); return 0; }
F(heap_alloc) { u32 p = guest_alloc(A(2), 0); if (p && A(1) & 8) memset(PTR(p), 0, A(2)); return p; } F(heap_free) { guest_free(A(2)); return 1; }
F(g_alloc) { u32 p = guest_alloc(A(1), 0); if (p && A(0) & 0x40) memset(PTR(p), 0, A(1)); return p; } F(g_free) { guest_free(A(0)); return 0; }
F(virt_alloc) { return A(0) ? A(0) : guest_pages(A(1)); }
F(virt_free) { return A(2) & 0x8000 ? guest_unpages(A(0)) : 1; }
F(virt_query); F(virt_query_ex) { c->r[4] += 4; u32 r = virt_query(c); c->r[4] -= 4; return r; }
F(virt_query) { u32 a = A(0) & ~0xfffu, p = A(1), at, size; memset(PTR(p), 0, 28); W32(c, p, a);
  const Module *m = owner(a); if (m) { at = m->base; size = (m->size + 0xfff) & ~0xfffu; } else if (!guest_range(a, &at, &size)) { W32(c, p + 12, 0x10000); W32(c, p + 16, 0x10000); W32(c, p + 20, 1); return 28; }
  W32(c, p + 4, at); W32(c, p + 8, 4); W32(c, p + 12, at + size - a); W32(c, p + 16, 0x1000); W32(c, p + 20, 4); W32(c, p + 24, m ? 0x1000000 : 0x20000); return 28; }
F(sysinfo) { u32 p = A(0); memset(PTR(p), 0, 36); W32(c, p + 4, 4096); W32(c, p + 8, 0x10000); W32(c, p + 12, 0x7ffeffff); W32(c, p + 16, 1); W32(c, p + 20, 1); W32(c, p + 24, 586); W32(c, p + 28, 0x10000); W16(c, p + 32, 15); return 0; }
F(version) { u32 p = A(0); W32(c, p + 4, 6); W32(c, p + 8, 1); W32(c, p + 12, 7601); W32(c, p + 16, 2); G[p + 20] = 0; return 1; }
F(memstat) { u32 p = A(0); W32(c, p, 32); W32(c, p + 4, 30); W32(c, p + 8, 0x7fffffff); W32(c, p + 12, 0x60000000); W32(c, p + 16, 0x7fffffff); W32(c, p + 20, 0x60000000); W32(c, p + 24, 0x7ffe0000); W32(c, p + 28, 0x60000000); return 0; }
F(startup) { memset(PTR(A(0)), 0, 68); W32(c, A(0), 68); return 0; }
F(module) { if (!A(0)) return 0x400000; const Module *m = module_named(STR(A(0))); if (m) return m->base; if (!strncasecmp(STR(A(0)), "kernel32", 8)) return 0x7e000001; if (!strncasecmp(STR(A(0)), "user32", 6)) return 0x7e000003; if (!strcasecmp(STR(A(0)), "d3d9.dll")) return 0x7e000002; if (!strcasecmp(STR(A(0)), "d3d9d.dll")) return 0; fprintf(stderr, "GetModuleHandle(%s)\n", STR(A(0))); return 0; }
F(modname) { const Module *m = A(0) ? owner(A(0)) : 0; char b[300]; snprintf(b, sizeof b, "E:\\DOW\\%s", m ? m->name : modules[0]->name); snprintf(STR(A(1)), A(2), "%s", b); return strlen(b); }
F(cmdline) { static u32 p; return p ? p : (p = guest_str(command_line)); }
F(outdbg) { fprintf(stderr, "[game] %s", STR(A(0))); return 0; }
void module_stop(Cpu *c, const Module *m);
F(freelib) { const Module *m = owner(A(0)); if (m && m->base == A(0)) module_stop(c, m); return 1; }
F(loadlib) { const Module *m = module_named(STR(A(0))); if (m) { module_start(c, m); return m->base; } if (strcasestr(STR(A(0)), "kernel32")) return 0x7e000001; if (strcasestr(STR(A(0)), "d3d9.dll")) return 0x7e000002; if (strcasestr(STR(A(0)), "gdi32")) return 0x7e000003; fprintf(stderr, "LoadLibrary(%s): not provided\n", STR(A(0))); last_error = 126; return 0; }
// Looks in the program's own export table first, then in the functions this runtime provides.
F(getproc) {
  u32 nm = A(1); if (nm < 0x10000) { fprintf(stderr, "GetProcAddress(#%u): not provided\n", nm); last_error = 127; return 0; }
  const Module *m = owner(A(0)); if (m) { u32 at = module_symbol(m, STR(nm)); if (!at) { fprintf(stderr, "GetProcAddress(%s, %s): absent\n", m->name, STR(nm)); last_error = 127; } return at; }
  u32 r = host_import(STR(nm)); fprintf(stderr, "GetProcAddress(%x, %s) = %x\n", A(0), STR(nm), r); if (!r) last_error = 127; return r;
}
// 0x406d1388 only tells a debugger a thread's name.
u32 cxx_raise(Cpu *c, u32 obj, u32 ti);
F(raise_) { if (A(0) == 0x406d1388) return 0; if (A(0) == 0xe06d7363) return cxx_raise(c, R32(c, A(3) + 4), R32(c, A(3) + 8)); die(c, "program raised exception %08x", A(0)); }
F(exitproc) { fprintf(stderr, "program called ExitProcess(%d)\n", A(0)); exit(A(0)); }
const Host win_imports[] = {
  {"GetSystemTimeAsFileTime", 4, filetime}, {"QueryPerformanceCounter", 4, qpc}, {"QueryPerformanceFrequency", 4, qpf}, {"GetTickCount", 0, ticks}, {"timeGetTime", 0, ticks}, {"timeBeginPeriod", 4, zero}, {"timeEndPeriod", 4, zero}, {"GetCurrentProcessId", 0, pid}, {"GetCurrentThreadId", 0, tid}, {"GetCurrentProcess", 0, one}, {"GetCurrentThread", 0, one},
  {"GetLastError", 0, get_err}, {"Sleep", 4, sleep_}, {"TlsAlloc", 0, tls_alloc}, {"TlsGetValue", 4, tls_get}, {"TlsSetValue", 8, tls_set}, {"TlsFree", 4, one}, {"InterlockedIncrement", 4, xinc}, {"InterlockedDecrement", 4, xdec}, {"InterlockedExchange", 8, xchg}, {"InterlockedExchangeAdd", 8, xadd}, {"InterlockedCompareExchange", 12, xcmp},
  {"InitializeCriticalSection", 4, cs_init}, {"InitializeCriticalSectionAndSpinCount", 8, cs_init}, {"EnterCriticalSection", 4, cs_enter}, {"LeaveCriticalSection", 4, cs_leave}, {"TryEnterCriticalSection", 4, cs_try}, {"DeleteCriticalSection", 4, cs_del},
  {"GetProcessHeap", 0, one}, {"HeapAlloc", 12, heap_alloc}, {"HeapFree", 12, heap_free}, {"GlobalAlloc", 8, g_alloc}, {"GlobalFree", 4, g_free}, {"GlobalLock", 4, ident}, {"GlobalUnlock", 4, one}, {"LocalAlloc", 8, g_alloc}, {"LocalFree", 4, g_free}, {"VirtualAlloc", 16, virt_alloc}, {"VirtualFree", 12, virt_free}, {"VirtualQuery", 12, virt_query}, {"VirtualQueryEx", 16, virt_query_ex},
  {"GetSystemInfo", 4, sysinfo}, {"GetVersionExA", 4, version}, {"GlobalMemoryStatus", 4, memstat}, {"GetStartupInfoA", 4, startup}, {"GetModuleHandleA", 4, module}, {"GetModuleFileNameA", 12, modname}, {"GetCommandLineA", 0, cmdline}, {"OutputDebugStringA", 4, outdbg}, {"LoadLibraryA", 4, loadlib}, {"FreeLibrary", 4, freelib}, {"GetProcAddress", 8, getproc}, {"ExitProcess", 4, exitproc}, {"RaiseException", 16, raise_},
  {"SetUnhandledExceptionFilter", 4, zero}, {"IsDebuggerPresent", 0, zero}, {"SetErrorMode", 4, zero}, {0}};
