/* main.c — rpi-net-port: a small server for checking and measuring Unikraft (lwIP) networking (P4)
 *
 * Listens on 3 TCP ports. A single thread runs poll() and handles up to MAXCONN connections at once.
 *   8080  HTTP: returns a fixed response (body of HTTP_BODY bytes) per request (up to the blank line). Supports keep-alive
 *         (on Connection: close, or HTTP/1.0 without a keep-alive request, responds and closes)
 *         (used to measure request rate and latency with wrk etc.)
 *   5001  sink: receives and discards. When closed, prints the bytes received and the elapsed time (RX bandwidth)
 *   5002  source: on connect, sends SOURCE_BYTES bytes and closes (TX bandwidth)
 * If CONFIG_APPRPINET_RUN_SECONDS is 0, it never finishes (stopped from the host side). Otherwise it finishes after that many seconds;
 * with CONFIG_APPRPINET_RESULT the counted amounts are left at the top of RAM, and with CONFIG_APPRPINET_REBOOT it reboots
 * (to read the results on Pi 5 bare metal without a UART). The IP address is chosen by lwIP DHCP (if rp1gem.c has a static
 * address configured, that is used). It appears in the ukboot log
 */
#define _GNU_SOURCE		/* strcasestr */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <uk/arch/time.h>
#include <uk/plat/time.h>
#if CONFIG_APPRPINET_REBOOT
#include <uk/pm.h>
#endif /* CONFIG_APPRPINET_REBOOT */
#if CONFIG_APPRPINET_TLSFSTATS
#include <stdint.h>
#include <uk/alloc.h>
/* TLSF 2.4.6 (lib-tlsf). The pool is right after the allocator struct (as ../rpi-nginx-port/runner.c) */
size_t get_used_size(void *mem_pool);
size_t get_max_size(void *mem_pool);
#define TLSF_POOL()	((void *)((uintptr_t)uk_alloc_get_default() + sizeof(struct uk_alloc)))
#endif /* CONFIG_APPRPINET_TLSFSTATS */
#if CONFIG_APPRPINET_RESULT
#include "ukresult.h"
#include <lwip/netif.h>
#include <lwip/stats.h>
#if CONFIG_APPRPINET_RP1GEM
void rp1gem_report(void);
#endif /* CONFIG_APPRPINET_RP1GEM */
#endif /* CONFIG_APPRPINET_RESULT */
#if CONFIG_APPRPINET_RPIWDT
void rpiwdt_kick(void);		/* rpiwdt.c: extend the watchdog */
#endif /* CONFIG_APPRPINET_RPIWDT */

#define MAXCONN		64
#define HTTP_BODY	64
#define SOURCE_BYTES	(256UL << 20)
#define BUFSZ		16384

enum kind { K_HTTP_L, K_SINK_L, K_SOURCE_L, K_HTTP, K_SINK, K_SOURCE };

struct conn {
	int fd;
	enum kind k;
	unsigned long bytes;	/* sink: amount received, source: amount sent */
	__nsec t0;
	size_t rlen;		/* http: length of the partially read request */
	char req[1024];
};

static struct conn conns[3 + MAXCONN];
static struct pollfd pfd[3 + MAXCONN];
static int nconn;
static char buf[BUFSZ];
static char resp[256], resp_close[256];
static size_t resp_len, resp_close_len;
/* Counted amounts (left in RAM with CONFIG_APPRPINET_RESULT) */
static unsigned long n_http, n_conn, sink_bytes, source_bytes, sink_us, source_us;

static int listen_on(int port)
{
	struct sockaddr_in a;
	int fd, one = 1;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		perror("socket");
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(fd, 16) < 0) {
		perror("bind/listen");
		close(fd);
		return -1;
	}
	return fd;
}

static void add(int fd, enum kind k, short ev)
{
	conns[nconn] = (struct conn){ .fd = fd, .k = k, .t0 = ukplat_monotonic_clock() };
	pfd[nconn] = (struct pollfd){ .fd = fd, .events = ev };
	nconn++;
}

