/* rpisd.c — read-only block device for the Pi 5 SD card, registered with ukblkdev (CONFIG_APPRPIHELLO_RPISD)
 *
 * The step after sdprobe.c (README §5.0.8). The card holds the Pi's Linux, so the device is O_RDONLY: there is no command
 * here that writes to the card (no CMD24, CMD25, CMD6 or ACMD23), and a write request fails with -EROFS. Power, signalling
 * voltage and the full reset of the controller are left as the firmware set them (sdprobe.c found that this works).
 *  - Identification at 400 kHz as in sdprobe.c, then ACMD6 (bus width; changes no data) for a 4-bit bus at 25 MHz
 *  - Reads: CMD18 with auto CMD12, by ADMA2 into a static bounce buffer that is then copied to the caller (the caller's
 *    buffer may be at a virtual address that is not its physical address, e.g. RPI_HEAPSPREAD). PIO with CMD17 when
 *    CONFIG_RPISD_PIO is set
 *  - Requests complete inside submit_one (polling, no interrupts), so uk_blkdev_sync_read() returns at once
 * The cfg block of the controller (0x1000fff400) is not touched: reading all of it raised an SError (README §5.0.7).
 * Controller: BCM2712 SDHCI, DT /soc@107c000000/mmc@fff000, host 0x1000fff000, 200 MHz base clock from the firmware.
 */
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <string.h>
#include <uk/alloc.h>
#include <uk/arch/types.h>
#include <uk/blkdev_driver.h>
#include <uk/init.h>
#include <uk/plat/time.h>
#include <uk/print.h>

#define DRIVER_NAME	"rpisd"
#define SD_HOST		0x1000fff000UL
/* DMA addresses as the SD controller sees memory (README §5.0.8: dma-ranges of /soc@107c000000) */
#define SD_DMA_OFFSET	CONFIG_RPISD_DMA_OFFSET

#define R_SDMA		0x00
#define R_BLK		0x04
#define R_ARG		0x08
#define R_CMD		0x0c
#define R_RESP0		0x10
#define R_DATA		0x20
#define R_PRESENT	0x24
#define R_HC1		0x28
#define R_CLK		0x2c
#define R_INT		0x30
#define R_INT_EN	0x34
#define R_SIG_EN	0x38
#define R_HC2		0x3c
#define R_CAPS		0x40
#define R_ADMA_ERR	0x54
#define R_ADMA_LO	0x58
#define R_ADMA_HI	0x5c

#define PS_CMD_INHIBIT	(1u << 0)
#define PS_DAT_INHIBIT	(1u << 1)
#define INT_CC		(1u << 0)
#define INT_TC		(1u << 1)
#define INT_BRR		(1u << 5)
#define INT_ERR		(1u << 15)
#define CLK_INT_EN	(1u << 0)
#define CLK_INT_STABLE	(1u << 1)
#define CLK_SD_EN	(1u << 2)
#define SRST_CMD	(1u << 25)
#define SRST_DAT	(1u << 26)
#define HC1_4BIT	(1u << 1)
#define HC1_ADMA32	(2u << 3)	/* DMA select: ADMA2, 32-bit addresses */

#define RSP_NONE	0x00
#define RSP_136		0x09
#define RSP_48		0x1a
#define RSP_48B		0x1b
#define RSP_R3		0x02
#define CMD_DATA	0x20
#define TM_DMA		(1u << 0)
#define TM_BCNT		(1u << 1)
#define TM_ACMD12	(1u << 2)
#define TM_READ		(1u << 4)
#define TM_MULTI	(1u << 5)

/* ADMA2, 32-bit: one descriptor moves up to 64 KiB (length 0 means 65536) */
#define ADMA_VALID	(1u << 0)
#define ADMA_END	(1u << 1)
#define ADMA_TRAN	(2u << 4)
#define BOUNCE_BYTES	(128UL << 10)
#define ADMA_NDESC	(BOUNCE_BYTES / (64UL << 10))
#define MAX_SECTORS	(BOUNCE_BYTES / 512)	/* per read_blocks() call (and per request, as offered to callers) */

