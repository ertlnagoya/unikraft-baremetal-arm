/* SPDX-License-Identifier: BSD-3-Clause */
/* Shutdown: exit QEMU through semihosting, otherwise sleep. Restart through
 * the system reset request of the Armv7-M AIRCR
 */
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/pm.h>
#include <uk/boot/earlytab.h>
#include <uk/prio.h>
#include <mps2/mps2.h>

#define SYS_EXIT_EXTENDED	0x20
#define ADP_STOPPED_APP_EXIT	0x20026

#define AIRCR_VECTKEY		(0x05fa << 16)
#define AIRCR_SYSRESETREQ	(1 << 2)

void __noreturn mps2_exit(int code)
{
#if CONFIG_MPS2_SEMIHOSTING_EXIT
	__u32 block[2] = { ADP_STOPPED_APP_EXIT, (__u32)code };
	register __u32 r0 __asm__("r0") = SYS_EXIT_EXTENDED;
	register __u32 r1 __asm__("r1") = (__u32)block;

	__asm__ volatile("bkpt 0xab" : : "r"(r0), "r"(r1) : "memory");
#else
	(void)code;
#endif
	__asm__ volatile("cpsid i");
	for (;;)
		__asm__ volatile("wfi");
}

static int mps2_syshalt(void)
{
	mps2_exit(0);
}

static int mps2_syscrash(void)
{
	mps2_exit(1);
}

static int mps2_sysrestart(void)
{
	__asm__ volatile("dsb" : : : "memory");
	mps2_write32(SCB_AIRCR, AIRCR_VECTKEY | AIRCR_SYSRESETREQ);
	__asm__ volatile("dsb" : : : "memory");
	for (;;)
		;
}

static const struct uk_pm_ops mps2_pm_ops = {
	.syshalt = mps2_syshalt,
	.sysrestart = mps2_sysrestart,
	.syscrash = mps2_syscrash,
};

static int mps2_register_pm_ops(struct ukplat_bootinfo *bi __unused)
{
	return uk_pm_ops_register(&mps2_pm_ops);
}

UK_BOOT_EARLYTAB_ENTRY(mps2_register_pm_ops, UK_PRIO_EARLIEST);
