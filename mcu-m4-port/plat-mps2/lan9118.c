/* SPDX-License-Identifier: BSD-3-Clause */
/* SMSC LAN9118 Ethernet of the MPS2 (QEMU -M mps2-an386: 0x40200000) as a
 * uknetdev device. Programmed I/O through the FIFOs, one RX and one TX queue.
 * Polling by default (lwIP then polls from a thread); with
 * CONFIG_MPS2_LAN9118_IRQ the RX status FIFO interrupt (NVIC, nvic.c) wakes
 * lwIP's receive path instead. Written against
 * QEMU's model (hw/net/lan9118.c) and the LAN9118 data sheet; not tried on a
 * real board.
 */
#include <string.h>
#include <errno.h>
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/alloc.h>
#include <uk/print.h>
#include <uk/errptr.h>
#include <uk/netdev_driver.h>
#include <uk/netbuf.h>
#include <uk/init.h>
#include <uk/plat/time.h>
#include <mps2/mps2.h>
#if CONFIG_MPS2_LAN9118_IRQ
#include <uk/intctlr.h>
#endif /* CONFIG_MPS2_LAN9118_IRQ */

#define DRIVER_NAME	"lan9118"

#define LAN_BASE	0x40200000
#define RX_DATA		0x00
#define TX_DATA		0x20
#define RX_STATUS	0x40
#define TX_STATUS	0x48
#define ID_REV		0x50
#define INT_CFG		0x54
#define INT_STS		0x58
#define INT_EN		0x5c
#define BYTE_TEST	0x64
#define RX_CFG		0x6c
#define TX_CFG		0x70
#define HW_CFG		0x74
#define RX_FIFO_INF	0x7c
#define TX_FIFO_INF	0x80
#define PMT_CTRL	0x84
#define MAC_CSR_CMD	0xa4
#define MAC_CSR_DATA	0xa8

#define BYTE_TEST_VAL	0x87654321
#define HW_CFG_SRST	(1 << 0)
#define PMT_READY	(1 << 0)
#define TX_CFG_TX_ON	(1 << 1)
#define TX_CFG_TXSAO	(1 << 2)	/* TX status may overrun: no need to read it */
#define CSR_BUSY	(1U << 31)
#define CSR_READ	(1 << 30)
#define MAC_CR		1
#define MAC_ADDRH	2
#define MAC_ADDRL	3
#define MAC_CR_TXEN	(1 << 3)
#define MAC_CR_RXEN	(1 << 2)
#define TXA_FIRST	(1 << 13)
#define TXA_LAST	(1 << 12)
#define RXS_ES		(1 << 15)	/* error summary */
#define INT_CFG_IRQ_EN	(1 << 8)
#define INT_CFG_POL	(1 << 4)	/* active high ... */
#define INT_CFG_TYPE	(1 << 0)	/* ... push-pull */
#define INT_RSFL	(1 << 3)	/* RX status FIFO above its level (0) */

#define FRAME_MAX	1536

struct uk_netdev_rx_queue {
	uk_netdev_alloc_rxpkts alloc_rxpkts;
	void *alloc_rxpkts_argp;
};

struct uk_netdev_tx_queue {
	int unused;
};

struct lan9118_dev {
	struct uk_netdev netdev;
	struct uk_hwaddr mac;
	struct uk_netdev_rx_queue rxq;
	struct uk_netdev_tx_queue txq;
};

static struct lan9118_dev landev;
#if CONFIG_MPS2_LAN9118_IRQ
/* Whether lwIP asked for the RX interrupt (rxq_intr_enable). On an
 * interrupt it is masked in INT_EN until rx_one finds the FIFO empty, as
 * the uknetdev contract asks (same as rp1gem.c of rpi-net-port)
 */
static volatile int rx_intr_req;
unsigned long lan9118_irqs;	/* interrupts taken, for the tests */

#endif /* CONFIG_MPS2_LAN9118_IRQ */
static __u32 frame[FRAME_MAX / 4];

static inline __u32 rd(unsigned long off)
{
	return mps2_read32(LAN_BASE + off);
}

static inline void wr(unsigned long off, __u32 v)
{
	mps2_write32(LAN_BASE + off, v);
}

#if CONFIG_MPS2_LAN9118_IRQ
static void rx_intr_rearm(void)
{
	wr(INT_STS, INT_RSFL);
	wr(INT_EN, rd(INT_EN) | INT_RSFL);
}
#endif /* CONFIG_MPS2_LAN9118_IRQ */

