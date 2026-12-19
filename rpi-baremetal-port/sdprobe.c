/* sdprobe.c — read the Pi 5 SD card from bare metal, read only (CONFIG_APPRPIHELLO_SDPROBE)
 *
 * The first step of an SD card driver (README §5.0.7). The card holds the Pi's Linux, so this file has no command
 * that writes to the card (no CMD24, CMD25, CMD6 or ACMD23) and does not touch the power, the signalling voltage or
 * the full reset of the controller; the firmware set those up when it read the kernel from the card.
 *  1. Copy the controller's host registers as the firmware leaves them (ukdump: 0x1000 + offset). The cfg block
 *     is left alone: reading all of it raised an SError, which crashed the probe (see sdprobe_run)
 *  2. Reset only the command and data lines, identify the card at 400 kHz (CMD0, CMD8, ACMD41, CMD2, CMD3, CMD9),
 *     select it (CMD7) and go to 25 MHz with a 1-bit bus
 *  3. Read sectors with CMD17 (single block, PIO): the MBR, the first sectors of the two partitions, and 1 MiB from
 *     the start of partition 2 for the speed. CRC32 (zlib) of each range goes to the result table, the MBR itself to
 *     ukdump (0x10000 + offset), so sdprobe-check.sh can compare them with what Linux reads with dd
 * Controller: BCM2712 SDHCI (DT /soc@107c000000/mmc@fff000, compatible brcm,bcm2712-sdhci, host 0x1000fff000 and
 * cfg 0x1000fff400). Register layout from the SD Host Controller Simplified Specification v4.20; the firmware leaves a
 * 200 MHz base clock (Linux: /sys/kernel/debug/mmc0/ios), checked against the capabilities register here.
 * All accesses are 32-bit, as in sdhci-brcmstb's register helpers for this SoC.
 */
#include <stdio.h>
#include <string.h>
#include <uk/arch/types.h>
#include <uk/plat/time.h>
#include <uk/event.h>
#include <uk/pm.h>
#include "ukresult.h"

#define SD_HOST		0x1000fff000UL
#define SD_CFG		0x1000fff400UL

/* SDHCI registers (32-bit offsets) */
#define R_BLK		0x04	/* block size [15:0], block count [31:16] */
#define R_ARG		0x08
#define R_CMD		0x0c	/* transfer mode [15:0], command [31:16] */
#define R_RESP0		0x10
#define R_DATA		0x20
#define R_PRESENT	0x24
#define R_HC1		0x28	/* host control 1 [7:0], power [15:8], block gap [23:16], wakeup [31:24] */
#define R_CLK		0x2c	/* clock control [15:0], timeout [23:16], software reset [31:24] */
#define R_INT		0x30	/* normal [15:0], error [31:16] */
#define R_INT_EN	0x34
#define R_SIG_EN	0x38
#define R_HC2		0x3c	/* auto CMD error [15:0], host control 2 [31:16] */
#define R_CAPS		0x40
#define R_CAPS1		0x44
#define R_VER		0xfc	/* host version [31:16] */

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

/* command register: index [13:8], data present 5, index check 4, CRC check 3, response 1:0 */
#define RSP_NONE	0x00
#define RSP_136		0x09	/* R2: CRC check */
#define RSP_48		0x1a	/* R1, R6, R7: index and CRC check */
#define RSP_48B		0x1b	/* R1b */
#define RSP_R3		0x02	/* R3 (OCR): no checks */
#define CMD_DATA	0x20
#define TM_READ		(1u << 4)

static volatile __u32 *const host = (volatile __u32 *)SD_HOST;
static int err_step;

void rpiwdt_kick(void);

/* After a crash Unikraft calls PSCI SYSTEM_OFF, which on the Pi 5 powers the board off and stops the watchdog too
 * (2026-11-03: twice someone had to power-cycle it). Reboot instead, so that it comes back to Linux and the result
 * table survives
 */
static int sdprobe_crash_reboot(void *data __unused)
{
	uk_pm_sysrestart();
}

UK_EVENT_HANDLER(UK_PM_EVENT_SYSCRASH, sdprobe_crash_reboot);

