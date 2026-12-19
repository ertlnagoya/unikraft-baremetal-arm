#!/usr/bin/env bash
# memcached-client.sh — check and measure memcached from the wired client (python3 only)
#
#   bash memcached-client.sh <IP>      (run-baremetal.sh copies it to the CLIENT_HOST machine and runs it)
#
# 1. set, get, delete and get again on the text protocol (checks the answers)
# 2. get of one key, one request at a time, for 5 s on 1 connection and on 8 connections (8 processes), requests per second
#    and the frames this client's NIC received and sent per request in each phase (1.00 each way: the ACK rides on the next frame)
# CLOAD=1 (passed by the run scripts): the measurement loop of 2 in C (gcc on the client), one thread per connection, with the round
# trip of each request in user space (§1.7: is the 8-connection 0.59x the python client?)
# HWTS=1 (with CLOAD=1, passed by the run scripts): turn on hardware time stamps on this machine's NIC for the run (SIOCSHWTSTAMP, root;
# off again at the end) and have the C client take, for each request, the time its frame left this NIC and the time the answer's frame
# arrived, both from the NIC's own clock: the round trip on the wire seen at this NIC, without this machine's software (§1.7)
# Also splits this client's own time with the kernel's software stamps, and its NIC side into TX and RX with /dev/ptp0 (the C client runs with sudo)
# CAPTURE=1 (passed by the run scripts): also capture the memcached packets on this machine with an AF_PACKET socket (root, kernel
# timestamps) during both phases, and split each connection's cycle into the time from a request leaving this machine to its answer
# arriving (server + network) and from the answer to the next request (this client) (ARM_NATIVE_BENCHMARK §1.6)
set -u
IP="${1:?usage: memcached-client.sh <IP>}"
echo "client: $(hostname) $(uname -r)${CLOAD:+, C client (CLOAD=1)}, rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2)"
if [ "${CAPTURE:-}" = 1 ]; then
cat > /tmp/mc-capture.py <<'PY'
import socket, struct, sys, time
ip, secs = socket.inet_aton(sys.argv[1]), float(sys.argv[2])
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0003))
s.setsockopt(socket.SOL_SOCKET, 35, 1)	# SO_TIMESTAMPNS
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 64 << 20)
s.settimeout(0.5)
out, end = [], time.time() + secs
while time.time() < end:
    try:
        d, anc, _, _ = s.recvmsg(128, 64)
    except socket.timeout:
        continue
    if len(d) < 54 or d[12:14] != b"\x08\x00" or d[23] != 6:
        continue
    ihl = (d[14] & 15) * 4
    tot = struct.unpack("!H", d[16:18])[0]
    sp, dp = struct.unpack("!HH", d[14 + ihl:18 + ihl])
    doff = (d[14 + ihl + 12] >> 4) * 4
    if tot <= ihl + doff:
        continue
    ts = next((struct.unpack("qq", a[2][:16]) for a in anc if a[1] == 35), None)
    if ts is None:
        continue
    t = ts[0] + ts[1] / 1e9
    if dp == 11211 and d[30:34] == ip:
        out.append("%.9f o %d" % (t, sp))
    elif sp == 11211 and d[26:30] == ip:
        out.append("%.9f i %d" % (t, dp))
print("\n".join(out))
PY
sudo python3 /tmp/mc-capture.py "$IP" 13 > /tmp/mc-capture.out &
CAP=$!
sleep 0.5
fi
if [ "${CLOAD:-}" = 1 ]; then
# CLOAD=1: the measurement loop in C (one thread per connection, the same request and the same 5 s) instead of the python processes.
# Prints the request count and the round trip each request saw in user space (clock_gettime around write and the read of "END")
cat > /tmp/mc-load.c <<'C'
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <linux/errqueue.h>
#include <linux/net_tstamp.h>
#include <linux/ptp_clock.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#define MAXS 4000000
static const char *ip; static double secs; static pthread_barrier_t bar;
static unsigned *lat[64]; static long cnt[64];
static int hw; static unsigned *hwl[64]; static long hwn[64];	/* hw: round trip between this NIC's stamps (HWTS=1) */
/* hw: per request, the client's own parts (ns): write -> the kernel's TX software stamp (the driver gets the frame), the rest between the
 * TX software stamp and the RX software stamp after the NIC round trip is taken out, and the RX software stamp -> read returns */
