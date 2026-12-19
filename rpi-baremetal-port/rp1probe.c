/* rp1probe.c — check the Pi 5 RP1 (southbridge behind PCIe) and Ethernet (GEM, PHY) from bare metal (P4)
 *
 * CONFIG_APPRPIHELLO_RP1PROBE. Use with pciex4_reset=0 added to tryboot.txt (the firmware hands over with the PCIe
 * link still up). Results are left at the top of RAM (include/ukresult.h) and read from Linux with pi-result.py and
 * pi-dump.py.
 *
 * Findings on 2026-10-24 (evidence/rp1probe-20261024.txt):
 *  - Through the Linux window (CPU 0x1f00000000 → PCIe 0), RP1 does not respond (the RC returns 0xdeaddead)
 *  - The firmware places the window at CPU 0x1c00000000 → PCIe 0x80000000, and the RP1 BAR is there too
 *  - The firmware inbound window is 64 GiB from PCIe 0. RP1 DMA refers to host memory as
 *    0x10_0000_0000 + physical address (DT dma-ranges), so the window is shifted to start at PCIe 0x10_0000_0000
 *  - The PHY responds after clearing the output disable of the GPIO 32 pad, turning on the Ethernet clock, and then releasing reset
 *  - Sent a DHCPDISCOVER with GEM and received an OFFER from the LAN DHCP server (TX/RX and DMA work)
 *
 * Addresses are based on the Linux pcie-brcmstb and macb definitions, the Raspberry Pi RP1 documentation, and values read under Linux
 * from /sys/bus/pci/devices/0002:01:00.0/resource1.
 */
#include <stdio.h>
#include <uk/arch/types.h>
#include <uk/sched.h>
#include <uk/arch/time.h>
#include <uk/plat/time.h>
#include <string.h>
#include <libfdt.h>
#include <uk/plat/common/bootinfo.h>
#include "ukresult.h"

#define RC_BASE		0x1000120000UL	/* BCM2712 PCIe RC (RP1 side) */
#define RP1_LINUX	0x1f00000000UL	/* Linux outbound window */
#define RP1_FW		0x1c00000000UL	/* firmware outbound window (RP1 BAR = PCIe 0x80000000) */

/* Addresses inside RP1 (offsets from BAR1) */
#define RP1_CLOCKS	0x18000
#define RP1_IO_BANK1	0xd4000		/* GPIO 28-33: STATUS and CTRL per pin */
#define RP1_RIO_BANK1	0xe4000		/* OUT 0x0, OE 0x4, IN 0x8. +0x2000 sets, +0x3000 clears */
#define RP1_PADS_BANK1	0xf4000
#define RP1_GEM		0x100000
#define RP1_ETH_CFG	0x104000

#define PHY_RESET_PIN	(32 - 28)	/* GPIO 32 (index 4 in bank 1), active low, 5 ms pulse (DT) */

/* GEM registers */
#define GEM_NCR		0x000
#define GEM_NCR_MPE	(1U << 4)
#define GEM_NSR		0x008
#define GEM_NSR_IDLE	(1U << 2)
#define GEM_MAN		0x034

static volatile __u32 *rc = (volatile __u32 *)RC_BASE;

#define RC_BAR2_HI	0x4038

static __u32 rc_rd_bar2_hi(void)
{
	return rc[RC_BAR2_HI / 4];
}

static void rc_set_bar2_hi(__u32 v)
{
	rc[RC_BAR2_HI / 4] = v;
	__asm__ __volatile__("dsb sy" ::: "memory");
}
static volatile __u32 *rp1 = (volatile __u32 *)RP1_FW;

static inline __u32 rp1_rd(unsigned long off)
{
	return rp1[off / 4];
}

