/* mboxclk.c — read Pi 5 clocks, voltages and temperature via the VideoCore mailbox (property interface) (read only)
 *
 * CONFIG_APPRPIHELLO_MBOXCLK. Diagnosis of bare metal being 3-4% slower than KVM (../ARM_NATIVE_BENCHMARK.md §4.4):
 * compare the clocks left by the firmware on bare metal with the values under Linux (tools/mboxclk-linux.py; it reads the same tags
 * via /dev/vcio). Results are left at the top of RAM (include/ukresult.h) and read with pi-result.py on the Linux that comes back.
 *
 * The mailbox has the same form as BCM2835 (DT mailbox@7c013880 → 0x107c013880). To channel 8 (ARM → VC
 * property), write the address of a 16-byte-aligned buffer, and wait for the same address to come back. The BCM2712 soc has no dma-ranges,
 * so the VC uses physical addresses below 4 GiB as is (the buffer is in the image BSS, at a low address.
 * On bare-metal Unikraft, physical and virtual addresses are the same). Give up if no response arrives within 100 ms.
 * Only read tags are used (GET_CLOCK_RATE, GET_CLOCK_RATE_MEASURED, GET_MAX/MIN_CLOCK_RATE, GET_VOLTAGE,
 * GET_TEMPERATURE, GET_THROTTLED). No settings are changed, except by mboxclk_arm_max() (CONFIG_APPRPIHELLO_MBOX_ARMMAX),
 * which asks for the ARM clock at its maximum with SET_CLOCK_RATE, as Linux's cpufreq does under the performance governor
 */
#include <uk/arch/types.h>
#include <uk/plat/time.h>
#include <uk/print.h>
#include <stdio.h>
#include "ukresult.h"

#define MBOX_BASE	0x107c013880UL
#define MBOX_READ	0x00
#define MBOX_STATUS0	0x18
#define MBOX_WRITE	0x20
#define MBOX_STATUS1	0x38
#define MBOX_FULL	0x80000000U
#define MBOX_EMPTY	0x40000000U
#define MBOX_CH_PROP	8

#define TAG_GET_CLOCK_RATE		0x00030002
#define TAG_GET_VOLTAGE			0x00030003
#define TAG_GET_MAX_CLOCK_RATE		0x00030004
#define TAG_GET_TEMPERATURE		0x00030006
#define TAG_GET_MIN_CLOCK_RATE		0x00030007
#define TAG_GET_THROTTLED		0x00030046
#define TAG_GET_CLOCK_RATE_MEASURED	0x00030047
#define TAG_SET_CLOCK_RATE		0x00038002

static volatile __u32 *const mbox = (volatile __u32 *)MBOX_BASE;
static __u32 buf[9] __attribute__((aligned(64)));

