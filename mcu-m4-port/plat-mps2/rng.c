/* SPDX-License-Identifier: BSD-3-Clause */
/* A seed for ukrandom on the MPS2, which has no random number generator.
 *
 * NOT RANDOM: the bytes come from a splitmix64 sequence started from the
 * SysTick counter and the monotonic clock at boot, which are predictable (on
 * QEMU they are nearly the same at every boot). This is enough for what lwIP
 * asks (initial port numbers and sequence numbers in a test network), and
 * nothing that needs secrecy may use it.
 */
#include <string.h>
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/init.h>
#include <uk/print.h>
#include <uk/plat/time.h>
#include <uk/random/driver.h>
#include <mps2/mps2.h>

static __u64 state;

static __u64 splitmix64(void)
{
	__u64 z;

	state += 0x9e3779b97f4a7c15ULL ^ mps2_read32(SYST_CVR);
	z = state;
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

static int weak_bytes(__u8 *buf, __sz size)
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

static struct uk_random_driver_ops weak_ops = {
	.random_bytes = weak_bytes,
	.seed_bytes = weak_bytes,
	.seed_bytes_fb = weak_bytes,
};

static struct uk_random_driver weak_driver = {
	.name = "mps2-weak-seed",
	.ops = &weak_ops,
};

static int mps2_rng_init(struct uk_init_ctx *ictx __unused)
{
	state = ukplat_monotonic_clock() ^ ((__u64)mps2_read32(SYST_CVR) << 32);
	if (uk_random_init(&weak_driver))
		uk_pr_warn("mps2: could not register the seed for ukrandom\n");
	else
		uk_pr_warn("mps2: ukrandom is seeded from the clock (predictable, not for secrets)\n");
	return 0;
}

uk_plat_initcall_prio(mps2_rng_init, 0, UK_PRIO_EARLIEST);
