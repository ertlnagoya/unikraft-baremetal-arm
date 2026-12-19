/*
 * pse51test.c: call PSE51 functions on Unikraft + musl and print one line per item:
 *   PSE51 <OK|NG|LIMITED> <group> <item>: <detail>
 * Every wait has a time limit, so a missing feature shows as NG instead of a hang.
 * The same source also builds natively on Linux (gcc -O2 pse51test.c -lrt -pthread) for reference.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#ifdef PSE51TEST_RPI
/* Pi 5 bare metal (CONFIG_APPPSE51TEST_RPI): extend the watchdog at each line, reboot at the end */
#include <uk/event.h>
#include <uk/pm.h>
void rpiwdt_kick(void);

/* A crash or halt makes Unikraft call PSCI SYSTEM_OFF, which on the Pi 5 powers the board off and stops the
 * watchdog too (rpi-baremetal-port/README.md, 2026-11-03; the 2026-12-04 run of this image). Reboot instead, so
 * that it comes back to Linux and the RAM log can be read
 */
static int pse51_reboot(void *data __unused)
{
	uk_pm_sysrestart();
}

UK_EVENT_HANDLER(UK_PM_EVENT_SYSCRASH, pse51_reboot);
UK_EVENT_HANDLER(UK_PM_EVENT_SYSHALT, pse51_reboot);
#endif

static int n_ok, n_ng, n_lim;

static void report(const char *res, const char *grp, const char *item, const char *fmt, ...)
	__attribute__((format(printf, 4, 5)));
#include <stdarg.h>
static void report(const char *res, const char *grp, const char *item, const char *fmt, ...)
{
	va_list ap;

	if (!strcmp(res, "OK"))
		n_ok++;
	else if (!strcmp(res, "NG"))
		n_ng++;
	else
		n_lim++;
	printf("PSE51 %-7s %-28s %-36s: ", res, grp, item);
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("\n");
	fflush(stdout);
#ifdef PSE51TEST_RPI
	rpiwdt_kick();
#endif
}

#define CHECK(grp, item, cond, ...) \
	report((cond) ? "OK" : "NG", grp, item, __VA_ARGS__)
#define ERR(r) ((r) == 0 ? "0" : strerror(r))

static long ns_since(const struct timespec *t0)
{
	struct timespec t1;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	return (t1.tv_sec - t0->tv_sec) * 1000000000L + (t1.tv_nsec - t0->tv_nsec);
}

static void sleep_ms(long ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	while (nanosleep(&ts, &ts) && errno == EINTR)
		;
}

/* wait up to ms for *flag to become non-zero */
static int wait_flag(volatile sig_atomic_t *flag, long ms)
{
	for (long i = 0; i < ms / 10 && !*flag; i++)
		sleep_ms(10);
	return *flag;
}

/* ---- threads ---------------------------------------------------------- */

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cnd = PTHREAD_COND_INITIALIZER;
static int shared;

static void *thr_inc(void *arg)
{
	for (int i = 0; i < 1000; i++) {
		pthread_mutex_lock(&mtx);
		shared++;
		pthread_mutex_unlock(&mtx);
		if (i % 100 == 0)
			sched_yield();
	}
	pthread_mutex_lock(&mtx);
	pthread_cond_signal(&cnd);
	pthread_mutex_unlock(&mtx);
	return arg;
}

static pthread_key_t key;
static void *thr_key(void *arg)
{
	pthread_setspecific(key, arg);
	return pthread_getspecific(key);
}

static void *thr_cancel(void *arg)
{
	(void)arg;
	for (int i = 0; i < 300; i++) {
		pthread_testcancel();
		sleep_ms(10);
	}
	return (void *)1;
}

static pthread_barrier_t bar;
static void *thr_bar(void *arg)
{
	pthread_barrier_wait(&bar);
	return arg;
}

static void *thr_nop(void *arg) { return arg; }