static unsigned *part[64][3];
/* and, to split the middle part into this client's TX (driver -> wire) and RX (wire -> kernel): per request the raw differences
 * tx_hw - tx_sw and rx_sw - rx_hw (each holds the offset between the NIC clock and CLOCK_REALTIME) and the request's time; the offset is
 * read from /dev/ptp0 (root) before and after the run and interpolated */
static long long *txo[64], *rxo[64], *ut[64];
/* MC_DUMP=<file> (hw): connection 0's requests, one line each in CLOCK_REALTIME ns: write, TX software stamp, request on the wire,
 * answer off the wire, RX software stamp, read returned (the NIC times moved to CLOCK_REALTIME), for client-irq.py */
static long long *tsw0, *rsw0, *u10;
/* NIC clock - CLOCK_REALTIME now, from the narrowest of PTP_SYS_OFFSET_EXTENDED's samples; *at is the CLOCK_REALTIME time */
static long long phc_off(int fd, long long *at) {
    struct ptp_sys_offset_extended x; memset(&x, 0, sizeof x); x.n_samples = 10;
    if (ioctl(fd, PTP_SYS_OFFSET_EXTENDED, &x)) { perror("PTP_SYS_OFFSET_EXTENDED"); exit(1); }
    long long best = -1, off = 0;
    for (unsigned i = 0; i < x.n_samples; i++) {
        long long a = x.ts[i][0].sec * 1000000000LL + x.ts[i][0].nsec, p = x.ts[i][1].sec * 1000000000LL + x.ts[i][1].nsec,
                  b = x.ts[i][2].sec * 1000000000LL + x.ts[i][2].nsec;
        if (best < 0 || b - a < best) { best = b - a; off = p - (a + b) / 2; *at = (a + b) / 2; }
    }
    return off;
}
static long long rt(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
/* the hardware (ts[2]) and software (ts[0]) stamps of SCM_TIMESTAMPING in a received message, in ns, -1 if absent */
static void stamps(struct msghdr *m, long long *hwt, long long *swt) {
    *hwt = *swt = -1;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(m); c; c = CMSG_NXTHDR(m, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SO_TIMESTAMPING) {
            struct timespec *ts = (struct timespec *)CMSG_DATA(c);
            if (ts[2].tv_sec || ts[2].tv_nsec) *hwt = ts[2].tv_sec * 1000000000LL + ts[2].tv_nsec;
            if (ts[0].tv_sec || ts[0].tv_nsec) *swt = ts[0].tv_sec * 1000000000LL + ts[0].tv_nsec;
        }
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void *run(void *a) {
    long k = (long)a; int one = 1; char buf[256]; struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(11211) };
    inet_pton(AF_INET, ip, &sa.sin_addr);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(s, (void *)&sa, sizeof sa)) { perror("connect"); exit(1); }
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    lat[k] = malloc(MAXS * sizeof(unsigned));
    if (hw) {
        int f = SOF_TIMESTAMPING_TX_HARDWARE | SOF_TIMESTAMPING_RX_HARDWARE | SOF_TIMESTAMPING_RAW_HARDWARE | SOF_TIMESTAMPING_OPT_TSONLY |
                SOF_TIMESTAMPING_TX_SOFTWARE | SOF_TIMESTAMPING_RX_SOFTWARE | SOF_TIMESTAMPING_SOFTWARE |
                SOF_TIMESTAMPING_OPT_TX_SWHW;	/* both TX stamps: without it the driver's hardware stamp suppresses the software one */
        if (setsockopt(s, SOL_SOCKET, SO_TIMESTAMPING, &f, sizeof f)) { perror("SO_TIMESTAMPING"); exit(1); }
        hwl[k] = malloc(MAXS * sizeof(unsigned));
        for (int j = 0; j < 3; j++) part[k][j] = malloc(MAXS * sizeof(unsigned));
        txo[k] = malloc(MAXS * 8); rxo[k] = malloc(MAXS * 8); ut[k] = malloc(MAXS * 8);
        if (k == 0 && getenv("MC_DUMP")) { tsw0 = malloc(MAXS * 8); rsw0 = malloc(MAXS * 8); u10 = malloc(MAXS * 8); }
    }
    pthread_barrier_wait(&bar);
    double end = now() + secs; long n = 0;
    for (;;) {
        double t0 = now();
        if (t0 >= end) break;
        long long u0 = hw ? rt() : 0;
        if (write(s, "get bench\r\n", 11) != 11) { perror("write"); exit(1); }
        int got = 0; long long rx_hw = -1, rx_sw = -1;
        char cb[256];
        while (got < 5 || memcmp(buf + got - 5, "END\r\n", 5)) {
            struct iovec v = { buf + got, sizeof buf - got };
            struct msghdr m = { .msg_iov = &v, .msg_iovlen = 1, .msg_control = cb, .msg_controllen = sizeof cb };
            int r = hw ? recvmsg(s, &m, 0) : read(s, buf + got, sizeof buf - got);
            if (r <= 0) { perror("read"); exit(1); }
            if (hw && rx_hw < 0) stamps(&m, &rx_hw, &rx_sw);	/* the first frame of the answer */
            got += r;
        }
        double t1 = now();
        long long u1 = hw ? rt() : 0;
        if (n < MAXS) lat[k][n] = (unsigned)((t1 - t0) * 1e9);
        if (hw) {
            /* the TX stamp of the request: waits in the error queue (it was sent about a round trip ago) */
            long long tx_hw = -1, tx_sw = -1;
            for (;;) {
                struct msghdr m = { .msg_control = cb, .msg_controllen = sizeof cb };
                if (recvmsg(s, &m, MSG_ERRQUEUE | MSG_DONTWAIT) < 0) break;
                long long h, w;
                stamps(&m, &h, &w);
                if (h >= 0) tx_hw = h;
                if (w >= 0) tx_sw = w;
            }
            if (tx_hw >= 0 && rx_hw > tx_hw && rx_hw - tx_hw < 100000000 && tx_sw >= u0 && rx_sw > tx_sw && u1 >= rx_sw && hwn[k] < MAXS) {
                part[k][0][hwn[k]] = (unsigned)(tx_sw - u0);
                part[k][1][hwn[k]] = (unsigned)((rx_sw - tx_sw) - (rx_hw - tx_hw));
                part[k][2][hwn[k]] = (unsigned)(u1 - rx_sw);
                txo[k][hwn[k]] = tx_hw - tx_sw; rxo[k][hwn[k]] = rx_sw - rx_hw; ut[k][hwn[k]] = u0;
                if (k == 0 && tsw0) { tsw0[hwn[k]] = tx_sw; rsw0[hwn[k]] = rx_sw; u10[hwn[k]] = u1; }
                hwl[k][hwn[k]++] = (unsigned)(rx_hw - tx_hw);
            }
        }
        n++;
    }
    cnt[k] = n; close(s); return 0;
}
static int cmp(const void *a, const void *b) { unsigned x = *(unsigned *)a, y = *(unsigned *)b; return x < y ? -1 : x > y; }
int main(int argc, char **argv) {
    ip = argv[1]; int c = atoi(argv[2]); secs = atof(argv[3]); hw = argc > 4 && !strcmp(argv[4], "hw");
    pthread_t th[64]; pthread_barrier_init(&bar, 0, c);
    int pfd = -1; long long oa = 0, ob = 0, ta = 0, tb = 0;
    if (hw && (pfd = open("/dev/ptp0", O_RDONLY)) >= 0) oa = phc_off(pfd, &ta);
    for (long k = 0; k < c; k++) pthread_create(&th[k], 0, run, (void *)k);
    long tot = 0, m = 0;
    for (int k = 0; k < c; k++) { pthread_join(th[k], 0); tot += cnt[k]; }
    if (pfd >= 0) ob = phc_off(pfd, &tb);
    unsigned *all = malloc(sizeof(unsigned) * tot);
    for (int k = 0; k < c; k++) for (long i = 0; i < cnt[k] && i < MAXS; i++) all[m++] = lat[k][i];
    qsort(all, m, sizeof *all, cmp);
    printf("%ld %.1f %.1f %.1f %.1f\n", tot, all[m / 10] / 1e3, all[m / 2] / 1e3, all[m * 9 / 10] / 1e3, all[m * 99 / 100] / 1e3);
    if (hw) {
        m = 0;
        for (int k = 0; k < c; k++) for (long i = 0; i < hwn[k]; i++) all[m++] = hwl[k][i];
        qsort(all, m, sizeof *all, cmp);
        if (m) printf("%ld %.2f %.2f %.2f %.2f\n", m, all[m / 10] / 1e3, all[m / 2] / 1e3, all[m * 9 / 10] / 1e3, all[m * 99 / 100] / 1e3);
        else printf("0 - - - -\n");
        for (int j = 0; j < 3; j++) {
            m = 0;
            for (int k = 0; k < c; k++) for (long i = 0; i < hwn[k]; i++) all[m++] = part[k][j][i];
            qsort(all, m, sizeof *all, cmp);
            if (m) printf("%.2f %.2f %.2f\n", all[m / 10] / 1e3, all[m / 2] / 1e3, all[m * 9 / 10] / 1e3);
            else printf("- - -\n");
        }
        /* this client's TX (driver -> wire) and RX (wire -> kernel) with the clock offset taken out; the drift over the run is printed */
        for (int j = 0; j < 2; j++) {
            m = 0;
            for (int k = 0; pfd >= 0 && k < c; k++) for (long i = 0; i < hwn[k]; i++) {
                double o = oa + (double)(ob - oa) * (ut[k][i] - ta) / (tb - ta);
                long long v = j == 0 ? txo[k][i] - (long long)o : rxo[k][i] + (long long)o;
                all[m++] = v < 0 ? 0 : (unsigned)v;
            }
            qsort(all, m, sizeof *all, cmp);
            if (m) printf("%.2f %.2f %.2f\n", all[m / 10] / 1e3, all[m / 2] / 1e3, all[m * 9 / 10] / 1e3);
            else printf("- - -\n");
        }
        printf("%.2f\n", pfd >= 0 ? (ob - oa) / 1e3 : 0.0);
        FILE *df = tsw0 && pfd >= 0 ? fopen(getenv("MC_DUMP"), "w") : 0;
        for (long i = 0; df && i < hwn[0]; i++) {
            long long o = oa + (long long)((double)(ob - oa) * (ut[0][i] - ta) / (tb - ta));
            long long tx_sw = tsw0[i], rx_sw = rsw0[i];
            fprintf(df, "%lld %lld %lld %lld %lld %lld\n", ut[0][i], tx_sw, tx_sw + txo[0][i] - o, rx_sw - rxo[0][i] - o, rx_sw, u10[i]);
        }
        if (df) fclose(df);
    }
    return 0;
}
C
gcc -O2 -pthread -o /tmp/mc-load /tmp/mc-load.c || exit 1
fi
if [ "${HWTS:-}" = 1 ]; then
# SIOCSHWTSTAMP on the default route's device: tx_type 1 (on), rx_filter 1 (all) now; 0 and 0 at the end
cat > /tmp/mc-hwts.py <<'PY'
import ctypes, fcntl, socket, struct, sys
dev = [l.split()[0] for l in open("/proc/net/route") if l.split()[1] == "00000000"][0]
cfg = ctypes.create_string_buffer(struct.pack("iii", 0, int(sys.argv[1]), int(sys.argv[1])))
ifr = struct.pack("16sP", dev.encode(), ctypes.addressof(cfg)) + b"\0" * 16
fcntl.ioctl(socket.socket(), 0x89b0, ifr)
print("hw stamps on %s: tx_type %d rx_filter %d" % ((dev,) + struct.unpack("iii", cfg.raw[:12])[1:]))
PY
sudo python3 /tmp/mc-hwts.py 1
trap 'sudo python3 /tmp/mc-hwts.py 0' EXIT
fi
if [ "${CFTRACE:-}" = 1 ]; then
# CFTRACE=1 (with HWTS=1 and CLOAD=1): ftrace on this machine during the 1-connection phase (clock tai, the same as CLOCK_REALTIME here):
# the eth0 interrupt's entry and exit, NAPI polls, frames entering the stack (napi_gro_receive_entry) and sends (net_dev_xmit) on eth0,
# to /tmp/mc-cftrace.txt; with the per-request times in /tmp/mc-dump-c1.txt (client-irq.py). Tracing is reset at the end of the phase
IRQ=$(awk '/eth0/{sub(":","",$1); print $1; exit}' /proc/interrupts)
cat > /tmp/mc-cft.sh <<SH
T=/sys/kernel/tracing
if [ "\$1" = start ]; then
    echo 0 > \$T/tracing_on; echo > \$T/trace; echo tai > \$T/trace_clock; echo 65536 > \$T/buffer_size_kb
    echo "irq == $IRQ" > \$T/events/irq/irq_handler_entry/filter; echo "irq == $IRQ" > \$T/events/irq/irq_handler_exit/filter
    echo 'dev_name == "eth0"' > \$T/events/napi/napi_poll/filter
    echo 'name == "eth0"' > \$T/events/net/napi_gro_receive_entry/filter; echo 'name == "eth0"' > \$T/events/net/net_dev_xmit/filter
    for e in irq/irq_handler_entry irq/irq_handler_exit napi/napi_poll net/napi_gro_receive_entry net/net_dev_xmit; do echo 1 > \$T/events/\$e/enable; done
    echo 1 > \$T/tracing_on
