/* rp1gem.c — uknetdev driver for the Raspberry Pi 5 Ethernet (RP1 Cadence GEM, PHY BCM54213PE) (P4)
 *
 * CONFIG_APPRPINET_RP1GEM. Bare metal (KVM_VMM_RPI) only. Add pciex4_reset=0 to tryboot.txt so the firmware
 * hands over with the PCIe link still up. The steps were verified one by one with ../rpi-baremetal-port/rp1probe.c
 * (../rpi-net-port/README.md §3):
 *  1. RP1 is visible in the firmware's outbound window (CPU 0x1c00000000 -> PCIe 0x80000000)
 *  2. Enable the Ethernet TX and TSU clocks, clear the output disable on the pad of the PHY reset pin (GPIO 32),
 *     drive it low for 5 ms, then release reset. Find the PHY over MDIO, restart autonegotiation and wait for link
 *  3. RP1 DMA addresses host memory as 0x10_0000_0000 + physical address, so the RC inbound window (RC_BAR2) is
 *     shifted to start at PCIe 0x10_0000_0000
 *  4. PCIe is not coherent, so descriptors and buffers are cache-flushed/invalidated before handing over/reading
 *
 * Descriptors are 16 bytes, so 4 fit in one cache line. If the CPU rewrites one and flushes the line,
 * it overwrites what the GEM wrote to other descriptors in the same line (TX completion, received frames) with stale values
 * (2026-10-24: source TX that had stalled at 581080 bytes got 256 MiB through once this was avoided). Therefore,
 *  - RX: descriptors are returned to the GEM not one at a time but together after all 4 in the line are read
 *  - TX: the next one is not written until the GEM has finished sending the other descriptors in the same line (until all are used)
 *
 * Polling by default (lwIP creates a polling thread when RXQ_INTR is absent). With CONFIG_APPRPINET_RP1GEM_IRQ,
 * interrupts (RP1 MSI-X). Both TX and RX use static buffers for DMA and copy to/from netbufs. TX kicks
 * TSTART for each frame. The link negotiation result goes into NCFGR (the RGMII clock for 10/100 Mbit/s is not changed).
 */
#include <errno.h>
#include <string.h>
#include <libfdt.h>
#include <uk/alloc.h>
#include <uk/arch/time.h>
#include <uk/errptr.h>
#include <uk/essentials.h>
#include <uk/init.h>
#include <uk/netbuf.h>
#include <uk/netdev_driver.h>
#include <uk/plat/common/bootinfo.h>
#include <uk/plat/time.h>
#include <uk/print.h>
#include <uk/random/driver.h>
#if CONFIG_APPRPINET_RP1GEM_KICKER
#include <uk/sched.h>
#endif /* CONFIG_APPRPINET_RP1GEM_KICKER */
#if CONFIG_APPRPINET_RP1GEM_IRQ
#include <uk/intctlr.h>
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
#if CONFIG_APPRPINET_RESULT
#include "ukresult.h"
#endif /* CONFIG_APPRPINET_RESULT */

#define DRIVER_NAME	"rp1gem"

#define RC_BASE		0x1000120000UL	/* BCM2712 PCIe RC (RP1 side) */
#define RC_STATUS	0x4068		/* bit 4 PHY link, bit 5 data link */
#define RC_BAR2_HI	0x4038		/* upper part of the PCIe address of inbound window 2 */
#define RP1_BASE	0x1c00000000UL	/* firmware outbound window */
#define RP1_CHIP_ID	0x20001927

#define RP1_CLOCKS	0x18000
#define RP1_IO_BANK1	0xd4000
#define RP1_RIO_BANK1	0xe4000		/* OUT 0x0, OE 0x4. +0x2000 to set, +0x3000 to clear */
#define RP1_PADS_BANK1	0xf4000
#define RP1_GEM		0x100000
#define PHY_RESET_PIN	(32 - 28)

#define GEM_NCR		0x000
#define GEM_NCR_RE	(1U << 2)
#define GEM_NCR_TE	(1U << 3)
#define GEM_NCR_MPE	(1U << 4)
#define GEM_NCR_CLRSTAT	(1U << 5)
#define GEM_NCR_TSTART	(1U << 9)
#define GEM_NCFGR	0x004
#define GEM_NSR		0x008
#define GEM_NSR_IDLE	(1U << 2)
#define GEM_USRIO	0x00c
#define GEM_DMACFG	0x010
#define GEM_TSR		0x014
#define GEM_RBQP	0x018
#define GEM_TBQP	0x01c
#define GEM_RSR		0x020
#define GEM_IDR		0x02c
#define GEM_IMR		0x030	/* interrupt mask (1 = masked) */
#define GEM_MAN		0x034
#define GEM_SA1B	0x088
#define GEM_SA1T	0x08c
#define GEM_MID		0x0fc
#define GEM_TBQPH	0x4c8
#define GEM_RBQPH	0x4d4

/* 1000 Mbit/s, full duplex, strip FCS, MDC divider, etc. The value read under Linux (0x0156044a) with bit 3 (jumbo
 * frames) cleared: frames larger than the RX buffer (2048 bytes) span descriptors, which this driver does not handle
 */
#define GEM_NCFGR_VAL	0x01560442
/* 64-bit address descriptors, RX buffer 2048 bytes (0x20 × 64), no extended descriptors.
 * Also clears bit 11 (TX checksum generation, TXCOEN) of the Linux value (0x70180f10): lwIP fills checksums
 * in software, and if the GEM computes on top of that the value can be wrong (Linux macb zeroes the checksum
 * fields before sending). This was cleared on 2026-10-24, but that alone did not make DHCP work;
 * DHCP worked only after the RX length etc. were also fixed, so it was not verified whether this was the cause
 */
#define GEM_DMACFG_VAL	0x40200710
#define GEM_TSR_TGO	(1U << 3)	/* TX is running */
#define DESC_RX_SOF	(1U << 14)
#define DESC_RX_EOF	(1U << 15)

/* Number of RX descriptors. lib-lwip TX (uknetdev.c) retries without yielding until the TX ring has room, so with the cooperative
 * scheduler the RX thread cannot run meanwhile. With 64, descriptors ran out while nginx sent 1 MiB on 8 concurrent connections
 * and frames were dropped (2026-10-25; drops also with 256. Yielding on the TX side dropped TX bandwidth to 1/10)
 */
#define RX_N		CONFIG_APPRPINET_RP1GEM_RXN
#if CONFIG_APPRPINET_RP1GEM_TXSPLIT
/* Use TXD descriptors per frame (split the frame into TXD fragments). With one descriptor per frame, when the TX descriptor
 * wait (waiting for TX completion of the same cache line) was removed, TX completion marks were left scattered and the GEM TX position
 * stalled past descriptors not yet sent (README §4.3, descriptor ring dump). Splitting into 2 does not stall,
 * and needs no wait. The reason has not been verified (not line sharing: with 2, two frames fit in one line)
 */
#define TXD		CONFIG_APPRPINET_RP1GEM_TXD
#define TX_N		(CONFIG_APPRPINET_RP1GEM_TXFRAMES * TXD)
#define TXSPLIT		1
UK_CTASSERT(TXD >= 2 && TXD <= 4);
#else
#define TXSPLIT		0
#define TXD		1		/* number of descriptors used per frame */
#define TX_N		CONFIG_APPRPINET_RP1GEM_TXFRAMES
#endif /* CONFIG_APPRPINET_RP1GEM_TXSPLIT */
#define BUFSZ		2048
#define DMA_OFFSET	0x1000000000UL

#define DESC_RX_USED	(1U << 0)
#define DESC_RX_WRAP	(1U << 1)
/* RX word 0 bit 2: the GEM sets it when it put a time stamp in an extended descriptor (RP1GEM_HWTS). It must be cleared when the descriptor
 * is given back, or the GEM puts the next frame 4 bytes off (buffers are 2048-byte aligned, so clearing it is always harmless) */
#define DESC_RX_TSBIT	(1U << 2)
#define DESC_TX_USED	(1U << 31)
#define DESC_TX_WRAP	(1U << 30)
#define DESC_TX_LAST	(1U << 15)

/* TXTERM variant for diagnosis (0 if undefined) */
#if CONFIG_APPRPINET_RP1GEM_TXTERM_NOWRITE
#define TXTERM_NOWRITE	1
#else
#define TXTERM_NOWRITE	0
#endif

struct gem_desc {
	__u32 addr;
	__u32 ctrl;
	__u32 addrh;
	__u32 unused;
#if CONFIG_APPRPINET_RP1GEM_EXTBD
	__u32 ts1, ts2;		/* extended descriptor (DMACFG bits 28 and 29): 2 timestamp words. 24 bytes, same as Linux macb */
#endif /* CONFIG_APPRPINET_RP1GEM_EXTBD */
};

/* Number of descriptors in one cache line. The line is hard-coded as 64 bytes (Cortex-A76) */
#define DESC_PER_LINE	(64 / sizeof(struct gem_desc))
UK_CTASSERT(RX_N % DESC_PER_LINE == 0);
UK_CTASSERT(TX_N % DESC_PER_LINE == 0);

struct uk_netdev_rx_queue {
	uk_netdev_alloc_rxpkts alloc_rxpkts;
	void *alloc_rxpkts_argp;
	unsigned int next;
};

#if CONFIG_APPRPINET_RPIWDT
void rpiwdt_kick(void);		/* rpiwdt.c: extend the watchdog */
unsigned int rpiwdt_left(void);
#endif /* CONFIG_APPRPINET_RPIWDT */
#if CONFIG_APPRPINET_RPIRNG
unsigned long rpirng_count(void);	/* rpirng.c: number of words ukrandom has read (the 1 check word is not counted) */
#endif /* CONFIG_APPRPINET_RPIRNG */

struct uk_netdev_tx_queue {
	unsigned int next;
	int last;		/* last handed-over descriptor (-1 = none yet) */
};

struct rp1gem_dev {
	struct uk_netdev netdev;
	struct uk_hwaddr mac;
	int phy;
	struct uk_netdev_rx_queue rxq;
	struct uk_netdev_tx_queue txq;
};

static struct rp1gem_dev gemdev;

#if CONFIG_APPRPINET_RP1GEM_TXDUMP
#define TXH_N	16
static struct { __u32 i, tbqp_before, tsr_before; } txh[TXH_N];
static unsigned int txh_n;
static unsigned long txstall;
static int txdumped;
/* Consecutive tx_kick calls with the last descriptor unsent before dumping. In the interrupt build only the kicker thread
 * calls tx_kick during a stall (every CONFIG_APPRPINET_RP1GEM_KICKER ms), so 500 calls is about 1 s there
 */
#if CONFIG_APPRPINET_RP1GEM_KICKER
#define TXDUMP_AFTER	500
#else
#define TXDUMP_AFTER	100000
#endif
#endif /* CONFIG_APPRPINET_RP1GEM_TXDUMP */

/* State for diagnosis (there is no UART, so rp1gem_report() leaves it at the top of RAM) */
static struct {
	int registered;
	int start_rc;		/* 1 = start not yet called */
	unsigned long link_ms;
	int speed, duplex;	/* negotiation result (Mbit/s, 1 = full duplex) */
	__u32 bmsr;
	unsigned long bmsr_reads;	/* RP1GEM_LINK_ASYNC: link checks by the kicker thread */
	unsigned long tx_calls, rx_frames, tx_busy, rx_underrun;
	unsigned long tx_frames, tx_bytes, rx_bytes;	/* frames and bytes sent, bytes received (rp1gem_traffic) */
	unsigned long rx_bcast, rx_ucast_us, rx_ucast_other, rx_mcast, rx_dhcp, rx_dropped;
	unsigned long tx_rekick, tx_settle;	/* re-kicks: on polling/interrupt, right after TX (about to stop) */
	unsigned long tx_resync;	/* TBQP put back on the first unsent descriptor (TXRESYNC) */
	unsigned long kicker, kicker_seen, kicker_stale;	/* kicker: re-kicked, found unsent, same frame twice in a row */
	unsigned long kicker_rx, kicker_rx_lost, kicker_rx_stale;	/* kicker: RX frames left in the ring (rp1gem_kicker below) */
	unsigned long probe, probe_isr, probe_intstat, probe_pend, probe_act, probe_msix_odd;	/* diagnosing where interrupts are lost */
	__u32 probe_msix;	/* last MSIX_CFG(6) read */
	__u32 kick_tbqp, kick_last;	/* GEM TX position (descriptor index) at the last re-kick, and the last handed-over descriptor */
	__u32 last_tx_head;	/* type of the last frame sent, and the destination port if UDP */
	int desc_nc;		/* whether descriptors could be placed in non-cacheable memory (negative: reason for failure) */
	int irq_rc;		/* result of interrupt setup (1 = not used) */
	unsigned long irqs, irq_rx, irq_tx, irq_tubr;
	__u32 rp1_bar0, msix_cap;
	__u32 commclk_ns, commclk_rc_after, commclk_rp1_after;	/* CONFIG_APPRPINET_RP1GEM_COMMCLK */
} diag = { .start_rc = 1, .irq_rc = 1 };

/* Descriptors. If they cannot be placed in non-cacheable memory (nc_area, rp1gem_nc_setup), a static array (cacheable) */
#if CONFIG_APPRPINET_RP1GEM_LAT
/* Where a request's time goes on bare metal (CONFIG_APPRPINET_RP1GEM_LAT, ARM_NATIVE_BENCHMARK §1.6). Counted for TCP frames with a
 * payload only (requests in, answers out; pure ACKs are left out), so in-flight = data frames in - data frames out:
 *  - lat.area: the integral of in-flight over time (ns), updated at each data frame in recv and xmit. area / frames in = the mean time
 *    from the RX thread taking a request out of the ring to handing the answer to the GEM (Little's law)
 *  - lat.irq2rx: from the RX interrupt to the RX thread taking the first frame out after it
 *  - lat.stall: from handing a frame to the GEM to the re-kick that sends it when the GEM had stopped with it unsent (tx_kick), by
 *    caller: in RX processing (recv), in the interrupt, in the kicker thread
 * rp1gem_lat_get() gives the counters; the app's runner takes differences per second
 */
