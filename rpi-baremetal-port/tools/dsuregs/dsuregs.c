// SPDX-License-Identifier: GPL-2.0
/*
 * dsuregs.c — read (never write) the DynamIQ Shared Unit (DSU) cluster registers of the
 * Pi 5's A76 cluster from Linux, one register per load (ARM_NATIVE_BENCHMARK §4.7)
 *
 *   sudo insmod dsuregs.ko idx=N      # N = index into the list below (12-15: the DSU PMU)
 *   dmesg | grep dsuregs
 *
 * The cluster registers are shared by the 4 cores, so they are read on CPU 0 only.
 * Access from EL2/EL1 is controlled by ACTLR_EL3 (TF-A). If it is not allowed, the read traps to
 * EL3: an undefined instruction here (an oops in insmod) or a hang (systemd's hardware watchdog
 * then resets the Pi). Hence one register per load, the read-only ID registers first.
 * The module never loads successfully: it returns -EAGAIN after printing, so no rmmod is needed.
 */
#include <linux/module.h>
#include <linux/smp.h>
#include <asm/sysreg.h>

static int idx;
module_param(idx, int, 0);

#define RD(enc) ({ u64 v; asm volatile("mrs %0, " enc : "=r"(v)); v; })

static const char *const names[] = {
	"CLUSTERCFR_EL1", "CLUSTERIDR_EL1", "CLUSTERREVIDR_EL1", "CLUSTERECTLR_EL1",
	"CLUSTERPWRCTLR_EL1", "CLUSTERPWRDN_EL1", "CLUSTERPWRSTAT_EL1", "CLUSTERPARTCR_EL1",
	"CLUSTERBUSQOS_EL1", "CLUSTERACTLR_EL1", "CLUSTERL3HIT_EL1", "CLUSTERL3MISS_EL1",
	/* 12-15: the DSU PMU (2026-10-30 evening; encodings from Linux arm_dsu_pmu.h) */
	"CLUSTERPMCR_EL1", "CLUSTERPMCEID0_EL1", "CLUSTERPMCEID1_EL1", "CLUSTERPMMDCR_EL1",
};

static void rd(void *unused)
{
	u64 v;

	switch (idx) {
	case 0: v = RD("S3_0_C15_C3_0"); break;
	case 1: v = RD("S3_0_C15_C3_1"); break;
	case 2: v = RD("S3_0_C15_C3_2"); break;
	case 3: v = RD("S3_0_C15_C3_4"); break;
	case 4: v = RD("S3_0_C15_C3_5"); break;
	case 5: v = RD("S3_0_C15_C3_6"); break;
	case 6: v = RD("S3_0_C15_C3_7"); break;
	case 7: v = RD("S3_0_C15_C4_3"); break;
	case 8: v = RD("S3_0_C15_C4_4"); break;
	case 9: v = RD("S3_0_C15_C3_3"); break;
	case 10: v = RD("S3_0_C15_C4_5"); break;
	case 11: v = RD("S3_0_C15_C4_6"); break;
	case 12: v = RD("S3_0_C15_C5_0"); break;
	case 13: v = RD("S3_0_C15_C6_4"); break;
	case 14: v = RD("S3_0_C15_C6_5"); break;
	case 15: v = RD("S3_0_C15_C6_3"); break;
	default: return;
	}
	pr_info("dsuregs: cpu%d el%llu %s=%#llx\n", smp_processor_id(),
		(read_sysreg(CurrentEL) >> 2) & 3, names[idx], v);
}

static int __init dsuregs_init(void)
{
	if (idx < 0 || idx >= ARRAY_SIZE(names))
		return -EINVAL;
	smp_call_function_single(0, rd, NULL, 1);
	return -EAGAIN;
}
module_init(dsuregs_init);
MODULE_LICENSE("GPL");
