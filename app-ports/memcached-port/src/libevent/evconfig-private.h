/*
 * evconfig-private.h — minimal hand-crafted replacement
 *
 * libevent's autoconf normally generates this from evconfig-private.h.in.
 * It defines compiler/system feature macros that should NOT be exported to
 * applications (those go in event-config.h instead).
 *
 * For Unikraft + lib-musl + lib-lwip, we ensure _GNU_SOURCE is defined so
 * libevent's internal use of glibc/musl extensions (struct ucred, accept4,
 * etc.) is enabled. The Makefile.uk also passes -D_GNU_SOURCE on the cmd
 * line; we re-define it here defensively.
 */
#ifndef EVCONFIG_PRIVATE_H_INCLUDED_
#define EVCONFIG_PRIVATE_H_INCLUDED_

#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

/* Other AC_USE_SYSTEM_EXTENSIONS macros — leave undefined; musl handles
 * Linux feature exposure via _GNU_SOURCE alone. */

#endif /* EVCONFIG_PRIVATE_H_INCLUDED_ */