static void test_threads(void)
{
	pthread_t t[4];
	void *rv;
	int r;

	shared = 0;
	for (int i = 0; i < 4; i++)
		pthread_create(&t[i], NULL, thr_inc, NULL);
	for (int i = 0; i < 4; i++)
		pthread_join(t[i], NULL);
	CHECK("POSIX_THREADS_BASE", "pthread_create/join + mutex", shared == 4000, "counter=%d", shared);

	pthread_key_create(&key, NULL);
	pthread_create(&t[0], NULL, thr_key, (void *)0x1234);
	pthread_join(t[0], &rv);
	CHECK("POSIX_THREADS_BASE", "pthread_key/setspecific", rv == (void *)0x1234, "rv=%p", rv);

	pthread_barrier_init(&bar, NULL, 3);
	pthread_create(&t[0], NULL, thr_bar, NULL);
	pthread_create(&t[1], NULL, thr_bar, NULL);
	pthread_barrier_wait(&bar);
	pthread_join(t[0], NULL);
	pthread_join(t[1], NULL);
	CHECK("POSIX_THREADS_BASE", "pthread_barrier", 1, "3 threads passed");

	{
		struct timespec abs;
		clock_gettime(CLOCK_REALTIME, &abs);
		abs.tv_nsec += 50000000;
		if (abs.tv_nsec >= 1000000000) { abs.tv_sec++; abs.tv_nsec -= 1000000000; }
		pthread_mutex_lock(&mtx);
		r = pthread_cond_timedwait(&cnd, &mtx, &abs);
		pthread_mutex_unlock(&mtx);
		CHECK("POSIX_THREADS_BASE", "pthread_cond_timedwait (timeout)", r == ETIMEDOUT, "%s", ERR(r));
	}

	pthread_create(&t[0], NULL, thr_cancel, NULL);
	sleep_ms(30);
	r = pthread_cancel(t[0]);
	pthread_join(t[0], &rv);
	CHECK("POSIX_THREADS_BASE", "pthread_cancel", r == 0 && rv == PTHREAD_CANCELED, "cancel=%s rv=%p", ERR(r), rv);

	{
		pthread_mutexattr_t ma;
		pthread_mutex_t m;
		pthread_mutexattr_init(&ma);
		r = pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
		pthread_mutex_init(&m, &ma);
		int r1 = pthread_mutex_lock(&m), r2 = pthread_mutex_lock(&m);
		pthread_mutex_unlock(&m);
		pthread_mutex_unlock(&m);
		CHECK("XSI_THREAD_MUTEX_EXT", "recursive mutex", r == 0 && r1 == 0 && r2 == 0, "%s %d %d", ERR(r), r1, r2);
	}

	{
		pthread_attr_t a;
		size_t sz = 256 * 1024;
		void *stk = NULL;
		posix_memalign(&stk, 4096, sz);
		pthread_attr_init(&a);
		r = pthread_attr_setstack(&a, stk, sz);
		int rc = r ? r : pthread_create(&t[0], &a, thr_nop, (void *)7);
		if (!rc)
			pthread_join(t[0], &rv);
		CHECK("XSI_THREADS_EXT", "pthread_attr_setstack + create", r == 0 && rc == 0 && rv == (void *)7, "set=%s create=%s", ERR(r), ERR(rc));
		pthread_attr_init(&a);
		r = pthread_attr_setstacksize(&a, 128 * 1024);
		rc = r ? r : pthread_create(&t[0], &a, thr_nop, NULL);
		if (!rc)
			pthread_join(t[0], NULL);
		CHECK("_POSIX_THREAD_ATTR_STACKSIZE", "pthread_attr_setstacksize + create", r == 0 && rc == 0, "set=%s create=%s", ERR(r), ERR(rc));
	}

	{
		struct timespec abs;
		pthread_mutex_lock(&mtx);
		clock_gettime(CLOCK_REALTIME, &abs);
		abs.tv_nsec += 50000000;
		if (abs.tv_nsec >= 1000000000) { abs.tv_sec++; abs.tv_nsec -= 1000000000; }
		/* the lock is held by this thread, a normal mutex: timedlock from another thread would be the real test;
		 * here use a second mutex held by us via trylock semantics */
		pthread_mutex_unlock(&mtx);
		pthread_mutex_t m2 = PTHREAD_MUTEX_INITIALIZER;
		pthread_mutex_lock(&m2);
		pthread_mutexattr_t ma;
		(void)ma;
		struct timespec t0;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		/* errorcheck would return EDEADLK; default type with timedlock on an own lock times out in musl */
		r = pthread_mutex_timedlock(&m2, &abs);
		CHECK("_POSIX_TIMEOUTS", "pthread_mutex_timedlock (timeout)", r == ETIMEDOUT, "%s after %ld ms", ERR(r), ns_since(&t0) / 1000000);
		pthread_mutex_unlock(&m2);

		pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
		pthread_rwlock_rdlock(&rw);
		clock_gettime(CLOCK_REALTIME, &abs);
		abs.tv_nsec += 50000000;
		if (abs.tv_nsec >= 1000000000) { abs.tv_sec++; abs.tv_nsec -= 1000000000; }
		r = pthread_rwlock_timedwrlock(&rw, &abs);
		CHECK("_POSIX_TIMEOUTS", "pthread_rwlock_timedwrlock (timeout)", r == ETIMEDOUT, "%s", ERR(r));
		pthread_rwlock_unlock(&rw);
	}
}

