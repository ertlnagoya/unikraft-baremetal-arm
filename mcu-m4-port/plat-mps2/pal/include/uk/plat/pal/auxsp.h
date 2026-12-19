/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: auxiliary stack pointer, kept in a variable (single core) */
#ifndef __UK_PLAT_PAL_AUXSP_H__
#define __UK_PLAT_PAL_AUXSP_H__

#include <uk/arch/types.h>

#define UK_PAL_AUXSP_SYM		mps2_auxsp

#if !__ASSEMBLY__
extern __uptr mps2_auxsp;

static inline void uk_pal_set_auxsp(__uptr auxsp)
{
	mps2_auxsp = auxsp;
}
#endif /* !__ASSEMBLY__ */
#endif /* __UK_PLAT_PAL_AUXSP_H__ */
