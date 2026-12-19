/* rpisd-test.c — read the Pi 5 SD card through ukblkdev (rpisd.c) and leave what was read for comparison with Linux
 * (CONFIG_APPRPIHELLO_RPISD, README §5.0.8)
 *
 * Same checks as sdprobe.c, now through the block device API: CRC32 of sectors 0-7, of the first 8 sectors of partition 1
 * and of the first 2,048 sectors of partition 2 (also per sector, in ukdump, for sdprobe-check.sh), the time of the
 * 1 MiB and of 64 MiB from the start of partition 2 (CRC32 per MiB in ukdump), and a write request, which must fail with -EROFS without reaching
 * the card. Results in the result table; progress also on UART0, and the watchdog is extended at each step.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <uk/alloc.h>
#include <uk/blkdev.h>
#include <uk/event.h>
#include <uk/plat/time.h>
#include <uk/pm.h>
#include "ukresult.h"

extern unsigned long rpisd_reads, rpisd_sectors_read, rpisd_errors;
extern int rpisd_init_rc, rpisd_init_step;
void rpiwdt_kick(void);

#define BIG_SECTORS	(64UL << 11)	/* 64 MiB */
#define CHUNK		256		/* sectors per request (the driver's maximum) */

static __u8 buf[CHUNK * 512] __attribute__((aligned(64)));
static struct uk_blkdev *dev;

/* a crash would end in PSCI SYSTEM_OFF, which powers the Pi 5 off (README §5.0.7); reboot instead */
static int rpisd_test_crash_reboot(void *data __unused)
{
	uk_pm_sysrestart();
	return 0;
}

UK_EVENT_HANDLER(UK_PM_EVENT_SYSCRASH, rpisd_test_crash_reboot);

static void progress(int step)
{
	ukresult_area()->item[0].value = step;
	ukresult_commit();
	printf("RPISD: step %d\n", step);
	rpiwdt_kick();
	__asm__ __volatile__("dsb sy; msr daifclr, #4; isb; msr daifset, #4; isb" ::: "memory");
}

static __u32 crc32_update(__u32 crc, const __u8 *p, unsigned long n)
{
	int k;

	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1));
	}
	return ~crc;
}

static int io(enum uk_blkreq_op op, __sector start, __sector n, void *p)
{
	struct uk_blkreq req;
	int rc;

	uk_blkreq_init(&req, op, start, n, p, NULL, NULL);
	rc = uk_blkdev_queue_submit_one(dev, 0, &req);
	if (!uk_blkdev_status_successful(rc))
		return rc < 0 ? rc : -EIO;
	return uk_blkreq_is_done(&req) ? req.result : -EINPROGRESS;
}

/* CRC32 of n sectors from lba (and per sector into ukdump at dump_base + 4 * i when dump_base is set) */
static int read_crc(const char *key, __sector lba, unsigned long n, unsigned long dump_base, __u32 *out)
{
	__u32 crc = 0;
	unsigned long done = 0, i;
	int rc;

	while (done < n) {
		unsigned long k = n - done > CHUNK ? CHUNK : n - done;

		rc = io(UK_BLKREQ_READ, lba + done, k, buf);
		if (rc) {
			ukresult_put("sd_read_fail_lba", lba + done);
			ukresult_put("sd_read_fail_rc", (unsigned long)(long)rc);
			return rc;
		}
		crc = crc32_update(crc, buf, 512 * k);
		if (dump_base)
			for (i = 0; i < k; i++)
				ukdump_put(dump_base + 4 * (done + i), crc32_update(0, buf + 512 * i, 512));
		done += k;
		if ((done & 0x3fff) == 0)
			rpiwdt_kick();
	}
	ukresult_put(key, crc);
	if (out)
		*out = crc;
	return 0;
}