#include <uk/lcpu/except.h>
#include "rp1gem-lat.h"
static struct rp1gem_lat lat;
static __nsec lat_last, lat_irq_t, lat_xmit_t;
static int lat_kick_from;	/* 0 = recv, 1 = interrupt, 2 = kicker */

static int lat_tcp_data(const __u8 *b, size_t len)
{
	unsigned int ihl, tot, doff;

	if (len < 54 || b[12] != 0x08 || b[13] != 0x00 || (b[14] >> 4) != 4 || b[23] != 6)
		return 0;
	ihl = (b[14] & 0x0f) * 4;
	tot = (unsigned int)b[16] << 8 | b[17];
	if (14 + ihl + 20 > len)
		return 0;
	doff = (b[14 + ihl + 12] >> 4) * 4;
	return tot > ihl + doff;
}

static void lat_step(__nsec now, long d)
{
	if (lat_last)
		lat.area += (__u64)lat.inflight * (now - lat_last);
	lat_last = now;
	lat.inflight += d;
	if (lat.inflight < 0)
		lat.inflight = 0;
}

void rp1gem_lat_get(struct rp1gem_lat *l)
{
	unsigned long f = uk_lcpu_save_irqf();

	lat_step(ukplat_monotonic_clock(), 0);
	*l = lat;
	uk_lcpu_restore_irqf(f);
}
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */

#if CONFIG_APPRPINET_RP1GEM_TRACE
/* Per-frame trace (CONFIG_APPRPINET_RP1GEM_TRACE entries, ARM_NATIVE_BENCHMARK §1.7, 2026-11-05). Each event is 8 bytes: the low 32 bits
 * of ukplat_monotonic_clock() (ns), the peer's TCP port (0 if none), the kind and one byte of detail. Recording stops when full.
 * rp1gem_report() copies the trace to TR_ADDR (inside 0x1ff400000-0x1fff00000, freed by mem=8176M on the Pi's Linux and not used by
 * ukresult or ramlog) for pi-trace.py. Also: when an RX interrupt arrives, is the descriptor at the head of the ring already visible?
 * If not, wait up to 5 us for it (the order of RCOMP and the descriptor write-back over PCIe)
 */
#include <uk/lcpu/except.h>
#define TR_N		CONFIG_APPRPINET_RP1GEM_TRACE
#define TR_ADDR		0x1ff400000UL
#define TR_MAGIC	0x3145434152544b55UL	/* "UKTRACE1" */
enum { TR_IRQ_RX = 1, TR_IRQ_TX, TR_RX_DATA, TR_RX_OTHER, TR_TX_DATA, TR_TX_OTHER, TR_RX_REARM, TR_TX_REKICK, TR_KICK_RX };
struct tr_ent {
	__u32 t;
	__u16 port;
	__u8 kind, x;
};
static struct tr_ent tr[TR_N];
static unsigned long tr_n;
static unsigned long rcomp_seen, rcomp_late, rcomp_none;	/* RX interrupt: head visible / became visible within 5 us / not */
static __u64 rcomp_late_ns;

static void tr_put(unsigned int kind, unsigned int port, unsigned int x)
{
	unsigned long f = uk_lcpu_save_irqf();

	if (tr_n < TR_N) {
		struct tr_ent *e = &tr[tr_n++];

		e->t = (__u32)ukplat_monotonic_clock();
		e->port = port;
		e->kind = kind;
		e->x = x > 255 ? 255 : x;
	}
	uk_lcpu_restore_irqf(f);
}

/* the peer's TCP or UDP port (source for RX, destination for TX) and whether the frame carries payload */
static unsigned int tr_port(const __u8 *b, size_t len, int rx, int *data)
{
	unsigned int ihl, tot, doff;

	*data = 0;
	if (len < 42 || b[12] != 0x08 || b[13] != 0x00 || (b[14] >> 4) != 4 || (b[23] != 6 && b[23] != 17))
		return 0;
	ihl = (b[14] & 0x0f) * 4;
	if (14 + ihl + (b[23] == 6 ? 20 : 8) > len)
		return 0;
	tot = (unsigned int)b[16] << 8 | b[17];
	doff = b[23] == 6 ? (b[14 + ihl + 12] >> 4) * 4 : 8;
	*data = tot > ihl + doff;
	return rx ? ((unsigned int)b[14 + ihl] << 8 | b[15 + ihl]) : ((unsigned int)b[16 + ihl] << 8 | b[17 + ihl]);
}
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */

static struct gem_desc rx_ring_c[RX_N] __align(64);
static struct gem_desc tx_ring_c[TX_N] __align(64);
static struct gem_desc *rx_ring = rx_ring_c;
static struct gem_desc *tx_ring = tx_ring_c;
static int desc_nc;

/* 2 MiB static area. Aligned to 2 MiB within BSS, so it occupies one 2 MiB block of the page tables. At run time this
 * block is changed to Normal non-cacheable (MAIR NORMAL_NC) and the descriptors are placed there (this removes the problem of CPU flushes
 * overwriting descriptors written by the GEM)
 */
#define NC_SIZE		0x200000UL
static __u8 nc_area[NC_SIZE] __align(NC_SIZE);
static __u8 rx_buf[RX_N][BUFSZ] __align(64);
static __u8 tx_buf[TX_N / TXD][BUFSZ] __align(64);

static volatile __u32 *const pcie_rc = (volatile __u32 *)RC_BASE;
static volatile __u32 *const rp1 = (volatile __u32 *)RP1_BASE;

static inline __u32 rp1_rd(unsigned long off)
{
	return rp1[off / 4];
}

