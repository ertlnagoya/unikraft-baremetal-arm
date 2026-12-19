/* heapspread.c — make the default allocator hand out memory spread over the Pi 5's 1 GiB regions
 *
 * On the Pi 5, writes to DRAM are about 45% faster when consecutive accesses change physical address bits
 * 30-32, and no other bit has that effect (ARM_NATIVE_BENCHMARK §4.10). Linux gets this from numa=fake=8
 * numa_policy=interleave; here a new heap is mapped at HS_VA with its chunks taken in turn from one
 * block in each region the old heap reaches (7 on the Pi 5: 3-4 GiB is mapped as device memory).
 *
 * Runs as the first early initcall. The scheduler keeps the allocator ukboot gave it, so the stacks and TLS of
 * all threads stay on the old heap, like everything allocated before this call. Heap addresses are no longer physical addresses, so memory for DMA must not come from the
 * default allocator (rp1gem.c uses static buffers and copies).
 */
#include <stddef.h>
#include <uk/alloc.h>
#include <uk/config.h>
#include <uk/init.h>
#include <uk/print.h>
#if CONFIG_LIBTLSF
#include <uk/tlsf.h>
#else
#include <uk/allocbbuddy.h>
#endif
#include "remap.h"

#define HS_VA		(1UL << 40)	/* 1 TiB: unused on the Pi and on QEMU virt */
#define HS_BLOCK	((unsigned long)CONFIG_RPI_HEAPSPREAD_MB << 20)
#define HS_CHUNK	((unsigned long)CONFIG_RPI_HEAPSPREAD_CHUNK_KB << 10)
#define HS_MAXREGIONS	8
#define HS_TRY		256

static unsigned long hs_pa[HS_MAXREGIONS * (HS_BLOCK / HS_CHUNK)];
static struct uk_alloc *hs_orig;

static void *hs_alloc(unsigned long bytes)
{
	return uk_memalign(hs_orig, 4096, bytes);
}

static int heapspread_init(struct uk_init_ctx *ictx __unused)
{
	static void *got[HS_TRY];
	void *pick[HS_MAXREGIONS];
	unsigned long ngot, k, i, n, used = 0, nreg = 0, r;
	struct uk_alloc *a;

	hs_orig = uk_alloc_get_default();
	for (ngot = 0; ngot < HS_TRY; ngot++)
		if (!(got[ngot] = uk_memalign(hs_orig, HS_CHUNK, HS_BLOCK)))
			break;
	for (k = 0; k < ngot && nreg < HS_MAXREGIONS; k++) {
		r = (unsigned long)got[k] >> 30;
		if ((used & (1UL << r)) || (((unsigned long)got[k] + HS_BLOCK - 1) >> 30) != r)
			continue;
		used |= 1UL << r;
		pick[nreg++] = got[k];
		got[k] = NULL;
	}
	for (k = 0; k < ngot; k++)
		if (got[k])
			uk_free(hs_orig, got[k]);
	if (nreg < 2 || nreg * HS_BLOCK > (1UL << 30)) {
		uk_pr_err("heapspread: %lu regions of %lu MiB: not spreading\n", nreg, HS_BLOCK >> 20);
		goto fail;
	}
	n = nreg * (HS_BLOCK / HS_CHUNK);
	for (i = 0; i < n; i++)
		hs_pa[i] = (unsigned long)pick[i % nreg] + (i / nreg) * HS_CHUNK;
	if (remap_alias(HS_VA, n * HS_CHUNK, HS_CHUNK, hs_pa, (unsigned long)pick[0], hs_alloc)) {
		uk_pr_err("heapspread: could not map at 0x%lx\n", HS_VA);
		goto fail;
	}
#if CONFIG_LIBTLSF
	a = uk_tlsf_init((void *)HS_VA, n * HS_CHUNK);
#else
	a = uk_allocbbuddy_init((void *)HS_VA, n * HS_CHUNK);
#endif
	if (!a) {
		uk_pr_err("heapspread: no allocator\n");
		goto fail;
	}
	_uk_alloc_head = a;
	uk_pr_info("heapspread: %lu MiB over regions 0x%lx, %lu KiB chunks\n",
		   (n * HS_CHUNK) >> 20, used, HS_CHUNK >> 10);
	return 0;
fail:
	for (k = 0; k < nreg; k++)
		uk_free(hs_orig, pick[k]);
	return 0;
}
uk_early_initcall_prio(heapspread_init, 0, UK_PRIO_EARLIEST);
