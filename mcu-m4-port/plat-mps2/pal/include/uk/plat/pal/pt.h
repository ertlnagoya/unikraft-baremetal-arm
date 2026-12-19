/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: page tables. There are none; a single flat level is described
 * only so that the generic headers compile
 */
#ifndef __UK_PLAT_PAL_PT_H__
#define __UK_PLAT_PAL_PT_H__

#include <uk/arch/types.h>

#define UK_PAL_PT_LEVELS		1
#define UK_PAL_PTES_PER_LEVEL		1
#define UK_PAL_PT_LEVEL_SHIFT		0

#if !__ASSEMBLY__
#define UK_PAL_PT_Lx_IDX(vaddr, lvl)			0
#define UK_PAL_PT_Lx_PTES(lvl)				1
#define UK_PAL_PT_Lx_PTE_PRESENT(pte, lvl)		0
#define UK_PAL_PT_Lx_PTE_CLEAR_PRESENT(pte, lvl)	(pte)
#define UK_PAL_PT_Lx_PTE_INVALID(lvl)			0
#define UK_PAL_PT_Lx_PTE_PADDR(pte, lvl)		0
#define UK_PAL_PT_Lx_PTE_SET_PADDR(pte, lvl, paddr)	(pte)
#endif /* !__ASSEMBLY__ */

#endif /* __UK_PLAT_PAL_PT_H__ */
