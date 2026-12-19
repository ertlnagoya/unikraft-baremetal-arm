/* SPDX-License-Identifier: GPL-2.0 */
/* Minimal <linux/sockios.h> for building dnsmasq on Unikraft.
 * musl already defines the SIOCGIFxxx/SIOCSIFxxx request codes in
 * <sys/ioctl.h> (bits/ioctl.h), so this header only needs to make sure
 * they are visible. Note that Unikraft/lwIP does NOT implement these
 * ioctls at runtime (lwip_ioctl handles FIONREAD/FIONBIO only); the
 * patches in ../../../patches deal with that.
 */
#ifndef _UK_SHIM_LINUX_SOCKIOS_H
#define _UK_SHIM_LINUX_SOCKIOS_H

#include <sys/ioctl.h>

#endif /* _UK_SHIM_LINUX_SOCKIOS_H */