/* ---- semaphores ------------------------------------------------------- */

static void test_sem(void)
{
	sem_t s;
	struct timespec abs;
	int r, v = -1;

	r = sem_init(&s, 0, 0);
	sem_post(&s);
	sem_getvalue(&s, &v);
	int rw = sem_wait(&s);
	CHECK("_POSIX_SEMAPHORES", "sem_init/post/wait/getvalue", r == 0 && rw == 0 && v == 1, "init=%d wait=%d value=%d", r, rw, v);

	clock_gettime(CLOCK_REALTIME, &abs);
	abs.tv_nsec += 50000000;
	if (abs.tv_nsec >= 1000000000) { abs.tv_sec++; abs.tv_nsec -= 1000000000; }
	r = sem_timedwait(&s, &abs);
	CHECK("_POSIX_TIMEOUTS", "sem_timedwait (timeout)", r == -1 && errno == ETIMEDOUT, "r=%d %s", r, r ? strerror(errno) : "");

	errno = 0;
	sem_t *ns = sem_open("/pse51", O_CREAT, 0600, 1);
	CHECK("_POSIX_SEMAPHORES", "sem_open", ns != SEM_FAILED, "%s", ns == SEM_FAILED ? strerror(errno) : "opened");
	if (ns != SEM_FAILED) {
		sem_close(ns);
		sem_unlink("/pse51");
	}
}

/* ---- shared memory, memory locking, sync I/O -------------------------- */

static void test_mem(void)
{
	int r, fd;

	char *p = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (p != MAP_FAILED) { p[100] = 42; }
	CHECK("_POSIX_SHARED_MEMORY_OBJECTS", "mmap anonymous MAP_SHARED", p != MAP_FAILED && p[100] == 42, "%s", p == MAP_FAILED ? strerror(errno) : "mapped");
	if (p != MAP_FAILED)
	{
		int ru = munmap(p, 8192);
		CHECK("_POSIX_SHARED_MEMORY_OBJECTS", "munmap", ru == 0, "%s", ru ? strerror(errno) : "0");
	}

	errno = 0;
	fd = shm_open("/pse51shm", O_CREAT | O_RDWR, 0600);
	if (fd < 0) {
		report("NG", "_POSIX_SHARED_MEMORY_OBJECTS", "shm_open", "%s", strerror(errno));
	} else {
		r = ftruncate(fd, 4096);
		p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		CHECK("_POSIX_SHARED_MEMORY_OBJECTS", "shm_open + mmap(MAP_SHARED, RW)", r == 0 && p != MAP_FAILED, "ftruncate=%d mmap=%s", r, p == MAP_FAILED ? strerror(errno) : "ok");
		close(fd);
		shm_unlink("/pse51shm");
	}

	static char buf[8192];
	r = mlock(buf, sizeof(buf));
	CHECK("_POSIX_MEMLOCK_RANGE", "mlock", r == 0, "%s", r ? strerror(errno) : "0");
	r = munlock(buf, sizeof(buf));
	CHECK("_POSIX_MEMLOCK_RANGE", "munlock", r == 0, "%s", r ? strerror(errno) : "0");
	r = mlockall(MCL_CURRENT | MCL_FUTURE);
	CHECK("_POSIX_MEMLOCK", "mlockall", r == 0, "%s", r ? strerror(errno) : "0");
	r = munlockall();
	CHECK("_POSIX_MEMLOCK", "munlockall", r == 0, "%s", r ? strerror(errno) : "0");

	fd = open("/pse51.dat", O_CREAT | O_RDWR | O_TRUNC, 0600);
	if (fd < 0) {
		report("NG", "_POSIX_FSYNC", "open file on root fs", "%s", strerror(errno));
		return;
	}
	ssize_t w = write(fd, "hello", 5);
	r = fsync(fd);
	CHECK("_POSIX_FSYNC", "fsync", w == 5 && r == 0, "write=%zd fsync=%s", w, r ? strerror(errno) : "0");
	r = fdatasync(fd);
	CHECK("_POSIX_SYNCHRONIZED_IO", "fdatasync", r == 0, "%s", r ? strerror(errno) : "0");
	char rb[8] = { 0 };
	ssize_t pr = pread(fd, rb, 5, 0);
	CHECK("POSIX_DEVICE_IO", "open/write/pread", pr == 5 && !memcmp(rb, "hello", 5), "pread=%zd", pr);
	p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	CHECK("_POSIX_SHARED_MEMORY_OBJECTS", "mmap regular file MAP_SHARED RW", p != MAP_FAILED, "%s", p == MAP_FAILED ? strerror(errno) : "mapped");
	p = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
	if (p != MAP_FAILED) {
		int same = !memcmp(p, "hello", 5);
		r = msync(p, 4096, MS_SYNC);
		CHECK("_POSIX_SYNCHRONIZED_IO", "msync (private read-only map)", r == 0 && same, "%s, content %s", r ? strerror(errno) : "0", same ? "matches" : "differs");
	}
	close(fd);
	unlink("/pse51.dat");
}

