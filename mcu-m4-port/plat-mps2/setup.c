/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 AN386 boot: build the boot information and enter Unikraft */
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/plat/common/bootinfo.h>
#include <uk/plat/common/sections.h>
#include <uk/plat/memory.h>
#include <uk/boot.h>
#include <uk/assert.h>
#if CONFIG_LIBUKINTCTLR
#include <uk/intctlr.h>
#endif /* CONFIG_LIBUKINTCTLR */
#include <mps2/mps2.h>

#define MRD_CAPACITY 8

static __align(8) char bi_buf[UKPLAT_BOOTINFO_SIZE(MRD_CAPACITY)];

static void mrd_add(struct ukplat_bootinfo *bi, __uptr base, __sz len,
		    __u16 type, __u16 flags)
{
	struct ukplat_memregion_desc mrd = {
		.pbase = base,
		.vbase = base,
		.pg_off = 0,
		.len = len,
		.pg_count = DIV_ROUND_UP(len, __PAGE_SIZE),
		.type = type,
		.flags = flags,
	};

	if (ukplat_memregion_list_insert(&bi->mrds, &mrd) < 0)
		mps2_uart_puts("mps2: memory region list is full\n");
}

void _mps2_entry(void)
{
	struct ukplat_bootinfo *bi = (struct ukplat_bootinfo *)bi_buf;

	mps2_uart_puts("mps2: reset, entering Unikraft\n");

	bi->magic = UKPLAT_BOOTINFO_MAGIC;
	bi->version = UKPLAT_BOOTINFO_VERSION;
	__builtin_memcpy(bi->bootloader, "qemu", 5);
	__builtin_memcpy(bi->bootprotocol, "mps2-reset", 11);
	bi->cmdline = (__uptr)CONFIG_MPS2_CMDLINE;
	bi->cmdline_len = sizeof(CONFIG_MPS2_CMDLINE) - 1;
	bi->mrds.capacity = MRD_CAPACITY;
	bi->mrds.count = 0;

	/* The image, from the vector table to the end of .bss */
	mrd_add(bi, __BASE_ADDR, __END - __BASE_ADDR, UKPLAT_MEMRT_KERNEL,
		UKPLAT_MEMRF_READ | UKPLAT_MEMRF_WRITE | UKPLAT_MEMRF_EXECUTE);
	/* The boot stack at the top of SSRAM2/3 */
	mrd_add(bi, MPS2_BOOT_STACK_TOP - MPS2_BOOT_STACK_SIZE,
		MPS2_BOOT_STACK_SIZE, UKPLAT_MEMRT_STACK,
		UKPLAT_MEMRF_READ | UKPLAT_MEMRF_WRITE);
	/* The rest of SSRAM2/3 is free */
	mrd_add(bi, MPS2_SSRAM23_BASE,
		MPS2_SSRAM23_SIZE - MPS2_BOOT_STACK_SIZE, UKPLAT_MEMRT_FREE,
		UKPLAT_MEMRF_READ | UKPLAT_MEMRF_WRITE);
#if CONFIG_MPS2_PSRAM
	mrd_add(bi, MPS2_PSRAM_BASE, MPS2_PSRAM_SIZE, UKPLAT_MEMRT_FREE,
		UKPLAT_MEMRF_READ | UKPLAT_MEMRF_WRITE);
#endif /* CONFIG_MPS2_PSRAM */

	ukplat_bootinfo_set(bi);
	uk_boot_early_init(bi);
#if CONFIG_LIBUKINTCTLR
	/* The NVIC driver (nvic.c); ukboot's uk_intctlr_init() expects it */
	uk_intctlr_probe();
#endif /* CONFIG_LIBUKINTCTLR */

	/* Stay on the boot stack (MSP): there is no MMU and nothing to remap */
	uk_boot_entry();
}

/* Used by plat/common/memory.c for the end of the boot-time mapping. Without
 * an MMU everything is "mapped", so the region covers the address space
 */
struct ukplat_memregion_desc bpt_unmap_mrd = {
	.pbase = 0,
	.vbase = 0,
	.len = 0xfffff000,
	.type = UKPLAT_MEMRT_RESERVED,
};

/* Called when the allocator is set; there are no mappings to create */
int _ukplat_mem_mappings_init(void)
{
	return 0;
}
