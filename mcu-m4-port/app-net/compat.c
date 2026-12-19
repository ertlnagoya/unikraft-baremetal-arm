/* SPDX-License-Identifier: BSD-3-Clause */
/* perror(), strncasecmp() and strcasestr() for nolibc (see include/nolibc-compat.h) */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>

void perror(const char *s)
{
	if (s && *s)
		fprintf(stderr, "%s: %s\n", s, strerror(errno));
	else
		fprintf(stderr, "%s\n", strerror(errno));
}

int strncasecmp(const char *s1, const char *s2, size_t n)
{
	int d;

	for (; n; n--, s1++, s2++) {
		d = tolower((unsigned char)*s1) - tolower((unsigned char)*s2);
		if (d || !*s1)
			return d;
	}
	return 0;
}

char *strcasestr(const char *haystack, const char *needle)
{
	size_t n = strlen(needle);

	for (; *haystack; haystack++)
		if (strncasecmp(haystack, needle, n) == 0)
			return (char *)haystack;
	return n ? NULL : (char *)haystack;
}