static __u32 mac_csr(int idx, int write, __u32 v)
{
	while (rd(MAC_CSR_CMD) & CSR_BUSY)
		;
	if (write)
		wr(MAC_CSR_DATA, v);
	wr(MAC_CSR_CMD, CSR_BUSY | (write ? 0 : CSR_READ) | idx);
	while (rd(MAC_CSR_CMD) & CSR_BUSY)
		;
	return write ? 0 : rd(MAC_CSR_DATA);
}

static int lan9118_start(struct uk_netdev *n __unused)
{
	mac_csr(MAC_CR, 1, mac_csr(MAC_CR, 0, 0) | MAC_CR_TXEN | MAC_CR_RXEN);
	wr(TX_CFG, TX_CFG_TX_ON | TX_CFG_TXSAO);
	uk_pr_info(DRIVER_NAME ": started\n");
	return 0;
}

static int lan9118_xmit(struct uk_netdev *n __unused,
			struct uk_netdev_tx_queue *q __unused,
			struct uk_netbuf *pkt)
{
	struct uk_netbuf *nb;
	__u8 *w = (__u8 *)frame;
	size_t len = 0, i;

	UK_NETBUF_CHAIN_FOREACH(nb, pkt) {
		if (len + nb->len > FRAME_MAX)
			return -EMSGSIZE;
		memcpy(w + len, nb->data, nb->len);
		len += nb->len;
	}
	/* Wait for room: TX data FIFO free space in bytes, bits 15:0 */
	if ((rd(TX_FIFO_INF) & 0xffff) < len + 8)
		return 0;	/* busy: lwIP retries */
	wr(TX_DATA, TXA_FIRST | TXA_LAST | len);
	wr(TX_DATA, (len << 16) | len);	/* tag = length */
	for (i = 0; i < (len + 3) / 4; i++)
		wr(TX_DATA, frame[i]);
	uk_netbuf_free(pkt);
	return UK_NETDEV_STATUS_SUCCESS;
}

static inline int rx_pending(void)
{
	return (rd(RX_FIFO_INF) >> 16) & 0xff;
}

/* UK_NETDEV_STATUS_MORE if a frame is waiting. Otherwise lwIP stops
 * reading, so with the interrupt the FIFO is re-armed first, and looked at
 * again for a frame that came meanwhile
 */
static int rx_more(void)
{
	if (rx_pending())
		return UK_NETDEV_STATUS_MORE;
#if CONFIG_MPS2_LAN9118_IRQ
	if (rx_intr_req) {
		rx_intr_rearm();
		if (rx_pending())
			return UK_NETDEV_STATUS_MORE;
	}
#endif /* CONFIG_MPS2_LAN9118_IRQ */
	return 0;
}

static int lan9118_recv(struct uk_netdev *n __unused,
			struct uk_netdev_rx_queue *q,
			struct uk_netbuf **pkt)
{
	struct uk_netbuf *nb;
	__u32 st, words, i;
	size_t len;

	/* RX status FIFO used entries, bits 23:16 */
	if (!rx_pending())
		return rx_more();
	if (q->alloc_rxpkts(q->alloc_rxpkts_argp, &nb, 1) != 1) {
#if CONFIG_MPS2_LAN9118_IRQ
		/* lwIP stops reading here: do not leave the interrupt masked */
		if (rx_intr_req)
			rx_intr_rearm();
#endif /* CONFIG_MPS2_LAN9118_IRQ */
		return UK_NETDEV_STATUS_UNDERRUN;	/* leave the frame */
	}

	st = rd(RX_STATUS);
	len = (st >> 16) & 0x3fff;		/* includes the 4-byte FCS */
	words = (len + 3) / 4;
	for (i = 0; i < words; i++) {
		__u32 v = rd(RX_DATA);

		if (i < FRAME_MAX / 4)
			frame[i] = v;
	}
	if ((st & RXS_ES) || len < 18 || len > FRAME_MAX) {
		uk_netbuf_free(nb);
		return rx_more();
	}
	len -= 4;
	if (len > nb->len)
		len = nb->len;
	memcpy(nb->data, frame, len);
	nb->len = len;
	*pkt = nb;
	return UK_NETDEV_STATUS_SUCCESS | rx_more();
}