static void drop(int i)
{
	struct conn *c = &conns[i];

	if (c->k == K_SINK || c->k == K_SOURCE) {
		__nsec dt = ukplat_monotonic_clock() - c->t0;

		printf("P4: %s bytes=%lu us=%lu mbit_s=%.1f\n", c->k == K_SINK ? "sink" : "source",
		       c->bytes, (unsigned long)(dt / 1000),
		       dt ? c->bytes * 8.0 * 1000.0 / dt : 0.0);
		if (c->k == K_SINK) {
			sink_bytes += c->bytes;
			sink_us += dt / 1000;
		} else {
			source_bytes += c->bytes;
			source_us += dt / 1000;
		}
		fflush(stdout);
	}
	close(c->fd);
	nconn--;
	conns[i] = conns[nconn];
	pfd[i] = pfd[nconn];
}

/* http: append what was read to the request, and return a response per request ending in a blank line. Returns 0 to close */
static int http_read(struct conn *c)
{
	ssize_t n = read(c->fd, c->req + c->rlen, sizeof(c->req) - 1 - c->rlen);
	char *end;

	if (n <= 0)
		return 0;
	c->rlen += n;
	c->req[c->rlen] = '\0';
	while ((end = strstr(c->req, "\r\n\r\n")) != NULL) {
		size_t used = end + 4 - c->req;
		int close_after;

		*end = '\0';		/* look at this request only (not at following requests) */
		close_after = strcasestr(c->req, "\nConnection: close") ||
			      (strstr(c->req, "HTTP/1.0") && !strcasestr(c->req, "keep-alive"));
		*end = '\r';
		if (close_after) {	/* ab without -k, wrk with Connection: close */
			if (write(c->fd, resp_close, resp_close_len) != (ssize_t)resp_close_len)
				return 0;
			n_http++;
			return 0;
		}
		if (write(c->fd, resp, resp_len) != (ssize_t)resp_len)
			return 0;
		n_http++;
		memmove(c->req, c->req + used, c->rlen - used + 1);
		c->rlen -= used;
	}
	if (c->rlen == sizeof(c->req) - 1)	/* drop overly long requests and close */
		return 0;
	return 1;
}