/* How far it got: item 0 of the result table, committed to RAM at each step, so that it can be read after the
 * watchdog resets a stall (a reset keeps RAM; a power cycle does not). Also printed (UART0) and the watchdog extended
 */
static void progress(int step)
{
	ukresult_area()->item[0].value = step;
	ukresult_commit();
	printf("SDPROBE: step %d\n", step);
	rpiwdt_kick();
	/* A bus error on a register read arrives later as an SError, which is masked here. Let any pending one in now,
	 * so that the crash names the step that caused it (2026-11-03: one arrived after the probe had finished) */
	__asm__ __volatile__("dsb sy; msr daifclr, #4; isb; msr daifset, #4; isb" ::: "memory");
}

static __u32 rd(unsigned off) { return host[off / 4]; }
static void wr(unsigned off, __u32 v) { host[off / 4] = v; }

static __u64 now_us(void)
{
	return ukplat_monotonic_clock() / 1000;
}

/* wait until (reg & mask) == want, at most us microseconds; 0 on success */
static int wait_reg(unsigned off, __u32 mask, __u32 want, __u64 us)
{
	__u64 end = now_us() + us;

	while ((rd(off) & mask) != want)
		if (now_us() > end)
			return -1;
	return 0;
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

/* Issue a command; returns 0 or a negative step-local error. resp gets R_RESP0..3 */
static int cmd(unsigned idx, __u32 arg, unsigned rsp, __u32 tmode, __u32 resp[4])
{
	__u32 st;
	int i;

	if (wait_reg(R_PRESENT, PS_CMD_INHIBIT | ((rsp & 3) == 3 || (rsp & CMD_DATA) ? PS_DAT_INHIBIT : 0), 0, 100000))
		return -1;
	wr(R_INT, 0xffffffff);
	wr(R_ARG, arg);
	wr(R_CMD, (idx << 24) | (rsp << 16) | tmode);
	if (wait_reg(R_INT, INT_CC | INT_ERR, INT_CC, 500000)) {
		st = rd(R_INT);
		wr(R_INT, 0xffffffff);
		wr(R_CLK, rd(R_CLK) | SRST_CMD);
		wait_reg(R_CLK, SRST_CMD, 0, 100000);
		return (st & INT_ERR) ? -(int)(st >> 16) - 2 : -2;
	}
	wr(R_INT, INT_CC);
	for (i = 0; resp && i < 4; i++)
		resp[i] = rd(R_RESP0 + 4 * i);
	if ((rsp & 3) == 3 && wait_reg(R_INT, INT_TC, INT_TC, 500000))	/* R1b: wait for busy to end */
		return -3;
	return 0;
}

static int acmd(unsigned idx, __u32 arg, unsigned rsp, __u32 rca, __u32 resp[4])
{
	int rc = cmd(55, rca << 16, RSP_48, 0, NULL);

	return rc ? rc : cmd(idx, arg, rsp, 0, resp);
}

/* SD clock = base / (2 * div), div 10 bits (0 = base) */
static int set_clock(__u32 base_hz, __u32 hz)
{
	__u32 div = (base_hz + 2 * hz - 1) / (2 * hz), c;

	if (div > 0x3ff)
		div = 0x3ff;
	c = rd(R_CLK) & ~0xffffu;
	wr(R_CLK, c);					/* SD clock and internal clock off */
	c |= ((div & 0xff) << 8) | ((div >> 8) << 6) | CLK_INT_EN;
	wr(R_CLK, c);
	if (wait_reg(R_CLK, CLK_INT_STABLE, CLK_INT_STABLE, 100000))
		return -1;
	wr(R_CLK, c | CLK_SD_EN);
	return (int)(base_hz / (2 * div));
}

/* CMD17: read one 512-byte block (sector number for SDHC/SDXC) */
static int read_block(__u32 lba, __u8 *buf)
{
	__u32 resp[4];
	int rc, i;

	wr(R_BLK, (1u << 16) | 512);
	rc = cmd(17, lba, RSP_48 | CMD_DATA, TM_READ, resp);
	if (rc)
		return rc;
	if (wait_reg(R_INT, INT_BRR | INT_ERR, INT_BRR, 500000))
		return -10 - (int)(rd(R_INT) >> 16);
	wr(R_INT, INT_BRR);
	for (i = 0; i < 128; i++) {
		__u32 w = rd(R_DATA);

		memcpy(buf + 4 * i, &w, 4);
	}
	if (wait_reg(R_INT, INT_TC | INT_ERR, INT_TC, 500000))
		return -20 - (int)(rd(R_INT) >> 16);
	wr(R_INT, INT_TC);
	return 0;
}

/* CRC32 of the whole range goes to the result table, and the CRC32 of each sector to ukdump at dump_base + 4 * i, so
 * that the sectors that differ from what Linux reads later can be named (file system headers change on every mount) */
static int read_crc(const char *key, __u32 lba, unsigned n, unsigned long dump_base, __u32 *crc_out)
{
	static __u8 buf[512];
	__u32 crc = 0;
	unsigned i;
	int rc;

	for (i = 0; i < n; i++) {
		rc = read_block(lba + i, buf);
		if (rc) {
			ukresult_put("sd_read_fail_lba", lba + i);
			ukresult_put("sd_read_fail_rc", (unsigned long)(long)rc);
			return rc;
		}
		crc = crc32_update(crc, buf, 512);
		ukdump_put(dump_base + 4 * i, crc32_update(0, buf, 512));
	}
	ukresult_put(key, crc);
	if (crc_out)
		*crc_out = crc;
	return 0;
}

static int probe(void)
{
	static __u8 mbr[512];
	__u32 resp[4], caps, base_hz, ocr = 0, rca, p_start[2], p_size[2];
	__u64 t0, t1;
	int rc, i, hz;

	progress(1);
	caps = rd(R_CAPS);
	base_hz = ((caps >> 8) & 0xff) * 1000000u;
	ukresult_put("sd_caps", caps);
	ukresult_put("sd_base_hz", base_hz);
	if (!base_hz)
		return err_step = 1, -1;

	progress(2);
	/* reset the command and data lines only; poll the status, no interrupts to the CPU */
	wr(R_CLK, rd(R_CLK) | SRST_CMD | SRST_DAT);
	if (wait_reg(R_CLK, SRST_CMD | SRST_DAT, 0, 100000))
		return err_step = 2, -1;
	wr(R_INT_EN, 0xffffffff);
	wr(R_SIG_EN, 0);
	wr(R_CLK, (rd(R_CLK) & ~(0xfu << 16)) | (0xeu << 16));	/* data timeout: longest */
	wr(R_HC1, rd(R_HC1) & ~((1u << 1) | (1u << 2) | (1u << 5)));	/* 1-bit bus, no 8-bit, default speed */
	/* no preset values (they would override the divider) and UHS mode SDR12; the 1.8 V bit (19) is left as it is */
	wr(R_HC2, rd(R_HC2) & ~((1u << 31) | (7u << 16)));
	progress(3);
	hz = set_clock(base_hz, 400000);
	ukresult_put("sd_ident_hz", hz);
	if (hz < 0)
		return err_step = 3, -1;

	progress(10);
	/* identification */
	if ((rc = cmd(0, 0, RSP_NONE, 0, NULL)))
		return err_step = 10, rc;
	progress(11);
	rc = cmd(8, 0x1aa, RSP_48, 0, resp);
	ukresult_put("sd_cmd8", rc ? 0 : resp[0]);
	if (rc || (resp[0] & 0xfff) != 0x1aa)
		return err_step = 11, rc ? rc : -1;
	for (i = 0; i < 1000; i++) {			/* up to about 1 s */
		rc = acmd(41, 0x40ff8000, RSP_R3, 0, resp);	/* HCS, 2.7-3.6 V; no switch to 1.8 V asked */
		if (rc)
			return err_step = 12, rc;
		ocr = resp[0];
		if (ocr & (1u << 31))
			break;
		{
			__u64 e = now_us() + 1000;

			while (now_us() < e)
				;
		}
	}
	progress(13);
	ukresult_put("sd_ocr", ocr);
	ukresult_put("sd_acmd41_tries", i + 1);
	if (!(ocr & (1u << 31)))
		return err_step = 13, -1;
	if ((rc = cmd(2, 0, RSP_136, 0, resp)))
		return err_step = 14, rc;
	/* R2 is stored without its CRC byte, so CID/CSD bit n is response bit n - 8 */
	ukresult_put("sd_cid_mid_oid", resp[3] & 0xffffff);	/* manufacturer and OEM ids (CID bits 127-104) */
	if ((rc = cmd(3, 0, RSP_48, 0, resp)))
		return err_step = 15, rc;
	rca = resp[0] >> 16;
	ukresult_put("sd_rca", rca);
	if ((rc = cmd(9, rca << 16, RSP_136, 0, resp)))
		return err_step = 16, rc;
	/* CSD version 2 (SDHC/SDXC): CSD_STRUCTURE is CSD bits 127:126, C_SIZE bits 69:48 (response bits 61:40) */
	ukresult_put("sd_csd_ver", (resp[3] >> 22) & 3);
	ukresult_put("sd_sectors", ((unsigned long)((resp[1] >> 8) & 0x3fffff) + 1) * 1024);
	if ((rc = cmd(7, rca << 16, RSP_48B, 0, resp)))
		return err_step = 17, rc;
	progress(18);
	hz = set_clock(base_hz, 25000000);
	ukresult_put("sd_data_hz", hz);
	if (hz < 0)
		return err_step = 18, -1;

	progress(20);
	/* MBR */
	if ((rc = read_block(0, mbr)))
		return err_step = 20, rc;
	ukresult_put("sd_mbr_sig", mbr[510] | mbr[511] << 8);
	for (i = 0; i < 128; i++) {
		__u32 w;

		memcpy(&w, mbr + 4 * i, 4);
		ukdump_put(0x10000 + 4 * i, w);
	}
	for (i = 0; i < 2; i++) {
		memcpy(&p_start[i], mbr + 446 + 16 * i + 8, 4);
		memcpy(&p_size[i], mbr + 446 + 16 * i + 12, 4);
	}
	ukresult_put("sd_p1_start", p_start[0]);
	ukresult_put("sd_p1_size", p_size[0]);
	ukresult_put("sd_p2_start", p_start[1]);
	ukresult_put("sd_p2_size", p_size[1]);
	if ((rc = read_crc("sd_crc_lba0_8", 0, 8, 0x20000, NULL)))
		return err_step = 21, rc;
	if ((rc = read_crc("sd_crc_p1_8", p_start[0], 8, 0x21000, NULL)))
		return err_step = 22, rc;
	progress(23);
	t0 = now_us();
	if ((rc = read_crc("sd_crc_p2_2048", p_start[1], 2048, 0x30000, NULL)))
		return err_step = 23, rc;
	t1 = now_us();
	ukresult_put("sd_p2_1mib_us", t1 - t0);
	return 0;
}

void sdprobe_run(void)
{
	unsigned off;
	int rc;

	ukresult_begin();
	ukdump_begin();
	ukresult_put("sd_progress", 0);		/* item 0, updated by progress() */
	progress(0);
	ukresult_put("sd_version", rd(R_VER) >> 16);
	ukresult_put("sd_present_fw", rd(R_PRESENT));
	ukresult_put("sd_hc1_fw", rd(R_HC1));
	ukresult_put("sd_clk_fw", rd(R_CLK));
	ukresult_put("sd_hc2_fw", rd(R_HC2) >> 16);
	for (off = 0; off < 0x100; off += 4)
		if (off != R_DATA)			/* reading the data port would take data out of the buffer */
			ukdump_put(0x1000 + off, rd(off));
	/* The cfg block (SD_CFG) is not read: reading all of it raised an SError (2026-11-03,
	 * evidence/sdprobe-20261103-0652.txt, which has its copy) */
	ukdump_commit();
	rc = probe();
	progress(rc ? 900 + err_step : 999);
	ukresult_put("sd_rc", (unsigned long)(long)rc);
	ukresult_put("sd_err_step", err_step);
	printf("SDPROBE: rc=%d step=%d\n", rc, err_step);
	ukdump_commit();
	ukresult_commit();
}