static void lan9118_info_get(struct uk_netdev *n __unused,
			     struct uk_netdev_info *info)
{
	memset(info, 0, sizeof(*info));
	info->max_rx_queues = 1;
	info->max_tx_queues = 1;
	info->max_mtu = 1500;
	info->ioalign = 4;
#if CONFIG_MPS2_LAN9118_IRQ
	info->features = UK_NETDEV_F_RXQ_INTR;
#else /* !CONFIG_MPS2_LAN9118_IRQ */
	info->features = 0;	/* no interrupts: lwIP polls */
#endif /* !CONFIG_MPS2_LAN9118_IRQ */
}

static int lan9118_configure(struct uk_netdev *n __unused,
			     const struct uk_netdev_conf *conf)
{
	return (conf->nb_rx_queues == 1 && conf->nb_tx_queues == 1) ?
		0 : -EINVAL;
}

static int lan9118_queue_info(uint16_t queue_id,
			      struct uk_netdev_queue_info *qi)
{
	if (queue_id != 0)
		return -EINVAL;
	qi->nb_min = 1;
	qi->nb_max = 1;
	qi->nb_align = 1;
	qi->nb_is_power_of_two = 0;
	return 0;
}

static int lan9118_rxq_info_get(struct uk_netdev *n __unused,
				uint16_t queue_id,
				struct uk_netdev_queue_info *qi)
{
	return lan9118_queue_info(queue_id, qi);
}

static int lan9118_txq_info_get(struct uk_netdev *n __unused,
				uint16_t queue_id,
				struct uk_netdev_queue_info *qi)
{
	return lan9118_queue_info(queue_id, qi);
}

static struct uk_netdev_rx_queue *
lan9118_rxq_configure(struct uk_netdev *n, uint16_t queue_id,
		      uint16_t nb_desc __unused,
		      struct uk_netdev_rxqueue_conf *conf)
{
	struct lan9118_dev *d = __containerof(n, struct lan9118_dev, netdev);

	if (queue_id != 0 || !conf->alloc_rxpkts)
		return ERR2PTR(-EINVAL);
	d->rxq.alloc_rxpkts = conf->alloc_rxpkts;
	d->rxq.alloc_rxpkts_argp = conf->alloc_rxpkts_argp;
	return &d->rxq;
}

static struct uk_netdev_tx_queue *
lan9118_txq_configure(struct uk_netdev *n, uint16_t queue_id,
		      uint16_t nb_desc __unused,
		      struct uk_netdev_txqueue_conf *conf __unused)
{
	struct lan9118_dev *d = __containerof(n, struct lan9118_dev, netdev);

	if (queue_id != 0)
		return ERR2PTR(-EINVAL);
	return &d->txq;
}

static const struct uk_hwaddr *lan9118_hwaddr_get(struct uk_netdev *n)
{
	return &__containerof(n, struct lan9118_dev, netdev)->mac;
}

static uint16_t lan9118_mtu_get(struct uk_netdev *n __unused)
{
	return 1500;
}

static unsigned lan9118_promisc_get(struct uk_netdev *n __unused)
{
	return 0;
}

static const char *lan9118_einfo_get(struct uk_netdev *n __unused,
				     enum uk_netdev_einfo_type t)
{
	static const char cidr[] = CONFIG_MPS2_LAN9118_IPV4;
	static const char gw[] = CONFIG_MPS2_LAN9118_GW;

	if (t == UK_NETDEV_IPV4_CIDR && cidr[0])
		return cidr;
	if (t == UK_NETDEV_IPV4_GW && gw[0])
		return gw;
	return NULL;	/* lwIP uses DHCP */
}

#if CONFIG_MPS2_LAN9118_IRQ
static int lan9118_irq(void *arg)
{
	struct lan9118_dev *d = arg;
	__u32 sts = rd(INT_STS) & rd(INT_EN);

	lan9118_irqs++;
	if ((sts & INT_RSFL) && rx_intr_req) {
		/* Mask until rx_one has emptied the FIFO */
		wr(INT_EN, rd(INT_EN) & ~INT_RSFL);
		wr(INT_STS, INT_RSFL);
		uk_netdev_drv_rx_event(&d->netdev, 0);
	} else {
		wr(INT_STS, sts);
	}
	return 1;
}

static int lan9118_rxq_intr_enable(struct uk_netdev *n __unused,
				   struct uk_netdev_rx_queue *q __unused)
{
	rx_intr_req = 1;
	rx_intr_rearm();
	/* Frames that came before: the caller reads them (returns 1) */
	return ((rd(RX_FIFO_INF) >> 16) & 0xff) ? 1 : 0;
}

