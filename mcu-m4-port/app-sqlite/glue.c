/* SPDX-License-Identifier: BSD-3-Clause */
/* C library functions speedtest1 references but nolibc does not have. They
 * are only reached with options that read or delete files (--script, a
 * database file name), which this build does not use
 */
#include <stdio.h>
#include <errno.h>

char *fgets(char *s, int size, FILE *stream)
{
	(void)s;
	(void)size;
	(void)stream;
	return NULL;
}

int unlink(const char *path)
{
	(void)path;
	errno = ENOENT;
	return -1;
}

/* nolibc defines the file functions only with a file system layer (vfscore) */
FILE *fopen(const char *path, const char *mode)
{
	(void)path;
	(void)mode;
	errno = ENOENT;
	return NULL;
}

int fclose(FILE *stream)
{
	(void)stream;
	return 0;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
	(void)ptr;
	(void)size;
	(void)nmemb;
	(void)stream;
	errno = EBADF;
	return 0;
}