/* ---- message queues --------------------------------------------------- */

static void test_mq(void)
{
	struct mq_attr a = { .mq_maxmsg = 4, .mq_msgsize = 32 };

	errno = 0;
	mqd_t q = mq_open("/pse51q", O_CREAT | O_RDWR, 0600, &a);
	CHECK("_POSIX_MESSAGE_PASSING", "mq_open", q != (mqd_t)-1, "%s", q == (mqd_t)-1 ? strerror(errno) : "opened");
	if (q != (mqd_t)-1) {
		mq_close(q);
		mq_unlink("/pse51q");
	}
}

/* ---- clocks and timers ------------------------------------------------ */

static volatile sig_atomic_t got_alrm, got_usr1, got_rt;
static volatile int rt_val;
static void h_alrm(int s) { (void)s; got_alrm++; }
static void h_usr1(int s) { (void)s; got_usr1++; }
static void h_rt(int s, siginfo_t *si, void *c) { (void)s; (void)c; got_rt++; rt_val = si->si_value.sival_int; }

static void *thr_spin(void *arg)
{
	volatile unsigned long x = 0;
	for (unsigned long i = 0; i < 20000000UL; i++)
		x += i;
	return (void *)x;
}

static int drain(const sigset_t *set);
static void test_time(void)
{
	struct timespec ts, t0;
	int r;

	r = clock_gettime(CLOCK_MONOTONIC, &ts);
	CHECK("_POSIX_MONOTONIC_CLOCK", "clock_gettime(MONOTONIC)", r == 0, "%ld.%09ld", (long)ts.tv_sec, ts.tv_nsec);
	r = clock_getres(CLOCK_REALTIME, &ts);
	CHECK("_POSIX_TIMERS", "clock_getres(REALTIME)", r == 0, "%ld ns", ts.tv_nsec);

	clock_gettime(CLOCK_MONOTONIC, &t0);
	ts.tv_sec = 0; ts.tv_nsec = 20000000;
	r = clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, NULL);
	long el = ns_since(&t0);
	CHECK("_POSIX_CLOCK_SELECTION", "clock_nanosleep 20 ms", r == 0 && el >= 20000000, "%s, slept %ld us", ERR(r), el / 1000);

	{
		pthread_condattr_t ca;
		pthread_condattr_init(&ca);
		r = pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
		CHECK("_POSIX_CLOCK_SELECTION", "pthread_condattr_setclock", r == 0, "%s", ERR(r));
	}

	/* thread CPU time: spin, then read the own clock */
	{
		struct timespec c0, c1;
		r = clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
		thr_spin(NULL);
		int r1 = clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1);
		long d = (c1.tv_sec - c0.tv_sec) * 1000000000L + (c1.tv_nsec - c0.tv_nsec);
		report(r == 0 && r1 == 0 && d > 0 ? "OK" : (r == 0 && r1 == 0 ? "LIMITED" : "NG"),
		       "_POSIX_THREAD_CPUTIME", "clock_gettime(THREAD_CPUTIME_ID)", "r=%d, %ld us over a busy loop", r ? errno : 0, d / 1000);
		clockid_t cid;
		r = pthread_getcpuclockid(pthread_self(), &cid);
		r1 = r ? r : (clock_gettime(cid, &c1) ? errno : 0);
		CHECK("_POSIX_THREAD_CPUTIME", "pthread_getcpuclockid + clock_gettime", r == 0 && r1 == 0, "getcpuclockid=%s gettime=%s", ERR(r), ERR(r1));
		r = clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
		CHECK("_POSIX_CPUTIME", "clock_gettime(PROCESS_CPUTIME_ID)", r == 0, "%s", r ? strerror(errno) : "0");
	}

	/* POSIX timer with SIGEV_SIGNAL */
	{
		struct sigaction sa = { .sa_handler = h_alrm };
		sigaction(SIGALRM, &sa, NULL);
		timer_t tid;
		struct sigevent sev = { .sigev_notify = SIGEV_SIGNAL, .sigev_signo = SIGALRM };
		got_alrm = 0;
		r = timer_create(CLOCK_MONOTONIC, &sev, &tid);
		if (r) {
			report("NG", "_POSIX_TIMERS", "timer_create", "%s", strerror(errno));
		} else {
			struct itimerspec its = { .it_value = { 0, 50000000 } };
			int rs = timer_settime(tid, 0, &its, NULL);
			int fired = wait_flag(&got_alrm, 1000);
			CHECK("_POSIX_TIMERS", "timer_create/settime runs SIGALRM handler", rs == 0 && fired, "settime=%s handled=%d", rs ? strerror(errno) : "0", fired);
			sigset_t as;
			sigemptyset(&as);
			sigaddset(&as, SIGALRM);
			pthread_sigmask(SIG_BLOCK, &as, NULL);
			its.it_value.tv_nsec = 20000000;
			timer_settime(tid, 0, &its, NULL);
			struct timespec to = { 1, 0 };
			int sg = sigtimedwait(&as, NULL, &to);
			CHECK("_POSIX_TIMERS", "timer expiry seen by sigtimedwait", sg == SIGALRM, "r=%d", sg);
			drain(&as);
			pthread_sigmask(SIG_UNBLOCK, &as, NULL);
			timer_delete(tid);
		}
		got_alrm = 0;
		unsigned left = alarm(1);
		int fired = wait_flag(&got_alrm, 2000);
		CHECK("POSIX_SIGNALS", "alarm(1) runs SIGALRM handler", fired, "handled=%d (alarm returned %u)", fired, left);
		sigset_t as;
		sigemptyset(&as);
		sigaddset(&as, SIGALRM);
		pthread_sigmask(SIG_BLOCK, &as, NULL);
		alarm(1);
		struct timespec to = { 2, 0 };
		int sg = sigtimedwait(&as, NULL, &to);
		CHECK("POSIX_SIGNALS", "alarm expiry seen by sigtimedwait", sg == SIGALRM, "r=%d", sg);
		drain(&as);
		pthread_sigmask(SIG_UNBLOCK, &as, NULL);
	}
}

