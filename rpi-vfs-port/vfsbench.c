/* vfsbench.c — cost of the file calls nginx makes per request (open, fstat, read, close, stat), and of a bare system
 * call (getpid), on Linux native, Unikraft KVM and Unikraft bare metal (rpi-nginx-port README §10)
 *
 * The same file builds for Linux (build-native.sh) and as the Unikraft app of this port. It writes a 314-byte file
 * (the size of rpi-nginx-port's index.html) in DIR (default /tmp on Linux, / on Unikraft: ramfs), then times N rounds
 * of each operation and prints nanoseconds per round; then the same at the depth of nginx's file (usr/local/nginx/html/index.html
 * under DIR, 5 path components):
 *   VFS: <op> ns=<per round> rounds=<N>
 * Then it checks that paths looked up again after create, unlink, rename and rmdir give what the file system now holds
 *   VFS: check <what> ok|FAIL
 * On Unikraft bare metal (CONFIG_APPRPIVFS_RESULT) the values also go to the result table, and it reboots at the end.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __Unikraft__
#include <uk/config.h>
#include <uk/pm.h>
#if defined(CONFIG_LIBDEVFS) && CONFIG_LIBDEVFS
#include <sys/mount.h>
#define DEVFS_CHECK	1
#endif
#if defined(CONFIG_LIB9PFS) && CONFIG_LIB9PFS
#include <sys/mount.h>
#define NINEP_CHECK	1
#endif
#endif
#if defined(CONFIG_APPRPIVFS_RESULT) && CONFIG_APPRPIVFS_RESULT
#include "ukresult.h"
#define RESULT	1
#else
#define RESULT	0
#endif

static long long now_ns(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static volatile long sink;

#define TIME(name, key, body)								\
	do {										\
		long long t0 = now_ns(), ns;						\
		int i;									\
											\
		for (i = 0; i < rounds; i++) { body; }					\
		ns = (now_ns() - t0) / rounds;						\
		printf("VFS: %s ns=%lld rounds=%d\n", name, ns, rounds);		\
		if (RESULT)								\
			put(key, ns);							\
	} while (0)

static void put(const char *key, long long v);

/* checks of the cache of unused dentries (CONFIG_LIBVFSCORE_DENTRY_CACHE, 2026-11-07): after each change of the tree, a
 * path looked up before must give what the file system now holds, not what a cached dentry remembers */
static int fails;

static void check(const char *what, int ok)
{
	printf("VFS: check %s %s\n", what, ok ? "ok" : "FAIL");
	fails += !ok;
}

static int size_of(const char *p)
{
	struct stat st;

	return stat(p, &st) ? -errno : (int)st.st_size;
}

static void make(const char *p, int n)
{
	static char b[512];
	int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd >= 0) {
		if (write(fd, b, n) != n)
			printf("VFS: short write %s\n", p);
		close(fd);
	}
}

