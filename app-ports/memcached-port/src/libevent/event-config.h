/*
 * event-config.h — manually written for Unikraft v0.21 + lib-musl + lib-lwip,
 * replacing the autoconf-generated file from libevent's `./configure`.
 *
 * Baseline: poll backend, no SSL, no devpoll/epoll/kqueue/iocp,
 * no DNS, no HTTP, no RPC. pthread enabled. Linux-like POSIX target.
 */
#ifndef EVENT2_EVENT_CONFIG_H_INCLUDED_
#define EVENT2_EVENT_CONFIG_H_INCLUDED_

/* === Detected platform features (musl POSIX) === */
#define EVENT__HAVE_POLL 1
#define EVENT__HAVE_POLL_H 1
/* select.c is excluded from the source list — leave EVENT__HAVE_SELECT off so
 * event.c's eventops table doesn't reference an undefined `selectops`. */
/* #undef EVENT__HAVE_SELECT */
#define EVENT__HAVE_SETFD 1
#define EVENT__HAVE_FD_MASK 1
#define EVENT__HAVE_PIPE 1
/* #undef EVENT__HAVE_PIPE2 */
/* #undef EVENT__HAVE_EVENTFD */
/* #undef EVENT__HAVE_TIMERFD */
#define EVENT__HAVE_SETSOCKOPT 1
#define EVENT__HAVE_GETADDRINFO 1
/* musl + lwip on Unikraft does not provide a working getifaddrs / struct ifaddrs.
 * Leave it off so libevent uses the fallback path. */
/* #undef EVENT__HAVE_GETIFADDRS */
/* #undef EVENT__HAVE_IFADDRS_H */
#define EVENT__HAVE_GETHOSTBYNAME 1
#define EVENT__HAVE_INET_NTOP 1
#define EVENT__HAVE_INET_PTON 1
#define EVENT__HAVE_GETTIMEOFDAY 1
#define EVENT__HAVE_CLOCK_GETTIME 1
#define EVENT__HAVE_NANOSLEEP 1
#define EVENT__HAVE_USLEEP 1
#define EVENT__HAVE_STRSEP 1
#define EVENT__HAVE_STRTOLL 1
#define EVENT__HAVE_STRTOK_R 1
#define EVENT__HAVE_STRSIGNAL 1
#define EVENT__HAVE_VASPRINTF 1
#define EVENT__HAVE_GETPID 1
#define EVENT__HAVE_FORK 1   /* presented by musl, but not used (no daemonize) */
#define EVENT__HAVE_GETUID 1
#define EVENT__HAVE_SETENV 1
#define EVENT__HAVE_UNSETENV 1
#define EVENT__HAVE_PUTENV 1

/* === Headers === */
#define EVENT__HAVE_FCNTL_H 1
#define EVENT__HAVE_INTTYPES_H 1
#define EVENT__HAVE_NETDB_H 1
#define EVENT__HAVE_NETINET_IN_H 1
#define EVENT__HAVE_NETINET_TCP_H 1
#define EVENT__HAVE_SIGNAL_H 1
#define EVENT__HAVE_STDARG_H 1
#define EVENT__HAVE_STDDEF_H 1
#define EVENT__HAVE_STDINT_H 1
#define EVENT__HAVE_STDLIB_H 1
#define EVENT__HAVE_STRING_H 1
#define EVENT__HAVE_STRINGS_H 1
#define EVENT__HAVE_SYS_IOCTL_H 1
#define EVENT__HAVE_SYS_MMAN_H 1
#define EVENT__HAVE_SYS_PARAM_H 1
#define EVENT__HAVE_SYS_QUEUE_H 1
#define EVENT__HAVE_SYS_RANDOM_H 0
#define EVENT__HAVE_SYS_RESOURCE_H 1
#define EVENT__HAVE_SYS_SELECT_H 1
#define EVENT__HAVE_SYS_SOCKET_H 1
#define EVENT__HAVE_SYS_STAT_H 1
#define EVENT__HAVE_SYS_TIME_H 1
#define EVENT__HAVE_SYS_TYPES_H 1
#define EVENT__HAVE_SYS_UIO_H 1
#define EVENT__HAVE_SYS_UN_H 1
#define EVENT__HAVE_SYS_WAIT_H 1
#define EVENT__HAVE_TIME_H 1
#define EVENT__HAVE_UNISTD_H 1
#define EVENT__HAVE_ARPA_INET_H 1
#define EVENT__HAVE_ERRNO_H 1
#define EVENT__HAVE_AFUNIX_H 0

