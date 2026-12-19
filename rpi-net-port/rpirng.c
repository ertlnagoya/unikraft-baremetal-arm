/* rpirng.c — use the Raspberry Pi 4/5 hardware RNG (iproc-rng200) as the seed for ukrandom (P4)
 *
 * CONFIG_APPRPINET_RPIRNG. Bare metal (KVM_VMM_RPI) only. In the Pi 5 (BCM2712) DT it is
 * soc@107c000000/rng@7d208000 (compatible "brcm,bcm2711-rng200", CPU address 0x107d208000, inside the Pi 5 peripheral window).
 * Registers follow the Linux iproc-rng200 definitions: write 1s to the low 13 bits of RNG_CTRL (0x00) to start it;
 * the low 8 bits of RNG_FIFO_COUNT (0x24) are the number of words available; read 32 bits at a time from RNG_FIFO_DATA (0x20).
 * lwIP needs randomness at boot. The Pi 5 firmware puts rng-seed in the DT chosen node, so
 * if CONFIG_LIBUKRANDOM_DTB_SEED is enabled ukrandom uses that first and ignores this driver's registration
 * (defconfigs/rpi* disable DTB_SEED). If it does not work (the FIFO does not fill), it does not register and
 * leaves it to the substitute seed from kaslr-seed in rp1gem.c
 */
#include <errno.h>
#include <string.h>
#include <uk/arch/time.h>
#include <uk/init.h>
#include <uk/plat/time.h>
#include <uk/print.h>
#include <uk/random/driver.h>

#define RNG_BASE		0x107d208000UL
#define RNG_CTRL		0x00
#define RNG_CTRL_RBGEN_MASK	0x1fff
#define RNG_INT_STATUS		0x18
#define RNG_FIFO_DATA		0x20
#define RNG_FIFO_COUNT		0x24
#define RNG_FIFO_COUNT_MASK	0xff

static volatile __u32 *const rng = (volatile __u32 *)RNG_BASE;
static unsigned long rpirng_words;	/* number of words ukrandom has read (for diagnosis; the 1 check word is not counted) */

/* Wait for and read one word. -ETIMEDOUT if nothing arrives within 100 ms */
static int rpirng_word(__u32 *w)
{
	__nsec t0 = ukplat_monotonic_clock();

	while (!(rng[RNG_FIFO_COUNT / 4] & RNG_FIFO_COUNT_MASK)) {
		if (ukplat_monotonic_clock() - t0 > 100 * (UKARCH_NSEC_PER_SEC / 1000))
			return -ETIMEDOUT;
	}
	*w = rng[RNG_FIFO_DATA / 4];
	return 0;
}

static int rpirng_bytes(__u8 *buf, __sz size)
{
	while (size) {
		__u32 w;
		__sz n = size < 4 ? size : 4;
		int rc = rpirng_word(&w);

		if (rc)
			return rc;
		rpirng_words++;
		memcpy(buf, &w, n);
		buf += n;
		size -= n;
	}
	return 0;
}

static struct uk_random_driver_ops rpirng_ops = {
	.random_bytes = rpirng_bytes,
	.seed_bytes = rpirng_bytes,
	.seed_bytes_fb = rpirng_bytes,
};

static struct uk_random_driver rpirng_driver = {
	.name = "iproc-rng200",
	.ops = &rpirng_ops,
};

unsigned long rpirng_count(void)
{
	return rpirng_words;
}

static int rpirng_init(struct uk_init_ctx *ictx __unused)
{
	__u32 w;

	rng[RNG_CTRL / 4] = (rng[RNG_CTRL / 4] & ~RNG_CTRL_RBGEN_MASK) | 1;
	if (rpirng_word(&w)) {
		uk_pr_warn("iproc-rng200: no data in 100 ms (ctrl %08x, status %08x)\n",
			   rng[RNG_CTRL / 4], rng[RNG_INT_STATUS / 4]);
		return 0;
	}
	/* if another seed (DT, cmdline) is already in, uk_random_init ignores the registration and returns 0. Whether it was used
	 * can be seen from rpirng_count (number of words ukrandom has read)
	 */
	if (uk_random_init(&rpirng_driver))
		uk_pr_warn("iproc-rng200: could not register with ukrandom\n");
	return 0;
}

/* Before the rp1gem.c registration (uk_plat_initcall, last priority) */
uk_plat_initcall_prio(rpirng_init, 0, UK_PRIO_EARLIEST);
