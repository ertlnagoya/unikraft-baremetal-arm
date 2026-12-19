/* alignlibs.ld — experiment CONFIG_APPRPISQLITE_ALIGNLIBS (ARM_NATIVE_BENCHMARK §4.4)
 *
 * Place the code of musl, the allocator (TLSF and ukalloc) and SQLite with speedtest1 in one
 * output section right after .text, each group starting on a 2 MiB boundary. The bare-metal and
 * KVM images are separate builds whose platform code differs in size, so without this the same
 * function lands at addresses whose low bits differ (SQLite by 0x30, musl by 0x400). These
 * libraries are compiled the same way for both, so placed from 2 MiB boundaries, every function
 * has the same low 21 bits in both images. Each group gets its own boundary, because code after
 * one that differs between the builds would otherwise shift.
 */
SECTIONS
{
	.text.alignlibs : ALIGN(0x200000)
	{
		*libmusl.o(.text .text.*)
		. = ALIGN(0x200000);
		*libtlsf.o(.text .text.*)
		*libukalloc.o(.text .text.*)
		. = ALIGN(0x200000);
		/* speedtest1's main (GCC puts it in .text.startup) before main_wrap.c, whose
		 * code differs between the two builds and so must come last */
		*apprpisqlite.o(.text.startup .text.startup.*)
		*apprpisqlite.o(.text .text.*)
	}
}
INSERT AFTER .text;
