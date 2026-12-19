/* tracewrap.c — for diagnosis (CONFIG_APPRPINGINX_TRACE): wrap nginx startup-stage functions with --wrap and leave in RAM how far
 * it got (rpinginx_mark in runner.c). The nginx-port sources are not modified.
 * Stage values: 10 + 2k on entering the k-th function, 11 + 2k on return (k is the order in the list below)
 */
#include <stddef.h>

void rpinginx_mark(unsigned long stage);

#define WRAP0(k, ret, name)						\
	ret __real_##name(void);					\
	ret __wrap_##name(void)						\
	{								\
		ret r;							\
		rpinginx_mark(10 + 2 * (k));				\
		r = __real_##name();					\
		rpinginx_mark(11 + 2 * (k));				\
		return r;						\
	}
#define WRAP1(k, ret, name, t1)						\
	ret __real_##name(t1);						\
	ret __wrap_##name(t1 a)						\
	{								\
		ret r;							\
		rpinginx_mark(10 + 2 * (k));				\
		r = __real_##name(a);					\
		rpinginx_mark(11 + 2 * (k));				\
		return r;						\
	}
#define WRAP2(k, ret, name, t1, t2)					\
	ret __real_##name(t1, t2);					\
	ret __wrap_##name(t1 a, t2 b)					\
	{								\
		ret r;							\
		rpinginx_mark(10 + 2 * (k));				\
		r = __real_##name(a, b);				\
		rpinginx_mark(11 + 2 * (k));				\
		return r;						\
	}

/* The types are not inspected, so values are passed as pointers and integers (same in the aarch64 calling convention) */
WRAP0(0, long, ngx_strerror_init)
WRAP0(1, long, ngx_time_init)
WRAP2(2, void *, ngx_log_init, void *, void *)
WRAP2(3, void *, ngx_create_pool, size_t, void *)
WRAP1(4, long, ngx_os_init, void *)
WRAP0(5, long, ngx_preinit_modules)
WRAP1(6, void *, ngx_init_cycle, void *)
WRAP1(7, long, ngx_init_signals, void *)
WRAP2(8, long, ngx_create_pidfile, void *, void *)

/* ngx_single_process_cycle does not return. Record only that it was entered */
void __real_ngx_single_process_cycle(void *);
void __wrap_ngx_single_process_cycle(void *c)
{
	rpinginx_mark(40);
	__real_ngx_single_process_cycle(c);
}
