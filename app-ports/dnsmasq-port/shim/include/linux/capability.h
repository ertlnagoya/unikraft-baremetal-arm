/* SPDX-License-Identifier: GPL-2.0 */
/* Minimal <linux/capability.h> for building dnsmasq on Unikraft.
 * lib-musl does not ship Linux kernel headers. dnsmasq only needs the
 * capget/capset user-space ABI types and a handful of CAP_* constants;
 * the syscalls themselves are unimplemented on Unikraft (fail with
 * ENOSYS at runtime, which dnsmasq's capability-probe path tolerates
 * as long as no capability is actually required, i.e. port > 1024).
 */
#ifndef _UK_SHIM_LINUX_CAPABILITY_H
#define _UK_SHIM_LINUX_CAPABILITY_H

#include <stdint.h>

/* NOTE: dnsmasq.h defines LINUX_CAPABILITY_VERSION_{1,2,3} itself right
 * after including this header, so only the ABI types and CAP_* numbers
 * are provided here. */
#define _LINUX_CAPABILITY_VERSION_1  0x19980330
#define _LINUX_CAPABILITY_VERSION_2  0x20071026
#define _LINUX_CAPABILITY_VERSION_3  0x20080522

typedef struct __user_cap_header_struct {
	uint32_t version;
	int pid;
} *cap_user_header_t;

typedef struct __user_cap_data_struct {
	uint32_t effective;
	uint32_t permitted;
	uint32_t inheritable;
} *cap_user_data_t;

#define CAP_CHOWN             0
#define CAP_SETGID            6
#define CAP_SETUID            7
#define CAP_NET_BIND_SERVICE 10
#define CAP_NET_ADMIN        12
#define CAP_NET_RAW          13

#endif /* _UK_SHIM_LINUX_CAPABILITY_H */
