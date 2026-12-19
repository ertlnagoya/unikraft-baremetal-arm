// SPDX-License-Identifier: GPL-2.0
/*
 * dsupmu.c — count with the DynamIQ Shared Unit (DSU) PMU of the Pi 5's A76 cluster from Linux
 * (ARM_NATIVE_BENCHMARK §4.8). The Raspberry Pi kernel has no arm_dsu_pmu driver (and the DT no node)
 *
 *   sudo insmod dsupmu.ko op=start [ev=0x19,0x1d,0x2b,0x2a,0x2c,0x29]   # reset and start 6 counters + cycles
 *   ... run the workload ...
 *   sudo insmod dsupmu.ko op=read                                     # print the counts (counters keep running)
 *   sudo insmod dsupmu.ko op=stop                                     # print and stop
 *
 * The DSU PMU counts for the whole cluster (all 4 cores and the L3), so keep the other cores idle.
 * The registers (encodings from Linux arm_dsu_pmu.h) are accessed on CPU 0. A hang is reset by
 * systemd's hardware watchdog (1 min). The module never loads successfully: it returns -EAGAIN,
 * so no rmmod is needed; the counters keep their state between loads.
 */
#include <linux/module.h>
#include <linux/smp.h>
#include <linux/string.h>
#include <asm/sysreg.h>

static char *op = "read";
module_param(op, charp, 0);
static int ev[6] = {0x19, 0x1d, 0x2b, 0x2a, 0x2c, 0x29};
static int nev = 6;
module_param_array(ev, int, &nev, 0);

#define RD(enc) ({ u64 v; asm volatile("mrs %0, " enc : "=r"(v)); v; })
#define WR(enc, v) asm volatile("msr " enc ", %0\n\tisb" : : "r"((u64)(v)))
#define PMCR		"S3_0_C15_C5_0"
#define PMCNTENSET	"S3_0_C15_C5_1"
#define PMCNTENCLR	"S3_0_C15_C5_2"
#define PMSELR		"S3_0_C15_C5_5"
#define PMCCNTR		"S3_0_C15_C6_0"
#define PMXEVTYPER	"S3_0_C15_C6_1"
#define PMXEVCNTR	"S3_0_C15_C6_2"

static void doit(void *unused)
{
	u64 c[6], cyc, pmcr;
	int i;

	if (!strcmp(op, "start")) {
		WR(PMCNTENCLR, 0xffffffffULL);
		for (i = 0; i < 6; i++) {
			WR(PMSELR, i);
			WR(PMXEVTYPER, i < nev ? ev[i] : 0);
		}
		pmcr = RD(PMCR);
		WR(PMCR, pmcr | 1 | 2 | 4);		/* E, reset event counters, reset cycles */
		WR(PMCNTENSET, (1ULL << 31) | 0x3f);
		pr_info("dsupmu: started, pmcr=%#llx ev=%#x,%#x,%#x,%#x,%#x,%#x\n", RD(PMCR),
			ev[0], ev[1], ev[2], ev[3], ev[4], ev[5]);
		return;
	}
	cyc = RD(PMCCNTR);
	for (i = 0; i < 6; i++) {
		WR(PMSELR, i);
		c[i] = RD(PMXEVCNTR);
	}
	if (!strcmp(op, "stop"))
		WR(PMCNTENCLR, 0xffffffffULL);
	pr_info("dsupmu: %s cycles=%llu ev%#x=%llu ev%#x=%llu ev%#x=%llu ev%#x=%llu ev%#x=%llu ev%#x=%llu\n",
		op, cyc, ev[0], c[0], ev[1], c[1], ev[2], c[2], ev[3], c[3], ev[4], c[4], ev[5], c[5]);
}

static int __init dsupmu_init(void)
{
	smp_call_function_single(0, doit, NULL, 1);
	return -EAGAIN;
}
module_init(dsupmu_init);
MODULE_LICENSE("GPL");