void rpisd_test_run(void)
{
	struct uk_blkdev_conf conf = { .nb_queues = 1 };
	struct uk_blkdev_queue_conf qconf = { 0 };
	__u32 p_start[2], p_size[2];
	__u64 t0;
	int i, rc;

	ukresult_begin();
	ukdump_begin();
	ukresult_put("sd_progress", 0);
	progress(1);
	ukresult_put("sd_init_rc", (unsigned long)(long)rpisd_init_rc);
	ukresult_put("sd_init_step", rpisd_init_step);
	if (uk_blkdev_count() < 1 || !(dev = uk_blkdev_get(0))) {
		ukresult_put("sd_rc", (unsigned long)-ENODEV);
		goto out;
	}
	qconf.a = uk_alloc_get_default();
	if ((rc = uk_blkdev_configure(dev, &conf)) || (rc = uk_blkdev_queue_configure(dev, 0, 1, &qconf)) ||
	    (rc = uk_blkdev_start(dev))) {
		ukresult_put("sd_rc", (unsigned long)(long)rc);
		goto out;
	}
	ukresult_put("sd_sectors", uk_blkdev_capabilities(dev)->sectors);
	ukresult_put("sd_mode_rdonly", uk_blkdev_capabilities(dev)->mode == 0);
	progress(2);

	/* MBR and the two partitions */
	if ((rc = io(UK_BLKREQ_READ, 0, 1, buf))) {
		ukresult_put("sd_rc", (unsigned long)(long)rc);
		goto out;
	}
	ukresult_put("sd_mbr_sig", buf[510] | buf[511] << 8);
	for (i = 0; i < 2; i++) {
		memcpy(&p_start[i], buf + 446 + 16 * i + 8, 4);
		memcpy(&p_size[i], buf + 446 + 16 * i + 12, 4);
	}
	ukresult_put("sd_p1_start", p_start[0]);
	ukresult_put("sd_p2_start", p_start[1]);
	progress(3);
	if (read_crc("sd_crc_lba0_8", 0, 8, 0x20000, NULL) || read_crc("sd_crc_p1_8", p_start[0], 8, 0x21000, NULL))
		goto out;
	progress(4);
	t0 = ukplat_monotonic_clock();
	if (read_crc("sd_crc_p2_2048", p_start[1], 2048, 0x30000, NULL))
		goto out;
	ukresult_put("sd_p2_1mib_us", (ukplat_monotonic_clock() - t0) / 1000);
	progress(5);
	/* 64 MiB from the start of partition 2, one CRC32 per MiB in ukdump at 0x40000 + 4 * i: ext4 rewrites its headers on every
	 * mount, so the comparison with Linux counts the MiB that match instead of comparing one CRC for all */
	t0 = ukplat_monotonic_clock();
	for (i = 0; i < (int)(BIG_SECTORS >> 11); i++) {
		__u32 c;

		if (read_crc("sd_crc_p2_mib_last", p_start[1] + ((__sector)i << 11), 1UL << 11, 0, &c))
			goto out;
		ukdump_put(0x40000 + 4 * i, c);
		rpiwdt_kick();	/* read_crc() kicks every 8 MiB of one call; these calls are 1 MiB each (PIO: 0.6 s per MiB) */
		ukresult_area()->count--;	/* the per-MiB values are in ukdump, not in the result table */
	}
	ukresult_put("sd_p2_64mib_us", (ukplat_monotonic_clock() - t0) / 1000);
	progress(6);

	/* a write must be refused by the driver (it never reaches the card) */
	ukresult_put("sd_write_rc", (unsigned long)(long)io(UK_BLKREQ_WRITE, p_start[1], 1, buf));
	ukresult_put("sd_rc", 0);
	progress(999);
out:
	ukresult_put("sd_reads", rpisd_reads);
	ukresult_put("sd_sectors_read", rpisd_sectors_read);
	ukresult_put("sd_errors", rpisd_errors);
	printf("RPISD: done\n");
	ukdump_commit();
	ukresult_commit();
}
