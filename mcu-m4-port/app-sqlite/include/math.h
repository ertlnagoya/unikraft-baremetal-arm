/* SPDX-License-Identifier: BSD-3-Clause */
/* Declarations sqlite3.c needs from <math.h>, which nolibc does not have.
 * Without SQLITE_ENABLE_MATH_FUNCTIONS the build links without any of the
 * functions declared here (checked 2026-10-27); only the macros are used
 */
#ifndef __APPSQLITE_MATH_H__
#define __APPSQLITE_MATH_H__

#define HUGE_VAL	__builtin_huge_val()
#define INFINITY	__builtin_inff()
#define NAN		__builtin_nanf("")
#define isnan(x)	__builtin_isnan(x)
#define isinf(x)	__builtin_isinf(x)

double fabs(double x);
double floor(double x);
double ceil(double x);
double fmod(double x, double y);
double pow(double x, double y);
double log10(double x);

#endif /* __APPSQLITE_MATH_H__ */