int main(void)
{
	int fds[3] = { listen_on(8080), listen_on(5001), listen_on(5002) };
	int i, one = 1;
	__nsec t_start = ukplat_monotonic_clock();
#if CONFIG_APPRPINET_TLSFSTATS
	/* usage and peak counted by TLSF, as increments from here (main): same as APPRPINGINX_TLSFSTATS */
	long tlsf_used0 = (long)get_used_size(TLSF_POOL()), tlsf_max0 = (long)get_max_size(TLSF_POOL());
#endif /* CONFIG_APPRPINET_TLSFSTATS */

	if (fds[0] < 0 || fds[1] < 0 || fds[2] < 0)
		return 1;
	resp_len = snprintf(resp, sizeof(resp),
			    "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
			    "Connection: keep-alive\r\n\r\n%-*s", HTTP_BODY, HTTP_BODY, "unikraft");
	resp[resp_len - 1] = '\n';
	resp_close_len = snprintf(resp_close, sizeof(resp_close),
				  "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
				  "Connection: close\r\n\r\n%-*s", HTTP_BODY, HTTP_BODY, "unikraft");
	resp_close[resp_close_len - 1] = '\n';
#ifdef RPINET_NATIVE
	signal(SIGPIPE, SIG_IGN);	/* on Linux, write crashes if the client disconnects midway (does not happen with lwIP) */
#endif /* RPINET_NATIVE */
	memset(buf, 'x', sizeof(buf));
	add(fds[0], K_HTTP_L, POLLIN);
	add(fds[1], K_SINK_L, POLLIN);
	add(fds[2], K_SOURCE_L, POLLIN);
	printf("P4: listening on 8080 (http), 5001 (sink), 5002 (source)\n");
	fflush(stdout);

	for (;;) {
		int timeout = CONFIG_APPRPINET_RUN_SECONDS ? 1000 : -1;

		if (CONFIG_APPRPINET_RUN_SECONDS &&
		    ukplat_monotonic_clock() - t_start >=
		    (__nsec)CONFIG_APPRPINET_RUN_SECONDS * UKARCH_NSEC_PER_SEC)
			break;
#if CONFIG_APPRPINET_RPIWDT
		rpiwdt_kick();
#endif /* CONFIG_APPRPINET_RPIWDT */
		if (poll(pfd, nconn, timeout) < 0) {
			if (errno == EINTR)
				continue;
			perror("poll");
			return 1;
		}
		for (i = nconn - 1; i >= 0; i--) {
			struct conn *c = &conns[i];
			short re = pfd[i].revents;

			if (!re)
				continue;
			if (c->k <= K_SOURCE_L) {
				int fd = accept(c->fd, NULL, NULL);

				if (fd < 0)
					continue;
				if (nconn >= 3 + MAXCONN) {
					close(fd);
					continue;
				}
				setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
				n_conn++;
				add(fd, c->k + 3, c->k == K_SOURCE_L ? POLLOUT : POLLIN);
				continue;
			}
			if (re & (POLLERR | POLLNVAL)) {
				drop(i);
				continue;
			}
			if (c->k == K_HTTP) {
				if (!http_read(c))
					drop(i);
			} else if (c->k == K_SINK) {
				ssize_t n = read(c->fd, buf, sizeof(buf));

				if (n <= 0)
					drop(i);
				else
					c->bytes += n;
			} else {
				size_t want = SOURCE_BYTES - c->bytes < BUFSZ ? SOURCE_BYTES - c->bytes : BUFSZ;
				ssize_t n = write(c->fd, buf, want);

				if (n <= 0)
					drop(i);
				else if ((c->bytes += n) >= SOURCE_BYTES)
					drop(i);
			}
		}
	}

	printf("P4: done http=%lu conn=%lu sink_bytes=%lu source_bytes=%lu\n",
	       n_http, n_conn, sink_bytes, source_bytes);
#if CONFIG_APPRPINET_TLSFSTATS
	printf("P4: tlsf peak_since_main=%ld cur_since_main=%ld%s\n",
	       (long)get_max_size(TLSF_POOL()) - tlsf_used0, (long)get_used_size(TLSF_POOL()) - tlsf_used0,
	       tlsf_max0 != tlsf_used0 ? " (WARNING: max != used at main; the peak may include the boot)" : "");
#endif /* CONFIG_APPRPINET_TLSFSTATS */
	fflush(stdout);
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("net_http", n_http);
	ukresult_put("net_conn", n_conn);
	ukresult_put("net_sink_bytes", sink_bytes);
	ukresult_put("net_sink_us", sink_us);
	ukresult_put("net_source_bytes", source_bytes);
	ukresult_put("net_source_us", source_us);
	ukresult_put("net_run_s", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPINET_TLSFSTATS
	ukresult_put("tlsf_peak_since_main", get_max_size(TLSF_POOL()) - tlsf_used0);
	ukresult_put("tlsf_cur_since_main", get_used_size(TLSF_POOL()) - tlsf_used0);
#endif /* CONFIG_APPRPINET_TLSFSTATS */
	/* lwIP address (DHCP or static setting; 0 if none). Read from outside the lwIP thread just before finishing */
	ukresult_put("net_ipv4", netif_default ? lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(netif_default))) : 0);
#if CONFIG_APPRPINET_RP1GEM
	rp1gem_report();
#endif /* CONFIG_APPRPINET_RP1GEM */
#if LWIP_STATS
	{
		/* errors counted by lwIP (e.g. TX deferred due to lack of memory; for diagnosing the reconnect-per-request delay) */
		unsigned long memp_err = 0;
		int m;

#if MEMP_STATS
		for (m = 0; m < MEMP_MAX; m++)
			if (lwip_stats.memp[m])
				memp_err += lwip_stats.memp[m]->err;
#endif /* MEMP_STATS */
		(void)m;
		(void)memp_err;
		/* in the LWIP_HEAP (malloc) configuration MEM_STATS and MEMP_STATS are 0, so malloc failures cannot be counted */
#if TCP_STATS
		ukresult_put("lwip_tcp_memerr", lwip_stats.tcp.memerr);
		ukresult_put("lwip_tcp_drop", lwip_stats.tcp.drop);
		ukresult_put("lwip_tcp_rterr", lwip_stats.tcp.rterr);
#endif /* TCP_STATS */
#if LINK_STATS
		ukresult_put("lwip_link_drop", lwip_stats.link.drop);
#endif /* LINK_STATS */
#if MEM_STATS
		ukresult_put("lwip_mem_err", lwip_stats.mem.err);
#endif /* MEM_STATS */
		ukresult_put("lwip_memp_err", memp_err);
	}
#endif /* LWIP_STATS */
	ukresult_commit();
#endif /* CONFIG_APPRPINET_RESULT */
#if CONFIG_APPRPINET_REBOOT
	uk_pm_sysrestart();
#endif /* CONFIG_APPRPINET_REBOOT */
	return 0;
}
