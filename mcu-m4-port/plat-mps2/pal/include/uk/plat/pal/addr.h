/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: addresses. No MMU: virtual and physical addresses are the same */
#ifndef __UK_PLAT_PAL_ADDR_H__
#define __UK_PLAT_PAL_ADDR_H__

#include <uk/arch/types.h>

#if !__ASSEMBLY__
#define UK_PAL_VADDR_INV	((__vaddr_t)-1)
#define UK_PAL_PADDR_INV	((__paddr_t)-1)
#endif /* !__ASSEMBLY__ */

#endif /* __UK_PLAT_PAL_ADDR_H__ */