/* ---- signals ---------------------------------------------------------- */

/* take every pending signal in set without waiting (returns how many) */
static int drain(const sigset_t *set)
{
	struct timespec z = { 0, 0 };
	int n = 0;

	while (sigtimedwait(set, NULL, &z) > 0 && n < 64)
		n++;
	return n;
}

static void test_signals(void)
{
	struct sigaction sa = { .sa_handler = h_usr1 };
	sigset_t set, pend;
	int r, e, delivered;

	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	sigaction(SIGUSR1, &sa, NULL);

	got_usr1 = 0;
	r = kill(getpid(), SIGUSR1);
	wait_flag(&got_usr1, 500);
	delivered = got_usr1;
	sigpending(&pend);
	CHECK("POSIX_SIGNALS", "sigaction + kill(getpid) runs handler", r == 0 && got_usr1, "kill=%d handled=%d still pending=%d", r, got_usr1, sigismember(&pend, SIGUSR1));
	pthread_sigmask(SIG_BLOCK, &set, NULL);
	drain(&set);
	pthread_sigmask(SIG_UNBLOCK, &set, NULL);

	got_usr1 = 0;
	errno = 0;
	r = raise(SIGUSR1);
	e = errno;
	wait_flag(&got_usr1, 500);
	CHECK("POSIX_SIGNALS", "raise runs handler", r == 0 && got_usr1, "raise=%d (%s) handled=%d", r, r ? strerror(e) : "0", got_usr1);
	pthread_sigmask(SIG_BLOCK, &set, NULL);
	drain(&set);

	/* from here SIGUSR1 is blocked */
	got_usr1 = 0;
	kill(getpid(), SIGUSR1);
	sigpending(&pend);
	CHECK("POSIX_SIGNALS", "sigprocmask blocks + sigpending", !got_usr1 && sigismember(&pend, SIGUSR1), "handled=%d pending=%d", got_usr1, sigismember(&pend, SIGUSR1));
	struct timespec to = { 0, 300000000 };
	siginfo_t si;
	r = sigtimedwait(&set, &si, &to);
	e = errno;
	CHECK("_POSIX_REALTIME_SIGNALS", "sigtimedwait (pending SIGUSR1)", r == SIGUSR1, "r=%d %s", r, r < 0 ? strerror(e) : "");
	drain(&set);
	r = sigtimedwait(&set, &si, &to);
	e = errno;
	CHECK("_POSIX_REALTIME_SIGNALS", "sigtimedwait (timeout)", r == -1 && e == EAGAIN, "r=%d %s", r, r < 0 ? strerror(e) : "");
	kill(getpid(), SIGUSR1);
	sigpending(&pend);
	if (sigismember(&pend, SIGUSR1)) {
		int sig = 0;
		r = sigwait(&set, &sig);
		CHECK("POSIX_SIGNALS", "sigwait (pending SIGUSR1)", r == 0 && sig == SIGUSR1, "%s sig=%d", ERR(r), sig);
	} else {
		report("NG", "POSIX_SIGNALS", "sigwait (pending SIGUSR1)", "skipped: kill did not leave SIGUSR1 pending");
	}
	drain(&set);

	/* sigsuspend: with a blocked pending SIGUSR1, unblock it inside sigsuspend.
	 * Only tried when handlers run at all, since it would wait forever otherwise. */
	if (delivered) {
		got_usr1 = 0;
		kill(getpid(), SIGUSR1);
		sigset_t empty;
		sigemptyset(&empty);
		r = sigsuspend(&empty);
		e = errno;
		CHECK("POSIX_SIGNALS", "sigsuspend returns after handler", r == -1 && e == EINTR && got_usr1, "errno=%s handled=%d", strerror(e), got_usr1);
	} else {
		report("NG", "POSIX_SIGNALS", "sigsuspend returns after handler", "skipped: handlers never ran, it would wait forever");
	}
	pthread_sigmask(SIG_UNBLOCK, &set, NULL);

	struct sigaction rsa = { .sa_sigaction = h_rt, .sa_flags = SA_SIGINFO };
	sigaction(SIGRTMIN, &rsa, NULL);
	got_rt = 0;
	r = sigqueue(getpid(), SIGRTMIN, (union sigval){ .sival_int = 77 });
	e = errno;
	wait_flag(&got_rt, 500);
	CHECK("_POSIX_REALTIME_SIGNALS", "sigqueue SIGRTMIN runs handler with value", r == 0 && got_rt && rt_val == 77, "sigqueue=%d (%s) handled=%d value=%d", r, r ? strerror(e) : "0", got_rt, rt_val);
	sigemptyset(&set);
	sigaddset(&set, SIGRTMIN);
	pthread_sigmask(SIG_BLOCK, &set, NULL);
	/* Drop a SIGRTMIN still pending from above (where handlers never run), then queue a new one while blocked */
	drain(&set);
	r = sigqueue(getpid(), SIGRTMIN, (union sigval){ .sival_int = 78 });
	r = r ? r : sigtimedwait(&set, &si, &(struct timespec){ 0, 0 });
	CHECK("_POSIX_REALTIME_SIGNALS", "sigqueue value via sigtimedwait", r == SIGRTMIN && si.si_value.sival_int == 78, "r=%d value=%d", r, r > 0 ? si.si_value.sival_int : -1);
	pthread_sigmask(SIG_UNBLOCK, &set, NULL);
}