static int lan9118_rxq_intr_disable(struct uk_netdev *n __unused,
				    struct uk_netdev_rx_queue *q __unused)
{
	rx_intr_req = 0;
	wr(INT_EN, rd(INT_EN) & ~INT_RSFL);
	return 0;
}
#endif /* CONFIG_MPS2_LAN9118_IRQ */

static const struct uk_netdev_ops lan9118_ops = {
	.info_get = lan9118_info_get,
	.configure = lan9118_configure,
	.rxq_info_get = lan9118_rxq_info_get,
	.txq_info_get = lan9118_txq_info_get,
	.rxq_configure = lan9118_rxq_configure,
	.txq_configure = lan9118_txq_configure,
	.start = lan9118_start,
	.hwaddr_get = lan9118_hwaddr_get,
	.mtu_get = lan9118_mtu_get,
	.promiscuous_get = lan9118_promisc_get,
	.einfo_get = lan9118_einfo_get,
#if CONFIG_MPS2_LAN9118_IRQ
	.rxq_intr_enable = lan9118_rxq_intr_enable,
	.rxq_intr_disable = lan9118_rxq_intr_disable,
#endif /* CONFIG_MPS2_LAN9118_IRQ */
};

static int lan9118_init(struct uk_init_ctx *ictx __unused)
{
	struct lan9118_dev *d = &landev;
	__u32 h, l;
	__nsec t0;
	int rc;

	if (rd(BYTE_TEST) != BYTE_TEST_VAL) {
		uk_pr_warn(DRIVER_NAME ": not found (BYTE_TEST %08x)\n",
			   rd(BYTE_TEST));
		return 0;
	}
	wr(HW_CFG, HW_CFG_SRST);
	t0 = ukplat_monotonic_clock();
	while ((rd(HW_CFG) & HW_CFG_SRST) || !(rd(PMT_CTRL) & PMT_READY)) {
		if (ukplat_monotonic_clock() - t0 > 100000000) {
			uk_pr_err(DRIVER_NAME ": reset timed out\n");
			return 0;
		}
	}
	wr(INT_EN, 0);
	wr(RX_CFG, 0);
	h = mac_csr(MAC_ADDRH, 0, 0);
	l = mac_csr(MAC_ADDRL, 0, 0);
	d->mac.addr_bytes[0] = l;
	d->mac.addr_bytes[1] = l >> 8;
	d->mac.addr_bytes[2] = l >> 16;
	d->mac.addr_bytes[3] = l >> 24;
	d->mac.addr_bytes[4] = h;
	d->mac.addr_bytes[5] = h >> 8;
	uk_pr_info(DRIVER_NAME ": ID_REV %08x, MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
		   rd(ID_REV), d->mac.addr_bytes[0], d->mac.addr_bytes[1],
		   d->mac.addr_bytes[2], d->mac.addr_bytes[3],
		   d->mac.addr_bytes[4], d->mac.addr_bytes[5]);

	d->netdev.ops = &lan9118_ops;
	d->netdev.tx_one = lan9118_xmit;
	d->netdev.rx_one = lan9118_recv;
#if CONFIG_MPS2_LAN9118_IRQ
	{
		struct uk_intctlr_irq irq = {
			.id = CONFIG_MPS2_LAN9118_IRQ_NUM,
			.trigger = UK_INTCTLR_IRQ_TRIGGER_LEVEL,
		};

		wr(INT_STS, ~0U);
		wr(INT_CFG, INT_CFG_IRQ_EN | INT_CFG_POL | INT_CFG_TYPE);
		rc = uk_intctlr_irq_configure(&irq);
		if (!rc)
			rc = uk_intctlr_irq_register(irq.id, lan9118_irq, d);
		if (rc) {
			uk_pr_err(DRIVER_NAME ": IRQ %d: %d\n", irq.id, rc);
			return 0;
		}
		uk_pr_info(DRIVER_NAME ": RX interrupt on NVIC line %d\n",
			   irq.id);
	}
#endif /* CONFIG_MPS2_LAN9118_IRQ */
	rc = uk_netdev_drv_register(&d->netdev, uk_alloc_get_default(),
				    DRIVER_NAME);
	if (rc < 0)
		uk_pr_err(DRIVER_NAME ": failed to register: %d\n", rc);
	else
		uk_pr_info(DRIVER_NAME ": registered as netdev %d\n", rc);
	return 0;
}

uk_plat_initcall(lan9118_init, 0);
