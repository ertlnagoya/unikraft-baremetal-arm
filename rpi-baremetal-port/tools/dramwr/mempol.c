/* mempol.c — run a command under a NUMA memory policy without numactl (the Pi 5 kernel fakes 8 nodes of 1 GiB,
 * numa=fake=8, and interleaves allocations over them by default, numa_policy=interleave; ARM_NATIVE_BENCHMARK §4.10)
 *
 *   gcc -O2 -o mempol mempol.c
 *   ./mempol prefer <node> <command ...>      allocate on <node>, fall back to others when it is full
 *   ./mempol interleave <command ...>         interleave over all nodes (the kernel's default here)
 *
 * The policy is inherited by the command (and by QEMU's guest RAM).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define MPOL_PREFERRED	1
#define MPOL_INTERLEAVE	3

int main(int argc, char **argv)
{
	unsigned long mask;
	int mode, first;

	if (argc >= 4 && !strcmp(argv[1], "prefer")) {
		mode = MPOL_PREFERRED;
		mask = 1UL << atoi(argv[2]);
		first = 3;
	} else if (argc >= 3 && !strcmp(argv[1], "interleave")) {
		mode = MPOL_INTERLEAVE;
		mask = 0xff;
		first = 2;
	} else {
		fprintf(stderr, "usage: %s prefer <node> cmd... | interleave cmd...\n", argv[0]);
		return 2;
	}
	if (syscall(SYS_set_mempolicy, mode, &mask, 8 * sizeof(mask) + 1) != 0) {
		perror("set_mempolicy");
		return 1;
	}
	execvp(argv[first], argv + first);
	perror("execvp");
	return 1;
}