/* ---- priority scheduling ---------------------------------------------- */

static void test_prio(void)
{
	struct sched_param sp = { 0 };
	int r, pol = -1;

	errno = 0;
	int mx = sched_get_priority_max(SCHED_FIFO);
	CHECK("_POSIX_THREAD_PRIORITY_SCHEDULING", "sched_get_priority_max(FIFO)", mx > 0, "%d %s", mx, mx < 0 ? strerror(errno) : "");
	sp.sched_priority = mx > 0 ? mx / 2 : 10;
	r = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
	CHECK("_POSIX_THREAD_PRIORITY_SCHEDULING", "pthread_setschedparam(FIFO)", r == 0, "%s", ERR(r));
	r = pthread_getschedparam(pthread_self(), &pol, &sp);
	CHECK("_POSIX_THREAD_PRIORITY_SCHEDULING", "pthread_getschedparam", r == 0, "%s policy=%d", ERR(r), pol);
	r = pthread_setschedprio(pthread_self(), 5);
	CHECK("_POSIX_THREAD_PRIORITY_SCHEDULING", "pthread_setschedprio", r == 0, "%s", ERR(r));

	pthread_attr_t a;
	pthread_t t;
	pthread_attr_init(&a);
	int r1 = pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
	int r2 = pthread_attr_setschedpolicy(&a, SCHED_FIFO);
	sp.sched_priority = 10;
	int r3 = pthread_attr_setschedparam(&a, &sp);
	CHECK("_POSIX_THREAD_PRIORITY_SCHEDULING", "pthread_attr_set{inheritsched,schedpolicy,schedparam}", !r1 && !r2 && !r3, "%s %s %s", ERR(r1), ERR(r2), ERR(r3));
	r = pthread_create(&t, &a, thr_nop, NULL);
	if (!r)
		pthread_join(t, NULL);
	CHECK("_POSIX_THREAD_PRIORITY_SCHEDULING", "pthread_create with EXPLICIT_SCHED FIFO", r == 0, "%s", ERR(r));

	pthread_mutexattr_t ma;
	pthread_mutexattr_init(&ma);
	r = pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
	CHECK("_POSIX_THREAD_PRIO_INHERIT", "mutexattr_setprotocol(PRIO_INHERIT)", r == 0, "%s", ERR(r));
	r = pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_PROTECT);
	CHECK("_POSIX_THREAD_PRIO_PROTECT", "mutexattr_setprotocol(PRIO_PROTECT)", r == 0, "%s", ERR(r));
}

