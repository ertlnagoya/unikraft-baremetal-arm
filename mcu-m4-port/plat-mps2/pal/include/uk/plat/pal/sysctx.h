/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: system context. Armv7-M has no thread pointer register, so the
 * TLS pointer is kept in a variable (single core).
 */
#ifndef __UK_PLAT_PAL_SYSCTX_H__
#define __UK_PLAT_PAL_SYSCTX_H__

#include <uk/arch/types.h>
#include <uk/essentials.h>

#define UK_PAL_SYSCTX_LOAD_FNSYM	uk_pal_sysctx_load
#define UK_PAL_SYSCTX_STORE_FNSYM	uk_pal_sysctx_store
#define UK_PAL_SYSCTX_SIZE		16
#define UK_PAL_SYSCTX_OFFSETOF_TLSP	0

#if !__ASSEMBLY__
extern __uptr mps2_tlsp;

struct uk_pal_sysctx {
	__u32 tlsp;
	__u32 pad[3];
};

__isr static inline
__u64 uk_pal_sysctx_get(const struct uk_pal_sysctx *sc, __sz offset)
{
	return *(const __u32 *)((const char *)sc + offset);
}

__isr static inline
void uk_pal_sysctx_set(struct uk_pal_sysctx *sc, __sz offset, __u64 val)
{
	*(__u32 *)((char *)sc + offset) = (__u32)val;
}

__isr static inline __uptr uk_pal_tlsp_get(void)
{
	return mps2_tlsp;
}

__isr static inline void uk_pal_tlsp_set(__uptr tlsp)
{
	mps2_tlsp = tlsp;
}

__isr static inline void uk_pal_sysctx_store(struct uk_pal_sysctx *sysctx)
{
	sysctx->tlsp = mps2_tlsp;
}

__isr static inline void uk_pal_sysctx_load(struct uk_pal_sysctx *sysctx)
{
	mps2_tlsp = sysctx->tlsp;
}
#endif /* !__ASSEMBLY__ */
#endif /* __UK_PLAT_PAL_SYSCTX_H__ */
