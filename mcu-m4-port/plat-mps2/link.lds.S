/* SPDX-License-Identifier: BSD-3-Clause */
/* Linker script for the MPS2 AN386 image (QEMU -M mps2-an386).
 *
 * Everything (vector table, code, read-only data, data, bss) is placed in
 * SSRAM1 from address 0. QEMU loads the ELF segments there, so no copy of
 * .data is needed. On a board with real flash, .data would need a load
 * address in flash and a copy at reset (not done in this prototype).
 */
#include <uk/arch/limits.h>
#include <uk/plat/common/common.lds.h>

OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)

PHDRS
{
	text PT_LOAD FLAGS(PHDRS_PF_RX);
	rodata PT_LOAD FLAGS(PHDRS_PF_R);
	data PT_LOAD;
	tls PT_TLS;
	tls_load PT_LOAD;
	stack PT_GNU_STACK FLAGS(PHDRS_PF_RW);
}

SECTIONS {
	. = 0x00000000;
	_base_addr = .;

	/* The vector table must be at address 0 (VTOR resets to 0) */
	_text = .;
	.text :
	{
		KEEP(*(.vectors))
		*(.text)
		*(.text.*)
	} :text

	/* EABI unwind tables (libgcc may pull them in) */
	.ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } :text
	.ARM.exidx : {
		PROVIDE_HIDDEN(__exidx_start = .);
		*(.ARM.exidx* .gnu.linkonce.armexidx.*)
		PROVIDE_HIDDEN(__exidx_end = .);
	} :text

	. = ALIGN(__PAGE_SIZE);
	_etext = .;

	_rodata = .;
	.rodata :
	{
		*(.rodata)
		*(.rodata.*)
	} :rodata

	EXCEPTION_SECTIONS

	CTORTAB_SECTION

	INITTAB_SECTION

	EVENTTAB_SECTION

	_erodata = .;

	. = ALIGN(0x8);
	_ctors = .;
	.preinit_array : {
		PROVIDE_HIDDEN (__preinit_array_start = .);
		KEEP (*(.preinit_array))
		PROVIDE_HIDDEN (__preinit_array_end = .);
	}

	. = ALIGN(0x8);
	.init_array : {
		PROVIDE_HIDDEN (__init_array_start = .);
		KEEP (*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
		KEEP (*(.init_array .ctors))
		PROVIDE_HIDDEN (__init_array_end = .);
	}
	_ectors = .;

	TLS_SECTIONS

	DATA_SECTIONS

	_end = .;

	.comment       0 : { *(.comment) }
	.ARM.attributes 0 : { KEEP(*(.ARM.attributes)) }
	DEBUG_SYMBOLS

	DISCARDS
}
