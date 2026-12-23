// Host side of the runtime: guest memory, imports and calls into guest code.
#pragma once
#include "table.h"
#include <stddef.h>
extern const Module *const modules[]; extern const unsigned module_len;
extern u8 *G;                                   // host address of guest address 0
extern __thread Cpu *cpu;
#define A(n) R32(c, c->r[4] + 4 + 4 * (n))      // nth stack argument inside an import
#define PTR(a) ((void *)(G + (a)))
#define STR(a) ((char *)(G + (a)))
typedef struct { const char *name; int pop; u32 (*fn)(Cpu *); } Host;   // pop: argument bytes the callee removes
u32 guest_alloc(u32 size, u32 align); void guest_free(u32 p); u32 guest_size(u32 p); u32 guest_pages(u32 size);
int guest_range(u32 a, u32 *at, u32 *size); int guest_unpages(u32 at);
u32 guest_str(const char *s);
u32 call_guest(Cpu *c, u32 fn, int n, const u32 *args);
u32 host_import(const char *name);              // guest address for an import, 0 if unknown
void die(Cpu *c, const char *fmt, ...) __attribute__((noreturn));
extern const Host crt_imports[], win_imports[], sys_imports[], stdio_imports[], misc_imports[], user_imports[], d3d_imports[], lib_imports[], sound_imports[], gdi_imports[], more_imports[], dow_imports[], steam_imports[];
extern const char *game_dir;
extern char program_path[256], command_line[512];  // as the game sees them
extern u32 image_size;
const Module *owner(u32 a);                     // the module an address lies in, or 0
const Module *module_named(const char *name);   // by file name, with or without folder and ".dll"
u32 module_symbol(const Module *m, const char *name);
void module_start(Cpu *c, const Module *m);     // runs a library's start-up code, and first that of the libraries it needs
