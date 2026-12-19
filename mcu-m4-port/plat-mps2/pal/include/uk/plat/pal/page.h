/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: page geometry. There are no page tables; the 4 KiB "page" is
 * only the unit that the memory region and allocator code count in. Large
 * and huge pages are defined because the generic headers require them.
 */
#ifndef __UK_PLAT_PAL_PAGE_H__
#define __UK_PLAT_PAL_PAGE_H__

#include <uk/essentials.h>

#define UK_PAL_PAGE_LEVEL		0
#define UK_PAL_PAGE_SHIFT		12
#define UK_PAL_PAGE_SIZE		(1UL << UK_PAL_PAGE_SHIFT)
#define UK_PAL_PAGE_MASK		(~(UK_PAL_PAGE_SIZE - 1))

#define UK_PAL_PAGE_LARGE_LEVEL		1
#define UK_PAL_PAGE_LARGE_SHIFT		20
#define UK_PAL_PAGE_LARGE_SIZE		(1UL << UK_PAL_PAGE_LARGE_SHIFT)
#define UK_PAL_PAGE_LARGE_MASK		(~(UK_PAL_PAGE_LARGE_SIZE - 1))

#define UK_PAL_PAGE_HUGE_LEVEL		UK_PAL_PAGE_LARGE_LEVEL
#define UK_PAL_PAGE_HUGE_SHIFT		UK_PAL_PAGE_LARGE_SHIFT
#define UK_PAL_PAGE_HUGE_SIZE		UK_PAL_PAGE_LARGE_SIZE
#define UK_PAL_PAGE_HUGE_MASK		UK_PAL_PAGE_LARGE_MASK

#define UK_PAL_PAGE_Lx_SHIFT(lvl)					\
	((lvl) ? UK_PAL_PAGE_LARGE_SHIFT : UK_PAL_PAGE_SHIFT)
#define UK_PAL_PAGE_SHIFT_Lx(shift)					\
	((shift) == UK_PAL_PAGE_LARGE_SHIFT ? 1 : 0)
#define UK_PAL_PAGE_Lx_SIZE(lvl)	(1UL << UK_PAL_PAGE_Lx_SHIFT(lvl))
#define UK_PAL_PAGE_Lx_MASK(lvl)	(~(UK_PAL_PAGE_Lx_SIZE(lvl) - 1))
#define UK_PAL_PAGE_Lx_ALIGN_UP(val, lvl)				\
	ALIGN_UP((unsigned long)(val), UK_PAL_PAGE_Lx_SIZE(lvl))
#define UK_PAL_PAGE_Lx_ALIGN_DOWN(val, lvl)				\
	ALIGN_DOWN((unsigned long)(val), UK_PAL_PAGE_Lx_SIZE(lvl))
#define UK_PAL_PAGE_Lx_ALIGNED(val, lvl)				\
	(!((unsigned long)(val) & (UK_PAL_PAGE_Lx_SIZE(lvl) - 1)))

#define UK_PAL_PAGE_ALIGN_UP(val)	UK_PAL_PAGE_Lx_ALIGN_UP(val, 0)
#define UK_PAL_PAGE_ALIGN_DOWN(val)	UK_PAL_PAGE_Lx_ALIGN_DOWN(val, 0)
#define UK_PAL_PAGE_ALIGNED(val)	UK_PAL_PAGE_Lx_ALIGNED(val, 0)
#define UK_PAL_PAGE_LARGE_ALIGN_UP(val)	UK_PAL_PAGE_Lx_ALIGN_UP(val, 1)
#define UK_PAL_PAGE_LARGE_ALIGN_DOWN(val) UK_PAL_PAGE_Lx_ALIGN_DOWN(val, 1)
#define UK_PAL_PAGE_LARGE_ALIGNED(val)	UK_PAL_PAGE_Lx_ALIGNED(val, 1)
#define UK_PAL_PAGE_HUGE_ALIGN_UP(val)	UK_PAL_PAGE_LARGE_ALIGN_UP(val)
#define UK_PAL_PAGE_HUGE_ALIGN_DOWN(val) UK_PAL_PAGE_LARGE_ALIGN_DOWN(val)
#define UK_PAL_PAGE_HUGE_ALIGNED(val)	UK_PAL_PAGE_LARGE_ALIGNED(val)

#define UK_PAL_PAGE_ATTR_PROT_NONE	0x00
#define UK_PAL_PAGE_ATTR_PROT_READ	0x01
#define UK_PAL_PAGE_ATTR_PROT_WRITE	0x02
#define UK_PAL_PAGE_ATTR_PROT_EXEC	0x04

#if !__ASSEMBLY__
#define UK_PAL_PAGE_Lx_HAS(lvl)		((lvl) <= 1)
#define UK_PAL_PAGE_Lx_IS(pte, lvl)	0
#endif /* !__ASSEMBLY__ */

#endif /* __UK_PLAT_PAL_PAGE_H__ */
