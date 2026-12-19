/*
 * config.h — manually written for Unikraft v0.21 + lib-musl + lib-lwip + vendored libevent.
 * Replaces the autoconf-generated config.h from memcached's `./configure`.
 *
 * Baseline:
 *   - poll backend (lwip has no epoll/kqueue)
 *   - no SASL, no TLS, no extstore, no proxy
 *   - pthread enabled
 *   - text + binary protocols only
 */
#ifndef MEMCACHED_CONFIG_H
#define MEMCACHED_CONFIG_H

/* memcached headers (logger.h, util.h, memcached.h) reference `bool` before
 * any of them includes <stdbool.h> — autoconf-generated config.h normally
 * includes it via the AC_HEADER_STDBOOL macro. We do the same here. */
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/* Standard headers known to exist via musl */
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_UNISTD_H 1
#define HAVE_FCNTL_H 1
#define HAVE_SIGNAL_H 1
#define HAVE_NETDB_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_ARPA_INET_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_UN_H 1
#define HAVE_MALLOC_H 1
#define HAVE_LIMITS_H 1
/* #undef HAVE_DLFCN_H */
#define STDC_HEADERS 1

/* libc functions — autoconf convention: define to 1 if present, leave undefined
 * otherwise.  memcached uses `#if defined(HAVE_X)` (not `#if HAVE_X`), so
 * `#define HAVE_X 0` would still trigger the wrong branch. */
/* #undef HAVE_GETPAGESIZES */
/* #undef HAVE_MEMCNTL */
#define HAVE_MLOCKALL 1
#define HAVE_GETPAGESIZE 1
/* #undef HAVE_SETPPRIV */
#define HAVE_PIPE 1
/* #undef HAVE_PIPE2 */
/* #undef HAVE_ACCEPT4 */
#define HAVE_GETOPT_LONG 1
#define HAVE_SIGIGNORE 1
#define HAVE_GCC_ATOMICS 1
/* #undef HAVE_GCC_X86_SSE42 */   /* aarch64 */

/* libevent (vendored) */
#define HAVE_LIBEVENT 1

/* Threading */
#define ENABLE_PTHREAD 1

/* Disabled features (baseline) */
/* #undef ENABLE_SASL */
/* #undef ENABLE_SASL_PWDB */
/* #undef HAVE_TLS */
/* #undef ENABLE_EXTSTORE */
/* #undef PROXY */
/* #undef ENABLE_DTRACE */
/* #undef ENABLE_SECCOMP */

/* Restartable mode (uses mmap-backed slabs); left off */
/* #undef ENABLE_RESTART */

/* Linux-specific syscalls — leave undefined (autoconf convention).
 * memcached uses `#ifdef HAVE_X`, so `#define HAVE_X 0` would still trigger. */
/* #undef HAVE_PRCTL */
/* #undef HAVE_LINUX_TCP_H */
/* #undef HAVE_TCP_USER_TIMEOUT */
/* #undef HAVE_DROP_PRIVILEGES */

/* Endianness */
#define ENDIAN_LITTLE 1

/* Type sizes (aarch64 LP64) */
#define SIZEOF_INT 4
#define SIZEOF_LONG 8
#define SIZEOF_LONG_LONG 8
#define SIZEOF_VOID_P 8

/* Package version (used in `version` command output) */
#define PACKAGE "memcached"
#define PACKAGE_NAME "memcached"
#define PACKAGE_TARNAME "memcached"
#define PACKAGE_VERSION "1.6.30-uk"
#define PACKAGE_STRING "memcached 1.6.30-uk"
#define PACKAGE_BUGREPORT "memcached-port"
#define PACKAGE_URL ""
#define VERSION "1.6.30-uk"

#endif /* MEMCACHED_CONFIG_H */
