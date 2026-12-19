/* Hand-written config.h for lighttpd 1.4.76 on Unikraft (aarch64, musl, lwip).
 *
 * Replaces the autoconf-generated header. Rules followed:
 *  - NEVER "#define HAVE_X 0" — omit instead (HAVE_X 0 trap).
 *  - poll() fdevent backend only: HAVE_POLL + HAVE_POLL_H, no epoll/kqueue.
 *  - No sendfile/splice: network_write falls back to writev + mmap.
 *  - No fork/setuid/chroot paths: HAVE_FORK / HAVE_GETUID / HAVE_CHROOT /
 *    HAVE_PWD_H omitted (single-process unikernel).
 *  - No PCRE / SSL / zlib / bzip2 / syslog / inotify / dlopen.
 */
#ifndef LIGHTTPD_UNIKRAFT_CONFIG_H
#define LIGHTTPD_UNIKRAFT_CONFIG_H

#define PACKAGE_NAME "lighttpd"
#define PACKAGE_VERSION "1.4.76"
#define LIGHTTPD_VERSION_ID ((1 << 16) | (4 << 8) | 76)
#define LIBRARY_DIR "/usr/lib/lighttpd"

/* --- headers (all present in musl) --- */
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRINGS_H 1
#define HAVE_UNISTD_H 1
#define HAVE_GETOPT_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_UIO_H 1
#define HAVE_SYS_MMAN_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_UN_H 1
#define HAVE_SYS_WAIT_H 1

/* --- Resource limits ---
 *
 * Without these two, the whole rlimit block of server.c is preprocessed away and lighttpd never
 * calls getrlimit(). srv->srvconf.max_fds then stays 0, server.c raises it to its minimum of 32,
 * and since max_conns <= max_fds/2, a configured max-connections of 32 silently becomes 16.
 * Unikraft allows 1024 open files. Its setrlimit() ignores the value but returns success, which
 * is all lighttpd checks.
 */
#define HAVE_SYS_RESOURCE_H 1
#define HAVE_GETRLIMIT 1

/* --- event backend: poll only --- */
#define HAVE_POLL 1
#define HAVE_POLL_H 1
#define HAVE_SYS_POLL_H 1

/* --- network / sockets --- */
#define HAVE_SOCKLEN_T 1
#define HAVE_INET_ATON 1
#define HAVE_INET_PTON 1
/* HAVE_IPV6 omitted: lwip is built IPv4-only */

/* --- file I/O --- */
#define HAVE_MMAP 1
#define HAVE_WRITEV 1
#define HAVE_PREAD 1
#define HAVE_PWRITE 1
#define HAVE_LSTAT 1
#define HAVE_MKOSTEMP 1
#define HAVE_D_TYPE 1
/* HAVE_SENDFILE / HAVE_SPLICE omitted: fall back to writev */

/* --- time --- */
#define HAVE_CLOCK_GETTIME 1
#define HAVE_GMTIME_R 1
#define HAVE_LOCALTIME_R 1
#define HAVE_TIMEGM 1
#define HAVE_STRUCT_TM_GMTOFF 1

/* --- libc misc --- */
#define HAVE_MEMCPY 1
#define HAVE_MEMSET 1
#define HAVE_MEMPCPY 1
#define HAVE_STRERROR_R 1
#define HAVE_SIGNAL 1
#define HAVE_SIGACTION 1
#define HAVE_SRANDOM 1
#define HAVE_JRAND48 1

#endif /* LIGHTTPD_UNIKRAFT_CONFIG_H */
