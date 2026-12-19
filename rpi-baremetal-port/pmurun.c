/* pmurun.c — count PMU events of a child process on Linux native (for machines without perf)
 *
 *   sudo pmurun <set 1-7> <command> [args...]
 *
 * Counts the same sets of events as include/pmucount.h, using perf_event_open raw event numbers.
 * Also counts cycles. Counts both user and kernel (to match EL0+EL1 on the Unikraft side), so
 * on machines where perf_event_paranoid is 2, run as root. Output is 1 line
 * ("pmu set=N cycles=... name=value ..."). The child's stdout and stderr pass through unchanged.
 */
#define _GNU_SOURCE
#include <linux/perf_event.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include "include/pmucount.h"

static int open_counter(unsigned long config, unsigned int type, pid_t pid)
{
	struct perf_event_attr a;

	memset(&a, 0, sizeof(a));
	a.size = sizeof(a);
	a.type = type;
	a.config = config;
	a.disabled = 1;
	a.enable_on_exec = 1;
	a.inherit = 1;
	a.exclude_hv = 1;
	/* To detect multiplexing (counting time-shared because there are not enough counters), also read the enabled time and the running time */
	a.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
	return (int)syscall(SYS_perf_event_open, &a, pid, -1, -1, 0);
}

int main(int argc, char *argv[])
{
	int set, fd[PMUCOUNT_N + 1], i, go[2], st;
	unsigned long long v[3];	/* value, time enabled, time running */
	int mux = 0;
	pid_t pid;
	char c;

	if (argc < 3 || (set = atoi(argv[1])) < 1 || set > PMUCOUNT_SETS) {
		fprintf(stderr, "usage: pmurun <set 1-%d> <command> [args...]\n", PMUCOUNT_SETS);
		return 2;
	}
	/* Make the child wait before exec, attach the counters, then let it exec (enable_on_exec counts from exec) */
	if (pipe(go))
		return 1;
	pid = fork();
	if (pid == 0) {
		close(go[1]);
		if (read(go[0], &c, 1) != 1)
			_exit(127);
		execvp(argv[2], &argv[2]);
		_exit(127);
	}
	close(go[0]);
	fd[0] = open_counter(PERF_COUNT_HW_CPU_CYCLES, PERF_TYPE_HARDWARE, pid);
	for (i = 0; i < PMUCOUNT_N; i++)
		fd[i + 1] = open_counter(pmucount_events[set - 1][i], PERF_TYPE_RAW, pid);
	for (i = 0; i <= PMUCOUNT_N; i++)
		if (fd[i] < 0) {
			perror("perf_event_open");
			return 1;
		}
	if (write(go[1], "x", 1) != 1)
		return 1;
	waitpid(pid, &st, 0);

	if (read(fd[0], v, sizeof(v)) != sizeof(v))
		v[0] = v[1] = v[2] = 0;
	mux |= v[1] != v[2];
	printf("pmu set=%d cycles=%llu", set, v[0]);
	for (i = 0; i < PMUCOUNT_N; i++) {
		if (read(fd[i + 1], v, sizeof(v)) != sizeof(v))
			v[0] = v[1] = v[2] = 0;
		mux |= v[1] != v[2];
		printf(" %s=%llu", pmucount_names[set - 1][i], v[0]);
	}
	printf(" rc=%d%s\n", WIFEXITED(st) ? WEXITSTATUS(st) : -1,
	       mux ? " WARNING=multiplexed" : "");
	return 0;
}