static void checks(const char *dir)
{
	char a[256], ab[256], f[256], ac[256], g[256], h[256];
	int k, ok;

	snprintf(a, sizeof(a), "%s/ck", dir);
	snprintf(ab, sizeof(ab), "%s/ck/b", dir);
	snprintf(ac, sizeof(ac), "%s/ck/c", dir);
	snprintf(f, sizeof(f), "%s/ck/b/f", dir);
	snprintf(g, sizeof(g), "%s/ck/c/f", dir);
	mkdir(a, 0755);
	mkdir(ab, 0755);
	make(f, 10);
	check("stat after create", size_of(f) == 10);
	unlink(f);
	check("stat after unlink is ENOENT", size_of(f) == -ENOENT);
	check("open after unlink is ENOENT", open(f, O_RDONLY) < 0 && errno == ENOENT);
	make(f, 20);
	check("stat after re-create", size_of(f) == 20);
	{
		/* a file held open two levels below a renamed directory: its old path must be gone (the dentries in use below
		 * the directory, not only its children, must leave the hash table) */
		char x[256], xd[256], xf[256], xg[256];
		int hold;

		snprintf(x, sizeof(x), "%s/ck/x", dir);
		snprintf(xd, sizeof(xd), "%s/ck/x/d", dir);
		snprintf(xf, sizeof(xf), "%s/ck/x/d/f", dir);
		mkdir(x, 0755);
		mkdir(xd, 0755);
		make(xf, 5);
		hold = open(xf, O_RDONLY);
		snprintf(xg, sizeof(xg), "%s/ck/y", dir);
		check("rename dir with a file held open two levels below", rename(x, xg) == 0);
		check("old path of the held file is ENOENT", size_of(xf) == -ENOENT);
		snprintf(xg, sizeof(xg), "%s/ck/y/d/f", dir);
		check("new path of the held file", size_of(xg) == 5);
		close(hold);
		check("old path after close is ENOENT", size_of(xf) == -ENOENT && size_of(xg) == 5);
		check("unlink the held file at its new path", unlink(xg) == 0);
		snprintf(xg, sizeof(xg), "%s/ck/y/d", dir);
		check("rmdir below the renamed dir", rmdir(xg) == 0);
		snprintf(xg, sizeof(xg), "%s/ck/y", dir);
		if (rmdir(xg) != 0)
			printf("VFS: rmdir %s: %s\n", xg, strerror(errno));
		check("rmdir the renamed dir", size_of(xg) == -ENOENT);
	}
	check("rename dir", rename(ab, ac) == 0);
	check("old path after rename is ENOENT", size_of(f) == -ENOENT);
	check("new path after rename", size_of(g) == 20);
	snprintf(h, sizeof(h), "%s/ck/c/f2", dir);
	check("rename file", rename(g, h) == 0);
	check("old file after rename is ENOENT", size_of(g) == -ENOENT && size_of(h) == 20);
	/* more files than the cache holds, each looked up twice */
	ok = 1;
	for (k = 0; k < 200; k++) {
		snprintf(h, sizeof(h), "%s/ck/c/n%d", dir, k);
		make(h, k % 300);
	}
	for (k = 0; k < 200; k++) {
		snprintf(h, sizeof(h), "%s/ck/c/n%d", dir, k);
		ok &= size_of(h) == k % 300 && size_of(h) == k % 300;
	}
	check("200 files looked up twice", ok);
	ok = 1;
	for (k = 0; k < 200; k++) {
		snprintf(h, sizeof(h), "%s/ck/c/n%d", dir, k);
		ok &= unlink(h) == 0 && size_of(h) == -ENOENT;
	}
	check("200 files unlinked", ok);
	snprintf(h, sizeof(h), "%s/ck/c/f2", dir);
	unlink(h);
	check("rmdir", rmdir(ac) == 0);
	check("stat after rmdir is ENOENT", size_of(ac) == -ENOENT && size_of(h) == -ENOENT);
	check("mkdir again", mkdir(ac, 0755) == 0 && size_of(h) == -ENOENT);
	rmdir(ac);
	if (rmdir(a) != 0)
		printf("VFS: rmdir %s: %s\n", a, strerror(errno));
	check("rmdir parent", size_of(a) == -ENOENT);
#ifdef DEVFS_CHECK
	/* a mount's root dentry is released when the mount goes away (devfs and 9pfs) and must not stay cached after it: mount devfs,
	 * look a file up, unmount, push many dentries through the cache, mount again (defconfig qemu-virt-dcache-devfs, 2026-11-07) */
	{
		char m[256], mn[256];
		int r;

		/* mount() keeps the path as given, so no "//" (DIR is "/" on Unikraft) */
		snprintf(m, sizeof(m), "%s/ckdev", strcmp(dir, "/") ? dir : "");
		snprintf(mn, sizeof(mn), "%s/null", m);
		mkdir(m, 0755);
		for (r = 0; r < 3; r++) {
			int mo = mount("", m, "devfs", 0, NULL), s1 = size_of(mn), um = umount(m), s2 = size_of(mn);

			ok = mo == 0 && s1 == 0 && um == 0 && s2 == -ENOENT;
			if (!ok)
				printf("VFS: devfs round %d: mount %d, size before umount %d, umount %d, size after %d\n",
				       r, mo, s1, um, s2);
			for (k = 0; k < 200; k++) {
				snprintf(h, sizeof(h), "%s/n%d", dir, k);
				make(h, 1);
				ok &= size_of(h) == 1;
				unlink(h);
			}
			for (k = 0; k < 200; k++) {
				snprintf(h, sizeof(h), "%s/m%d", dir, k);
				make(h, 1);
			}
			for (k = 0; k < 200; k++) {
				snprintf(h, sizeof(h), "%s/m%d", dir, k);
				ok &= size_of(h) == 1;
			}
			for (k = 0; k < 200; k++) {
				snprintf(h, sizeof(h), "%s/m%d", dir, k);
				unlink(h);
			}
			printf("VFS: check devfs mount, lookup, umount round %d %s\n", r, ok ? "ok" : "FAIL");
			fails += !ok;
		}
		rmdir(m);
	}
#endif
	printf("VFS: checks failed %d\n", fails);
	put("vfs_check_fails", fails);
}