static inline void rp1_wr(unsigned long off, __u32 v)
{
	rp1[off / 4] = v;
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static void delay_ms(unsigned long ms)
{
	__nsec t0 = ukplat_monotonic_clock();

	while (ukplat_monotonic_clock() - t0 < ms * (UKARCH_NSEC_PER_SEC / 1000))
		;
}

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

/* Descriptor maintenance. In non-cacheable memory, only ordering is enforced */
static void desc_clean(const void *p, unsigned long len)
{
	if (desc_nc)
		__asm__ __volatile__("dsb sy" ::: "memory");
	else
		cache_clean(p, len);
}

static void desc_inval(const void *p, unsigned long len)
{
	if (desc_nc)
		__asm__ __volatile__("dsb sy" ::: "memory");
	else
		cache_inval(p, len);
}

/* Make the 2 MiB block of nc_area Normal non-cacheable in the page tables. Walk the tables from TTBR0_EL1 with 4 KiB granule, 48 bits
 * (TCR T0SZ = 16), and rewrite the 2 MiB block descriptor. The rewrite is break-before-make
 * (invalidate once, flush the TLB, then write the new value). Only nc_area uses this block, so no other
 * reads or writes happen while it is invalid.
 * With HAVE_PAGING, the same physical memory is also mapped in the direct map (DIRECTMAP_BASE + physical address, 1 GiB block, cacheable).
 * If that side stays cacheable, speculative reads and prefetches bring lines into the cache, and NC reads can return stale
 * values (mismatched attributes). In fact, when the TX descriptor wait was removed, TX completions written back by the GEM were
 * not visible to the CPU and TX stalled (2026-10-24, the 2141 and 22:54 runs). So on the direct map side too, that 1 GiB block is
 * split into a 2 MiB table and only the 2 MiB of nc_area is made NC. Finally the area is flushed and invalidated at both addresses
 */
#define DIRECTMAP_BASE	0x0000ff8000000000UL	/* arm64_bpt_l2_pt511 in rpi_bpt64.S */
#define PTE_ADDR_MASK	0x0000fffffffff000UL
#define PTE_ATTRIDX(i)	((__u64)(i) << 2)

static __u64 dm_split[512] __align(4096);	/* 2 MiB table splitting 1 GiB of the direct map */

/* Make the 2 MiB containing va NC. If L1 (1 GiB) is a block and split is non-NULL, split it into a table first.
 * Returns: 1 = changed, 0 = va is not mapped, negative = cannot walk
 */
static int nc_map_2m(unsigned long va, __u64 *split)
{
	unsigned long ttbr;
	__u64 *t, d;
	unsigned int i;

	__asm__ __volatile__("mrs %0, ttbr0_el1" : "=r" (ttbr));
	t = (__u64 *)(ttbr & PTE_ADDR_MASK);
	d = t[(va >> 39) & 511];		/* L0 (512 GiB) should be a table */
	if ((d & 3) == 0)
		return 0;
	if ((d & 3) != 3)
		return -3;
	t = (__u64 *)(d & PTE_ADDR_MASK);
	d = t[(va >> 30) & 511];		/* L1 (1 GiB) */
	if ((d & 3) == 0)
		return 0;
	if ((d & 3) == 1) {			/* 1 GiB block: split into a 2 MiB table with the same attributes */
		__u64 attr = d & ~0x0000ffffc0000000UL, base = d & 0x0000ffffc0000000UL;

		if (!split)
			return -4;
		for (i = 0; i < 512; i++)
			split[i] = attr | (base + ((__u64)i << 21));
		__asm__ __volatile__("dsb ishst" ::: "memory");
		t[(va >> 30) & 511] = 0;
		__asm__ __volatile__("dsb ishst\n\ttlbi vmalle1is\n\tdsb ish\n\tisb" ::: "memory");
		t[(va >> 30) & 511] = (unsigned long)split | 3;
		__asm__ __volatile__("dsb ishst\n\tisb" ::: "memory");
		t = split;
	} else {
		t = (__u64 *)(d & PTE_ADDR_MASK);
	}
	t = &t[(va >> 21) & 511];		/* L2 (2 MiB) */
	d = *t;
	if ((d & 3) != 1)
		return -5;			/* not a block */
	*t = 0;
	__asm__ __volatile__("dsb ishst\n\ttlbi vaae1is, %0\n\tdsb ish\n\tisb"
			     :: "r" (va >> 12) : "memory");
	*t = (d & ~PTE_ATTRIDX(7)) | PTE_ATTRIDX(3);	/* AttrIndx = 3 (NORMAL_NC) */
	__asm__ __volatile__("dsb ishst\n\tisb" ::: "memory");
	return 1;
}

static void nc_flush(unsigned long va)
{
	unsigned long a;

	for (a = va; a < va + NC_SIZE; a += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

/* Returns: 1 = made both the identity map and the direct map (if present) NC. Negative = failure (where) */
static int rp1gem_nc_setup(void)
{
	unsigned long va = (unsigned long)nc_area, tcr;
	int rc;

	if (va & (NC_SIZE - 1))
		return -1;			/* not 2 MiB aligned */
	__asm__ __volatile__("mrs %0, tcr_el1" : "=r" (tcr));
	if ((tcr & 0x3f) != 16 || ((tcr >> 14) & 3) != 0)
		return -2;			/* not 48 bits with 4 KiB granule */
	nc_flush(va);
	rc = nc_map_2m(va, NULL);		/* identity map (va = physical address) */
	if (rc != 1)
		return rc ? rc : -6;
	rc = nc_map_2m(DIRECTMAP_BASE + va, dm_split);	/* direct map (exists only with HAVE_PAGING) */
	if (rc < 0)
		return rc - 10;
	/* flush and invalidate once more at both addresses so no lines brought in by speculative reads before/after the change remain */
	nc_flush(va);
	if (rc == 1)
		nc_flush(DIRECTMAP_BASE + va);
	return 1;
}

static __u64 dma_addr(const void *p)
{
	return (unsigned long)p + DMA_OFFSET;	/* physical address = virtual address (identity map) */
}

/* MDIO (clause 22). No response gives 0xffff, wait timeout sets bit 31 */
static __u32 mdio_rw(int phy, int reg, int write, __u16 val)
{
	int t;

	rp1_wr(RP1_GEM + GEM_MAN, (1U << 30) | ((write ? 1U : 2U) << 28) | ((__u32)phy << 23) |
				 ((__u32)reg << 18) | (2U << 16) | val);
	for (t = 0; t < 1000000 && !(rp1_rd(RP1_GEM + GEM_NSR) & GEM_NSR_IDLE); t++)
		;
	return (rp1_rd(RP1_GEM + GEM_MAN) & 0xffff) | ((__u32)(t >= 1000000) << 31);
}

static int rp1gem_get_mac(struct uk_hwaddr *mac)
{
	struct ukplat_bootinfo *bi = ukplat_bootinfo_get();
	const void *dtb = bi ? (const void *)bi->dtb : NULL;
	const __u8 *p;
	int off, len;

	if (!dtb)
		return -ENODEV;
	off = fdt_path_offset(dtb, "/axi/pcie@1000120000/rp1/ethernet@100000");
	if (off < 0)
		return -ENODEV;
	p = fdt_getprop(dtb, off, "local-mac-address", &len);
	if (!p || len < UK_NETDEV_HWADDR_LEN)
		return -ENODEV;
	memcpy(mac->addr_bytes, p, UK_NETDEV_HWADDR_LEN);
	return 0;
}

#if CONFIG_APPRPINET_RP1GEM_LINK_ASYNC
static __nsec link_t0;
static int link_pending;
#endif /* CONFIG_APPRPINET_RP1GEM_LINK_ASYNC */

/* RP1 clocks, PHY reset, PHY autonegotiation. 0 if the link comes up */
static int rp1gem_phy_up(struct rp1gem_dev *d)
{
	__u32 ctrl, bmsr = 0;
	__nsec t0;
	int phy;

	/* match the values under Linux and enable only the clocks that are stopped (same as rp1probe.c) */
	rp1_wr(RP1_CLOCKS + 0x158, 0x32);
	rp1_wr(RP1_CLOCKS + 0x144, rp1_rd(RP1_CLOCKS + 0x144) | 0x800);
	rp1_wr(RP1_CLOCKS + 0x084, rp1_rd(RP1_CLOCKS + 0x084) | 0x840);
	rp1_wr(RP1_CLOCKS + 0x33c, rp1_rd(RP1_CLOCKS + 0x33c) | 0x4);
	rp1_wr(RP1_CLOCKS + 0x340, rp1_rd(RP1_CLOCKS + 0x340) | 0x20000000);
	delay_ms(1);

	rp1_wr(RP1_PADS_BANK1 + 4 + 4 * PHY_RESET_PIN,
	       rp1_rd(RP1_PADS_BANK1 + 4 + 4 * PHY_RESET_PIN) & ~0x80U);
	ctrl = rp1_rd(RP1_IO_BANK1 + 8 * PHY_RESET_PIN + 4);
	rp1_wr(RP1_RIO_BANK1 + 0x3000 + 0x0, 1U << PHY_RESET_PIN);
	rp1_wr(RP1_RIO_BANK1 + 0x2000 + 0x4, 1U << PHY_RESET_PIN);
	rp1_wr(RP1_IO_BANK1 + 8 * PHY_RESET_PIN + 4, (ctrl & ~0x1fU) | 5);
	delay_ms(5);
	rp1_wr(RP1_RIO_BANK1 + 0x2000 + 0x0, 1U << PHY_RESET_PIN);
	delay_ms(100);

	rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE);
	rp1_wr(RP1_GEM + GEM_NCFGR, GEM_NCFGR_VAL);
	d->phy = -1;
	for (phy = 1; phy < 33; phy++)	/* the DT says address 1. If not found, search 0-31 */
		if (mdio_rw(phy & 31, 2, 0, 0) < 0xffff) {
			d->phy = phy & 31;
			break;
		}
	if (d->phy < 0) {
		uk_pr_err(DRIVER_NAME ": PHY not found on MDIO\n");
		return -ENODEV;
	}
	uk_pr_info(DRIVER_NAME ": PHY %d id %04x:%04x\n", d->phy,
		   mdio_rw(d->phy, 2, 0, 0) & 0xffff, mdio_rw(d->phy, 3, 0, 0) & 0xffff);

	/* restart autonegotiation (BMCR: autoneg, restart, full duplex, 1000) and wait for link (BMSR bit 2) */
#if CONFIG_APPRPINET_RP1GEM_FORCE100 || CONFIG_APPRPINET_RP1GEM_FORCE10
	/* for diagnosis: remove the 1000BASE-T advertisement (reg 9 bits 8 and 9) and negotiate at 100 Mbit/s */
	mdio_rw(d->phy, 9, 1, (__u16)(mdio_rw(d->phy, 9, 0, 0) & ~0x300U));
#endif /* CONFIG_APPRPINET_RP1GEM_FORCE100 || CONFIG_APPRPINET_RP1GEM_FORCE10 */
#if CONFIG_APPRPINET_RP1GEM_FORCE10
	/* also remove the 100BASE-TX advertisement (reg 4 bits 7 and 8) and negotiate at 10 Mbit/s */
	mdio_rw(d->phy, 4, 1, (__u16)(mdio_rw(d->phy, 4, 0, 0) & ~0x180U));
#endif /* CONFIG_APPRPINET_RP1GEM_FORCE10 */
	mdio_rw(d->phy, 0, 1, 0x1340);
	t0 = ukplat_monotonic_clock();
#if CONFIG_APPRPINET_RP1GEM_LINK_ASYNC
	/* do not wait for the link (about 3 s, ARM_NATIVE_BENCHMARK §2.1): the rest of the boot goes on, and the kicker
	 * thread reports the link when it comes up. The MAC is set for 1000 Mbit/s full duplex (GEM_NCFGR_VAL), which is what
	 * the negotiation has given on this network; frames sent before the link are lost (lwIP retries) */
	link_t0 = t0;
	link_pending = 1;
	diag.speed = 1000;
	diag.duplex = 1;
	uk_pr_info(DRIVER_NAME ": autonegotiation started, not waiting for the link\n");
	return 0;
#endif /* CONFIG_APPRPINET_RP1GEM_LINK_ASYNC */
	while (ukplat_monotonic_clock() - t0 < 10 * UKARCH_NSEC_PER_SEC) {
		delay_ms(100);
#if CONFIG_APPRPINET_RPIWDT
		rpiwdt_kick();
#endif /* CONFIG_APPRPINET_RPIWDT */
		mdio_rw(d->phy, 1, 0, 0);	/* the link bit is latched, so read twice */
		bmsr = mdio_rw(d->phy, 1, 0, 0);
		if (bmsr & (1U << 2))
			break;
	}
	diag.bmsr = bmsr;
	diag.link_ms = (ukplat_monotonic_clock() - t0) / 1000000;
	if (!(bmsr & (1U << 2))) {
		uk_pr_err(DRIVER_NAME ": no link (BMSR %04x)\n", bmsr & 0xffff);
		return -ENETDOWN;
	}
	/* negotiation result: 1000BASE-T status (reg 10) and advertisement (reg 9), and the intersection of partner ability (reg 5) and advertisement (reg 4) */
	{
		__u32 st1000 = mdio_rw(d->phy, 10, 0, 0) & 0xffff, ad1000 = mdio_rw(d->phy, 9, 0, 0) & 0xffff;
		__u32 lpa = mdio_rw(d->phy, 5, 0, 0) & mdio_rw(d->phy, 4, 0, 0) & 0xffff;

		if ((st1000 & (1U << 11)) && (ad1000 & (1U << 9)))
			diag.speed = 1000, diag.duplex = 1;
		else if ((st1000 & (1U << 10)) && (ad1000 & (1U << 8)))
			diag.speed = 1000, diag.duplex = 0;
		else if (lpa & (1U << 8))
			diag.speed = 100, diag.duplex = 1;
		else if (lpa & (1U << 7))
			diag.speed = 100, diag.duplex = 0;
		else if (lpa & (1U << 6))
			diag.speed = 10, diag.duplex = 1;
		else
			diag.speed = 10, diag.duplex = 0;
	}
	uk_pr_info(DRIVER_NAME ": link up after %lu ms, %d Mbit/s %s duplex\n",
		   (unsigned long)((ukplat_monotonic_clock() - t0) / 1000000), diag.speed,
		   diag.duplex ? "full" : "half");
	return 0;
}

/* Set NCFGR to the negotiation result (bit 0 SPD: 100, bit 1 FD, bit 10 GBE: 1000). For 10/100 the RGMII TX
 * clock (on the RP1 clock side) would also need to change to 25/2.5 MHz, but that is not handled (only 1000 was verified)
 */
static __u32 rp1gem_ncfgr(void)
{
	__u32 v = GEM_NCFGR_VAL & ~((1U << 0) | (1U << 1) | (1U << 10));

	if (diag.speed == 1000)
		v |= 1U << 10;
	else if (diag.speed == 100)
		v |= 1U << 0;
	if (diag.duplex)
		v |= 1U << 1;
	return v;
}

static void rp1gem_rings_init(void)
{
	unsigned int i;

	for (i = 0; i < RX_N; i++) {
		__u64 a = dma_addr(rx_buf[i]);

		rx_ring[i].addr = (__u32)a | (i == RX_N - 1 ? DESC_RX_WRAP : 0);
		rx_ring[i].ctrl = 0;
		rx_ring[i].addrh = a >> 32;
		rx_ring[i].unused = 0;
	}
	for (i = 0; i < TX_N; i++) {
		__u64 a = dma_addr(tx_buf[i / TXD]);

		tx_ring[i].addr = (__u32)a;
		tx_ring[i].ctrl = DESC_TX_USED | (i == TX_N - 1 ? DESC_TX_WRAP : 0);
		tx_ring[i].addrh = a >> 32;
		tx_ring[i].unused = 0;
	}
	desc_clean(rx_ring, RX_N * sizeof(*rx_ring));
	desc_clean(tx_ring, TX_N * sizeof(*tx_ring));
	cache_inval(rx_buf, sizeof(rx_buf));
}

static int rp1gem_tx_kick(struct uk_netdev_tx_queue *q);

#if CONFIG_APPRPINET_RP1GEM_IRQ
/* ---- Interrupts (RP1 MSI-X -> BCM2712 MIP -> GIC) ----
 * Match the values of the RC, MIP0 and RP1 MSI-X table registers read under Linux (6.18, rp1 and pcie-brcmstb drivers)
 * (the values read are not saved in a file. The meaning of the addresses follows Linux pcie-brcmstb.c, irq-bcm2712-mip.c, rp1.c):
 *  - RC inbound window 3: PCIe 0xff_ffff_f000 (4 KiB), remapped via UBUS to CPU 0x10_0013_0000 (MIP0)
 *  - MIP0: all edge, passed to the host, masked to the VPU. MSI data n becomes GIC SPI 128 + n
 *  - RP1 MSI-X table entry n: address 0xff_ffff_f000, data n. Ethernet is RP1 interrupt 6
 *  - RP1 MSIX_CFG(6) (0x108000 + 0x008 + 4×6) = ENABLE | IACK_EN. On receiving an interrupt, set IACK to accept the next one
 * The firmware does not set the RC bus numbers (the RP1 config space cannot be read), so set them first
 */
#define RC_CFG_BUSNR		0x0018
#define RC_EXT_CFG_DATA		0x8000
#define RC_EXT_CFG_INDEX	0x9000
#define RC_BAR3_LO		0x403c
#define RC_BAR3_HI		0x4040
#define RC_UBUS_BAR3_REMAP_LO	0x40bc
#define RC_UBUS_BAR3_REMAP_HI	0x40c0
#define MIP0_BASE		0x1000130000UL
#define MIP_CFGL		0x20
#define MIP_CFGH		0x30
#define MIP_MASKL_HOST		0x40
#define MIP_MASKH_HOST		0x50
#define MIP_MASKL_VPU		0x60
#define MIP_MASKH_VPU		0x70
#define MSI_ADDR		0xfffffff000UL
#define MIP_SPI_BASE		128
#define RP1_ETH_IRQ		6
#define RP1_MSIX_CFG(n)		(0x108000 + 0x008 + 4 * (n))
#define RP1_REG_SET		0x800
#define MSIX_CFG_ENABLE		(1U << 0)
#define MSIX_CFG_IACK		(1U << 2)
#define MSIX_CFG_IACK_EN	(1U << 3)
#define RP1_BAR0_PCIE		0x80400000U	/* PCIe address to place BAR0 (right after the 4 MiB of BAR1) */
#define GEM_ISR			0x024
#define GEM_IER			0x028
#define GEM_INT_RCOMP		(1U << 1)
#define GEM_INT_TUBR		(1U << 3)	/* TX read a used descriptor and stopped */
#define GEM_INT_TCOMP		(1U << 7)

static volatile __u32 *const mip0 = (volatile __u32 *)MIP0_BASE;
/* RX interrupt: rx_intr_req is whether the user (lwIP) requested it with rxq_intr_enable. If requested, mask it on interrupt and
 * re-enable it when rx_one finds the ring empty (the uknetdev contract; same as virtio-net)
 */
static volatile int rx_intr_req;

static __u32 rp1_cfg_rd(unsigned int off)
{
	pcie_rc[RC_EXT_CFG_INDEX / 4] = 1U << 20;	/* bus 1, device 0, function 0 */
	__asm__ __volatile__("dsb sy" ::: "memory");
	return pcie_rc[(RC_EXT_CFG_DATA + (off & ~3U)) / 4];
}

static void rp1_cfg_wr(unsigned int off, __u32 v)
{
	pcie_rc[RC_EXT_CFG_INDEX / 4] = 1U << 20;
	__asm__ __volatile__("dsb sy" ::: "memory");
	pcie_rc[(RC_EXT_CFG_DATA + (off & ~3U)) / 4] = v;
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static int rp1gem_irq(void *arg)
{
	struct rp1gem_dev *d = arg;
	/* this GEM has IRQCOR (bit 23) of DCFG1 = 0, so status is not cleared by reading and is cleared by writing 1 (Linux macb's
	 * MACB_CAPS_ISR_CLEAR_ON_WRITE). Without clearing, the interrupt kept firing (2026-10-24, 55 million times in 120 seconds)
	 */
	__u32 isr = rp1_rd(RP1_GEM + GEM_ISR);

	/* re-reading until ISR is empty (as Linux macb does) was also tried, but RX interrupt losses did not decrease
	 * (2026-10-25, README §4.4 item 11)
	 */
	rp1_wr(RP1_GEM + GEM_ISR, isr);

	diag.irqs++;
#if CONFIG_APPRPINET_RP1GEM_TRACE
	if (!((isr & GEM_INT_RCOMP) && rx_intr_req)) {
		/* x: 1 = the last frame handed to the GEM is already sent (its descriptor is USED), 2 = not yet, 3 = none handed */
		int l = d->txq.last;

		if (l >= 0)
			desc_inval(&tx_ring[l], sizeof(tx_ring[l]));
		tr_put(TR_IRQ_TX, 0, l < 0 ? 3 : (tx_ring[l].ctrl & DESC_TX_USED) ? 1 : 2);
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
	if (isr & (GEM_INT_TCOMP | GEM_INT_TUBR)) {
		diag.irq_tx++;
		if (isr & GEM_INT_TUBR)
			diag.irq_tubr++;
#if CONFIG_APPRPINET_RP1GEM_LAT
		lat_kick_from = 1;
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
		rp1gem_tx_kick(&d->txq);
#if CONFIG_APPRPINET_RP1GEM_LAT
		lat_kick_from = 0;
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
	}
	/* while RCOMP is masked in IMR it still accumulates in the status, so it may be picked up along with a TCOMP interrupt.
	 * In that case rx_event is just issued once more, which is harmless (it helps prevent losses)
	 */
	if ((isr & GEM_INT_RCOMP) && rx_intr_req) {
		diag.irq_rx++;
#if CONFIG_APPRPINET_RP1GEM_TRACE
		{
			/* x: 1 = the head descriptor is already visible, 2 + (wait / 100 ns) = it became visible within 5 us, 0 = not */
			unsigned int h = d->rxq.next, x = 1;

			desc_inval(&rx_ring[h], sizeof(rx_ring[h]));
			if (rx_ring[h].addr & DESC_RX_USED) {
				rcomp_seen++;
			} else {
				__nsec t0 = ukplat_monotonic_clock(), w = 0;

				x = 0;
				while (w < 5000) {
					desc_inval(&rx_ring[h], sizeof(rx_ring[h]));
					w = ukplat_monotonic_clock() - t0;
					if (rx_ring[h].addr & DESC_RX_USED) {
						x = 2 + (unsigned int)(w / 100);
						break;
					}
				}
				if (x) {
					rcomp_late++;
					rcomp_late_ns += w;
				} else {
					rcomp_none++;
				}
			}
			tr_put(TR_IRQ_RX, 0, x);
		}
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
#if CONFIG_APPRPINET_RP1GEM_LAT
		if (!lat_irq_t)
			lat_irq_t = ukplat_monotonic_clock();
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
		rp1_wr(RP1_GEM + GEM_IDR, GEM_INT_RCOMP);	/* RX stays masked until lwIP finishes reading */
		uk_netdev_drv_rx_event(&d->netdev, 0);
	}
	rp1_wr(RP1_REG_SET + RP1_MSIX_CFG(RP1_ETH_IRQ), MSIX_CFG_IACK);	/* accept the next interrupt */
	return 1;
}

/* For diagnosis: when frames have remained for 2 ms or more although the RX interrupt is not masked, read each stage of the interrupt path
 * (GEM ISR -> RP1 INTSTATL -> GIC pending/active). Count where it is lost
 */
#if CONFIG_APPRPINET_RP1GEM_KICKER
#define RP1_INTSTATL		(0x108000 + 0x108)
#define GICD_BASE		0x107fff9000UL
#define GICD_ISPENDR(n)		(0x200 + 4 * (n))
#define GICD_ISACTIVER(n)	(0x300 + 4 * (n))
static volatile __u32 *const gicd = (volatile __u32 *)GICD_BASE;

static void rp1gem_irq_probe(void)
{
	unsigned int id = 32 + MIP_SPI_BASE + RP1_ETH_IRQ;

	diag.probe++;
	if (rp1_rd(RP1_GEM + GEM_ISR) & GEM_INT_RCOMP)
		diag.probe_isr++;		/* the GEM has set the RX flag */
	if (rp1_rd(RP1_INTSTATL) & (1U << RP1_ETH_IRQ))
		diag.probe_intstat++;		/* RP1 sees the interrupt line */
	if (gicd[GICD_ISPENDR(id / 32) / 4] & (1U << (id % 32)))
		diag.probe_pend++;		/* pending in the GIC */
	if (gicd[GICD_ISACTIVER(id / 32) / 4] & (1U << (id % 32)))
		diag.probe_act++;		/* still active in the GIC */
	diag.probe_msix = rp1_rd(RP1_MSIX_CFG(RP1_ETH_IRQ));
	if (diag.probe_msix != (MSIX_CFG_ENABLE | MSIX_CFG_IACK_EN))
		diag.probe_msix_odd++;		/* a form other than ENABLE and IACK_EN */
}
#endif /* CONFIG_APPRPINET_RP1GEM_KICKER */

static int rp1gem_rxq_intr_enable(struct uk_netdev *n __unused, struct uk_netdev_rx_queue *q)
{
	if (diag.irq_rc)
		return -ENOTSUP;
	rx_intr_req = 1;
	rp1_wr(RP1_GEM + GEM_IER, GEM_INT_RCOMP);
	/* if frames arrived before enabling, let the caller read them (uknetdev contract: return 1) */
	desc_inval(&rx_ring[q->next], sizeof(rx_ring[q->next]));
	return (rx_ring[q->next].addr & DESC_RX_USED) ? 1 : 0;
}

static int rp1gem_rxq_intr_disable(struct uk_netdev *n __unused,
				   struct uk_netdev_rx_queue *q __unused)
{
	rx_intr_req = 0;
	rp1_wr(RP1_GEM + GEM_IDR, GEM_INT_RCOMP);
	return 0;
}

/* 0 when ready. Failure is negative (where it failed). Called only once at registration (rp1gem_init). lwIP
 * reads whether interrupts are available with info_get before start, so on failure info_get reports no interrupts (polling)
 */
static int rp1gem_irq_setup(struct rp1gem_dev *d)
{
	struct uk_intctlr_irq irq = {
		.id = 32 + MIP_SPI_BASE + RP1_ETH_IRQ,	/* GIC INTID */
		.trigger = UK_INTCTLR_IRQ_TRIGGER_EDGE,
	};
	__u32 v, cap, table, bir;
	volatile __u32 *e;
	int rc;

	/* RC: inbound window 3 and its remap target */
	pcie_rc[RC_BAR3_LO / 4] = (__u32)MSI_ADDR | 0x1c;	/* 4 KiB */
	pcie_rc[RC_BAR3_HI / 4] = MSI_ADDR >> 32;
	pcie_rc[RC_UBUS_BAR3_REMAP_LO / 4] = (__u32)MIP0_BASE | 1;
	pcie_rc[RC_UBUS_BAR3_REMAP_HI / 4] = MIP0_BASE >> 32;
	/* MIP0 */
	mip0[MIP_CFGL / 4] = 0xffffffff;
	mip0[MIP_CFGH / 4] = 0xffffffff;
	mip0[MIP_MASKL_VPU / 4] = 0xffffffff;
	mip0[MIP_MASKH_VPU / 4] = 0xffffffff;
	mip0[MIP_MASKL_HOST / 4] = 0;
	mip0[MIP_MASKH_HOST / 4] = 0;
	__asm__ __volatile__("dsb sy" ::: "memory");

	/* set the RC bus numbers (primary 0, secondary 1, subordinate 1) so the RP1 config space can be read */
	pcie_rc[RC_CFG_BUSNR / 4] = (pcie_rc[RC_CFG_BUSNR / 4] & 0xff000000) | 0x00010100;
	__asm__ __volatile__("dsb sy" ::: "memory");
	if ((rp1_cfg_rd(0) & 0xffff) != 0x1de4)
		return -1;
#if CONFIG_APPRPINET_RP1GEM_COMMCLK
	/* PCIe Common Clock Configuration (Link Control bit 6) on both ends of the RP1 link, then retrain the link from the RC (bit 5), as
	 * Linux's pcie_aspm does at boot (ARM_NATIVE_BENCHMARK §1.7: under Linux both ends read 0x0042, here the firmware leaves 0x0000).
	 * Wait until Link Training (Link Status bit 11) clears and RP1's config space answers again, at most 100 ms
	 */
	{
		unsigned int rc_cap, rp_cap;
		__nsec t0;

		rc_cap = pcie_rc[0x34 / 4] & 0xfc;
		while (rc_cap && ((pcie_rc[rc_cap / 4] & 0xff) != 0x10))
			rc_cap = (pcie_rc[rc_cap / 4] >> 8) & 0xfc;
		rp_cap = rp1_cfg_rd(0x34) & 0xfc;
		while (rp_cap && ((rp1_cfg_rd(rp_cap) & 0xff) != 0x10))
			rp_cap = (rp1_cfg_rd(rp_cap) >> 8) & 0xfc;
		if (rc_cap && rp_cap) {
			rp1_cfg_wr(rp_cap + 0x10, (rp1_cfg_rd(rp_cap + 0x10) & 0xffff) | (1U << 6));
			pcie_rc[(rc_cap + 0x10) / 4] = (pcie_rc[(rc_cap + 0x10) / 4] & 0xffff) | (1U << 6);
			__asm__ __volatile__("dsb sy" ::: "memory");
			pcie_rc[(rc_cap + 0x10) / 4] = (pcie_rc[(rc_cap + 0x10) / 4] & 0xffff) | (1U << 6) | (1U << 5);
			__asm__ __volatile__("dsb sy" ::: "memory");
			t0 = ukplat_monotonic_clock();
			while ((pcie_rc[(rc_cap + 0x10) / 4] & (1U << 27)) &&
			       ukplat_monotonic_clock() - t0 < 100 * (UKARCH_NSEC_PER_SEC / 1000))
				;
			/* brcmstb PCIE_MISC_PCIE_STATUS (0x4068): PHY link up (bit 4) and data link active (bit 5) before touching RP1 again */
			while ((pcie_rc[RC_STATUS / 4] & 0x30) != 0x30 &&
			       ukplat_monotonic_clock() - t0 < 100 * (UKARCH_NSEC_PER_SEC / 1000))
				;
			while ((rp1_cfg_rd(0) & 0xffff) != 0x1de4 &&
			       ukplat_monotonic_clock() - t0 < 100 * (UKARCH_NSEC_PER_SEC / 1000))
				;
			diag.commclk_ns = (__u32)(ukplat_monotonic_clock() - t0);
			diag.commclk_rc_after = pcie_rc[(rc_cap + 0x10) / 4];
			diag.commclk_rp1_after = rp1_cfg_rd(rp_cap + 0x10);
			uk_pr_info("rp1gem: common clock set, link retrained in %u ns, link control rc 0x%08x rp1 0x%08x\n",
				   diag.commclk_ns, diag.commclk_rc_after, diag.commclk_rp1_after);
		}
		if ((pcie_rc[RC_STATUS / 4] & 0x30) != 0x30 || (rp1_cfg_rd(0) & 0xffff) != 0x1de4)
			return -7;
	}
#endif
	/* find the MSI-X capability */
	cap = rp1_cfg_rd(0x34) & 0xfc;
	while (cap && ((rp1_cfg_rd(cap) & 0xff) != 0x11))
		cap = (rp1_cfg_rd(cap) >> 8) & 0xfc;
	diag.msix_cap = cap;
	if (!cap)
		return -2;
	table = rp1_cfg_rd(cap + 4);
	bir = table & 7;
	if (bir != 0)
		return -3;			/* assumes the table is in BAR0 */
	/* BAR0: if empty, place it right after BAR1 */
	v = rp1_cfg_rd(0x10) & ~0xfU;
	if (v == 0) {
		rp1_cfg_wr(0x10, RP1_BAR0_PCIE);
		v = rp1_cfg_rd(0x10) & ~0xfU;
	}
	diag.rp1_bar0 = v;
	if (v < 0x80000000U || v >= 0xc0000000U)
		return -4;			/* outside the firmware outbound window */
	e = (volatile __u32 *)(RP1_BASE + (v - 0x80000000U) + (table & ~7U) + 16 * RP1_ETH_IRQ);
	e[0] = (__u32)MSI_ADDR;
	e[1] = MSI_ADDR >> 32;
	e[2] = RP1_ETH_IRQ;		/* data = MIP input number */
	e[3] = 0;			/* not masked */
	__asm__ __volatile__("dsb sy" ::: "memory");
	/* enable MSI-X (Message Control bit 15, clear the function mask bit 14) */
	v = rp1_cfg_rd(cap);
	rp1_cfg_wr(cap, (v | (1U << 31)) & ~(1U << 30));
	/* route RP1 internal interrupt 6 to MSI-X */
	rp1_wr(RP1_MSIX_CFG(RP1_ETH_IRQ), MSIX_CFG_ENABLE | MSIX_CFG_IACK_EN);

	rc = uk_intctlr_irq_configure(&irq);
	if (rc)
		return -5;
	rc = uk_intctlr_irq_register(irq.id, rp1gem_irq, d);
	if (rc)
		return -6;
	return 0;
}

/* Enable the GEM interrupts in start. RX is enabled by lwIP with rxq_intr_enable.
 * (We believe TUBR kept firing in the first version because ISR was not written back to clear it)
 */
static void rp1gem_irq_start(void)
{
	if (diag.irq_rc)
		return;
	rp1_wr(RP1_GEM + GEM_ISR, 0xffffffff);
	/* clear TX stalls left behind on TX completion (TCOMP) and on reading a used descriptor (TUBR). At TCOMP time
	 * the GEM may still be running (TGO = 1) so no re-kick happens, and if it stops right after, the last frame stays until the next RX
	 * (2026-10-25, p99 of 1 second in the reconnect-per-request test). Linux macb also uses TUBR. tx_kick kicks only when the last handed-over
	 * descriptor is unsent, so it does nothing when TX stopped after finishing normally
	 */
#if CONFIG_APPRPINET_RP1GEM_TUBR
	rp1_wr(RP1_GEM + GEM_IER, GEM_INT_TCOMP | GEM_INT_TUBR);
#else
	rp1_wr(RP1_GEM + GEM_IER, GEM_INT_TCOMP);
#endif /* CONFIG_APPRPINET_RP1GEM_TUBR */
}
#else /* !CONFIG_APPRPINET_RP1GEM_IRQ */
/* Without interrupts nothing sets the RC bus numbers, so the RP1 config space cannot be read. Return 0, so that the PCIe link state
 * left in the results says 0 (capability not found) for RP1
 */
static __unused __u32 rp1_cfg_rd(unsigned int off __unused)
{
	return 0;
}
#endif /* !CONFIG_APPRPINET_RP1GEM_IRQ */

#if CONFIG_APPRPINET_RP1GEM_TXRESYNC
/* With one descriptor per frame and a small ring, the GEM can run past descriptors that are marked used in memory
 * (stale prefetched copies from the previous lap) and stop on a used one beyond the unsent ones (README §4.8), where
 * TSTART cannot move it. If the GEM is stopped and TBQP is not on the first unsent descriptor, disable TX, point TBQP
 * there and enable it again. Called only from the kicker thread, when the same frame was unsent 2 ms before too.
 * Does not work yet: the guest hung (watchdog reset) in both tries on 2026-10-31
 */
static void rp1gem_tx_resync(struct uk_netdev_tx_queue *q)
{
	unsigned int first = q->last, n;

	if (rp1_rd(RP1_GEM + GEM_TSR) & GEM_TSR_TGO)
		return;
	for (n = 1; n < TX_N; n++) {
		unsigned int p = (first + TX_N - 1) % TX_N;

		desc_inval(&tx_ring[p], sizeof(tx_ring[p]));
		if (tx_ring[p].ctrl & DESC_TX_USED)
			break;
		first = p;
	}
	if (rp1_rd(RP1_GEM + GEM_TBQP) == (__u32)dma_addr(&tx_ring[first]))
		return;
	{
		unsigned int before = (rp1_rd(RP1_GEM + GEM_TBQP) - (__u32)dma_addr(tx_ring)) / sizeof(*tx_ring);

		diag.tx_resync++;
		rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE);
		rp1_wr(RP1_GEM + GEM_TBQP, (__u32)dma_addr(&tx_ring[first]));
		rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE);
		/* For the UART0 log: the first 16 resyncs */
		if (diag.tx_resync <= 16)
			uk_pr_err("rp1gem: resync %lu tbqp %u -> %u (first %u last %d) tsr 0x%x\n",
				  diag.tx_resync, before,
				  (rp1_rd(RP1_GEM + GEM_TBQP) - (__u32)dma_addr(tx_ring)) / (unsigned int)sizeof(*tx_ring),
				  first, q->last, rp1_rd(RP1_GEM + GEM_TSR));
	}
}
#endif /* CONFIG_APPRPINET_RP1GEM_TXRESYNC */

#if CONFIG_APPRPINET_RP1GEM_KICKER
#if CONFIG_APPRPINET_RP1GEM_HWTS
/* The GEM's own time stamps (TSU) in the trace (ARM_NATIVE_BENCHMARK §1.7, 2026-11-05): the time the MAC saw the start of each received
 * frame and the time it sent the start of each transmitted frame, from the extended descriptors. With the trace's interrupt and
 * handover points they split the path outside the server on the Pi's side into wire -> interrupt and handover -> wire.
 * The TSU counts on its own clock (Linux leaves TI = 0x14: 20 ns per 50 MHz tick), so the trace also gets pairs of (CPU time, TSU time)
 * read back to back, every 50 ms from the kicker thread. Descriptor stamps carry 6 bits of seconds, so TSU times are kept as
 * (seconds mod 64) * 10^9 + ns, 36 bits: the low 32 in t and the high bits in x. Read with ../rpi-memcached-port/hwts-align.py
 */
#define GEM_TSL		0x1d0	/* TSU seconds, low 32 bits */
#define GEM_TN		0x1d4	/* TSU nanoseconds */
#define GEM_TI		0x1dc	/* TSU increment per tick (ns) */
#define GEM_TXBDCTRL	0x4cc	/* bits 5:4: which TX frames get a stamp in the descriptor (3 = all) */
#define GEM_RXBDCTRL	0x4d0	/* bits 5:4: same for RX */
#define DESC_RX_TS	(1U << 2)	/* RX descriptor word 0: stamp valid */
#define DESC_TX_TS	(1U << 23)	/* TX descriptor word 1: stamp valid */
enum { TR_HW_RX = 11, TR_HW_TX, TR_CAL_CPU, TR_CAL_TSU };
static __u16 hwts_tx_port[TX_N];
static __u8 hwts_tx_want[TX_N];
static unsigned long hwts_rx_ok, hwts_rx_none, hwts_tx_ok, hwts_tx_none, hwts_cals;

static void tr_put_raw(unsigned int kind, unsigned int port, __u64 v)
{
	unsigned long f = uk_lcpu_save_irqf();

	if (tr_n < TR_N) {
		struct tr_ent *e = &tr[tr_n++];

		e->t = (__u32)v;
		e->port = port;
		e->kind = kind;
		e->x = (v >> 32) & 0xff;
	}
	uk_lcpu_restore_irqf(f);
}

static __u64 hwts_ns(__u32 ts1, __u32 ts2)
{
	return ((__u64)((ts2 & 0xf) << 2 | ts1 >> 30)) * 1000000000ULL + (ts1 & 0x3fffffff);
}

/* one (CPU, TSU) pair: the narrowest of 4 tries of TN, TSL, TN read between two CPU clock reads (TN read again to catch a second rollover) */
static void hwts_cal(void)
{
	__u64 best_w = ~0ULL, cpu = 0, tsu = 0;
	int k;

	for (k = 0; k < 4; k++) {
		unsigned long f = uk_lcpu_save_irqf();
		__nsec t0, t1;
		__u32 n1, sl, n2;

		/* the counter read is not ordered with the device reads: the isb keeps the reads after t0, and dsb + isb keeps t1 after
		 * they complete (without them the pair read as 18 ns wide, one counter tick, while a read over PCIe takes about 1 us) */
		t0 = ukplat_monotonic_clock();
		__asm__ __volatile__("isb" ::: "memory");
		n1 = rp1_rd(RP1_GEM + GEM_TN);
		sl = rp1_rd(RP1_GEM + GEM_TSL);
		n2 = rp1_rd(RP1_GEM + GEM_TN);
		__asm__ __volatile__("dsb sy; isb" ::: "memory");
		t1 = ukplat_monotonic_clock();

		uk_lcpu_restore_irqf(f);
		if (n2 < n1 || t1 - t0 >= best_w)
			continue;
		best_w = t1 - t0;
		cpu = (t0 + t1) / 2;
		tsu = (__u64)(sl & 63) * 1000000000ULL + (n1 + n2) / 2;
	}
	if (best_w == ~0ULL)
		return;
	hwts_cals++;
	tr_put_raw(TR_CAL_CPU, best_w > 65535 ? 65535 : (unsigned int)best_w, cpu);
	tr_put_raw(TR_CAL_TSU, 0, tsu);
}

/* the stamp of the frame last sent from TX slot k, taken just before the slot is written again */
static void hwts_tx_take(unsigned int k)
{
	if (!hwts_tx_want[k])
		return;
	hwts_tx_want[k] = 0;
	if (tx_ring[k].ctrl & DESC_TX_TS) {
		hwts_tx_ok++;
		tr_put_raw(TR_HW_TX, hwts_tx_port[k], hwts_ns(tx_ring[k].ts1, tx_ring[k].ts2));
	} else {
		hwts_tx_none++;
	}
}
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */

/* Thread that checks for TX stalls left behind at a fixed interval (milliseconds) and re-kicks. In the interrupt build, if the GEM
 * is about to stop right after TX, the TSTART written has no effect and no interrupt comes after it stops, so until the next RX or the lwIP timer
 * the frame stayed (p99 of 120 ms to 1 second in the reconnect-per-request test). An alternative to waiting right after TX (the TUBR build)
 */
static void rp1gem_kicker(void *arg)
{
	struct uk_netdev_tx_queue *q = arg;
	unsigned long prev_rx_frames = ~0UL;
	int prev_tx_last = -1, prev_rx_used = 0;

#if CONFIG_APPRPINET_RP1GEM_HWTS
	__nsec hwts_last = 0;
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */

	for (;;) {
		uk_sched_thread_sleep((__nsec)CONFIG_APPRPINET_RP1GEM_KICKER * 1000000);
#if CONFIG_APPRPINET_RP1GEM_HWTS
		if (ukplat_monotonic_clock() - hwts_last >= 50 * 1000000) {
			hwts_last = ukplat_monotonic_clock();
			hwts_cal();
		}
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */
#if CONFIG_APPRPINET_RP1GEM_LINK_ASYNC
		/* the link that rp1gem_phy_up() did not wait for: look every 20 ms, give up after 10 s */
		if (link_pending && ukplat_monotonic_clock() - link_t0 >= 20 * 1000000 * (diag.bmsr_reads + 1)) {
			__u32 bmsr;

			diag.bmsr_reads++;
			mdio_rw(gemdev.phy, 1, 0, 0);	/* the link bit is latched, so read twice */
			bmsr = mdio_rw(gemdev.phy, 1, 0, 0);
			diag.bmsr = bmsr;
			if ((bmsr & (1U << 2)) || ukplat_monotonic_clock() - link_t0 > 10 * UKARCH_NSEC_PER_SEC) {
				link_pending = 0;
				diag.link_ms = (ukplat_monotonic_clock() - link_t0) / 1000000;
				if (bmsr & (1U << 2))
					uk_pr_info(DRIVER_NAME ": link up after %lu ms (not waited for)\n", diag.link_ms);
				else
					uk_pr_err(DRIVER_NAME ": no link after %lu ms (BMSR %04x)\n", diag.link_ms, bmsr & 0xffff);
			}
		}
#endif /* CONFIG_APPRPINET_RP1GEM_LINK_ASYNC */
		if (q->last >= 0) {
			desc_inval(&tx_ring[q->last], sizeof(tx_ring[q->last]));
			if (!(tx_ring[q->last].ctrl & DESC_TX_USED)) {
				diag.kicker_seen++;	/* found unsent (including while the GEM is sending) */
				if (q->last == prev_tx_last) {
					diag.kicker_stale++;	/* same frame unsent since the previous check (2 ms ago) */
#if CONFIG_APPRPINET_RP1GEM_TXRESYNC
					rp1gem_tx_resync(q);
#endif /* CONFIG_APPRPINET_RP1GEM_TXRESYNC */
				}
				{
				int kicked;

#if CONFIG_APPRPINET_RP1GEM_LAT
				lat_kick_from = 2;
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
				kicked = rp1gem_tx_kick(q);
#if CONFIG_APPRPINET_RP1GEM_LAT
				lat_kick_from = 0;
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
				if (kicked)
					diag.kicker++;	/* the GEM was stopped and was actually re-kicked */
				}
				prev_tx_last = q->last;
			} else {
				prev_tx_last = -1;
			}
		}
#if CONFIG_APPRPINET_RP1GEM_IRQ
		/* RX frames left in the ring: if a received frame is at the head of the ring while waiting for the RX interrupt (rx_intr_req),
		 * assume the interrupt was lost and wake the RX thread (2026-10-25, diagnosing the reconnect-per-request delay)
		 */
		if (rx_intr_req) {
			unsigned int r = gemdev.rxq.next;
			int used;

			desc_inval(&rx_ring[r], sizeof(rx_ring[r]));
			used = !!(rx_ring[r].addr & DESC_RX_USED);
			if (used) {
				/* kicker_rx: there is a received frame at the head of the ring (including the normal case where the RX thread
				 * simply has not run yet). kicker_rx_lost: there is a frame although the RX interrupt is not masked (IMR RCOMP is 0)
				 * = the interrupt did not arrive. kicker_rx_stale: there was a frame at the previous check too, and in between
				 * not a single frame was received (when waking is enabled, this means the RX thread has not run even though it was woken
				 * last time)
				 */
				diag.kicker_rx++;
#if CONFIG_APPRPINET_RP1GEM_TRACE
				tr_put(TR_KICK_RX, 0, !(rp1_rd(RP1_GEM + GEM_IMR) & GEM_INT_RCOMP));
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
				if (!(rp1_rd(RP1_GEM + GEM_IMR) & GEM_INT_RCOMP))
					diag.kicker_rx_lost++;
				if (prev_rx_used && diag.rx_frames == prev_rx_frames) {
					diag.kicker_rx_stale++;
					if (!(rp1_rd(RP1_GEM + GEM_IMR) & GEM_INT_RCOMP))
						rp1gem_irq_probe();
				}
#if !CONFIG_APPRPINET_RP1GEM_KICKER_RX_COUNTONLY
				uk_netdev_drv_rx_event(&gemdev.netdev, 0);
#endif /* !CONFIG_APPRPINET_RP1GEM_KICKER_RX_COUNTONLY */
			}
			prev_rx_used = used;
		}
		prev_rx_frames = diag.rx_frames;
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
	}
}
#endif /* CONFIG_APPRPINET_RP1GEM_KICKER */

static int rp1gem_start(struct uk_netdev *n)
{
	struct rp1gem_dev *d = __containerof(n, struct rp1gem_dev, netdev);
	const __u8 *m = d->mac.addr_bytes;
	int rc;

	rc = rp1gem_phy_up(d);
	diag.start_rc = rc;
	if (rc)
		return rc;

	/* set the RC inbound window to PCIe 0x10_0000_0000 -> physical 0, as Linux does */
	pcie_rc[RC_BAR2_HI / 4] = DMA_OFFSET >> 32;
	__asm__ __volatile__("dsb sy" ::: "memory");

	rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE);
	rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_CLRSTAT);
	rp1_wr(RP1_GEM + GEM_IDR, 0xffffffff);
	rp1_wr(RP1_GEM + GEM_TSR, 0xffffffff);
	rp1_wr(RP1_GEM + GEM_RSR, 0xffffffff);
	rp1_wr(RP1_GEM + GEM_NCFGR, rp1gem_ncfgr());
	rp1_wr(RP1_GEM + GEM_DMACFG, GEM_DMACFG_VAL
#if CONFIG_APPRPINET_RP1GEM_EXTBD
	       | (1U << 28) | (1U << 29)	/* RX and TX extended descriptors */
#endif /* CONFIG_APPRPINET_RP1GEM_EXTBD */
#if CONFIG_APPRPINET_RP1GEM_TXCSUM
	       | (1U << 11)			/* TXCOEN: the GEM generates TX checksums */
#endif /* CONFIG_APPRPINET_RP1GEM_TXCSUM */
	       );
	rp1_wr(RP1_GEM + GEM_USRIO, 0);
#if CONFIG_APPRPINET_RP1GEM_HWTS
	/* start the TSU if nothing did (Linux leaves 0x14) and stamp every frame in the descriptors */
	if (!rp1_rd(RP1_GEM + GEM_TI))
		rp1_wr(RP1_GEM + GEM_TI, 0x14);
	rp1_wr(RP1_GEM + GEM_TXBDCTRL, 3U << 4);
	rp1_wr(RP1_GEM + GEM_RXBDCTRL, 3U << 4);
	uk_pr_info(DRIVER_NAME ": tsu TI 0x%08x, TX/RX BD control 0x%x/0x%x\n", rp1_rd(RP1_GEM + GEM_TI),
		   rp1_rd(RP1_GEM + GEM_TXBDCTRL), rp1_rd(RP1_GEM + GEM_RXBDCTRL));
	hwts_cal();
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */
#ifndef CONFIG_APPRPINET_RP1GEM_AMP
/* ports whose Config.uk lacks the option get the default (the Linux value since 2026-11-06) */
#define CONFIG_APPRPINET_RP1GEM_AMP 0x00010808
#endif
#if CONFIG_APPRPINET_RP1GEM_AMP
	/* AXI maximum pipeline (AMP, 0x054): Linux macb leaves 0x00010808 (8 reads and 8 writes outstanding); the reset value 0x00000101
	 * allows one of each, so every descriptor and buffer access over PCIe waits for the previous one (ARM_NATIVE_BENCHMARK §1.7) */
	rp1_wr(RP1_GEM + 0x054, CONFIG_APPRPINET_RP1GEM_AMP);
	uk_pr_info(DRIVER_NAME ": amp set to 0x%08x\n", rp1_rd(RP1_GEM + 0x054));
#endif /* CONFIG_APPRPINET_RP1GEM_AMP */
	rp1_wr(RP1_GEM + GEM_SA1B, m[0] | m[1] << 8 | m[2] << 16 | (__u32)m[3] << 24);
	rp1_wr(RP1_GEM + GEM_SA1T, m[4] | m[5] << 8);

	rp1gem_rings_init();
	d->rxq.next = 0;
	d->txq.next = 0;
	d->txq.last = -1;
#if CONFIG_APPRPINET_RP1GEM_INTMOD_RX
	/* RX interrupt moderation (INTMOD 0x05c, RX bits 7:0 in 800 ns steps, TX bits 23:16 left 0). With 0 (as the firmware leaves it),
	 * a frame arriving 27-50 us after another is now and then left in the ring with no interrupt; Linux sees the same with rx-usecs 0,
	 * and one step avoids it there (ARM_NATIVE_BENCHMARK §1.7, 2026-11-05) */
	rp1_wr(RP1_GEM + 0x05c, CONFIG_APPRPINET_RP1GEM_INTMOD_RX & 0xff);
	uk_pr_info(DRIVER_NAME ": intmod set to 0x%08x\n", rp1_rd(RP1_GEM + 0x05c));
#endif /* CONFIG_APPRPINET_RP1GEM_INTMOD_RX */
#if CONFIG_APPRPINET_RP1GEM_IRQ
	rp1gem_irq_start();
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
	rp1_wr(RP1_GEM + GEM_RBQPH, dma_addr(rx_ring) >> 32);
	rp1_wr(RP1_GEM + GEM_RBQP, (__u32)dma_addr(rx_ring));
	rp1_wr(RP1_GEM + GEM_TBQPH, dma_addr(tx_ring) >> 32);
	rp1_wr(RP1_GEM + GEM_TBQP, (__u32)dma_addr(tx_ring));
	rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE);
