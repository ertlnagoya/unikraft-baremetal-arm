/* main.c — rpi-sd-port: mount partition 1 of block device 0 with fatro (read-only FAT32) and read files through POSIX
 *
 * Lists the root directory, reads the files given on the command line (default: the Pi 5 boot partition's
 * config.txt, cmdline.txt, kernel_2712.img, bcm2712-rpi-5-b.dtb) with open/read/close, and prints the size and CRC32 of
 * each, so that check-linux.sh can compare them with what Linux reads. Also checks that writing is refused. On bare metal
 * (CONFIG_APPRPISD_RESULT) the same go into the result table at the top of RAM (pi-result.py), and it reboots at the end.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <uk/plat/time.h>
#include <uk/config.h>
#include <uk/pm.h>
#ifndef CONFIG_KVM_VMM_RPI
#define CONFIG_KVM_VMM_RPI 0
#endif
#if CONFIG_APPRPISD_RESULT
#include "ukresult.h"
#else
#define ukresult_begin()	do { } while (0)
#define ukresult_put(k, v)	do { (void)(k); (void)(v); } while (0)
#define ukresult_commit()	do { } while (0)
#endif /* CONFIG_APPRPISD_RESULT */
#if CONFIG_APPRPISD_WDT
void rpiwdt_kick(void);
#else
#define rpiwdt_kick()		do { } while (0)
#endif /* CONFIG_APPRPISD_WDT */

#if CONFIG_KVM_VMM_RPI
#include <uk/event.h>
/* a crash would end in PSCI SYSTEM_OFF, which powers the Pi 5 off and stops the watchdog
 * (../rpi-baremetal-port README §5.0.7); reboot instead, so that it comes back to Linux */
static int sd_crash_reboot(void *data __unused)
{
	uk_pm_sysrestart();
	return 0;
}

UK_EVENT_HANDLER(UK_PM_EVENT_SYSCRASH, sd_crash_reboot);
#endif /* CONFIG_KVM_VMM_RPI */

static unsigned char buf[64 << 10];

static unsigned int crc32_update(unsigned int crc, const unsigned char *p, unsigned long n)
{
	int k;

	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		for (k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1));
	}
	return ~crc;
}

/* size and CRC32 of a file read with read() in chunks of the given size; -errno on failure */
static long file_crc(const char *path, unsigned long chunk, unsigned int *crc, unsigned long *us)
{
	__nsec t0 = ukplat_monotonic_clock();
	long size = 0;
	ssize_t n;
	int fd = open(path, O_RDONLY);

	if (fd < 0)
		return -errno;
	*crc = 0;
	while ((n = read(fd, buf, chunk)) > 0) {
		*crc = crc32_update(*crc, buf, n);
		size += n;
		rpiwdt_kick();
	}
	close(fd);
	*us = (ukplat_monotonic_clock() - t0) / 1000;
	return n < 0 ? -errno : size;
}

int main(int argc, char *argv[])
{
	static const char *defaults[] = { "config.txt", "cmdline.txt", "kernel_2712.img", "bcm2712-rpi-5-b.dtb" };
	/* on the Pi the firmware passes Linux's cmdline.txt as the arguments, so the list given there is not ours */
	int own = argc > 1 && !CONFIG_KVM_VMM_RPI;
	const char **files = own ? (const char **)argv + 1 : defaults;
	int nfiles = own ? argc - 1 : (int)(sizeof(defaults) / sizeof(defaults[0]));

	if (own && nfiles > 0 && !strcmp(files[0], "--")) {	/* ukboot keeps the separator of "-append 'sd -- files'" */
		files++;
		nfiles--;
	}
	char path[300], key[24];
	struct dirent *d;
	DIR *dir;
	unsigned long fd_wr_errno, fd_cr_errno;
	int i, rc, fd, nent = 0;

	ukresult_begin();
	mkdir("/boot", 0755);
	rc = mount("blkdev0", "/boot", "fatro", MS_RDONLY, "1");
	printf("SD: mount fatro on /boot: %d (%s)\n", rc, rc ? strerror(errno) : "ok");
	ukresult_put("fat_mount_rc", (unsigned long)(rc ? errno : 0));
	if (rc)
		goto out;

	dir = opendir("/boot");
	while (dir && (d = readdir(dir))) {
		printf("SD: dir %s%s\n", d->d_name, d->d_type == DT_DIR ? "/" : "");
		nent++;
	}
	if (dir)
		closedir(dir);
	ukresult_put("fat_root_entries", nent);

	for (i = 0; i < nfiles && i < 12; i++) {
		unsigned int crc = 0;
		unsigned long us = 0;
		struct stat st;
		long size;

		snprintf(path, sizeof(path), "/boot/%s", files[i]);
		unsigned int crc_odd = 0;
		unsigned long us_odd = 0;

		size = file_crc(path, sizeof(buf), &crc, &us);
		/* again in 777-byte reads: reads that start and stop inside clusters and inside runs of clusters */
		file_crc(path, 777, &crc_odd, &us_odd);
		rc = stat(path, &st);
		printf("SD: file %s size=%ld stat_size=%ld crc32=%u us=%lu crc32_777=%u%s\n", files[i], size,
		       rc ? -1L : (long)st.st_size, crc, us, crc_odd, crc_odd == crc ? "" : " MISMATCH");
		snprintf(key, sizeof(key), "fat_f%d_odd_ok", i);
		ukresult_put(key, crc_odd == crc);
		snprintf(key, sizeof(key), "fat_f%d_size", i);
		ukresult_put(key, (unsigned long)size);
		snprintf(key, sizeof(key), "fat_f%d_crc", i);
		ukresult_put(key, crc);
		snprintf(key, sizeof(key), "fat_f%d_us", i);
		ukresult_put(key, us);
	}

	/* writing must be refused */
	snprintf(path, sizeof(path), "/boot/%s", files[0]);
	fd = open(path, O_WRONLY);
	fd_wr_errno = fd < 0 ? (unsigned long)errno : 0;
	ukresult_put("fat_open_wr_errno", fd_wr_errno);
	if (fd >= 0) {
		ukresult_put("fat_write_rc", (unsigned long)write(fd, "x", 1));
		close(fd);
	}
	fd = open("/boot/new-file", O_WRONLY | O_CREAT, 0644);
	fd_cr_errno = fd < 0 ? (unsigned long)errno : 0;
	ukresult_put("fat_create_errno", fd_cr_errno);
	if (fd >= 0)
		close(fd);
	printf("SD: write checks: open O_WRONLY errno=%lu, create errno=%lu (EROFS=%d)\n",
	       fd_wr_errno, fd_cr_errno, EROFS);
	printf("SD: done\n");
	ukresult_put("fat_done", 1);
out:
	ukresult_commit();
	fflush(stdout);
	/* end here: returning from main can hang in posix-process's exit handling (reported upstream); on QEMU with
	 * -no-reboot a reset ends QEMU, on the Pi it goes back to Linux */
	uk_pm_sysrestart();
	return 0;
}
