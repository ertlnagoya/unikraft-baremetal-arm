/* SPDX-License-Identifier: GPL-2.0 */
/* Minimal <linux/version.h> for building dnsmasq on Unikraft.
 * Advertise a modern kernel; dnsmasq only uses this for feature probes
 * in code paths that are compiled out in the DNS-only configuration.
 */
#ifndef _UK_SHIM_LINUX_VERSION_H
#define _UK_SHIM_LINUX_VERSION_H

#define KERNEL_VERSION(a, b, c) (((a) << 16) + ((b) << 8) + (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(5, 15, 0)

#endif /* _UK_SHIM_LINUX_VERSION_H */
