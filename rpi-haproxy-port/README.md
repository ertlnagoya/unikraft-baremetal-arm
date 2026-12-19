[日本語](README.ja.md)

# rpi-haproxy-port — HAProxy 3.0.11 on Raspberry Pi 5 bare metal

Runs HAProxy 3.0.11 (HTTP load balancer and proxy) on Unikraft on the Pi 5 without a hypervisor. The sources are those of [`../app-ports`](../app-ports/README.md) (`haproxy-port`), unchanged; Ethernet is the RP1 driver of [`../rpi-net-port`](../rpi-net-port/README.md). The layout is that of [`../rpi-redis-port`](../rpi-redis-port/README.md), from which it was generated.

- Last updated: 2026-11-04
- Status: runs on bare metal and on QEMU (Mac, HVF). Compared with native Linux and KVM on the same Pi 5 (`../ARM_NATIVE_BENCHMARK.md` §1.5, §2.3)

## 1. Files

| File | What it is |
|---|---|
| `libhaproxy/` | `Config.uk` of haproxy-port with the virtio, binary buddy and `-initrd` selects removed; `Makefile.uk` includes haproxy-port's source list as is |
| `Config.uk`, `Makefile.uk`, `runner.c` | as in `../rpi-redis-port` (driver options, watchdog, result table, reboot after 120 s). `__wrap_main` replaces the firmware's bootargs with `haproxy -f /etc/haproxy.cfg -db` |
| `defconfigs/rpi`, `qemu-virt` | Pi 5 bare metal (RP1 Ethernet, DHCP, TLSF without clearing at boot) and QEMU/KVM; haproxy-port's `initrd/` with `root-lan/etc/haproxy.cfg` laid over it (the backend set to pi5b:9000 on the LAN) is embedded |
| `build.sh` | `bash build.sh <defconfig>` → `build-artifacts/haproxy_<defconfig>.img`. Needs the application's sources (`bash ../app-ports/fetch-sources.sh haproxy`) |
| `run-baremetal.sh`, `haproxy-client.sh` | tryboot, wait for an answer, check from the wired client (default `pi5b`). The client starts the backend on the client machine (python3's http.server, port 9000), fetches the page through HAProxy with curl, measures 1 and 8 connections through HAProxy with wrk, and the backend directly. Around each wrk it records the client machine's listen-queue overflows. `BACKLOG=<n>` gives the backend a backlog of n (§4; the run-*.sh scripts pass it on) |
| `build-native.sh`, `run-native.sh`, `run-kvm.sh` | the native build for the comparison (`../rpi-baremetal-port/tools/build-native-port.sh`, `native/haproxy`) and runs natively and on KVM on the Pi (same client) |
| `defconfigs/rpi-stats`, `qemu-virt-stats` | statistics builds printing TLSF's use and peak. With `WAIT_EXIT=1 bash run-kvm.sh` the guest runs to its end and the last lines remain |

On QEMU, give the arguments with `-append` as they are (a `--` in between is passed on as an argument too).

## 2. Results

- On the Mac's QEMU, the page of a backend on the Mac comes back through HAProxy
- Pi 5 bare metal (`evidence/baremetal-20261104-0712.txt`, client pi5b): answered about 24 s after the reboot order. The backend's page comes back through HAProxy. Through HAProxy 1,688 req/s on 1 connection and 2,622 on 8; the backend directly 2,934 req/s on 8, so the rate is set by the python3 backend. The p99 through HAProxy on 8 connections is 2.68 s; it comes from the backend's listen queue overflowing (§4)
- The first two runs (`0649`, `0703`) did not pass the readiness check, which waited for HTTP 200: the backend starts only with the client script, and until then HAProxy tries it for several seconds before answering 503. The check is now a TCP connection
- Three-way comparison (2026-11-04; rates are the mean of 3 runs, TLSF peaks from one run; `../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`, `apps3way-apps4-stats-20261104-0937.txt`; all three measured with the packet work on one core, core at 910 MHz and 180 s after boot, `../ARM_NATIVE_BENCHMARK.md` §5.5): Through HAProxy, 1,325 (native), 1,092 (KVM) and 1,938 (bare metal) req/s on 1 connection. On 8 connections all three give about 3,000 req/s, set by the python3 backend. App memory (TLSF peak) is 2.27 MiB on KVM and 2.21 MiB on bare metal; native peak resident memory is 4.16 MiB.

## 3. Not done

- Nothing (overall remaining work in `../ARM_NATIVE_BENCHMARK.md` §7)

## 4. The tail latency on 8 connections (2026-11-07)

**Goal.** Through HAProxy on 8 connections, the three ways are equally fast (about 3,100 req/s), but p99 differs widely: 894 ms native, 2,580 ms bare metal, 3.8 ms KVM (the three-way comparison in `../ARM_NATIVE_BENCHMARK.md` §1.7). This section finds where the tail comes from.

**Expectation.** The backend (python3's `http.server`) answers in HTTP/1.0 and closes the connection after each reply, so HAProxy opens a new backend connection per request. `http.server`'s listen backlog is socketserver's default of 5. When connections keep coming, the queue overflows, and a dropped SYN waits for HAProxy's retransmit. The first retransmit comes after 1 s on Linux and 3 s on lwIP (`pcb->rto = 3000 / TCP_SLOW_INTERVAL` in `tcp.c`), which matches the difference between native's and bare metal's p99.

**Means.** `haproxy-client.sh` now records the listen-queue overflows of the client machine (pi5b, where the backend runs; `nstat`'s `TcpExtListenOverflows` and `TcpExtListenDrops`) before and after each wrk. `BACKLOG=<n>` starts the backend with a backlog of n. Native, KVM and bare metal ran once each with backlog 5 (the default) and 128, with the client's tools on cores 1–3 (`evidence/native-20261107-1635.txt`, `kvm-20261107-1636.txt`, `baremetal-20261107-1636.txt`; for 128, `-1639`, `-1640`, `-1640`).

**Results** (8 connections through HAProxy):

| | Backlog 5: req/s | p99 | Overflows | Backlog 128: req/s | p99 | Overflows |
|---|---|---|---|---|---|---|
| Native | 3,188 | 877 ms | 22 | 3,075 | 3.81 ms | 0 |
| KVM | 3,009 | 4.07 ms | 1 | 3,041 | 3.95 ms | 0 |
| Bare metal | 3,081 | 2,550 ms | 6 | 3,056 | 3.88 ms | 0 |

**Conclusions.**
- **The tail on 8 connections came from the backend's listen queue overflowing: SYNs were dropped, and HAProxy waited to retransmit them.** With a backlog of 128 there were no overflows in any of the three, and p99 came to 3.8–4.0 ms in all of them. The "overflows" and "p99" columns show it.
- The tails differ in length because the first SYN retransmit comes at different times (1 s on Linux, 3 s on lwIP). It is not a difference in how fast HAProxy runs.
- KVM showed no tail because its run had almost no overflows (one). Why KVM overflows less was not checked.
- The rate (req/s) does not change with the larger backlog; it is set by the backend. The rates of the earlier three-way comparisons stand.