#ifdef NINEP_CHECK
/* a 9pfs share changed on the host behind vfscore's back (2026-11-07, defconfigs qemu-virt-9p and qemu-virt-dcache-9p, run by
 * vfs-9p.sh): the host has made gone (7 bytes) and repl (3 bytes) in the share; about 4 s after boot it removes gone and makes
 * repl anew with 30 bytes. Look both up every 100 ms for up to 15 s and report when the change shows */
static void check_9p(void)
{
	long long t0, t, next;
	int g = 0, r = 0, ok;

	mkdir("/9p", 0755);
	ok = mount("fs0", "/9p", "9pfs", 0, NULL) == 0;
	ok &= size_of("/9p/gone") == 7 && size_of("/9p/repl") == 3;
	check("9pfs share mounted with gone and repl", ok);
	{
		/* a lookup through a cached dentry skips the 9p walk: one round trip to the host instead of two */
		int rounds = 2000;
		struct stat st;

		TIME("9pfs stat (path)", "vfs_9p_stat_ns", sink += stat("/9p/gone", &st));
	}
	printf("VFS: 9p ready\n");
	fflush(stdout);
	/* nanosleep returns at once here, so wait on the clock */
	t0 = now_ns();
	for (next = t0; (t = now_ns()) - t0 < 15000000000LL && !(g && r);) {
		int fd;

		if (t < next)
			continue;
		next = t + 100000000;
		if (!g && size_of("/9p/gone") == -ENOENT)
			g = (int)((t - t0) / 1000000) + 1;
		/* open and read, not only stat: a stale dentry keeps the old file's 9p fid */
		fd = open("/9p/repl", O_RDONLY);
		if (fd >= 0) {
			char b[64];
			struct stat st;

			if (!r && read(fd, b, sizeof(b)) == 30 && fstat(fd, &st) == 0 && st.st_size == 30)
				r = (int)((t - t0) / 1000000) + 1;
			close(fd);
		}
	}
	printf("VFS: 9p gone seen after %d ms, repl seen after %d ms (0: not within 15 s)\n", g, r);
	check("9pfs file removed on the host is ENOENT", g > 0);
	check("9pfs file made anew on the host reads the new contents", r > 0);
}
#endif

static void put(const char *key, long long v)
{
#if RESULT
	ukresult_put(key, (unsigned long)v);
#else
	(void)key;
	(void)v;
#endif
}

int main(int argc, char *argv[])
{
#ifdef __Unikraft__
	const char *dir = "/";
#else
	const char *dir = argc > 1 ? argv[1] : "/tmp";
#endif
	int rounds = 100000;
	char path[256], buf[512];
	struct stat st;
	int fd, rc;

	(void)argc;
	(void)argv;
#if RESULT
	ukresult_begin();
#endif
	snprintf(path, sizeof(path), "%s/vfsbench-index.html", dir);
	memset(buf, 'x', sizeof(buf));
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || write(fd, buf, 314) != 314) {
		printf("VFS: cannot write %s: %s\n", path, strerror(errno));
		return 1;
	}
	close(fd);
	printf("VFS: file %s, %d rounds per operation\n", path, rounds);
#ifdef NINEP_CHECK
	check_9p();