else
    echo 0 > \$T/tracing_on
    cat \$T/trace > /tmp/mc-cftrace.txt
    for e in irq/irq_handler_entry irq/irq_handler_exit napi/napi_poll net/napi_gro_receive_entry net/net_dev_xmit; do echo 0 > \$T/events/\$e/enable; echo 0 > \$T/events/\$e/filter; done
    echo > \$T/trace; echo local > \$T/trace_clock; echo 1408 > \$T/buffer_size_kb; echo 1 > \$T/tracing_on
fi
SH
fi
python3 - "$IP" <<'PY' | tee /tmp/mc-client.out
import multiprocessing as mp, os, socket, subprocess, sys, time
ip = sys.argv[1]
mp.set_start_method("fork")	# the script comes from stdin, which the spawn method cannot load again

def conn():
    s = socket.create_connection((ip, 11211), timeout=5)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s, s.makefile("rb")

def ask(s, f, cmd, lines=1):
    s.sendall(cmd)
    return b"".join(f.readline() for _ in range(lines)).decode().strip().replace("\r\n", " ")

s, f = conn()
print("check:", "set=" + ask(s, f, b"set k1 0 0 5\r\nhello\r\n"), "| get=" + ask(s, f, b"get k1\r\n", 3),
      "| delete=" + ask(s, f, b"delete k1\r\n"), "| get_after=" + ask(s, f, b"get k1\r\n"))