#if CONFIG_APPRPINET_RP1GEM_KICKER
	{
		static int kicker_started;

		if (!kicker_started) {
			if (uk_sched_thread_create(uk_sched_current(), rp1gem_kicker, &d->txq, "rp1gem-kick"))
				kicker_started = 1;
			else
				uk_pr_warn(DRIVER_NAME ": could not create the TX kicker thread\n");
		}
	}
#endif /* CONFIG_APPRPINET_RP1GEM_KICKER */
#if CONFIG_APPRPINET_RP1GEM_LAT
	/* the GEM's interrupt moderation (INTMOD, 0x05c: RX bits 7:0 and TX bits 23:16, units of 800 ns). The driver does not write it,
	 * and with pciex4_reset=0 the RP1 is not reset, so it may still hold what Linux wrote before the reboot (2026-11-05) */
	uk_pr_info(DRIVER_NAME ": intmod 0x%08x\n", rp1_rd(RP1_GEM + 0x05c));
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
	uk_pr_info(DRIVER_NAME ": started\n");
	return 0;
}

static int rp1gem_xmit(struct uk_netdev *n __unused, struct uk_netdev_tx_queue *q,
		       struct uk_netbuf *pkt)
{
	unsigned int i = q->next;
	struct uk_netbuf *nb;
	__u8 *w = tx_buf[i / TXD];
	size_t len = 0;

