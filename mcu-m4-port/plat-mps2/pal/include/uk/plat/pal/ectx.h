/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: extended CPU context. The image is built soft-float, so there is
 * no FPU state to save; the context is an empty, aligned placeholder.
 */
#ifndef __UK_PLAT_PAL_ECTX_H__
#define __UK_PLAT_PAL_ECTX_H__

#include <uk/arch/types.h>
#include <uk/essentials.h>

#define UK_PAL_ECTX_LOAD_FNSYM		uk_pal_ectx_load
#define UK_PAL_ECTX_STORE_FNSYM		uk_pal_ectx_store
#define UK_PAL_ECTX_SANITIZE_FNSYM	uk_pal_ectx_sanitize
#define UK_PAL_ECTX_SIZE		16
#define UK_PAL_ECTX_ALIGN		16

#if !__ASSEMBLY__
struct uk_pal_ectx;

__isr static inline void uk_pal_ectx_sanitize(struct uk_pal_ectx *s __unused)
{
}

__isr static inline void uk_pal_ectx_store(struct uk_pal_ectx *s __unused)
{
}

__isr static inline void uk_pal_ectx_load(struct uk_pal_ectx *s __unused)
{
}

__isr static inline void uk_pal_ectx_init(struct uk_pal_ectx *s __unused)
{
}

__isr static inline void
uk_pal_ectx_assert_equal(struct uk_pal_ectx *s __unused)
{
}
#endif /* !__ASSEMBLY__ */
#endif /* __UK_PLAT_PAL_ECTX_H__ */
