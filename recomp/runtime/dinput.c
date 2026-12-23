// DirectInput 8, as far as the games use it: one keyboard with buffered key events and key names. The mouse arrives as window messages.
#include "com.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#define F(n) static u32 n(Cpu *c)
#define M(n, args, f) {n, 4 * (args), f}
enum { INVALID = 0x80070057, NO_OBJECT = 0x80070002, NOT_ACQUIRED = 0x8007000c, OVERFLOWED = 1, NOT_HERE = 0x80004001, SIZE = 256 };
typedef struct { u8 key, down; u32 time, order; } Event;
static Event events[SIZE]; static unsigned head, tail; static u32 order; static u8 held[256]; static int acquired, lost;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static u32 now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
// `scan` is the set 1 scan code with bit 8 for extended keys. Repeats are dropped, as DirectInput does.
void dinput_key(u32 scan, int down) {
  u8 k = (scan & 0x7f) | (scan & 0x100 ? 0x80 : 0); if (!k) return;
  pthread_mutex_lock(&lock);
  if (held[k] != down) { held[k] = down; if (acquired) { if (tail - head == SIZE) { head++; lost = 1; } events[tail++ % SIZE] = (Event){k, down ? 0x80 : 0, now(), ++order}; } }
  pthread_mutex_unlock(&lock);
}
F(ok) { return 0; } F(not_here) { return NOT_HERE; } F(no_effect) { return INVALID; }
F(acquire) { pthread_mutex_lock(&lock); u32 was = acquired; if (!was) { acquired = 1; head = tail; lost = 0; } pthread_mutex_unlock(&lock); return was; }   // 1 = was acquired already
F(unacquire) { pthread_mutex_lock(&lock); u32 was = acquired; acquired = 0; pthread_mutex_unlock(&lock); return !was; }
F(state) { if (!acquired) return NOT_ACQUIRED; if (A(1) != 256) return INVALID; pthread_mutex_lock(&lock); for (int i = 0; i < 256; i++) ((u8 *)PTR(A(2)))[i] = held[i] ? 0x80 : 0; pthread_mutex_unlock(&lock); return 0; }
F(data) { // this, record size, records, count, flags (1 = leave the events in the buffer)
  if (!acquired) return NOT_ACQUIRED; u32 size = A(1), out = A(2), n = 0; if (size < 16) return INVALID;
  pthread_mutex_lock(&lock); u32 want = R32(c, A(3)); unsigned at = head;
  while (n < want && at != tail) { Event e = events[at++ % SIZE]; if (out) { u32 v[5] = {e.key, e.down, e.time, e.order, 0}; memcpy(PTR(out + n * size), v, size < 20 ? size : 20); } n++; }
  if (!(A(4) & 1)) head = at; u32 r = lost ? OVERFLOWED : 0; lost = 0; pthread_mutex_unlock(&lock); W32(c, A(3), n); return r;
}
static const char *name_of(u32 k) {
  static const char *const low[0x59] = {[1] = "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Backspace", "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "Enter", "Ctrl", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'", "`", "Shift", "\\", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "Right Shift", "Num *", "Alt", "Space", "Caps Lock",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "Num Lock", "Scroll Lock", "Num 7", "Num 8", "Num 9", "Num -", "Num 4", "Num 5", "Num 6", "Num +", "Num 1", "Num 2", "Num 3", "Num 0", "Num Del", [0x57] = "F11", "F12"};
  if (k < 0x59) return low[k];
  switch (k) { case 0x9c: return "Num Enter"; case 0x9d: return "Right Ctrl"; case 0xb5: return "Num /"; case 0xb7: return "Prnt Scrn"; case 0xb8: return "Right Alt"; case 0xc5: return "Pause"; case 0xc7: return "Home"; case 0xc8: return "Up"; case 0xc9: return "Page Up"; case 0xcb: return "Left"; case 0xcd: return "Right"; case 0xcf: return "End"; case 0xd0: return "Down"; case 0xd1: return "Page Down"; case 0xd2: return "Insert"; case 0xd3: return "Delete"; }
  return 0;
}
F(object) { // this, DIDEVICEOBJECTINSTANCEW, key, how (1 = by offset, 2 = by id with the key in bits 8 to 23)
  u32 k = A(3) == 2 ? A(2) >> 8 & 0xffff : A(2); const char *s = name_of(k); if (A(3) != 1 && A(3) != 2) return INVALID; if (!s) return NO_OBJECT;
  static const u32 key[4] = {0x55728220, 0x11cfd33c, 0x4544c7bf, 0x00005453}; u32 p = A(1); memcpy(PTR(p + 4), key, 16); W32(c, p + 20, k); W32(c, p + 24, k << 8 | 4); W32(c, p + 28, 0);
  u16 *w = (u16 *)PTR(p + 32); do *w++ = (u8)*s; while (*s++); return 0;
}
F(device_caps) { u32 p = A(1), n = R32(c, p); if (n < 24) return INVALID; memset(PTR(p + 4), 0, n - 4); W32(c, p + 4, 1); W32(c, p + 8, 0x413); W32(c, p + 16, 256); return 0; }
static const Host device_m[] = {
  M("InputDevice::QueryInterface", 3, com_query), M("InputDevice::AddRef", 1, com_addref), M("InputDevice::Release", 1, com_release), M("InputDevice::GetCapabilities", 2, device_caps), M("InputDevice::EnumObjects", 4, not_here), M("InputDevice::GetProperty", 3, not_here), M("InputDevice::SetProperty", 3, ok),
  M("InputDevice::Acquire", 1, acquire), M("InputDevice::Unacquire", 1, unacquire), M("InputDevice::GetDeviceState", 3, state), M("InputDevice::GetDeviceData", 5, data), M("InputDevice::SetDataFormat", 2, ok), M("InputDevice::SetEventNotification", 2, ok), M("InputDevice::SetCooperativeLevel", 3, ok), M("InputDevice::GetObjectInfo", 4, object),
  M("InputDevice::GetDeviceInfo", 2, not_here), M("InputDevice::RunControlPanel", 3, not_here), M("InputDevice::Initialize", 4, ok), M("InputDevice::CreateEffect", 5, no_effect), M("InputDevice::EnumEffects", 4, not_here), M("InputDevice::GetEffectInfo", 3, not_here), M("InputDevice::GetForceFeedbackState", 2, not_here), M("InputDevice::SendForceFeedbackCommand", 2, not_here),
  M("InputDevice::EnumCreatedEffectObjects", 4, not_here), M("InputDevice::Escape", 2, not_here), M("InputDevice::Poll", 1, ok), M("InputDevice::SendDeviceData", 5, not_here), M("InputDevice::EnumEffectsInFile", 5, not_here), M("InputDevice::WriteEffectToFile", 5, not_here), M("InputDevice::BuildActionMap", 4, not_here), M("InputDevice::SetActionMap", 4, not_here), M("InputDevice::GetImageInfo", 2, not_here), {0}};
F(create_device) { // this, GUID, result, outer
  static u32 vt; u32 g = R32(c, A(1)); if (g != 0x6f1d2b61) { fprintf(stderr, "DirectInput: device %08x not provided\n", g); W32(c, A(2), 0); return 0x80040154; }   // only GUID_SysKeyboard
  fprintf(stderr, "DirectInput keyboard created\n"); W32(c, A(2), com_new(device_m, &vt, 0)); return 0;
}
static const Host input_m[] = {
  M("DirectInput::QueryInterface", 3, com_query), M("DirectInput::AddRef", 1, com_addref), M("DirectInput::Release", 1, com_release), M("DirectInput::CreateDevice", 4, create_device), M("DirectInput::EnumDevices", 5, ok), M("DirectInput::GetDeviceStatus", 2, ok), M("DirectInput::RunControlPanel", 3, not_here), M("DirectInput::Initialize", 3, ok),
  M("DirectInput::FindDevice", 4, not_here), M("DirectInput::EnumDevicesBySemantics", 6, not_here), M("DirectInput::ConfigureDevices", 5, not_here), {0}};
u32 dinput_create(Cpu *c) { static u32 vt; W32(c, A(3), com_new(input_m, &vt, 0)); return 0; }
