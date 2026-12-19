/* Substitute header for building main.c natively on Linux (build-native.sh) */
#ifndef COMPAT_UK_PLAT_TIME_H
#define COMPAT_UK_PLAT_TIME_H
#include <time.h>
typedef long long __nsec;
static inline __nsec ukplat_monotonic_clock(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (__nsec)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}
#endif