ask(s, f, b"set bench 0 0 5\r\nhello\r\n")

def worker(seconds, q):
    s, f = conn()
    n, end = 0, time.time() + seconds
    while time.time() < end:
        s.sendall(b"get bench\r\n")
        for _ in range(3):
            f.readline()
        n += 1
    q.put(n)

def pkts():	# frames this client's NIC received and sent so far
    dev = [l.split()[0] for l in open("/proc/net/route") if l.split()[1] == "00000000"][:1] or ["eth0"]
    return [int(open("/sys/class/net/%s/statistics/%s" % (dev[0], n)).read()) for n in ("rx_packets", "tx_packets")]

for c in (1, 8):
    p0 = pkts()
    t0 = time.time()
    cft = os.environ.get("CFTRACE") == "1" and c == 1
    if cft:
        subprocess.run(["sudo", "sh", "/tmp/mc-cft.sh", "start"], check=True)
    if os.environ.get("CLOAD") == "1":
        r = subprocess.run((["sudo", "env"] + (["MC_DUMP=/tmp/mc-dump-c1.txt"] if cft else []) + ["/tmp/mc-load", ip, str(c), "5", "hw"]
                            if os.environ.get("HWTS") == "1" else ["/tmp/mc-load", ip, str(c), "5"]),
                           capture_output=True, text=True, check=True).stdout.split()
        if cft:
            subprocess.run(["sudo", "sh", "/tmp/mc-cft.sh", "stop"], check=True)
        total = int(r[0])
        p1 = pkts()
        print("c%d get: req_per_s=%.0f" % (c, total / 5))
        print("c%d C client round trip in user space: p10 %s p50 %s p90 %s p99 %s us" % (c, *r[1:5]))
        if len(r) > 5:
            print("c%d round trip between this NIC's stamps (request out -> answer in): n=%s p10 %s p50 %s p90 %s p99 %s us" % (c, *r[5:10]))
            print("c%d this client: write -> TX software stamp p10 %s p50 %s p90 %s; the two software stamps minus the NIC round trip p10 %s p50 %s p90 %s;"
                  " RX software stamp -> read returns p10 %s p50 %s p90 %s us" % (c, *r[10:19]))
            print("c%d this client's NIC side: TX software stamp -> request on the wire p10 %s p50 %s p90 %s; answer off the wire -> RX software stamp"
                  " p10 %s p50 %s p90 %s us (NIC clock - CLOCK_REALTIME moved %s us over the phase)" % (c, *r[19:26]))
    else:
        q = mp.Queue()
        ps = [mp.Process(target=worker, args=(5, q)) for _ in range(c)]
        [p.start() for p in ps]
        [p.join() for p in ps]
        total = sum(q.get() for _ in ps)
        p1 = pkts()
        print("c%d get: req_per_s=%.0f" % (c, total / 5))
    print("frames c%d: rx_per_req=%.2f tx_per_req=%.2f (the client's NIC, whole phase)" % (c, (p1[0] - p0[0]) / total, (p1[1] - p0[1]) / total))
    print("phase c%d %.6f %.6f" % (c, t0, time.time()))
