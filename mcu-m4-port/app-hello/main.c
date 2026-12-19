/* SPDX-License-Identifier: BSD-3-Clause */
/* hello — first boot of Unikraft on a Cortex-M4 (QEMU mps2-an386) */
#include <stdio.h>
#include <stdint.h>
#include <uk/plat/time.h>

#define SCB_CPUID (*(volatile uint32_t *)0xE000ED00)

int main(int argc, char *argv[])
{
	uint32_t sp;
	__nsec t0, t1;

	__asm__ volatile("mov %0, sp" : "=r"(sp));
	printf("Hello from Unikraft on Cortex-M!\n");
	printf("CPUID=0x%08lx (part 0x%03lx) sp=0x%08lx argc=%d argv[0]=%s\n",
	       (unsigned long)SCB_CPUID,
	       (unsigned long)((SCB_CPUID >> 4) & 0xfff),
	       (unsigned long)sp, argc, argv[0]);

	/* Sleep 100 ms with WFI: only the SysTick interrupt wakes the core,
	 * so reaching the next line shows that timer interrupts arrive
	 */
	t0 = ukplat_monotonic_clock();
	do {
		__asm__ volatile("wfi");
		t1 = ukplat_monotonic_clock();
	} while (t1 - t0 < 100 * 1000000ULL);
	printf("Slept with WFI: %lu us on the SysTick clock\n",
	       (unsigned long)((t1 - t0) / 1000));
	return 0;
}
