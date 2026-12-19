/* mempol_preload.c — set a NUMA memory policy from inside a process (ARM_NATIVE_BENCHMARK §4.10)
 *
 *   gcc -O2 -shared -fPIC -o mempol_preload.so mempol_preload.c
 *   MEMPOL_PREFER=<node> LD_PRELOAD=./mempol_preload.so <command ...>
 *
 * The Raspberry Pi kernel's numa_policy=interleave replaces a policy set before exec, so mempol.c alone has
 * no effect there; this constructor sets MPOL_PREFERRED after exec, before main
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>

#define MPOL_PREFERRED	1

__attribute__((constructor)) static void mempol_init(void)
{
	const char *n = getenv("MEMPOL_PREFER");
	unsigned long mask;

	if (!n)
		return;
	mask = 1UL << atoi(n);
	if (syscall(SYS_set_mempolicy, MPOL_PREFERRED, &mask, 8 * sizeof(mask) + 1) != 0)
		perror("mempol_preload: set_mempolicy");
}