PY
if [ -n "${CAP:-}" ]; then
wait "$CAP"
python3 - /tmp/mc-client.out /tmp/mc-capture.out <<'PY'
import sys
ph = [l.split()[1:] for l in open(sys.argv[1]) if l.startswith("phase ")]
ev = [l.split() for l in open(sys.argv[2]) if l.strip()]
def pct(v, q):
    return v[min(len(v) - 1, int(q * len(v)))] if v else 0
for name, a, b in ph:
    a, b = float(a) + 0.5, float(b) - 0.5	# leave out the start and the end of the phase
    last = {}
    srv, cli = [], []
    for t, d, p in ev:
        t = float(t)
        if not a <= t <= b:
            continue
        k = last.get(p)
        if d == "o":
            if k and k[1] == "i":
                cli.append(t - k[0])
        elif k and k[1] == "o":
            srv.append(t - k[0])
        last[p] = (t, d)
    srv.sort(); cli.sort()
    n = len([1 for t, d, p in ev if d == "i" and a <= float(t) <= b])
    print("capture %s: answers_seen=%d server_net_us mean=%.1f p50=%.1f p90=%.1f p99=%.1f client_us mean=%.1f p50=%.1f p90=%.1f p99=%.1f" % (
        name, n, 1e6 * sum(srv) / max(1, len(srv)), 1e6 * pct(srv, .5), 1e6 * pct(srv, .9), 1e6 * pct(srv, .99),
        1e6 * sum(cli) / max(1, len(cli)), 1e6 * pct(cli, .5), 1e6 * pct(cli, .9), 1e6 * pct(cli, .99)))
PY
fi