	diag.tx_calls++;
	{
		/* do not write until all descriptors in the same line are used (out of the GEM's hands). When descriptors could be placed in
		 * non-cacheable memory and frames are split (TXSPLIT) or the wait is removed (TXGROUP = 0), look only at the first
		 * descriptor of this frame (where the GEM writes TX completion)
		 */
		int one = desc_nc && (TXSPLIT || !CONFIG_APPRPINET_RP1GEM_TXGROUP);	/* TXTERM is used with TXGROUP = 0 */
		unsigned int first = one ? i : (i & ~(DESC_PER_LINE - 1)), k;
		unsigned int nline = one ? 1 : DESC_PER_LINE;

		desc_inval(&tx_ring[first], nline * sizeof(*tx_ring));
		/* the GEM writes back the used mark only to the first descriptor of a frame, so check per frame (every TXD descriptors) */
		for (k = first; k < first + nline; k += TXD)
			if (!(tx_ring[k].ctrl & DESC_TX_USED))
				break;
#if CONFIG_APPRPINET_RP1GEM_TXTERM
		/* as Linux macb does, write only when the next frame's descriptor (terminator) is also free (leave one gap in the ring).
		 * Not used when descriptors are in cacheable memory (desc_nc = 0): flushing the terminator line could overwrite TX completions
		 * the GEM wrote to descriptors of the same line still being sent. In that case the line wait above applies
		 */
		if (desc_nc && k >= first + nline) {
			unsigned int t = (i + TXD) % TX_N;

			desc_inval(&tx_ring[t], sizeof(tx_ring[t]));
			if (!(tx_ring[t].ctrl & DESC_TX_USED))
				k = first;
		}
#endif /* CONFIG_APPRPINET_RP1GEM_TXTERM */
		if (k < first + nline) {
			/* not finished sending yet. The GEM stops when it hits a used descriptor, and TSTART while it is about to stop
			 * sometimes has no effect, so re-kick here too. The caller (lwIP) retries
			 */
			diag.tx_busy++;
			rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE | GEM_NCR_TSTART);
			return 0;
		}
	}

	UK_NETBUF_CHAIN_FOREACH(nb, pkt) {
		if (len + nb->len > BUFSZ)
			return -EMSGSIZE;
		memcpy(w + len, nb->data, nb->len);
		len += nb->len;
	}
	if (len < 60) {			/* pad with 0 up to the Ethernet minimum length (excluding FCS) */
		memset(w + len, 0, 60 - len);
		len = 60;
	}
	diag.tx_frames++;
	diag.tx_bytes += len;
	diag.last_tx_head = (__u32)w[12] << 24 | w[13] << 16 | w[23] << 8 | w[37];
