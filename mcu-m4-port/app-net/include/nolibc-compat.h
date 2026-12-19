/* SPDX-License-Identifier: BSD-3-Clause */
/* What ../rpi-net-port/main.c and lwIP's <netinet/tcp.h> expect from a full
 * C library (musl on the Pi) but nolibc lacks. Included before every source
 * of this application with -include, so main.c stays unchanged
 */
#ifndef __APPRPINET_NOLIBC_COMPAT_H__
#define __APPRPINET_NOLIBC_COMPAT_H__

#include <sys/types.h>

/* BSD types used by <netinet/tcp.h> */
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;

/* Byte order macros tested by <netinet/tcp.h> */
#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN	__ORDER_LITTLE_ENDIAN__
#define BIG_ENDIAN	__ORDER_BIG_ENDIAN__
#define BYTE_ORDER	__BYTE_ORDER__
#endif

void perror(const char *s);
int strncasecmp(const char *s1, const char *s2, size_t n);
char *strcasestr(const char *haystack, const char *needle);

#endif /* __APPRPINET_NOLIBC_COMPAT_H__ */