struct adma_desc {
	__u16 attr;
	__u16 len;
	__u32 addr;
};

static volatile __u32 *const host = (volatile __u32 *)SD_HOST;
#if !CONFIG_RPISD_PIO
static __u8 bounce[BOUNCE_BYTES] __attribute__((aligned(64)));
static struct adma_desc adma[ADMA_NDESC] __attribute__((aligned(64)));
#endif /* !CONFIG_RPISD_PIO */
#if CONFIG_RPISD_PIO
#define READ_MODE	"PIO"
#else
#define READ_MODE	"ADMA2"
#endif

struct rpisd_dev {
	struct uk_blkdev blkdev;
	struct uk_blkdev_queue *queue;
	__u32 rca;
	__u32 base_hz;
	__u64 sectors;
};

static struct rpisd_dev sd;

/* counts for the test (main.c reads them) */
unsigned long rpisd_reads, rpisd_sectors_read, rpisd_errors;
int rpisd_init_rc, rpisd_init_step;

static __u32 rd(unsigned int off) { return host[off / 4]; }
static void wr(unsigned int off, __u32 v) { host[off / 4] = v; }

static __u64 now_us(void)
{
	return ukplat_monotonic_clock() / 1000;
}

static int wait_reg(unsigned int off, __u32 mask, __u32 want, __u64 us)
{
	__u64 end = now_us() + us;

	while ((rd(off) & mask) != want)
		if (now_us() > end)
			return -1;
	return 0;
}

static void reset_lines(void)
{
	wr(R_CLK, rd(R_CLK) | SRST_CMD | SRST_DAT);
	wait_reg(R_CLK, SRST_CMD | SRST_DAT, 0, 100000);
}

static int cmd(unsigned int idx, __u32 arg, unsigned int rsp, __u32 tmode, __u32 resp[4])
{
	__u32 st;
	int i;

	if (wait_reg(R_PRESENT, PS_CMD_INHIBIT | ((rsp & 3) == 3 || (rsp & CMD_DATA) ? PS_DAT_INHIBIT : 0), 0, 100000))
		return -EBUSY;
	wr(R_INT, 0xffffffff);
	wr(R_ARG, arg);
	wr(R_CMD, (idx << 24) | (rsp << 16) | tmode);
	if (wait_reg(R_INT, INT_CC | INT_ERR, INT_CC, 500000)) {
		st = rd(R_INT);
		reset_lines();
		wr(R_INT, 0xffffffff);
		return (st & INT_ERR) ? -EIO : -ETIMEDOUT;
	}
	wr(R_INT, INT_CC);
	for (i = 0; resp && i < 4; i++)
		resp[i] = rd(R_RESP0 + 4 * i);
	if ((rsp & 3) == 3 && wait_reg(R_INT, INT_TC, INT_TC, 500000))
		return -ETIMEDOUT;
	return 0;
}

static int acmd(unsigned int idx, __u32 arg, unsigned int rsp, __u32 rca, __u32 resp[4])
{
	int rc = cmd(55, rca << 16, RSP_48, 0, NULL);

	return rc ? rc : cmd(idx, arg, rsp, 0, resp);
}

static int set_clock(__u32 base_hz, __u32 hz)
{
	__u32 div = (base_hz + 2 * hz - 1) / (2 * hz), c;

	if (div > 0x3ff)
		div = 0x3ff;
	c = rd(R_CLK) & ~0xffffu;
	wr(R_CLK, c);
	c |= ((div & 0xff) << 8) | ((div >> 8) << 6) | CLK_INT_EN;
	wr(R_CLK, c);
	if (wait_reg(R_CLK, CLK_INT_STABLE, CLK_INT_STABLE, 100000))
		return -1;
	wr(R_CLK, c | CLK_SD_EN);
	return (int)(base_hz / (2 * div));
}

