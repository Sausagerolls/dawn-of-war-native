// COM objects whose methods are implemented by the host. Guest layout: vtable, reference count, host id.
#pragma once
#include "host.h"
u32 guest_fn(const Host *h);                              // guest-callable address for a host function
u32 com_new(const Host *methods, u32 *vtable, u32 id);    // methods end with a null name; vtable caches the built table
#define THIS A(0)
#define ID(p) R32(c, (p) + 8)
u32 com_addref(Cpu *c); u32 com_release(Cpu *c); u32 com_query(Cpu *c);