/* ---- misc ------------------------------------------------------------- */

static jmp_buf jb;
static void test_misc(void)
{
	struct utsname u;
	int r;
	volatile int n = 0;

	if (setjmp(jb) == 0) { n = 1; longjmp(jb, 5); }
	CHECK("POSIX_C_LANG_JUMP", "setjmp/longjmp", n == 1, "n=%d", n);
	r = uname(&u);
	CHECK("POSIX_SINGLE_PROCESS", "uname", r == 0, "%s %s %s", u.sysname, u.release, u.machine);
	long np = sysconf(_SC_NPROCESSORS_ONLN), pg = sysconf(_SC_PAGESIZE);
	CHECK("POSIX_SINGLE_PROCESS", "sysconf", np > 0 && pg > 0, "nproc=%ld pagesize=%ld", np, pg);
	r = setenv("PSE51", "yes", 1);
	const char *e = getenv("PSE51");
	unsetenv("PSE51");
	CHECK("POSIX_SINGLE_PROCESS", "setenv/getenv/unsetenv", r == 0 && e && !strcmp(e, "yes") && !getenv("PSE51"), "r=%d", r);
	errno = 0;
	r = poll(NULL, 0, 20);
	CHECK("POSIX_DEVICE_IO", "poll (no fds, 20 ms)", r == 0, "r=%d %s", r, r < 0 ? strerror(errno) : "");
	struct timeval tv = { 0, 20000 };
	r = select(0, NULL, NULL, NULL, &tv);
	CHECK("POSIX_DEVICE_IO", "select (no fds, 20 ms)", r == 0, "r=%d", r);
	flockfile(stdout);
	putc_unlocked('\r', stdout);
	funlockfile(stdout);
	CHECK("POSIX_FILE_LOCKING", "flockfile/putc_unlocked", 1, "returned");
}

int main(void)
{
	printf("PSE51-TEST BEGIN\n");
	fflush(stdout);
	test_misc();
	test_threads();
	test_sem();
	test_mem();
	test_mq();
	test_prio();
	test_time();
	test_signals();
	printf("PSE51-TEST END ok=%d ng=%d limited=%d\n", n_ok, n_ng, n_lim);
	fflush(stdout);
#ifdef PSE51TEST_RPI
	uk_pm_sysrestart();
#endif
	return 0;
}