static inline void rp1_wr(unsigned long off, __u32 v)
{
	rp1[off / 4] = v;
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static void dump_range(unsigned long base, unsigned long len)
{
	unsigned long o;

	for (o = 0; o < len; o += 4)
		ukdump_put(base + o, rp1_rd(base + o));
}

/* Copy the same ranges as read under Linux (same as tools/rp1dump.py) */
static void dump_rp1(void)
{
	static const unsigned short gem_regs[] = {
		0x000, 0x004, 0x008, 0x00c, 0x010, 0x014, 0x018, 0x01c, 0x020, 0x030,
		0x0fc, 0x280, 0x284, 0x4c8, 0x4d4,
	};
	unsigned int i;

	dump_range(0x00000, 0x10);
	dump_range(RP1_CLOCKS, 0x400);
	dump_range(RP1_IO_BANK1, 0x30);
	dump_range(RP1_RIO_BANK1, 0x10);
	dump_range(RP1_PADS_BANK1, 0x20);
	for (i = 0; i < sizeof(gem_regs) / sizeof(gem_regs[0]); i++)
		ukdump_put(RP1_GEM + gem_regs[i], rp1_rd(RP1_GEM + gem_regs[i]));
	dump_range(RP1_ETH_CFG, 0x40);
}

/* Read a PHY register via MDIO (clause 22). If there is no response, return with bit 31 set */
static __u32 mdio_read(int phy, int reg)
{
	int t;

	rp1_wr(RP1_GEM + GEM_MAN, (1U << 30) | (2U << 28) | ((__u32)phy << 23) |
				 ((__u32)reg << 18) | (2U << 16));
	for (t = 0; t < 1000000 && !(rp1_rd(RP1_GEM + GEM_NSR) & GEM_NSR_IDLE); t++)
		;
	return (rp1_rd(RP1_GEM + GEM_MAN) & 0xffff) | ((__u32)(t >= 1000000) << 31);
}

static void sleep_ms(unsigned long ms)
{
	uk_sched_thread_sleep(ms * (UKARCH_NSEC_PER_SEC / 1000));
}

/* ---- GEM TX/RX core (stage 1: before uknetdev, send a DHCP DISCOVER and receive an OFFER) ----
 *
 * - Descriptors use the 64-bit address format (DMACFG bit 30), 16 bytes each: address low (for RX, bit 0 is
 *   used, bit 1 is end of ring), status and length, address high, unused
 * - Host memory as seen from RP1 is 0x10_0000_0000 + physical address (DT rp1 dma-ranges; under Linux too
 *   TBQPH and RBQPH are 0x10). The firmware inbound window (RC_BAR2) is 64 GiB from PCIe 0, so
 *   like Linux it is shifted to start at PCIe 0x10_0000_0000 (RC_BAR2_CONFIG_HI = 0x10)
 * - PCIe is not coherent (no dma-coherent in DT), so descriptors and buffers are handed over / read after
 *   cleaning / invalidating the cache
 * - NCFGR uses the value under Linux (1000 Mbit/s full duplex) as is. DMACFG is the Linux value with the extended
 *   descriptors (bits 28 and 29, for timestamps) removed
 */
#define GEM_NCR_RE	(1U << 2)
#define GEM_NCR_TE	(1U << 3)
#define GEM_NCR_CLRSTAT	(1U << 5)
#define GEM_NCR_TSTART	(1U << 9)
#define GEM_NCFGR	0x004
#define GEM_USRIO	0x00c
#define GEM_DMACFG	0x010
#define GEM_TSR		0x014
#define GEM_RBQP	0x018
#define GEM_TBQP	0x01c
#define GEM_RSR		0x020
#define GEM_IDR		0x02c
#define GEM_SA1B	0x088
#define GEM_SA1T	0x08c
#define GEM_TBQPH	0x4c8
#define GEM_RBQPH	0x4d4

#define RX_N		16
#define RX_BUFSZ	2048
#define TX_N		2
#define DMA_OFFSET	0x1000000000UL

struct gem_desc {
	__u32 addr;
	__u32 ctrl;
	__u32 addrh;
	__u32 unused;
};

static struct gem_desc rx_ring[RX_N] __attribute__((aligned(64)));
static struct gem_desc tx_ring[TX_N] __attribute__((aligned(64)));
static __u8 rx_buf[RX_N][RX_BUFSZ] __attribute__((aligned(64)));
static __u8 tx_buf[2048] __attribute__((aligned(64)));

static void cache_clean(const void *p, unsigned long len)
{
	unsigned long a;

	for (a = (unsigned long)p & ~63UL; a < (unsigned long)p + len; a += 64)
		__asm__ __volatile__("dc cvac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static void cache_inval(const void *p, unsigned long len)
{
	unsigned long a;

	for (a = (unsigned long)p & ~63UL; a < (unsigned long)p + len; a += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static __u64 dma_addr(const void *p)
{
	return (unsigned long)p + DMA_OFFSET;	/* physical address = virtual address (identity mapping) */
}

static __u16 ip_csum(const __u8 *p, int len)
{
	__u32 sum = 0;
	int i;

	for (i = 0; i < len; i += 2)
		sum += (p[i] << 8) | p[i + 1];
	while (sum >> 16)
		sum = (sum & 0xffff) + (sum >> 16);
	return (__u16)~sum;
}

/* Build a DHCPDISCOVER (broadcast, also requesting a broadcast reply) in tx_buf and return its length */
static int build_dhcp_discover(const __u8 mac[6], __u32 xid)
{
	__u8 *f = tx_buf, *ip = f + 14, *udp = ip + 20, *bp = udp + 8;
	int bootp_len = 240 + 3 + 9 + 6 + 1, udp_len, ip_len, n;

	memset(f, 0, 342);
	memset(f, 0xff, 6);
	memcpy(f + 6, mac, 6);
	f[12] = 0x08; f[13] = 0x00;
	bp[0] = 1; bp[1] = 1; bp[2] = 6;			/* BOOTREQUEST, Ethernet */
	bp[4] = xid >> 24; bp[5] = xid >> 16; bp[6] = xid >> 8; bp[7] = xid;
	bp[10] = 0x80;						/* broadcast flag */
	memcpy(bp + 28, mac, 6);
	bp[236] = 99; bp[237] = 130; bp[238] = 83; bp[239] = 99;	/* magic cookie */
	bp[240] = 53; bp[241] = 1; bp[242] = 1;			/* DHCPDISCOVER */
	bp[243] = 61; bp[244] = 7; bp[245] = 1;			/* client identifier: type 1 + MAC */
	memcpy(bp + 246, mac, 6);
	bp[252] = 55; bp[253] = 4; bp[254] = 1; bp[255] = 3; bp[256] = 6; bp[257] = 51;	/* requested parameters */
	bp[258] = 255;
	udp_len = 8 + bootp_len;
	ip_len = 20 + udp_len;
	ip[0] = 0x45; ip[2] = ip_len >> 8; ip[3] = ip_len; ip[8] = 64; ip[9] = 17;
	memset(ip + 16, 0xff, 4);				/* 0.0.0.0 → 255.255.255.255 */
	n = ip_csum(ip, 20);
	ip[10] = n >> 8; ip[11] = n;
	udp[1] = 68; udp[3] = 67; udp[4] = udp_len >> 8; udp[5] = udp_len;	/* checksum 0 (none) */
	n = 14 + ip_len;
	return n < 60 ? 60 : n;
}

static int gem_get_mac(__u8 mac[6])
{
	struct ukplat_bootinfo *bi = ukplat_bootinfo_get();
	const void *dtb = bi ? (const void *)bi->dtb : NULL;
	const __u8 *p;
	int off, len;

	if (!dtb)
		return -1;
	off = fdt_path_offset(dtb, "/axi/pcie@1000120000/rp1/ethernet@100000");
	if (off < 0)
		return -2;
	p = fdt_getprop(dtb, off, "local-mac-address", &len);
	if (!p || len < 6)
		return -3;
	memcpy(mac, p, 6);
	return 0;
}

/* Stage 1. Assumes the PHY link is up */
static void gem_selftest(void)
{
	volatile __u32 *gem = rp1 + RP1_GEM / 4;
	__u8 mac[6];
	unsigned long i, rx_frames = 0, rx_bcast = 0, rx_offer = 0, offer_ip = 0, tx_done = 0;
	unsigned long rx_ucast = 0, rx_port68 = 0;
	int len, try, rc;
	__u32 xid = 0x756b7231;	/* "ukr1" */
	__nsec t0;

	rc = gem_get_mac(mac);
	ukresult_put("gem_mac_from_dt", rc == 0);
	if (rc)
		return;

	/* Set the inbound window, like Linux, to PCIe 0x10_0000_0000 → physical 0 */
	ukresult_put("rc_bar2_hi_before", rc_rd_bar2_hi());
	rc_set_bar2_hi(0x10);

	gem[GEM_NCR / 4] = 0;
	gem[GEM_NCR / 4] = GEM_NCR_CLRSTAT;
	gem[GEM_IDR / 4] = 0xffffffff;
	gem[GEM_TSR / 4] = 0xffffffff;
	gem[GEM_RSR / 4] = 0xffffffff;
	gem[GEM_NCFGR / 4] = 0x0156044a;
	gem[GEM_DMACFG / 4] = 0x40180f10;
	gem[GEM_USRIO / 4] = 0;
	gem[GEM_SA1B / 4] = mac[0] | mac[1] << 8 | mac[2] << 16 | (__u32)mac[3] << 24;
	gem[GEM_SA1T / 4] = mac[4] | mac[5] << 8;

	for (i = 0; i < RX_N; i++) {
		__u64 a = dma_addr(rx_buf[i]);

		rx_ring[i].addr = (__u32)a | (i == RX_N - 1 ? 2 : 0);
		rx_ring[i].ctrl = 0;
		rx_ring[i].addrh = a >> 32;
		rx_ring[i].unused = 0;
	}
	for (i = 0; i < TX_N; i++) {
		tx_ring[i].addr = 0;
		tx_ring[i].ctrl = (1U << 31) | (i == TX_N - 1 ? 1U << 30 : 0);	/* used */
		tx_ring[i].addrh = 0;
		tx_ring[i].unused = 0;
	}
	cache_clean(rx_ring, sizeof(rx_ring));
	cache_clean(tx_ring, sizeof(tx_ring));
	cache_inval(rx_buf, sizeof(rx_buf));
	gem[GEM_RBQPH / 4] = dma_addr(rx_ring) >> 32;
	gem[GEM_RBQP / 4] = (__u32)dma_addr(rx_ring);
	gem[GEM_TBQPH / 4] = dma_addr(tx_ring) >> 32;
	gem[GEM_TBQP / 4] = (__u32)dma_addr(tx_ring);
	gem[GEM_NCR / 4] = GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE;

	for (try = 0; try < 8 && !rx_offer; try++) {
		__u64 a = dma_addr(tx_buf);
		/* GEM advances to the next descriptor on every send, so alternate between 2. Keep the unused one marked as used */
		int ti = try % TX_N;

		len = build_dhcp_discover(mac, xid);
		cache_clean(tx_buf, len);
		tx_ring[ti ^ 1].ctrl = (1U << 31) | ((ti ^ 1) == TX_N - 1 ? 1U << 30 : 0);
		tx_ring[ti].addr = (__u32)a;
		tx_ring[ti].addrh = a >> 32;
		tx_ring[ti].ctrl = (__u32)len | (1U << 15) | (ti == TX_N - 1 ? 1U << 30 : 0);
		cache_clean(tx_ring, sizeof(tx_ring));
		gem[GEM_NCR / 4] = gem[GEM_NCR / 4] | GEM_NCR_TSTART;
		t0 = ukplat_monotonic_clock();
		while (ukplat_monotonic_clock() - t0 < UKARCH_NSEC_PER_SEC) {
			cache_inval(tx_ring, sizeof(tx_ring));
			if (tx_ring[ti].ctrl & (1U << 31)) {
				tx_done++;
				break;
			}
		}
		/* receive for 1 second */
		t0 = ukplat_monotonic_clock();
		while (ukplat_monotonic_clock() - t0 < UKARCH_NSEC_PER_SEC) {
			for (i = 0; i < RX_N; i++) {
				__u8 *b = rx_buf[i];
				int n;

				cache_inval(&rx_ring[i], sizeof(rx_ring[i]));
				if (!(rx_ring[i].addr & 1))
					continue;
				n = rx_ring[i].ctrl & 0x1fff;
				cache_inval(b, n);
				rx_frames++;
				if (b[0] == 0xff && b[1] == 0xff)
					rx_bcast++;
				else if (!(b[0] & 1))
					rx_ucast++;
				if (n > 38 && b[12] == 0x08 && b[13] == 0 && b[23] == 17 && b[36] == 0 && b[37] == 68)
					rx_port68++;
				/* Copy a summary of the first 32 frames: length, first 2 bytes of destination, type, IP protocol, UDP destination */
				if (rx_frames <= 32)
					ukdump_put(0xf0000 + rx_frames, (__u32)n << 16 | b[12] << 8 | b[13]),
					ukdump_put(0xf1000 + rx_frames, (__u32)b[0] << 24 | b[1] << 16 | b[23] << 8 | b[37]);
				/* IPv4, UDP, source 67, destination 68, BOOTREPLY, same xid */
				if (n > 14 + 20 + 8 + 240 && b[12] == 0x08 && b[13] == 0 && b[23] == 17 &&
				    b[34] == 0 && b[35] == 67 && b[36] == 0 && b[37] == 68 &&
				    b[42] == 2 && b[46] == (xid >> 24 & 0xff) && b[49] == (xid & 0xff)) {
					rx_offer++;
					offer_ip = (unsigned long)b[58] << 24 | b[59] << 16 | b[60] << 8 | b[61];
				}
				rx_ring[i].addr &= ~1U;	/* give back */
				cache_clean(&rx_ring[i], sizeof(rx_ring[i]));
			}
		}
	}
	ukresult_put("gem_tx_done", tx_done);
	ukresult_put("gem_tsr", gem[GEM_TSR / 4]);
	ukresult_put("gem_rsr", gem[GEM_RSR / 4]);
	ukresult_put("gem_rx_frames", rx_frames);
	ukresult_put("gem_rx_bcast", rx_bcast);
	ukresult_put("gem_rx_ucast", rx_ucast);
	ukresult_put("gem_rx_port68", rx_port68);
	ukresult_put("gem_rx_dhcp_offer", rx_offer);
	ukresult_put("gem_offer_ip", offer_ip);
	ukresult_put("gem_frames_tx_stat", gem[0x108 / 4]);	/* FRAMES_TXED_OK */
	ukresult_put("gem_frames_rx_stat", gem[0x158 / 4]);	/* FRAMES_RXED_OK */
	gem[GEM_NCR / 4] = GEM_NCR_MPE;	/* stop TX/RX */
}

void rp1probe_run(void)
{
	__u32 status = rc[0x4068 / 4], chip = 0, gem_mid = 0, ctrl;
	int phy, found = -1;

	ukresult_begin();
	ukresult_put("rc_id", rc[0]);
	ukresult_put("rc_status", status);
	ukresult_put("rc_win0_lo", rc[0x400c / 4]);
	ukresult_put("rc_win0_base_hi", rc[0x4080 / 4]);
	ukresult_put("rc_bar2_lo", rc[0x4034 / 4]);
	if ((status & 0x30) != 0x30) {	/* both PHY link and data link are required */
		ukresult_commit();
		return;
	}
	ukresult_put("linux_chip_id", ((volatile __u32 *)RP1_LINUX)[0]);
	chip = rp1_rd(0);
	gem_mid = rp1_rd(RP1_GEM + 0xfc);
	ukresult_put("rp1_chip_id", chip);
	ukresult_put("gem_mid", gem_mid);
	if (chip != 0x20001927 || gem_mid != 0x00070109) {
		ukresult_commit();
		return;
	}

	/* Copy the state before making changes */
	ukdump_begin();
	dump_rp1();

	/* Turn on RP1 clocks to match the values read under Linux (difference from the first copy on 2026-10-24).
	 * Turn on only those stopped on bare metal and running on Linux; do not stop those running:
	 *  - 0x18084: Linux 0x11000840, bare metal 0x01000000. Add bit 11 (ENABLE) and AUXSRC (0x40).
	 *    Apparently the Ethernet TX clock (125 MHz)
	 *  - 0x18158 (divider 50) and 0x18144 (Linux 0x10000800, bare metal 0): apparently the TSU clock
	 *  - 0x1833c, 0x18340: apparently a table of enable bits; only on Linux are bit 2 and bit 29 set
	 * bit 28 is taken to be status (read only) and not written. Names not checked against Linux clk-rp1
	 */
	rp1_wr(RP1_CLOCKS + 0x158, 0x32);
	rp1_wr(RP1_CLOCKS + 0x144, rp1_rd(RP1_CLOCKS + 0x144) | 0x800);
	rp1_wr(RP1_CLOCKS + 0x084, rp1_rd(RP1_CLOCKS + 0x084) | 0x840);
	rp1_wr(RP1_CLOCKS + 0x33c, rp1_rd(RP1_CLOCKS + 0x33c) | 0x4);
	rp1_wr(RP1_CLOCKS + 0x340, rp1_rd(RP1_CLOCKS + 0x340) | 0x20000000);
	sleep_ms(1);

	/* Release the PHY reset: clear the output disable of the GPIO 32 pad (bit 7, bare metal 0xd6, Linux 0x56),
	 * set it to RIO (function 5) as an output, drive L for 5 ms, then H
	 * (under Linux, CTRL was 0x85, and bit 4 was set in both RIO OUT and OE)
	 */
	rp1_wr(RP1_PADS_BANK1 + 4 + 4 * PHY_RESET_PIN,
	       rp1_rd(RP1_PADS_BANK1 + 4 + 4 * PHY_RESET_PIN) & ~0x80U);
	ctrl = rp1_rd(RP1_IO_BANK1 + 8 * PHY_RESET_PIN + 4);
	ukresult_put("gpio32_ctrl_before", ctrl);
	rp1_wr(RP1_RIO_BANK1 + 0x3000 + 0x0, 1U << PHY_RESET_PIN);	/* OUT low */
	rp1_wr(RP1_RIO_BANK1 + 0x2000 + 0x4, 1U << PHY_RESET_PIN);	/* set OE */
	rp1_wr(RP1_IO_BANK1 + 8 * PHY_RESET_PIN + 4, (ctrl & ~0x1fU) | 5);
	sleep_ms(5);
	rp1_wr(RP1_RIO_BANK1 + 0x2000 + 0x0, 1U << PHY_RESET_PIN);	/* OUT high (release reset) */
	sleep_ms(100);
	ukresult_put("gpio32_ctrl_after", rp1_rd(RP1_IO_BANK1 + 8 * PHY_RESET_PIN + 4));
	ukresult_put("rio1_out_oe_in", (rp1_rd(RP1_RIO_BANK1) & 0xff) |
		     (rp1_rd(RP1_RIO_BANK1 + 4) & 0xff) << 8 | (rp1_rd(RP1_RIO_BANK1 + 8) & 0xff) << 16);

	/* Read the PHY via MDIO. If address 1 (DT) does not respond, search 0-31 */
	rp1_wr(RP1_GEM + GEM_NCR, rp1_rd(RP1_GEM + GEM_NCR) | GEM_NCR_MPE);
	/* No response reads as 0xffff. A wait timeout (bit 31) is also treated as not found */
	if (mdio_read(1, 2) < 0xffff) {
		found = 1;
	} else {
		for (phy = 0; phy < 32; phy++)
			if (mdio_read(phy, 2) < 0xffff) {
				found = phy;
				break;
			}
	}
	ukresult_put("phy_addr", (unsigned long)(long)found);
	if (found >= 0) {
		ukresult_put("phy_id1", mdio_read(found, 2));
		ukresult_put("phy_id2", mdio_read(found, 3));
		ukresult_put("phy_bmcr", mdio_read(found, 0));
		ukresult_put("phy_bmsr", mdio_read(found, 1));
	}
	if (found >= 0) {
		/* Restart auto-negotiation (BMCR bits 12 and 9), and wait up to 8 s for link (BMSR bit 2) */
		__nsec t0 = ukplat_monotonic_clock();
		__u32 bmsr = 0;

		rp1_wr(RP1_GEM + GEM_MAN, (1U << 30) | (1U << 28) | ((__u32)found << 23) |
					 (0U << 18) | (2U << 16) | 0x1340);
		while (!(rp1_rd(RP1_GEM + GEM_NSR) & GEM_NSR_IDLE))
			;
		while (ukplat_monotonic_clock() - t0 < 8 * UKARCH_NSEC_PER_SEC) {
			sleep_ms(100);
			mdio_read(found, 1);
			bmsr = mdio_read(found, 1);
			if (bmsr & (1U << 2))
				break;
		}
		ukresult_put("phy_bmsr_link", bmsr);
		ukresult_put("phy_link_ms", (ukplat_monotonic_clock() - t0) / 1000000);
		ukresult_put("phy_stat1000", mdio_read(found, 10));
		if (bmsr & (1U << 2))
			gem_selftest();
	}
	/* Also copy the state after making changes (separator 0xfffff: 0xdeadbeef) */
	ukdump_put(0xfffff, 0xdeadbeef);
	dump_rp1();
	printf("RP1: chip_id=0x%08x gem_mid=0x%08x phy_addr=%d\n", chip, gem_mid, found);
	ukresult_commit();
	ukdump_commit();
}
