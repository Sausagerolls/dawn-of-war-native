// A steady clock in nanoseconds, the same on Apple systems and Android.
#pragma once
#include <time.h>
#ifdef __APPLE__
static inline unsigned long long now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
#else
static inline unsigned long long now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
#endif
