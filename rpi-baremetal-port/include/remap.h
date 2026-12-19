/* remap.h — map 1 GiB of RAM again with smaller units, at run time (bare metal, ARM_NATIVE_BENCHMARK §4.4)
 *
 * The Pi boot page tables (plat/kvm/arm/rpi_bpt64.S) map RAM from 4 GiB with 1 GiB blocks, while
 * Linux and KVM's stage 2 use 16 KiB pages. remap_gib(gib, mode, alloc) replaces the 1 GiB block of
 * the identity map at gib << 30 with a table that maps the same memory with the same attributes:
 *   REMAP_2M     2 MiB blocks
 *   REMAP_4K     4 KiB pages
 *   REMAP_4K_CONT 4 KiB pages with the contiguous bit (TLB entries of 64 KiB)
 * The 1 GiB block is replaced break-before-make, in one asm sequence that touches no memory but the
 * table entry: the GiB may hold the stack. Nothing else may run meanwhile (one core, IRQs masked).
 * alloc(bytes) returns 4 KiB-aligned memory at its physical address (identity map).
 * Returns 0, or -1 if the entry is not a 1 GiB block or allocation fails.
 * remap_alias() below maps a physical region at a new virtual address instead, with its 4 KiB pages
 * in any order of chunks.
 */
#ifndef REMAP_H
#define REMAP_H

#define REMAP_2M	2
#define REMAP_4K	3
#define REMAP_4K_CONT	4

#define REMAP_OA_MASK	0x0000fffffffff000UL
#define REMAP_CONT	(1UL << 52)

static inline int remap_gib(unsigned long gib, int mode, void *(*alloc)(unsigned long bytes))
{
	unsigned long ttbr, *l0, *l1, old, attrs, base = gib << 30, i, j, daif;
	unsigned long *l2, *l3, desc;

	__asm__ __volatile__("mrs %0, ttbr0_el1" : "=r" (ttbr));
	l0 = (unsigned long *)(ttbr & REMAP_OA_MASK);
	if ((l0[0] & 3) != 3)
		return -1;
	l1 = (unsigned long *)(l0[0] & REMAP_OA_MASK);
	old = l1[gib];
	if ((old & 3) != 1)	/* not a block */
		return -1;
	attrs = old & ~(REMAP_OA_MASK | 3);

	l2 = alloc(4096);
	if (!l2)
		return -1;
	for (i = 0; i < 512; i++) {
		if (mode == REMAP_2M) {
			l2[i] = (base + (i << 21)) | attrs | 1;
			continue;
		}
		l3 = alloc(4096);
		if (!l3)
			return -1;
		for (j = 0; j < 512; j++)
			l3[j] = (base + (i << 21) + (j << 12)) | attrs | 3 |
				(mode == REMAP_4K_CONT ? REMAP_CONT : 0);
		l2[i] = (unsigned long)l3 | 3;
	}
	desc = (unsigned long)l2 | 3;

	__asm__ __volatile__("mrs %0, daif; msr daifset, #0xf" : "=r" (daif));
	__asm__ __volatile__(
		"dsb ish\n"
		"str xzr, [%0]\n"
		"dsb ish\n"
		"tlbi vmalle1\n"
		"dsb ish\n"
		"isb\n"
		"str %1, [%0]\n"
		"dsb ish\n"
		"isb\n"
		:: "r" (&l1[gib]), "r" (desc) : "memory");
	__asm__ __volatile__("msr daif, %0" :: "r" (daif));
	return 0;
}

/* Map len bytes (a multiple of chunk, at most 1 GiB) at the unused virtual address va (1 GiB
 * aligned, below 256 TiB; a missing table for its 512 GiB is created) with 4 KiB pages: virtual
 * chunk i goes to the physical address chunk_pa[i], so the same virtual memory can be physically
 * contiguous or scattered. attrs_from is an address of the identity map whose block attributes
 * are copied (Normal RAM). When every chunk is 2 MiB aligned and chunk is a multiple of 2 MiB,
 * 2 MiB blocks are used instead; when they are 64 KiB aligned and chunk is a multiple of 64 KiB,
 * the 4 KiB pages get the contiguous bit (16 pages per TLB entry).
 * Returns 0, or -1 if the entry for va is in use, attrs_from is not in a block, or allocation fails.
 */
static inline int remap_alias(unsigned long va, unsigned long len, unsigned long chunk,
			      const unsigned long *chunk_pa, unsigned long attrs_from,
			      void *(*alloc)(unsigned long bytes))
{
	unsigned long ttbr, *l0, *l1, *l1a, *l2, *l3, attrs, ent, i, j, off, phys, any = 0;
	int blocks, contig;

	__asm__ __volatile__("mrs %0, ttbr0_el1" : "=r" (ttbr));
	l0 = (unsigned long *)(ttbr & REMAP_OA_MASK);
	if ((l0[0] & 3) != 3 || (va >> 48) || (attrs_from >> 39) || len > (1UL << 30))
		return -1;
	l1 = (unsigned long *)(l0[0] & REMAP_OA_MASK);
	if (!(l0[va >> 39] & 1)) {	/* no table for this 512 GiB yet */
		l1a = alloc(4096);
		if (!l1a)
			return -1;
		for (i = 0; i < 512; i++)
			l1a[i] = 0;
		__asm__ __volatile__("dsb ish" ::: "memory");
		l0[va >> 39] = (unsigned long)l1a | 3;
		__asm__ __volatile__("dsb ish; isb" ::: "memory");
	}
	l1a = (unsigned long *)(l0[va >> 39] & REMAP_OA_MASK);
	if (l1a[(va >> 30) & 511] & 1)	/* in use */
		return -1;
	ent = l1[attrs_from >> 30];
	if ((ent & 3) == 3) {	/* table: take a 2 MiB block of it */
		ent = ((unsigned long *)(ent & REMAP_OA_MASK))[(attrs_from >> 21) & 511];
	}
	if ((ent & 3) != 1)
		return -1;
	attrs = ent & ~(REMAP_OA_MASK | 3);
	for (i = 0; i < len / chunk; i++)
		any |= chunk_pa[i];
	blocks = !(chunk % (1UL << 21)) && !(any % (1UL << 21));
	contig = !(chunk % (1UL << 16)) && !(any % (1UL << 16));

	l2 = alloc(4096);
	if (!l2)
		return -1;
	for (i = 0; i < 512; i++)
		l2[i] = 0;
	for (i = 0; i < (len + (1UL << 21) - 1) >> 21; i++) {
		if (blocks) {
			off = i << 21;
			l2[i] = off < len ? (chunk_pa[off / chunk] + off % chunk) | attrs | 1 : 0;
			continue;
		}
		l3 = alloc(4096);
		if (!l3)
			return -1;
		for (j = 0; j < 512; j++) {
			off = (i << 21) + (j << 12);
			if (off >= len) {
				l3[j] = 0;
				continue;
			}
			phys = chunk_pa[off / chunk] + off % chunk;
			l3[j] = phys | attrs | 3 | (contig ? 1UL << 52 : 0);
		}
		l2[i] = (unsigned long)l3 | 3;
	}
	__asm__ __volatile__("dsb ish" ::: "memory");
	l1a[(va >> 30) & 511] = (unsigned long)l2 | 3;
	__asm__ __volatile__("dsb ish; isb" ::: "memory");
	return 0;
}

#endif /* REMAP_H */
