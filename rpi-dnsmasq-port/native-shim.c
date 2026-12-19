/* native-shim.c — native build only (build-native.sh): dnsmasq-port's patch 0002 makes network.c call uk_netif_indextoname()
 * instead of the SIOCGIFNAME ioctl, which lwIP lacks; on Unikraft shim/netlink_shim.c gives it from lwIP's netif list. On Linux
 * glibc's if_indextoname() does the same */
#include <net/if.h>
#include <stddef.h>

int uk_netif_indextoname(int index, char *name)
{
	return if_indextoname((unsigned int)index, name) != NULL;
}
