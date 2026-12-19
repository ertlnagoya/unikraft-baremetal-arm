/* SPDX-License-Identifier: BSD-3-Clause */
/* A minimal SQLite VFS for a platform without files (SQLITE_OS_OTHER).
 *
 * Only in-memory databases work: opening a file fails with SQLITE_CANTOPEN.
 * The VFS still has to exist, because SQLite takes randomness, sleep and the
 * current time from the default VFS (speedtest1 times itself with
 * xCurrentTimeInt64). Time is the platform's monotonic clock counted from
 * 1970-01-01, since there is no real-time clock.
 */
#include <string.h>
#include <uk/plat/time.h>
#include "sqlite3.h"

/* Julian day number of 1970-01-01 00:00 UTC, in milliseconds */
#define UNIX_EPOCH_JD_MS	210866760000000LL

static int mvfs_open(sqlite3_vfs *vfs, sqlite3_filename name,
		     sqlite3_file *file, int flags, int *out_flags)
{
	file->pMethods = 0;
	return SQLITE_CANTOPEN;
}

static int mvfs_delete(sqlite3_vfs *vfs, const char *name, int sync_dir)
{
	return SQLITE_OK;
}

static int mvfs_access(sqlite3_vfs *vfs, const char *name, int flags,
		       int *res)
{
	*res = 0;
	return SQLITE_OK;
}

static int mvfs_full_pathname(sqlite3_vfs *vfs, const char *name, int n,
			      char *out)
{
	sqlite3_snprintf(n, out, "%s", name);
	return SQLITE_OK;
}

static int mvfs_randomness(sqlite3_vfs *vfs, int n, char *out)
{
	/* xorshift32 seeded from the clock: SQLite only needs it for temporary
	 * names and the PRNG seed, not for anything secret
	 */
	unsigned int x = (unsigned int)ukplat_monotonic_clock() | 1;
	int i;

	for (i = 0; i < n; i++) {
		x ^= x << 13;
		x ^= x >> 17;
		x ^= x << 5;
		out[i] = (char)x;
	}
	return n;
}

static int mvfs_sleep(sqlite3_vfs *vfs, int us)
{
	__nsec until = ukplat_monotonic_clock() + (__nsec)us * 1000;

	while (ukplat_monotonic_clock() < until)
		__asm__ volatile("wfi");
	return us;
}

static int mvfs_current_time_int64(sqlite3_vfs *vfs, sqlite3_int64 *t)
{
	*t = UNIX_EPOCH_JD_MS + (sqlite3_int64)(ukplat_monotonic_clock() /
						 1000000);
	return SQLITE_OK;
}

static int mvfs_current_time(sqlite3_vfs *vfs, double *t)
{
	sqlite3_int64 ms;

	mvfs_current_time_int64(vfs, &ms);
	*t = ms / 86400000.0;
	return SQLITE_OK;
}

static int mvfs_get_last_error(sqlite3_vfs *vfs, int n, char *out)
{
	if (n > 0)
		out[0] = 0;
	return 0;
}

static sqlite3_vfs mvfs = {
	.iVersion = 2,
	.szOsFile = sizeof(sqlite3_file),
	.mxPathname = 256,
	.zName = "mps2-mem",
	.xOpen = mvfs_open,
	.xDelete = mvfs_delete,
	.xAccess = mvfs_access,
	.xFullPathname = mvfs_full_pathname,
	.xRandomness = mvfs_randomness,
	.xSleep = mvfs_sleep,
	.xCurrentTime = mvfs_current_time,
	.xGetLastError = mvfs_get_last_error,
	.xCurrentTimeInt64 = mvfs_current_time_int64,
};

int sqlite3_os_init(void)
{
	return sqlite3_vfs_register(&mvfs, 1);
}

int sqlite3_os_end(void)
{
	return SQLITE_OK;
}
