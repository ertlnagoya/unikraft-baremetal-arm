/* SPDX-License-Identifier: GPL-2.0
 *
 * netlink_shim.c — Unikraft replacement for dnsmasq's src/netlink.c
 *
 * Why this file exists:
 *   dnsmasq's Linux backend (HAVE_LINUX_NETWORK) enumerates interfaces
 *   and watches address changes through an rtnetlink socket. Unikraft
 *   v0.21 cannot provide that: lib/posix-netlink is a protocol skeleton
 *   with no rtnetlink message support (no RTM_GETLINK/RTM_GETADDR), and
 *   lib-musl ships no <linux/rtnetlink.h>. Instead of porting rtnetlink,
 *   this shim implements the three functions netlink.c exports by
 *   walking lwIP's netif list directly.
 *
 * Behavioural differences vs. real netlink (recorded as findings):
 *   - No address-change notifications: netlink_multicast() is a no-op,
 *     so dnsmasq never notices IP address changes after startup. For a
 *     unikernel with a static (DHCP-at-boot) address this is acceptable.
 *   - AF_INET6/AF_LOCAL/AF_UNSPEC enumerations report nothing (IPv6
 *     addresses, MAC addresses, ARP cache). DNS-only IPv4 operation
 *     does not depend on them.
 */

#include "dnsmasq.h"

#ifdef HAVE_LINUX_NETWORK

#include <lwip/netif.h>

char *netlink_init(void)
{
  /* dnsmasq polls daemon->netlinkfd in its main loop. Hand it a UDP
   * socket that never becomes readable instead of a netlink socket. */
  daemon->netlinkfd = socket(AF_INET, SOCK_DGRAM, 0);
  return "Unikraft: rtnetlink unavailable, using lwIP netif enumeration (static addresses only)";
}

void netlink_multicast(void)
{
  /* no rtnetlink events on Unikraft */
}

/* Used by the patched network.c:indextoname() — lwIP's SIOCGIFNAME
 * ioctl is not implemented, so map index->name via lwIP directly. */
int uk_netif_indextoname(int index, char *name)
{
  return netif_index_to_name((u8_t)index, name) != NULL;
}

int iface_enumerate(int family, void *parm, callback_t callback)
{
  struct netif *nif;

  if (family != AF_INET)
    return 1; /* AF_INET6 / AF_LOCAL / AF_UNSPEC: nothing to report */

  NETIF_FOREACH(nif)
    {
      struct in_addr addr, netmask, broadcast;
      char label[NETIF_NAMESIZE];

      addr.s_addr = ip4_addr_get_u32(netif_ip4_addr(nif));
      netmask.s_addr = ip4_addr_get_u32(netif_ip4_netmask(nif));
      broadcast.s_addr = addr.s_addr | ~netmask.s_addr;

      if (addr.s_addr == 0)
	continue; /* interface has no address yet */

      if (!netif_index_to_name(netif_get_index(nif), label))
	continue;

      if (!callback.af_inet(addr, netif_get_index(nif), label,
			    netmask, broadcast, parm))
	return 0;
    }

  return 1;
}

#endif /* HAVE_LINUX_NETWORK */
