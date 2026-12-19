/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL state that Armv7-M cannot keep in system registers (single core) */
#include <uk/arch/types.h>

__uptr mps2_tlsp;
__uptr mps2_auxsp;
