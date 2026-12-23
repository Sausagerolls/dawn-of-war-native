// What the translator emits for each program or library.
#pragma once
#include "x86.h"
typedef struct { u32 addr; void (*fn)(Cpu *); } Entry;       // guest address -> translated function, sorted
typedef struct { u32 at; const char *name; } Symbol;         // import: address slot; export: address
typedef struct { u32 handler, info; } EhInfo;                // exception handler stub -> FuncInfo
typedef struct { const char *name; /* file name in lower case */ u32 base, size, entry; const Entry *table; unsigned table_len; const EhInfo *eh; unsigned eh_len; const Symbol *imports, *exports; const u32 *slots; /* pairs: address, .NET function to store there */ } Module;
I void (*find(const Module *m, u32 a))(Cpu *) { unsigned lo = 0, hi = m->table_len; while (lo < hi) { unsigned k = (lo + hi) / 2; if (m->table[k].addr < a) lo = k + 1; else hi = k; } return lo < m->table_len && m->table[lo].addr == a ? m->table[lo].fn : 0; }