static void cache_clean_inval(const void *p, unsigned long len)
{
	unsigned long a;

	for (a = (unsigned long)p & ~63UL; a < (unsigned long)p + len; a += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

/* Send a single tag with the values v0, v1, v2 (3 words: GET tags use only v0) and return the 2nd
 * word of the answer. 0xffffffff on failure
 */
static __u32 mbox_call(__u32 tag, __u32 v0, __u32 v1, __u32 v2)
{
	__u32 addr = (__u32)(unsigned long)buf;
	__nsec t0;

	buf[0] = sizeof(buf);	/* total length */
	buf[1] = 0;		/* request */
	buf[2] = tag;
	buf[3] = 12;		/* value buffer length */
	buf[4] = 0;		/* request length */
	buf[5] = v0;
	buf[6] = v1;
	buf[7] = v2;
	buf[8] = 0;		/* end tag */
	cache_clean_inval(buf, sizeof(buf));

	t0 = ukplat_monotonic_clock();
	while (mbox[MBOX_STATUS1 / 4] & MBOX_FULL)
		if (ukplat_monotonic_clock() - t0 > 100000000)
			return 0xffffffff;
	mbox[MBOX_WRITE / 4] = addr | MBOX_CH_PROP;
	for (;;) {
		while (mbox[MBOX_STATUS0 / 4] & MBOX_EMPTY)
			if (ukplat_monotonic_clock() - t0 > 100000000)
				return 0xffffffff;
		if (mbox[MBOX_READ / 4] == (addr | MBOX_CH_PROP))
			break;
	}
	cache_clean_inval(buf, sizeof(buf));
	if (buf[1] != 0x80000000 || !(buf[4] & 0x80000000))
		return 0xffffffff;
	return buf[6];
}

static __u32 mbox_get(__u32 tag, __u32 id)
{
	return mbox_call(tag, id, 0, 0);
}

#if CONFIG_APPRPIHELLO_MBOX_ARMMAX
__u32 mbox_arm_before, mbox_arm_after;

/* Ask the firmware for the ARM clock at its maximum (SET_CLOCK_RATE, as Linux's cpufreq does).
 * mbox_arm_before and mbox_arm_after are the set rate (GET_CLOCK_RATE) before and after
 */
void mboxclk_arm_max(void)
{
	__u32 max = mbox_get(TAG_GET_MAX_CLOCK_RATE, 3);

	mbox_arm_before = mbox_get(TAG_GET_CLOCK_RATE, 3);
	if (max != 0xffffffff)
		mbox_call(TAG_SET_CLOCK_RATE, 3, max, 0);
	mbox_arm_after = mbox_get(TAG_GET_CLOCK_RATE, 3);
	uk_pr_info("mboxclk: arm set rate %u -> %u Hz (max %u, measured %u)\n", mbox_arm_before,
		   mbox_arm_after, max, mbox_get(TAG_GET_CLOCK_RATE_MEASURED, 3));
}
#endif /* CONFIG_APPRPIHELLO_MBOX_ARMMAX */

#if CONFIG_APPRPIHELLO_BENCH_DRAMMIX
void mboxclk_status(const char *key __unused, unsigned long *temp_mc, unsigned long *arm_hz,
		    unsigned long *throttled)
{
	*temp_mc = mbox_get(TAG_GET_TEMPERATURE, 0);
	*arm_hz = mbox_get(TAG_GET_CLOCK_RATE_MEASURED, 3);
	*throttled = mbox_get(TAG_GET_THROTTLED, 0);
}
#if CONFIG_APPRPIHELLO_BENCH_DRAMTIME
void mboxclk_other(unsigned long *core_hz, unsigned long *sdram_hz)
{
	*core_hz = mbox_get(TAG_GET_CLOCK_RATE_MEASURED, 4);
	*sdram_hz = mbox_get(TAG_GET_CLOCK_RATE_MEASURED, 8);
}
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMTIME */
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMMIX */

void mboxclk_run(void)
{
	/* Clock IDs (Linux include/soc/bcm2835/raspberrypi-firmware.h) */
	static const struct { __u32 id; const char *name; } clk[] = {
		{ 3, "arm" }, { 4, "core" }, { 5, "v3d" }, { 7, "isp" }, { 8, "sdram" }, { 2, "uart" }, { 12, "emmc2" },
	};
	static const struct { __u32 id; const char *name; } volt[] = {
		{ 1, "core" }, { 2, "sdram_c" }, { 3, "sdram_p" }, { 4, "sdram_i" },
	};
	char key[32];
	unsigned int i;

	ukresult_begin();
	for (i = 0; i < sizeof(clk) / sizeof(clk[0]); i++) {
		snprintf(key, sizeof(key), "clk_%s", clk[i].name);
		ukresult_put(key, mbox_get(TAG_GET_CLOCK_RATE, clk[i].id));
		snprintf(key, sizeof(key), "clkm_%s", clk[i].name);
		ukresult_put(key, mbox_get(TAG_GET_CLOCK_RATE_MEASURED, clk[i].id));
		snprintf(key, sizeof(key), "clkmax_%s", clk[i].name);
		ukresult_put(key, mbox_get(TAG_GET_MAX_CLOCK_RATE, clk[i].id));
		snprintf(key, sizeof(key), "clkmin_%s", clk[i].name);
		ukresult_put(key, mbox_get(TAG_GET_MIN_CLOCK_RATE, clk[i].id));
	}
	for (i = 0; i < sizeof(volt) / sizeof(volt[0]); i++) {
		snprintf(key, sizeof(key), "uv_%s", volt[i].name);
		ukresult_put(key, mbox_get(TAG_GET_VOLTAGE, volt[i].id));
	}
	ukresult_put("temp_mc", mbox_get(TAG_GET_TEMPERATURE, 0));
	ukresult_put("throttled", mbox_get(TAG_GET_THROTTLED, 0));
	ukresult_commit();
	uk_pr_info("mboxclk: arm %u Hz (measured %u), core %u Hz, sdram %u Hz\n",
		   mbox_get(TAG_GET_CLOCK_RATE, 3), mbox_get(TAG_GET_CLOCK_RATE_MEASURED, 3),
		   mbox_get(TAG_GET_CLOCK_RATE, 4), mbox_get(TAG_GET_CLOCK_RATE, 8));
}
