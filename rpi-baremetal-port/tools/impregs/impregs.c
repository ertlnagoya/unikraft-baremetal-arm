// SPDX-License-Identifier: GPL-2.0
/*
 * impregs.c — read (never write) the Cortex-A76 implementation-defined control registers
 * on every CPU from Linux (ARM_NATIVE_BENCHMARK §4.4)
 *
 *   sudo insmod impregs.ko [regs=N]   # regs = how many of the list below to read (default 1)
 *   dmesg | grep impregs; sudo rmmod impregs
 *
 * Access from EL2/EL1 is controlled by ACTLR_EL3, which the firmware (TF-A) sets. If it is not
 * allowed, the read traps to EL3: depending on the TF-A version this is an undefined
 * instruction here (an oops in insmod) or a hang (systemd's hardware watchdog then resets the Pi).
 * The module never loads successfully: it returns -EAGAIN after printing, so no rmmod is needed.
 */
#include <linux/module.h>
#include <linux/smp.h>
#include <asm/sysreg.h>
#include <asm/virt.h>

static int regs = 1;
module_param(regs, int, 0);

#define RD(enc) ({ u64 v; asm volatile("mrs %0, " enc : "=r"(v)); v; })

static void rd(void *unused)
{
	u64 v[6] = {0};
	int n = regs;

	if (n > 0) v[0] = RD("S3_0_C15_C1_0");	/* CPUACTLR_EL1 */
	if (n > 1) v[1] = RD("S3_0_C15_C1_1");	/* CPUACTLR2_EL1 */
	if (n > 2) v[2] = RD("S3_0_C15_C1_2");	/* CPUACTLR3_EL1 */
	if (n > 3) v[3] = RD("S3_0_C15_C1_4");	/* CPUECTLR_EL1 */
	if (n > 4) v[4] = RD("S3_0_C15_C2_7");	/* CPUPWRCTLR_EL1 */
	if (n > 5) v[5] = RD("S3_4_C1_C0_1");	/* ACTLR_EL2 (architected) */
	pr_info("impregs: cpu%d el%llu cpuactlr=%#llx cpuactlr2=%#llx cpuactlr3=%#llx cpuectlr=%#llx cpupwrctlr=%#llx actlr_el2=%#llx\n",
		smp_processor_id(), (read_sysreg(CurrentEL) >> 2) & 3,
		v[0], v[1], v[2], v[3], v[4], v[5]);
}

static int __init impregs_init(void)
{
	int cpu;

	for_each_online_cpu(cpu) {
		smp_call_function_single(cpu, rd, NULL, 1);
		if (regs <= 1)
			break;	/* first try: one register, one CPU */
	}
	return -EAGAIN;
}
module_init(impregs_init);
MODULE_LICENSE("GPL");