#if !CONFIG_RPISD_PIO
static void cache_clean_inval(void *p, unsigned long n)
{
	unsigned long a = (unsigned long)p & ~63UL, end = (unsigned long)p + n;

	for (; a < end; a += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static void cache_inval(void *p, unsigned long n)
{
	unsigned long a = (unsigned long)p & ~63UL, end = (unsigned long)p + n;

	for (; a < end; a += 64)
		__asm__ __volatile__("dc ivac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

#endif /* !CONFIG_RPISD_PIO */

#if CONFIG_RPISD_PIO
/* CMD17 one block at a time, by PIO (as sdprobe.c) */
static int read_blocks(__u32 lba, unsigned int n, __u8 *buf)
{
	unsigned int b;
	int rc, i;

	for (b = 0; b < n; b++) {
		wr(R_BLK, (1u << 16) | 512);
		rc = cmd(17, lba + b, RSP_48 | CMD_DATA, TM_READ, NULL);
		if (rc)
			return rc;
		if (wait_reg(R_INT, INT_BRR | INT_ERR, INT_BRR, 500000))
			return -EIO;
		wr(R_INT, INT_BRR);
		for (i = 0; i < 128; i++) {
			__u32 w = rd(R_DATA);

			memcpy(buf + 512 * b + 4 * i, &w, 4);
		}
		if (wait_reg(R_INT, INT_TC | INT_ERR, INT_TC, 500000))
			return -EIO;
		wr(R_INT, INT_TC);
	}
	return 0;
}
#else /* !CONFIG_RPISD_PIO */
/* CMD18 + auto CMD12, ADMA2 into the bounce buffer (n <= BOUNCE_BYTES / 512) */
static int read_blocks(__u32 lba, unsigned int n, __u8 *buf)
{
	unsigned long bytes = 512UL * n, off, dma = (unsigned long)bounce + SD_DMA_OFFSET;
	unsigned int k = 0;
	__u32 st;
	int rc;

	for (off = 0; off < bytes; off += 64UL << 10, k++) {
		unsigned long len = bytes - off < (64UL << 10) ? bytes - off : (64UL << 10);

		adma[k].addr = (__u32)(dma + off);
		adma[k].len = (__u16)(len & 0xffff);	/* 0 = 65536 */
		adma[k].attr = ADMA_VALID | ADMA_TRAN | (off + len >= bytes ? ADMA_END : 0);
	}
	cache_clean_inval(adma, sizeof(adma));
	cache_clean_inval(bounce, bytes);	/* no dirty line may be written back over what the DMA puts there */
	wr(R_ADMA_LO, (__u32)((unsigned long)adma + SD_DMA_OFFSET));
	wr(R_ADMA_HI, (__u32)(((unsigned long)adma + SD_DMA_OFFSET) >> 32));
	wr(R_BLK, (n << 16) | 512);
	rc = cmd(n > 1 ? 18 : 17, lba, RSP_48 | CMD_DATA,
		 TM_DMA | TM_READ | (n > 1 ? TM_MULTI | TM_BCNT | TM_ACMD12 : 0), NULL);
	if (rc)
		return rc;
	if (wait_reg(R_INT, INT_TC | INT_ERR, INT_TC, 2000000)) {
		st = rd(R_INT);
		uk_pr_err(DRIVER_NAME ": read of %u blocks at %u failed: int 0x%x, ADMA error 0x%x\n",
			  n, lba, st, rd(R_ADMA_ERR));
		reset_lines();
		wr(R_INT, 0xffffffff);
		return -EIO;
	}
	wr(R_INT, INT_TC);
	cache_inval(bounce, bytes);
	memcpy(buf, bounce, bytes);
	return 0;
}
#endif /* !CONFIG_RPISD_PIO */

static int card_init(void)
{
	__u32 resp[4], caps, ocr = 0;
	int i, rc;

	rpisd_init_step = 1;
	caps = rd(R_CAPS);
	sd.base_hz = ((caps >> 8) & 0xff) * 1000000u;
	if (!sd.base_hz)
		return -ENODEV;
	reset_lines();
	wr(R_INT_EN, 0xffffffff);
	wr(R_SIG_EN, 0);
	wr(R_CLK, (rd(R_CLK) & ~(0xfu << 16)) | (0xeu << 16));
	wr(R_HC1, rd(R_HC1) & ~(HC1_4BIT | (1u << 2) | (1u << 5) | (3u << 3)));
	wr(R_HC2, rd(R_HC2) & ~((1u << 31) | (7u << 16)));
	if (set_clock(sd.base_hz, 400000) < 0)
		return -ETIMEDOUT;
	rpisd_init_step = 2;
	if ((rc = cmd(0, 0, RSP_NONE, 0, NULL)))
		return rc;
	rc = cmd(8, 0x1aa, RSP_48, 0, resp);
	if (rc || (resp[0] & 0xfff) != 0x1aa)
		return rc ? rc : -ENODEV;
	rpisd_init_step = 3;
	for (i = 0; i < 1000; i++) {
		if ((rc = acmd(41, 0x40ff8000, RSP_R3, 0, resp)))
			return rc;
		ocr = resp[0];
		if (ocr & (1u << 31))
			break;
		{
			__u64 e = now_us() + 1000;

			while (now_us() < e)
				;
		}
	}
	if (!(ocr & (1u << 31)) || !(ocr & (1u << 30)))	/* busy, or not SDHC/SDXC (block addressing) */
		return -ENODEV;
	rpisd_init_step = 4;
	if ((rc = cmd(2, 0, RSP_136, 0, resp)) || (rc = cmd(3, 0, RSP_48, 0, resp)))
		return rc;
	sd.rca = resp[0] >> 16;
	if ((rc = cmd(9, sd.rca << 16, RSP_136, 0, resp)))
		return rc;
	/* CSD version 2: C_SIZE is response bits 61:40 (R2 is stored without its CRC byte) */
	sd.sectors = ((__u64)((resp[1] >> 8) & 0x3fffff) + 1) * 1024;
	if ((rc = cmd(7, sd.rca << 16, RSP_48B, 0, resp)))
		return rc;
	rpisd_init_step = 5;
	/* 4-bit bus: ACMD6 with argument 2, then the host side */
	if ((rc = acmd(6, 2, RSP_48, sd.rca, resp)))
		return rc;
	wr(R_HC1, (rd(R_HC1) | HC1_4BIT)
#if !CONFIG_RPISD_PIO
	   | HC1_ADMA32
#endif /* !CONFIG_RPISD_PIO */
	   );
	if (set_clock(sd.base_hz, 25000000) < 0)
		return -ETIMEDOUT;
	rpisd_init_step = 6;
	return 0;
}

/* ukblkdev callbacks */
static int rpisd_submit_one(struct uk_blkdev *dev __unused, struct uk_blkdev_queue *queue __unused,
			    struct uk_blkreq *req)
{
	__sector done = 0;
	int rc = 0;

	if (req->operation != UK_BLKREQ_READ) {
		rc = -EROFS;
	} else if (req->start_sector + req->nb_sectors > sd.sectors) {
		rc = -EINVAL;
	} else {
		while (done < req->nb_sectors) {
			unsigned int n = req->nb_sectors - done > MAX_SECTORS ? MAX_SECTORS
										    : req->nb_sectors - done;

			rc = read_blocks(req->start_sector + done, n, (__u8 *)req->aio_buf + 512 * done);
			if (rc)
				break;
			done += n;
		}
		rpisd_reads++;
		rpisd_sectors_read += done;
	}
	if (rc)
		rpisd_errors++;
	req->result = rc;
	uk_store_n(&req->state.counter, UK_BLKREQ_FINISHED);
	if (req->cb)
		req->cb(req, req->cb_cookie);
	return UK_BLKDEV_STATUS_SUCCESS | UK_BLKDEV_STATUS_MORE;
}

static int rpisd_finish_reqs(struct uk_blkdev *dev __unused, struct uk_blkdev_queue *queue __unused)
{
	return 0;	/* requests finish in submit_one */
}

static void rpisd_get_info(struct uk_blkdev *dev __unused, struct uk_blkdev_info *info)
{
	info->max_queues = 1;
}

static int rpisd_configure(struct uk_blkdev *dev __unused, const struct uk_blkdev_conf *conf __unused)
{
	return 0;
}

static int rpisd_queue_get_info(struct uk_blkdev *dev __unused, uint16_t q __unused, struct uk_blkdev_queue_info *qi)
{
	qi->nb_max = 1;
	qi->nb_min = 1;
	qi->nb_align = 1;
	qi->nb_is_power_of_two = 1;
	return 0;
}

static struct uk_blkdev_queue *rpisd_queue_configure(struct uk_blkdev *dev __unused, uint16_t q __unused,
						     uint16_t nb_desc __unused,
						     const struct uk_blkdev_queue_conf *conf __unused)
{
	static char token;

	sd.queue = (struct uk_blkdev_queue *)&token;	/* nothing to keep per queue */
	return sd.queue;
}

static int rpisd_start(struct uk_blkdev *dev __unused)
{
	return 0;
}

static int rpisd_stop(struct uk_blkdev *dev __unused)
{
	return 0;
}

static int rpisd_queue_unconfigure(struct uk_blkdev *dev __unused, struct uk_blkdev_queue *q __unused)
{
	return 0;
}

static int rpisd_unconfigure(struct uk_blkdev *dev __unused)
{
	return 0;
}

static int rpisd_intr(struct uk_blkdev *dev __unused, struct uk_blkdev_queue *q __unused)
{
	return -ENOTSUP;	/* polling only */
}

static const struct uk_blkdev_ops rpisd_ops = {
	.get_info = rpisd_get_info,
	.dev_configure = rpisd_configure,
	.queue_get_info = rpisd_queue_get_info,
	.queue_configure = rpisd_queue_configure,
	.dev_start = rpisd_start,
	.dev_stop = rpisd_stop,
	.queue_intr_enable = rpisd_intr,
	.queue_intr_disable = rpisd_intr,
	.queue_unconfigure = rpisd_queue_unconfigure,
	.dev_unconfigure = rpisd_unconfigure,
};

static int rpisd_init(struct uk_init_ctx *ictx __unused)
{
	int rc;

	rc = card_init();
	rpisd_init_rc = rc;
	if (rc) {
		uk_pr_err(DRIVER_NAME ": card not ready (step %d): %d\n", rpisd_init_step, rc);
		return 0;
	}
	sd.blkdev.submit_one = rpisd_submit_one;
	sd.blkdev.finish_reqs = rpisd_finish_reqs;
	sd.blkdev.dev_ops = &rpisd_ops;
	sd.blkdev.capabilities.sectors = sd.sectors;
	sd.blkdev.capabilities.ssize = 512;
	sd.blkdev.capabilities.mode = O_RDONLY;
	sd.blkdev.capabilities.max_sectors_per_req = MAX_SECTORS;
	sd.blkdev.capabilities.ioalign = 1;
	rc = uk_blkdev_drv_register(&sd.blkdev, uk_alloc_get_default(), DRIVER_NAME);
	uk_pr_info(DRIVER_NAME ": %lu sectors, 4-bit, %s, blkdev %d\n", (unsigned long)sd.sectors,
		   READ_MODE, rc);
	return 0;
}

uk_lib_initcall(rpisd_init, 0);
