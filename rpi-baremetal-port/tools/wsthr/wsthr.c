// SPDX-License-Identifier: GPL-2.0
/*
 * wsthr.c — set CPUECTLR_EL1.WS_THR_L2 (bits 25:24, the Cortex-A76 write streaming threshold
 * to L2) on one CPU of the Pi 5 from Linux, to see whether the write itself hangs and how the
 * value changes the speed (ARM_NATIVE_BENCHMARK §4.8)
 *
 *   sudo insmod wsthr.ko cpu=1 val=1     # val = 0, 1 or 2; val=-1 only reads
 *   dmesg | grep wsthr
 *
 * Only 0..2 are accepted: 0b11 (patch 26) hung the Pi 5 on bare metal on 2026-10-30.
 * Other bits are left alone. The setting lasts until the core is reset or powered down
 * (disable cpuidle on that CPU while measuring, and read it back afterwards with val=-1).
 * A hang here is reset by systemd's hardware watchdog (1 min).
 * The module never loads successfully: it returns -EAGAIN after printing, so no rmmod is needed.
 */
#include <linux/module.h>
#include <linux/smp.h>
#include <asm/sysreg.h>

static int cpu = 1;
module_param(cpu, int, 0);
static int val = -1;
module_param(val, int, 0);

#define CPUECTLR "S3_0_C15_C1_4"

static void wr(void *unused)
{
	u64 old, new;

	asm volatile("mrs %0, " CPUECTLR : "=r"(old));
	new = old;
	if (val >= 0) {
		new = (old & ~(3ULL << 24)) | ((u64)val << 24);
		asm volatile("msr " CPUECTLR ", %0\n\tisb" : : "r"(new));
		asm volatile("mrs %0, " CPUECTLR : "=r"(new));
	}
	pr_info("wsthr: cpu%d el%llu CPUECTLR_EL1 %#llx -> %#llx (WS_THR_L2 %llu)\n",
		smp_processor_id(), (read_sysreg(CurrentEL) >> 2) & 3, old, new,
		(new >> 24) & 3);
}

static int __init wsthr_init(void)
{
	if (val < -1 || val > 2 || cpu < 0 || cpu >= nr_cpu_ids || !cpu_online(cpu))
		return -EINVAL;
	smp_call_function_single(cpu, wr, NULL, 1);
	return -EAGAIN;
}
module_init(wsthr_init);
MODULE_LICENSE("GPL");