#endif

	TIME("getpid", "vfs_getpid_ns", sink += getpid());
	TIME("open+close", "vfs_open_close_ns", fd = open(path, O_RDONLY); close(fd));
	fd = open(path, O_RDONLY);
	TIME("fstat", "vfs_fstat_ns", sink += fstat(fd, &st));
	TIME("pread 314", "vfs_pread_ns", sink += pread(fd, buf, sizeof(buf), 0));
	close(fd);
	TIME("stat (path)", "vfs_stat_ns", sink += stat(path, &st));
	TIME("open+fstat+read+close", "vfs_request_ns",
	     fd = open(path, O_RDONLY); sink += fstat(fd, &st); sink += read(fd, buf, sizeof(buf)); close(fd));
	rc = unlink(path);

	/* the same at the depth of nginx's file (prefix /usr/local/nginx/, then html/index.html): 5 path components */
	{
		static const char *parts[] = { "usr", "usr/local", "usr/local/nginx", "usr/local/nginx/html" };
		char d[256];
		int k;

		for (k = 0; k < 4; k++) {
			snprintf(d, sizeof(d), "%s/%s", dir, parts[k]);
			mkdir(d, 0755);
		}
		snprintf(path, sizeof(path), "%s/usr/local/nginx/html/index.html", dir);
		fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd < 0 || write(fd, buf, 314) != 314) {
			printf("VFS: cannot write %s: %s\n", path, strerror(errno));
			return 1;
		}
		close(fd);
		TIME("deep open+close", "vfs_deep_open_close_ns", fd = open(path, O_RDONLY); close(fd));
		TIME("deep stat (path)", "vfs_deep_stat_ns", sink += stat(path, &st));
		TIME("deep open+fstat+read+close", "vfs_deep_request_ns",
		     fd = open(path, O_RDONLY); sink += fstat(fd, &st); sink += read(fd, buf, sizeof(buf)); close(fd));
		/* what nginx does per request for this file, seen with strace on native and by logging namei_resolve on Unikraft
		 * (2026-11-07): stat, then open, fstat, pread, close (rpi-nginx-port README §16) */
		TIME("deep stat+open+fstat+pread+close (nginx)", "vfs_deep_nginx_ns",
		     sink += stat(path, &st); fd = open(path, O_RDONLY); sink += fstat(fd, &st);
		     sink += pread(fd, buf, sizeof(buf), 0); close(fd));
		/* the same with the file held open by another descriptor (2026-11-07): Unikraft's vfscore frees a dentry, and
		 * then its parents, when its last reference goes, so between requests nothing of the path stays cached; with
		 * the file held open, its dentry and its parents' stay and the lookup of the full path hits at once */
		{
			int hold = open(path, O_RDONLY);

			TIME("deep open+close (held)", "vfs_deep_open_close_held_ns", fd = open(path, O_RDONLY); close(fd));
			TIME("deep stat (path, held)", "vfs_deep_stat_held_ns", sink += stat(path, &st));
			TIME("deep open+fstat+read+close (held)", "vfs_deep_request_held_ns",
			     fd = open(path, O_RDONLY); sink += fstat(fd, &st); sink += read(fd, buf, sizeof(buf)); close(fd));
			close(hold);
		}
		/* a rename elsewhere in the tree between the lookups (2026-11-07): a rename must not empty the whole cache of unused
		 * dentries, only what lies below the renamed directory */
		{
			char r0[256], r1[256];

			snprintf(r0, sizeof(r0), "%s/rn0", dir);
			snprintf(r1, sizeof(r1), "%s/rn1", dir);
			mkdir(r0, 0755);
			TIME("deep stat (path) after renaming another dir twice", "vfs_deep_stat_rename_ns",
			     rename(r0, r1); rename(r1, r0); sink += stat(path, &st));
			rmdir(r0);
		}
		unlink(path);
		for (k = 3; k >= 0; k--) {
			snprintf(d, sizeof(d), "%s/%s", dir, parts[k]);
			rmdir(d);
		}
	}
	checks(dir);
	printf("VFS: done (unlink %d)\n", rc);
#if RESULT
	put("vfs_done", 1);
	ukresult_commit();
#endif
#ifdef __Unikraft__
	fflush(stdout);
	uk_pm_sysrestart();	/* returning from main can hang in posix-process's exit handling (reported upstream) */
#endif
	return 0;
}