/* Endianness */
#define EVENT__HAVE_DECL_CTL_KERN 0
#define EVENT__HAVE_DECL_KERN_ARND 0
#define EVENT__HAVE_DECL_KERN_RANDOM 0

/* === Threading (pthread on musl) === */
#define EVENT__HAVE_PTHREADS 1
/* #undef EVENT__DISABLE_THREAD_SUPPORT */
#define EVENT__HAVE_PTHREAD_CONDATTR_SETCLOCK 1
#define EVENT__HAVE_PTHREAD_RWLOCK_INIT 1

/* === Backends — only poll === */
/* #undef EVENT__HAVE_EPOLL */
/* #undef EVENT__HAVE_EPOLL_CREATE1 */
/* #undef EVENT__HAVE_EPOLL_CTL */
/* #undef EVENT__HAVE_EVENT_PORTS */
/* #undef EVENT__HAVE_KQUEUE */
/* #undef EVENT__HAVE_DEVPOLL */
/* #undef EVENT__HAVE_WORKING_KQUEUE */

/* === Disabled features === */
/* #undef EVENT__HAVE_OPENSSL */
/* #undef EVENT__HAVE_MBEDTLS */

/* === Type sizes (aarch64 LP64) === */
#define EVENT__SIZEOF_INT 4
#define EVENT__SIZEOF_LONG 8
#define EVENT__SIZEOF_LONG_LONG 8
#define EVENT__SIZEOF_OFF_T 8
#define EVENT__SIZEOF_PID_T 4
#define EVENT__SIZEOF_PTHREAD_T 8
#define EVENT__SIZEOF_SHORT 2
#define EVENT__SIZEOF_SIZE_T 8
#define EVENT__SIZEOF_TIME_T 8
#define EVENT__SIZEOF_VOID_P 8
#define EVENT__SIZEOF_SOCKLEN_T 4
#define EVENT__SOCKLEN_T socklen_t

/* === Misc === */
#define EVENT__HAVE_SOCKADDR_IN6_LEN 0
#define EVENT__HAVE_STRUCT_IN6_ADDR 1
#define EVENT__HAVE_STRUCT_SOCKADDR_IN6 1
#define EVENT__HAVE_STRUCT_SOCKADDR_STORAGE 1
#define EVENT__HAVE_SA_FAMILY_T 1   /* musl provides sa_family_t in sys/socket.h */
#define EVENT__HAVE_TAILQFOREACH 1
#define EVENT__HAVE_TIMERADD 1
#define EVENT__HAVE_TIMERCLEAR 1
#define EVENT__HAVE_TIMERCMP 1
#define EVENT__HAVE_TIMERISSET 1
#define EVENT__HAVE_TIMES 0    /* not strictly needed; keep off */
#define EVENT__HAVE_UMASK 1
#define EVENT__HAVE_UNSETENV 1

/* Version */
#define EVENT__VERSION "2.1.12-stable-uk"
#define EVENT__NUMERIC_VERSION 0x02010c00
#define EVENT__PACKAGE "libevent"
#define EVENT__PACKAGE_NAME "libevent"
#define EVENT__PACKAGE_STRING "libevent 2.1.12-stable-uk"
#define EVENT__PACKAGE_TARNAME "libevent"
#define EVENT__PACKAGE_VERSION "2.1.12-stable-uk"
#define EVENT__PACKAGE_BUGREPORT "memcached-port"
#define EVENT__PACKAGE_URL ""

/* Compatibility shim — older libevent variants used these names. */
#define EVENT__DISABLE_DEBUG_MODE 1   /* disable debug instrumentation */
#define EVENT__HAVE_TIMERADD 1

#endif /* EVENT2_EVENT_CONFIG_H_INCLUDED_ */
