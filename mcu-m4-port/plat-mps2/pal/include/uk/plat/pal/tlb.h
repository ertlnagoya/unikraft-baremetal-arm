/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: TLB. There is no TLB without an MMU; flushing does nothing */
#ifndef __UK_PLAT_PAL_TLB_H__
#define __UK_PLAT_PAL_TLB_H__

#include <uk/arch/types.h>

#if !__ASSEMBLY__
static inline void uk_pal_tlb_flush_entry(__vaddr_t vaddr __unused)
{
}

static inline void uk_pal_tlb_flush(void)
{
}
#endif /* !__ASSEMBLY__ */

#endif /* __UK_PLAT_PAL_TLB_H__ */