#if CONFIG_APPRPINET_RP1GEM_TXCSUM
	/* let the GEM generate TX checksums (DMACFG TXCOEN). lwIP fills them in software, so as Linux
	 * macb does, zero the fields before handing over (IPv4 header, and TCP/UDP). Fragmented frames and non-IPv4 are left as is
	 */
	if (len >= 34 && w[12] == 0x08 && w[13] == 0x00 && (w[14] >> 4) == 4 && (w[14] & 0x0f) >= 5 &&
	    !(((w[20] & 0x1f) << 8) | w[21]) && !(w[20] & 0x20)) {
		unsigned int l4 = 14 + (w[14] & 0x0f) * 4;

		w[24] = w[25] = 0;
		if (w[23] == 6 && len >= l4 + 18)
			w[l4 + 16] = w[l4 + 17] = 0;
		else if (w[23] == 17 && len >= l4 + 8)
			w[l4 + 6] = w[l4 + 7] = 0;
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TXCSUM */
	cache_clean(w, len);
#if CONFIG_APPRPINET_RP1GEM_TRACE
	{
		int data;
		unsigned int port = tr_port(w, len, 0, &data);

		tr_put(data ? TR_TX_DATA : TR_TX_OTHER, port, 0);
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
#if CONFIG_APPRPINET_RP1GEM_LAT
	{
		unsigned long f = uk_lcpu_save_irqf();
		__nsec now = ukplat_monotonic_clock();

		lat_xmit_t = now;
		lat.tx_frames++;
		if (lat_tcp_data(w, len)) {
			lat.tx_data++;
			lat_step(now, -1);
		}
		uk_lcpu_restore_irqf(f);
	}
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
#if CONFIG_APPRPINET_RP1GEM_TXDUMP
	{
		unsigned int h = txh_n++ % TXH_N;

		txh[h].i = i;
		txh[h].tbqp_before = rp1_rd(RP1_GEM + GEM_TBQP);
		txh[h].tsr_before = rp1_rd(RP1_GEM + GEM_TSR);
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TXDUMP */
#if CONFIG_APPRPINET_RP1GEM_TXSPLIT
	{
		/* split into TXD fragments (minimum 60 bytes, so even with 4 each is 15 bytes or more). Write the rest first, and write the first
		 * descriptor (the GEM starts reading when its used mark is cleared) last
		 */
		__u64 a = dma_addr(w);
		__u32 part = len / TXD, off = part, k;

		for (k = 1; k < TXD; k++) {
			__u32 l = (k == TXD - 1) ? len - off : part;

			tx_ring[i + k].addr = (__u32)(a + off);
			tx_ring[i + k].addrh = (a + off) >> 32;
			tx_ring[i + k].ctrl = l | (k == TXD - 1 ? DESC_TX_LAST : 0) |
					      (i + k == TX_N - 1 ? DESC_TX_WRAP : 0);
			off += l;
		}
		tx_ring[i].addr = (__u32)a;
		tx_ring[i].addrh = a >> 32;
		desc_clean(&tx_ring[i + 1], (TXD - 1) * sizeof(tx_ring[i]));
		tx_ring[i].ctrl = part;
	}
#else
#if CONFIG_APPRPINET_RP1GEM_TXTERM
	if (desc_nc && !TXTERM_NOWRITE) {
		/* terminator: the CPU writes the used mark into the next frame's descriptor, then hands over this frame (same order as Linux macb_tx_map) */
		unsigned int t = (i + 1) % TX_N;

#if CONFIG_APPRPINET_RP1GEM_HWTS
		hwts_tx_take(t);
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */
		tx_ring[t].ctrl = DESC_TX_USED | (t == TX_N - 1 ? DESC_TX_WRAP : 0);
		desc_clean(&tx_ring[t], sizeof(tx_ring[t]));
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TXTERM */
#if CONFIG_APPRPINET_RP1GEM_HWTS
	{
		int data;

		hwts_tx_take(i);
		hwts_tx_port[i] = tr_port(w, len, 0, &data);
		hwts_tx_want[i] = 1;
	}
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */
	tx_ring[i].ctrl = (__u32)len | DESC_TX_LAST | (i == TX_N - 1 ? DESC_TX_WRAP : 0);
#endif /* CONFIG_APPRPINET_RP1GEM_TXSPLIT */
	desc_clean(&tx_ring[i], sizeof(tx_ring[i]));
	rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE | GEM_NCR_TSTART);
#if CONFIG_APPRPINET_RP1GEM_TUBR
	if (q->last >= 0) {
		/* if the previous frame has already been sent but the GEM is still running, wait (up to 20 µs) for it to stop,
		 * and kick again if it stopped with this frame unsent. TSTART written while it is about to stop sometimes has
		 * no effect, and no interrupt comes after it stops, so the frame stayed until the next RX or the lwIP timer
		 * (2026-10-25, p99 of 120 ms to 1 second in the reconnect-per-request test). Only with this form did p99 become about 1 ms in all 7 runs,
		 * but actual re-kicks are 0-19 per measurement, so the waiting here itself (also waiting until the GEM finishes
		 * sending this frame when it has started) may be what helps. The request rate at concurrency 8 drops by about 4%
		 */
		desc_inval(&tx_ring[q->last], sizeof(tx_ring[q->last]));
		if ((tx_ring[q->last].ctrl & DESC_TX_USED) && (rp1_rd(RP1_GEM + GEM_TSR) & GEM_TSR_TGO)) {
			__nsec t0 = ukplat_monotonic_clock();

			while ((rp1_rd(RP1_GEM + GEM_TSR) & GEM_TSR_TGO) &&
			       ukplat_monotonic_clock() - t0 < 20000)
				;
			desc_inval(&tx_ring[i], sizeof(tx_ring[i]));
			if (!(tx_ring[i].ctrl & DESC_TX_USED) && !(rp1_rd(RP1_GEM + GEM_TSR) & GEM_TSR_TGO)) {
				diag.tx_settle++;
				rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE | GEM_NCR_TSTART);
			}
		}
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TUBR */
	q->last = i;
	q->next = (i + TXD) % TX_N;
	uk_netbuf_free(pkt);
	return UK_NETDEV_STATUS_SUCCESS;
}

/* Clear TX stalls left behind. When the CPU writing a descriptor and kicking TSTART overlaps with the GEM finishing the previous frame and reading the next
 * (still used) descriptor, the GEM ignores TSTART and then stops, and the last frame stays.
 * Checked at every poll (from the RX call): if the last handed-over descriptor has not been sent and the GEM is not
 * running (TSR TGO is 0), re-kick
 */
#if CONFIG_APPRPINET_RP1GEM_TXDUMP
/* For diagnosis: when TX stalls, leave the descriptor ring and the record of recent TX in ukdump (read with pi-dump.py).
 * Address fields: 0x1000 + 8k = addr of descriptor k, +4 = ctrl; 0x2000 + 16h = record h (i, previous TBQP, previous TSR);
 * 0x0 = TBQP, 0x4 = TSR, 0x8 = last, 0xc = next, 0x10 = total number of records, 0x14 = DMACFG, 0x18 = DCFG10, 0x1c = NCR
 */
static void rp1gem_tx_dump(struct uk_netdev_tx_queue *q)
{
	unsigned int k;

	ukdump_begin();
	ukdump_put(0x0, rp1_rd(RP1_GEM + GEM_TBQP));
	ukdump_put(0x4, rp1_rd(RP1_GEM + GEM_TSR));
	ukdump_put(0x8, q->last);
	ukdump_put(0xc, q->next);
	ukdump_put(0x10, txh_n);
	ukdump_put(0x14, rp1_rd(RP1_GEM + GEM_DMACFG));
	ukdump_put(0x18, rp1_rd(RP1_GEM + 0x2a4));
	ukdump_put(0x1c, rp1_rd(RP1_GEM + GEM_NCR));
	ukdump_put(0x20, (__u32)dma_addr(tx_ring));
	for (k = 0; k < TX_N; k++) {
		ukdump_put(0x1000 + 8 * k, tx_ring[k].addr);
		ukdump_put(0x1004 + 8 * k, tx_ring[k].ctrl);
	}
	for (k = 0; k < TXH_N; k++) {
		unsigned int h = (txh_n + k) % TXH_N;

		ukdump_put(0x2000 + 16 * k, txh[h].i);
		ukdump_put(0x2004 + 16 * k, txh[h].tbqp_before);
		ukdump_put(0x2008 + 16 * k, txh[h].tsr_before);
	}
	ukdump_commit();
}
#endif /* CONFIG_APPRPINET_RP1GEM_TXDUMP */

static int rp1gem_tx_kick(struct uk_netdev_tx_queue *q)
{
	if (q->last < 0)
		return 0;
	desc_inval(&tx_ring[q->last], sizeof(tx_ring[q->last]));
#if CONFIG_APPRPINET_RP1GEM_TXDUMP
	if (tx_ring[q->last].ctrl & DESC_TX_USED) {
		txstall = 0;
	} else if (++txstall == TXDUMP_AFTER && !txdumped) {
		txdumped = 1;
		rp1gem_tx_dump(q);
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TXDUMP */
	if (!(tx_ring[q->last].ctrl & DESC_TX_USED) && !(rp1_rd(RP1_GEM + GEM_TSR) & GEM_TSR_TGO)) {
		diag.tx_rekick++;
#if CONFIG_APPRPINET_RP1GEM_TRACE
		tr_put(TR_TX_REKICK, 0, 0);
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
#if CONFIG_APPRPINET_RP1GEM_LAT
		lat.stall_n[lat_kick_from]++;
		lat.stall_ns[lat_kick_from] += ukplat_monotonic_clock() - lat_xmit_t;
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
		diag.kick_tbqp = (rp1_rd(RP1_GEM + GEM_TBQP) - (__u32)dma_addr(tx_ring)) / sizeof(*tx_ring);
		diag.kick_last = q->last;
		rp1_wr(RP1_GEM + GEM_NCR, GEM_NCR_MPE | GEM_NCR_RE | GEM_NCR_TE | GEM_NCR_TSTART);
		return 1;
	}
	return 0;
}

/* Finished reading descriptor i. If it is the last descriptor in the line, return the 4 in that line to the GEM together (returning mid-line
 * would let the flush overwrite RX results the GEM wrote to the next descriptor in the same line)
 */
static void rp1gem_rx_release(unsigned int i)
{
	if (desc_nc) {			/* no line sharing problem, so return immediately */
		rx_ring[i].ctrl = 0;
		rx_ring[i].addr &= ~(DESC_RX_USED | DESC_RX_TSBIT);
		desc_clean(&rx_ring[i], sizeof(rx_ring[i]));
		return;
	}
	if ((i & (DESC_PER_LINE - 1)) == DESC_PER_LINE - 1) {
		unsigned int first = i & ~(DESC_PER_LINE - 1), k;

		for (k = first; k <= i; k++) {
			rx_ring[k].ctrl = 0;
			rx_ring[k].addr &= ~(DESC_RX_USED | DESC_RX_TSBIT);
		}
		cache_clean(&rx_ring[first], 64);
	}
}

static int rp1gem_recv(struct uk_netdev *n __unused, struct uk_netdev_rx_queue *q,
		       struct uk_netbuf **pkt)
{
	unsigned int i = q->next;
	struct uk_netbuf *nb;
	int len, status = 0;

	rp1gem_tx_kick(&gemdev.txq);
#if CONFIG_APPRPINET_RPIWDT
	{
		/* also extend before the main loop starts (waiting for DHCP). Once every 0.5 seconds */
		static __nsec last;
		__nsec now = ukplat_monotonic_clock();

		if (now - last > UKARCH_NSEC_PER_SEC / 2) {
			last = now;
			rpiwdt_kick();
		}
	}
#endif /* CONFIG_APPRPINET_RPIWDT */
	for (;;) {
		desc_inval(&rx_ring[i], sizeof(rx_ring[i]));
		if (!(rx_ring[i].addr & DESC_RX_USED)) {
#if CONFIG_APPRPINET_RP1GEM_IRQ
			if (rx_intr_req) {
				/* re-enable the RX interrupt, and check again so frames arriving meanwhile are not lost */
				rp1_wr(RP1_GEM + GEM_IER, GEM_INT_RCOMP);
#if CONFIG_APPRPINET_RP1GEM_TRACE
				tr_put(TR_RX_REARM, 0, 0);
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
#if CONFIG_APPRPINET_RP1GEM_RXFLUSH
				/* the read completes only after the RP1's earlier upstream writes (descriptor write-backs)
				 * have arrived, so a descriptor whose RCOMP was already taken is visible below
				 */
				(void)rp1_rd(RP1_GEM + GEM_ISR);
#endif /* CONFIG_APPRPINET_RP1GEM_RXFLUSH */
				desc_inval(&rx_ring[i], sizeof(rx_ring[i]));
				if (rx_ring[i].addr & DESC_RX_USED)
					continue;
			}
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
			return 0;
		}
		if ((rx_ring[i].ctrl & (DESC_RX_SOF | DESC_RX_EOF)) == (DESC_RX_SOF | DESC_RX_EOF))
			break;
		/* drop frames spanning descriptors (should not come since jumbo is disabled) and look at the next descriptor */
		diag.rx_dropped++;
		rp1gem_rx_release(i);
		i = q->next = (i + 1) % RX_N;
	}

	if (q->alloc_rxpkts(q->alloc_rxpkts_argp, &nb, 1) != 1) {
		diag.rx_underrun++;
#if CONFIG_APPRPINET_RP1GEM_IRQ
		/* lwIP stops reading here. Do not leave the RX interrupt masked */
		if (rx_intr_req)
			rp1_wr(RP1_GEM + GEM_IER, GEM_INT_RCOMP);
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
		return UK_NETDEV_STATUS_UNDERRUN;	/* leave the frame and receive it again on the next call */
	}

	diag.rx_frames++;
	len = rx_ring[i].ctrl & 0x1fff;
	/* lwIP RX netbufs come with the usable size in len (tailroom is 0) */
	if ((size_t)len > nb->len)
		len = nb->len;
	cache_inval(rx_buf[i], len);
	{
		const __u8 *b = rx_buf[i];

		if (b[0] == 0xff && b[1] == 0xff)
			diag.rx_bcast++;
		else if (b[0] & 1)
			diag.rx_mcast++;
		else if (!memcmp(b, gemdev.mac.addr_bytes, 6)) {
			diag.rx_ucast_us++;
		}
		else
			diag.rx_ucast_other++;
		if (len > 37 && b[12] == 0x08 && b[13] == 0 && b[23] == 17 && b[35] == 67)
			diag.rx_dhcp++;
	}
	memcpy(nb->data, rx_buf[i], len);
	nb->len = len;
#if CONFIG_APPRPINET_RP1GEM_TRACE
	{
		int data;
		unsigned int port = tr_port(rx_buf[i], len, 1, &data);

		tr_put(data ? TR_RX_DATA : TR_RX_OTHER, port, 0);
#if CONFIG_APPRPINET_RP1GEM_HWTS
		if (rx_ring[i].addr & DESC_RX_TS) {
			hwts_rx_ok++;
			tr_put_raw(TR_HW_RX, port, hwts_ns(rx_ring[i].ts1, rx_ring[i].ts2));
		} else {
			hwts_rx_none++;
		}
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
#if CONFIG_APPRPINET_RP1GEM_LAT
	{
		unsigned long f = uk_lcpu_save_irqf();
		__nsec now = ukplat_monotonic_clock();

		if (lat_irq_t) {
			lat.irq2rx_n++;
			lat.irq2rx_ns += now - lat_irq_t;
			lat_irq_t = 0;
		}
		lat.rx_frames++;
		if (lat_tcp_data(rx_buf[i], len)) {
			lat.rx_data++;
			lat_step(now, +1);
		}
		uk_lcpu_restore_irqf(f);
	}
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
	diag.rx_bytes += len;
	*pkt = nb;
	status |= UK_NETDEV_STATUS_SUCCESS;

	rp1gem_rx_release(i);
	q->next = (i + 1) % RX_N;

	desc_inval(&rx_ring[q->next], sizeof(rx_ring[q->next]));
	if (rx_ring[q->next].addr & DESC_RX_USED)
		status |= UK_NETDEV_STATUS_MORE;
#if CONFIG_APPRPINET_RP1GEM_IRQ
	else if (rx_intr_req) {
		/* the ring is empty, so re-enable the RX interrupt. Check again so frames arriving while enabling are not lost */
		rp1_wr(RP1_GEM + GEM_IER, GEM_INT_RCOMP);
#if CONFIG_APPRPINET_RP1GEM_TRACE
		tr_put(TR_RX_REARM, 0, 1);
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */
		desc_inval(&rx_ring[q->next], sizeof(rx_ring[q->next]));
		if (rx_ring[q->next].addr & DESC_RX_USED)
			status |= UK_NETDEV_STATUS_MORE;
	}
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
	return status;
}

static void rp1gem_info_get(struct uk_netdev *n __unused, struct uk_netdev_info *info)
{
	memset(info, 0, sizeof(*info));
	info->max_rx_queues = 1;
	info->max_tx_queues = 1;
	info->max_mtu = 1500;
	info->nb_encap_tx = 0;
	info->nb_encap_rx = 0;
	info->ioalign = 8;
#if CONFIG_APPRPINET_RP1GEM_IRQ
	/* if interrupt setup failed, no interrupts (lwIP creates a polling thread) */
	info->features = diag.irq_rc ? 0 : UK_NETDEV_F_RXQ_INTR;
#else
	info->features = 0;		/* no interrupts: lwIP creates a polling thread */
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
}

static int rp1gem_configure(struct uk_netdev *n __unused, const struct uk_netdev_conf *conf)
{
	if (conf->nb_rx_queues != 1 || conf->nb_tx_queues != 1)
		return -EINVAL;
	return 0;
}

static int rp1gem_queue_info(uint16_t queue_id, uint16_t n, struct uk_netdev_queue_info *qi)
{
	if (queue_id != 0)
		return -EINVAL;
	qi->nb_min = 1;
	qi->nb_max = n;		/* the number of descriptors is fixed (nb_desc is not used) */
	qi->nb_align = 1;
	qi->nb_is_power_of_two = 0;
	return 0;
}

static int rp1gem_rxq_info_get(struct uk_netdev *n __unused, uint16_t queue_id,
			       struct uk_netdev_queue_info *qi)
{
	return rp1gem_queue_info(queue_id, RX_N, qi);
}

static int rp1gem_txq_info_get(struct uk_netdev *n __unused, uint16_t queue_id,
			       struct uk_netdev_queue_info *qi)
{
	return rp1gem_queue_info(queue_id, TX_N, qi);
}

static struct uk_netdev_rx_queue *rp1gem_rxq_configure(struct uk_netdev *n, uint16_t queue_id,
						       uint16_t nb_desc __unused,
						       struct uk_netdev_rxqueue_conf *conf)
{
	struct rp1gem_dev *d = __containerof(n, struct rp1gem_dev, netdev);

	if (queue_id != 0 || !conf->alloc_rxpkts)
		return ERR2PTR(-EINVAL);
	d->rxq.alloc_rxpkts = conf->alloc_rxpkts;
	d->rxq.alloc_rxpkts_argp = conf->alloc_rxpkts_argp;
	return &d->rxq;
}

static struct uk_netdev_tx_queue *rp1gem_txq_configure(struct uk_netdev *n, uint16_t queue_id,
						       uint16_t nb_desc __unused,
						       struct uk_netdev_txqueue_conf *conf __unused)
{
	struct rp1gem_dev *d = __containerof(n, struct rp1gem_dev, netdev);

	if (queue_id != 0)
		return ERR2PTR(-EINVAL);
	return &d->txq;
}

static const struct uk_hwaddr *rp1gem_hwaddr_get(struct uk_netdev *n)
{
	return &__containerof(n, struct rp1gem_dev, netdev)->mac;
}

static uint16_t rp1gem_mtu_get(struct uk_netdev *n __unused)
{
	return 1500;
}

static unsigned rp1gem_promisc_get(struct uk_netdev *n __unused)
{
	return 0;
}

/* Static address (CONFIG_APPRPINET_RP1GEM_IPV4; if empty, returns NULL and lwIP uses DHCP) */
static const char *rp1gem_einfo_get(struct uk_netdev *n __unused, enum uk_netdev_einfo_type t)
{
	static const char cidr[] = CONFIG_APPRPINET_RP1GEM_IPV4;
	static const char gw[] = CONFIG_APPRPINET_RP1GEM_GW;

	if (t == UK_NETDEV_IPV4_CIDR && cidr[0])
		return cidr;
	if (t == UK_NETDEV_IPV4_GW && gw[0])
		return gw;
	return NULL;
}

static const struct uk_netdev_ops rp1gem_ops = {
	.info_get = rp1gem_info_get,
	.configure = rp1gem_configure,
	.rxq_info_get = rp1gem_rxq_info_get,
	.txq_info_get = rp1gem_txq_info_get,
	.rxq_configure = rp1gem_rxq_configure,
	.txq_configure = rp1gem_txq_configure,
	.start = rp1gem_start,
	.hwaddr_get = rp1gem_hwaddr_get,
	.mtu_get = rp1gem_mtu_get,
	.promiscuous_get = rp1gem_promisc_get,
	.einfo_get = rp1gem_einfo_get,
#if CONFIG_APPRPINET_RP1GEM_IRQ
	.rxq_intr_enable = rp1gem_rxq_intr_enable,
	.rxq_intr_disable = rp1gem_rxq_intr_disable,
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
};

/* ---- Random seed ----
 * lwIP needs randomness at boot (without it, it fails with "Could not obtain randomness"). The Pi 5 firmware DT's
 * chosen also has rng-seed (2026-10-24, ukrandom used it with CONFIG_LIBUKRANDOM_DTB_SEED). There is also kaslr-seed (64 bits).
 * So kaslr-seed and the generic timer value, mixed with splitmix64, are passed to ukrandom as the seed. Not usable for
 * cryptography (it is for lwIP port numbers etc.). If the DT has rng-seed, ukrandom uses that first and this is not used.
 * defconfigs/rpi* disable DTB_SEED and register the hardware RNG (rpirng.c) first, so this is a fallback
 */
static __u64 seed_state;

static __u64 splitmix64(void)
{
	__u64 z, cnt;

	__asm__ __volatile__("mrs %0, cntvct_el0" : "=r" (cnt));
	seed_state += 0x9e3779b97f4a7c15ULL ^ cnt;
	z = seed_state;
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

static int dtseed_bytes(__u8 *buf, __sz size)
{
	while (size) {
		__u64 v = splitmix64();
		__sz n = size < 8 ? size : 8;

		memcpy(buf, &v, n);
		buf += n;
		size -= n;
	}
	return 0;
}

static struct uk_random_driver_ops dtseed_ops = {
	.random_bytes = dtseed_bytes,
	.seed_bytes = dtseed_bytes,
	.seed_bytes_fb = dtseed_bytes,
};

static struct uk_random_driver dtseed_driver = {
	.name = "rp1gem-kaslr-seed",
	.ops = &dtseed_ops,
};

static void dtseed_register(void)
{
	struct ukplat_bootinfo *bi = ukplat_bootinfo_get();
	const void *dtb = bi ? (const void *)bi->dtb : NULL;
	const fdt32_t *p;
	int off, len;

	if (!dtb || (off = fdt_path_offset(dtb, "/chosen")) < 0)
		return;
	p = fdt_getprop(dtb, off, "kaslr-seed", &len);
	if (!p || len < 8)
		return;
	seed_state = (__u64)fdt32_to_cpu(p[0]) << 32 | fdt32_to_cpu(p[1]);
	if (uk_random_init(&dtseed_driver))
		uk_pr_warn(DRIVER_NAME ": could not seed ukrandom from kaslr-seed\n");
}

/* If RP1 is visible (the PCIe link is up) and the GEM is present, register with uknetdev. Before lwIP (lib stage) */
static int rp1gem_init(struct uk_init_ctx *ictx __unused)
{
	struct rp1gem_dev *d = &gemdev;
	int rc;

	dtseed_register();
	diag.desc_nc = rp1gem_nc_setup();
	if (diag.desc_nc == 1) {
		rx_ring = (struct gem_desc *)nc_area;
		tx_ring = (struct gem_desc *)(nc_area + RX_N * sizeof(struct gem_desc));
		desc_nc = 1;
	}
#if CONFIG_APPRPINET_RP1GEM_EXTBD
	if (!desc_nc) {
		/* 24-byte descriptors span 64-byte lines, so per-line maintenance is impossible */
		uk_pr_err(DRIVER_NAME ": extended descriptors need uncached descriptors (%d)\n", diag.desc_nc);
		return 0;
	}
#endif /* CONFIG_APPRPINET_RP1GEM_EXTBD */
	if ((pcie_rc[RC_STATUS / 4] & 0x30) != 0x30) {
		uk_pr_warn(DRIVER_NAME ": PCIe link to RP1 is down (status %08x); pciex4_reset=0?\n",
			   pcie_rc[RC_STATUS / 4]);
		return 0;
	}
	if (rp1_rd(0) != RP1_CHIP_ID || rp1_rd(RP1_GEM + GEM_MID) != 0x00070109) {
		uk_pr_warn(DRIVER_NAME ": RP1 or GEM not found in the firmware window\n");
		return 0;
	}
	rc = rp1gem_get_mac(&d->mac);
	if (rc) {
		uk_pr_err(DRIVER_NAME ": no local-mac-address in the DT\n");
		return 0;
	}
#if CONFIG_APPRPINET_RP1GEM_IRQ
	diag.irq_rc = rp1gem_irq_setup(d);
	if (diag.irq_rc)
		uk_pr_warn(DRIVER_NAME ": interrupt setup failed (%d); polling\n", diag.irq_rc);
#endif /* CONFIG_APPRPINET_RP1GEM_IRQ */
	d->netdev.ops = &rp1gem_ops;
	d->netdev.tx_one = rp1gem_xmit;
	d->netdev.rx_one = rp1gem_recv;
	rc = uk_netdev_drv_register(&d->netdev, uk_alloc_get_default(), DRIVER_NAME);
	if (rc < 0) {
		uk_pr_err(DRIVER_NAME ": failed to register: %d\n", rc);
	} else {
		uk_pr_info(DRIVER_NAME ": registered as netdev %d\n", rc);
		diag.registered = 1;
	}
	return 0;
}

/* Frames and bytes received, frames and bytes sent (Ethernet frames, excluding FCS). Read by the per-second display for the video (runner.c in ../rpi-nginx-port) */
void rp1gem_traffic(unsigned long *rx_frames, unsigned long *rx_bytes,
		    unsigned long *tx_frames, unsigned long *tx_bytes)
{
	*rx_frames = diag.rx_frames;
	*rx_bytes = diag.rx_bytes;
	*tx_frames = diag.tx_frames;
	*tx_bytes = diag.tx_bytes;
}

#if CONFIG_APPRPINET_RESULT
/* Add the state and GEM statistics to the result table (after ukresult_begin, before commit) */
void rp1gem_report(void)
{
	ukresult_put("gem_registered", diag.registered);
	ukresult_put("gem_start_rc", (unsigned long)(long)diag.start_rc);
	ukresult_put("gem_link_ms", diag.link_ms);
	ukresult_put("gem_speed", diag.speed * 10 + diag.duplex);
#if CONFIG_APPRPINET_RPIWDT
	ukresult_put("wdt_left", rpiwdt_left());
#endif /* CONFIG_APPRPINET_RPIWDT */
	ukresult_put("gem_bmsr", diag.bmsr);
	ukresult_put("gem_tx_calls", diag.tx_calls);
	ukresult_put("gem_tx_busy", diag.tx_busy);
	ukresult_put("gem_rx_frames", diag.rx_frames);
	ukresult_put("gem_rx_bcast", diag.rx_bcast);
	ukresult_put("gem_rx_mcast", diag.rx_mcast);
	ukresult_put("gem_rx_ucast_us", diag.rx_ucast_us);
	ukresult_put("gem_rx_ucast_other", diag.rx_ucast_other);
	ukresult_put("gem_rx_dhcp", diag.rx_dhcp);
	ukresult_put("gem_last_tx_head", diag.last_tx_head);
	ukresult_put("gem_rx_dropped", diag.rx_dropped);
	ukresult_put("gem_tx_rekick", diag.tx_rekick);
#if CONFIG_APPRPINET_RP1GEM_TXRESYNC
	ukresult_put("gem_tx_resync", diag.tx_resync);
#endif /* CONFIG_APPRPINET_RP1GEM_TXRESYNC */
	ukresult_put("gem_tx_settle", diag.tx_settle);
	ukresult_put("gem_kicker", diag.kicker);
	ukresult_put("gem_kicker_seen", diag.kicker_seen);
	ukresult_put("gem_kicker_rx", diag.kicker_rx);
	ukresult_put("gem_kicker_rx_lost", diag.kicker_rx_lost);
	ukresult_put("gem_rx_underrun", diag.rx_underrun);
	ukresult_put("gem_probe", diag.probe);
	ukresult_put("gem_probe_isr", diag.probe_isr);
	ukresult_put("gem_probe_intstat", diag.probe_intstat);
	ukresult_put("gem_probe_pend", diag.probe_pend);
	ukresult_put("gem_probe_act", diag.probe_act);
	ukresult_put("gem_probe_msix", diag.probe_msix);
	ukresult_put("gem_probe_msix_odd", diag.probe_msix_odd);
	ukresult_put("gem_kicker_stale", diag.kicker_stale);
	ukresult_put("gem_kicker_rx_stale", diag.kicker_rx_stale);
	ukresult_put("gem_kick_tbqp", diag.kick_tbqp);
	ukresult_put("gem_kick_last", diag.kick_last);
	ukresult_put("gem_desc_nc", (unsigned long)(long)diag.desc_nc);
	ukresult_put("gem_irq_rc", (unsigned long)(long)diag.irq_rc);
	ukresult_put("gem_irqs", diag.irqs);
	ukresult_put("gem_irq_rx", diag.irq_rx);
	ukresult_put("gem_irq_tx", diag.irq_tx);
	ukresult_put("gem_irq_tubr", diag.irq_tubr);
	ukresult_put("rp1_bar0", diag.rp1_bar0);
	ukresult_put("rp1_msix_cap", diag.msix_cap);
#if CONFIG_APPRPINET_RP1GEM_COMMCLK
	ukresult_put("pcie_commclk_ns", diag.commclk_ns);
#endif
	ukresult_put("gem_intmod", rp1_rd(RP1_GEM + 0x05c));
	ukresult_put("gem_amp", rp1_rd(RP1_GEM + 0x054));	/* AXI maximum pipeline at the end of the run */
	/* PCIe link power management of the RC and RP1 (read only, ARM_NATIVE_BENCHMARK §1.7): Link Control of the PCI Express capability
	 * (bits 1:0 ASPM L0s/L1) and L1 PM Substates Control 1 (bits 3:0 PCI-PM L1.2/L1.1, ASPM L1.2/L1.1). Under Linux both links have
	 * ASPM L1 on and the substates off. 0 = capability not found
	 */
	{
		unsigned int c, e, side;

		for (side = 0; side < 2; side++) {
			__u32 lnk = 0, l1ss = 0;

			c = (side ? rp1_cfg_rd(0x34) : pcie_rc[0x34 / 4]) & 0xfc;
			while (c) {
				__u32 h = side ? rp1_cfg_rd(c) : pcie_rc[c / 4];

				if ((h & 0xff) == 0x10) {
					lnk = side ? rp1_cfg_rd(c + 0x10) : pcie_rc[(c + 0x10) / 4];
					break;
				}
				c = (h >> 8) & 0xfc;
			}
			for (e = 0x100; e;) {
				__u32 h = side ? rp1_cfg_rd(e) : pcie_rc[e / 4];

				if (h == 0 || h == 0xffffffff)
					break;
				if ((h & 0xffff) == 0x1e) {
					l1ss = side ? rp1_cfg_rd(e + 8) : pcie_rc[(e + 8) / 4];
					break;
				}
				e = (h >> 20) & 0xffc;
			}
			ukresult_put(side ? "pcie_rp1_lnkctl" : "pcie_rc_lnkctl", lnk);
			ukresult_put(side ? "pcie_rp1_l1ss" : "pcie_rc_l1ss", l1ss);
		}
	}
#if CONFIG_APPRPINET_RP1GEM_TRACE
	{
		volatile __u64 *h = (volatile __u64 *)TR_ADDR;
		unsigned long i, p, end = TR_ADDR + 32 + tr_n * sizeof(struct tr_ent);

		h[0] = 0;
		h[1] = tr_n;
		h[2] = TR_N;
		h[3] = 0;
		for (i = 0; i < tr_n; i++) {
			__u64 v;

			memcpy(&v, &tr[i], sizeof(v));
			h[4 + i] = v;
		}
		__asm__ __volatile__("dmb ish" ::: "memory");
		h[0] = TR_MAGIC;
		for (p = TR_ADDR; p < end; p += 64)
			__asm__ __volatile__("dc civac, %0" :: "r" (p) : "memory");
		__asm__ __volatile__("dsb sy" ::: "memory");
		/* the GEM's control and configuration registers at the end of the run, the same list as ../rpi-baremetal-port/tools/
		 * gem-regs.py under Linux (no MAC address registers, no statistics), for pi-dump.py */
		ukdump_begin();
		for (i = 0; i < 0x100; i += 4)
			if (i < 0x088 || i >= 0x0a8)
				ukdump_put(i, rp1_rd(RP1_GEM + i));
		for (i = 0x280; i < 0x2b0; i += 4)
			ukdump_put(i, rp1_rd(RP1_GEM + i));
		ukdump_commit();
		ukresult_put("gem_trace_n", tr_n);
		ukresult_put("gem_rcomp_seen", rcomp_seen);
		ukresult_put("gem_rcomp_late", rcomp_late);
		ukresult_put("gem_rcomp_late_ns", rcomp_late_ns);
		ukresult_put("gem_rcomp_none", rcomp_none);
#if CONFIG_APPRPINET_RP1GEM_HWTS
		ukresult_put("gem_hwts_rx_ok", hwts_rx_ok);
		ukresult_put("gem_hwts_rx_none", hwts_rx_none);
		ukresult_put("gem_hwts_tx_ok", hwts_tx_ok);
		ukresult_put("gem_hwts_tx_none", hwts_tx_none);
		ukresult_put("gem_hwts_cals", hwts_cals);
		ukresult_put("gem_tsu_ti", rp1_rd(RP1_GEM + GEM_TI));
#endif /* CONFIG_APPRPINET_RP1GEM_HWTS */
	}
#endif /* CONFIG_APPRPINET_RP1GEM_TRACE */	/* GEM INTMOD at the end of the run (RX bits 7:0, TX 23:16, 800 ns steps) */
#if CONFIG_APPRPINET_RPIRNG
	{

		ukresult_put("rng_words", rpirng_count());
	}
#endif /* CONFIG_APPRPINET_RPIRNG */
	if (diag.registered) {
		ukresult_put("gem_frames_txed", rp1_rd(RP1_GEM + 0x108));
		ukresult_put("gem_frames_rxed", rp1_rd(RP1_GEM + 0x158));
		ukresult_put("gem_rsr", rp1_rd(RP1_GEM + GEM_RSR));
		ukresult_put("gem_tsr", rp1_rd(RP1_GEM + GEM_TSR));
		ukresult_put("gem_ncr", rp1_rd(RP1_GEM + GEM_NCR));
	}
}
#endif /* CONFIG_APPRPINET_RESULT */

uk_plat_initcall(rp1gem_init, 0);
