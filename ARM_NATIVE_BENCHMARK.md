[日本語版](ARM_NATIVE_BENCHMARK.ja.md)

# ARM native performance evaluation — comparing Linux native, Unikraft KVM and Unikraft bare metal

- Created: 2026-10-24
- **Raw logs are not in this repository.** The file names under `evidence/` (and the dated `.txt` and `.log` names) say which log a number came from; they are not links. The addresses and machine names are replaced: `pi5` is the measured Raspberry Pi 5, `pi5b` the client (another Raspberry Pi 5), `client` an earlier client machine
- **This is a chronological record.** An explanation given in one place is sometimes corrected by a later test; the later one holds. Nothing that failed or turned out unfavourable was taken out
- Machine: Raspberry Pi 5 (8 GB, pi5), Raspberry Pi OS (kernel 6.18.50+rpt-rpi-2712, 16 KiB pages). No fan (SoC at 50–66 ℃ during measurement)
- Status: **On 1 core, we measured CPU, memory and SQLite (speedtest1) performance, and resource consumption (memory, image, boot time). For each of the three, we confirmed by measurement that the CPU runs at 2.40 GHz. After a review of the first measurements (2026-10-24), we re-measured excluding waits for UART output. We also did a PMU-based diagnosis of the causes (§3), and measurements with the allocator replaced by TLSF and musl's memcpy, memset, memcmp and memmove replaced by fast versions (§4). If, on top of this, Speculative Store Bypass mitigation (SSBS) is set the same as native, the gap to native shrinks from 1.41–1.42× to 1.015× on KVM and 1.056× on bare metal (§4.3). Bare metal was 3–4% slower than KVM because of the placement on DRAM; spreading the heap brings the gap to 0.9% (§4.10). In the latest three-way comparison of the seven network apps (2026-11-08, builds with lwIP's PSH fix, the GEM's AMP and the dentry cache as defaults), with the client's processes pinned to its cores 1–3, against native after a bulk transmit from the Pi, bare metal is 1.14–1.24× on 1 connection and reconnecting and 1.15–1.43× on 8 connections (the top is nginx; Redis's pipeline 1.02×, HAProxy 0.99×), and KVM 0.37–0.75× (§1.7)**

## 1. Performance

### 1.1 CPU and memory

| Measurement | Linux native | Unikraft KVM | Unikraft bare metal | Bare metal, heap spread |
|---|---|---|---|---|
| CPU frequency (measured) | 2.400 GHz (`vcgencmd measure_clock arm`) | 2.398 GHz (virtual PMU. Time spent in the host is not counted) | 2.400 GHz (PMU) | 2.400 GHz (PMU) |
| CPU-only computation (parwork, 2×10⁹ iterations) | 5.921 s | 5.912 s (0.998×) | 5.890 s (0.995×) | 5.890 s (0.995×) |
| Memory bandwidth copy (MB/s) | 11,829 | 9,174 (0.78×) | 11,551 (0.98×) | 11,482 (0.97×) |
| Memory bandwidth scale | 9,463 | 8,956 (0.95×) | 10,186 (1.08×) | 11,077 (1.17×) |
| Memory bandwidth add | 11,942 | 7,087 (0.59×) | 11,706 (0.98×) | 12,048 (1.01×) |
| Memory bandwidth triad | 11,136 | 7,104 (0.64×) | 13,050 (1.17×) | 11,991 (1.08×) |
| Read latency (random walk over 256 MiB) | 115.6 ns | 125.1 ns (1.08×) | 103.9 ns (0.90×) | 118.7 ns (1.03×) |

Measured on 2026-10-31 in one session, 3 runs each, average; the difference between maximum and minimum is within 1% except for bare-metal parwork (5.890–5.929 s, the steps of §4.11; the table shows the most frequent value). Ratios are relative to native; for time, smaller is faster, and for bandwidth, larger is faster. "Heap spread" takes the default heap from 7 regions of 1 GiB in 64 KiB units (`rpi-bench-spread`, §4.10); native and KVM run on the Linux spreading. Record: `rpi-baremetal-port/evidence/aligned-memory-20261031-2221.txt`

- **Spreading does not help every memory measure.** With the heap spread, scale and add rise 9% and 3%, copy falls 1%, triad falls 8%, and latency rises 14%, to about native. The spread column is from the final image (`evidence/aligned-memory-20261101-0821-rebuilt.txt`, 3 runs); an earlier image that differed only in the failure path of `heapspread.c` gave copy 11,120 and scale 10,988 (the 2026-10-31 record), so differences of about 3% between images are not meaningful (cause not investigated). The rise in latency is probably TLB misses (64 KiB entries instead of 1 GiB blocks; not verified). KVM stays the lowest on bandwidth under the same spreading as native, so its loss is not placement

- **CPU-only computation is almost the same on all three.** The frequencies also match, so the premise of the comparison holds.
  - Bare metal being 0.5% faster is likely because there are no OS interrupts or virtualization entries/exits (not verified)
  - The parwork result values matched across all three
- **Memory differs by environment.**
  - **Bare metal:** read latency, scale and triad were the best, and copy and add were almost the same as native. Bare-metal Unikraft maps RAM with large 1 GiB and 2 MiB blocks, so fewer TLB misses may be one reason. However, bench does not count TLB misses (speedtest1 does, §3)
  - **Native:** the kernel uses 16 KiB pages. The THP setting was not recorded
  - **KVM:** worst on every measure, with add and triad bandwidth down about 40%. The cause has not been verified. The stage 2 mapping is one candidate, but sequential reads and writes should have few TLB misses, and it does not explain why add and triad drop differently from copy and scale

### 1.2 SQLite (speedtest1 size 400)

**The current builds, with DRAM placement aligned (2026-10-31).** Unikraft is the TLSF + AOR + strcspn + SSBS build (§4.5, §4.6). The Pi 5 Linux spreads its pages over eight 1 GiB regions by default (`numa=fake=8 numa_policy=interleave`), and native and KVM run on top of that. Bare metal was given the same spreading (speedtest1's heap takes 64 KiB chunks in turn from 7 regions of 1 GiB, `APPRPISQLITE_SCATTER=4`, §4.10). 3 runs each (`rpi-baremetal-port/evidence/aligned-3way-20261031-1748-native-kvm.txt`, `aligned-3way-20261031-1750-baremetal.txt`)

| | Linux native (`TOTAL`) | Unikraft KVM | Unikraft bare metal (spread) | (reference) bare metal (not spread) |
|---|---|---|---|---|
| speedtest1 size 400 | 19.885, 19.888, 19.911 s | 20.024, 19.625, 19.620 s | **19.525, 19.533, 19.516 s** | 20.482, 20.473, 20.477 s |
| Ratio to native (mean) | 1 | 0.993 | **0.981** | 1.029 |

- With DRAM placement aligned, bare metal is the fastest of the three: 1.9% faster than native and 1.2% faster than KVM (0.5% without KVM's first run of 20.024 s). Without the spreading, bare metal is 2.9% slower than native
- Only the application heap (speedtest1's 448 MiB) is spread; Unikraft's own allocations stay contiguous
- With the whole default heap spread (`RPI_HEAPSPREAD`, §4.10 item 7) bare metal takes 19.508, 19.511 and 19.511 s, unchanged from spreading only its heap.
- The table below is the comparison before the allocator was changed (2026-10-24); no environment's placement was aligned there

**Before the allocator was changed (2026-10-24)**

| Allocator | Linux native (`TOTAL`) | Unikraft KVM | Unikraft bare metal | Bare metal / KVM |
|---|---|---|---|---|
| Default (binary buddy) | 19.88 s | 28.05 s (**1.41×**) | 28.31 s (**1.42×**) | 1.009 (+0.25 s) |
| MEMSYS5 (`--heap` 1 GiB − 64 KiB) | 21.37 s | 26.47 s (**1.24×**) | 27.70 s (**1.30×**) | 1.046 (+1.23 s) |

Each value is the average of 3 runs, and the difference between maximum and minimum is within 0.3% of the average.

Re-measured on 2026-11-01. Bare metal and KVM MEMSYS5 use the images of 2026-10-24 unchanged; KVM default was rebuilt on 2026-10-31 and native on 2026-10-30 (mean of 3 each, `evidence/bench-3way-20261101-1614-native.txt`, `-1616-kvm.txt`, `-1620-baremetal.txt`). Default: native 19.91 s, KVM 28.06 s, bare metal 28.30 s. MEMSYS5: KVM 26.48 s, bare metal 27.70 s. All within 0.2%, so the table reproduces. Only MEMSYS5 native had one outlier, 21.34, 21.80, 21.34 s (mean 21.50 s); without it the value is 21.34 s, within 0.2% of the 21.37 s of the table. The outlier was not investigated

**Measured interval:**
- **Unikraft:** the whole of speedtest1's main (`wall`). Both are "quiet" builds: boot log at ERR and above, standard output discarded. Waits for output to the bare-metal PL011 (115200 baud) were excluded from the measurement, and KVM was put under the same condition
- **Native:** the `TOTAL` that speedtest1 itself prints. The whole of main is longer than `TOTAL` by the initialization; looking at both on KVM with output, the difference was about 0.03 s (0.1%)

**How to read it:**
- **The gap to native (1.4×, 1.2–1.3×) is almost the same on KVM and bare metal.** The gap arises inside Unikraft, not from virtualization. Taking the allocator out of the path with MEMSYS5 narrows the gap, so the allocator is part of it (consistent with the memory usage in §2)
- **Bare metal did not become faster than KVM.** It is 0.9% slower with the default and 4.6% slower with MEMSYS5. In the simple bandwidth and latency measurements bare metal is equal or better, so those cannot explain this gap. The diagnosis is in §3
- **Waiting for UART output was only part of this gap.** With the output builds, bare metal took 28.51 s and 27.97 s, and KVM 28.32 s and 26.54 s. Removing the output shortened bare metal by 0.20 s and 0.27 s, and KVM by 0.27 s and 0.08 s. So KVM's PL011 also took time, emulated as it is
- **The values estimated on 2026-10-23 from the time the Pi took to return to Linux (`rpi-sqlite-port/README.md`), "about 1.3×" and "about 1.47×", both had wide margins and do not match the directly measured 1.42×.**

### 1.3 Four cores (2026-10-29)

**Goal.** §1.1 and §1.2 compare one core only. Check whether speed, and the effect of splitting the same work across 4 cores, differ among the three.

**Means.** CPU-only parwork in 4 units (one unit is 2.5×10⁹ iterations of xorshift64*), measured as 4 units in sequence on 1 core and as 1 unit each on 4 cores. Unikraft uses rpihello's parwork test (`APPRPIHELLO_PARWORK`, now timing each unit); native runs the same function in 4 threads with `rpi-baremetal-port/parwork4-native.c` (unit u pinned to core u). KVM uses `-smp 4` with QEMU pinned to cores 0–3. Bare metal leaves its results in RAM. Procedure: `rpi-baremetal-port/parwork-3way.sh`; records: `rpi-baremetal-port/evidence/parwork-3way-20261029-0959-native.txt`, `-1003-kvm.txt`, `-1005-baremetal.txt`.

| Time of 4 units | Linux native (3 runs) | Unikraft KVM (3 runs) | Unikraft bare metal (2 runs) |
|---|---|---|---|
| 1 core | 29.59 s (core 0 and core 1 alike) | 29.48–29.51 s | 29.47–29.52 s |
| 4 cores | 7.40 s | 7.42 s | 7.41 s |
| 4 cores / 1 core | 0.250 | 0.252 | 0.251 |
| Time of one unit (1 core) | 7.397–7.399 s | 7.369–7.394 s | 7.363 s normally, sometimes 7.386 or 7.434 s |

- **With 4 cores the time drops to almost a quarter in all three.** The work uses no memory, so splitting works equally well. The result values match in all three and all units
- **The time of one unit is ordered bare metal < KVM < native** (7.363, 7.370, 7.397 s). Native being 0.5% longer is the same tendency as §1.1
- **On bare metal, each unit takes either exactly 7.36269 s (to the nanosecond) or longer by an exact multiple (1, 2, 3) of 23.67 ms.** The CPU is not stopped: the same work takes more cycles, in steps of 0.32% (the CPU stays at 2.400 GHz; §4.4, afternoon of 2026-10-29)

### 1.4 The four ported apps, three ways (2026-11-04)

(Note of 2026-11-06: bare metal and KVM in this section's table predate lwIP's PSH fix and the GEM's AMP, and native was not matched for the Pi's transmit state. Read the latest three-way ratios of the network apps from the table in §1.7 "The three-way comparison redone with the dentry cache as the default" (2026-11-08). The SQLite values stand as they are.)

**Aim.** Compare the ported apps (SQLite, the small server, nginx, Redis) on Linux native, Unikraft KVM and Unikraft bare metal on the same Pi 5, on the same day, with the same client and the current defaults (TLSF without clearing at boot, §2.1). Resource use is in §2.2.

**Means.** `rpi-baremetal-port/apps-3way.sh perf` runs every app on the three environments in turn, three rounds (2026-11-04 15:33–16:40). The core that does packet work, the clocks and the state before measuring were matched between the three, following the checks of §5.5.
- **Native:** the same sources built for Linux (each port's `build-native.sh`; speedtest1 dynamically linked with glibc, the others statically linked with glibc). One core (`taskset -c 1`), governor performance. The Pi's Ethernet interrupts (eth0) were also handled on core 1 (`ONECORE=1`)
- **KVM:** 1 vCPU, `-m 3G` (SQLite) or `512M` (servers). The whole QEMU process (the vCPU, the vhost thread that carries the packets, the main thread) is on core 1 with `taskset -c 1`, and the host's Ethernet interrupts were also handled on core 1 (`ONECORE=1`). The servers reach the LAN directly through macvtap and vhost-net
- **Bare metal:** booted with tryboot. The driver, lwIP and the app all run on one core. SQLite is the build of §1.2 (heap spread over the DRAM regions)
- **Clocks:** ARM 2.4 GHz and core 910 MHz on all three. On bare metal the firmware lowers the clocks about a minute after boot, so `force_turbo=1` was added to tryboot.txt (§4.10 item 12)
- **State before measuring:** `apps-3way.sh` runs each app native → KVM → bare metal, and the Pi reboots in the bare-metal run. Native and KVM were measured 180 s after the Pi booted (`SETTLE=180`; 180–216 s after boot in the records)
- **Client:** the servers are measured from pi5b (another Raspberry Pi 5, Debian 13, wired 1 GbE) with each port's client script (wrk 4.1, redis-benchmark 8.0.2)
- The differences from the run before the conditions were matched (2026-11-03 9:07–9:47, `evidence/apps3way-perf-20261103-0907.txt`) are in the reading below and in §5.5

**Results** (mean of three rounds, brackets hold the lowest–highest or, with ×, the ratio to native; `rpi-baremetal-port/evidence/apps3way-perf-20261104-1533.txt`, tables made with `apps-3way-summary.py`):

| App, test | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| SQLite speedtest1 size 400 (s, lower is faster) | 19.92 (19.91–19.92) | 19.75 (0.99×) | 19.50 (0.98×) |
| Small server, 1 connection (req/s) | 6,230 | 4,738 (0.76×) | 10,777 (1.73×) |
| 〃 8 connections | 46,878 (46,449–47,667) | 32,902 (0.70×) | 108,421 (2.31×) |
| 〃 new connection per request | 3,396 | 2,488 (0.73×) | 5,296 (1.56×) |
| 〃 send and receive 256 MiB (Mbit/s) | 935, 935 | 946, 943 | 943, 941 |
| nginx, 1 connection (req/s) | 5,543 | 3,838 (0.69×) | 7,217 (1.30×) |
| 〃 8 connections | 45,888 (45,318–46,175) | 21,755 (0.47×) | 36,553 (0.80×) |
| 〃 new connection per request | 3,396 | 2,288 (0.67×) | 4,755 (1.40×) |
| 〃 1 MiB, 8 at a time (MB/s) | 112 | 112 | 111 |
| Redis GET, 1 connection (req/s) | 6,173 | 4,633 (0.75×) | 10,640 (1.72×) |
| 〃 8 connections | 42,260 (42,105–42,391) | 30,698 (0.73×) | 84,627 (2.00×) |
| 〃 8 connections, 16-deep pipelining | 474,353 (425,532–561,798) | 337,663 (0.71×) | 676,851 (1.43×) |

Redis SET and PING follow GET (SET: 1 connection 6,149, 4,618, 10,591; 8 connections 41,964, 30,091, 84,295; pipelined 467,744, 315,310, 609,759). Most values varied by less than 2% of their mean between rounds. The larger ones were Redis: native pipelining (SET −13.5% to +9.5%, GET −10.3% to +18.4%), bare-metal 8-connection PING (−4.2% to +6.0%) and native 8-connection PING (−3.4% to +1.7%).

**Reading.**
- **SQLite, which uses only CPU and memory, is within 2% on all three, bare metal fastest.**
- **For the network apps, bare metal is fastest with one connection (1.3–1.7× native) and KVM slowest (0.7–0.8×).** With one connection the rate is the request–response round trip, and bare metal has neither the kernel nor the virtualisation layer in it
- **Native and KVM in this table, however, kept Pi OS batching receive and transmit interrupts for up to 49 µs.** The bare-metal driver does not batch. Measured again with batching matched, bare metal's ratio became 1.14× (small server, Redis) and 0.91× (nginx) on 1 connection, and 1.20× (small server), 0.98× (Redis GET) and 0.63× (nginx) on 8 connections (§1.7). The sizes of the bare-metal-to-native ratios in the reading below include this difference in batching. Also, bare metal and KVM in this table were measured with builds whose lwIP sets no PSH at the end of a multi-vector write (before 2026-11-06); nginx's and memcached's values carry that effect (§1.7 "The seven-app three-way comparison redone with PSH"). Nor did bare metal write the GEM's AMP (written with the Linux value by default from 2026-11-06; §1.7 "The three-way comparison redone with AMP as the default")
- **With 8 connections too, bare metal is 2.0–2.3 times native for the small server and Redis. nginx alone is at 0.80× native.** The cause is not the send path but nginx opening the file on every request (on Unikraft through vfscore and ramfs): with opened files kept (`open_file_cache`) bare metal gives 46,332–46,492 req/s, equal to native, and native does not change (2026-11-03, measured before the conditions were matched, `rpi-nginx-port` §9) (Added 2026-11-06: the send path had a cause too. lwIP set no PSH at the end of nginx's `writev`, and the client's GRO held each answer for up to 20 µs. With that fixed, bare metal's nginx on 8 connections went from 36,553 to 55,210 req/s with batching matched (§1.7). The share of opening files has not been measured again with PSH)
- **With Redis 16-deep pipelining, bare metal is 1.43× and KVM 0.71×.** Native varied a lot between rounds (paragraph above)
- **With a new connection per request, KVM is 0.67–0.73× and bare metal 1.40–1.56×.** For the small server, lwIP's limit on TIME_WAIT connections (`LWIP_TCP_TIMEWAIT_MAX=64`, `rpi-baremetal-port/patches-lwip/0004`) went into the default configurations (`rpi`, `rpi-irq`, `qemu-virt`, `fc`, `vz`) on 2026-11-03. Before that, TIME_WAIT connections piled up and both Unikraft environments dropped to 0.2× (KVM 680, bare metal 701 req/s, `evidence/apps3way-perf-20261103-0907.txt`). Firecracker and VZ ran too (one run each, `rpi-net-port/evidence/fc-20261103-1115.txt`, `vz-20261103-1115.txt`)
- **Bandwidth is the same on all three, near the 1 GbE limit.**
- **With the conditions matched, many of native's values with several connections went down.** Compared with the earlier run (native interrupt work on core 0, bare-metal core at 500 MHz, native about a minute after a reboot), native on 8 connections was −10% for the small server, −8 to −9% for Redis and −21 to −27% for Redis pipelining; nginx was −1%. KVM on 8 connections was −10 to +2% (small server −9.5%, Redis −2 to −4%, nginx +1.8%), and bare metal −2 to +3%. On 1 connection every environment was within ±2.3%, except the small server on KVM at −4.3%. As a result, bare metal's ratio to native went from 2.07× to 2.31× on 8 connections (small server), from 1.82× to 2.00× (Redis GET), and from 1.05× to 1.43× with pipelining

### 1.5 The four newly ported apps, three ways (2026-11-04)

(Note of 2026-11-06: this section's table was also measured before the PSH fix and AMP. Read the latest three-way ratios from the table in §1.7 "The three-way comparison redone with the dentry cache as the default" (2026-11-08).)

**Aim.** Check whether the apps ported on 2026-11-03 and 04 — memcached 1.6.30 (a cache server in C), lighttpd 1.4.76 (an HTTP server in C), HAProxy 3.0.11 (an HTTP load balancer and proxy in C) and dnsmasq 2.91 (a DNS forwarder and server in C) — follow the pattern of the four apps of §1.4. Resource use is in §2.3.

**Method.** As §1.4: `rpi-baremetal-port/apps-3way.sh apps4` runs each app in the three environments in turn, three rounds (2026-11-04 16:40–17:59).
- **Native:** the sources, include paths and app flags that each port's `Makefile.uk` in `app-ports/` lists, built for Linux, glibc, statically linked (`rpi-baremetal-port/tools/build-native-port.sh`, each port's `build-native.sh`). Two apps needed a change for Linux: for memcached, the bundled libevent no longer defines `arc4random_buf` again, which glibc has; for dnsmasq, upstream `netlink.c` replaces `shim/netlink_shim.c` (which reads lwIP's interface list), and `if_indextoname()` gives the `uk_netif_indextoname()` that the port's patch calls (`rpi-dnsmasq-port/native-shim.c`). lighttpd and dnsmasq use privileged ports and run as root
- **Cores, KVM, bare metal, clock, state before measuring, client:** as §1.4 (packet work on one core for all three, `-m 512M`, macvtap and vhost-net, bare metal with `force_turbo=1` in tryboot.txt, 180 s after boot, client pi5b)
- **Client tests:** memcached, python3, get of one key on 1 connection and on 8 (8 processes), 5 s each; lighttpd, wrk, 1 connection, 8 (keep-alive) and a new connection per request, 8 s each; HAProxy, wrk on 1 and 8 connections through HAProxy to a backend on the client machine (python3's http.server); dnsmasq, python3, one name looked up 2,000 times one at a time
- memcached uses the poll backend of its bundled libevent both natively and on Unikraft (the bundled libevent has only poll, not Linux's epoll). The other three also use poll in both (lighttpd by configuration, HAProxy `USE_POLL`, dnsmasq poll; checked 2026-11-04, §5.5)
- The differences from the run before the conditions were matched (2026-11-04 8:33–9:16, `evidence/apps3way-apps4-20261104-0833.txt`) are in the reading below

**Results** (mean of 3 rounds; brackets hold min–max or, with ×, the ratio to native. `rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`, table from `apps-3way-summary.py`):

| App, test | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| memcached get, 1 connection (req/s) | 6,294 (6,292–6,296) | 4,262 (0.68×) | 9,102 (1.45×) |
| 〃 8 connections | 47,857 (47,640–48,177) | 27,175 (0.57×) | 51,376 (1.07×) |
| lighttpd, 1 connection (req/s) | 5,763 | 4,557 (0.79×) | 9,805 (1.70×) |
| 〃 8 connections | 48,765 (48,373–49,080) | 30,872 (0.63×) | 92,044 (1.89×) |
| 〃 new connection per request | 3,378 | 2,356 (0.70×) | 4,976 (1.47×) |
| HAProxy, 1 connection (req/s) | 1,325 | 1,092 (0.82×) | 1,938 (1.46×) |
| 〃 8 connections | 2,983 | 2,931 (0.98×) | 2,968 (0.99×) |
| 〃 backend directly, 8 connections | 3,042 | 3,057 | 2,989 |
| dnsmasq, one at a time (queries/s) | 5,992 | 4,734 (0.79×) | 10,495 (1.75×) |

Most values vary within 2% of the mean between rounds. Those above 2% are HAProxy on 1 connection (native −2.6% to +4.2%, bare metal −3.8% to +3.6%), the backend measured directly (native −3.0% to +2.1%, bare metal −2.3% to +2.9%), bare-metal lighttpd with a new connection per request (−3.5%), bare-metal memcached on 1 connection (−2.9%) and KVM memcached on 8 connections (−2.2% to +2.6%).

**Reading.**
- **In the one-round-trip-at-a-time tests (1 connection, dnsmasq), as in §1.4, bare metal is fastest (1.45–1.75× native) and KVM slowest (0.68–0.82×).**
- **Native and KVM in this table, however, kept Pi OS batching receive and transmit interrupts for up to 49 µs.** The bare-metal driver does not batch. Measured again with batching matched, bare metal's ratio became 0.91–1.22× on 1 connection, and 1.14× (lighttpd) and 0.59× (memcached) on 8 connections (§1.7). The sizes of the bare-metal-to-native ratios in the reading below include this difference in batching. Also, bare metal and KVM in this table were measured with builds whose lwIP sets no PSH at the end of a multi-vector write (before 2026-11-06); memcached's values carry that effect (§1.7). Nor did bare metal write the GEM's AMP (written by default from 2026-11-06; §1.7)
- **lighttpd on 8 connections is also 1.89× native on bare metal, the same pattern as the small server of §1.4 (2.31×).** With a new connection per request it is 1.47×; the TIME_WAIT limit made the default in §1.4 (`LWIP_TCP_TIMEWAIT_MAX=64`) is at work. Why it differs from nginx (0.80× in §1.4, caused by opening the file on every request) was not examined (Added 2026-11-06: the main reason was the missing PSH. nginx answers with `writev` and was hit; lighttpd's values stayed within ±2% with PSH. §1.7)
- **memcached on 8 connections is 1.07× native on bare metal and 0.57× on KVM.** In the run before the conditions were matched, native did its packet work on core 0 and reached 82,332 req/s, with bare metal at 0.58× and KVM at 0.35×. With native's interrupt work on the same core as the server, native went down by 42%. That most of the earlier gap came from the different packet-work cores agrees with what §1.6 expected. Bare metal's ratio (1.07×) is smaller than lighttpd's (1.89×) and the small server's (2.31×) because neither server uses its CPU up on 8 connections; the rate is set by how long one request's round trip takes. Most of bare metal's longer round trip arises inside the client (8 python processes), and native is slowed by receive-interrupt batching (§1.6)
- **HAProxy on 8 connections gives about 3,000 req/s on all three, about the backend's own rate measured directly (about 3,000 req/s).** The rate is set by the python3 backend, and HAProxy's differences show only on 1 connection
- **Differences from the run before the conditions were matched:** native on 8 connections was −42% for memcached and −1% for lighttpd. KVM on 8 connections was −2 to −6%; bare metal on 8 connections was +7% for memcached and −0.1 to +1.3% for the others. 1 connection and dnsmasq were within ±4% on every environment

### 1.6 Why memcached on 8 connections is slow (2026-11-04)

(Added 2026-11-06: the measurements of this section used builds whose lwIP sets no PSH at the end of a multi-vector write. The main reason bare metal's memcached was slow on 8 connections turned out to be that missing PSH, found later in §1.7: the client's GRO held each answer for 20 µs. With it fixed, it went from 51,376 to 97,697 req/s with batching matched. The analysis below records the earlier stage)

**Aim.** Find why, in the run of §1.5 before the conditions were matched (2026-11-04 8:33–9:16), only memcached on 8 connections was slower on both Unikraft environments than native (KVM 0.35×, bare metal 0.58×).

**Method.**
- No idle client outside the Pi was available at the time, so the KVM guest was connected to a private tap on the Pi (ukt0) and the client ran on the Pi's own cores 2 and 3 (`rpi-memcached-port/kvm-local.sh`, `kvm-local-pi.sh`). The client `memcached-load.py` repeats get of one key, as `memcached-client.sh` does. busybox udhcpd gave the guest its address. The image is the `memcached_qemu-virt.img` of §1.5
- QEMU's threads were placed in two ways. In one, the whole QEMU process is on core 1, as with `run-kvm.sh` in §1.5: the guest CPU (vCPU) thread, the vhost thread that carries the packets and the QEMU main thread share one core. In the other, only the vCPU thread is on core 1 and the other threads are moved to core 0. The CPU time of each thread was read from `/proc/<pid>/task/*/stat`
- For native, which core takes the Pi's Ethernet interrupts (`/proc/interrupts`, `/proc/irq/*/smp_affinity_list`, the RPS setting), and the records of the four native runs of the first run of §1.5 (before the conditions were matched) made with RESOURCE=1 (CPU time of the memcached process and of the whole Pi)

**Results** (`rpi-memcached-port/evidence/kvm-local-20261104-1322.txt`, mean of 2 runs. The client is the Pi itself, so the values are not compared with §1.5):

| Placement of QEMU's threads | 1 connection (req/s) | 8 connections (req/s) | CPU time during the 8-connection run (in cores) |
|---|---|---|---|
| All on core 1 (as `run-kvm.sh`) | 17,294 | 52,299 | on core 1, vCPU 0.51, vhost 0.37, main thread 0.12 (1.00 in all) |
| Only the vCPU on core 1 | 23,192 | 86,866 (1.66×) | on core 1, vCPU 0.99; on core 0, vhost 0.62, main thread 0.19 |

The vCPU's CPU time includes the time host KVM keeps polling while the guest is idle (up to 0.5 ms, `halt_poll_ns=500000`), so it is not the guest's work itself.

Natively, every Ethernet interrupt (eth0, RP1 interrupt 105, 967,371 so far) went to core 0. Cores 0–3 are allowed, but irqbalance is not running and RPS is off. In the four native runs of the first run of §1.5 (before the conditions were matched), the memcached process used 384–400 ticks (1 tick = 10 ms) during the measurement (1 and 8 connections, 10 s in all), and the whole Pi 590–652 ticks: 200–252 ticks (2.0–2.5 core-seconds) were used outside the process. Runs 2 and 3 were measured about a minute after a reboot and include about 0.5 s of post-boot activity (§5.5). Counted the same way, lighttpd had 55–114 ticks outside the process (`rpi-lighttpd-port/evidence/native-20261104-0808.txt`, `0836.txt`).

**Reading.**
- **Most of the memcached gap on 8 connections comes from the number of cores that do packet work, which differs between the three environments.** Native ran only the memcached process on core 1 (`taskset -c 1`); the Ethernet interrupts and the receive work after them (driver, IP, part of TCP) run on core 0. KVM ran the whole QEMU process with `taskset -c 1`, so the vhost thread and QEMU's main thread run on core 1 too. Bare metal runs the driver, lwIP and memcached all on one core. The "one core" of the first run of §1.5 (before the conditions were matched) was one core plus interrupt work on core 0 for native, and exactly one core for KVM and bare metal
- **Moving vhost and the main thread to core 0 made KVM 1.66× faster on 8 connections.** That much of KVM's 0.35× in the run before the conditions were matched comes from the thread placement
- **The gap is largest for memcached because a request is little work, so packet work is a large share.** Natively, memcached used 2 to 4 times as much CPU time outside the process as lighttpd
- Unikraft's poll creates an epoll file and registers every fd again on each call (`lib/posix-poll/poll.c`). That costs more with 8 connections, but lighttpd, which also uses only poll, was 1.84× native on 8 connections (1.89× in the matched run). How much the poll cost matters was not measured
- **Later, all three were measured again with the packet work kept on one core (§1.5, 2026-11-04 16:40–17:59).** With native's Ethernet interrupts moved to core 1, the server's core, native on 8 connections went from 82,332 to 47,857 req/s (−42%); bare metal (51,376 req/s) became 1.07× native and KVM (27,175 req/s) 0.57×. The other network apps of §1.4, such as nginx and Redis, were also measured again under the same conditions

**Further diagnosis: why bare metal's ratio is smaller than lighttpd's (2026-11-04 evening).**

*Aim.* Find why bare metal's ratio for memcached on 8 connections in the matched run (§1.5) is 1.07× native, smaller than lighttpd's (1.89×) and the small server's (2.31×).

*Method.*
- Built a version in which libevent uses epoll instead of poll, for all three environments (`APPRPIMEMCACHED_EPOLL` in `rpi-memcached-port`, `defconfigs/rpi-epoll` and `qemu-virt-epoll`, `EPOLL=1 bash build-native.sh`). Unikraft's poll creates an epoll file and registers every fd again on each call; with epoll, each fd is registered once. Native uses the same libevent with poll, so native got an epoll version too
- Measured the poll and epoll versions alternately on all three, 3 rounds (`rpi-memcached-port/epoll-compare.sh`), under the conditions of §1.5 (packet work on one core, 180 s after boot, bare metal with `force_turbo=1`)
- Counted how much of the time bare metal's CPU was idle (`APPRPIMEMCACHED_BUSY`, `defconfigs/rpi-busy` and `rpi-epoll-busy`, `busy-run.sh`). Every second the runner reads how long the scheduler's idle thread ran (`exec_time`, which ukschedcoop keeps on every switch) and counts the rest as busy. For the busiest second it also keeps each thread's time. Interrupt work counts in the thread it interrupts. Both versions, 2 runs each

*Results* (`rpi-memcached-port/evidence/epoll-compare-20261104-2008.txt`, `busy-20261104-2044.txt`; rates are means of 3 runs, req/s):

| Environment | 1 conn. poll | 1 conn. epoll | 8 conn. poll | 8 conn. epoll | Change on 8 |
|---|---|---|---|---|---|
| Native | 6,390 | 6,393 | 48,501 | 49,289 | +1.6% |
| KVM | 4,331 | 4,392 | 27,285 | 27,262 | 0% |
| Bare metal | 9,059 | 8,945 | 50,807 | 53,864 | +6.0% |

In bare metal's busiest second (during the 8 connections) the CPU was busy 42.3% and 41.2% of the time with poll (51,053 and 49,878 req/s on 8 connections) and 37.1% and 37.5% with epoll (54,224 and 54,606 req/s). In the first poll run, the thread that appears to be memcached's (named `init`) took 251 ms, the receive thread (`netdev0-rxq[0]`) 128 ms and lwIP 41 ms; with epoll, 188, 134 and 46 ms. That is about 8.3 µs of CPU per request with poll and 6.9 µs with epoll. Natively, the memcached process used 3.03 to 3.39 s of CPU over the roughly 10 s of measurement (1 and 8 connections together).

*Reading.*
- **Emulating poll with epoll costs bare metal about 6% on 8 connections**, the roughly 25% less time in memcached's thread. KVM does not change, and native's +1.6% is within its run-to-run spread (46,818 to 51,528). It is not the main reason for 1.07×
- **Bare metal's CPU is idle nearly 60% of the time even on 8 connections.** At 8.3 µs per request, the CPU alone would allow about 120,000 req/s. The native process does not use its core up either. With the same client, native with its interrupts on core 0 reached 81,107 to 84,034 req/s in the morning, so the client (python3 on pi5b) can do at least 80,000. The present ~50,000 is set neither by the server's CPU nor by the client's, but by how long one request's round trip takes. The 1.07× of §1.5 is a ratio of those round-trip times, not of how much the servers can handle
- **On bare metal, one request's round trip gets longer with more connections.** The time for one connection to complete one request was about 110 µs on 1 connection and about 157 µs on 8 on bare metal. lighttpd on bare metal goes from 102 to 87 µs (§1.5), and native memcached in the morning from 155 to 96 µs. Why bare metal waits about 50 µs more per request on 8 connections while its CPU is free is examined in "Further diagnosis" below (mostly inside the client)
- That native lost 42% on 8 connections when its interrupt work moved to the server's core (§1.5) cannot be explained by a lack of CPU either (the process used about 3 s in 10 s). Why is examined below too (receive-interrupt batching)

**Further diagnosis: where the round-trip wait arises (2026-11-04 night).**

*Aim.* Settle the two points left above: why one request's round trip on bare metal grows by about 50 µs on 8 connections, and why native loses 42% on 8 connections when its interrupt work is on the server's core although the CPU is not used up.

*Method.*
- Added counters of where a request's time goes to the bare-metal driver (`APPRPINET_RP1GEM_LAT` in `rpi-net-port/rp1gem.c`, `rpi-memcached-port/defconfigs/rpi-lat` and `rpi-epoll-lat`). Only TCP frames with a payload, that is requests and answers, are counted. The runner keeps the values for one second on 1 connection and one on 8 connections.
  - From the RX thread taking a request out of the ring to handing the answer to the GEM: the number of requests inside the server integrated over time, divided by the number of requests (Little's law)
  - From the RX interrupt to the RX thread taking the first frame out
  - How long frames handed to the GEM waited for a re-kick when the GEM had stopped
- Captured the packets on the client too (`CAPTURE=1` in `memcached-client.sh`): an AF_PACKET socket with kernel timestamps on pi5b. Per connection, split into request leaving the client → answer arriving (server and network) and answer → next request (inside the client). Capturing loads the client, so rates are lower than without it
- For native, varied two things.
  - Interrupt placement and idle (`native-idle.sh`), including keeping cores out of idle with SCHED_IDLE busy loops
  - Pi OS receive settings (`native-napi.sh`): `napi_defer_hard_irqs` and `gro_flush_timeout` (Pi OS: 1 and 20000 ns), and `rx-usecs`, how long the RP1 Ethernet batches receive interrupts (Pi OS: 49 µs). They were changed only for the runs and put back afterwards (a reboot also resets them)

*Results.*

Time inside the bare-metal driver (`evidence/busy-20261104-2211.txt`; 1 connection from the 2 runs in which a second with only 1 connection was caught, 8 connections from all 4):

| Stage | 1 connection | 8 connections |
|---|---|---|
| RX thread takes the request out → answer handed to the GEM | 3.1–3.6 µs | 6.7–7.7 µs |
| Interrupt → RX thread takes the frame out | 2.1 µs | 3.9–5.2 µs |
| Waiting for a re-kick of stalled TX (per request) | about 0 | 1.0–1.3 µs |

Captured on the client (`evidence/capture-20261104.txt`, means):

| Server | 1 conn.: server and network | 1 conn.: client | 8 conn.: server and network | 8 conn.: client |
|---|---|---|---|---|
| Bare metal | 100.5 µs (p99 101.8) | 9.0 µs | 109.4 µs | 50.6 µs |
| Native, interrupt on core 0 | 146.3 µs (p99 147.8) | 8.9 µs | 78.9 µs | 44.3 µs |
| Native, interrupt on the server's core | 146.6 µs (p99 150.7) | 9.2 µs | 129.9 µs | 33.6 µs |

Native on 8 connections (req/s, `evidence/native-idle-20261104-2229.txt` and `native-napi-20261104-2242.txt`, means of 2 runs):

| pi5 settings | Interrupt on the server's core | Interrupt on core 0 | 1 connection |
|---|---|---|---|
| Pi OS as is (rx-usecs 49, deferral on) | 47,853 | 82,077 | 6,300–6,532 |
| Same, cores kept out of idle by busy loops | 29,139 | 43,731 | 5,937–6,215 |
| napi_defer_hard_irqs 0, gro_flush_timeout 0 | 47,355 | 49,261 | 6,298–6,526 |
| rx-usecs 8 | 76,008 | 83,641 | 9,378–9,810 |
| rx-usecs 8, napi_defer_hard_irqs 0, gro_flush_timeout 0 | 72,583 | 87,441 | 9,795–9,824 |

*Reading.*
- **Most of the longer round trip of bare metal on 8 connections (about 47 µs) arises inside the client.** Time inside the client went from 9.0 µs on 1 connection to 50.6 µs on 8: the 8 python processes compete for the client's 4 cores. The server-and-network side grew by 9 µs, matching what the driver counted (about +8 µs). Bare metal's memcached rate on 8 connections is set by the python client; lighttpd and the others use wrk, written in C, so this growth is small for them
- **Most of a round trip on 1 connection is a fixed wait from interrupt batching.** On bare metal the server-and-network side was an almost constant 100 µs (p99 101.8 µs), of which about 6 µs is inside the server; the rest includes the client's Pi OS batching the answer's receive interrupt for up to 49 µs. Native has the same batching on the server side too and comes to about 146 µs
- **Most of native's −42% with the interrupt on the server's core comes from receive-interrupt batching (rx-usecs 49).** With rx-usecs 8, that placement went from 47,853 to 76,008 req/s, −9% from the interrupt on core 0 (83,641). On the client's capture, the server-and-network side grew from 79 to 130 µs with that placement. Keeping the cores out of idle made it slower, so waking from idle is not the cause. Turning the deferral (napi_defer_hard_irqs, gro_flush_timeout) off brought the core-0 placement from 82,077 down to 49,261 and did not change the same-core placement
- **That native is slower than bare metal on 1 connection also comes mainly from this setting.** With rx-usecs 8, native on 1 connection went from 6,300–6,532 to 9,378–9,824 req/s (about 1.5×), as fast as or faster than bare metal (8,790–9,277). The bare-metal driver does not batch receive interrupts. Native in the three-way comparisons of §1.4 and §1.5 was measured with Pi OS's rx-usecs 49, so this was not matched between the three. The seven servers measured again with it matched are in §1.7

### 1.7 Three-way comparison with interrupt batching matched (2026-11-05)

**Purpose.** In the three-way comparisons of §1.4 and §1.5, the Pi OS of native and of the KVM host batched receive and transmit interrupts for up to 49 µs, while the bare-metal driver did not batch (§1.6). This finds out how the ratios of the three change for the seven network apps when the batching is matched.

**Method.**
- Bare metal's batching was checked first. The RP1 Ethernet (Cadence GEM) batches according to its INTMOD register (0x05c; receive in bits 7:0, transmit in bits 23:16, in steps of 800 ns). The driver `rp1gem.c` does not write it. Bare metal boots with `pciex4_reset=0`, which does not reset the RP1, so Linux's value might have been left there. It was therefore read at start in the `APPRPINET_RP1GEM_LAT` build. Even after setting receive 20 µs and transmit 29 µs in Linux and rebooting, bare metal read 0 (no batching) (`rpi-memcached-port/evidence/baremetal-20261105-0556.txt`)
- On native and KVM, the Pi's batching was changed with `ethtool -C eth0 rx-usecs N tx-usecs N`. The Pi OS driver (`macb_main.c`) truncates the given µs to 800 ns steps for the register. Giving 49 gives 61 steps (48.8 µs), read back as 48 (49 right after a reboot)
- 0, which turns batching off completely, could not be used on Linux. On native HAProxy with 1 connection, 0 stalled about 200 ms (the wait for a TCP retransmission) every few requests, down to 38–198 req/s. Setting only transmit to 0 did not cause it; setting receive to 0 did. Giving 1 µs (one 800 ns step, read back as 0) did not stall: 1,546–1,646 req/s (`rpi-haproxy-port/evidence/native-coal-20261105-0544.txt`). Without batching, a received frame is sometimes left in the ring without an interrupt (confirmed in item 2 of "Later analysis" below). The bare-metal driver has a kicker thread that picks up this state. In the run of the seven with 0, the same stalls appeared in the reconnecting tests and in HAProxy on 1 connection (`rpi-baremetal-port/evidence/apps3way-coal-20261105-0500.txt`); that run is not used for the comparison
- Batching at 1 µs (800 ns) was therefore taken as "no batching" and measured alternately with Pi OS's 49 (`apps-3way.sh coal`, 2026-11-05 5:59–6:43, 3 rounds). Linux's NAPI settings (`napi_defer_hard_irqs`, `gro_flush_timeout`) stayed at the Pi OS values. The other conditions were those of §1.4 and §1.5 (packet work on one core, 180 s after boot, client pi5b)
- Bare metal uses the values of the §1.4 and §1.5 runs (2026-11-04), since this setting does not apply to it. As a gauge of day-to-day differences, native with batching 49 in this run agreed with native of 2026-11-04 within −3.8% to +5.8%, except Redis GET with the pipeline of 16 (−11.9%)

**Results** (mean of 3 rounds; ratios to native without batching. `rpi-baremetal-port/evidence/apps3way-coal-20261105-0559.txt`, bare metal from `apps3way-perf-20261104-1533.txt` and `apps3way-apps4-20261104-1640.txt`. Table made with `ENVS=native-coal49,native-coal1,kvm-coal49,kvm-coal1,baremetal python3 apps-3way-summary.py`):

| App and test | Native, batching 49 | Native, no batching | KVM, batching 49 | KVM, no batching | Bare metal |
|---|---|---|---|---|---|
| Small server, 1 connection (req/s) | 6,248 | 9,452 | 4,823 | 6,575 (0.70×) | 10,777 (1.14×) |
| 〃 8 connections | 47,118 | 90,021 (77,425–96,599) | 32,944 | 38,025 (0.42×) | 108,421 (1.20×) |
| 〃 reconnecting per request | 3,363 | 4,471 | 2,501 | 3,205 (0.72×) | 5,296 (1.18×) |
| nginx, 1 connection | 5,724 | 7,930 | 3,818 | 4,884 (0.62×) | 7,217 (0.91×) |
| 〃 8 connections | 44,291 | 57,919 | 21,961 | 20,845 (0.36×) | 36,553 (0.63×) |
| 〃 reconnecting per request | 3,405 | 4,333 | 2,295 | 2,875 (0.66×) | 4,755 (1.10×) |
| Redis GET, 1 connection | 6,198 | 9,311 | 4,730 | 6,355 (0.68×) | 10,640 (1.14×) |
| 〃 8 connections | 41,298 | 86,622 | 29,940 | 33,391 (0.39×) | 84,627 (0.98×) |
| 〃 8 connections, pipeline of 16 | 417,949 | 676,834 | 327,517 | 351,221 (0.52×) | 676,851 (1.00×) |
| memcached get, 1 connection | 6,389 | 10,027 | 4,393 | 5,703 (0.57×) | 9,102 (0.91×) |
| 〃 8 connections | 48,345 | 87,721 | 27,609 | 29,783 (0.34×) | 51,376 (0.59×) |
| lighttpd, 1 connection | 5,959 | 8,464 | 4,588 | 6,092 (0.72×) | 9,805 (1.16×) |
| 〃 8 connections | 46,898 | 80,540 | 31,258 | 30,074 (0.37×) | 92,044 (1.14×) |
| 〃 reconnecting per request | 3,396 | 4,335 | 2,352 | 3,061 (0.71×) | 4,976 (1.15×) |
| HAProxy, 1 connection | 1,307 | 1,591 | 1,090 | 1,087 (0.68×) | 1,938 (1.22×) |
| 〃 8 connections | 2,982 | 2,974 | 2,955 | 2,908 (0.98×) | 2,968 (1.00×) |
| dnsmasq, one at a time (queries/s) | 6,338 | 9,504 | 4,792 | 6,477 (0.68×) | 10,495 (1.10×) |

Bandwidth (the small server sending and receiving 256 MiB, nginx with 8 × 1 MiB) stayed near the 1 GbE limit on all three whatever the batching. The spread between rounds of the values measured here was mostly within 3% of the mean. Above 3% were the small server without batching on native on 8 connections (−14.0% to +7.3%) and reconnecting (+4.5%), HAProxy on 1 connection (+3.3%), and native with batching 49 for Redis SET with the pipeline (−12.3% to +21.1%) and lighttpd on 8 connections (−4.4% to +6.7%). Without batching the server process (QEMU for KVM) used more CPU time (native small server 4.94 → 9.29 s, memcached 2.36 → 4.59 s); the requests handled grew in about the same proportion.

**Reading.**
- **With batching matched, the gap between bare metal and native shrank a lot.** Bare metal's ratio on 1 connection went from 1.30–1.75× in §1.4 and §1.5 to 0.91–1.22×. On 8 connections it went from 2.31× to 1.20× for the small server, from 2.00× to 0.98× for Redis GET and from 1.89× to 1.14× for lighttpd. Most of bare metal's lead in §1.4 and §1.5 came from Pi OS's interrupt batching
- **With batching matched, bare metal is still 1.10–1.22× native on 1 connection and when reconnecting (except nginx and memcached on 1 connection).** The difference left in one-at-a-time round trips is most likely the missing kernel layer. nginx and memcached on 1 connection came to 0.91×, with native now faster
- **On 8 connections, bare metal became slower than native for some apps.** nginx at 0.63× shows the cost of opening a file per request (vfscore and ramfs) found in §1.4 (refuted on 2026-11-06: most of the 0.63× was the missing PSH; see "The seven-app three-way comparison redone with PSH" below). memcached came to 0.59×. The answers to the 8 connections reach the client in groups and the round trip grows. The morning explanation was the client's receive-interrupt batching, but lowering the client's batching at noon did not change the ratio: a per-frame record inside the driver in the afternoon showed that the server does not hold the answers; the time grows after handing them to the GEM, before the client's kernel has them ("Later analysis (afternoon of 2026-11-05)" below)
- **KVM's ratio went down with batching matched (0.34–0.42× on 8 connections, apart from HAProxy, which is set by the backend).** Without batching KVM became 27–36% faster on 1 connection but only −5% to +15% on 8. On KVM the guest, the vhost thread and the host's interrupts share one core (§1.6), so the extra interrupts cannot be turned into work. Only HAProxy on 1 connection did not change with batching (1,090 and 1,087). **Correction (2026-12-20):** this 1,087 is too low. The KVM guest without batching was started within a minute after the guest with batching 49 had stopped, and the old guest's connections were still on the client (§1.8). With more than 60 s between the guests, today's image gives 1,149 req/s with batching 49 (1,102–1,198, 6 runs) and 1,382 req/s without (1,313–1,455, 15 runs), about 20% more (`rpi-haproxy-port/evidence/place-ab-20261220-0914.txt`, `0905`). The table keeps the value of that day
- **Pi OS's default batching is a setting that puts native at a disadvantage.** Without it native became 1.22–1.57× faster on 1 connection and 1.31–2.10× on 8 (HAProxy on 8 connections, set by the backend, did not change). The values of §1.4 and §1.5 are right as a comparison of Linux with Pi OS defaults against Unikraft, but not as a comparison with Linux's receive path itself

**Later analysis (morning of 2026-11-05).**

*Purpose.* To explain the two points left above: why bare metal is 0.59× native for memcached on 8 connections once batching is matched, and why Linux stalls about 200 ms with batching at 0.

*Method.*
- memcached: native with batching at 1 µs and the bare-metal build that counts the time breakdown (`memcached_rpi-lat.img`) were measured twice each, capturing packets on the client (`CAPTURE=1` of `memcached-client.sh`, as in §1.6). The client now also counts the frames its NIC received and sent per request (`memcached-client.sh` prints a `frames` line). From the captures, how many answers reach the client together (kernel timestamps within 2 µs of each other, taken as one receive interrupt) and how many of the 8 connections are waiting for an answer when one arrives were counted (`rpi-memcached-port/capture-groups.py`)
- The stall at batching 0: three cases were checked: native memcached (connections kept open, `rpi-memcached-port/native-rx0.sh`, which also keeps the increases of the server's TCP counters (nstat) and the driver's counters (`ethtool -S`)), a small python server that answers one line per connection and closes (`rpi-baremetal-port/tools/rx0-close.sh`), and native HAProxy on 1 connection (its backend is python's http.server on the client). For HAProxy, packets of ports 8404 and 9000 were captured on both the Pi and the client, and the time the Pi got each frame TCP sent again was matched (`rpi-baremetal-port/tools/stranded-frames.py`). Linux's NAPI deferral (`napi_defer_hard_irqs`, `gro_flush_timeout`) was also turned off

*Results.*

memcached on 8 connections (`rpi-memcached-port/evidence/c8-groups-20261105.txt`):

| Item | Native (batching 1 µs) | Bare metal |
|---|---|---|
| 8 connections (req/s, runs without capture) | 76,902, 77,213 | 51,122, 50,291 |
| Frames per request (client's NIC, received / sent) | 1.00 / 1.00 | 1.00 / 1.00 |
| Round trip on 1 connection (request leaves the client to answer arrives, mean) | 91.8–93.1 µs | 101.0, 101.1 µs |
| Round trip on 8 connections (same, median) | 74.9–75.8 µs | 112.8, 116.6 µs |
| Answers reaching the client together on 8 connections (mean) | 2.29 | 7.27 (all 8 in 71% of cases) |
| Time in the server (counted by the bare-metal driver, per request) | — | 6.4, 7.7 µs (CPU busy 43%, 47%) |

The stall at batching 0 (`rpi-baremetal-port/evidence/rx0-stall-20261105.txt`):
- Native memcached did not stall at 0 (8 connections 72,384–75,756 req/s, no TCP retransmissions). Neither did the small reconnecting server (5,990 connections in 8 s, none over 20 ms)
- HAProxy on 1 connection stalled at 0 every time (124–835 req/s, p99 200–206 ms, 8 runs), also with NAPI deferral off (467 and 835 req/s)
- In the first 9 s captured with HAProxy, TCP sent 33 frames again about 200 ms later. 32 of them went from the client to the Pi, and for all 32 the Pi's capture shows the first frame and the retransmission at the same time (within 10 µs). The first frame had reached the Pi's NIC but stayed in the ring with no interrupt, and the retransmission's interrupt picked up both
- Every frame left behind was sent 27–50 µs (median 47 µs) after the client's previous frame: 24 times the backend's last segment with FIN, 47–50 µs after its body; 8 times wrk's next request, 27–30 µs after the backend's last ACK

*Reading.*
- **memcached's 0.59× on 8 connections comes from how the client waits, not from a slow server (this explanation was disproved at noon; see "Later analysis (noon of 2026-11-05)" below).** Bare metal answers a request in 6–8 µs and its CPU is idle more than half the time. So the answers to the 8 requests reach the client almost together, and the client's NIC holds them for up to 49 µs and hands them over in one interrupt. The client's 8 python processes wake at once and send their next requests while competing for 4 cores. The 8 connections thus move in step, and the client's waiting and its work do not overlap. With native, answers arrive 2–3 at a time, the connections stay spread out, and the waiting and the work overlap. Both send the same number of frames per request; no separate ACKs are sent. Clients such as lighttpd's are C's wrk, where one process handles several connections, so the effect is small there
- **The stall at batching 0 is the second of two frames arriving 30–50 µs apart being left in the ring without an interrupt.** When the second frame arrives while Linux is handling the first (receive interrupt masked, NAPI reading the ring), sometimes no interrupt is raised. The Pi OS driver looks at the ring again after re-enabling the interrupt (`macb_rx_poll`), but still misses it. With even one step of batching (800 ns), the GEM raises the interrupt afterwards and nothing is left. memcached and the small server send one frame each way per round trip and wait for the answer before sending, so two frames rarely arrive close together. HAProxy has the backend's body and FIN, and the backend's ACK and the next request, close together. The bare-metal driver (batching 0) also counts frames at the head of the ring while the interrupt is open (`rpi-net-port` README §4.4 items 11 and 14), and its kicker thread picks them up. In which order the GEM sets the interrupt flag (RCOMP) and writes the descriptor back over PCIe was not examined

**Later analysis (noon of 2026-11-05).**

*Purpose.* To check the two points left in the morning: whether memcached's 0.59× on 8 connections shrinks when the client's own receive-interrupt batching is lowered (it should, if the morning explanation is right), and whether one step (800 ns) in the receive field of INTMOD in the bare-metal driver makes the kicker thread's job of picking up frames left in the ring unnecessary.

*Means.*
- Client batching: rx-usecs of pi5b's eth0 set to 1 (one step, read back as 0; tx-usecs left at 49). Native (the Pi's eth0 batching also 1, ONECORE=1 SETTLE=180) and bare metal (`memcached_rpi.img`) measured in turn, 2 runs each, plus runs with the capture (native 2, bare metal 1) (`rpi-memcached-port/client-coal.sh`; the client goes back to 49 at the end). `capture-groups.py` now also takes, for answers that arrive together, how far apart their requests left the client and the time from the latest of those requests to the first answer
- INTMOD: added `CONFIG_APPRPINET_RP1GEM_INTMOD_RX` to `rp1gem.c`. The default 0 does not write INTMOD (as before). A nonzero value is written by `rp1gem_start` to INTMOD's receive field (bits 7:0), with 0 in the transmit field. The result table keeps INTMOD's value at the end of the run (`gem_intmod`). Builds with 0 and with one step were booted in turn on these three (client pi5b, tryboot.txt with `pciex4_reset=0 arm_freq_min=2400`):
  - the small server (`rpi-net-port`), builds whose kicker only counts and does not wake the RX thread (`defconfigs/rpi-rxcount`, `rpi-rxcount-intmod1`), the common client procedure, 3 runs each (`rpi-net-port/intmod-ab.sh`)
  - HAProxy, likewise count-only builds (`rpi-haproxy-port/defconfigs/rpi-rxcount`, `rpi-rxcount-intmod1`), 2 runs each (`rpi-haproxy-port/intmod-ab.sh`). This is the test that stalled every time on native with batching 0
  - memcached, the normal build (the kicker wakes; `defconfigs/rpi`, `rpi-intmod1`), 2 runs each (`rpi-memcached-port/intmod-ab.sh`)
  - the two builds compared were built the same day from the same sources

*Results.*

memcached with the client's batching at 1 (`rpi-memcached-port/evidence/c8-hold-20261105.txt`):

| Item | Native (batching 1 on Pi and client) | Bare metal (client batching 1) |
|---|---|---|
| 1 connection (req/s, runs without capture) | 21,478, 21,278 | 16,499, 16,194 |
| 8 connections (req/s, runs without capture) | 87,491, 77,276 | 50,819, 50,611 |
| 1-connection round trip (request leaves the client → answer arrives, mean) | 38.5 µs | 52.4 µs |
| answers reaching the client together on 8 connections (mean) | 2.33 | 6.29 (all 8 in 45% of the groups) |
| groups of 8: spread of the times the 8 requests left the client (median) | — | 112 µs |
| same: latest request → first answer / earliest request → first answer (median) | — | 56 µs / 171 µs |

INTMOD 0 vs one step (`rpi-net-port/evidence/intmod-ab-20261105-1211.txt`, `rpi-haproxy-port/evidence/intmod-ab-20261105-1239.txt`, `rpi-memcached-port/evidence/intmod-ab-20261105-1159.txt`):

| Test | INTMOD 0 | INTMOD one step |
|---|---|---|
| small server, reconnecting p99 (ms) | 0.101–0.106 | 0.102–0.107 |
| same, frames left in the ring past 2 ms (`kicker_rx_stale`) | 0, 0, 0 | 0, 0, 0 |
| same, checks with a frame at the head of the ring while the interrupt was open (`kicker_rx_lost`) | 458–476 | 601–631 |
| HAProxy 1-connection p99 (ms) | 0.638, 0.980 | 0.640, 0.830 |
| same, `kicker_rx_stale` / `kicker_rx_lost` | 0, 0 / 38, 41 | 0, 0 / 132, 136 |
| memcached 1 connection, 8 connections (req/s) | 9,265, 9,250 / 50,836, 50,724 | 8,796, 8,777 / 49,883, 50,236 |

*Reading.*
- **The morning explanation was wrong.** With the client's batching at one step, 1 connection got about 2× faster in both, but the 8-connection ratio stayed at 0.58–0.66× (the 8-connection row; 0.67× in the runs with capture). Bare metal's answers still reached the client 6.29 at a time on average with almost no batching in the client, so it is not the client's NIC that groups them
- **The bare-metal server does not send its answers until the last request of the round has arrived (disproved by the afternoon trace: the client's times are when its kernel took the frames, not when the server sent them; see "Later analysis (afternoon of 2026-11-05)" below).** In the groups of 8, the 8 requests left the client spread over about 112 µs. Still, the first answer arrived 56 µs after the latest request (about the 52 µs 1-connection round trip) and 171 µs after the earliest (last two rows of the table). The times counted inside the driver (the morning's `memcached_rpi-lat.img`) are 6.4 µs from the RX thread to handing the answer to the GEM and 4.2 µs from the RX interrupt to the RX thread. TX frames that needed a re-kick are 5.6% of the answers and waited 7 µs on average. So the lost ~100 µs lies either before the RX interrupt (while the frame is in the GEM or the ring) or in transmission after handing the answer to the GEM. Which one is not yet known. Finding out needs frame times kept on the Pi side (GEM timestamps, or a record inside the driver)
- **This wait is not the batching-0 miss seen on Linux.** With INTMOD at one step, memcached on 8 connections did not change (50.7–50.8k → 49.9–50.2k), and 1 connection fell 5% (about 6 µs longer per round trip)
- **Whether one INTMOD step can replace the kicker thread could not be decided.** In 14 boots over the three tests, no frame stayed in the ring past 2 ms even with INTMOD 0, and nothing stalled: the case to compare against did not occur. It did not occur in the 6 runs of 2026-10-29 either; it was seen only on 2026-10-25 (`rpi-net-port` README §4.6 item 1). With one step, `kicker_rx_lost` rose 1.3–3.6×, presumably because the kicker sees more frames during the 800 ns the interrupt is delayed (not checked). The kicker thread stays, and `CONFIG_APPRPINET_RP1GEM_INTMOD_RX` defaults to 0

**Later analysis (afternoon of 2026-11-05).**

*Purpose.* To settle the four points left at noon. (1) Where the ~100 µs by which bare metal's memcached round trip grows on 8 connections is spent: before the server receives, inside the server, or after it sends. (2) Whether the miss Linux shows with batching 0 also happens with the bare-metal driver (if not, one INTMOD step has no reason to replace the kicker thread). (3) Why bare metal is slower than native on 1 connection once the client's batching is lowered (round trip 52.4 µs against 38.5 µs). (4) Whether the descriptor written back over PCIe is visible to the CPU when the GEM raises the RX interrupt (RCOMP).

*Means.*
- Added a per-frame record to `rp1gem.c` (`CONFIG_APPRPINET_RP1GEM_TRACE`, default 0): RX interrupts, frames taken from the ring with the peer's port, frames handed to the GEM with the peer's port, RX interrupt re-enables, TX interrupts and TX re-kicks, 8 bytes each, up to 1.4 million. At the end it is copied to RAM at 0x1ff400000 and read from Linux after the return with `rpi-baremetal-port/pi-trace.py`. The same build checks at each RX interrupt whether the head descriptor is visible and waits up to 5 µs if not (`gem_rcomp_seen`, `_late`, `_none`), records at TX interrupts whether the last frame handed has been sent, and copies the GEM's configuration registers at the end (read only; no MAC address, no statistics)
- memcached ran 4 times with this build (`defconfigs/rpi-trace`, `rpi-memcached-port/trace-run.sh`; client batching 49 three times, 1 once), with the client capture. Native was captured on the Pi as well with AF_PACKET and written in the same layout (`native-trace.sh`). `trace-analyze.py` gives the times inside the server; `trace-align.py` matches the client's and the server's records and splits each round trip into four: up (client sends → server takes it from the ring), server (takes it → hands the answer to the GEM), down (handed → the client's kernel has it), client (has it → next request). The two clocks differ and drift, so up and down are compared as the excess over their minimum in each 50 ms window; the fixed part is the sum of the two minimums
- Miss test: the client sends UDP datagrams in pairs a set gap apart (`rpi-baremetal-port/tools/gap-pairs.py`; 3 ms between pairs, 1,000 pairs per gap), counting pairs whose second is taken more than 1 ms after the first. Native: the receiver's kernel times on the Pi (`tools/gap-pairs.sh`, batching 0 and 1). Bare metal: the take times in the count-only kicker builds with the trace (`rpi-net-port/defconfigs/rpi-rxcount-trace`, `rpi-rxcount-intmod1-trace`; `rpi-net-port/gap-pairs-bm.sh`)
- Read the same GEM registers under Linux (`rpi-baremetal-port/tools/gem-regs.py`, read only)

*Results.*

memcached round trip split (`rpi-memcached-port/evidence/trace-20261105.txt`, client batching 49, medians):

| Part | 1 conn: native | 1 conn: bare metal | 8 conn: native | 8 conn: bare metal |
|---|---|---|---|---|
| round trip seen by the client | 93.5 µs | 100.4–101.6 µs | 114.2 µs | 114.4–116.8 µs |
| up (excess over the minimum) | 0.5 | 0.5 | 17.6 | 4.1–6.9 |
| server (taken → handed to the GEM) | 7.6 | 3.6 | 45.9 | 5.9–6.6 |
| down (excess over the minimum) | 0.3 | 0.6–0.7 | 19.5 | 55.2–62.9 |
| sum of the up and down minimums (fixed part) | 85.1 | 95.7–96.7 | — | — |
| inside the client (client capture, mean) | 12.1 | 9.0–12.5 | 34.4 | 51.4–58.9 |

Inside the bare-metal server (8 connections, `trace-analyze.py`): 1.18–1.36 requests taken per RX interrupt on average, and 1.18–1.36 answers handed to the GEM within 5 µs of each other. From handing an answer over to the first TX interrupt at which everything handed is sent: median 8.8–9.4 µs, p90 20–24 µs (on 1 connection a near-constant 7.5 µs).

Descriptor at the RX interrupt: over the 4 bare-metal runs, 955,161 of 955,169 RX interrupts found the head descriptor already visible; 0 became visible later, and 8 did not within 5 µs.

Pair test (native `rpi-baremetal-port/evidence/gap-pairs-native-20261105-1343.txt`, bare metal `rpi-net-port/evidence/gap-pairs-bm-20261105-1356.txt`):

| Gap sent (measured on the client) | native batching 0 | native batching 1 | bare metal INTMOD 0 | bare metal INTMOD 1 |
|---|---|---|---|---|
| 5.4–15.7 µs | 0 / 1,000 pairs | 0 | 0 (5.9–15.6 µs) | 0 |
| 25.7 µs | 0 | 0 | 0 (25.6) | 0 |
| 35.7 µs | **162** | 0 | 0 (35.6) | 0 |
| 49.8–75.8 µs | 0 | 0 | 0 (45.6–55.6) | 0 |

(Pairs whose second came more than 1 ms late. Bare metal: 15 gaps, 15,000 pairs per build. The first bare-metal run is void: the sender stopped at the ICMP port unreachable from lwIP)

GEM registers (`rpi-baremetal-port/evidence/gem-regs-linux-20261105.txt`, `gem-regs-baremetal-20261105-1412.txt`): the AXI maximum pipeline (AMP, 0x054) is 0x00010808 under Linux (up to 8 reads and 8 writes outstanding) and 0x00000101 on bare metal (the reset value, one at a time). The other differences are DMACFG and NCFGR (changed on purpose), INTMOD (62 steps under Linux), NCR bit 20, 0x044, 0x048 and the hash.

*Reading.*
- **The bare-metal server does not hold answers.** It takes the requests almost one at a time and hands each answer to the GEM about 6 µs later, one at a time. What looked at noon like "8 answers together" was the grouping of the times at which the client's kernel took the frames
- **On 8 connections the time grows after the GEM, on the way down and inside the client.** The round trip the client sees is the same for native and bare metal (114 µs), but it splits differently: native waits inside the server (46 µs; it answers 2–3 at a time) and on the way up, bare metal on the way down (55–63 µs). The GEM finishes sending about 9 µs after handover (p90 20–24 µs), so most of the excess is between the client's NIC and its kernel. It stayed with the client's batching at 1 (58 µs). On top of that the client takes longer with bare metal (mean 51–59 µs against 34 µs). We think answers arriving one at a time make the client (8 python processes on 4 cores) receive and wake more often and slow it down. memcached's 0.59× on 8 connections is decided by how this client receives (in the evening a C client gave 0.70–0.84×, so this explains only part of it; see "evening" below)
- **The batching-0 miss of Linux does not happen with the bare-metal driver.** With the same client and test, native with batching 0 missed 16% at a 35.7 µs gap. Bare metal missed none at any gap from 5.9 to 55.6 µs, with INTMOD 0 or 1. That native's misses gather at one gap suggests the end of Linux's NAPI deferral (`gro_flush_timeout` 20 µs) meeting the re-enabling of the interrupt. The bare-metal frames left in the ring without an interrupt (`rpi-net-port` README §4.4 items 11 and 14, 2026-10-25) must have come from other conditions. There is no reason to set INTMOD to one step
- **The 1-connection difference is in the fixed path through the NIC, not inside the server.** Inside the server bare metal is faster (3.6 µs against 7.6 µs), yet the sum of the up and down minimums is 10.6–11.6 µs longer. The bare-metal driver does not write AMP, so the GEM's DMA has one read and one write outstanding at a time. This may also explain the 7.5 µs from handing over to the TX interrupt (tried below)
- **The RX interrupt does not come before the descriptor is visible.** In 955,000 interrupts none became visible later. The possibility raised before noon (the interrupt arrives while the descriptor is not yet visible) does not occur under this load

*AMP set to the Linux value (2026-11-05 14:41–15:04).* Added `CONFIG_APPRPINET_RP1GEM_AMP` to `rp1gem.c` (default at the time 0 = not written; a nonzero value is written to AMP by `rp1gem_start` before the GEM starts; `gem_amp` in the results; the default is 0x00010808 from 2026-11-06). memcached ran alternately with the normal build (`defconfigs/rpi`) and with AMP at 0x00010808 (`rpi-amp`), 3 times each, and once each with the trace builds (`rpi-trace`, `rpi-trace-amp`) (`rpi-memcached-port/evidence/amp-20261105.txt`).

| Item | AMP 0x00000101 (reset value, not written) | AMP 0x00010808 (Linux value) |
|---|---|---|
| 1 connection (req/s, 3 runs) | 8,865, 8,895, 8,877 | 9,448, 9,454, 9,025 |
| 8 connections (req/s, 3 runs) | 50,836, 50,803, 50,894 | 51,881, 51,617, 51,754 |
| TX re-kicks (`gem_tx_rekick`) | 38,116–39,282 | 72,109–74,839 |
| 1 connection: answer handed → TX interrupt with it sent | 7.5 µs | 5.6 µs |
| 1 connection: sum of up and down minimums (fixed part) | 95.6 µs | 93.7 µs |
| 1 connection: round trip seen by the client (median) | 100.6 µs | 98.2 µs |
| 8 connections: down (excess over the minimum, median) | 63.9 µs | 58.8 µs |

- **AMP explains about 2 of the 10.6–11.6 µs difference in the fixed part.** Sending finishes 1.9 µs sooner and the fixed part shrinks by 1.9 µs; 1 connection gets 1.5–6.6% faster. With AMP the fixed part is still about 8.6 µs longer than native's (93.7 against 85.1), which is not explained. Native's times are taken at other points in the kernel (receive at NAPI, send before the driver), so this comparison cannot tell whether the rest is software or the NIC
- **8 connections change by only 2%, and the reason for 0.59× (down after the GEM, and inside the client) remains.** TX re-kicks roughly double: with sending done sooner, the GEM more often stops before the next answer is handed over. No stall remained (every run went to the end)
- AMP takes the Linux value and nothing got worse. On 2026-11-06 it became the default of the seven apps and the three-way comparison was redone ("The three-way comparison redone with AMP as the default" below)

**Later analysis (evening of 2026-11-05).**

*Goal.* Check the two points left in the afternoon. (1) Is memcached's 0.59× on 8 connections caused by the python client? (2) Are the ~8.6 µs still unexplained in bare metal's longer fixed part on 1 connection in the server's software or on the NIC side?

*Method.*
- C client: added `CLOAD=1` to `memcached-client.sh`. The measured part (same request, 5 s, 1 and 8 connections) runs in a C program with one thread per connection (built with gcc on the client), which also measures each request's round trip in user space. The run scripts pass `CLOAD` to the client. Native and bare metal (`memcached_rpi.img`, AMP not written) were measured in turn twice each (`client-coal.sh`, client batching left at 49), and bare metal three more times with `force_turbo=1`
- Comparing at the same points: the afternoon comparison took native's times at NAPI and before the driver. Native now also records with ftrace the eth0 interrupt (`irq_handler_entry`) and the return of the driver's transmit (`net_dev_xmit`) (`FTRACE=1` in `native-trace.sh`; clock tai, equal to realtime here; ftrace prints microseconds; settings are put back at the end). `trace-align.py --at-irq` moves the server's receive point to the interrupt that carried the request and its send point to the driver's return (bare metal: handing to the GEM), and splits the round trip into "interrupt -> handed to the NIC" (absolute, server clock only) and the rest (client, wires, both NICs; absolute, round trip minus the server part). Both traces were taken with the C client
- Bare metal's boot settings: the afternoon's bare-metal runs added `arm_freq_min=2400` to tryboot.txt, which leaves core at 500 MHz from the start (§4.10 item 12). The §1.7 comparison used `force_turbo=1` (core 910 MHz), so bare metal was measured again with `force_turbo=1`
- PCIe link power management: added the Link Control and L1 PM Substates Control of the RC and RP1 to the end-of-run report of `rp1gem.c` (read only; `pcie_rc_lnkctl`, `pcie_rp1_lnkctl`, `_l1ss`). Under Linux they were read with setpci

*Results* (`rpi-memcached-port/evidence/cclient-20261105.txt`):

| Item | Native (2 runs) | Bare metal `arm_freq_min=2400` (2) | Bare metal `force_turbo=1` (3) |
|---|---|---|---|
| 1 connection (req/s) | 10,412, 10,444 | 9,541, 9,545 | 9,566–9,572 |
| 8 connections (req/s) | 93,873, 77,981 | 65,693, 65,742 | 65,772–67,951 |
| 1-connection round trip (C client, user space, median) | 95.6–95.9 µs | 104.6–104.7 µs | 104.3–104.4 µs |
| 8-connection round trip (same) | 91.0–94.2 µs | 121.3–121.4 µs | 117.4–121.3 µs |

The 1-connection round trip split at the same points (`trace-align.py --at-irq`, medians):

| Part | Native (with ftrace) | Bare metal (`force_turbo=1`) | Bare metal (`arm_freq_min=2400`) |
|---|---|---|---|
| Round trip seen by the client's kernel | 93.2 µs | 99.9 µs | 100.4 µs |
| Server: interrupt -> handed to the NIC | 16.0 | 4.7 | 4.9 |
| Outside the server (round trip − server) | 77.0 | 95.3 | 95.4 |
| Minimum up + minimum down (fixed part) | 75.4 | 94.2 | 94.4 |

PCIe Link Control: under Linux both the RC and RP1 have 0x0042 (ASPM L1 on, Common Clock Configuration on); on bare metal both have 0x0000 (ASPM off, Common Clock Configuration off). Both links run at 5 GT/s x4, and the L1 substates are off in both.

*Reading.*
- **The python client explains part of the 0.59×, not all of it.** With the C client, bare metal on 8 connections rises from 51,376 to about 66,000 req/s and the ratio becomes 0.70–0.84×. Native barely changes (77,981–93,873 against 87,721). The afternoon's "the 0.59× is decided by how the python client receives" overstated it: bare metal is still slower on 8 connections with a C client
- **The 8-connection rate is set by the round trip.** Both clients keep one request in flight per connection, so the 8-connection rate is close to 8 ÷ round trip (bare metal 8 ÷ 121.3 µs = 66,000; measured 65,693). Bare metal's server answers a request in about 5 µs and has CPU to spare. The 8-connection gap and the 1-connection gap come from the same longer path outside the server
- **The 1-connection gap is outside the server, not in its software.** At the same points, interrupt -> handed to the NIC is 11 µs shorter on bare metal (4.7 against 16.0 µs; native includes ftrace, which lengthened a round trip by about 3 µs). Outside the server, bare metal is 18 µs longer (95.3 against 77.0 µs). The client is the same and its times are taken at the same point (its kernel), so these 18 µs are on the Pi's side: from the wire to the interrupt (receive) or from handing to the NIC to the wire (send) (refuted the same night with time stamps: the 18 µs are on the client's receive side; see "Round trip split with the GEM's time stamps and the client's NIC stamps" below). The afternoon's "8.6 µs" counted native's ~8 µs from the interrupt to NAPI as outside the server, because native's times were taken at NAPI
- **The core clock does not matter.** With `force_turbo=1` neither 1 nor 8 connections changed much (9,541 -> 9,570, 65,700 -> 66,000)
- **PCIe ASPM is not the cause.** Bare metal does not use ASPM, so it never waits to leave L1. What differs is Common Clock Configuration (both ends use the same reference clock): on under Linux, off on bare metal. It takes effect on link retraining and can affect PHY latency. Whether it explains 18 µs is unknown; the follow-up below shows it does not help. The other differences from Linux are AMP (about 2 µs, checked in the afternoon) and DMACFG and NCFGR

*Common Clock Configuration turned on (2026-11-05 18:19).* Added `CONFIG_APPRPINET_RP1GEM_COMMCLK` to `rp1gem.c` (default n). Before the interrupts are set up, it sets bit 6 of the Link Control of RP1 and the RC and retrains the link from the RC (bit 5). It then waits, at most 100 ms, until Link Training ends, the RC's link is up and RP1's config space reads again. memcached ran once with this build (`defconfigs/rpi-commclk`, `force_turbo=1`). Retraining took 3.9 µs, and Link Control read 0x0040 on both the RC and RP1. Link Bandwidth Management Status in Link Status was set, which confirms the retraining took place. The link stayed at 5 GT/s x4. 1 connection gave 9,574 req/s (median round trip 104.3 µs) and 8 connections 65,753 req/s, the same as without it (9,566–9,572 req/s, 104.3–104.4 µs, 65,772–67,951 req/s). Common Clock Configuration is not the cause of the 18 µs (`rpi-memcached-port/evidence/cclient-20261105.txt`)

*GEM registers compared with Linux, and the DMA settings set as Linux leaves them (2026-11-05 20:58–21:04).* Compared copies of the GEM registers (0x000–0x2ac) under Linux and on bare metal. Apart from the ring addresses, the interrupts in use and the hash filter, the differences are only NCR bit 20 (PTP unicast), NCFGR bit 3 (jumbo frames), DMACFG (extended descriptors, TXCOEN so that the GEM makes TX checksums, RX buffer 1536 vs 2048 bytes), AMP and INTMOD (the Pi's rx/tx-usecs 49). A build with DMACFG and AMP as under Linux (`defconfigs/rpi-linuxdma`: AMP 0x00010808, TXCSUM, EXTBD), run once with `force_turbo=1` and the C client, gave 9,743 req/s on 1 connection (median round trip 102.5 µs) and 67,978 req/s on 8. The AMP-only build (`rpi-amp`) under the same conditions gave 9,730 req/s (102.6 µs) and 70,130 req/s. The 1.8 µs gained over the build without them (104.3–104.4 µs) is AMP's; TXCOEN and extended descriptors do nothing. DMACFG and NCFGR are not the cause of the 18 µs. What is left is the interrupt path (RP1 MSI-X → MIP → GIC) and the time from handing to the GEM to the wire

*Round trip split with the GEM's time stamps and the client's NIC stamps (2026-11-05 21:21–22:23).* Purpose: find where the 18 µs outside the server are. Means: on bare metal, `CONFIG_APPRPINET_RP1GEM_HWTS` in `rp1gem.c` (default n) uses the GEM's time stamp unit (TSU, TI=0x14 at 50 MHz, as under Linux) and puts into the trace the time the MAC saw each received frame and sent each transmitted frame, read from the extended descriptors; the kicker thread reads (CPU, TSU) pairs every 50 ms (`defconfigs/rpi-trace-hwts`, read with `hwts-align.py`). On the client, `HWTS=1` of the C client takes, per request, the client NIC's stamps (request on the wire, answer off the wire) and the kernel's software stamps, and maps the NIC clock to the kernel's with /dev/ptp0. Native ran with the Pi's rx/tx-usecs at 1 (`client-coal.sh`, as in the earlier comparisons). The first trace stopped after 1,269 frames: the driver gave RX descriptors back with the GEM's stamp-valid bit (word 0 bit 2) still set, and on the ring's second lap the GEM wrote frames 4 bytes off. This was fixed before measuring.

Results (1 connection, medians):
- Inside the bare-metal Pi: wire to interrupt 2.9 µs, interrupt to the driver taking the frame 1.1 µs, handed to the GEM to the wire 3.1 µs, request at the MAC to answer at the MAC 10.6 µs. The Pi's share of the part outside the server is only about 6 µs
- The round trip on the wire seen at the client's NIC: bare metal 16.0 µs, native 30.2 µs. On the wire bare metal is 14 µs faster
- Inside the client, write to the driver (2.1 µs), the client NIC's send (4.4 µs) and kernel to read returning (3.7 µs) are the same for both. What differs is from the answer leaving the wire at the client to the client's kernel having it: with the client's batching at 48, bare metal 77.8 µs against native 57.1 µs; with batching at 0, 30.0 against 9.5 µs. On 8 connections, 65.4 against 20.8 µs (batching 48) and 74.2 against 20.0 µs (batching 0)

So the 18 µs placed "on the Pi's side" above are not on the Pi's side. The client's RP1 GEM to kernel takes about 20 µs longer, only for bare metal's answers. The reasoning above assumed the client's share was the same for both because its times were taken in its kernel; that assumption did not hold. The 8-connection gap (0.70–0.84×) arises in the same stretch. Which property of bare metal's answers (how soon they come, or what the frames contain) delays the client's receive is not known yet (`rpi-memcached-port/evidence/hwts-20261105.txt`)

*The cause: lwIP sent the answers without PSH (2026-11-06 04:49–05:35).* Purpose: find why the client receives only bare metal's answers late. Means: ftrace on the client (the eth0 interrupt's entry and exit, NAPI polls, frames entering the stack, sends) matched with the C client's per-request times, including the client NIC's stamps moved to the kernel's clock (`CFTRACE=1` of `memcached-client.sh`, `client-irq.py`). The client kept its Pi OS settings (rx/tx-usecs 48, `napi_defer_hard_irqs` 1, `gro_flush_timeout` 20000 ns).

- Answer off the wire to the interrupt plus interrupt to the answer entering the stack: 53.4 µs for bare metal and 53.4 µs for native, the same (the client's TX-completion interrupt is batched for 48 µs and the receive is handled in it)
- The difference is from the answer entering the stack to its RX stamp: bare metal 25.2 µs (3 NAPI polls), native 4.2 µs (1). Bare metal's answer is held in GRO until the 20 µs `gro_flush_timeout` timer
- With the client's `napi_defer_hard_irqs` and `gro_flush_timeout` at 0 (`CLI_NAPI="0 0"` of `client-coal.sh`), the client's receive became 57.0 µs for both, and bare metal reached 11,416 req/s on 1 connection and 82,067 on 8, 1.15× and 1.12× native (9,919, 73,602)
- Counting the answers' TCP flags at the client: all 363,828 of bare metal's get answers had no PSH; "STORED", returned in one write, had it. Linux GRO passes a segment with PSH at once and holds one without it

Why PSH is missing is in lwIP. `lwip_netconn_do_writemore()` initializes `apiflags` once and adds `TCP_WRITE_FLAG_MORE` for every vector but the last without clearing it, so the `tcp_write()` of the last vector still has MORE and sets no PSH. memcached answers a get with a `sendmsg` of 3 vectors (the VALUE line, the data, END), so every answer hits this. A patch restarts `apiflags` for each vector (`rpi-baremetal-port/patches-lwip/0005-writev-psh.patch`, `CONFIG_LWIP_WRITEV_PSH`). From 2026-11-06 it is the default for every build that uses lwIP (bare metal and KVM). Earlier records come from builds without PSH; to reproduce them, add `CONFIG_LWIP_WRITEV_PSH=n`. With it (`defconfigs/rpi-amp-psh`) all 316,337 answers carried PSH, and with the client at its Pi OS settings, alternating twice with native: 1 connection 11,810 and 12,001 against 10,303 and 10,286 req/s (1.15–1.17×; median round trip 82–83 against 96 µs), 8 connections 112,351 and 119,668 against 77,266 and 77,342 req/s (1.45–1.55×). The remaining gaps of §1.7 (about 0.9× on 1 connection, 0.59–0.84× on 8) are explained by the missing PSH. Other apps that write several vectors (nginx's `writev`, for example) may carry the same effect in their results (checked below) (`rpi-memcached-port/evidence/psh-20261106.txt`)

*The seven-app three-way comparison redone with PSH (2026-11-06 07:24–09:42).* Purpose: find how much of the other apps' ratios came from the missing PSH. Means: the 14 bare-metal and KVM images (7 apps × 2) were rebuilt on 2026-11-06 with `CONFIG_LWIP_WRITEV_PSH=y` (the default), and native (Pi batching 1), KVM (batching 1) and bare metal were measured in that order, 3 rounds (`apps-3way.sh psh`). The bare-metal builds are each app's `defconfigs/rpi`, without AMP. Other conditions are those of the comparison above; bare metal with `force_turbo=1`, the client at its Pi OS settings.

Results (mean of 3 rounds; in brackets the ratio to this run's native; the three right columns are the ratios of the 2026-11-05 table above and the change of bare metal's own value. `rpi-baremetal-port/evidence/apps3way-psh-20261106-0724.txt`; table made with `ENVS=native-coal1,kvm-coal1,baremetal python3 apps-3way-summary.py`):

| App, measurement | native | KVM | bare metal | KVM ratio 11-05 → 11-06 | bare-metal ratio 11-05 → 11-06 | bare metal's value |
|---|---|---|---|---|---|---|
| small server, 1 connection (req/s) | 9,581 | 6,620 (0.69×) | 10,676 (1.11×) | 0.70× → 0.69× | 1.14× → 1.11× | −1% |
| ″ 8 connections | 77,497 | 36,151 (0.47×) | 106,304 (1.37×) | 0.42× → 0.47× | 1.20× → 1.37× | −2% |
| ″ reconnect per request | 4,547 | 3,197 (0.70×) | 5,228 (1.15×) | 0.72× → 0.70× | 1.18× → 1.15× | −1% |
| nginx, 1 connection | 7,963 | 5,433 (0.68×) | 8,898 (1.12×) | 0.62× → 0.68× | 0.91× → 1.12× | +23% |
| ″ 8 connections | 46,151 | 21,105 (0.46×) | 55,210 (1.20×) | 0.36× → 0.46× | 0.63× → 1.20× | +51% |
| ″ reconnect per request | 4,369 | 2,911 (0.67×) | 4,707 (1.08×) | 0.66× → 0.67× | 1.10× → 1.08× | −1% |
| Redis GET, 1 connection | 9,407 | 6,338 (0.67×) | 10,624 (1.13×) | 0.68× → 0.67× | 1.14× → 1.13× | −0% |
| ″ 8 connections | 76,247 | 31,286 (0.41×) | 92,600 (1.21×) | 0.39× → 0.41× | 0.98× → 1.21× | +9% |
| ″ 8 connections, pipeline of 16 | 641,727 | 328,409 (0.51×) | 672,879 (1.05×) | 0.52× → 0.51× | 1.00× → 1.05× | −1% |
| memcached get, 1 connection | 9,786 | 6,526 (0.67×) | 11,384 (1.16×) | 0.57× → 0.67× | 0.91× → 1.16× | +25% |
| ″ 8 connections | 75,081 | 34,359 (0.46×) | 97,697 (1.30×) | 0.34× → 0.46× | 0.59× → 1.30× | +90% |
| lighttpd, 1 connection | 8,475 | 6,088 (0.72×) | 9,761 (1.15×) | 0.72× → 0.72× | 1.16× → 1.15× | −0% |
| ″ 8 connections | 59,957 | 30,314 (0.51×) | 90,229 (1.50×) | 0.37× → 0.51× | 1.14× → 1.50× | −2% |
| ″ reconnect per request | 4,628 | 3,123 (0.67×) | 4,911 (1.06×) | 0.71× → 0.67× | 1.15× → 1.06× | −1% |
| HAProxy, 1 connection | 1,566 | 1,229 (0.78×) | 1,896 (1.21×) | 0.68× → 0.78× | 1.22× → 1.21× | −2% |
| ″ 8 connections | 2,827 | 2,766 (0.98×) | 2,859 (1.01×) | 0.98× → 0.98× | 1.00× → 1.01× | −4% |
| dnsmasq, one at a time (queries/s) | 9,356 | 6,527 (0.70×) | 10,747 (1.15×) | 0.68× → 0.70× | 1.10× → 1.15× | +2% |

Bandwidth (the small server's source and sink, nginx's 1 MiB × 8) stayed near the 1 GbE limit for all three. The spread across rounds was mostly within 3% of the mean. Above 3%: bare metal on 8 connections (small server −2.6% to +2.8%, Redis GET −8.1% to +4.9%, memcached −4.9% to +4.4%) and dnsmasq (−5.8% to +3.6%), HAProxy on 1 connection (all three; bare metal −10.6% to +7.6%), and native lighttpd on 8 connections (−4.2% to +2.2%).

*Reading.*
- **With PSH, no measurement has bare metal slower than native.** 1 connection and reconnecting are 1.06–1.21×, 8 connections 1.01–1.50× (HAProxy on 8 connections is set by the backend and equal for all three). These are ratios to native right after the Pi's boot; the ratios to native after a bulk transmit from the Pi are in "The three-way comparison redone with AMP as the default" below. The cases below 1× in the table above — nginx on 1 (0.91×) and 8 connections (0.63×), memcached on 1 (0.91×) and 8 (0.59×), Redis on 8 (0.98×) — became 1.12, 1.20, 1.16, 1.30 and 1.21×
- **The missing PSH affected the apps that answer with several vectors.** Bare metal's own values rose 23% for nginx on 1 connection and 51% on 8, 25% and 90% for memcached, and 9% for Redis on 8. nginx and Redis were checked by running builds with and without PSH alternately on the same day (`rpi-baremetal-port/evidence/psh-ab-20261106.txt`, neither writing AMP). nginx writes the header and the page in one `writev`; without PSH, all 390,924 of its 552-byte answer frames lacked PSH. With PSH it ran 8,823 and 8,854 req/s against 7,081–7,370 on 1 connection (+21%) and 54,678 and 55,269 against 35,805–36,170 on 8 (+53%); reconnecting and bandwidth did not change. Redis writes each reply in one buffer, so even without the fix all 315,105 reply frames carried PSH and the fix does not touch it. Bare-metal Redis GET on 8 connections falls on two values, about 85,000 or 93,000–100,000 req/s, with or without PSH; the 9% is that spread. The small server, lighttpd, HAProxy, dnsmasq and the reconnect forms stayed within ±4%. §1.4 explained nginx's slow 8 connections by opening a file per request; most of that gap was the missing PSH
- **KVM sped up for the same apps.** KVM's memcached rose 14% on 1 connection and 15% on 8, nginx 11% on 1. The KVM guest uses the same lwIP. KVM is still 0.41–0.78× native (apart from HAProxy on 8 connections), so the order does not change
- **Part of the rise of the 8-connection ratios comes from a lower native this time.** This run's native on 8 connections was 12–26% below 2026-11-05 (small server 90,021 → 77,497, nginx 57,919 → 46,151, Redis 86,622 → 76,247, memcached 87,721 → 75,081, lighttpd 80,540 → 59,957). Native on 1 connection agrees within −2.4% to +1.4%. Native is not touched by this change. The reason is the Pi's transmit state: on 2026-11-05 native ran after bulk transmits from the Pi, on 2026-11-06 right after a boot (next paragraph). Read PSH's effect from the change of bare metal's own values (the rightmost column)

*Why native on 8 connections differed between days (2026-11-06 12:04–12:54).* The aim is to find why native on 8 connections in the table above was 12–26% below 2026-11-05. As the means, we compared the order of the runs in the two records, and measured lighttpd and memcached on native while changing one thing at a time: rebooting the Pi, sending bulk data from the Pi, changing batching, idling, and moving the bounds of BQL (Linux's automatic limit on how many bytes may wait in the transmit queue) (`rpi-baremetal-port/evidence/native-txstate-20261106.txt`).

- The 2026-11-05 comparison (`apps-3way.sh coal`) never rebooted the Pi between native runs and measured after the Pi had sent bulk data (nginx's 1 MiB × 8, the small server's source). In the 2026-11-06 comparison (`apps-3way.sh psh`) every native run came right after a bare-metal run, with the Pi just rebooted
- Right after a boot, native is low and varies on 8 connections (lighttpd 58,000–71,000 req/s). After a bulk transmit from the Pi (nginx's 1 MiB × 8, 64 or 256 MiB over ssh, to the client or to the Mac) it moves to the high values (lighttpd about 80,000, memcached 88,202, nginx about 58,000) and stays there until the next boot. Idling, changing batching and flushing the TCP metrics did not change it
- The BQL limit of eth0 tx-0 is 1,812 or 3,088 bytes right after a boot and about 131,000 bytes after a bulk transmit. Raising BQL's floor to 131,480 without a bulk transmit also moved to the high values. Capping the limit at 1,812 in the high state did not bring the low values back, though, so BQL alone does not explain it; what else changes was not found
- 1 connection is the same in both states within 2%. Reconnecting is about 5% slower after the bulk transmit (lighttpd 4,580–4,701 → 4,346–4,437)

So the 2026-11-05 natives were measured after bulk transmits (apart from the small server's first round), and the natives in the 2026-11-06 table above right after a boot. Bare metal's 8-connection ratios in that table (1.20–1.50×) are against native right after a boot and come out large.

*The three-way comparison redone with AMP as the default (2026-11-06 13:43–16:10).* The aim is twofold: how much the seven apps on bare metal change with the GEM's AMP at the Linux value, and the three-way ratios with native measured in both states. As the means, the default of `CONFIG_APPRPINET_RP1GEM_AMP` became 0x00010808 (the seven `Config.uk` files and `rp1gem.c`) and the seven bare-metal images were rebuilt (PSH stays on by default; the KVM images are those of the comparison above). For each app we measured native right after a boot (batching 1), native after sending 64 MiB from the Pi over ssh, KVM, and bare metal, in that order, 3 times each (`apps-3way.sh amp`). The other conditions are those of the comparison above. The BQL limit before the runs was 3,064–9,598 bytes for native right after a boot and 110,180–131,480 bytes after the transmit.

Results (mean of 3; KVM's parentheses are the ratio to native after the transmit, bare metal's to native after the transmit / right after a boot; the rightmost column is the change of bare metal's value against the PSH comparison above (no AMP). `rpi-baremetal-port/evidence/apps3way-amp-20261106-1343.txt`; table made with `ENVS=native-cold,native-warm,kvm-warm,baremetal python3 apps-3way-summary.py`):

| App, measurement | Native (after boot) | Native (after transmit) | KVM | Bare metal | Bare metal's change (AMP) |
|---|---|---|---|---|---|
| Small server, 1 connection (req/s) | 9,535 | 9,716 | 6,679 (0.69×) | 10,915 (1.12× / 1.14×) | +2% |
| ″ 8 connections | 77,533 | 96,619 | 38,247 (0.40×) | 113,090 (1.17× / 1.46×) | +6% |
| ″ reconnect per request | 4,583 | 4,412 | 3,208 (0.73×) | 5,486 (1.24× / 1.20×) | +5% |
| nginx, 1 connection | 8,031 | 8,028 | 5,569 (0.69×) | 9,217 (1.15× / 1.15×) | +4% |
| ″ 8 connections | 47,230 | 58,596 | 21,467 (0.37×) | 59,721 (1.02× / 1.26×) | +8% |
| ″ reconnect per request | 4,698 | 4,385 | 2,911 (0.66×) | 4,997 (1.14× / 1.06×) | +6% |
| Redis GET, 1 connection | 9,445 | 9,419 | 6,381 (0.68×) | 11,062 (1.17× / 1.17×) | +4% |
| ″ 8 connections | 76,433 | 87,877 | 33,652 (0.38×) | 85,351 (0.97× / 1.12×) | −8% |
| ″ 8 connections, pipeline of 16 | 641,033 | 683,373 | 353,264 (0.52×) | 696,874 (1.02× / 1.09×) | +4% |
| memcached get, 1 connection | 9,982 | 9,990 | 6,763 (0.68×) | 11,634 (1.16× / 1.17×) | +2% |
| ″ 8 connections | 77,065 | 87,800 | 35,932 (0.41×) | 104,236 (1.19× / 1.35×) | +7% |
| lighttpd, 1 connection | 8,556 | 8,554 | 6,143 (0.72×) | 10,131 (1.18× / 1.18×) | +4% |
| ″ 8 connections | 59,291 | 80,930 | 30,545 (0.38×) | 101,074 (1.25× / 1.70×) | +12% |
| ″ reconnect per request | 4,632 | 4,363 | 3,151 (0.72×) | 5,210 (1.19× / 1.12×) | +6% |
| HAProxy, 1 connection | 1,627 | 1,665 | 1,305 (0.78×) | 2,040 (1.23× / 1.25×) | +8% |
| ″ 8 connections | 2,981 | 2,996 | 2,954 (0.99×) | 2,965 (0.99× / 0.99×) | +4% |
| dnsmasq, one at a time (queries/s) | 8,353 | 9,575 | 6,604 (0.69×) | 10,973 (1.15× / 1.31×) | +2% |

Bandwidth stayed near the 1 GbE limit for all three. Native right after a boot agrees with the native of the PSH comparison above within 3% on 8 connections apart from HAProxy (2,981 against 2,827, +5.4%) (lighttpd 59,291 against 59,957, memcached 77,065 against 75,081, and so on), so the day-to-day difference is small. Bare metal's round-to-round spread was within ±3% of the mean apart from dnsmasq (−2.8% to +3.5%), Redis on 8 connections included. Larger spreads were native right after a boot for dnsmasq (6,151–9,459) and lighttpd on 8 connections (57,920–61,598), and native after the transmit for Redis PING on 8 connections (84,746–88,731).

*Reading.*
- **With AMP at the Linux value, bare metal got 2–8% faster on 1 connection and 6–12% on 8 (HAProxy and Redis's pipeline +4%).** Reconnecting rose 5–6% too. This agrees with the memcached 1-connection test of 2026-11-05 (1.5–6.6%). Only Redis on 8 connections went down (−8%); all three rounds fell on the lower of the two values noted above (84,818–85,911). That came from the client ("Why Redis on 8 connections falls on two values" below). PING (93,569) and the pipeline (+4%) in the same runs did not go down
- **Against native after the transmit, bare metal is 1.12–1.24× on 1 connection and reconnecting, and 0.97–1.25× on 8 connections.** On 8 connections the gap is small for nginx (1.02×), Redis (0.97×, pipeline 1.02×; 1.15× with the client off its core 0, "Why Redis on 8 connections falls on two values" below) and HAProxy (set by the backend), and large for lighttpd (1.25×), memcached (1.19×) and the small server (1.17×). Against native right after a boot the 8-connection ratios widen to 1.12–1.70× (pipeline and HAProxy aside). For three-way comparisons we use native after the transmit: the state right after a boot lasts only until the Pi sends bulk data, and the natives of the 2026-11-05 comparison (table above) were also mostly measured after a transmit. This run did not pin the client. Measured again with the client pinned, only bare metal's Redis on 8 connections changed ("The three-way comparison redone with the client on cores 1–3" below)
- **KVM is 0.37–0.78× native after the transmit (HAProxy on 8 connections aside), so the order does not change.** KVM ran after native, so the host was in the after-transmit state
- **In the after-transmit state native also uses less CPU time per request.** For the same amount of measurement, process CPU time went 10.33 → 8.67 s for the small server, 6.06 → 5.05 s for Redis and 5.51 → 4.61 s for memcached

*What separates native's two states (2026-11-06 16:32–16:45).* The aim is to find the difference between native's two states that BQL alone did not explain above. As the means, we measured lighttpd on 8 connections for 8 s at a time and, before and after each run, copied the Pi's interrupt, softirq, softnet, SNMP, `ethtool -S`, BQL, slab and vmstat counts and the GEM registers, then compared the differences per request. After rebooting the Pi we changed the state in this order: 256 MiB over loopback inside the Pi, 256 MiB from the Mac into the Pi (receive), 64 MiB from the Pi (transmit). We then changed the Pi's eth0 NAPI settings at run time (`napi_defer_hard_irqs` and `gro_flush_timeout`; on Pi OS macb's defaults, 1 and 20,000 ns) (`rpi-baremetal-port/evidence/native-irqmode-20261106.txt`, `tools/native-irqmode.sh`).

| State, setting | 8 connections (req/s) | eth0 interrupts / request | Core 1 timer interrupts / request |
|---|---|---|---|
| Right after boot | 58,078, 58,081 | 1.03 | 0.53 |
| After 256 MiB over loopback | 58,053 | 1.03 | 0.53 |
| After receiving 256 MiB | 57,988 | 1.03 | 0.53 |
| After sending 64 MiB from the Pi | 80,336, 80,581 | 0.004 | 0.89 |
| Right after boot (another boot), defaults | 62,025 | 1.02 | 0.52 |
| ″ `gro_flush_timeout` 50,000 ns | 63,287 | 1.02 | 0.27 |
| ″ `napi_defer_hard_irqs` 0 | 61,007 | 1.22 | 0.00 |
| After the transmit, defaults | 81,733 | 0.004 | 0.84 |
| ″ `napi_defer_hard_irqs` 0 | 69,292 | 0.73 | 0.00 |
| ″ `gro_flush_timeout` 0 | 69,202 | 0.73 | 0.00 |

- Only the transmit from the Pi changes the state; loopback and receive do not
- After the transmit, eth0 interrupts almost never happen (0.004 per request). Instead core 1's timer fires 0.89 times per request: NAPI keeps scheduling the next poll with the 20 µs `gro_flush_timeout` timer. This is `napi_defer_hard_irqs` keeping the interrupt off while every poll finds work. Right after boot, every request raises an eth0 interrupt (1.03)
- Packets (1.017 in and 1.017 out per request), NET_RX and NET_TX softirqs (about 0.5 each) and TCP segments are the same in both states. The GEM registers are the same apart from the ring positions (0x018, 0x01c)
- Rewriting the same values, or a 50 µs `gro_flush_timeout`, leaves the state right after boot as it is. With the batching off (`napi_defer_hard_irqs` 0 or `gro_flush_timeout` 0), the state after the transmit takes 0.73 interrupts per request and drops to 69,000 req/s, still fewer interrupts and faster than the state right after boot (1.22, 61,000 req/s)

So the two states differ in how many interrupts one request needs. After the transmit there are fewer, and NAPI's batching turns them into continuous polling, which is faster. What the transmit leaves in the driver or the stack is unknown; the GEM registers, BQL's limit, the NAPI settings and the TCP metrics are ruled out.

*Why Redis on 8 connections falls on two values (2026-11-06 16:36–16:50).* The aim is to find why bare-metal Redis GET on 8 connections falls on about 85,000 or 93,000–100,000 req/s. As the means, within one boot we repeated the client's `redis-benchmark -c 8 -t get` and recorded the core it ran on and the client's CPU clocks. We then pinned the client to cores 0–3 with `taskset`, 3 times each, and did the same for native after sending 64 MiB from the Pi (`rpi-redis-port/evidence/baremetal-20261106-1636-c8rep.txt`, `baremetal-20261106-1644-c8core.txt`, `native-20261106-1648-c8core.txt`).

| Client core | Bare metal (req/s) | Native (after the transmit) | Ratio |
|---|---|---|---|
| 0 (takes the client's eth0 interrupts) | 83,963–85,251 | 79,051–81,103 | 1.06× |
| 1–3 | 102,354–102,669 | 89,206–89,606 | 1.15× |

- The client's clocks were 2.4 GHz on every core. All of the client's eth0 interrupts go to core 0 (no RPS), and when `redis-benchmark` (one thread) lands on core 0 it shares the CPU with interrupt handling and slows down. Unpinned, the core changes from run to run
- So Redis's two values on 8 connections come from the client, not the server. With the client off core 0, bare metal is 1.15× native. Redis's 0.97× on 8 connections in the table above is because all three bare-metal rounds landed on core 0
- The clients of the other apps (wrk's 2 threads, memcached's 8 python processes) were not pinned either at that time; the seven apps measured again with the client pinned are in "The three-way comparison redone with the client on cores 1–3" below

*The three-way comparison redone with the client on cores 1–3 (2026-11-06 20:12–22:38).* The aim is to find how much the placement of the client's processes changed the seven apps' three-way ratios. As the means, each port's `run-native.sh`, `run-kvm.sh` and `run-baremetal.sh` (for the small server `compare-client.sh`) can now run the client script under `taskset -c $CLIENT_CPUS` (unchanged when `CLIENT_CPUS` is empty). `apps-3way.sh amp-pin` measures in the same order as `amp`, 3 rounds, with `CLIENT_CPUS=1-3`. The client's eth0 interrupt goes to its core 0 (irq 106, affinity 0-3, no RPS), and we checked during the runs that the client's processes sat on cores 1–3. The images and the Pi's conditions (`ONECORE=1`, `SETTLE=180`, bare metal with `force_turbo=1`) are those of "The three-way comparison redone with AMP as the default" above.

Results (mean of 3 rounds; KVM's bracket is the ratio to native after the transmit, bare metal's to native after the transmit and right after a boot. The three right columns are bare metal's ratio to native after the transmit in the unpinned 13:43 run, and the change of bare metal and of native after the transmit since 13:43. `rpi-baremetal-port/evidence/apps3way-amp-pin-20261106-2012.txt`; table made with `ENVS=native-cold,native-warm,kvm-warm,baremetal python3 apps-3way-summary.py`):

| App, measurement | Native (right after a boot) | Native (after the transmit) | KVM | Bare metal | Bare metal's ratio unpinned | Change of bare metal | Change of native (after the transmit) |
|---|---|---|---|---|---|---|---|
| Small server, 1 connection (req/s) | 9,616 | 9,623 | 6,702 (0.70×) | 11,016 (1.14× / 1.15×) | 1.12× | +1% | −1% |
| " 8 connections | 77,316 | 96,764 | 38,282 (0.40×) | 114,168 (1.18× / 1.48×) | 1.17× | +1% | +0% |
| " reconnect per request | 4,762 | 4,416 | 3,231 (0.73×) | 5,468 (1.24× / 1.15×) | 1.24× | +0% | +0% |
| nginx, 1 connection | 7,983 | 8,118 | 5,518 (0.68×) | 9,391 (1.16× / 1.18×) | 1.15× | +2% | +1% |
| " 8 connections | 46,061 | 57,621 | 21,248 (0.37×) | 59,322 (1.03× / 1.29×) | 1.02× | −1% | −2% |
| " reconnect per request | 4,391 | 4,318 | 2,974 (0.69×) | 4,997 (1.16× / 1.14×) | 1.14× | +0% | −2% |
| Redis GET, 1 connection | 9,387 | 9,391 | 6,343 (0.68×) | 11,066 (1.18× / 1.18×) | 1.17× | +0% | +0% |
| " 8 connections | 75,340 | 88,287 | 32,620 (0.37×) | 102,145 (1.16× / 1.36×) | 0.97× | +20% | +0% |
| " 8 connections, pipeline of 16 | 642,399 | 681,819 | 347,626 (0.51×) | 699,440 (1.03× / 1.09×) | 1.02× | +0% | +0% |
| memcached get, 1 connection | 9,874 | 10,003 | 6,757 (0.68×) | 11,325 (1.13× / 1.15×) | 1.16× | −3% | +0% |
| " 8 connections | 77,903 | 91,156 | 35,593 (0.39×) | 106,153 (1.16× / 1.36×) | 1.19× | +2% | +4% |
| lighttpd, 1 connection | 8,525 | 8,498 | 6,157 (0.72×) | 10,084 (1.19× / 1.18×) | 1.18× | +0% | −1% |
| " 8 connections | 59,487 | 81,012 | 30,669 (0.38×) | 102,033 (1.26× / 1.72×) | 1.25× | +1% | +0% |
| " reconnect per request | 4,673 | 4,370 | 3,171 (0.73×) | 5,250 (1.20× / 1.12×) | 1.19× | +1% | +0% |
| HAProxy, 1 connection | 1,747 | 1,776 | 1,301 (0.73×) | 2,165 (1.22× / 1.24×) | 1.23× | +6% | +7% |
| " 8 connections | 3,178 | 3,169 | 3,106 (0.98×) | 3,144 (0.99× / 0.99×) | 0.99× | +6% | +6% |
| dnsmasq, one at a time (queries/s) | 9,711 | 9,715 | 6,488 (0.67×) | 11,224 (1.16× / 1.16×) | 1.15× | +2% | +1% |

*Reading.*
- **Pinning the client hardly changed native or KVM.** Native after the transmit stayed within ±4% of the 13:43 values, HAProxy (+6–7%) aside. Native on many connections was not held back by the client in the 13:43 run
- **Only bare metal's Redis on 8 connections changed** (85,351 → 102,145, +20%). The effect seen in "Why Redis on 8 connections falls on two values" above, the client's `redis-benchmark` landing on core 0, is gone. The other bare-metal values stayed within ±3% of 13:43 (HAProxy's +6% aside)
- **Bare metal is 1.13–1.24× native after the transmit on 1 connection and reconnecting, and 1.16–1.26× on 8 connections, apart from the three named next.** The small ratios on 8 connections are nginx (1.03×), Redis's pipeline (1.03×) and HAProxy (0.99×, set by the backend). HAProxy on 8 connections is the only measurement where bare metal is slower than native
- **nginx's small ratio on 8 connections comes from opening the file per request.** Under the same conditions with the files kept open (`open_file_cache`), bare metal went from 59,135 to 90,270 req/s and native from 57,055 to 74,454 req/s, and the ratio from 1.04× to 1.21×. The file work per request takes about 1.7 µs longer on bare metal (`rpi-nginx-port` §11)
- **The difference between native right after a boot and after the transmit remained as at 13:43** (8 connections: lighttpd 59,487 vs 81,012, nginx 46,061 vs 57,621). The BQL limit right after a boot was 1,812–8,946 bytes
- **KVM is 0.37–0.73× native after the transmit (HAProxy on 8 connections aside), and the order does not change**
- The same comparison measured earlier, 18:16–19:47, lacked `ONECORE=1` and `SETTLE=180`, and booted bare metal with `arm_freq_min=2400` instead of `force_turbo=1` (core clock 500 MHz). Without `ONECORE` the Pi's eth0 interrupt is handled outside the server's core 1, and native uses a second core for the packet work. Native on many connections therefore came out high (nginx on 8 connections 75,438, lighttpd 90,787) with less CPU time in the process (small server 10.44 → 7.60 s). We do not use that run's ratios (`rpi-baremetal-port/evidence/apps3way-amp-pin-noonecore-20261106-1816.txt`). `apps-3way.sh amp-pin` now measures under the 13:43 conditions unless told otherwise
- For three-way values without the cache we therefore use this table. For native and bare metal it agrees with the 13:43 table within ±4%, apart from bare metal's Redis on 8 connections (+20%) and HAProxy (+6–7%). The values with the dentry cache as the default are in the next table

*The three-way comparison redone with the dentry cache as the default (2026-11-08 09:53–12:20).* The aim is to find the seven apps' three-way ratios after the dentry cache (patch 29, `rpi-nginx-port` §13–§16) became the default (64 entries), and to check that the cache changes no values other than nginx's. As the means, the default images of the seven ports (the small server's `net_qemu-virt.img` and `net_rpi-irq.img` also rebuilt with 64) were measured under the conditions of "The three-way comparison redone with the client on cores 1–3" above (`apps-3way.sh amp-pin`, 3 rounds).

Results (mean of 3 rounds; KVM's bracket is the ratio to native after the transmit, bare metal's to native after the transmit and right after a boot. The four right columns are bare metal's ratio (to native after the transmit) on 2026-11-06 20:12 (no cache), and the change since then of bare metal, native after the transmit and KVM. `rpi-baremetal-port/evidence/apps3way-amp-pin-20261108-0953.txt`, table made with `apps-3way-summary.py` as above):

| App, measurement | Native (right after a boot) | Native (after the transmit) | KVM | Bare metal | Bare metal's ratio on 11-06 | Change of bare metal | Change of native (after the transmit) | Change of KVM |
|---|---|---|---|---|---|---|---|---|
| Small server, 1 connection (req/s) | 9,522 | 9,613 | 6,712 (0.70×) | 10,918 (1.14× / 1.15×) | 1.14× | −1% | +0% | +0% |
| " 8 connections | 77,676 | 97,227 | 38,300 (0.39×) | 114,392 (1.18× / 1.47×) | 1.18× | +0% | +0% | +0% |
| " reconnect per request | 4,588 | 4,413 | 3,221 (0.73×) | 5,470 (1.24× / 1.19×) | 1.24× | +0% | +0% | +0% |
| nginx, 1 connection | 8,003 | 8,008 | 5,754 (0.72×) | 9,606 (1.20× / 1.20×) | 1.16× | +2% | −1% | +4% |
| " 8 connections | 46,819 | 58,087 | 25,334 (0.44×) | 83,129 (1.43× / 1.78×) | 1.03× | +40% | +1% | +19% |
| " reconnect per request | 4,585 | 4,337 | 3,015 (0.70×) | 5,136 (1.18× / 1.12×) | 1.16× | +3% | +0% | +1% |
| Redis GET, 1 connection | 9,388 | 9,403 | 6,373 (0.68×) | 11,060 (1.18× / 1.18×) | 1.18× | +0% | +0% | +0% |
| " 8 connections | 76,084 | 88,731 | 33,005 (0.37×) | 102,041 (1.15× / 1.34×) | 1.16× | +0% | +1% | +1% |
| " 8 connections, pipeline of 16 | 643,087 | 681,824 | 349,244 (0.51×) | 695,438 (1.02× / 1.08×) | 1.03× | −1% | +0% | +0% |
| memcached get, 1 connection | 9,747 | 9,989 | 6,792 (0.68×) | 11,665 (1.17× / 1.20×) | 1.13× | +3% | +0% | +1% |
| " 8 connections | 77,632 | 90,735 | 35,374 (0.39×) | 105,763 (1.17× / 1.36×) | 1.16× | +0% | +0% | −1% |
| lighttpd, 1 connection | 8,530 | 8,508 | 6,141 (0.72×) | 10,088 (1.19× / 1.18×) | 1.19× | +0% | +0% | +0% |
| " 8 connections | 59,450 | 81,314 | 30,925 (0.38×) | 101,907 (1.25× / 1.71×) | 1.26× | +0% | +0% | +1% |
| " reconnect per request | 4,613 | 4,373 | 3,164 (0.72×) | 5,254 (1.20× / 1.14×) | 1.20× | +0% | +0% | +0% |
| HAProxy, 1 connection | 1,766 | 1,742 | 1,309 (0.75×) | 2,141 (1.23× / 1.21×) | 1.22× | −1% | −2% | +1% |
| " 8 connections | 3,160 | 3,166 | 3,108 (0.98×) | 3,127 (0.99× / 0.99×) | 0.99× | −1% | +0% | +0% |
| dnsmasq, one at a time (queries/s) | 9,441 | 9,460 | 6,675 (0.71×) | 11,028 (1.17× / 1.17×) | 1.16× | −2% | −3% | +3% |

*Reading.*
- **The cache changed only nginx on 8 connections.** Bare metal went from 59,322 to 83,129 req/s (+40%), KVM from 21,248 to 25,334 req/s (+19%), and native after the transmit did not change (+1%). Bare metal's ratio went from 1.03× to 1.43×, matching the three rounds each in "The three-way comparison redone with the cache of unused dentries" below (1.41–1.43×). nginx's other measurements and the other six apps stayed within ±3% of 11-06 (KVM's nginx on 1 connection, +4%, aside)
- **The small server's values did not change with the rebuilt images** (bare metal, native after the transmit and KVM all within ±1%)
- **Bare metal is 1.14–1.24× native after the transmit on 1 connection and reconnecting, and 1.15–1.43× on 8 connections** (the top is nginx; Redis's pipeline is 1.02×, HAProxy 0.99×). **KVM is 0.37–0.75×** (HAProxy on 8 connections aside)
- Native after the transmit gave 57,513–58,719 req/s for nginx on 8 connections, the high state in all three rounds (right after a boot 46,069–47,552 req/s)
- **SQLite does not change with the cache either.** speedtest1 (the images of §4.10) was rebuilt with 64 and run 3 times each, alternating the previous image (built before the cache became the default), 64 and 0 (the `*-nodcache` defconfigs). KVM took 19.75–19.78 s, 19.84 s (all three) and 19.74–20.08 s, bare metal 19.51 s, 19.49–19.50 s and 19.50–19.52 s. KVM with 64 is 0.4% longer than the previous image, but within the spread of the runs with 0 (1.7%), and bare metal shows no difference (`rpi-sqlite-port/evidence/sqlite-dcache-ab-20261108-0939.txt`)
- For three-way values we therefore use this table

*Native's two states seen in NAPI's behaviour (2026-11-06 19:48–20:05).* The aim is to find which behaviour in the driver causes the difference that "What separates native's two states" above narrowed to the interrupts per request. As the means, we used ftrace on the Pi's Linux for 0.2 s in the middle of lighttpd on 8 connections and recorded, on core 1: eth0's interrupts, the NAPI polls (macb has separate RX and TX NAPIs), the `gro_flush_timeout` timer (`napi_watchdog`), the packets in and out, swiotlb use, and the work and return value of `napi_complete_done` (kprobes; 1 means the driver re-enables its interrupt). The states: right after a boot, right after a boot with the BQL floor raised to 131,480 bytes, with the floor set back to 0, right after another boot, and after sending 64 MiB from the Pi. The client's wrk was pinned to cores 1–3. We then measured, without tracing, the client's placement and `napi_defer_hard_irqs` 2 right after a boot (`rpi-baremetal-port/evidence/native-napitrace-20261106.txt`, `tools/native-napitrace.sh`, `tools/napitrace-summary.py`, `tools/native-defer2.sh`).

| State | 8 connections (req/s, traced) | eth0 interrupts / answer | TX NAPI polls / answer (share with no work) | Interrupt re-enables / answer (TX, RX) | Timer / answer |
|---|---|---|---|---|---|
| Right after a boot | 54,849 | 1.01 | 1.01 (48%) | 0.48, 0.01 | 0.54 |
| " BQL floor raised | 74,739 | 0.000 | 0.50 (0%) | 0.00, 0.00 | 1.01 |
| " floor set back to 0 | 74,863 | 0.001 | 0.50 (0%) | 0.00, 0.00 | 1.01 |
| Right after another boot | 54,762 | 1.01 | 1.01 (48%) | 0.48, 0.01 | 0.53 |
| After 64 MiB sent from the Pi | 75,019 | 0.001 | 0.50 (0%) | 0.00, 0.00 | 1.01 |

- Right after a boot this cycle repeats: the TX NAPI cleans 2 transmit completions and `napi_complete_done` returns 0 (the interrupt stays off). About 1 µs later the same NAPI is polled again, finds no work and returns 1, so the driver re-enables the transmit-complete interrupt (TCOMP) and the next completion raises an interrupt. The second poll happens because an eth0 interrupt came while the NAPI was scheduled. Half the TX polls find nothing, and each answer takes about one interrupt
- In the high state (after the transmit, with the BQL floor raised) no NAPI re-enables its interrupt; the timer fires once per answer and each RX and TX poll cleans 2
- In every state the answers were sent from lighttpd's own write (none from the qdisc after a BQL stop), and swiotlb was not used

| Right after a boot (not traced) | 8 connections (req/s) | eth0 interrupts / request | BQL limit |
|---|---|---|---|
| 1st boot: client unpinned, first run | 73,423 | 0.28 | 2,994 |
| " client on cores 1–3 | 81,396 | 0.002 | 2,994 |
| " client on core 0 | 76,434 | 0.009 | 2,994 |
| " `napi_defer_hard_irqs` 2 | 81,215 | 0.000 | 2,994 |
| 2nd boot: `napi_defer_hard_irqs` 2 before the first run | 61,869 | 1.02 | 1,812 |
| " back to 1 | 61,875 | 1.02 | 1,812 |

- In the 1st boot the first run moved to the high state partway through without any bulk transmit (0.28 interrupts per request). The high state then held with the BQL limit still at 2,994 bytes, and with the client on core 0
- In the 2nd boot, `napi_defer_hard_irqs` 2 from the start did not prevent the low state, so the empty poll using up a single deferral is not what holds it

So in the low state the TX NAPI re-enables its interrupt after each empty poll and every answer raises an interrupt; in the high state the timer's poll finds work every time and keeps the interrupt off. Each state sustains itself once entered. Right after a boot the Pi is in the low state, and it moves to the high state after a bulk transmit, after the BQL floor is raised, or sometimes during an ordinary run. Going back from high to low was seen only after a reboot. Neither the BQL limit nor `napi_defer_hard_irqs` holds either state; what holds the low state is unknown. Three-way comparisons measure native in both states, as in "The three-way comparison redone with the client on cores 1–3" above.

*The second interrupt that reaches the TX NAPI in the low state (2026-11-06 22:55–23:08).* The aim is to find whether the interrupt that makes the TX NAPI be polled again in the low state is an RX or a TX interrupt. As the means, we added kprobes to the trace above on `napi_schedule_prep` (which NAPI is being scheduled, and whether it already was), the entries of `macb_tx_poll` and `macb_rx_poll`, and `macb_tx_restart` (called from the TX poll only when the interrupt handler saw TXUBR or the breadcrumb `macb_start_xmit` leaves when it finds TGO set). Over 3 boots of the Pi we recorded right after a boot, after sending 64 MiB from the Pi, with the BQL floor raised, and with it set back to 0 (`rpi-baremetal-port/evidence/native-napisched-20261106.txt`, `tools/native-napitrace2.sh`, `tools/napisched-summary.py`).

| State (runs) | eth0 interrupts / answer | NAPI the interrupt scheduled | Already scheduled (MISSED) / answer | `macb_tx_restart` / answer |
|---|---|---|---|---|
| Low (4) | 1.02–1.04 | TX only 94–97%, with RX 2–5% | 0.48–0.49 | 0.56 (3 runs) |
| High (4) | 0.000–0.002 | (12–23 interrupts in 0.2 s) | 0.00 | 0.000 |

- In the low state almost all interrupts are TX-side, and about half arrive while the TX NAPI is already scheduled. That causes the empty repoll seen above and the re-enabling of the TX completion interrupt (TCOMP). The first interrupt disables TCOMP and RX interrupts are off, so we take the second one to be TXUBR (TX used bit read), which `macb_open` enables and nothing ever disables. `macb_tx_restart` is called about as often as the TX polls with work, which also shows that the handler sees TXUBR or the TGO breadcrumb in every cycle. The RP1 GEM's ISR is cleared on read, so the cause bits themselves were not read
- In the high state TCOMP stays off under the deferral and no TXUBR interrupt comes either. Nothing arrives while the TX NAPI is scheduled, so the repoll and re-enable never start
- On the second boot the 64 MiB send from the Pi left native in the low state (55,458 req/s, 1.026 interrupts per request, BQL limit 130,966 bytes afterwards). A bulk transmit does not always move native to the high state

So what keeps the low state going is a second TX-side interrupt every two transmitted frames that marks the TX NAPI MISSED, followed by the empty poll re-enabling TCOMP, over and over. The next test confirmed that this interrupt is TXUBR.

*Masking TXUBR in the low state (2026-11-07 04:56–05:29).* The aim is to find whether the second interrupt is TXUBR or a late TCOMP, and whether the low state needs it. As the means, while taking the same trace as above, we masked only TXUBR under the running macb driver by writing 0x8 to the GEM's IDR (0x1f00100000 + 0x2c on the RP1 BAR), and enabled it again later through IER. Reading IMR back confirmed that only bit 3 changed. The Pi was booted 8 times; in 4 of the boots the IDR was written 0.2 s into a 0.4 s trace (`rpi-baremetal-port/evidence/native-txubr-mask-20261107.txt`, `tools/native-txubr-mask.sh`, `tools/trace-split.py`).

| Boot | Before the write (per 20 ms) | The 20 ms with the write | After the write (per 20 ms) | Until interrupts stop after the write |
|---|---|---|---|---|
| 5 | 1,009–1,018 interrupts, 988–1,001 answers | 71 interrupts | 0–4 interrupts, 1,362–1,382 answers | about 1 ms (seen in 1 ms bins) |
| 6 | 1,014–1,033 interrupts, 996–1,009 answers | 5 interrupts | 0–2 interrupts, 1,375–1,383 answers | 0.57 ms |
| 7 | 1,006–1,016 interrupts, 979–994 answers | 7 interrupts | 0–5 interrupts, 1,356–1,365 answers | 0.57 ms |
| 8 | 996–1,019 interrupts, 971–995 answers | 8 interrupts | 2–4 interrupts, 1,357–1,377 answers | 0.51 ms |

- In all 4 boots that were in the low state at the write, eth0 interrupts stopped within 1 ms of the write and the state moved to the high one. `macb_tx_restart` (called only when the interrupt handler saw TXUBR, or the TGO breadcrumb is set) fell at the same time from 0.57 to 0.000–0.001 per answer. Before the write 44–46% of the interrupts found the TX NAPI already scheduled; after it none did. The second interrupt is TXUBR
- Masking TXUBR alone ends the low state. After the write TCOMP stays off under the deferral, and napi_watchdog polls RX and TX once each per two answers. Answers per 20 ms rose from about 990 to about 1,370
- Enabling TXUBR again through IER (IMR back to 0x3FFFF305) did not bring the low state back; every run after it was high (0.001–0.02 interrupts per request, 69–74k). In the high state TXUBR is enabled but the GEM does not raise it
- The low state can also end without masking: in boot 2 the second unmasked run was already high, and in boots 3 and 4 the state moved before the IDR write. The high first masked run of boot 1 cannot be told apart from this. Only the timed writes of boots 5–8 show the cause

*Why the GEM raises TXUBR only in the low state (2026-11-07 07:55–08:25).* The aim is to find why the GEM raises TXUBR only in the low state, although the interrupt enables are the same. As the means, we added three kinds of kprobe to the trace above (`rpi-baremetal-port/evidence/native-txubr-cause-20261107.txt`):

- the ISR value the interrupt handler read (w19 at macb_interrupt+0xb8; the place was found by disassembling this kernel, 6.18.50+rpt-rpi-2712, from `/boot/firmware/kernel_2712.img`)
- the entry of `macb_start_xmit`
- the places in `macb_tx_restart` where TBQP is compared with head and where TSTART is written

We also did the following in the high state, to see whether the low state comes back:

- reading ISR from outside
- enabling TCOMP through IER
- capping BQL's limit at 3,088 bytes
- taking eth0 down and up

| Observation | Low state | High state |
|---|---|---|
| ISR of the TX interrupts | TXUBR alone (0x8) 5,810 times, TCOMP and TXUBR (0x88) 3,459 times (9,212 answers) | TCOMP alone (0x80) |
| ISR read from outside 20 times under load | — | always 0 |
| TSTART before the TXUBR | `macb_start_xmit` 8,900 times, `macb_tx_restart` 369 times | — |

- In the low state the GEM raises TXUBR for almost every frame; there is no TCOMP without TXUBR. In the high state the GEM never raises it, although it is enabled. What was called "the second interrupt" above is the per-frame TXUBR when it arrives while the TX NAPI is already scheduled
- TXUBR follows the TSTART written by `macb_start_xmit`. `macb_tx_restart` was called 5,893 times, but 5,524 times there was no frame in flight and it did nothing; it wrote TSTART only 369 times. The breadcrumb `macb_start_xmit` leaves when it sees TGO (tx_pending) was almost always 0. EEE is inactive because the link partner does not advertise it, so the LPI wake does nothing
- Frames sent 8–12 µs after the previous `macb_start_xmit` were all followed by a TXUBR; with 20 µs or more, 10–58% were. The high state also has many 8–12 µs spacings, so the spacing alone does not decide it
- In the high state, enabling TXUBR again through IER, enabling TCOMP through IER, reading ISR from outside, and capping BQL's limit at 3,088 bytes all left native in the high state. Enabling TCOMP brought one TCOMP interrupt, after which the deferred polls resumed. Taking eth0 down and up, so that `macb_close` and `macb_open` set up the rings, BQL and the GEM's TX again, brought the low state back both times (1.03 interrupts per request, 53k)

So the low state is a state of the GEM (or of the TX ring as `macb_open` sets it up). In it, the GEM raises TXUBR for a frame started while the previous one is still inside. Leaving that state is one-way until the next `macb_open`. BQL's limit is a consequence, not a cause. Which internal state it is cannot be read from the registers the driver uses; settling it would need the GEM's documentation.

*What ends the low state by itself (2026-11-07 08:28–09:10).* The aim is to find what ends the low state without masking TXUBR. As the means, we repeatedly brought the low state back with eth0 down and up and then measured, and counted how often native moved to the high state during an 8 s run, with and without the kprobes. We also traced whole runs and stopped the trace 40 ms after eth0's interrupts suddenly fell, keeping the moment of the switch (`rpi-baremetal-port/evidence/native-lowstate-end-20261107.txt`).

| Condition | Runs started in the low state | Runs that moved to the high state |
|---|---|---|
| Without kprobes (6 sets) | 27 | 3 |
| With kprobes (5 sets) | 9 | 5 |
| Traced for the whole run (1 set) | 6 | 3 |

- The low state ends by itself within an 8 s run about one time in ten. With the kprobes it is about one time in two, about five times as likely: adding work on the server's core makes the switch more likely. The high state is 79–80k without the kprobes and about 72k with them
- Two switches were recorded. In both, the last TXUBR came 3–5 µs after `macb_tx_restart` wrote TSTART, and after it the GEM raised no more TXUBR; the TX poll deferred and napi_watchdog's polls continued. That TSTART, however, cannot be told apart from the 12,666 restart TSTARTs before it that did not change the state (12,657 of them were followed by a TXUBR within 8 µs)
- The check in `macb_tx_restart` that compares TBQP with head never matched. TBQP is an address, and dividing it by the descriptor size (24 bytes here) gives no ring index unless the ring's base is a multiple of ring size × 24; the difference was 1,026 (mod 1,536) in 12,663 of the 12,666 compares. So restart writes TSTART whenever a frame is in flight. This offset is the same in both states
- In the high state the GEM raised no TXUBR even for TSTART written from outside (20 writes 5 ms apart; native stayed high). TSR's used-bit-read bit was set in both states (0x21, 0x29; the bit stays until it is cleared, and a later test that cleared it first saw it set again only in the low state, see below), and clearing it in the high state did not bring the low state back

So the low state ends with a small, roughly constant chance per cycle, and that chance rises with more work on the server's core. What differs in the cycle where it ends could not be told from the events the driver side shows.

*Putting native in the high state before the comparison (2026-11-07 09:12–09:30).* Sending 64 MiB alone did not always leave the low state (the second boot of 11-06). So before native-warm, the amp and amp-pin modes of `apps-3way.sh` now send the 64 MiB with TXUBR masked through the GEM's IDR, and enable it again through IER before measuring; the eth0 interrupts during each native and KVM run are logged too. Checked with lighttpd and nginx, native was in the high state after the procedure every time (8 connections: lighttpd 79.2k, nginx 57.9k and 58.7k; `rpi-baremetal-port/evidence/native-high-procedure-20261107.txt`). Once, nginx's native-warm was 50.2k with p50 at the high state's value (0.137 ms) but p99 1.68 ms; it did not recur in two repeats, and its cause is not known. Later (16:51–16:58), with eth0 taken down and up to return to the low state, the procedure was tried four times and once native stayed in the low state (high-c2 in `rpi-baremetal-port/evidence/native-tsr-state-cycles-20261107.txt`). The procedure does not always work, so the state is to be checked from each native run's eth0 interrupts (about one per request in the low state).

*The three-way comparison redone with the cache of unused dentries (2026-11-07 15:11–16:30 and 19:39–22:27).* The goal is to have the facts for deciding whether the dentry cache of `rpi-nginx-port` §13–§16 (patch 29, then off by default; on by default since 2026-11-08) should be the default for the comparison. Means: the six apps that use files (the small server opens none, so it was left out) got defconfigs that keep 64 dentries (`*-dcache`). `apps-3way.sh amp-pin` ran three times with `UKSUF=-dcache` (cache) and three times without the cache, in the order cache, none, cache, none, none, cache, so that a drift over time would not fall on one side (`rpi-baremetal-port/evidence/apps3way-amp-pin-20261107-1511.txt`, `-1551.txt`, `-1939.txt`, `-2019.txt`, `-2102.txt` and `-2144.txt`). The images were the same in all six runs (hashes at the top of each record). In every run native was put in the high state by sending with TXUBR masked first. The eth0 interrupts during the native runs were about the same in all six (371,315–381,333 for nginx), so all six were measured in the high state.

| App and test | Native (after the send), runs without / runs with | KVM, no cache | KVM, cache | Bare metal, no cache | Bare metal, cache | Bare metal / native, no cache | cache |
|---|---|---|---|---|---|---|---|
| nginx 1 connection | 7,998–8,199 / 7,995–8,032 | 5,475–5,513 | 5,742–5,947 | 9,195–9,479 | 9,667–9,678 | 1.12–1.16 | 1.20–1.21 |
| nginx 8 connections | 57,623–58,792 / 58,099–58,862 | 21,038–21,138 | 24,781–25,731 | 59,159–59,408 | 82,950–83,180 | 1.01–1.03 | 1.41–1.43 |
| nginx reconnect per request | 4,321–4,352 / 4,313–4,364 | 2,909–2,952 | 2,972–3,048 | 4,943–4,946 | 5,137–5,140 | 1.14 | 1.18–1.19 |
| Redis 8 connections GET | 88,106–89,686 / 87,951–88,968 | 32,648–33,434 | 32,852–33,156 | 102,041–102,145 | 102,041–102,145 | 1.14–1.16 | 1.15–1.16 |
| Redis 8 connections pipeline 16 GET | 681,431–689,655 / 682,594–683,761 | 348,736–354,296 | 347,826–349,345 | 683,761–700,525 | 690,846–698,080 | 0.99–1.02 | 1.01–1.02 |
| memcached 8 connections | 90,644–91,254 / 90,527–90,970 | 35,199–35,927 | 35,152–35,594 | 105,416–106,043 | 105,612–106,579 | 1.16 | 1.16–1.17 |
| lighttpd 8 connections | 80,498–81,505 / 80,518–81,421 | 30,500–30,835 | 30,636–31,458 | 101,969–102,195 | 101,806–101,916 | 1.25–1.27 | 1.25–1.26 |
| HAProxy 8 connections | 3,147–3,169 / 3,138–3,168 | 3,105–3,141 | 3,091–3,122 | 3,084–3,143 | 3,140–3,146 | 0.97–0.99 | 0.99–1.00 |
| dnsmasq (queries/s) | 9,429–9,908 / 9,477–9,504 | 6,475–6,530 | 6,633–6,807 | 10,840–10,902 | 10,881–11,396 | 1.10–1.16 | 1.15–1.20 |

(req/s unless noted; minimum–maximum of three runs each. Each ratio divides by native from the same run.)

- Only nginx changed with the cache: bare metal on 8 connections went from 1.01–1.03× to 1.41–1.43× native, and KVM from 21,038–21,138 to 24,781–25,731 req/s. nginx looks a depth 5 path up twice per request (`rpi-nginx-port` §16). The ranges with and without the cache do not overlap, so the difference seen in the first pair (1.02× and 1.41×) is not run-to-run variation.
- Across three runs under the same conditions, every value varied by 2.3% or less (standard deviation / mean). In the other five apps the only range of the table that lies lower with the cache is lighttpd's on bare metal, by 0.2% in the mean. dnsmasq was 2–4% higher with the cache on KVM, and about 5% higher in two of three bare-metal runs. dnsmasq opens no file per query, so there is no evident reason for the cache to help; the cause was not checked. Native without the cache also had one run at 9,908, and we take swings of this size as dnsmasq's own variation.
- Redis, memcached and dnsmasq open no file per request, lighttpd caches file information itself, and HAProxy is bound by its backend. HAProxy's p99 on 8 connections (about 900 ms native, 2,580 ms bare metal, 3.8 ms KVM) comes from the backend's listen queue overflowing; with a backlog of 128 it is about 4 ms in all three (`rpi-haproxy-port` §4).
- No app became slower with the cache beyond that 0.2%, so making it the comparison's default would change no conclusion except nginx's. The "no cache" columns are the values under the conditions used so far.
- On this basis the cache (64 dentries) became the default on 2026-11-08. It is a change upstream Unikraft does not have. To measure without it, use the `-nodcache` defconfigs (they set `CONFIG_LIBVFSCORE_DENTRY_CACHE=0`; another number keeps that many dentries).

*TXUBR in the public documentation, and TSR in the two states (2026-11-07 16:45–16:58).* The goal is to narrow down, from public documentation and further measurements, why the GEM raises TXUBR only in the low state.

Means 1 was the documentation. For the same Cadence IP as RP1's GEM, we read the "TX Buffers" section of AMD's Zynq-7000 manual (UG585, https://docs.amd.com/r/en-US/ug585-zynq-7000-SoC-TRM/TX-Buffers). It says the following about transmission.
- Reading a descriptor with its used bit set stops transmission. Transmission stops (tx_go, TSR bit 3, becomes 0) only in four cases: transmit is disabled, a used descriptor is read, halt is written, or there is a transmit error.
- Writing TSTART after a stop restarts from the first descriptor of the frame being sent. A halt keeps the descriptor position; disabling transmit returns it to the start of the ring.
- TSTART may be written while transmitting. The transmit packet buffer keeps reading the next frames while it has room, so the DMA reads the descriptor after the frame being sent ahead of time.

We also read two Linux netdev discussions.
- A 2023 discussion (https://lists.openwall.net/netdev/2023/04/12/211 and others) reports that the GEM prefetches descriptors (four on ZynqMP). If software fills a descriptor that was used when prefetched, the GEM does not notice and stops. The v2 patch in that discussion (https://lists.openwall.net/netdev/2023/04/21/203) subtracts the ring's start address from TBQP before dividing by the descriptor size. That differs from today's `macb_tx_restart`, which divides without subtracting, and touches the same point as the comparison bug noted earlier ("What ends the low state by itself").
- A 2026-07 discussion (https://lkml.iu.edu/2607.0/11020.html and others) is about a bug where reordering the ring on link-up leaves TBQP pointing at an old descriptor, so TXUBR and `macb_tx_restart`'s TSTART repeat. Neither discussion looked at RP1.

Means 2 was a measurement with `rpi-baremetal-port/tools/native-tsr-state.sh`. In each state it cleared TSR's status bits (bit 0, used bit read, and the others) by writing 1, had the client send 10 requests and an 8 s wrk, and read TSR and TBQP. It repeated this right after boot, after eth0 down and up, and after the send with TXUBR masked (`rpi-baremetal-port/evidence/native-tsr-state-20261107-1645.txt`, `native-tsr-state-cycles-20261107.txt`).

| State (classified by the interrupts during wrk) | Times used bit read was set again after clearing |
|---|---|
| Low (about 1.02 per request) | 6 of 6 |
| High (about 0.001–0.006 per request) | 0 of 5 (not set even by an 8 s wrk at about 81k req/s) |

- In this test TGO was 0 whenever it was read, in both states (TSR 0x21 in the low state, 0x20 in the high state).
- TBQP's descriptor index was both even and odd in each state. The idea that its parity decides the state was wrong.

So it is the low state that behaves as the documentation describes: the GEM reads a used descriptor, stops, and starts again at the next TSTART. TXUBR on every frame follows from that. In the high state the GEM stops without ever reading a used descriptor (TGO is 0 and no error bit is set). That matches none of the four ways the documentation lists, and the documentation does not settle how it stops.

### 1.8 Reproduction from the public tree (2026-12-19 23:36 to 2026-12-20 02:21)

*Aim.* See whether the three-way comparison of 2026-11-08 (§1.7) and the SQLite times of §1.2 come out again with images built only from a fresh clone of a draft of this repository (later changes to it are in documents and measurement scripts; for the run, the scripts were updated and HAProxy's backend address set; hashes in `evidence/repro-20261219-images.sha256`). Same board, client and conditions as then, 3 rounds each (`apps-3way.sh sqlite-bm` with `SETTLE=180`, then `apps-3way.sh amp-pin`). The limits were fixed and committed before measuring; `rpi-baremetal-port/apps-3way-compare.py` applies them: 5% for the means of native after the transmit, KVM and bare metal and for their ratios, 10% for native right after a boot, and 1% (native, bare metal) and 2% (KVM) for SQLite.

**All 105 comparisons are within the limits.** The mean of 3 rounds in requests per second, in parentheses the change from 2026-11-08, and the ratios to native after the transmit, 2026-11-08 → this run:

| | Native, right after a boot | Native, after the transmit | KVM | Bare metal | KVM ratio | Bare metal ratio |
|---|---|---|---|---|---|---|
| small server, 1 connection | 9,617 (+1.0%) | 9,529 (−0.9%) | 6,592 (−1.8%) | 11,023 (+1.0%) | 0.70 → 0.69 | 1.14 → 1.16 |
| small server, 8 connections | 77,915 (+0.3%) | 97,309 (+0.1%) | 37,531 (−2.0%) | 114,445 (+0.0%) | 0.39 → 0.39 | 1.18 → 1.18 |
| small server, reconnect per request | 4,701 (+2.5%) | 4,417 (+0.1%) | 3,252 (+1.0%) | 5,472 (+0.0%) | 0.73 → 0.74 | 1.24 → 1.24 |
| nginx, 1 connection | 8,049 (+0.6%) | 8,061 (+0.7%) | 5,768 (+0.2%) | 9,675 (+0.7%) | 0.72 → 0.72 | 1.20 → 1.20 |
| nginx, 8 connections | 46,312 (−1.1%) | 57,864 (−0.4%) | 25,154 (−0.7%) | 83,167 (+0.0%) | 0.44 → 0.43 | 1.43 → 1.44 |
| nginx, reconnect per request | 4,490 (−2.1%) | 4,332 (−0.1%) | 3,050 (+1.2%) | 5,138 (+0.0%) | 0.69 → 0.70 | 1.18 → 1.19 |
| Redis, GET, 1 connection | 9,406 (+0.2%) | 9,406 (+0.0%) | 6,363 (−0.2%) | 11,066 (+0.1%) | 0.68 → 0.68 | 1.18 → 1.18 |
| Redis, GET, 8 connections | 76,069 (−0.0%) | 88,945 (+0.2%) | 32,808 (−0.6%) | 102,076 (+0.0%) | 0.37 → 0.37 | 1.15 → 1.15 |
| Redis, GET, 8 connections, pipeline 16 | 643,432 (+0.1%) | 684,547 (+0.4%) | 347,843 (−0.4%) | 694,101 (−0.2%) | 0.51 → 0.51 | 1.02 → 1.01 |
| memcached, get, 1 connection | 9,858 (+1.1%) | 9,862 (−1.3%) | 6,628 (−2.4%) | 11,677 (+0.1%) | 0.68 → 0.67 | 1.17 → 1.18 |
| memcached, get, 8 connections | 77,568 (−0.1%) | 91,047 (+0.3%) | 35,253 (−0.3%) | 105,752 (−0.0%) | 0.39 → 0.39 | 1.17 → 1.16 |
| lighttpd, 1 connection | 8,465 (−0.8%) | 8,471 (−0.4%) | 6,153 (+0.2%) | 10,083 (−0.0%) | 0.72 → 0.73 | 1.19 → 1.19 |
| lighttpd, 8 connections | 59,351 (−0.2%) | 81,077 (−0.3%) | 30,958 (+0.1%) | 101,875 (−0.0%) | 0.38 → 0.38 | 1.25 → 1.26 |
| lighttpd, reconnect per request | 4,682 (+1.5%) | 4,368 (−0.1%) | 3,157 (−0.2%) | 5,254 (+0.0%) | 0.72 → 0.72 | 1.20 → 1.20 |
| HAProxy, 1 connection | 1,786 (+1.1%) | 1,766 (+1.4%) | 1,310 (+0.1%) | 2,072 (−3.2%) | 0.75 → 0.74 | 1.23 → 1.17 |
| HAProxy, 8 connections | 3,188 (+0.9%) | 3,166 (+0.0%) | 3,122 (+0.5%) | 3,130 (+0.1%) | 0.98 → 0.99 | 0.99 → 0.99 |
| dnsmasq, one query at a time | 9,606 (+1.7%) | 9,594 (+1.4%) | 6,607 (−1.0%) | 11,328 (+2.7%) | 0.71 → 0.69 | 1.17 → 1.18 |

| speedtest1 size 400 | 2026-10-31 | This run (3 rounds) | Change of the mean |
|---|---|---|---|
| Native | 19.895 s | 19.866, 19.876, 19.881 s | −0.1% |
| KVM | 19.756 s | 19.814, 19.820, 19.863 s | +0.4% |
| Bare metal | 19.525 s | 19.490, 19.492, 19.504 s | −0.2% |

- **Largest differences.** Right after a boot 2.5%, native after the transmit 1.4%, KVM 2.4%, bare metal 3.2%, ratios 4.5%. The last two are the same row, HAProxy on 1 connection on bare metal: 2,019, 2,054 and 2,144 req/s against 2,115–2,161 in November, so the ratio went from 1.23 to 1.17. The cause is the client, not the image (next item). Every other ratio is within 2.4%
- **Why HAProxy on 1 connection was lower** (2026-12-20 05:09–05:21, `rpi-haproxy-port/place-ab.sh`, `evidence/place-ab-20261220-0509.txt`). In the new session the median latency of the three rounds was 0.513, 0.472 and 0.454 ms; the 15 pinned bare-metal rounds of November all had 0.451–0.456 ms. Only two of the three rounds were slow. We booted the December and the November image alternately (December, November, November, December) and ran 3-second runs of wrk on 1 connection, with the client's python3 backend and wrk placed in three ways:

  | Client's backend and wrk | December image, mean (range), runs | November image |
  |---|---|---|
  | both free on cores 1–3, as in the comparison | 2,158 (2,044–2,216), 28 | 2,160 (1,962–2,219), 28 |
  | fixed on two different cores | 2,302 (2,293–2,320), 10 | 2,302 (2,295–2,312), 10 |
  | fixed on one core | 2,157 (2,140–2,170), 8 | 2,158 (2,145–2,175), 8 |

  **The two images are equally fast, and slow runs (median 0.49–0.52 ms) appeared with both, 1 and 2 of 28, only when the client's programs were free to move.** Fixing them, in either way, removed the slow runs. So the −3.2% is variation from how the client's scheduler places the backend and wrk. What exactly happens in a slow run is not known: sharing one core all the time gives the normal rate, not the slow one. Why 2 of 3 rounds were affected that night and none of 15 in November is not known either; it may be chance
- **Native with the client's cores fixed** (2026-12-20 07:09–07:23, same script, `evidence/place-ab-20261220-0708.txt`). We measured native (after the transmit, under the conditions of the comparison) and bare metal with the December image for 60 s each, in the order native, bare metal, bare metal, native, native, bare metal. The fourth and fifth entries ran in the same boot. No run had errors.

  | Client's backend and wrk | Native, mean (range) | Bare metal | Runs, each | Ratio |
  |---|---|---|---|---|
  | both free on cores 1–3 | 1,762 (1,609–1,819) | 2,132 (1,895–2,206) | 27 | 1.21 |
  | fixed on two different cores | 1,888 (1,875–1,899) | 2,299 (2,287–2,311) | 9 | 1.22 |
  | fixed on one core | 1,799 (1,784–1,817) | 2,153 (2,144–2,165) | 9 | 1.20 |

  **With the cores fixed, bare metal is 1.20–1.22× native.** Within one placement the values lie within 2%. Native has slow runs too: 5 of its 27 free runs had a median of 0.59–0.62 ms (the others 0.54–0.56 ms), and on bare metal 3 of 27 had 0.51–0.53 ms and one 0.475 ms (the others 0.45–0.46 ms). None of the 36 fixed runs was slow. In the records of the three-way comparisons, native's round 3 of 2026-11-08 was slow (0.603 ms, 1,674 req/s), and so were bare metal's rounds 1 and 2 of the new session. The first raises the ratio and the second lowers it, so both 1.23 and 1.17 are off the value with fixed cores. The values in the comparison tables stay as they are
- **KVM with the client's cores fixed** (2026-12-20 07:31–07:48, same script, `evidence/place-ab-20261220-0731.txt`, `0738`, `0747`). Two sessions, 60 s each in the order native, KVM, KVM, native, native, KVM. The conditions are those of KVM in the comparison. The guest was started anew for each entry; the board was not rebooted.

  | Client's backend and wrk | Native, mean (range) | KVM | Runs, each | Ratio | Ratio without the 10 slow runs |
  |---|---|---|---|---|---|
  | both free on cores 1–3 | 1,781 (1,646–1,854) | 1,329 (1,081–1,450) | 54 | 0.75 | 0.76 |
  | fixed on two different cores | 1,886 (1,874–1,897) | 1,442 (1,218–1,490) | 18 | 0.76 | 0.78 |
  | fixed on one core | 1,808 (1,796–1,823) | 1,412 (1,259–1,438) | 18 | 0.78 | 0.79 |

  **With the cores fixed, KVM is 0.78–0.79× native** (last column; the comparison gave 0.75 on 2026-11-08 and 0.74 in the new session). KVM also has slow periods that the client's placement does not explain. In 2 of the 6 guest starts that gave results, the first 20 s or so of the measurement (five runs) were slow, with fixed cores too: 1,218 and 1,219 req/s on two different cores, against 1,384–1,490 in the other runs. The rate then returned to normal. The cause was the order of the measurements (next item). The last column leaves out the first five runs of those two starts. The KVM rounds with a pinned client in the comparisons of November and of the new session gave 1,278–1,362 req/s and do not show this. The third entry of the second session (KVM) gave no result, because `run-kvm.sh` read the guest's address while the log line was being written. We fixed the script and repeated only this entry (`0747`)
- **Why KVM's first 20 s or so were slow: connections of the previous guest were left on the client** (2026-12-20 09:05–09:12, `place-ab.sh` and `pi-conncap.py`, `evidence/place-ab-20261220-0905.txt`, `0911`, `pi-conncap-20261220-0911.txt`). Both slow starts had followed another KVM guest by less than 60 s. So we compared guests started right after another one with guests started after a wait of 75 s, and counted the client's TCP segments.

  | Guest started | Starts | First four runs (req/s) | Segments the client received and sent, per request |
  |---|---|---|---|
  | within 60 s of the previous guest | 4 | 1,066–1,219 | 8.1–8.7 and 7.3–7.7 |
  | 75 s or more after it | 3 | 1,313–1,494 | 6.1–6.2 and 6.1–6.2 |

  All four guests started right after another one were slow, and none of the three that waited.

  HAProxy opens a new connection to the backend for every request, and the client's Linux remembers a closed connection for 60 s (TIME_WAIT). lwIP counts its initial sequence numbers from 6510 again after every boot. The new guest has the same address as the previous one and uses the same ports, so the number in its SYN is lower than the one the client remembers. In the captured packets the client answers the SYN with an ACK of the old connection, lwIP sends a RST and the same SYN again, and the second SYN connects. This adds 120–150 µs to each connection. lwIP has 16,383 source ports and goes through them in about 20 s. After that it reuses its own ports with higher numbers, and the rate returns to normal.

  KVM measured after native is not affected, because more than 60 s have passed since the previous guest. In the three-way comparisons KVM always ran after native. One earlier value is affected: HAProxy under KVM on 1 connection without batching, of 2026-11-05 (corrected in §1.7). Outside measurements, the same happens to a guest that restarts within 60 s with the same address and opens many connections to the same peer
- **We confirmed the cause by changing only how the number is chosen, and fixed it** (2026-12-20 09:50–10:06, `evidence/place-ab-20261220-0950.txt`, `0958`, `1000`). The new lib-lwip option `LWIP_TCP_ISN_CLOCK` (`rpi-baremetal-port/patches-lwip/0007-tcp-isn-clock.patch`, default y) takes the initial sequence number from the real-time clock, one step every 4.096 µs as in RFC 793, so it is higher after a restart. We built two HAProxy images from the same sources with only this option set to n and to y, and compared them under KVM.

  | Sequence numbers | Guest started | Starts | First four runs (req/s) | Segments the client received, per request |
  |---|---|---|---|---|
  | restart at every boot (n) | 70 s or more after the previous guest | 2 | 1,297–1,483 | 6.2–6.3 |
  | restart at every boot (n) | within 60 s of it | 2 | 1,076–1,489 | 8.5 (one start); 7.6 in the first run only (the other) |
  | real-time clock (y) | 70 s or more after it | 2 | 1,289–1,477 | 6.2 |
  | real-time clock (y) | within 60 s of it | 5 | 1,298–1,487 | 6.2–6.3 |

  With n, both guests started right after another one had extra segments. One was slow in all four runs (1,076–1,192), the other only in the first 3 s. The first source port is random, so the length of the slow period varies. With y, none of the five such starts had extra segments; one of the five followed a guest with n. After a wait of 70 s the two images are equally fast (means of the three runs with free cores: 1,357 and 1,367 with n, 1,367 and 1,378 with y).

  With nginx on QEMU, the time computed back from the numbers in the packets matched the Mac's clock, and the second boot's numbers were higher than the first's. Images built with this option also run on Firecracker and on the Mac's Virtualization.framework.

  The fix has three limits. 1) Without a real-time clock the numbers start again at every boot. This is the case on bare metal on the Pi 5 and on Virtualization.framework, where a restart within 60 s still needs the second SYN. Bare metal is as fast as before (mean with free cores 2,147 req/s with the earlier December image, 2,167 with the new one). 2) If an old connection sent more than about 244 KB/s on average, its numbers are ahead of the clock, and the SYN on the same port can still need a second try. 3) The numbers are as predictable as before; the randomisation of RFC 6528 is not included. All values in the sections above were measured without this option

  The same happens without a restart (2026-12-20, checked with stock lwIP, without Unikraft, against Linux). lwIP's number grows by the uptime in units of 0.5 s for each connection. It counts as lower than before when a fixed local port is reused after a connection that sent more bytes than this step, and when all ports are used within 60 s at an uptime of 18.2 to 36.4 h, 54.6 to 72.8 h and so on. The first version of the patch used lwIP's own counter when there was no real-time clock, so these cases remained on bare metal. We changed it the same day: without a real-time clock it now uses the time since boot in steps of 4.096 µs.

  With the patch before and after this change we built HAProxy images without the clock driver and with `tcp_ticks` starting at 200,000 (27.8 h), and compared them under KVM (11:40–11:46, `evidence/place-ab-20261220-1140.txt`). Before the change, the three runs before all ports had been used gave 1,315–1,470 req/s. The six runs after that all gave 1,090–1,219 and the rate did not recover (in the remaining run the last port was used part-way). The client received 8.6 segments per request instead of 6.3. After the change all ten runs gave 1,292–1,465 req/s with 6.2–6.5 segments. The 27.8 h were preset; no guest ran that long. Bare metal is as fast as before (mean of six runs with free cores 2,166 req/s with the changed patch). Under KVM with the clock, a guest started within 60 s of another one still has no extra segments (one start, `1157`).

  RFC 9293 does not require the clock to continue across a reboot, so the restart of the numbers alone does not violate it. We reported the default numbering to lwIP on 2026-12-20 ([bug #69095](https://savannah.nongnu.org/bugs/?69095))
- **SQLite.** Bare metal takes 0.981 of native's time, as on 2026-10-31. KVM takes 0.998 (0.993 then), so KVM's small lead over native is not confirmed beyond the spread between sessions
- **Errors.** wrk reported 13 write errors in one run (small server, KVM, reconnecting, round 3; 26,360 requests), with a rate inside the range of the other two rounds. Earlier KVM runs of that test had the same kind (8 errors on 2026-11-06). The cause was not examined. The other 155 wrk runs had none
- **Not covered.** One board, one client and one night; the hardware is the same as in November and so is the compiler version (gcc 14.2.0; the Docker image was rebuilt on 2026-12-03). The sources contain the later changes of the tree, so a difference could come from them as well as from chance. Memory use, boot time and the other tables were not repeated. The values in the sections above stay as they are
- Records: `evidence/apps3way-sqlite-bm-20261219-2336.txt`, `apps3way-amp-pin-20261219-2348.txt`, and the output of the comparison, `repro-20261219-compare.txt`

## 2. Resource consumption

We ran speedtest1 size 400 once each and measured. Re-measured on 2026-11-01 with the resource-measurement images built on 2026-10-24 to 26 and the later native rebuild (`evidence/resource-3way-20261101-*.txt`): peak memory, allocation counts, boot allocations and image sizes match the table (native max RSS 351,888 KiB against 351,936 KiB). What differs: root FS usage is 41.3 GiB (7.4 GiB in the table), probably files added for measuring (not broken down), `ps -e` gives 222 (183 in the table), and idle memory (MemTotal − MemAvailable) is 484–641 MiB between the runs (426–437 MiB in the table). Both were measured soon after waking the Pi; the cause was not investigated. On the Unikraft side we used resource-measurement images (`*-stats`) with the allocator statistics (`LIBUKALLOC_IFSTATS_GLOBAL`) enabled. The statistics count on every allocation, so these are separate images from the timing measurements in §1.

| Item | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| Peak application memory (default allocator) | 343.7 MiB (max RSS) | 917.6 MiB (allocator). Seen from the host, QEMU max RSS 979.8 MiB | 917.5 MiB (allocator) |
| Peak application memory (MEMSYS5) | 549.0 MiB (max RSS) | 1,024.6 MiB (allocator). QEMU max RSS 611.0 MiB | 1,024.4 MiB (allocator) |
| Maximum number of live allocations at once (default) | — | 217,436 | 217,430 |
| Memory of the OS itself | Linux at idle 426–437 MiB (MemTotal − MemAvailable). 183 in `ps -e` (including kernel threads) | Host Linux (same as left) + QEMU 59.6 MiB (max RSS of QEMU with an idle guest) + guest boot-time allocations 628 KiB and the image | Boot-time allocations 472 KiB + image 2.6 MiB |
| Boot image and files | Kernel 9.7 MiB + initramfs 17.7 MiB + root FS usage 7.4 GiB, speedtest1 1.15 MiB + libc 1.6 MiB | 2.26 MiB (2.59 MiB in memory, of which BSS 348 KiB) | 2.25 MiB (2.59 MiB in memory) |
| From time initialization to main | — | 1.58 ms (6 runs, 1.57–1.59 ms) | 1.52 ms (6 runs, 1.517–1.519 ms) |
| (Reference) Linux boot | Kernel 1.16 s + user space 10.8 s (systemd-analyze, until the target is reached. Different interval) | — | — |

**Application memory:** comparing with the same metric (resident memory seen from the host), KVM's QEMU RSS minus QEMU's own part is about 920 MiB, about 2.7× native (343.7 MiB) (default allocator).

- **The cause appears to be the allocator's rounding to pages.** binary buddy's `malloc` goes through `uk_malloc_ifpages` (`lib/ukalloc/alloc.c`), which adds a 16-byte header and then rounds up to a page. Even the smallest request uses at least 4 KiB
  - speedtest1 holds up to 217 thousand allocations at once, so this comes to at least about 850 MiB (the peak in allocation count and the peak in memory are not necessarily at the same time)
  - We confirmed in the source that the allocator statistics count in pages. The MEMSYS5 value, peak − boot-time allocations = 262,129 pages, matches exactly
- It is also one cause of the time gap. With the PMU, cache misses are 2–3× native (§3), and replacing the allocator with TLSF shortened the time by 9–11% (§4)

**MEMSYS5:** speedtest1 (SQLite) takes the 1 GiB of `--heap` in one go at the start. Unikraft's allocator counts the amount taken as is. The RSS of Linux and of the KVM host counts only the pages touched.

**Memory of the OS itself:** Unikraft (about 3.1 MiB) is about 1/140 (two orders of magnitude smaller) of Raspberry Pi OS at idle (426–437 MiB).

- The comparison is against the full Raspberry Pi OS including the desktop; a minimal Linux would be smaller
- MemTotal − MemAvailable does not include fixed reservations such as the kernel itself. MemTotal is 8,050 MiB, about 126 MiB less than the 8,176 MiB of `mem=`

**From time initialization to main:** about the same on KVM and bare metal, 1.5–1.6 ms (native was not measured).

- This interval runs from the zero point of `ukplat_monotonic_clock()` (`ukplat_time_init()`) to main. It does not include allocator initialization or boot steps before that
- In the builds that print the boot log, bare metal took 216 ms and KVM 33–44 ms. So almost all of that difference was waiting for the boot log output (about 4.9 KB)

**Records** are in `rpi-baremetal-port/evidence/`.

- `resource-3way-20261024-*.txt`, and the quiet builds' `bench-3way-20261024-1231-kvm.txt` and `-1235-baremetal.txt`
- Native max RSS was taken with Python's `getrusage` (RUSAGE_CHILDREN, KiB), because the Pi has no GNU time
- Unikraft's "peak memory" is the amount counted by the allocator, including rounding to pages. It does not include the image, page tables or the allocator's management data

### 2.1 Boot stages, and the default allocator (2026-11-03)

**Aim.** Find where the boot spends its time, and which stages can be shortened.

**Means.** The Pi 5's UART0 (GPIO 14/15) carries both the Linux console and the bare-metal output (`rpi-net-port/rpiuart0.c`). A separate device on the UART reads it and stamps each line with its own clock (`rpi-baremetal-port/uart-stamp.py`, `boottime-run.sh`), so one clock covers Linux's reboot line → Unikraft's first line → main → the end → the login prompt of the Linux that comes back. rpiuart0.c also prints the generic counter in its first line, which gives the time the counter read 0. The images are `rpi-boottime` in `rpi-net-port` (`rpi-irq` plus UART0, reboots after 10 s, TLSF without clearing) and `rpi-boottime-zero` (with clearing), run alternately twice each (`rpi-baremetal-port/evidence/boottime-20261103-0547.txt`; every UART line is in `-uart.txt`, with the MAC and the like masked).

| Stage (s) | Without clearing | With clearing |
|---|---|---|
| Linux reboot line → counter 0 | 6.06, 6.29 | 6.26, 6.31 |
| Counter 0 → Unikraft clock 0 (`ukplat_time_init`) | 0.544, 0.545 | 1.783, 1.785 |
| Unikraft clock 0 → main | 4.81, 4.91 | 4.81, 4.91 |
| main → end (10 s of serving) | 10.02 | 10.02 |
| End → login of the Linux that comes back | 25.65, 26.16 | 24.53, 24.64 |

**Results and conclusions.**
- Without clearing, counter 0 to Unikraft clock 0 is 1.24 s shorter (second row), the same as the difference in the counter at main on 2026-10-29 (1.26 s, §4.3)
- Of the 4.8–4.9 s from Unikraft clock 0 to main, 3.1 s is waiting for the Ethernet link (`rp1gem: link up after 3101 ms`) and about 1 s is DHCP (UART lines). These two are next: a fixed IP address removes the DHCP part, and the link wait can overlap the rest of the initialisation. Both are tried below
- The firmware stage is the longest (6.1–6.3 s). When the counter starts counting from 0 has not been checked, so read this only as "from Linux's reboot line to counter 0". Shortening it needs changes to config.txt or the EEPROM settings, which were not changed here
- The Linux that comes back boots with `quiet`, so it prints no kernel lines and its firmware and kernel stages cannot be separated

**Shortening DHCP and the link wait (2026-11-03).** The two above were tried. `rpi-boottime` of `rpi-net-port` (DHCP), `rpi-boottime-static` with a fixed address (`APPRPINET_RP1GEM_IPV4`), and `rpi-boottime-static-async`, which also does not wait for the link (`APPRPINET_RP1GEM_LINK_ASYNC`, added to rp1gem.c), ran alternately twice each (`rpi-baremetal-port/evidence/boottime-20261103-1417.txt`; the link time is that of the UART line `rp1gem: link up`).

| From Unikraft clock 0 (s) | To main | To link up |
|---|---|---|
| DHCP (default) | 5.41, 6.21 | 4.05, 3.35 |
| Fixed address | 3.88, 3.78 | 3.55, 3.45 |
| Fixed address, no wait for the link | 0.68, 0.68 | 3.41, 3.61 |

- A fixed address makes main 1.5–2.4 s earlier (the DHCP part)
- Not waiting for the link starts main about 3.1 s earlier still (0.68 s), so the app's initialisation overlaps the link negotiation. The server can answer once the link is up (about 3.4–3.6 s); what remains is the PHY's autonegotiation itself. Frames sent before the link are lost, so with DHCP it would wait for DHCP's retransmission; it is not in the default configurations
- The firmware stage (about 6.3 s) and the Linux that comes back (about 24–26 s) do not change

**The default allocator is now TLSF without clearing (2026-11-03).** `rpi`, `qemu-virt`, `fc` and `vz` of `rpi-sqlite-port`, `rpi`, `rpi-irq`, `qemu-virt`, `fc` and `vz` of `rpi-net-port`, and `rpi`, `qemu-virt` and `rpi-demo` of `rpi-nginx-port` now use TLSF without clearing at boot (`TLSF_NO_AREA_ZERO`). The binary buddy versions are kept as `<name>-buddy`; reproducing the earlier records and comparing with binary buddy (`speedtest-runs.sh`, `aligned-recheck.sh`, `mac-vz-port/bench-m1.sh`) use those. No code that assumes fresh allocations are zero was found in the SQLite and nginx configurations (§4.8); the small server adds only the `rpi-net-port` drivers, whose allocation calls were read in §4.8 too, and `heapspread.c` writes every entry of the page tables it allocates. SQLite, the small server and nginx ran on QEMU and VZ on the Mac, the small server on Firecracker on the Pi, and nginx on Pi bare metal (wrk client pi5b). speedtest1 size 400 on the Pi's KVM, alternately twice each (builds with output, `-m 3G`, `rpi-baremetal-port/evidence/tlsf-default-kvm-20261103-0542.txt`): QEMU's peak memory went from 980 MiB to 413 MiB and the time from 28.16 s to 24.78 s.

### 2.2 Resource use of the four ported apps (2026-11-03 and 04)

(Note of 2026-11-06: the PSH fix and AMP change neither memory use nor the image, so the memory and program-size values stand. CPU time is also in the latest comparison (`rpi-baremetal-port/evidence/apps3way-amp-20261106-1343.txt`); native's process CPU time is 2–17% shorter after a bulk transmit from the Pi (dnsmasq aside) (§1.7). Note of 2026-11-09: with the dentry cache as the default the apps' memory changes by too little to measure; Note of 2026-11-12: the small server's memory values come from a build without lwIP's limit on TIME_WAIT connections (`LWIP_TCP_TIMEWAIT_MAX=64`, the default from midday on 2026-11-03) and include the about 6,000 connections of the reconnecting test that stayed until the end (about 1.4 MiB). With the current default build they are 2.60–2.64 MiB on KVM and 1.21 MiB on bare metal (§2.5).)

QEMU's resident memory, the CPU time and the time from a reboot to answering were measured in the same run as §1.4 (2026-11-04, the run with matched conditions). The program size and the app memory are from the 2026-11-03 run. On Unikraft, the app's memory is the peak of the use counted by TLSF itself, as an increment from the start of main (for the servers, from when the runner thread was created), from the builds with statistics (`evidence/apps3way-stats-20261103-0947.txt`; the small server on KVM in `apps3way-net-extra-20261103-1006.txt`). Native is the peak resident memory of the process (VmHWM; for SQLite the max RSS from getrusage).

| Item | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| App memory: SQLite | 343.7 MiB | 349.3 MiB | 349.3 MiB |
| 〃 small server | 0.70 MiB | 3.86 MiB (note) | 2.61 MiB |
| 〃 nginx | 2.50 MiB | 10.48 MiB | 9.65 MiB |
| 〃 Redis | 4.81 MiB | 14.93 MiB | 14.89 MiB |
| QEMU's peak resident memory, seen from the host | — | SQLite 413–414 MiB (`-m 3G`), small server 66.8, nginx 79.8, Redis 82.3 MiB (`-m 512M`) | — |
| Program size in memory (text + data + bss): SQLite | 1.03 MiB + dynamically linked glibc | 2.61 MiB (including the OS) | 2.66 MiB |
| 〃 small server | 0.67 MiB (static) | 1.98 MiB | 11.89 MiB |
| 〃 nginx | 1.81 MiB (static) | 3.72 MiB | 11.71 MiB |
| 〃 Redis | 3.08 MiB (static) | 4.32 MiB | 12.32 MiB |
| CPU time during the client run (s): small server | server 6.20, whole Pi 7.99 | QEMU 17.19, whole Pi 17.82 | cannot be measured |
| 〃 nginx | 10.32, 11.83 | 24.30, 24.93 | cannot be measured |
| 〃 Redis | 5.39, 6.09 | 17.74, 18.20 | cannot be measured |
| From the reboot order to answering | — | — | 22–42 s (stages in §2.1) |

Note: on KVM the small server reported that peak and use differed at main (a peak from the boot is still recorded), so this peak may include the boot. Both small-server values are from a build without the TIME_WAIT limit (§2.5). nginx on KVM is the value of the line at 40 s (the last line read) of the build that ends after 90 s; the 1 MiB test, which uses the most memory, had finished before it.

**Reading.**
- **SQLite's memory is about the same on all three (Unikraft 1.6% more than native),** the effect of switching the allocator to TLSF (§4)
- **The servers' memory looks 3–6 times native on Unikraft (1.7–4.2 times with the small server's value of the current default build, §2.5), but different things are counted.** TLSF counts what is allocated (including thread stacks and lwIP's buffers); native resident memory counts only touched pages, and the socket buffers are in the kernel and not counted. Both are a few MiB to 15 MiB
- **KVM adds QEMU's resident memory (67–82 MiB) and CPU time (2.4–3.3 times native).** The CPU time includes the host polling after the guest waits (`halt_poll_ns`) (rpi-nginx-port §7)
- **Native's server CPU time includes part of the interrupt work done on the same core.** This kernel does not count interrupt time separately (no `CONFIG_IRQ_TIME_ACCOUNTING`), so interrupt work that arrives while the server is running is counted as the server's time. Compared with the run before the conditions were matched (interrupt work on core 0), the server's CPU time was 33–55% higher (small server 4.11 → 6.20, nginx 6.67 → 10.32, Redis 4.05 → 5.39 s). The tests run for a fixed time, so the CPU time also includes the difference in the number of requests served
- **The bare-metal images are larger because the RP1 Ethernet driver keeps its buffers in the BSS** (the BSS is about 8.0 MiB larger, 4.25 MiB of it the driver's buffers, §2.3; the whole program of the small server is 9.9 MiB larger); KVM's virtio-net takes the same from the allocator
- Bare metal takes one core and the other three are stopped, so its CPU time cannot be measured from outside

### 2.3 Resource use of the four newly ported apps (2026-11-04)

(Note of 2026-11-06: the PSH fix and AMP change neither memory use nor the image, so the memory and program-size values stand. CPU time is also in the latest comparison (`rpi-baremetal-port/evidence/apps3way-amp-20261106-1343.txt`); native's process CPU time is 2–17% shorter after a bulk transmit from the Pi (dnsmasq aside) (§1.7). Note of 2026-11-09: with the dentry cache as the default the apps' memory changes by too little to measure; Note of 2026-11-12: the small server's memory values come from a build without lwIP's limit on TIME_WAIT connections (`LWIP_TCP_TIMEWAIT_MAX=64`, the default from midday on 2026-11-03) and include the about 6,000 connections of the reconnecting test that stayed until the end (about 1.4 MiB). With the current default build they are 2.60–2.64 MiB on KVM and 1.21 MiB on bare metal (§2.5).)

Measured as §2.2. Native peak resident memory, QEMU's resident memory and CPU time, and the time from the reboot order to an answer are from the run of §1.5 (2026-11-04 16:40–17:59, the run with matched conditions, mean of 3). The Unikraft app memory is TLSF's own count of the peak use, read in a build with statistics as the increase from the time the runner thread was created (`evidence/apps3way-apps4-stats-20261104-0937.txt`, one run each). On bare metal the value is from the result table at the end of the 120 s, and on KVM from the line printed when the guest ended after 90 s, both after the client tests.

- The KVM values were measured again with `WAIT_EXIT=1` added to `run-kvm.sh`, which waits for the guest to end by itself (`../rpi-<app>-port/evidence/kvm-20261104-095*.txt`). The first runs stopped QEMU as soon as the client tests ended, before the last lines were printed
- lighttpd points stdin and stdout at /dev/null during start-up (`server.c`), so the statistics lines after that were lost. runner.c now takes a copy of stdout before main and writes there. The rerun used another client machine (Debian 13, wired, wrk 4.1.0 from the Debian package; `rpi-lighttpd-port/evidence/kvm-20261104-1135.txt`). Its req/s are not compared with §1.5
- Between the two sets of runs (2026-11-04 9:20–9:37) the client machine stopped answering; the statistics runs of that time had no client load except memcached on KVM, so they are neither used in the table nor kept

| Item | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| App memory: memcached | 2.94 MiB | 3.90 MiB | 3.86 MiB (note) |
| 〃 lighttpd | 1.33 MiB | 0.35 MiB (note) | 0.29 MiB (note) |
| 〃 HAProxy | 4.16 MiB | 2.27 MiB (note) | 2.21 MiB (note) |
| 〃 dnsmasq | 1.17 MiB | 0.26 MiB | 0.26 MiB |
| Peak resident memory of QEMU seen from the host (`-m 512M`) | — | memcached 67.7, lighttpd 64.7, HAProxy 70.3, dnsmasq 64.3 MiB | — |
| Program size in memory (text + data + bss): memcached | 1.32 MiB (static) | 2.35 MiB (with the OS) | 10.35 MiB |
| 〃 lighttpd | 1.15 MiB | 2.21 MiB | 10.20 MiB |
| 〃 HAProxy | 3.46 MiB | 4.87 MiB | 12.87 MiB |
| 〃 dnsmasq | 1.06 MiB | 2.12 MiB | 10.10 MiB |
| CPU time during the client tests (s): memcached | server 3.11, whole Pi 3.54 | QEMU 5.80, whole Pi 6.07 | not measurable |
| 〃 lighttpd | 7.35, 8.64 | 12.51, 13.06 | not measurable |
| 〃 HAProxy | 3.81, 4.63 | 9.10, 9.40 | not measurable |
| 〃 dnsmasq | 0.01, 0.09 | 0.21, 0.33 | not measurable |
| From the reboot order to an answer | — | — | memcached 31 (26–34), lighttpd 35 (32–38), HAProxy 25 (24–28), dnsmasq 29 (22–34) s |

Note: at the time the runner thread was created, TLSF's peak and use differed (a peak from start-up remains), so this peak may include start-up (as for the small server in §2.2). memcached on KVM and dnsmasq show no such mark.

**Reading.**
- **The app memory is about the same on the two Unikraft environments, and 0.2–1.3 times native.** Unlike the four apps of §2.2 (Unikraft 3–6 times native), lighttpd, HAProxy and dnsmasq are smaller on Unikraft. As in §2.2 the counts differ (TLSF counts what is allocated; native resident memory counts touched pages, including the touched part of the statically linked program), so the sizes cannot be ranked. All are between a few hundred KiB and 4 MiB
- **memcached ran with `-m 64` (cache up to 64 MiB), but the client uses one key, so it stayed under 4 MiB everywhere.**
- **KVM adds QEMU's resident memory (64–70 MiB).** The CPU time is 1.7–2.4 times native for lighttpd and HAProxy, and 1.9 times for memcached. Native's CPU time includes part of the interrupt work done on the same core (§2.2)
- **The bare-metal programs have a BSS about 8.0 MiB larger than KVM's** (8,770,160 and 369,264 bytes for dnsmasq). 4.25 MiB of it are the RP1 Ethernet driver's buffers (receive `rx_buf` 2 MiB, the non-cacheable area `nc_area` 2 MiB, transmit `tx_buf` 256 KiB); the rest was not broken down. KVM's virtio-net takes the same from the allocator

### 2.4 The dentry cache and memory use (2026-11-09)

The aim is to find whether making the dentry cache the default (patch 29, 64 entries by default since 2026-11-08, `rpi-nginx-port` §13–§16) changes the apps' memory values of §2.2–§2.3. The cache keeps up to 64 dentries no longer referenced, with their vnodes, so memory grows by that much.

As the means, the statistics builds used in §2.2 and §2.3 (SQLite and the seven servers, KVM and bare metal) were rebuilt from the current tree, and the cache at 64 (the default) and at 0 (with `*-nodcache` defconfigs added) were run once each, alternating per app (`rpi-baremetal-port/apps-3way.sh dcache-stats`, `rpi-baremetal-port/evidence/apps3way-dcache-stats-20261109-0639.txt`, the ports' logs `evidence/*-20261109-06*.txt` and `*-20261109-07*.txt`). Bare metal booted with `force_turbo=1`. The values read are TLSF's own peak of use (as in §2.2, the increase since main or since the runner's thread was created) and the use on the last line. On bare metal the last line comes after the client's measurements (the end of the 120 s); on KVM it is at the end of the 90 s (nginx at 40 s and Redis at 30 s, the last lines that could be read).

Results (both "64 / 0"; the bracket is the difference in use, 64 − 0):

| App | KVM peak (MiB) | KVM use at the last line (KiB) | Bare-metal peak (MiB) | Bare-metal use at the last line (KiB) |
|---|---|---|---|---|
| Small server | 2.63 / 2.60 | 50.0 / 29.2 (+20.7) | 1.21 / 1.21 | 16.8 / 16.8 (+0.0) |
| nginx | 11.57 / 10.32 | 302.2 / 292.4 (+9.9) | 9.61 / 9.92 | 302.2 / 301.0 (+1.3) |
| Redis | 14.94 / 14.94 | 15,107.0 / 15,107.2 (−0.3) | 14.89 / 14.89 | 14,934.9 / 14,934.8 (+0.1) |
| memcached | 3.90 / 3.91 | 3,871.4 / 3,871.4 (+0.0) | 3.86 / 3.85 | 3,871.6 / 3,871.2 (+0.4) |
| lighttpd | 0.40 / 0.39 | 185.1 / 189.7 (−4.6) | 0.30 / 0.29 | 189.4 / 189.4 (+0.0) |
| HAProxy | 2.27 / 2.28 | 2,161.6 / 2,149.1 (+12.6) | 2.21 / 2.22 | 2,136.9 / 2,153.4 (−16.5) |
| dnsmasq | 0.26 / 0.27 | 259.3 / 258.5 (+0.8) | 0.26 / 0.26 | 259.2 / 258.5 (+0.8) |

SQLite (speedtest1) peaked at 366,314,336 bytes on KVM and 366,314,272 bytes on bare metal (349.3 MiB), the same to the byte with 64 and 0; the difference from 2026-11-03 (KVM 366,314,496 bytes, bare metal 366,314,272 bytes) is 160 bytes or less.

*Reading.*
- **The memory the cache adds is too small to measure.** On bare metal the difference in use at the last line is +1.3 KiB for nginx, which opens files, +0.8 KiB for dnsmasq and 0 for lighttpd; for Redis, memcached and the small server it is 0.4 KiB or less. HAProxy is +12.6 KiB on KVM and −16.5 KiB on bare metal, with no common sign; it reflects the connection buffers in use at that moment. The differences on KVM (−4.6 to +20.7 KiB) have no common sign either
- **The differences in peak are run-to-run variation, not the cache.** nginx's peak is set during the 1 MiB × 8 measurement and varies with the amount of data being sent at that time. On KVM 64 is 1.25 MiB higher, on bare metal 0 is 0.31 MiB higher. In both runs the use before and after the 1 MiB measurement was about 0.3 MiB
- **The tables of §2.2 and §2.3 need no change for the cache.** The peaks of nginx, Redis, memcached, HAProxy, dnsmasq and SQLite equal the tables' values or lie within the variation above. lighttpd on KVM is a little higher (0.35 → 0.39–0.40 MiB), but the same with 64 and 0, so not the cache. Running the 2026-11-04 image and the current one alternately, 3 times each with the same client, gave peaks of 0.36–0.41 MiB and 0.37–0.41 MiB, which overlap (2026-11-12, `rpi-lighttpd-port/evidence/kvm-stats-ab-20261112-0522.txt`): run-to-run variation, set during the 8-connection test
- **The small server's peak was lower than in the table of §2.2** (KVM 3.86 → 2.60–2.63 MiB, bare metal 2.61 → 1.21 MiB). It is the same with 64 and 0, so it is not the cache. What differs from 2026-11-03 is the image (lwIP's PSH fix and the GEM's AMP became defaults) and the client's load (the connections counted on bare metal, `net_conn`, rose from 6,108 to 44,275). On examination, the 2026-11-03 statistics build had no TIME_WAIT limit, and both the difference in peak and the difference in connections come from that (§2.5)

### 2.5 The small server's memory and TIME_WAIT connections (2026-11-12)

The aim is to find why the small server's peak memory in the run of §2.4 (2026-11-09) was lower than in the table of §2.2 (2026-11-03) (KVM 3.86 → 2.60–2.63 MiB, bare metal 2.61 → 1.21 MiB).

The 2026-11-03 statistics builds were made (09:47–10:06) before lwIP's limit on TIME_WAIT connections (`LWIP_TCP_TIMEWAIT_MAX=64`, `rpi-baremetal-port/patches-lwip/0004`) became the default at midday that day, and had no limit. At 10:08 the same day, builds with the limit (`*-tw64`) were tried separately (`rpi-baremetal-port/evidence/apps3way-net-extra-20261103-1006.txt`). Without the limit lwIP keeps closed connections in TIME_WAIT for 2 MSL (120 s), so every connection of the reconnecting test stays until the end of the run. In the 2026-11-03 run, too, the use at the end was large, 1.30–1.42 MiB.

As the means, the current statistics builds with only the limit removed (`rpi-net-port/defconfigs/qemu-virt-stats-notw`, `rpi-irq-stats-notw`) were made and run once each, right after the current builds (`rpi-baremetal-port/apps-3way.sh notw-stats`, `rpi-baremetal-port/evidence/apps3way-notw-stats-20261112-0508.txt` (KVM) and `-0517.txt` (bare metal, `force_turbo=1`), client pi5b).

| Environment and build | Reconnecting test (req/s) | Connections counted | Peak (MiB) | Use at the end (KiB) |
|---|---|---|---|---|
| KVM, with the limit (current default) | 2,578 | 20,904 | 2.64 | 33.4 |
| KVM, without the limit | 706 | 5,742 | 3.96 | 1,400.1 |
| KVM, 2026-11-03 (without the limit) | 688 | 5,530 | 3.86 | 1,327.8 |
| Bare metal, with the limit (current default) | 5,428 | 43,989 | 1.21 | 16.8 |
| Bare metal, without the limit | 743 | 5,967 | 2.58 | 1,415.1 |
| Bare metal, 2026-11-03 (without the limit) | 751 | 6,108 | 2.61 | 1,450.9 |

*Reading.*
- **Without the limit the values return to those of 2026-11-03.** The reconnecting rate, the number of connections, the peak and the use at the end are all within 6% of the 2026-11-03 run. So the difference from the table of §2.2 comes from the TIME_WAIT limit, not from the PSH fix, AMP or the client's load
- **The difference in peak is the TIME_WAIT connections left.** The peak without the limit minus the peak with it (KVM 1.33 MiB, bare metal 1.37 MiB) is about the same as the use at the end without the limit (1.37–1.38 MiB). The reconnecting test comes before the 256 MiB send and receive, so the peak is set after the TIME_WAIT connections have piled up and they sit on top of it. Dividing the difference in use at the end (without − with the limit) by the connections counted less the 64 of the limit gives about 240 bytes per connection (KVM 246, bare metal 243)
- **The rise in connections from 6,108 to 44,275 also comes from the limit.** Without it the reconnecting test drops to about 0.2× native (§1.4), so that test makes fewer connections
- **With the current default build the small server of the table in §2.2 is 2.60–2.64 MiB on KVM and 1.21 MiB on bare metal** (§2.4 and the three runs above). The table keeps its values as a record, with a note added
- The 2026-11-06 notes of §2.2 and §2.3, that the PSH fix and AMP do not change memory use, agree with the results above

## 3. Diagnosing the causes (PMU, 2026-10-24)

Around speedtest1's main, we counted PMU cycles and 12 kinds of events on all three.

- **Unikraft:** `include/pmucount.h`. Counted with the quiet builds
- **Native:** `pmurun.c` (`perf_event_open`, user and kernel)

**Why size 20:** KVM's virtual PMU is PMUv3p1, overflows at 32 bits, and does not handle CHAIN linking either. So we used an amount whose instruction count does not exceed 2³² (size 20, about 0.5 s native).

- Bare metal uses CHAIN for 64 bits, so it does not overflow. KVM's instruction count is almost proportional to size (7.24, 15.31 and 32.52 × 10⁸ at size 5, 10 and 20; 2.12× and 2.12× per doubling, slightly superlinear), and it matched bare metal within 0.1%, so it is counted correctly (`pmu-3way-20261024-1423-extra.txt`)
- **Limits of size 20.** The bare metal vs KVM gap appears in the same direction as at size 400 (+0.9%, +4.6%), but with a different magnitude: +0.7% and +1.0% in time, +2.3% and +2.1% in cycles. KVM counts cycles only while the guest runs, so the ratio to KVM comes out larger than the time gap (all of KVM's event counts are also the guest's share only). The working set at size 20 is also much smaller than at size 400, so conclusions about caches and TLBs do not carry over directly to size 400
- **Counted interval.** Unikraft counts only inside speedtest1's main; native counts from exec to exit (including the loader, initialization, page faults, and the kernel zeroing pages). This difference inflates the native counts, so the ratio to native is understated

Each value is the average of 2 runs for native and KVM and 1 run for bare metal (the cycle row is the average of all runs of all 4 sets). For native frontend stalls, the first run (105.6 M) was an outlier, so we used the average of 4 re-measured runs (default 80.7 M, MEMSYS5 85.5 M).

| Event (default allocator) | Native | KVM | Bare metal | Bare metal / native | Bare metal / KVM |
|---|---|---|---|---|---|
| Cycles | 1,172 M | 1,738 M | 1,778 M | 1.52 | 1.02 |
| Instructions | 2,558 M | 3,252 M | 3,256 M | **1.27** | 1.00 |
| IPC | 2.18 | 1.87 | 1.83 | | |
| L1D misses | 8.9 M | 17.3 M | 18.2 M | 2.04 | 1.05 |
| L2 misses | 1.81 M | 3.68 M | 3.90 M | 2.16 | 1.06 |
| L3 misses | 1.06 M | 3.07 M | 3.01 M | 2.84 | 0.98 |
| L1D TLB misses | 520 k | 1,303 k | **0.05 k** | 0.00 | 0.00 |
| Data TLB page walks | 5.5 k | **134.5 k** | **0.03 k** | 0.01 | 0.00 |
| L1I misses | 1.34 M | 1.95 M | 1.27 M | 0.95 | 0.65 |
| Branch mispredictions | 7.7 M | 13.7 M | 13.9 M | **1.80** | 1.01 |
| Frontend stalls | 81 M | 82 M | 99 M | 1.23 | **1.21** |
| Backend stalls | 168 M | 432 M | 450 M | **2.68** | 1.04 |

| Event (MEMSYS5) | Native | KVM | Bare metal | Bare metal / native | Bare metal / KVM |
|---|---|---|---|---|---|
| Cycles | 1,233 M | 1,618 M | 1,652 M | 1.34 | 1.02 |
| Instructions | 2,530 M | 3,231 M | 3,231 M | **1.28** | 1.00 |
| L1D misses | 14.6 M | 14.3 M | 14.6 M | 1.00 | 1.02 |
| L2 misses | 2.90 M | 2.76 M | 2.66 M | 0.91 | 0.96 |
| Data TLB page walks | 8.4 k | 6.0 k | 0.01 k | 0.00 | 0.00 |
| Branch mispredictions | 8.0 M | 13.7 M | 13.7 M | **1.71** | 1.00 |
| Frontend stalls | 85 M | 83 M | 103 M | 1.20 | **1.24** |
| Backend stalls | 227 M | 320 M | 335 M | 1.48 | 1.05 |

**What can be read from this (all inferences from counted values, not identification of causes):**

1. **The instruction count accounts for a large part of the gap to native.** The Unikraft side (including musl and the build conditions) executes 27–28% more instructions for the same work, and branch mispredictions are also 1.7–1.8×.
   - Splitting the cycle gap into instruction count and IPC (logarithmically), the instruction count share is roughly 60% with the default and a little over 80% with MEMSYS5. The rest with the default is the IPC difference (2.18 vs 1.83)
   - Switching the allocator to MEMSYS5 does not change the instruction count. So candidates lie outside the allocator (how musl's memcpy and the like are built, the system call layer, and so on). Finding which functions requires PMU sampling
2. **With the default allocator (`uk_malloc_ifpages` on top of binary buddy), cache misses and memory waits are large.**
   - L1D, L2 and L3 misses are 2–2.8× native, and backend stalls 2.7×
   - MEMSYS5 vs MEMSYS5, cache misses are the same as native. The native side also gets more misses with MEMSYS5 (8.9 M → 14.6 M), so this is not "Unikraft returning to native levels"
   - It matches the view in §2 that "small allocations are scattered one per page"
   - On KVM, data TLB page walks rise to about 25× native. The cost of the stage 2 mapping appears to add on top of the scattered pages
3. **Why bare metal is slower than KVM has not been identified.**
   - Bare metal's TLB misses are almost 0 (likely because it maps with large blocks). L1I misses are also fewer than KVM
   - It is still slower, and stalls increase both in the frontend (+21–24%) and the backend (+4–5%). In absolute terms both are about the same (+17 M each with the default), and L1D and L2 misses are also +5% and +6% with the default
   - KVM's events and cycles are the guest's share only, so every difference from bare metal must be discounted by the time spent in the host
   - Candidates are CPU implementation-defined control registers (which the firmware and Linux/KVM may set and bare-metal Unikraft may not), instruction and data prefetch settings, and memory placement. None have been verified
- Records are `rpi-baremetal-port/evidence/pmu-3way-20261024-*.txt`. The bare-metal PMU images were built before adding the overflow marker (`pmu_ovf`) and the fix to `--pmu=` parsing. The counting method is unchanged

## 4. Replacing the allocator with TLSF (2026-10-24)

We had `malloc` handled by Unikraft's official external library `unikraft/lib-tlsf` (TLSF 2.4.6).

- We applied two patches from `rpi-sqlite-port/patches-tlsf/`.
  - 0001: pass the second and later memory regions
  - 0002: TLSF 2.4.6 cannot handle chunks of 1 GiB or more (MAX_FLI = 30), so regions are passed in 512 MiB pieces with 4 KiB gaps. Without it, KVM with `-m 2G` or more crashed by dereferencing address 0. The limit for a single allocation becomes just under 512 MiB, so it cannot be combined with MEMSYS5's `--heap` 1 GiB. After the measurement, we added a lower bound (4 KiB) so that tiny leftovers are not passed. Behavior does not change for page-sized regions
- We used lib-tlsf commit 8f00ced (2023-10-20). At build time it fetches the TLSF source `TLSF-2.4.6.tbz2` from the author's site (http). lib-tlsf does not check a hash, so check the sha256 of the fetched file (`43fa1f8e468d39723616b2954dc35c4cc7860fcb05565906fbe6887423a18c74`) yourself

| speedtest1 size 400 (quiet build) | KVM | Bare metal |
|---|---|---|
| binary buddy (§1.2) | 28.05 s (1.41× native 19.88 s) | 28.31 s (1.42×) |
| **TLSF** | **24.85 s (1.25×, −11.4%)** | **25.66 s (1.29×, −9.4%)** |
| MEMSYS5 (allocator taken out of the path, §1.2) | 26.47 s (1.33× with the same denominator. 1.24× against native MEMSYS5 21.37 s) | 27.70 s (1.39×. 1.30× likewise) |

The denominator of the ratios is native with the default allocator (19.88 s), except for the second half of the MEMSYS5 parentheses.

| Guest memory at which speedtest1 runs (KVM, 64 MiB steps, 1 run per point) | Runs | Does not run (`SQL error: out of memory`) |
|---|---|---|
| binary buddy | 960 MiB | 896 MiB |
| **TLSF** | **384 MiB** | 320 MiB |
| (Reference) native max RSS | 343.7 MiB | |

- **TLSF greatly improves both time and memory.**
  - Time is 9–11% shorter, and a further 6–7% faster than taking the allocator out of the path with MEMSYS5
  - The guest memory needed to run is 40% of binary buddy's. It measures something different from native resident memory (343.7 MiB) (the whole guest RAM vs a process's resident memory), so it is reference only
  - This is strong evidence that Unikraft's default allocator (`uk_malloc_ifpages` on top of binary buddy) loses heavily in both time and memory
- **The gap to native shrinks to 1.25–1.29× but remains.** Since the instruction count did not change with MEMSYS5, the instruction count gap (§3) is expected to remain with TLSF too. We later counted it in §4.3: from 32.67 × 10⁸ with binary buddy to 31.51 × 10⁸ with TLSF + assembly versions (−3.5%)
- **The bare metal vs KVM gap remains with TLSF too** (bare metal 3.3% slower)
- **TLSF memory consumption.** With TLSF's own statistics (`TLSF_STATISTIC`, `APPRPISQLITE_TLSFSTATS`), peak usage during speedtest1 (increase from the point of entering main, including block management data) was **349.3 MiB** (366,314,336 bytes, 2 runs on KVM, same value). This is about the same as native max RSS (343.7 MiB) and a little under 40% of binary buddy (917.6 MiB). However, the three use different yardsticks. The TLSF value is the increase from main (including block management data, excluding boot-time usage); native max RSS is the whole process (including text, stack and libc); the binary buddy value is the maximum of the allocator statistics (`IFSTATS`) (including boot-time usage, 962,220,032 bytes). We could not measure it any other way.
  - The allocator statistics (`IFSTATS`) do not count on TLSF's `malloc` path and read 0
  - TLSF 2.4.6's usage counter subtracts each time an extra region is added, so it is negative (an unsigned wrapped-around value) right after boot. So we read it as the increase from the value at entry to main
  - The peak record is also updated with an unsigned comparison, so this reading is correct only when the first allocation comes after all regions have been added (Unikraft's boot path). We check that the peak record equals the usage at entry to main and print a warning if not. We confirmed no warning appears on the second run (`-1552-`)
  - QEMU's resident memory as seen from the host became almost all of the guest RAM (3.06 GiB with a 3 GiB setting). This is because TLSF 2.4.6's `add_new_area()` fills the whole region it is given with 0 at boot (`memset(area, 0, area_size)` in `tlsf.c`). With patch 0002, everything except the first 512 MiB goes through this function, so almost all RAM is touched at boot. This zero-filling takes boot time (about 7.5 GiB on bare metal), but it is before time initialization, so it is not included in main_ns
  - So we compared by "guest memory at which it runs". The true minimum lies between 320 and 384 MiB for TLSF and between 896 and 960 MiB for binary buddy. The reason for failure was checked once each with the logging builds (both `SQL error: out of memory`). The procedure is `minmem-kvm.sh`
- Records are `rpi-baremetal-port/evidence/alloc-3way-20261024-*.txt` (TLSF's own statistics are `-1531-tlsfstats-kvm.txt` and `-1552-tlsfstats-kvm.txt`)

### 4.1 Per-test differences (2026-10-24)

We compared speedtest1's per-test times on native, KVM (binary buddy, configuration `qemu-virt`) and KVM (TLSF, configuration `qemu-virt-tlsf`), 2 runs each (output builds, values are the average of 2 runs, `pertest-20261024-1500.txt`). The table below picks out characteristic tests from the 32.

| Test | Native | binary buddy | TLSF | buddy / native | TLSF / native |
|---|---|---|---|---|---|
| 150 CREATE INDEX five times | 0.775 s | 1.816 s | 1.044 s | **2.34** | 1.35 |
| 290 Refill two tables using REPLACE | 1.250 s | 2.005 s | 1.774 s | 1.60 | 1.42 |
| 980 PRAGMA integrity_check | 1.631 s | 2.340 s | 2.030 s | 1.44 | 1.24 |
| 142 10 SELECTS w/ORDER BY, unindexed | 1.146 s | 1.672 s | 1.200 s | 1.46 | **1.05** |
| 520 280000 SELECT DISTINCT | 0.321 s | 0.583 s | 0.510 s | 1.82 | 1.59 |
| 990 ANALYZE | 0.119 s | 0.201 s | 0.199 s | 1.68 | **1.67** |
| Total (32 tests) | 19.86 s | 28.19 s | 24.81 s | 1.42 | 1.25 |

- **binary buddy's loss is largest for CREATE INDEX (2.34×).** ORDER BY (142) has a smaller ratio to native (1.46) than 520, 990, 190 and others, but shrinks the most with TLSF (from 1.46× to 1.05×). Both are sorts and shrink greatly with TLSF, so the gap appears to arise from the many allocations during sorting (the number of allocations was not counted)
- **Even with TLSF, a gap remains broadly across many tests.** TLSF's ratio to native is 1.05–1.67, and 28 of the 32 tests are within 1.1–1.6. This suggested a difference in common components (basic functions such as memcpy) rather than in a specific operation (§4.2)

### 4.2 Switching musl's memcpy and memset to the assembly versions (2026-10-24)

**Finding:** Unikraft's lib-musl built memcpy and memset on arm64 from the generic C versions (`src/string/memcpy.c`). musl itself has aarch64 assembly versions (`src/string/aarch64/memcpy.S`, `memset.S`), but they were not used. The assembly versions are Arm's optimized routines. memcpy uses only general-purpose registers, and memset uses SIMD (q registers) and `DC ZVA`.

**Change:** the setting `CONFIG_LIBMUSL_AARCH64_ASM_STRING` lets the assembly versions be selected (`rpi-baremetal-port/patches-musl/0001-aarch64-asm-memcpy-memset.patch`, applied to the lib-musl copied by setup-workdir.sh). memmove stays in C. memset uses SIMD, so this setting requires FPSIMD (lib-musl selects FPSIMD on arm64).

| speedtest1 size 400 (quiet build) | KVM | Bare metal |
|---|---|---|
| binary buddy + C memcpy | 28.08 s (1.41×) | 28.31 s (1.42×) |
| binary buddy + assembly versions | 26.76 s (1.35×, −4.7%) | 26.96 s (1.36×, −4.8%) |
| TLSF + C memcpy | 24.84 s (1.25×) | 25.66 s (1.29×) |
| **TLSF + assembly versions** | **23.50 s (1.18×, −5.4%)** | **24.30 s (1.22×, −5.3%)** |

- Ratios are relative to native (19.88 s), each the average of 3 runs
- The 4 KVM rows were re-measured alternately in the same session (a different session from the 28.05 s in §1.2 and the 24.85 s in §4). The 2 bare-metal C memcpy rows are the values from §1.2 (12:35) and §4 (14:06), a different session from the assembly versions (15:22)
- Records are `asmstr-20261024-1510-kvm.txt` and `-1522-baremetal.txt`. The KVM record lacks the uname and temperature present in the other records (it was taken with commands typed by hand; the procedure was later turned into `speedtest-runs.sh`). The time in the record's own heading (15:15) is when the heading was added after measuring
- **Just replacing the allocator and memcpy/memset shrinks the gap to native from 1.41–1.42× to 1.18–1.22×.** Neither touches the application
- The remaining gap (1.2×) contains the rest of the instruction count gap (§3) and the bare metal vs KVM gap. The instruction count was counted in §4.3 (still +23.5%)
- The bare metal vs KVM gap (3.4% with TLSF, 0.7% with binary buddy) remained with this change too

### 4.3 Attributing the instruction count to functions: memcmp, memmove and SSBS (2026-10-24 evening)

**We counted instructions per function.** On the Unikraft side, we attached a TCG plugin (`rpi-baremetal-port/tools/insncount.c`) to QEMU (TCG, `-cpu cortex-a76`) on the Mac, counted executed instructions per translation block, and attributed them to functions using nm symbols. The instruction count does not depend on CPU speed, so counting with TCG gives the same as real hardware (31.03 × 10⁸ counted with the KVM PMU and 31.51 × 10⁸ with TCG (including boot) agree within 1.5%). On the native side, we counted with valgrind (callgrind) (user space only). The procedure is `rpi-baremetal-port/insn-profile.sh`, and the records are `evidence/insn-profile-20261024-1621/`.

| Instruction count for speedtest1 size 20 | Unikraft | Native | Difference |
|---|---|---|---|
| binary buddy + C memcpy | 32.67 × 10⁸ | 25.52 × 10⁸ | +28.0% |
| TLSF + assembly versions (§4.2) | 31.51 × 10⁸ | 25.52 × 10⁸ | +23.5% |
| of which memmove | 3.32 × 10⁸ | 0.24 × 10⁸ | +3.08 × 10⁸ |
| of which memcmp | 2.96 × 10⁸ | 0.46 × 10⁸ | +2.50 × 10⁸ |
| of which SQLite and speedtest1 functions | 22.40 × 10⁸ | 22.60 × 10⁸ | −0.20 × 10⁸ (−0.9%) |
| **TLSF + assembly versions + word-wise memcmp and memmove** | **26.43 × 10⁸** | 25.52 × 10⁸ | **+3.6%** |

- **Most of the gap was musl's memmove and memcmp.** SQLite's own code is actually 0.9% less on the Unikraft side
  - musl's memmove (C) copies byte by byte unless the source and destination alignments (remainder mod 8) match. SQLite calls memmove when shifting cells within a page, and the shift amount is determined by cell lengths, so the alignments likely often do not match (how it is called was not counted)
  - musl's memcmp (C) always compares byte by byte. glibc uses assembly versions for both
- **We wrote word-wise versions** (`patches-musl/0002-aarch64-fast-memcmp-memmove.patch`, setting `LIBMUSL_AARCH64_FAST_MEMCMP_MEMMOVE`). memcmp compares 8 bytes at a time, and memmove copies 16 bytes at a time even when the regions overlap (if they do not overlap, it leaves it to the assembly memcpy). They passed 4 million random tests on the Mac (lengths 0–299, offsets 0–31, both overlap directions) (`tools/memfast-test.sh`)
- Breakdown of the remaining gap (+0.91 × 10⁸, +3.6%): memset +0.45 × 10⁸ (including TLSF filling RAM with 0 at boot, §4), memmove +0.26 × 10⁸, memcmp +0.24 × 10⁸, memcpy +0.13 × 10⁸, boot processing (fdt_* etc.) +0.12 × 10⁸. SQLite functions net −0.20 × 10⁸ (sqlite3BtreeIndexMoveto +0.40 × 10⁸, sqlite3VdbeExec +0.27 × 10⁸, balance_nonroot +0.20 × 10⁸ etc., against vdbeRecordCompareString −0.47 × 10⁸ etc.), and the allocator −0.14 × 10⁸; both are less on the Unikraft side
- Functions were classified by name (`tools/insn-profile.py`). The recount for the memops version was added later to the same record directory

**Most of the remaining memset is clearing all of RAM at boot (2026-10-29).** TLSF 2.4.6's `add_new_area()` first clears the whole region it is given. Going from 512M to 1G of guest RAM, memset at size 1 went from 33.93 to 67.49 million instructions, exactly double (about 66 million per GiB). TLSF reads only the block headers it writes, and calloc clears what it returns, so the clearing is not needed. It can now be left out (`rpi-sqlite-port/patches-tlsf/0003` to lib-tlsf, `TLSF_NO_AREA_ZERO`, default n). Without it memset is 0.68 million instructions whatever the RAM size, and the size 20 instruction counts become (`rpi-baremetal-port/evidence/insn-profile-20261029/`, native side the same record as before):

| speedtest1 size 20 instructions | Unikraft | Native | Difference |
|---|---|---|---|
| TLSF + memops + SSBS (best of §4.3) | 2.643 bn | 2.552 bn | +3.6% |
| + no clearing | 2.610 bn | 2.552 bn | **+2.3%** |
| of which memcpy, memmove | 112.8 M | 73.4 M | +39.4 M |
| of which memcmp | 70.4 M | 46.4 M | +24.0 M |
| of which memset (inside speedtest1) | 17.2 M | 5.6 M | +11.6 M |

- The clearing runs when the allocator is set up, before Unikraft's clock (`ukplat_monotonic_clock`) starts, so it is not part of the speedtest1 times (whole main) up to §4.3. It affects the boot time: about 500 million instructions on bare metal with 8 GiB. Running size 1 on KVM with `-m 6G` and timing QEMU from start to end on the host gave 2.42–2.45 s with the clearing and 0.11–0.12 s without (alternately, 3 runs each, `rpi-baremetal-port/boot-nozero.sh`, `evidence/boot-nozero-20261029-1123.txt`). On KVM the clearing is the first touch of every page of guest RAM, so the host also has to provide each page. Without it, pages the guest does not touch use no host memory. On bare metal, the counter value at main (`cntvct_main`, added to `APPRPISQLITE_RESULT`) was compared at size 1: 71.35–71.39 million (1.32 s) with the clearing, 3.36 million (0.062 s) without, so boot is about 1.26 s shorter (alternately, 2 runs each, `evidence/boot-nozero-20261029-1147-baremetal.txt`). When the counter starts from 0 has not been checked, but the two runs of each condition agree
- The difference left inside the measured interval is about +1.8%: memmove, memcmp, memcpy (our word-at-a-time and assembly versions against glibc's SIMD ones) and the memset called inside speedtest1. SQLite's functions and the allocator are still fewer on Unikraft
- **`TLSF_NO_AREA_ZERO` stays at its default n.** TLSF itself does not rely on the clearing, but we have not checked whether other code (Unikraft's libraries or the ported ones) assumes freshly allocated memory is zero. Such code would misbehave only with the clearing left out, by reading what was left in RAM, and the cause would be hard to find. On KVM the host hands the guest zeroed RAM, so it would not show; it is most likely to appear on bare metal (especially after a reboot). At this point only the measurement defconfigs (`*-nozero-*`) used it; the check came later (§4.8), and the main defconfigs have had it since 2026-11-03 (§2.1)

**Speculative Store Bypass mitigation (SSBS).** As first seen with SQLite under KVM (2026-10-21), Unikraft runs with PSTATE.SSBS = 0 (Spectre v4 mitigation on). KVM starts the vCPU that way, and on bare metal patch 01 also drops from EL2 to EL1 with SSBS = 0. Ordinary Linux processes run with SSBS = 1 (pi5's `/proc/self/status` shows `Speculation_Store_Bypass: thread vulnerable`, `evidence/linux-clocks-ssbs-20261024.txt`). So we added an experimental setting (`APPRPISQLITE_SSBS`, `include/ssbs.h`) that sets SCTLR_EL1.DSSBS and PSTATE.SSBS before speedtest1.

| speedtest1 size 400 (quiet build) | KVM | Bare metal | Bare metal / KVM |
|---|---|---|---|
| TLSF + assembly versions | 23.51 s (1.18×) | 24.20 s (1.22×) | 1.029 |
| + word-wise memcmp and memmove | 21.51 s (1.08×, −8.5%) | 22.29 s (1.12×, −7.9%) | 1.036 |
| + SSBS = 1 | 22.17 s (1.12×, −5.7%) | 22.96 s (1.15×, −5.1%) | 1.035 |
| **+ both** | **20.19 s (1.015×, −14.1%)** | **20.99 s (1.056×, −13.3%)** | 1.040 |

- Ratios are relative to native (19.88 s). KVM is the average of the 4 variants measured alternately 3 times each in the same session, bare metal 2 times each; the difference between maximum and minimum is within 0.2% in every case. Records are `evidence/memops-20261024-1648-kvm.txt` and `-1706-baremetal.txt`. Bare metal TLSF + assembly versions differs by 0.4% between 24.30 s in the §4.2 session (15:22) and 24.20 s in this session (17:06). The comparisons in the table are within the same session
- **Without touching the application, the gap to native on KVM shrank to 1.5%.** The three of allocator (TLSF), the 4 musl functions, and SSBS explain most of the 1.41× gap
- SSBS = 1 matches the state of ordinary native processes, and it means removing the Spectre v4 mitigation. We do not propose making it the default. We treat it as one of the conditions when comparing

### 4.4 Diagnosing why bare metal is slower than KVM (2026-10-24 evening)

As the table above shows, bare metal is 3–4% slower than KVM in every combination. We added 3 PMU sets (5: exceptions and memory accesses, 6: speculative loads/stores and instructions, 7: L1 and L2 accesses) and counted all three with TLSF + assembly versions at size 20. Records are `evidence/pmu-3way-20261024-1623-kvm.txt`, `-1640-kvm.txt`, `-1631-baremetal.txt`, `-1635-baremetal.txt` and `-1640-native.txt`. Cycles are the median over all sets (KVM 14 runs, bare metal 7 runs; only bare metal set 1 is low at 14.72 × 10⁸); the others are the averages of repeats within the same set.

| size 20 (TLSF + assembly versions) | KVM | Bare metal | Bare metal / KVM |
|---|---|---|---|
| Cycles (median) | 14.47 × 10⁸ | 14.82 × 10⁸ | +2.4% |
| Instructions (executed) | 31.030 × 10⁸ | 31.031 × 10⁸ | Same |
| Memory accesses, reads, writes (including speculative) | 11.60 × 10⁸, 8.72 × 10⁸, 3.53 × 10⁸ | 11.58 × 10⁸, 8.69 × 10⁸, 3.52 × 10⁸ | Same |
| L1D, L2, L3 misses | 872 × 10⁴, 158 × 10⁴, 117 × 10⁴ | 862 × 10⁴, 151 × 10⁴, 113 × 10⁴ | Slightly fewer |
| TLB walks (data, instruction) | 2,428, 1,172 | 1, 0 | Almost 0 |
| Exceptions | 206–207 | 0 | |
| Branch mispredictions | 842 × 10⁴ | 851 × 10⁴ | +1.1% |
| L1I accesses, misses | 10.40 × 10⁸, 187 × 10⁴ | 10.72 × 10⁸, 128 × 10⁴ | +3.1%, −31% |
| Frontend stalls, backend stalls | 6,252 × 10⁴, 2.483 × 10⁸ | 6,945 × 10⁴, 2.773 × 10⁸ | +11%, +12% |

- **The same instructions run with the same number of memory accesses, and bare metal has fewer cache and TLB misses, yet 10% more stalls.** Most of the cycle difference (3,500 × 10⁴ in median) is the difference in backend stalls (2,900 × 10⁴)
- **Candidates checked and ruled out:**
  - **EL1 configuration.** SCTLR_EL1 (0x34d5d93d), TCR_EL1, MAIR_EL1 (Normal is 0xff = write-back, read/write allocate) and ACTLR_EL1 (0) were the same in both (`APPRPISQLITE_SYSREGS`, recorded in the memops records above). RAM PTEs are Normal, inner shareable, the same as Linux
  - **Interrupts.** Bare metal took 0 exceptions during speedtest1
  - **Code placement.** The bare-metal and KVM images are separate builds, and the SQLite function addresses were offset by 0x30. Aligning all functions to 64 bytes (`APPRPISQLITE_ALIGN64`) and re-measuring both, KVM did not change (23.51 s vs 23.50 s for the 2nd and 3rd runs of the unaligned build. The 1st run of the unaligned build, 23.80 s, was the first boot of that session and was excluded), and bare metal became 0.3% faster (24.21 s → 24.14 s). The gap remained (`evidence/align-20261024-1717-kvm.txt`, `-1720-baremetal.txt`)
  - **SSBS.** Both ran with SSBS = 0. The gap remains with SSBS = 1 too (table above)
- **Firmware settings change bare-metal speed.** Bare metal boots with tryboot.txt, so it lacks the settings in Linux's config.txt (`arm_boost=1` etc.). We added them to tryboot.txt and measured (`evidence/corefreq-*`, `fwcfg-*`)

| Added to tryboot.txt (TLSF + assembly versions) | Bare metal |
|---|---|
| None | 24.20–24.21 s |
| `arm_boost=1` | 24.22 s |
| `core_freq_min=910` | **24.55 s (+1.4%)** |
| Both | 24.55 s (the memcmp/memmove + SSBS build also 20.99 → 21.32 s) |

  - Under Linux, with the performance governor under load, the core clock was 910 MHz (about 546 MHz at idle with ondemand) (`evidence/linux-clocks-ssbs-20261024.txt`). KVM was measured with performance
  - We do not know why raising the core clock minimum made bare metal **slower**. We have not yet prepared a way (the VideoCore mailbox) to read the core clock on bare metal
- **The SoC clocks and voltage were the same (night of 2026-10-25).** From bare metal we read clocks, voltage and temperature through the VideoCore mailbox (`rpi-baremetal-port/mboxclk.c`, read-only, defconfig `rpi-mboxclk`), and compared them with the values read for the same tags under Linux via `/dev/vcio` (`tools/mboxclk-linux.py`) (`rpi-baremetal-port/evidence/mboxclk-20261025-2317.txt`). Measured values were ARM 2.400 GHz, core 910 MHz, v3d 960 MHz, core voltage 0.936 V, the same as Linux under the conditions in which KVM was measured (performance, under load). The ARM set value is 1.5 GHz on bare metal (2.4 GHz on Linux), but the measured value was 2.4 GHz. For the SDRAM clock, this tag returned 0 (unreadable)
- **The firmware display was not the cause either.** To check whether the firmware keeps driving the HDMI display during bare metal and uses DRAM bandwidth, we added `max_framebuffers=0` to tryboot.txt and measured, but nothing changed (24.30 and 24.31 s; runs without it were 24.29 and 24.31 s, `rpi-baremetal-port/evidence/fb-20261025-2321.txt`). Note that the runs without it this time were 0.4% slower than the earlier measurement (24.20–24.21 s)
- **Remaining candidates:** CPU implementation-defined control registers (CPUACTLR, CPUECTLR, etc.), physical memory placement (bare metal uses contiguous physical addresses, KVM the host's scattered pages; the DRAM bank hit patterns differ), the difference in the core used (KVM on core 1 with `taskset -c 1`, bare metal on core 0), and the difference in code virtual addresses (even when aligned to 64 bytes, the upper bits that feed the branch predictor index differ from KVM). For the control registers, the Pi 5's TF-A appears not to allow reads from EL2 and EL1 (on Cortex-A76 it does not touch CPUACTLR2, but no code setting ACTLR_EL3 can be found either), and reading them may leave the Pi unable to return

**Three remaining candidates tried (2026-10-29).** All with the TLSF + memops + SSBS build (best of §4.3).

| What was tried | Means | Result |
|---|---|---|
| The core | KVM with `taskset -c 0` (core 0, as bare metal) and `-c 1`, alternately, 3 runs each (`rpi-baremetal-port/kvm-core.sh`, `evidence/kvmcore-20261029-1034.txt`) | Core 0: 20.16, 20.61, 20.16 s; core 1: 20.15, 20.16, 20.13 s. Apart from the single 20.61 s, within 0.1%: the core is not the cause |
| Physical placement of the heap | A patch that leaves free memory below 4 GiB out of the heap (`patches-unikraft/23`, `LIBUKBOOT_HEAP_MIN_ADDR=0x100000000`), with and without, alternately on bare metal, 2 runs each (`evidence/heap-20261029-1018-baremetal.txt`) | Without 20.97, 20.99 s (heap from 0xc9210), with 20.92, 20.93 s (heap from 0x1e003e910). Only 0.25% faster; does not explain the 4% to KVM |
| Time the CPU is taken away | All 4 cores read the counter for 30 s at the same time and record jumps over 100 µs (`rpi-baremetal-port/gaps.h`, `gaps-3way.sh`, `evidence/gaps-3way-20261029-1101-native.txt`, `-1102-kvm.txt`, `-1103-baremetal.txt`, 2 runs each) | Bare metal: none on all 4 cores. Native: 7–19 on core 0 (longest 610 µs); KVM: 1–5 (longest 648 µs). The CPU is never taken away on bare metal |

- **Matching the low bits of the code addresses shrank the gap by about a third.** speedtest1's main is at 0x40283260 on KVM and 0x283880 on bare metal (`addr_code`, added to `APPRPISQLITE_SYSREGS`). Not only the upper bit (1 GiB) but also the low 12 bits differ (0x260 vs 0x880): the two images are separate builds, and the platform code placed before SQLite differs in size. A build that puts every function of SQLite and speedtest1 on a 4 KiB boundary (`APPRPISQLITE_ALIGN4K`) makes the low 12 bits the same in both; it was measured alternately with the unaligned build (KVM 3 runs each, bare metal 2 runs each, `evidence/align4k-20261029-1140-kvm.txt`, `-1143-baremetal.txt`). Aligning all libraries puts musl's conditional branches out of range at link time, so only the SQLite library is aligned

  | Build | KVM | Bare metal | Bare metal / KVM |
  |---|---|---|---|
  | Not aligned | 20.14 s | 20.97–21.00 s | 1.041 |
  | SQLite functions aligned to 4 KiB | 21.11–21.18 s | 21.69–21.71 s | 1.027 |

  - Aligning slows both (KVM +4.9%, bare metal +3.4%), presumably because 4 KiB per function uses the instruction cache and TLB worse
  - The gap between bare metal and KVM shrank from 4.1% to 2.7% but did not disappear. The low bits of the code addresses explain part of it, not all. musl's functions (memcpy etc.) were not aligned, so part of the rest may be there
- **The 23.67 ms lengthening seen in §1.3 is not the CPU being stopped.** The stop measurement (only reading the counter, a light load) never saw it; only parwork (a heavy chain of multiplications) had units longer by an exact multiple of 23.67 ms. It happened once on KVM too (7.371 → 7.394 s). Unikraft's clock conversion (`plat/common/arm/generic_timer.c`) uses an integer multiply and shift for the first hour after boot and makes no jumps. The cause was examined the same afternoon with per-slice times and cycle counts ("What the 23.67 ms lengthening is" below)
- What remains is the addresses of code outside SQLite (musl etc.) and the CPU's implementation-defined control registers (tried the same afternoon; next paragraph)

**The remaining candidates tried further (afternoon of 2026-10-29).** Also with the TLSF + memops + SSBS build.

| What was tried | How | Result |
|---|---|---|
| Addresses of musl and other code | A linker script that places the code of musl, the allocator (TLSF and ukalloc) and SQLite with speedtest1 each from a 2 MiB boundary (`rpi-sqlite-port/alignlibs.ld`, `APPRPISQLITE_ALIGNLIBS`). nm confirmed that all 3,448 of these functions have the same low 21 address bits in both images. Alternated with the unaligned build (KVM 3 runs each, bare metal 2 runs each, `rpi-baremetal-port/evidence/alignlibs-20261029-1521-kvm.txt`, `-1524-baremetal.txt`) | KVM: 20.12–20.14 s unaligned, 20.11–20.13 s aligned, no change. Bare metal: 20.98 s → 20.89–20.91 s (−0.4%). The gap only went from 4.3% to 3.9%, so code addresses are not the cause. The smaller gap with the 4 KiB alignment in §4.4 was a ratio between two slower runs |
| CPU implementation-defined control registers | Read at EL2 from Linux with a read-only kernel module (`rpi-baremetal-port/tools/impregs`; systemd keeps the hardware watchdog armed, so the Pi would come back from a hang). As that worked, patch 24 (`KVM_RPI_READ_IMPREGS`) reads them on bare metal too, before dropping to EL1 (`evidence/impregs-20261029-1532-linux.txt`, `-1537-baremetal.txt`) | TF-A allows reading them from EL2. The values are the same on Linux (all 4 cores) and on bare metal: CPUACTLR, CPUACTLR2, CPUACTLR3 = 0, CPUECTLR = 0x2000000960023000. ACTLR_EL2 is 0, so EL1 cannot read them. KVM guests run on the same cores with these values, so they are not the cause |

**Writes behave differently.** CPU-only work (parwork) runs at the same speed in all three, so we looked at memory. A variant measures random-cycle read latency and read, write and copy bandwidth for working sets from 16 KiB to 64 MiB (`bench_sweep` in `rpi-baremetal-port/bench.h`, `APPRPIHELLO_BENCH_SWEEP`, `sweep-3way.sh`, records `evidence/sweep-3way-20261029-*`; 2 runs each, values are the range of the 2).

| Working set | Read latency (native, KVM, bare metal) | Write (same order, GB/s) |
|---|---|---|
| 32 KiB (L1) | 1.67, 1.67, 1.67 ns | 19.1, 19.1, 19.1 |
| 384 KiB (L2) | 5.0–5.8, 5.8, 5.6 ns | 19.2–19.5, 19.2, 19.2 |
| 1.5 MiB (L3) | 16.1–16.3, 16.3, 15.5 ns | 19.2–19.4, 19.2, **13.0–13.1** |
| 3 MiB | 45.2–45.5, 45.4–47.6, 42.4 ns | 19.2–19.4, 19.2, **9.7** |
| 64 MiB (DRAM) | 108–111, 118.5, 102.5 ns | 9.1–9.4, 9.1, **6.3** |

- Reads are as fast or faster on bare metal at every size. Only writes drop sharply on bare metal beyond L2
- None of these changed it: keeping the other cores up (`rpi-sweep-smp`), asking the firmware for the maximum ARM clock as Linux does (`APPRPIHELLO_MBOX_ARMMAX`; the set rate changed from 1.5 to 2.4 GHz), adding all lines of config.txt to tryboot.txt. Binding native to one NUMA node changed nothing either (`evidence/sweep-numa-20261029-1555-native.txt`)
- PMU during the writes (`APPRPIHELLO_BENCH_WRPMU`, `evidence/wrpmu-20261029-1559.txt`): on both bare metal and KVM, each line written gives 1 L2 write and 4 bus writes, with 0 bus reads. Both are in write streaming (writes that do not read the line first and do not allocate in the caches)
- Re-measured with a kernel that writes one 64-byte line per loop step, raising the loop's own limit to 38 GB/s (`bench_write_chunks`, `APPRPIHELLO_BENCH_WRPLACE`, `bench-native wrplace`, `evidence/wrplace-20261029-1612.txt`). The one-store loop changed speed with where each build placed its code, so placements are compared with this kernel only

| Write (GB/s) | 32 KiB | 384 KiB | 32 MiB |
|---|---|---|---|
| Native, ordinary pages (16 KiB, physically scattered) | 36.9–38.1 | 27.9–33.7 | 8.84–8.86 |
| Native, a physically contiguous CMA buffer | 38.1 | 38.1 | 6.16–6.18 |
| KVM (1st and 2nd run of the same image) | 37.9, 18.7 | 38.1, 8.9 | 9.3, 8.2 |
| Bare metal | 15.5 | 6.4 | 6.04 |
| Bare metal with 250 do-nothing interrupts per second (`include/tick.h`) | 34.2–34.8 | 11.6–12.4 | 6.12 |

- On bare metal, which takes no interrupts at all, the CPU enters write streaming and stays there, so even writes that fit in L1 and L2 go to memory. Interrupts largely bring it back. KVM showed both states with the same image, depending on the run. The conditions for entering and leaving the mode were not examined
- At sizes that reach DRAM, writing a physically contiguous region on native also gives 6.2 GB/s, the same as bare metal. Scattering 16 KiB chunks over 1 GiB on bare metal stays at 6.0 GB/s and does not reach the 8.85 GB/s of ordinary pages on native. The mapping size may matter (bare metal uses 1 GiB blocks; native and KVM's stage 2 use 16 KiB pages)

**Periodic interrupts during speedtest1 barely shrink the gap.** With do-nothing interrupts only during speedtest1 (`APPRPISQLITE_TICK_HZ`), bare metal alternated, 2 runs each (`evidence/tick-20261029-1620-baremetal.txt`).

| Bare metal (TLSF + memops + SSBS) | speedtest1 size 400 |
|---|---|
| No interrupts | 20.975, 20.984 s |
| 250 Hz (5,230 interrupts) | 20.925, 20.927 s (−0.25%) |
| 1000 Hz (20,935 interrupts) | 20.940, 20.940 s (−0.2%) |

- That writes stay in write streaming was confirmed, but in speedtest1 it explains only a small part of the gap (4% against KVM's 20.11–20.13 s). speedtest1 has many accesses besides writes and probably leaves write streaming often anyway
- **The mapping size is not the cause either (night of 2026-10-29).** A run-time remap maps RAM above 4 GiB again with 2 MiB blocks, 4 KiB pages, or 4 KiB pages with the contiguous bit (64 KiB per TLB entry) (`rpi-baremetal-port/include/remap.h`, `APPRPIHELLO_REMAP`; break-before-make in an asm sequence that uses registers only). The same write measurement (`rpi-wrplace-remap{2,3,4}`) gave 6.04–6.19 GB/s at 32 MiB and 6.4 GB/s at 384 KiB with every mapping size, the same as with 1 GiB blocks (`evidence/remap-wrplace-20261029-2029-baremetal.txt`). The first GiB, where the heap normally is, was mapped with 2 MiB blocks all along
- **The physical layout of the heap is not the cause either (2026-10-30).** Linux and KVM heaps are 16 KiB pages scattered physically; bare metal's is contiguous. An option runs speedtest1 alone on a separate 448 MiB TLSF heap (`APPRPISQLITE_SCATTER`, `remap_alias` in `rpi-baremetal-port/include/remap.h`): seven 64 MiB physical regions mapped at 1 TiB with 4 KiB pages, in order (2) or with 16 KiB chunks physically shuffled (3). With the TLSF + AOR + SSBS build, bare metal alternated 2 runs each (`evidence/scatter-20261030-0601-baremetal.txt`): normal 20.49, 20.54 s; in order 20.95, 20.97 s (+2.2%, the extra TLB misses of 4 KiB pages); shuffled 20.99, 21.00 s (+0.2% over in order). Scattering does not make bare metal faster, nor closer to KVM (19.69–19.72 s)
- **What makes the core enter write streaming was not identified.** With plain sequential writes (a partial store or a load every 1–4096 lines, regions of 256 KiB, 384 KiB and 1 MiB) bare metal and KVM both stayed around 32 GB/s (`APPRPIHELLO_BENCH_WSTHR`, `evidence/wsthr-20261029-2054.txt`, `-2330-sizes.txt`). The bare-metal drops in the table above are tied to how those measurement loops were built (reading an order table every 16 KiB, positions inside a 1 GiB region, etc.). As the effect on speedtest1 is small (table above), the search was stopped

**What the 23.67 ms lengthening is.** Each parwork unit was split into 1000 slices timed with the counter, and the cycles of each unit counted with the PMU (`APPRPIHELLO_PARWORK_SLICES`, `evidence/slices-20261029-1630-baremetal.txt`).

- Cycles divided by time give 2.400 GHz for every unit (e.g. 17,686,649,055 cycles / 7.3694 s, 17,753,315,483 cycles / 7.3972 s). The frequency does not drop. When a unit is longer, the same computation itself takes more cycles
- The shortest slice is one of two values, 397,586 ticks (7.363 ms) or 396,308 ticks (7.339 ms). The difference, 1,278 ticks, is 0.32%, and over 1000 slices exactly 23.67 ms. The same loop runs at one of several speeds 0.32% apart, depending on internal CPU state, and the speed hardly changes within a unit
- Splitting into slices adds disturbance where the counter is read, and the unit times no longer line up (7.369–7.397 s). What sets the speed (branch prediction, instruction fetch state of the loop, etc.) was not examined. Native units (7.397–7.398 s) are always a little slower because of interrupts and the like

### 4.5 memcpy, memmove, memset and memcmp from the Arm Optimized Routines (night of 2026-10-29)

The instruction count gap left after §4.3 was between memmove, memcmp, memcpy and memset (our word-at-a-time C versions and musl's own assembly) and glibc's versions. The memcpy (Advanced SIMD, also providing memmove), memset and memcmp of the Arm Optimized Routines (AOR, v26.07, MIT OR Apache-2.0), from which glibc's aarch64 versions come, were added to lib-musl (`rpi-baremetal-port/patches-musl/0003-aarch64-aor-string.patch`, option `LIBMUSL_AARCH64_AOR_STRING`). The AOR files are unchanged; small wrappers rename the entry points.

| speedtest1 size 20 instruction count (counted as in §4.3) | Unikraft | Native | Difference |
|---|---|---|---|
| TLSF + memops + SSBS, no clearing (§4.3) | 2,610 M | 2,552 M | +2.3% |
| memcpy, memmove, memcmp from AOR | 2,549 M | 2,552 M | **−0.1%** |
| memset from AOR too | 2,550 M | 2,552 M | −0.1% |

- memcpy and memmove are now 2.4 M over native, memcmp 0.09 M (`evidence/insn-profile-20261029-2041/`, `-2045/`). Only memset grew by 1.2 M with the AOR version, and memset inside speedtest1 stays 12.8 M over native (glibc picks its memset by looking at the CPU, so the version counted under valgrind need not be the one used on the Pi 5)
- Time (quiet builds, size 400, KVM 3 runs each and bare metal 2 runs each, alternated, `evidence/aor-20261029-2041-kvm.txt`, `-2045-kvm.txt`, `-2047-baremetal.txt`):

| speedtest1 size 400 | KVM | Bare metal | Bare metal / KVM |
|---|---|---|---|
| TLSF + memops + SSBS | 20.13–20.16 s (1.013×) | 20.95–20.97 s (1.054×) | 1.041 |
| TLSF + AOR + SSBS | **19.69–19.72 s (0.991×)** | **20.49–20.50 s (1.031×)** | 1.040 |

- Ratios are against native (19.88 s). **KVM is now 0.9% faster than native.** The run with only memcpy, memmove and memcmp from AOR (2041) also took 19.69–19.72 s, so the time gain comes almost entirely from those three
- The bare metal vs KVM gap (4.0%) is unchanged; its cause is still unknown (§4.4)

### 4.6 The four remaining performance items (2026-10-30)

**1. Bare metal's slowness is in the length of back-end stalls.** Five PMU sets were added (8–12 in `include/pmucount.h`: branches, where L1D refills come from and L3, L1D and L2 reads and writes, L2 refills, bus) and counted with TLSF + AOR + strcspn + SSBS at size 20 (KVM 2 runs each, bare metal 1 run each; `evidence/pmu-aor-20261030-1011-kvm.txt`, `pmu-aor-20261030-1011-baremetal.txt`).

| speedtest1 size 20 | KVM | Bare metal | Bare metal / KVM |
|---|---|---|---|
| Cycles | 1,150 M | 1,177 M | **1.024** |
| Instructions, branches | 2,520 M, 531 M | same | 1.000 |
| L1D reads, writes | 694 M, 288 M | same | 1.000 |
| Branch mispredictions | 7.37 M | 7.52 M | 1.020 |
| L1I refills | 1.76 M | 1.25 M | 0.71 |
| L1D refills (inner, outer) | 8.66 M, 0.26 M | 8.54 M, 0.27 M | 0.99, 1.04 |
| L2 reads, writes, read refills | 12.33 M, 11.13 M, 1.68 M | 11.75 M, 11.14 M, 1.60 M | 0.95, 1.00, 0.95 |
| L3 accesses | 11.43 M | 11.25 M | 0.98 |
| Bus reads, writes | 22.86 M, 23.07 M | 22.12 M, 23.07 M | 0.97, 1.00 |
| **Back-end stalls** | 168.5 M | **192.0 M** | **1.140** |
| Front-end stalls | 69.3 M | 74.5 M | 1.075 |

- Instructions, branches and memory accesses are the same, and cache and bus refills are the same or fewer on bare metal. Yet it takes 2.4% more cycles, and 86% of the extra 27 M cycles (23.5 M) are back-end stalls
- Back-end stalls per L1D refill are 18.9 cycles on KVM and 21.8 on bare metal, about 15% longer. Most of the gap is explained by each access to the memory side taking longer on bare metal
- In the read latency measurement (the working-set table of §4.4) bare metal is as fast or faster; it is slower on the write path (writes beyond L2 and to DRAM). We think the extra back-end stalls are mostly on the write (write-back) path. Why that path is slower on bare metal is unknown

**2. Turning write streaming off is not usable on the Pi 5.** Patch 26 (`KVM_RPI_WS_THR_L2_MAX`) writes 0b11 to CPUECTLR_EL1.WS_THR_L2 (bits 25:24, the write streaming threshold to L2), the value TF-A uses as the workaround of A76 erratum 1220197 (up to r2p0), on bare metal before dropping to EL1. The image with this setting never returned and the Pi had to be power-cycled by hand (`evidence/wsl2-wrplace-20261030-0912-baremetal.txt`). On the Pi 5's A76 (r4p1) this field cannot be set to 0b11 (with this firmware: the hang came from writing CPUECTLR at all, not from the value, §4.8; with a rebuilt TF-A it could be set, §4.9). The other bits could not be checked in public documents, so the attempt stopped there. Experiments that write implementation-defined registers are not done without a watchdog

**3. The memset gap was musl's strcspn.** Counting at size 1 as well (`evidence/insn-profile-20261030-0843/`, memset gap +0.45 M) showed the gap grows with the speedtest1 amount rather than being boot work. The size-20 gap (+12.8 M) was then attributed to callers with the TCG records. Of Unikraft's 1,246,079 memset calls, 847,461 came from musl's `strcspn`; the calls from SQLite (about 400,000) match native (398,455). Instructions per call are about the same (14.8 and 13.9), so the implementations are not the issue. musl's `strcspn` clears its 32-byte set with `memset`, and musl is built without builtins, so each call is a function call. Lib-musl patch 0004 (`LIBMUSL_STRCSPN_INIT`) clears it with an initializer, as `strspn` does (`evidence/insn-profile-20261030-0858/`, `strcspn-20261030-0858-kvm.txt`, `-0900-baremetal.txt`)

| | memset instructions | Total (vs native) | KVM | Bare metal |
|---|---|---|---|---|
| AOR | 18.4 M | −0.1% | 19.69 s | 20.50–20.51 s |
| AOR + strcspn | 5.7 M (native 5.6 M) | **−0.7%** | 19.62–19.65 s | 20.47–20.49 s |

**4. The 23.67 ms steps disappear with interrupts.** The same computation (0.74 s) ran 24 times in a row on core 0, and 24 times with the instruction cache invalidated before each (`ic iallu`) (`APPRPIHELLO_BENCH_PWSTEPS`, `evidence/pwsteps-20261030-0838.txt`)

- On bare metal each run takes either the shortest time or an exact multiple of 0.32% (one step) longer, and 3–7 of 24 runs were one step or more slower. The step is proportional to the unit length (23.67 ms for 7.36 s, 2.37 ms for 0.74 s): the core enters a mode 0.32% slower for the whole unit, rather than losing a fixed time. Invalidating the instruction cache did not remove the steps
- With 250 do-nothing interrupts per second (`rpi-pwsteps-tick`) all steps disappeared, and all 48 runs were within 0.03% of the shortest (tried twice). On KVM there are no steps either; the runs vary continuously within 0–0.07%
- Once the core enters the slower mode it stays there until an interrupt (an exception entry and return) comes. As with write streaming (§4.4), the core's internal state is not reset on bare metal, which takes no interrupts. Which internal state it is, is unknown

### 4.7 CPU target, write-back path and the L3 side (afternoon of 2026-10-30)

**1. Compiling for the Cortex-A76 did not make it faster.** The builds so far use `-mcpu=cortex-a72`, common to the Pi 4 and the Pi 5. We built versions with `-mcpu=cortex-a76`, which run only on the Pi 5 (`MCPU_ARM64_CORTEX_A76`, defconfigs `qemu-virt-tlsf-aor-strcspn-ssbs-a76-quiet` and `rpi-size400-tlsf-aor-strcspn-ssbs-a76-quiet-result`, native `native/speedtest1-a76`), and measured size 400 alternately, 3 runs each (`evidence/a76-20261030-1418-kvm.txt`, `-1420-native.txt`)

| speedtest1 size 400 (TLSF + AOR + strcspn + SSBS) | `-mcpu=cortex-a72` | `-mcpu=cortex-a76` |
|---|---|---|
| KVM | 19.62–19.70 s | 19.66–19.68 s |
| Native (gcc 14.2) | 19.89 s | 19.93–19.99 s |

- No difference on KVM; on native the A76 build was 0.2–0.5% slower. As KVM showed no difference, bare metal was not measured. The builds stay on `cortex-a72`, common with the Pi 4

**2. The write-back traffic is the same on KVM and bare metal.** §4.6 found that only the back-end stalls are longer on bare metal. To see whether anything on the write-back path increases, we added three PMU event sets (13–15 in `include/pmucount.h`) and counted size 20 (KVM 2 runs, bare metal 1 run; `evidence/pmu-wb-20261030-1422-kvm.txt`, `-1428-baremetal.txt`)

| speedtest1 size 20 | KVM | Bare metal | Bare metal / KVM |
|---|---|---|---|
| Back-end stalls (set 3) | 168.1–168.7 M | 189.4 M | **1.125** |
| L1D write-backs (victims) | 3.42 M (3.42 M) | 3.37 M (3.37 M) | 0.99 |
| L2 write-backs (victims) | 5.49–5.84 M (5.55 M) | 5.53 M (5.52 M) | 1.00 |
| L2 allocations (writes without reading the line) | 8.0–8.3 k | 7.3 k | 0.9 |
| Last-level cache (L3) reads, read misses | 5.72–5.80 M, 1.16 M | 5.51 M, 1.14 M | 0.96, 0.98 |
| L3 allocations | 5.89–5.97 M | 5.73 M | 0.97 |

- Write-backs from L1 and L2, L3 reads and their misses (reads from DRAM) are all the same or fewer on bare metal. The difference in back-end stalls (about 21 M cycles) is not explained by more traffic at any level
- Read-only latency (the working-set table in §4.4) is lower on bare metal for both L3 and DRAM. So what we think is longer on bare metal is the time per access when the same reads and write-backs are mixed, but this is not verified

**3. The L3 side (DSU) is configured the same.** The four Cortex-A76 cores are grouped by the DynamIQ Shared Unit (DSU), which holds the L3. To see whether bare metal sets up L3 power, bus priority or L3 partitioning differently, we read the DSU registers. From Linux, a read-only kernel module (`tools/dsuregs`) read them at EL2, one per load (systemd's hardware watchdog is set to 1 minute). All 12 could be read, so we added patch 27 (`KVM_RPI_READ_DSUREGS`, reusing patch 24's storage) to read them on bare metal before dropping to EL1 (`evidence/dsuregs-20261030-1430-linux.txt`, `-1437-baremetal.txt`)

| DSU register | Linux | Bare metal |
|---|---|---|
| CLUSTERCFR, CLUSTERIDR (configuration, revision) | 0x303c073, 0x41 | Same |
| CLUSTERECTLR | 0x500 | Same |
| CLUSTERPWRCTLR, CLUSTERPWRSTAT (L3 power) | 0xf0, 0xf0 (all four portions powered) | Same |
| CLUSTERPARTCR (L3 partitioning) | 0 | Same |
| CLUSTERBUSQOS (bus priority) | 0xeeeeeeee | Same |
| CLUSTERACTLR | 0x101c0100 | Same |

- The DSU configuration is the same as under Linux, which KVM guests also run under. It is not the cause
- The CPU side (EL1 configuration, implementation-defined control registers), the L3 side (DSU configuration), SoC clocks and voltages, firmware settings, code and physical memory placement, mapping size and interrupts are now all ruled out. Counting traffic shows no difference, so going further needs the DSU's own PMU (events on the L3 and bus side) or information from the memory controller side. The gap in speedtest1 is 4.0% (size 400); we stop the analysis here. The DSU PMU could not be started on this Pi 5 (§4.8)

### 4.8 Writing implementation-defined registers, checking the option that leaves out the zero fill, and the PMU under HVF on the Mac (evening of 2026-10-30 and 2026-10-31)

**1. The implementation-defined registers can be read from EL2 but not written.** To see whether patch 26 (WS_THR_L2 = 0b11, §4.6) hung the Pi because of the value or because of the write itself, we wrote the registers one at a time from Linux. The writes come from Linux kernel modules, and Linux runs at EL2 on the Pi 5. systemd keeps the hardware watchdog armed with 1 minute, so the Pi comes back from a hang (`tools/wsthr`, `tools/dsupmu`, `evidence/impwrite-20261030-2040-linux.txt`)

| What was done (all from Linux at EL2) | Result |
|---|---|
| Read CPUECTLR_EL1 (4 cores) | Read fine (0x2000000960023000, WS_THR_L2 = 0) |
| CPUECTLR_EL1.WS_THR_L2 = 0b01 (core 1) | The whole Pi stopped; the watchdog brought it back |
| Write CPUECTLR_EL1 with its current value (core 1) | Stopped the same way |
| Read the DSU PMU ID registers (CLUSTERPMCR, PMCEID0/1, PMMDCR) | Read fine (6 counters; L3 and bus events can be counted) |
| Start the DSU PMU (first write: CLUSTERPMCNTENCLR) | Stopped the same way |

- Any write stops the whole Pi, whatever the value. Patch 26's hang also came from the write itself, not from the value 0b11. 0b10 was not tried
- Under this Pi 5's firmware (TF-A), the implementation-defined CPU and DSU registers can be read from EL2 but not written. Neither changing WS_THR_L2 nor counting L3 and bus events with the DSU PMU is possible without replacing TF-A. Of the means left in §4.7 the DSU PMU is not available, so the analysis stays stopped as in §4.7 (on 2026-10-31 both were tried after replacing TF-A; §4.9)

**2. Neither the SQLite configuration nor the network configurations using TLSF rely on the zero fill that `TLSF_NO_AREA_ZERO` leaves out (updated on 2026-10-31).** In §4.3 we decided to use this option only for measurements until code that assumes freshly allocated memory is zero had been ruled out. Of the 1,366 files compiled for the SQLite configuration (`rpi-size400-tlsf-aor-strcspn-ssbs-quiet-result`), we read the 70 allocation calls (`uk_malloc`, `uk_memalign`, `uk_palloc`, `malloc` and so on) in the 170 files other than musl itself and SQLite

- mmap (`ukmmap`) clears memory before returning it. Thread structures, the TLS `.tbss` (cleared by default on arm64), musl's thread-specific data, file contents in ukfs-ramfs (unwritten pages read as zero) and calloc all clear memory themselves or initialize each field
- The old ramfs (`lib/ramfs`, vfscore's root file system) does not always clear the part of a file that is grown. POSIX requires it to read as zero. Checked on QEMU on 2026-10-31 (`APPRPISQLITE_RAMFS_HOLES`). Growing with ftruncate into a new buffer exposes the earlier contents of the memory malloc returned (8,191 of 8,191 bytes). Growing a file again after shrinking it, with ftruncate or with a write past the end, exposes the file's own earlier contents (8,191 of 8,191 and 4,999 of 4,999). Growing with a write into a new buffer uses calloc and is fine (reading the code the day before, we had written that this case fails too). The shrink case does not depend on the allocator, and the new-buffer case occurs with reused memory, so this Unikraft bug occurs regardless of the option. Patch 28, which clears the grown part, makes all 4 cases read zero. The fix is `rpi-baremetal-port/patches-unikraft/28-ramfs-zero-extended-part.diff`
- SQLite runs with `--memdb` and uses no files, so enabling `TLSF_NO_AREA_ZERO` causes no trouble in this configuration. On 2026-10-31 we also read the allocation calls in the Unikraft, lib-lwip glue and RP1 driver files that the network configurations using TLSF (nginx `rpi-tlsf`, `qemu-virt-tlsf`) compile and the SQLite configuration does not. The virtio rings are cleared after allocation, and the other structures initialize each field. lwIP and nginx allocate and free over and over while running, so if they assumed allocated memory to be zero, reused memory would already break them without the option. The real risk is code that runs once at boot, and none was found in what we read. The default in the lib-tlsf patch stays n, to be cautious when proposing it upstream

**3. QEMU with HVF on the Mac cannot count PMU events (2026-10-31).** The PMU-counting build (`qemu-virt-tlsf-aor-strcspn-ssbs-quiet-pmu`) printed no result line under QEMU 11.0.0 with HVF on the Mac. To find out why, we logged the system register accesses that QEMU could not handle with `-d trace:hvf_unhandled*`

- The access was a write to PMEVTYPER0_EL0 (op0=3 op1=3 CRn=14 CRm=12 op2=0). QEMU returned it to the guest as an undefined instruction, and Unikraft crashed. The PMU registers that `target/arm/hvf/hvf.c` in QEMU 11.0.0 handles are only 11, such as PMCR, PMCNTENSET/CLR, PMOVSCLR, PMSELR, PMCEID0/1, PMCCNTR and PMCCFILTR; the event counters (PMEVTYPERn, PMEVCNTRn) and PMOVSSET are not handled. PMCEID0/1 read as 0, saying no event can be counted. Under HVF the guest PMU is only QEMU's emulation, and the M3's counting hardware is not passed to the guest
- `rpi-baremetal-port/include/pmucount.h` now leaves the event counters alone when PMCEID0/1 are 0 and counts only cycles. With this the build runs to the end under HVF and the result line says `no event counters: PMCEID0/1 = 0`. The cycle count stayed 0, though. On the Pi 5, KVM and bare metal have non-zero PMCEID0/1, so they take the same path as before. Under QEMU's emulation (TCG, `-cpu cortex-a76`) the build also ran to the end on the original path that uses the event counters (TCG does not count instructions without icount, so 0)
- There is no way to count PMU events on the Mac. PMU-based cause analysis stays on the Pi 5 with KVM and bare metal

### 4.9 Replacing TF-A to write implementation-defined registers (2026-10-31)

§4.8 found that under this Pi 5's TF-A, writing implementation-defined registers from EL2 hangs the whole Pi. To find out why, and to try the two remaining means (changing WS_THR_L2, and counting the L3 and bus side with the DSU PMU), we built our own TF-A and swapped it in

**1. The writes failed because TF-A did not set the enable bits in ACTLR_EL3.** The rpi5 part of Raspberry Pi's TF-A (raspberrypi/arm-trusted-firmware, branch bcm2712, 96922f8, 2026-09-29) writes nothing to ACTLR_EL3. On Arm cores, ACTLR_EL3 bit 1 (ECTLREN) allows lower ELs to write CPUECTLR_EL1, and bit 12 (CLUSTERPMUEN) the DSU PMU (upstream TF-A `include/drivers/arm/dsu.h`, and the MediaTek and Arm Total Compute reset handlers). With the bit at 0 a write goes to EL3, which TF-A cannot handle, and it hangs. Reads need no permission, so in §4.8 they worked and writes did not

- We built a bl31 with a patch that sets ACTLR_EL3 and ACTLR_EL2 bits 1 and 12 in the reset handler (`rpi-baremetal-port/tfa/01-actlr-ectlren-clusterpmuen.diff`, `rpi-baremetal-port/tfa/build.sh`). On the Pi it is used only for one tryboot: it sits in `/boot/firmware` and tryboot.txt gets `armstub=uk-bl31-actlr.bin` (`TRYBOOT_EXTRA`). config.txt is not changed
- With the unchanged bl31 built the same way (`uk-bl31-stock.bin`), bare-metal speedtest1 size 400 took 20.490 s, the same as with the original firmware (20.49–20.54 s). Booting our own bl31 does not change the speed
- With the ACTLR bl31, the patch 26 build (WS_THR_L2 = 0b11) ran without hanging, and CPUECTLR_EL1 became 0x2000000963023000 (WS_THR_L2 = 0b11). The hang in §4.8 is confirmed to have been the missing permission

**2. WS_THR_L2 = 0b11 did not make it faster.** With the ACTLR bl31, size 400, 2 runs each, alternating (`evidence/tfa-actlr-20261031-1454-baremetal.txt`)

| Bare metal (ACTLR bl31, size 400) | Run 1 | Run 2 |
|---|---|---|
| Standard (`rpi-size400-tlsf-aor-strcspn-ssbs-quiet-result`) | 20.489 s | 20.474 s |
| WS_THR_L2 = 0b11 (`...-wsl2-quiet-result`) | 20.493 s | 20.491 s |

- The means differ by 0.05% and does not approach KVM (19.70 s). How easily write streaming starts is not the cause of the bare-metal slowness

**3. Counted with the DSU PMU, the L3 and bus amounts and the DSU clock are the same on KVM and bare metal.** The DSU PMU counts, for the whole cluster (4 cores and the L3), bus accesses, L3 reads, misses, write-backs and allocations, and DSU clock cycles. On bare metal we added a build that counts around speedtest1's main (`APPRPISQLITE_DSUPMU`, `rpi-baremetal-port/include/dsupmu.h`). For KVM, Linux was booted once by tryboot with the same bl31 and the Linux module (`tools/dsupmu`) counted the whole QEMU run. The KVM values are size 400 minus size 1, removing QEMU's startup (`evidence/dsupmu400-20261031-1512-kvm.txt`, `dsupmu400-20261031-1513-baremetal.txt`, mean of 2 runs each)

| DSU PMU (size 400) | KVM | Bare metal | Bare metal ÷ KVM |
|---|---|---|---|
| speedtest1 time | 19.60 s | 20.455 s | 1.044 |
| DSU clock (cycles ÷ time) | 1,186 MHz | 1,223 MHz | 1.03 |
| Bus accesses (BUS_ACCESS) | 1,498.8 M | 1,506.8 M | 1.005 |
| L3 accesses (L3D_CACHE) | 1,118.7 M | 1,140.0 M | 1.019 |
| L3 misses (L3D_CACHE_REFILL) | 318.5 M | 322.2 M | 1.012 |
| L3 write-backs (L3D_CACHE_WB) | 52.9 M | 52.37 M | 0.99 |
| L3 allocations (L3D_CACHE_ALLOCATE) | 562.5 M | 573.9 M | 1.020 |

- The L3 and bus amounts are 0.5–2% higher on bare metal (write-backs 1% lower), not enough for the time difference (4.4%). The DSU clock is, if anything, 3% higher on bare metal. After the L1 and L2 amounts before the DSU (§4.6, §4.7), the DSU and L3 stage shows no difference in amount or clock either
- What remains is the time of each access beyond the bus (the memory controller and DRAM), which the Pi 5's CPU-side PMUs cannot see. The cause analysis stops here
- In the short size 20 run (`evidence/dsupmu-20261031-1503-baremetal.txt`) the clock from the DSU cycles came out low, at 831 MHz. Measured under load from Linux it scattered between 970 and 1,843 MHz (end of `evidence/dsupmu-20261031-1506-kvm.txt`), apparently including time when the DSU clock is stopped. Only the long size 400 runs are used to compare the clock

### 4.10 The cause of the bare-metal slowness: placement in DRAM (2026-10-31)

§4.9 showed no difference in L3 and bus amounts or DSU clock; what remained was the time of each access at the memory controller and DRAM. In §4.4, writes to a physically contiguous region dropped to the same 6.2 GB/s as bare metal even on native, with a CMA buffer. So we checked whether the physical order of pages changes the speed of DRAM

**1. The Pi 5 Linux hands out pages spread in turn over eight 1 GiB regions.** The kernel command line has `numa=fake=8 numa_policy=interleave`: RAM is split into eight fake NUMA nodes of 1 GiB, and allocations alternate between them. Allocating 4 GiB on native and reading each page's physical address from `/proc/self/pagemap` (`tools/dramwr/dramwr.c`), none of 2,047 pairs of consecutively allocated pages were physically consecutive; neighbouring pages were 0.14–2 GiB apart, cycling through the 8 GiB. A KVM guest's RAM is made of these pages, obtained by QEMU from Linux

**2. The same pages used in physical order are 30% slower, for writes and reads (the read part is corrected in item 6).** 2,048 pages close in virtual memory (32 MiB, so TLB misses are the same) were each written and read whole, in allocation order, in physical order and in a random order (best of 5, range of 3 runs, `evidence/dramwr-20261031-1644-native.txt`)

| Native, the same 2,048 pages (32 MiB) | Write | Read |
|---|---|---|
| Allocation order (neighbours in another region about 1 GiB away) | 9.39–9.43 GB/s | 14.48–14.52 GB/s |
| Physical order (almost contiguous) | 6.32–6.35 GB/s | 10.76–10.88 GB/s |
| Random order | 8.82–8.83 GB/s | 10.78–10.80 GB/s |

- Used physically contiguously, writes are 33% and reads 26% slower (the read figure is corrected in item 6). The bare-metal heap is contiguous with virtual = physical addresses, so its sequential parts take this slow form
- Sets with one address bit fixed, and sets inside a 1 GiB window, were measured too, but their pages are spread over 4 GiB of virtual memory and their TLB misses differ, so they are not used for comparison
- The attempt of 2026-10-30 in §4.4 (a heap with 16 KiB chunks in a random physical order) did not help, we think, because it was a random order within 448 MiB, not the allocation-order form (cycling through regions 1 GiB apart). In the table above, random-order reads are as slow as physical-order reads too

**3. Putting KVM's guest RAM into one region slows KVM down to bare-metal speed.** The kernel attaches its interleave policy to anonymous mappings, so changing the process policy (`tools/dramwr/mempol.c`, `mempol_preload.c`) had no effect. With QEMU's `-object memory-backend-ram,host-nodes=4-6,policy=bind` the guest RAM was put on nodes 4–6 (filling one node at a time), alternating 2 runs each (`evidence/numa-20261031-1606-kvm.txt`)

| KVM, speedtest1 size 400 | Run 1 | Run 2 |
|---|---|---|
| Default (interleaved over 8 nodes) | 19.625 s | 19.616 s |
| Interleaved over 0–7 (explicit) | 19.620 s | 19.609 s |
| **Bound to nodes 4–6** | **20.350 s** | **20.265 s** |

- Bound, it is 3.3–3.7% slower, most of the 4.4% gap to bare metal (20.455 s)

**4. Spreading the bare-metal heap the way Linux does makes bare metal 3.3% faster, leaving 0.9% to KVM.** To the build that runs speedtest1 on a separate TLSF heap (`APPRPISQLITE_SCATTER` of §4.4) we added a form (4) that takes 64 MiB from each of 7 different 1 GiB regions and lays out 16 KiB chunks from them in turn, mapped at 1 TiB with 4 KiB pages. For comparison, the form with the same 4 KiB pages in physical order (2) was measured too (`evidence/interleave-20261031-1615-baremetal.txt`, alternating, 2 runs each, original firmware)

| Bare metal, speedtest1 size 400 | Run 1 | Run 2 |
|---|---|---|
| Normal (contiguous, 1 GiB and 2 MiB mappings) | 20.465 s | 20.486 s |
| Separate heap, physical order (4 KiB pages, `scatter2`) | 20.865 s | 20.844 s |
| **Separate heap, spread over 7 regions of 1 GiB (4 KiB pages, `scatter4`)** | **19.802 s** | **19.803 s** |

- Spread, it is 3.3% faster than the normal build and 5.0% faster than the same mapping in physical order. The gap to KVM (19.62 s) went from 4.4% to 0.9%
- **Most of the reason bare metal was slower than KVM was placement in DRAM, not the CPU.** Because the Pi 5 Linux spreads pages with `numa=fake=8 numa_policy=interleave`, native and KVM run faster, and bare metal, using contiguous physical addresses, did not get that benefit
- The remaining 0.9% is probably the TLB misses of 4 KiB pages (the physical-order build is 1.9% slower than the normal one). Spreading in 16 KiB chunks rules out large 2 MiB or 1 GiB mappings. Spreading in 64 KiB chunks with the contiguous bit was not tried at this point (item 5 does)
- As a condition of the three-way comparison, unless bare metal gets this spreading or KVM and native lose it, the comparison measures the difference in DRAM placement. Following the Pi 5 Linux default, bare metal was given the spreading (2026-10-31, §1.2)

**5. Spreading works with units of 64 KiB to 2 MiB too, which allows larger mappings.** The spreading unit was changed (`APPRPISQLITE_SCATTER_CHUNK_KB`). From 64 KiB, groups of 16 4 KiB pages get the contiguous bit; 2 MiB is mapped with 2 MiB blocks (`include/remap.h`). Alternating, 2 runs each (`evidence/interleave-unit-20261031-1736-baremetal.txt`)

| Bare metal, speedtest1 size 400 | Run 1 | Run 2 | Mapping |
|---|---|---|---|
| Normal | 20.484 s | 20.467 s | 1 GiB and 2 MiB blocks |
| 16 KiB units | 19.789 s | 19.796 s | 4 KiB pages |
| **64 KiB units** | **19.518 s** | **19.549 s** | contiguous bit (64 KiB) |
| 256 KiB units | 19.536 s | 19.521 s | contiguous bit (64 KiB) |
| 2 MiB units | 19.582 s | 19.560 s | 2 MiB blocks |

- Even with 2 MiB units almost all of the DRAM gain remains. 64 KiB and 256 KiB are fastest, 4.6% faster than the normal build. The difference from 16 KiB (1.3%) is the TLB misses
- For bare metal in the three-way comparison, the 64 KiB build (`rpi-size400-tlsf-aor-strcspn-ssbs-scatter4-64k-quiet-result`) is used (§1.2)
- The first try (evening of 2026-10-31) asked for 8 regions, but the bare-metal heap reaches only 7, and every run had fallen back to the normal heap. That record was deleted and the runs were redone with 7 regions

**6. What decides the speed: physical address bits 30–32, and only for writes.** The same 32 MiB of virtual memory was mapped with 4 KiB pages at a new address for each set, so TLB misses are the same, and written and read in virtual order; only the physical address of each 16 KiB chunk changes (`APPRPIHELLO_BENCH_DRAMBIT`, `evidence/drambit-20261101-0743-baremetal.txt`, range of 3 runs; runs of one set differ by at most 4%. The 2 runs before the allocation was changed to reach bits 26 and 27 are in `drambit-20261031-2145-baremetal.txt`)

| Physical address of consecutive 16 KiB chunks | Write (GB/s) | Read (GB/s) |
|---|---|---|
| Contiguous | 6.3–6.5 | 14.0–14.1 |
| One bit alternating, bits 14–29 | 6.1–6.6 | 14.0–14.6 |
| **One bit alternating, bit 30, 31 or 32** | **8.9–9.2** | 14.1–14.3 |
| In turn from 2, 4, 6 or 7 regions of 1 GiB | 9.0–9.3 | 14.1–14.3 |
| 7 regions, next region every 64 KiB | 6.9 | 14.5–14.6 |
| 7 regions, next region every 256 KiB to 8 MiB | 6.3–6.6 | 14.5–14.6 |

- Bits 30–32 are the 1 GiB regions, and two regions give the whole gain. Item 9 measures what these three bits select. Public accounts of the NUMA emulation report the speed gain without establishing the mechanism
- **Correction to item 2: for one core reading in order, reads do not depend on placement (random order and several cores: item 10).** In virtual order, reads stay at 14 GB/s in every set. The 26% drop in item 2 came from the sorted set visiting pages out of virtual order, as the random-order set did; only its write result (6.3 GB/s) carries over
- **Unexplained at the time (measured in item 10):** in this sequential kernel the gain is gone at 64 KiB units, but speedtest1 keeps it with units up to 2 MiB (item 5). speedtest1 does not write in one sequential stream, so its accesses change region anyway, but this was not measured. What happens inside the memory controller cannot be seen from the CPU
- The heap reaches 7 regions because the boot page tables map 3–4 GiB as device memory (the Pi 4 peripherals window, `rpi_bpt64.S`)

**7. Spreading the whole default heap (`RPI_HEAPSPREAD`, `rpi-baremetal-port/heapspread.c`).** A first early initcall replaces the default allocator with one on spread memory, for any application; it is off by default. Heap addresses are then no longer physical, so DMA memory must not come from it; `rp1gem.c` uses static buffers and copies. The scheduler keeps the allocator ukboot gave it, so the stacks and TLS of all threads stay on the old, contiguous heap, as does everything allocated before the initcall. With fewer than 2 regions it gives its blocks back and keeps the old heap.

| Bare metal, alternating, 3 runs each | |
|---|---|
| speedtest1, only its heap spread | 19.535, 19.504, 19.517 s |
| speedtest1, whole default heap spread | 19.508, 19.511, 19.511 s (difference within the variation) |

Record: `evidence/aligned-sqlite-20261101-1126.txt`. In the 2026-10-31 record of the earlier image (`aligned-sqlite-20261031-2230.txt`) the whole-heap build was 0.15% faster; that did not reproduce.

Checked: every address `rp1gem.c` gives to DMA, through all the calls of `dma_addr()`, is a static ring (`nc_area` or a static array) or buffer (`rx_buf`, `tx_buf`); TX and RX copy between those and netbufs. The other drivers that run on the Pi (`rpirng.c`, `rpiwdt.c`, `rpiuart0.c`) neither allocate nor use DMA. The virtio drivers are linked in this build too, but the Pi has no virtio device; on a machine with one, spreading would break this assumption (not tried). The give-up path has the same lowest memory for the measurements on QEMU virt as the unspread build (570–580 MiB), so its blocks are returned

**8. nginx and the small server: spreading changes at most 2%.** A wired client machine (called `client` here), one round being native → KVM → bare metal → bare metal spread, 3 rounds, 8 s per `wrk` (final images, morning of 2026-11-01, `evidence/aligned-nginx-20261101-1132.txt`, `aligned-net-20261101-1153.txt`). Mean (range) in req/s, with bandwidth in MiB/s (nginx) and Mbit/s (small server)

| nginx (TLSF) | Concurrency 1 | Concurrency 8 | Reconnect per request | `/1m.bin` |
|---|---|---|---|---|
| Native | 5,515 (5,508–5,519) | 45,514 (45,506–45,522) | 3,394 (3,391–3,395) | 111.6 |
| KVM | 4,300 (4,237–4,348) | 26,788 (26,393–27,017) | 2,354 (2,349–2,358) | 112.9 |
| Bare metal | 8,335 (8,294–8,382) | 53,859 (53,572–54,060) | 4,541 (4,525–4,552) | 110.8 |
| Bare metal, spread | 8,394 (8,342–8,429) | 54,266 (54,090–54,430) | 4,517 (4,467–4,548) | 112.0 |

| Small server (`rpi-net-port`) | Concurrency 1 | Concurrency 8 | Reconnect per request | source / sink (Mbit/s) |
|---|---|---|---|---|
| Native | 6,318 (6,315–6,323) | 49,779 (49,754–49,819) | 3,337 (3,332–3,344) | 935 / 935 |
| KVM | 4,955 (4,896–4,989) | 36,245 (36,015–36,574) | 605 (585–617) | 922 / 943 |
| Bare metal | 10,823 (10,820–10,826) | 78,886 (78,044–79,473) | 642 (633–652) | 942 / 941 |
| Bare metal, spread | 10,818 (10,815–10,824) | 78,774 (78,392–79,068) | 656 (653–661) | 943 / 941 |

- All builds ran through without a stall. Spreading changes the means by about 1% or less, except reconnecting on the small server (2%). The 3-run ranges do not overlap for that and for nginx at concurrency 8 (0.8%), but the order of the runs was the same each round. These workloads probably spend little time on DRAM bandwidth, and bandwidth is capped by the 1 Gbit/s link
- At concurrency 1 and 8, bare metal is fastest and KVM slowest on both servers.
- **Values fall sharply when the client is loaded by other work.** `client` sometimes carried unrelated load, at known times. There was none during the table's morning session (11:32–12:13). On the night of 2026-10-31 there was from 19:42 to 23:05, overlapping all of nginx (22:37–22:58, `aligned-nginx-20261031-2237.txt`) and round 1 of the small server (`aligned-net-20261031-2258.txt`): nginx on bare metal at concurrency 8 gave 34,837 req/s, with p99 up to 34 ms. On 2026-11-01 other load started at 12:19, right after native (49,611 req/s) finished, and the small server on bare metal then fell to 46,961 req/s (`aligned-net-20261101-1218.txt`, `aligned-nginx-20261101-1225.txt`). The difference with and without spreading stayed small throughout
- **On the small server at concurrency 8, the bare-metal value is limited by `wrk` on the client.** Values close to the 62,000 req/s of rounds 2 and 3 that night (from 23:06) appear with the same image when the CPUs of `wrk` change. The client has 4 cores; the shell uses CPUs 0 and 1 (2 and 3 are isolated), and the eth0 interrupt thread is on CPU 0. 6 seconds each (`evidence/clientpin-20261101-1553.txt`). Against 75,205–79,218 req/s by default, `taskset -c 2,3` gives 82,320–83,123 (72,992 once) and `-c 1,2` gives 62,063–63,120 (p50 98–107 µs, close to 97–98 µs that night). The same change moves native only to 47,299–49,876 and bare-metal nginx to 51,982–53,664. KVM was not tried. Concurrency 1 is the same that night and now. So the 79,000 in the table is not the server's limit: the server reaches at least 82,300 req/s. The procedure is unchanged, to keep the comparison
- Three rounds from 15:27 on 2026-11-01 (7 minutes after the other load on the client ended at 15:20) reproduce the morning table: bare metal 78,053–79,136, spread 78,726–78,824, native 49,724–49,807, KVM 36,200–36,439 (`evidence/aligned-net-20261101-1527.txt`). But it is not established that `wrk` placement caused that night's drop. The CPUs of `wrk` that night were not recorded; p99 that night was 227–240 µs, against 188–194 µs with `-c 1,2`; native that night was 51,300–51,661 req/s, higher than the 47,299–49,876 with `-c 1,2`. The other load had ended at 23:05
- Do not compare values taken while the client is loaded by other work; check the client's load first. We matched the times of our records with this client against the known times of the other load. The only overlaps with network measurements are those described here, 22:37–23:05 on 2026-10-31 and 12:19–15:20 on 2026-11-01; the values of 2026-10-24 to 26, such as `rpi-nginx-port` README §3, do not overlap. Load that left no trace would not be seen this way
- The values are not comparable with the 2026-10-25 table in `rpi-nginx-port` README §3 (different builds; the client kernel may also differ, not checked)
- In the nginx record, the heading after each bare-metal RAM log (`## spread`, or the native heading of the next round) starts with a NUL byte, so a search for lines starting with `#` misses it

**9. Inferred role of each address bit: bits 13–29 select the row, bits 12, 30 and 31 the bank, and bit 32 a further unit (2026-11-01).** Alternating between two addresses in different rows of one bank takes longer, because the row is closed and opened every time (the DRAMA method). On native Linux we alternately read or wrote address pairs that differ in chosen physical address bits, evicting them with `dc civac` each iteration (`tools/dramwr/drambank.c`; it writes no system registers). Each mask is the median over 16 addresses, in ns per iteration (one access to each address). In the last two runs all 279 masks fall into these four groups (`evidence/drambank-20261101-1550-1-native.txt`, `-1552-2-native.txt`)

| Bits flipped | Read | Write | Reading |
|---|---|---|---|
| any of bits 6–11 | 142.8 | 206.0–206.6 | same row |
| only bits 13–29 | 203.2 | 326.6–327.0 | other row, same bank |
| includes 12, 30 or 31, not 32 | 146.8–148.2 | 211.8–212.2 | other bank |
| includes 32 | 148.6–148.8 | 206.6 (one mask 211.6) | other rank or channel |

- The count fits: 6 bits for the 64-byte cache line, 6 within the DRAM row, 17 for the row, 3 for the bank (8 banks), 1 for bit 32, 33 bits = 8 GiB in all. This measurement cannot tell whether bit 32 is a rank or a channel. Bits 6–11 cannot be called "same row" outright either: a bit selecting another channel among them could take the same time
- We found no XOR hashing in what we measured. With hashing, a mask flipping a row bit and a bank bit together would return to the same bank and be slow, and none is. Combinations of three or more bits were measured only among bits 12, 13 and 29–32
- **Relation to item 6.** Contiguous physical memory stays in the two banks of bit 12 within 1 GiB. Flipping bits 14–29 only changes the row, so it does not help; flipping bits 30–32 moves to another bank or rank, so it does. This agrees with these results; item 10 tests the mechanism. Against a same-row pair, the difference is about 120 ns on writes and about 60 ns on reads per access to both addresses
- Still unknown: why reads to another bank fall into two levels on native Linux, 146.8 ns and 148.2 ns. One mask (bits 17+30) changes level between two runs, and bare metal has a single level of 146.7–146.8 ns, so this is not a property of the bits. The bank reading rests on timing, not on a document. Why writes with bit 6 alone are about 0.6 ns shorter is unknown too. The first run (`drambank-20261101-1548-native.txt`, before addresses were chosen per mask) had outliers for masks with bits 19–21, up to 220 ns on reads and 229 ns on writes; the later two have none

**10. Write speed appears to depend on how many rows of one bank mix in the range being written out (2026-11-01).** To test the explanation in item 9, on bare metal we mapped 32 MiB of virtual memory with 4 KiB pages at different physical placements and wrote and read it in order (`APPRPIHELLO_BENCH_DRAMPAT`, `defconfigs/rpi-drampat`, `evidence/drampat-20261101-2123-baremetal.txt`; ranges of 3 runs about 3 minutes apart, GB/s. The cleaning table alone is from the later code, `-2140-baremetal.txt`; the first two tables agree there). The bit-pair measurement on bare metal gives the same four classes as item 9 (same row 142.7 and 206, other row 203.1 and 327, other bank 146.7 and 212, bit 32 148.6 and 206.6; read and write, ns)

| Placement every 4 KiB | Banks (by the inference in item 9) | Write | Read |
|---|---|---|---|
| Bit 12 fixed | 1 | 3.64–3.66 | 14.1 |
| Contiguous (bit 12 changes) | 2 | 6.50–6.59 | 14.0 |
| Bit 12 fixed, one of bits 30, 31, 32 alternating | 2 | 6.17–6.45 | 14.2 |
| Contiguous, bit 30 alternating | 4 | 11.02–11.05 | 14.1 |
| Bit 12 fixed, bits 30 and 31 in turn | 4 | 10.77–10.89 | 14.0 |

| Written per region before moving on (bit 30 alternating) | 4 KiB | 8 KiB | 16 KiB | 32 KiB | 48 KiB | 64 KiB | 128 KiB | 1 MiB |
|---|---|---|---|---|---|---|---|---|
| Write | 11.0 | 11.0 | 9.0–9.2 | 7.6–7.7 | 7.2–7.3 | 6.9–7.0 | 6.6–6.7 | 6.4 |

| Unit cleaned with `dc cvac` | None | 4 KiB, no `dsb` | 4 KiB, reverse order | 4 KiB | 16 KiB | 16 KiB, no `dsb` | 64 KiB |
|---|---|---|---|---|---|---|---|
| Contiguous (2 banks) | 6.2–6.4 | 8.94–8.95 | 6.10 | 6.69–6.70 | 7.83 | — | 4.81–4.83 |
| Bit 12 fixed (1 bank) | 3.65–3.66 | 8.98–9.01 | 5.74 | 6.60–6.61 | 5.26 | 5.41–5.45 | 3.39–3.43 |

- **The number of banks matters; bits 30–32 are not special.** With 1, 2 and 4 banks, writes reach 3.65, 6.4 and 11 GB/s. With bit 12 fixed, any of bits 30–32 gives the same two-bank speed as contiguous memory. Contiguous memory already uses two banks through bit 12, so only bits 30–32 can add more
- **Writing out 4 KiB at a time removes the effect of the bank count.** One bank goes from 3.65 GB/s to 9.0 GB/s when cleaned every 4 KiB without `dsb`, the same as two banks. As this holds with or without `dsb`, stalling the flow is not the reason. Reversing the order inside 4 KiB leaves a 6% difference, so order inside one row matters little. Cleaning every 16 KiB in address order brings the difference back, 7.83 against 5.26 GB/s, so leaving the caches in address order is not enough. `dc zva`, which writes without fetching, stays at 6.2–6.4 GB/s, so fetching before the write is not the cause either. From this we infer that writes slow down when other rows of the same bank mix in the range being written out, and test it directly below
- **Why one core reading in order does not depend on placement.** Reads reach 14.1 GB/s even with one bank, so one bank alone does not limit them. Read requests go out in address order with few row changes, so we think the limit lies outside the DRAM. Several cores differ (below)
- **Why large units lose the gain.** The table by amount C fits well if a fraction f = 12 KiB / C of the time runs at the 4-bank speed and the rest at the 2-bank speed (f × C from the 8 KiB and 1 MiB values is 11.3–13.4 KiB for 16–128 KiB). If about the latest 12 KiB is being written out, this also agrees with the difference returning at 16 KiB, and with 4 banks split every 4 KiB not mixing rows of one bank. Whether this range lies in the memory controller or the bus is unknown. This is a fit, not a direct measurement
- Eight banks every 4 KiB were not measured (3–4 GiB is mapped as device memory, so the address combinations are missing). The reason for speedtest1 is below
- **Values not to rely on.** The cleaning speed itself changes with the shape of the code: 4 KiB with `dsb` gives 8.22 and 7.61 GB/s in `-2123`, and 6.69 and 6.60 GB/s in `-2140`, where the per-line loop changed. So compare only one and two banks of the same run. Per-line `dc cvac` gives 8.87 GB/s in some runs and 2.1–2.2 GB/s in others for the same operation (`-2109`, `-2117`), for no known reason, and is not used as evidence. In some runs reads fall to 10 GB/s late on (`-2109`, `-2117`, and in `-2140` from cleaning at 512 KiB and the last checks). A 3-minute pause did not prevent it in `-2140`, though `-2123` had none. Those runs recorded no clock; the likely cause is the firmware lowering the ARM clock about 60 s after boot (item 12), though the fall there reaches 10.1–10.6 GB/s against 10.8–11.0 and `-2123`, as long as `-2117`, had none, so this is not shown for these runs. Values after the fall are not used. `-2103` to `-2117` predate a fix to the address calculation: their `a14_16k` and `a20_16k` sets have overlapping pages and are unusable

- **Changing how rows mix directly confirms the inference above.** Writing and cleaning 4 KiB (64 lines) at a time, we changed only how many rows the 4 KiB is split into (`APPRPIHELLO_BENCH_DRAMMIX`, `evidence/drammix-20261101-2228-baremetal.txt`, ranges of 3 runs, GB/s). Mixing rows of one bank slows writes; splitting over other banks costs nothing against one row. Within one bank, row after row beats line by line (5.7 against 3.6) but does not reach the 10 GB/s of one row. This shows directly that the cause is other rows of the same bank mixing

| Where the 4 KiB goes | 1 row | 2 rows, one bank | 4 rows, one bank | 2 rows, other banks | 4 rows, other banks |
|---|---|---|---|---|---|
| Line by line in turn, cleaned | 9.99–10.09 | 3.57–3.58 | 2.29–2.35 | 10.02–10.04 | 10.21–10.29 |
| Row after row, cleaned | same | 5.70–5.78 | 4.28–4.42 | 10.32–10.36 | 10.09–10.26 |
| Line by line in turn, not cleaned | 3.60–3.65 | 2.34–2.35 | 1.61–1.62 | 3.90–3.97 | 4.82–4.90 |

- **Speed falls once there is more than one row per bank.** Cleaning in address order without `dsb` at different units, contiguous memory (two banks, 8 KiB is one row each) holds about 9.7 GB/s up to 8 KiB, and bit 12 fixed (one bank, 4 KiB is one row) up to 4 KiB, and falls beyond. The number of row changes is the same at every unit, so what matters is several rows of one bank in one write-out. What produces this (reordering in the memory controller, say) cannot be seen from the CPU

| Unit cleaned (no `dsb`) | 4 KiB | 8 KiB | 12 KiB | 16 KiB | 32 KiB |
|---|---|---|---|---|---|
| Contiguous (2 banks) | 9.71–9.77 | 9.75–9.76 | 8.89–8.93 | 8.17–8.20 | 6.26–6.31 |
| Bit 12 fixed (1 bank) | 9.70–9.75 | 6.77–6.81 | 5.90 | 5.45–5.49 | 4.08–4.09 |

- **Why speedtest1 keeps the gain with 2 MiB units.** Writing pages in a random order keeps the gain at any spreading unit. Sequential writes lose it as units grow to 1 MiB because they stay in one region for long; in a random order the regions change anyway. speedtest1's own order was measured in item 11

| Random order | Bit 12 fixed (1 bank) | Contiguous (2 banks) | Bit 30 alternating, units 4 KiB to 8 MiB (4 banks) | Bits 30 and 31 in turn, 2 MiB units (8 banks) |
|---|---|---|---|---|
| Write | 3.64–3.65 | 5.40–5.46 | 7.58–7.67 | 9.68–9.69 |
| Read | 5.38 | 6.02–6.05 | 6.10–6.15 | 6.09–6.10 |

- **Reads too depend on placement when not sequential or on several cores.** Random-order reads above lose about 11% on one bank. On native Linux we also ran cores together with 32 MiB each (`tools/dramwr/dramcores.c`, `evidence/dramcores-20261101-2240-native.txt`, two rounds per set, total GB/s, virtually contiguous). Reads on one core are the same, but on 4 cores one region gives 7.3 GB/s against 12.7 GB/s spread over all regions, 1.75 times. "Reads do not depend on placement" in item 6 holds only for one core reading in order

| Cores | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| Read, one region | 14.6 | 11.3 | 8.7 | 7.3 |
| Read, spread over all regions | 14.6 | 13.7 | 13.2 | 12.7 |
| Write, one region | 6.1 | 5.1–5.2 | 4.5 | 4.0 |
| Write, spread over all regions | 9.1 | 9.9 | 10.1 | 9.6–9.7 |

- Temperature: the DRAMMIX runs start at 49.9–53.2 °C and end at 59.3–62.0 °C, with the ARM clock measured by the firmware at 2400 MHz throughout (read only). Reads did not fall in them. Whether the fall in `-2140` and others comes from temperature is not established; no temperature was recorded in those runs

**11. speedtest1's own order: its writes reaching DRAM rarely stay in a page, and the gain from spreading shrinks when that order is taken away (2026-11-02).** Item 10 inferred why speedtest1 gains from spreading from a random-order test. To measure its own order, we ran the same image as KVM (`sqlite_qemu-virt-tlsf-aor-strcspn-ssbs-quiet`, size 400) under QEMU TCG with a plugin that records memory accesses from main (`rpi-sqlite-port/tools/memorder/`), and simulated the L1D, L2 and L3 to get the accesses that would reach DRAM. The DRAM bank and row are those inferred in item 9, and the two placements are applied to the same stream (`evidence/memorder-20261102-0725.txt`)

| Consecutive writes to DRAM (52.2 M) | Same bank and row | Same bank, other row | Other bank |
|---|---|---|---|
| Contiguous | 16.2% | **56.8%** | 27.0% |
| Spread (64 KiB in turn over 7 regions) | 16.2% | **7.7%** | 76.1% |

- Only 8.3% of consecutive writes go to the next line, 80.4% move more than 16 pages (4 KiB), and a page receives 1.19 writes per visit. Regions change anyway, as in the random-order test of item 10, though that test writes whole 4 KiB pages at each visit. Spreading turns most same-bank row changes into bank changes. With a simulated L3 of 1 or 4 MiB, the 56.8% becomes 58.5% or 55.0%
- Reads are 193.4 M and differ less: same bank, other row is 9.6% contiguous and 1.5% spread, and 70.8% stay in the same page

To see on hardware what this order does, a native program replays the accesses leaving the simulated L2 (a read as a load, a write-back as `dc zva`) on 16 KiB pages chosen by physical address (`rpi-sqlite-port/tools/memorder/dramreplay.c`, 347 M accesses). The loop does nothing else except read the trace itself, and the accesses pass through the real caches. Medians of seconds per pass; each ranged within 0.05 s except one first-round 4.463

| Replay, native (core 2) | Reads and write-backs | Reads only | Write-backs only |
|---|---|---|---|
| One 1 GiB region, physical order | 6.06 s | 3.47 s | 2.88 s |
| One region, pages in a random order | 6.06 s | 3.48 s | 2.87 s |
| 64 KiB in turn over 7 regions | **4.22 s** | 3.18 s | **0.96 s** |
| 2 MiB in turn over 7 regions | 4.39 s | 3.20 s | 1.20 s |

A second run gave the same values, and another region as the "one region" gave 6.06 s and 2.88 s, so the region itself does not matter. To test the order itself, we sorted the write-backs by address within runs of N accesses, keeping the same accesses in each run

| Write-backs only, sorted within runs of | Not sorted | 4,096 | 65,536 | 1,048,576 | 16,777,216 |
|---|---|---|---|---|---|
| One region, physical order | 2.87 s | 1.89 s | 0.91 s | 0.91 s | 0.49 s |
| 64 KiB in turn over 7 regions | 0.96 s | 0.88 s | 0.66 s | 0.67 s | 0.41 s |
| Ratio | 3.0 | 2.1 | 1.4 | 1.4 | 1.2 |

- **The replay agrees with the real runs in direction.** Spreading gains, and random order within one region gains nothing, as in the real runs (§4.4: shuffled within the heap +0.2%; item 4: 20.85 s in order, 19.80 s spread). With 2 MiB units most of the gain remains, also as in item 5
- **The gain depends on the order.** Sorting makes the one-region replay much faster and the gain from spreading much smaller. It does not go to 1, and sorting also merges repeated writes to a line in the caches, so the drop is not due to the order alone
- **Writes give most of the gain.** Replayed separately, write-backs gain 1.92 s and reads 0.29 s. The 1.84 s of the mixed replay is less than their sum
- **The size is not reproduced, and this does not show that the order is the whole reason.** The replay gains 30% and 1.84 s, the real run 5% and 1.05 s. The replay has none of the other work between accesses, and its stream is thinner than the real one (below). The comparison also differs in conditions: the real 1.05 s is 16 KiB units on 4 KiB pages, the replay 64 KiB units on 16 KiB pages. The real 64 KiB and 2 MiB runs differ in TLB entries as well (item 5)
- **Limits of the simulation.** The caches use LRU with no prefetchers or write streaming; L2 does not invalidate on L3 eviction, clean lines evicted from L2 are not passed to L3, and instruction fetches do not share L2 and L3. Against the PMU at size 400 on KVM (§4.9): DRAM writes 52.2 M against 52.9 M L3 write-backs agree, but reads reaching DRAM are 193.4 M against 318.5 M L3 misses, and accesses to L3 are 346.9 M against 1,118.7 M. Prefetches and clean evictions could account for these gaps, but this was not measured. So the order of writes is better supported than that of reads, and the trace lacks most of the real L3 traffic (the replay on real caches does make it, item 12). The bank layout is an inference (bit 32 is counted as a bank here, though its role is unknown). Under QEMU the touched memory is 360 MiB in three pieces, closed up into one range for both placements, whereas the real runs use a 448 MiB heap of their own, so individual addresses differ

**12. About 60 s after the start of the program the firmware lowers the bare-metal clocks, which slows reads and, we think, causes a step in network speed (2026-11-02).** An image repeats one measurement every 8 s from boot (`APPRPIHELLO_BENCH_DRAMTIME`, `rpi-baremetal-port/dramtime-run.sh`, read-only firmware tags, `evidence/dramtime-20261102-baremetal.txt`). Times count from the start of the measurement, shortly after boot. The first two rows are the same in 3 runs:

| After boot | Write | Read | Loop without memory | ARM, core (measured by firmware) | Temperature |
|---|---|---|---|---|---|
| Up to 56 s | 6.3–6.6 GB/s | 14.0–14.4 GB/s | 83.3 ms | 2400, 910 MHz | 59–65 °C |
| From 56–64 s | 5.8–5.9 GB/s | 10.8–11.0 GB/s | 133.3 ms | 1500, 500 MHz | 55–61 °C |
| `arm_freq_min=2400` in tryboot.txt, with or without `core_freq_min=910`, to 168 s (1 run each) | 5.4–5.7 GB/s | 14.0–14.7 GB/s | 83.3 ms | 2400, 500 MHz | to 66 °C |
| `core_freq_min=910` alone in tryboot.txt (2026-11-04, once) | 5.4–5.9 GB/s | 14.0–14.4 → 10.9–11.0 GB/s | 83.3 → 133.3 ms | 2400, 500 MHz → from 56 s 1500, 500 MHz | up to 60 °C |
| `force_turbo=1` in tryboot.txt (2026-11-04, once) | 6.3–6.6 GB/s | 14.0–14.7 GB/s | 83.3 ms | 2400, 910 MHz up to 168 s | up to 69 °C |

- **Temperature does not explain it.** It rises 2–3 °C over the first 48 s and the fall comes at 60–65 °C, `throttled` reads 0 before and after (recorded in the last default run), and with the minimum set the clock stays up at the same or higher temperature. That the firmware holds a boot-time turbo for a fixed time is our reading; we did not find it stated. Linux was not checked in this way: its measurements use the performance governor
- **The minimum has a cost.** With `arm_freq_min=2400`, alone or with `core_freq_min=910`, core reads 500 MHz from the start and writes are 5.4–5.7 GB/s instead of 6.3–6.6. So it keeps reads at 14 GB/s but is not the same state as the first minute. On 2026-11-04, `core_freq_min=910` alone left core at 500 MHz from the start, with ARM dropping to 1.5 GHz from 56 s; `force_turbo=1` kept ARM at 2.4 GHz and core at 910 MHz up to 168 s, with writes at the first minute's 6.3–6.6 GB/s (`throttled` 0, `rpi-baremetal-port/evidence/dramtime-20261104-corefreq.txt`). `MBOX_ARMMAX` was not tried
- **The network step very likely has the same cause.** With `wrk -t2 -c8` repeated from `pi5b`, bare metal gives 107,000 req/s (p50 70 µs) and then steps to 87,000 (p50 83 µs); from `client` 78,000 to 71,700 (p50 86 to 99 µs). The step occurs at the same point on both heap images, and waiting 70 s without traffic gives the lower value at once, so it follows time, not requests. With `arm_freq_min=2400` it does not occur: 105,200–106,500 in all 16 runs, p50 72 µs (`evidence/clientplace-20261102-*.txt`, `clientstep-20261102.txt`). The clock was not recorded in these network runs
- **Earlier values.** No `cpu_hz_end` in the evidence is below 2.40 GHz and no `st_main_ns` is above 45 s. By the order of the scripts, the network and nginx tables end about 35 s after HTTP answers, before the step, which came about 55 s or more after that; no clock was recorded in them. Any longer bare-metal run is at 1.5 GHz unless the minimum is set
- **The clients.** From `pi5b` (a Pi 5) bare metal reaches 107,000, so the 79,000 of the tables is limited by `client`; native gives 49,600–52,900. `pi5b` keeps the ondemand governor. The tables were not re-measured
- **The night's 62,000 is still unexplained.** Its p50 (96–98 µs) is near the value after the step (99 µs), but the runs came about 10 s after HTTP answered, well before the step, and that night's concurrency-1 p50 stayed at the usual 91 µs (the step adds about 3 µs from `pi5b`; not measured from that client). Native also differed that night (51,660 req/s, p50 143 µs), and no wrk placement reproduced it (clean runs 48,000–50,000). wrk's CPUs showed no relation to the step in snapshots taken during the runs. That client is no longer used, so we stop here. Unrelated load was seen on it at 10:50 and may have overlapped from 10:43; values with p99 above 1 ms from that period are not used

**Item 11's two open points.** The replay was rerun with instruction gaps from the trace (`memorder.c gaps=`) as a loop without memory before each access, scaled by a factor (`evidence/memorder-20261102-0725.txt`)

| Factor | 0 | 0.2 | 0.4 | 0.46 | Real |
|---|---|---|---|---|---|
| One region, in order | 7.16 s | 13.48 s | 19.66 s | 21.43 s | 20.85 s |
| 16 KiB in turn over 7 regions | 5.43 s | 12.36 s | 18.71 s | 20.55 s | 19.80 s |
| Difference | 1.73 s | 1.12 s | **0.94 s** | 0.88 s | **1.05 s** |

- **The difference comes close to the real one once other work is in.** A factor of about 0.44 gives the real times, with a difference of about 0.90 s, about 86% of the real one; between 0.2 and 0.46 it is 0.88–1.12 s. The factor is fitted to the total time and is not an instruction rate: gaps are capped at 2,040 instructions and rounded down to eights, keeping 67.7 G of 81.75 G instructions, and at 0.4 the loop alone would take 22.6 s (2 cycles per step) but adds 12.5 s, so it overlaps with memory waits or is otherwise not additive. Pages are 16 KiB against 4 KiB in the real runs. So under these assumptions the order of memory accesses is enough to give a difference of the real size, which also accounts for the over-estimate in item 11; it does not prove there is no other contribution. 0.46 had one round, 0.4 two
- **Most of the L3 gap arises in the real caches, not from a missing part of the stream.** Counting on the core PMU during the replay at 0.4: L3 accesses 1,058 M (DSU PMU in the real run 1,118.7 M, trace 346.9 M), L3 misses 401 M (real 318.5 M, simulation 193.4 M), L2 write-backs 478 M (trace, with clean evictions: 272 M; no real figure). The two PMUs differ, the counts move with the factor (992–1,069 M), and the replay's reads of its own trace add about 27 M lines by estimate, so only the total is close, and its make-up is not: misses are 26% higher, cause unknown. Instruction fetches do not explain the gap (a trace with them differs by 0.4 M L3 reads). The rest is likely prefetch, which we cannot switch off without writing an implementation-defined register. So the read order remains less certain than the writes
- L3 write-backs read 0 on the core PMU (`l3wb`), so DRAM writes were not compared this way

### 4.11 What removes the 23.67 ms steps (2026-10-31)

§4.6 item 4 found that the same computation runs at speeds in steps of 0.32%, and that interrupts remove the steps. To find which part of an interrupt does it, the same computation (0.74 s) was cut into 250 slices (about every 3 ms, the interval of the 250 Hz interrupts that removed the steps) and, without interrupts, one operation was put between slices (`APPRPIHELLO_PWSTEPS_KICK`, `defconfigs/rpi-pwsteps-kick1` to `8`, `evidence/pwsteps-kick-20261031-1625-baremetal.txt`). Each build ran 24 times plus 24 times with the instruction cache invalidated, 48 runs

| Between slices | Runs over 0.1% slower than the build's shortest (of 48) | Spread |
|---|---|---|
| (reference) no slices | 17 | 3 steps (+0.97%) |
| nothing (only the slice loop) | 45 | 1 step |
| DSB SY | 11 | 1 step |
| ERET (an exception return without an exception entry) | 10 | 1 step |
| SEVL alone | 35 | 1 step |
| unrelated branchy code | 47 | 1 step |
| **SEVL + WFE** | **0 (both times)** | **within 0.006%** |
| **SVC #0 (our own vector table that returns at once)** | 47 (the same pattern both times) | 46 of the 47 after the first run on the same step |
| no slices, one SEVL + WFE before each run | 19 | 3 steps |
| (reference, 2026-10-30) 250 Hz interrupts | 0 | within 0.026% |

- The step became constant only with repeated interrupts, SVCs (an exception entry and return) or WFEs. ISB (the 1000 slices of 2026-10-29 had an ISB between them), ERET, DSB and other code left the steps. A single WFE before each run also left them, so the speed step can change in the middle of a run, and repeated exception entries or WFEs stop it changing
- The step it settles on was the build's shortest with interrupts and one step above with WFE. Each step also moves by about 0.8% with the build's code placement (the builds' shortest runs are 39.44–39.89 M ticks), so step heights cannot be compared between builds
- A CPU-internal state shared by exception entry and WFE, and not by exception return, ISB or DSB, decides the step. What it is is not known. The effect on speedtest1 is small: interrupts change it by −0.2 to −0.25% (§4.4)

**More operations between slices (2026-11-04).** To narrow down what exception entry and WFE share, five more operations were put between the slices in the same way (`defconfigs/rpi-pwsteps-kick9` to `13`, `pwsteps-kick.sh`, `evidence/pwsteps-kick-20261104-2248-baremetal.txt`), one run of 48 units each

| Between slices | Units more than 0.1% slower than the version's fastest (of 48) | Spread without the first unit |
|---|---|---|
| TLBI VMALLE1 + DSB + ISB (invalidate the TLB) | **0** | **0.004%** |
| IC IALLU + DSB + ISB (invalidate the instruction cache) | 3 | 0.654% (steps remain) |
| CLREX (clear the exclusive monitor) | 45 | 0.368% (steps remain) |
| SMC #0 with PSCI_VERSION (an exception entry to EL3 and back) | **0** | **0.006%** |
| SCTLR_EL1 written back unchanged + ISB | **0** | **0.006%** |

- The steps became constant with TLB invalidation, a write to SCTLR_EL1 (which controls address translation among others) and an exception to EL3. They remained with instruction-cache invalidation and CLREX, as with ISB, DSB and ERET in the table above
- TLB invalidation and an SCTLR_EL1 write make the core drop internal state tied to address translation. If exception entry and WFE drop the same state, every result fits; the instruction cache, the exclusive monitor and a plain ISB have nothing to do with it. The state that decides the step is therefore on the address-translation side (the TLBs, the walk caches, or prediction state tied to them). Which one cannot be decided from public documentation and what is visible from outside the core
- The constant level with TLB invalidation and the SCTLR_EL1 write was the same as with WFE, one step above the fastest (39.885 M ticks). The SMC version has a different code layout, so its level cannot be compared

## 5. Method

### 5.1 What is measured

**CPU and memory (bench)** is `rpi-baremetal-port/bench.h`. Unikraft's rpihello (`CONFIG_APPRPIHELLO_BENCH`) and `bench-native.c` for Linux use the same functions with the same amounts.

- parwork: runs xorshift64* 2×10⁹ times (`parwork.h`)
- STREAM-like bandwidth: three 64 MiB arrays. Computes with 64-bit integers and takes the best of 5 runs. The spacing of the three arrays (which affects cache and DRAM bank conflicts) is not matched across the three
- Read latency: walks 256 MiB in a random cycle at 64-byte granularity, 64 million reads

**speedtest1** is `--memdb --size 400 --testset main`. MEMSYS5 is `--heap 1073676288 64`.

### 5.2 Conditions

- **Cores:** all three measured on 1 core
  - Native and KVM use `taskset -c 1`. The governor is set to performance only during the measurement and restored afterwards
  - Bare metal: the firmware hands over at 2.4 GHz
- **Compiler:** gcc 14.2 (Debian trixie), `-O2 -fno-omit-frame-pointer -mcpu=cortex-a72`
  - **bench:** Unikraft's rpihello (nolibc) is built with `-mgeneral-regs-only` (no NEON) and `-fno-tree-loop-distribute-patterns -fno-tree-sra`. For native, the build with the same flags was taken as the main one. The difference from the build without them was within 1%
  - **speedtest1:** in the Unikraft build, musl enables FPSIMD, so `-mgeneral-regs-only` is not added
- **KVM:** QEMU 10.0.13 + KVM, `-cpu host -smp 1 -m 3G`
- **Bare metal:** booted once each with tryboot (tree with patches 01–20. Images built after 16:30 on 2026-10-24 also include patch 21. 21 only maps an unused RP1 window and does not affect the measurement)

### 5.3 Reading bare-metal results without a UART

1. **Write:** Unikraft writes the results as a key-value table at the top of RAM (0x1_fff0_0000, `include/ukresult.h`). It cleans the data cache and then reboots with PSCI
   - This address is not reserved on the Unikraft side. It is written only after the measurement
2. **Keep free:** the Pi's Linux does not use this address because of `mem=8176M` in `cmdline.txt`. This was set on 2026-10-24
3. **Read:** on the Linux that comes back, `pi-result.py` reads it from `/dev/mem` and clears the marker after reading

The RAM contents were not lost across the PSCI reboot. There are two caveats.

- This range of `/dev/mem` is mapped as Device, so reads must be aligned 8-byte units or they cause a Bus error
- ssh from the Mac to the Pi sometimes fails to connect for several minutes, so retry when reading

### 5.4 Records

The raw logs were kept in `rpi-baremetal-port/evidence/`; they are not in this repository.

| File | Content |
|---|---|
| `bench-3way-20261024-1011-native.txt`, `-1016-kvm.txt`, `-1053-baremetal.txt` | bench in §1.1, speedtest1 with output |
| `bench-3way-20261024-1222-native.txt` | Re-measurement with the actual frequency, native values in §1.2 |
| `bench-3way-20261024-1231-kvm.txt`, `-1235-baremetal.txt` | Quiet builds, §1.2 and §2 |
| `bench-3way-20261024-1021-baremetal.txt` | The aborted first run |
| `resource-3way-20261024-*.txt` | §2 |
| `pmu-3way-20261024-1312-native.txt`, `-1320-kvm.txt`, `-1359-baremetal.txt`, `-1423-extra.txt` | §3 (extra is the re-measurement of native set 3 and the size dependence of KVM's instruction count) |
| `alloc-3way-20261024-1353-kvm.txt`, `-1406-baremetal.txt`, `-1355-minmem-kvm.txt`, `-1531-tlsfstats-kvm.txt`, `-1552-tlsfstats-kvm.txt` | §4 |
| `pertest-20261024-1500.txt` | §4.1 |
| `asmstr-20261024-1510-kvm.txt`, `-1522-baremetal.txt` | §4.2 |
| `insn-profile-20261024-1621/`, `memops-20261024-1648-kvm.txt`, `-1706-baremetal.txt` | §4.3 |
| `pmu-3way-20261024-1623-kvm.txt`, `-1631-baremetal.txt`, `-1635-baremetal.txt`, `-1640-kvm.txt`, `-1640-native.txt`, `align-*`, `corefreq-*`, `fwcfg-*` | §4.4 |

The aborted first run was stopped because of a wrong location for the result-reading script. The values of the one run that could be read by hand agree with the other runs, except that parwork is 0.3% longer.

### 5.5 Checking the conditions of the three-way comparisons (2026-11-04)

**Aim.** §1.6 found that for memcached on 8 connections, the number of cores doing packet work differed between the three environments. Check every three-way comparison of §1.1–§1.5 for differences of the same kind.

**Method.**
- The same material was reviewed a second time, independently, for differences other than the packet-work cores. The differences it found were checked against the records before being added below
- For the seven ports (small server, nginx, Redis, memcached, lighttpd, HAProxy, dnsmasq), `run-native.sh` and `run-kvm.sh`, and the three-way scripts of `rpi-baremetal-port` (`apps-3way.sh`, `bench-3way.sh`, `parwork-3way.sh`, ...), the core settings, governor, clock and QEMU arguments were listed side by side
- The build settings (Unikraft's `.config` and the flags of the native `tools/build-native-port.sh`), the server arguments and configuration files, what the servers print while measured, and the record headers (client, images, clock) were compared
- From the 21 native records of §1.4 and §1.5 (RESOURCE=1), the CPU time of the server process was compared with that of the whole Pi
- Whether QEMU's thread placement matters for CPU-only work: KVM speedtest1 size 400 with the whole QEMU on core 1 and with only the vCPU on core 1, three runs each, alternating (`rpi-baremetal-port/tools/kvm-split-speedtest-pi.sh`)

**Results.** The table and the next paragraph describe the conditions of the runs before the conditions were matched (§1.4 on 2026-11-03 9:07–9:47, §1.5 on 2026-11-04 8:33–9:16). All three were then measured again with matched conditions (end of this section).

| Item | Native | KVM | Bare metal | Verdict |
|---|---|---|---|---|
| CPU clock | ARM 2.4 GHz, core 910 MHz (governor performance) | same | ARM 2.4 GHz, core 500 MHz (`arm_freq_min=2400` in tryboot.txt, §4.10 item 12) | **ARM matched; core not matched, against bare metal** |
| Core of the measured program | only the process on core 1 (`taskset -c 1`) | the whole QEMU on core 1 (`taskset -c 1`) | the boot core 0 | matched (no difference between KVM on core 0 and 1, §4.4) |
| Packet work | Ethernet interrupt (RP1 interrupt 105) and the receive work on core 0; RPS off, irqbalance not running | the host Ethernet interrupt on core 0; the vhost thread and QEMU's main thread on core 1, shared with the vCPU | driver, lwIP and the app all on one core | **not matched** |
| Build | `-O2 -fno-omit-frame-pointer -mcpu=cortex-a72`, glibc static (speedtest1 dynamic) | Unikraft `OPTIMIZE_PERF` (-O2), frame pointer, Cortex-A72, PIE, Unikraft-internal asserts on | same | nearly matched (PIE and Unikraft's internal asserts only on Unikraft) |
| Server arguments and configuration files | all seven the same as on Unikraft | — | — | matched |
| Event mechanism | nginx and lighttpd poll by configuration, HAProxy only `USE_POLL`, memcached the poll of its bundled libevent, dnsmasq poll | same | same | matched |
| State before measuring | `apps-3way.sh` runs native → KVM → bare metal for each app, so native was in most runs measured about a minute after the reboot of the previous bare-metal run (whole-Pi CPU time 12–13 s at the start) | about a minute after native | right after boot (answers 20–40 s after the reboot order) | **not matched** |
| What SQLite measures | speedtest1's TOTAL (the timed tests) | all of speedtest1's main (TOTAL plus initialization and output, `rpi-sqlite-port/main_wrap.c`) | same | **not matched** (in favour of native, 0.04–0.05%; see the 2026-11-04 night item below) |
| Receive-interrupt batching | Pi OS defaults: the RP1 Ethernet batches receive and transmit interrupts for up to 49 µs (`rx-usecs 49`, `tx-usecs 49`), and NAPI restarts are deferred by a 20 µs timer (`napi_defer_hard_irqs 1`, `gro_flush_timeout 20000`) | the host is the same; the guest's virtio-net is notified by vhost | the driver interrupts without batching (the GEM's INTMOD is 0, read on 2026-11-05) | **not matched in §1.4 and §1.5** (native at a disadvantage). The seven were measured again with batching at 1 µs (800 ns, the smallest value at which Linux does not stall) (§1.7) |
| Output while measured | no access logs or similar | none (only start-up lines on the console) | same | matched |
| Client | pi5b for all runs of one set | same | same | matched |
| Memory | Linux default (pages spread over 8 regions of 1 GiB) | `-m 512M` (servers), `3G` (SQLite) | heap spread only for SQLite (§4.10); servers not spread (2% or less, §1.1) | difference documented |

CPU time used outside the native server process, as a ratio to the server's own CPU time (whole Pi minus server during the measurement, so it includes a little other work; from the sum of 3 runs each): small server 0.24, nginx 0.20, Redis 0.28, memcached 0.59, lighttpd 0.20, HAProxy 0.31. dnsmasq used only 1–2 ticks itself, so no ratio could be taken. These values also include post-boot activity, since native was measured about a minute after a reboot. memcached's first run, the only one not right after a reboot, had 2.00 s outside the process, about 0.5 s less than runs 2 and 3 (2.47, 2.52 s), and was about 3% faster on 8 connections (84,034 req/s against 81,107 and 81,856).

speedtest1 (KVM, `rpi-baremetal-port/evidence/kvm-split-speedtest-20261104-1331.txt`) took 19.744 s with the whole QEMU on core 1 and 19.743 s with only the vCPU on core 1, a difference of 0.01%.

**Reading.**
- **Four conditions were found not matched at this point (a fifth, receive-interrupt batching, was found that night; see the table and the re-measurement below):** the packet-work cores (in favour of native, against KVM), the core clock (against bare metal), the state before measuring (against native, about 3% for memcached on 8 connections), and what SQLite measures (in favour of native, 0.1% or less). The ARM clock, build, arguments, event mechanism, output and client were matched
- **Part of the core-clock effect has been measured.** Against runs without `arm_freq_min=2400` (core also at 910 MHz for the first ~56 s), the values differed by 3% or less, except Redis PING on 8 connections (−6.7%) (§1.4, `evidence/apps3way-bm-fwclock-20261103-1011.txt`)
- **The CPU times of §2.2 and §2.3 in the earlier run counted different things.** QEMU's CPU time on KVM includes the packet work of the vhost thread (one of QEMU's threads on this kernel), while native server CPU time left out the work on core 0. In the run with matched conditions, native server CPU time also includes part of the interrupt work done on the same core (§2.2). In both, the tests run for a fixed time, so CPU time also includes the difference in requests served
- **CPU- and memory-only measurements (§1.1–§1.3, SQLite in §1.4) are not affected.** They do no packet work, and moving QEMU's threads did not change speedtest1
- **The network comparisons (§1.4, §1.5) are affected.** Native did work of 0.2–0.6 times the server's own CPU time on core 0. In tests where the CPU is the limit with many connections (8 connections, pipelining), native had the advantage. On 1 connection, native wakes the process on core 1 from an interrupt on core 0, which can cost it time; which way the difference goes cannot be known without measuring again. Bandwidth, limited by 1 GbE, is not affected
- **KVM had the vhost thread sharing a core with the vCPU.** For memcached on 8 connections, only the vCPU on core 1 was 1.66× faster (§1.6). The host Ethernet interrupt is handled on core 0, as for native
- Small differences: only bare metal has the driver's watchdog thread waking every 2 ms (`CONFIG_APPRPINET_RP1GEM_KICKER=2`) and the once-a-second watchdog extension. Before measuring, bare metal gets one request as a readiness check, KVM is waited for by its boot log plus 2 s, and native gets nothing. Checked on the night of 2026-11-04:
  - The watchdog thread used 0.54–0.78 ms of CPU (0.05–0.08%) in the busiest second of memcached on 8 connections (`th5_rp1gem-kick` in `rpi-memcached-port/evidence/busy-20261104-2211.txt`). It re-kicked stalled TX 3–7 times a second, with 33 µs or less of waiting in all. The runner thread that extends the watchdog wakes once a second, and its counted time was under 1 µs
  - The different readiness checks do not reach the measurements: all seven client scripts send requests of their own before measuring (curl, set/get/delete checks, redis-cli, DNS queries and so on), and the run scripts' differences end before those
  - What SQLite measures: natively, speedtest1's TOTAL and the time from just before main to the end (`rpi-sqlite-port/tools/maintime.c` via LD_PRELOAD) differ by 7.9–9.8 ms (0.04–0.05%) in the same runs (`rpi-sqlite-port/evidence/native-maintime-20261104-2248.txt`)
- **There are two ways to match them.** One keeps the packet work of all three on one core: native moves its core-0 interrupt to core 1 (`/proc/irq/105/smp_affinity_list`), and KVM puts the host interrupt and vhost on core 1 too. The other gives the app one core and moves packet work to another: KVM puts only the vCPU on core 1. Bare metal, however, has no way to move packet work to another core. Either way, give native a settling time after the reboot or change the run order, and set the bare-metal core clock to Linux's 910 MHz (Pi 5's default maximum, the value under Linux's performance governor). With `force_turbo=1` in tryboot.txt instead of `arm_freq_min=2400`, ARM stayed at 2.4 GHz and core at 910 MHz up to 168 s (2026-11-04; §4.10 item 12). `core_freq_min=910` left core at 500 MHz, alone or with `arm_freq_min=2400`

**Re-measurement (2026-11-04).** The way to match was decided: keep the packet work of all three on one core. The `run-native.sh` and `run-kvm.sh` of the seven ports source the shared `rpi-baremetal-port/tools/pi-cond.sh` and accept two settings, both doing nothing by default.
- `ONECORE=1`: the Pi's Ethernet interrupt (eth0) is handled on core 1, the server's core for native and the core of the whole QEMU (vCPU, vhost, main thread) for KVM. The previous setting is restored at the end (a reboot also restores it). On pi5, the interrupts went to core 1 while set (core 1's count 44 → 943) and back to core 0 after restoring
- `SETTLE=<s>`: measure only after the Pi has been up for that many seconds
- `apps-3way.sh` passes both to each script and records them in the header. What bare metal adds to tryboot.txt can be changed with `BM_SERVER_TRYBOOT`; for Linux's 910 MHz core clock use `BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1"` (see above)
- The re-measurement used `ONECORE=1 SETTLE=180 BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1" bash apps-3way.sh perf` (15:33–16:40) and `apps4` with the same settings (16:40–17:59). The client was pi5b. The record headers keep the three settings, and the native and KVM records show that 180–216 s had passed since boot and that the eth0 interrupt (105) had moved to core 1. All 24 bare-metal boots returned to Linux
- The results are in the tables of §1.4 and §1.5. Compared with the earlier run, many of native's values with several connections went down (on 8 connections, small server −10%, Redis −8 to −9%, memcached −42%; with pipelining −21 to −27%; nginx and lighttpd −1%). KVM on 8 connections was −10 to +2%, and the effect of the 910 MHz bare-metal core clock was −2 to +3% (only memcached on 8 connections +7%). 1 connection, SQLite and bandwidth hardly changed. Bare metal's ratio to native on 8 connections went from 2.07× to 2.31× for the small server, from 1.82× to 2.00× for Redis GET, and from 0.58× to 1.07× for memcached
- What remains unmatched is what SQLite measures (0.04–0.05%), the small differences above (each 0.1% or less), and receive-interrupt batching. The last was found on the night of 2026-11-04; it makes native on 1 connection, and on 8 connections with the interrupt on the server's core, much slower (§1.6). On 2026-11-05 native and KVM were measured again with batching at 1 µs (§1.7); Linux's NAPI settings stayed at Pi OS's, and the bare-metal values are from the day before
- Before this, a run stopped part-way left `tryboot.txt` on the Pi, so in the next run every bare-metal preparation failed and the SQLite bare-metal column got the result of the stopped run. That run's record was discarded. `pi-checkpoints.sh` now clears the previous result left in the Pi's RAM before preparing, and `apps-3way.sh` stops before bare metal if a `tryboot.txt` is left

## 6. How to reproduce

```bash
cd rpi-baremetal-port   # after preparing the trees and the sources as in GETTING_STARTED.md
bash build.sh rpi-bench && bash build.sh qemu-virt-bench && bash build.sh qemu-virt && bash build-native.sh
(cd ../rpi-sqlite-port && for c in qemu-virt-quiet qemu-virt-memsys5-quiet rpi-size400-quiet-result rpi-size400-heap-quiet-result \
    qemu-virt-stats qemu-virt-memsys5-stats rpi-size400-stats rpi-size400-heap-stats qemu-virt rpi-size400-result; do bash build.sh $c; done; bash build-native.sh)
bash bench-3way.sh native && bash bench-3way.sh kvm && bash bench-3way.sh baremetal      # §1
bash resource-3way.sh sizes && bash resource-3way.sh native && bash resource-3way.sh kvm && bash resource-3way.sh baremetal  # §2
# §3 (PMU): in ../rpi-sqlite-port, build qemu-virt-quiet-pmu qemu-virt-memsys5-quiet-pmu rpi-size20{,-heap}-quiet-pmu{1..4}-result
bash pmu-3way.sh native && bash pmu-3way.sh kvm && REPS=1 bash pmu-3way.sh baremetal
# §4 (TLSF): workdir/libs/tlsf (lib-tlsf 8f00ced with ../rpi-sqlite-port/patches-tlsf/) is made by tools/setup-base.sh and setup-workdir.sh;
#   and in ../rpi-sqlite-port build qemu-virt-tlsf-quiet qemu-virt-tlsf-stats rpi-size400-tlsf-quiet-result rpi-size400-tlsf-stats
bash alloc-3way.sh kvm && bash alloc-3way.sh baremetal
bash minmem-kvm.sh "tlsf-quiet 320M" "tlsf-quiet 384M" "quiet 896M" "quiet 960M"
bash speedtest-runs.sh tlsfstats      # TLSF's own statistics in §4 (build qemu-virt-tlsf-tlsfstats in ../rpi-sqlite-port)
# §4.1: build qemu-virt-buddy (called qemu-virt until 2026-11-02) and qemu-virt-tlsf in ../rpi-sqlite-port. Native is the same ../rpi-sqlite-port/native/speedtest1 as §1 (build-native.sh)
bash speedtest-runs.sh pertest
# §4.2 (memcpy): apply patches-musl/ to lib-musl with bash setup-workdir.sh (also applies to an existing workdir),
#   and in ../rpi-sqlite-port build qemu-virt-asmstr-quiet qemu-virt-tlsf-asmstr-quiet rpi-size400-asmstr-quiet-result rpi-size400-tlsf-asmstr-quiet-result
bash speedtest-runs.sh asmstr-kvm && bash speedtest-runs.sh asmstr-baremetal
# §4.3: instruction counts (QEMU 11 on the Mac and valgrind in Docker). Native is built with ../rpi-sqlite-port/build-native.sh
bash insn-profile.sh qemu-virt-tlsf-asmstr-quiet qemu-virt-quiet qemu-virt-tlsf-memops-quiet
#   in ../rpi-sqlite-port build qemu-virt-tlsf-{asmstr-sysregs,memops,asmstr-ssbs,memops-ssbs}-quiet and
#   rpi-size400-tlsf-{asmstr-sysregs,memops,asmstr-ssbs,memops-ssbs}-quiet-result
bash speedtest-runs.sh memops-kvm && bash speedtest-runs.sh memops-baremetal
# §4.4: PMU sets 1–7 (rpi-size20-tlsf-asmstr-quiet-pmu{1..7}-result, qemu-virt-tlsf-asmstr-quiet-pmu)
ALLOCS=tlsf-asmstr SETS="1 2 3 4 5 6 7" bash pmu-3way.sh kvm && ALLOCS=tlsf-asmstr SETS="1 2 3 4 5 6 7" REPS=1 bash pmu-3way.sh baremetal
ALLOCS=default SETS="1 2 3 4 5 6 7" REPS=1 bash pmu-3way.sh native
NAME=align bash speedtest-runs.sh kvm qemu-virt-tlsf-asmstr-quiet qemu-virt-tlsf-asmstr-align-quiet
NAME=align bash speedtest-runs.sh baremetal rpi-size400-tlsf-asmstr-align-quiet-result rpi-size400-tlsf-asmstr-sysregs-quiet-result
TRYBOOT_EXTRA="arm_boost=1 core_freq_min=910" NAME=corefreq bash speedtest-runs.sh baremetal rpi-size400-tlsf-asmstr-sysregs-quiet-result rpi-size400-tlsf-memops-ssbs-quiet-result
for x in core_freq_min=910 arm_boost=1; do TRYBOOT_EXTRA="$x" NAME=fwcfg NOTE="added to tryboot.txt: $x" bash speedtest-runs.sh baremetal rpi-size400-tlsf-asmstr-sysregs-quiet-result; done
bash tools/memfast-test.sh           # random tests of memcmp and memmove (Mac)
# §4.4 (afternoon of 2026-10-29): in ../rpi-sqlite-port build qemu-virt-tlsf-memops-ssbs-alignlibs-quiet rpi-size400-tlsf-memops-ssbs-{alignlibs,impregs,tick250,tick1000}-quiet-result,
#   here build qemu-virt-{sweep,wrpmu,wrplace} rpi-{sweep,sweep-smp,sweep-armmax,wrpmu,wrplace,wrplace-tick,par1-slices,par4-slices}, and build-native.sh
NAME=alignlibs bash speedtest-runs.sh kvm qemu-virt-tlsf-memops-ssbs-quiet qemu-virt-tlsf-memops-ssbs-alignlibs-quiet
NAME=alignlibs bash speedtest-runs.sh baremetal rpi-size400-tlsf-memops-ssbs-quiet-result rpi-size400-tlsf-memops-ssbs-alignlibs-quiet-result
NAME=impregs REPS=1 bash speedtest-runs.sh baremetal rpi-size400-tlsf-memops-ssbs-impregs-quiet-result   # the Linux side is tools/impregs (see the README)
bash sweep-3way.sh native; bash sweep-3way.sh kvm; bash sweep-3way.sh baremetal; IMG=rpi-sweep-smp bash sweep-3way.sh baremetal
NAME=tick bash speedtest-runs.sh baremetal rpi-size400-tlsf-memops-ssbs-{,tick250-,tick1000-}quiet-result
# §4.4, §4.5 (night of 2026-10-29, 30): rpi-wrplace-remap{2,3,4}, rpi-wsthr, qemu-virt-wsthr; in ../rpi-sqlite-port rpi-size400-tlsf-aor-ssbs-scatter{2,3}-quiet-result; in ../rpi-sqlite-port qemu-virt-tlsf-aor-ssbs-{,nozero-}quiet rpi-size400-tlsf-aor-ssbs-quiet-result
#   (bash setup-workdir.sh applies lib-musl patch 0003)
bash insn-profile.sh qemu-virt-tlsf-aor-ssbs-nozero-quiet
NAME=aor bash speedtest-runs.sh kvm qemu-virt-tlsf-memops-ssbs-quiet qemu-virt-tlsf-aor-ssbs-quiet
NAME=aor bash speedtest-runs.sh baremetal rpi-size400-tlsf-memops-ssbs-quiet-result rpi-size400-tlsf-aor-ssbs-quiet-result
NAME=scatter bash speedtest-runs.sh baremetal rpi-size400-tlsf-aor-ssbs-{,scatter2-,scatter3-}quiet-result
# §4.6 (2026-10-30): in ../rpi-sqlite-port the *-tlsf-aor-strcspn-ssbs-* builds and rpi-size20-tlsf-aor-strcspn-ssbs-quiet-pmu{1,3,8,9,10,11,12}-result; here rpi-pwsteps{,-tick}, qemu-virt-pwsteps
#   (bash setup-workdir.sh applies lib-musl patch 0004; the rpi-*-wsl2 builds of patch 26 hang the Pi with the stock firmware; run them only with the bl31 of tfa/build.sh, §4.9)
NAME=strcspn bash speedtest-runs.sh kvm qemu-virt-tlsf-aor-ssbs-quiet qemu-virt-tlsf-aor-strcspn-ssbs-quiet
NAME=pmu-aor REPS=1 bash speedtest-runs.sh baremetal rpi-size20-tlsf-aor-strcspn-ssbs-quiet-pmu{1,3,8,9,10,11,12}-result
# §4.7 (afternoon of 2026-10-30): in ../rpi-sqlite-port run bash build-native.sh and build the *-a76-* builds, qemu-virt-tlsf-aor-strcspn-ssbs-quiet-pmu, rpi-size20-tlsf-aor-strcspn-ssbs-quiet-pmu{13,14,15}-result and rpi-size20-tlsf-aor-strcspn-ssbs-dsuregs-quiet-result
#   (bash setup-workdir.sh applies patch 27. KVM PMU counts use --pmu=13-15 as in §4.6. For the DSU under Linux, make tools/dsuregs on the Pi and run sudo insmod dsuregs.ko idx=0..11)
NAME=a76 REPS=3 bash speedtest-runs.sh kvm qemu-virt-tlsf-aor-strcspn-ssbs-quiet qemu-virt-tlsf-aor-strcspn-ssbs-a76-quiet
NAME=pmu-wb REPS=1 bash speedtest-runs.sh baremetal rpi-size20-tlsf-aor-strcspn-ssbs-quiet-pmu{3,13,14,15}-result
NAME=dsuregs REPS=1 bash speedtest-runs.sh baremetal rpi-size20-tlsf-aor-strcspn-ssbs-dsuregs-quiet-result
# §4.8 (evening of 2026-10-30): make tools/wsthr, tools/dsupmu and tools/dsuregs on the Pi. Reads: sudo insmod wsthr.ko cpu=N val=-1 and dsuregs.ko idx=12..15
#   (wsthr.ko val=0..2 and dsupmu.ko op=start write, which stops the whole Pi 5. Do not run them on a machine without a watchdog)
# §1.4 and §2.2 (2026-11-03): in each port build.sh and build-native.sh (the app defaults, the statistics builds *-stats and *-tlsfstats, the small server's qemu-virt-tw64 and rpi-irq-tw64 for net-extra, for SQLite the builds of §1.2 and qemu-virt-tlsf-aor-strcspn-ssbs-nozero-quiet). Here, bash apps-3way.sh stats, net-extra, bm-fwclock, and ONECORE=1 SETTLE=180 BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1" bash apps-3way.sh perf (2026-11-04, §5.5). Tables: python3 apps-3way-summary.py <perf record>
# §1.5 and §2.3 (2026-11-04): in rpi-memcached-port, rpi-lighttpd-port, rpi-haproxy-port and rpi-dnsmasq-port, build.sh (rpi, qemu-virt, rpi-stats, qemu-virt-stats) and build-native.sh. Here, ONECORE=1 SETTLE=180 BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1" bash apps-3way.sh apps4, and bash apps-3way.sh apps4-stats (KVM waits for the end with WAIT_EXIT=1). Table: python3 apps-3way-summary.py <apps4 record>
# §1.6 (2026-11-04): in rpi-memcached-port, build.sh qemu-virt and build-native.sh, then bash kvm-local.sh (uses only the Pi; the client runs on its cores 2 and 3)
# §1.7 (2026-11-05): ONECORE=1 SETTLE=180 bash apps-3way.sh coal (COALS defaults to "49 1"; the Pi's eth0 batching goes back to 49 at the end). Table: ENVS=native-coal49,native-coal1,kvm-coal49,kvm-coal1,baremetal python3 apps-3way-summary.py <coal record> <perf record> <apps4 record>. Bare metal's INTMOD: in rpi-memcached-port, build.sh rpi-lat, then run-baremetal.sh and read the line printed at start
# §1.7 later analysis (2026-11-05): in rpi-memcached-port, CAPTURE=1 ONECORE=1 SETTLE=180 bash run-native.sh (with eth0 batching at 1) and CAPTURE=1 bash run-baremetal.sh build-artifacts/memcached_rpi-lat.img, then read the client's /tmp/mc-capture.out with python3 capture-groups.py. Batching 0: bash native-rx0.sh, bash ../rpi-baremetal-port/tools/rx0-close.sh, and for HAProxy capture on both sides, then python3 ../rpi-baremetal-port/tools/stranded-frames.py <client> <Pi>
# §1.7 later analysis (noon of 2026-11-05): in rpi-memcached-port, bash client-coal.sh (client batching 1; CAPTURE=1 to capture), and build.sh rpi and rpi-intmod1, then bash intmod-ab.sh. In rpi-net-port and rpi-haproxy-port, build.sh rpi-rxcount and rpi-rxcount-intmod1, then bash intmod-ab.sh
# §1.7 later analysis (afternoon of 2026-11-05): in rpi-memcached-port, build.sh rpi-trace, then bash trace-run.sh (CLI_RX=1 for client batching 1) and bash native-trace.sh; read with python3 trace-analyze.py <out> and python3 trace-align.py <out>. Pair test: in rpi-baremetal-port bash tools/gap-pairs.sh; in rpi-net-port build.sh rpi-rxcount-trace and rpi-rxcount-intmod1-trace, then bash gap-pairs-bm.sh. GEM registers: ssh pi5 sudo python3 - < tools/gem-regs.py. AMP: in rpi-memcached-port, build.sh rpi, rpi-amp, rpi-trace and rpi-trace-amp, then BUILDS="rpi rpi-amp" REPS=3 bash intmod-ab.sh and IMG=build-artifacts/memcached_rpi-trace-amp.img bash trace-run.sh
# §1.7 later analysis (evening of 2026-11-05): in rpi-memcached-port, build.sh rpi and rpi-trace, then CLOAD=1 CLI_RX=49 bash client-coal.sh (also with TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" ORDER="baremetal baremetal"), CLOAD=1 FTRACE=1 bash native-trace.sh and CLOAD=1 TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" bash trace-run.sh; read with python3 trace-align.py --at-irq <out>. PCIe Link Control: pcie_* in the bare-metal results; under Linux sudo setpci -s 0002:00:00.0 CAP_EXP+10.L and -s 0002:01:00.0. Common clock: build.sh rpi-commclk, then CLOAD=1 TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" bash run-baremetal.sh build-artifacts/memcached_rpi-commclk.img; DMA settings: build.sh rpi-linuxdma, then the same with memcached_rpi-linuxdma.img; time stamps: build.sh rpi-trace-hwts, then CLOAD=1 TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" IMG=build-artifacts/memcached_rpi-trace-hwts.img bash trace-run.sh, python3 hwts-align.py <out>; client NIC stamps: HWTS=1 CLOAD=1 CLI_RX=48 CLI_TX=48 ORDER="baremetal native" TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" IMG=build-artifacts/memcached_rpi-amp.img bash client-coal.sh (batching 0: CLI_RX=1 CLI_TX=1); the client's receive under ftrace: the same with HWTS=1 CLOAD=1 CFTRACE=1 CLI_RX=48 CLI_TX=48 ORDER=baremetal (or native), fetch the client's /tmp/mc-dump-c1.txt and /tmp/mc-cftrace.txt and run python3 client-irq.py <dir>; PSH: build.sh rpi-amp-psh, then CLOAD=1 CLI_RX=48 CLI_TX=48 ORDER="baremetal native baremetal native" TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" IMG=build-artifacts/memcached_rpi-amp-psh.img bash client-coal.sh
# §1.7 three-way comparison with PSH (2026-11-06): rebuild each app's build.sh rpi and qemu-virt (the small server: rpi-irq and qemu-virt), then ONECORE=1 SETTLE=180 BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1" bash apps-3way.sh psh. Table: ENVS=native-coal1,kvm-coal1,baremetal python3 apps-3way-summary.py <psh record>
# §1.7 PSH on and off (2026-11-06): in rpi-redis-port and rpi-nginx-port, build.sh rpi and rpi-nopsh (no PSH, AMP not written), then add pciex4_reset=0 force_turbo=1 to the Pi's tryboot.txt and alternate them with run-baremetal.sh. Count frames with and without PSH from a tcpdump on the client (rpi-baremetal-port/evidence/psh-ab-20261106.txt)
# §1.7 native's two states (2026-11-06): in each port, ONECORE=1 SETTLE=180 RESOURCE=1 bash run-native.sh (Pi eth0 batching 1), right after the Pi's boot and after ssh pi5 'head -c 67108864 /dev/zero' > /dev/null. BQL: limit, limit_min and limit_max under /sys/class/net/eth0/queues/tx-0/byte_queue_limits/ (rpi-baremetal-port/evidence/native-txstate-20261106.txt)
# §1.7 three-way comparison with AMP as the default (2026-11-06): build.sh rpi for the seven apps (the small server: rpi-irq), then ONECORE=1 SETTLE=180 BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1" bash apps-3way.sh amp. Table: ENVS=native-cold,native-warm,kvm-warm,baremetal python3 apps-3way-summary.py <amp record>. For a build without AMP, CONFIG_APPRPINET_RP1GEM_AMP=0x0
# §1.7 native's interrupts per request and Redis's client core (2026-11-06): here, D=<output dir> bash tools/native-irqmode.sh (reboots the Pi, measures native lighttpd on 8 connections while changing the NAPI settings). For Redis on bare metal, repeat redis-benchmark -h <Pi> --csv -c 8 -n 100000 -t get on the client with taskset -c 0 to 3 (rpi-redis-port/evidence/*-c8core.txt)
# §1.7 three-way comparison with the client pinned, and the NAPI traces (2026-11-06): ONECORE=1 SETTLE=180 BM_SERVER_TRYBOOT="pciex4_reset=0 force_turbo=1" bash apps-3way.sh amp-pin (the client scripts run under taskset -c 1-3; each port's run-*.sh does the same with CLIENT_CPUS=1-3). Table: ENVS=native-cold,native-warm,kvm-warm,baremetal python3 apps-3way-summary.py <amp-pin record>. Traces: D=<output dir> bash tools/native-napitrace.sh, then python3 tools/napitrace-summary.py <output dir>/napitrace-*.txt; client placement and napi_defer_hard_irqs 2 right after a boot: D=<output dir> bash tools/native-defer2.sh
# §5.5 (2026-11-04): put rpi-baremetal-port/tools/kvm-split-speedtest-pi.sh and ../rpi-sqlite-port/build-artifacts/sqlite_qemu-virt-tlsf-aor-strcspn-ssbs-nozero-quiet.img (as /tmp/sqk.img) on the Pi, then bash kvm-split-speedtest-pi.sh
# §4.10 item 10 (2026-11-01): on the Pi, build tools/dramwr/dramcores.c with gcc -O2 -pthread, set the governor to performance, sudo ./dramcores 6144. Here, build.sh rpi-drammix and rpi-drampat, then pi-checkpoints.sh and pi-result.py, about 3 minutes between boots. Values are (write << 32) | read
# §4.10 item 9 (2026-11-01): on the Pi, build tools/dramwr/drambank.c with gcc -O2, set the governor to performance, sudo taskset -c 2 ./drambank 6656
# §1.1, §4.10 items 6-8 (night of 2026-10-31): rpi-drambit here; RPI_HEAPSPREAD builds rpi-bench-spread, ../rpi-sqlite-port rpi-size400-tlsf-aor-strcspn-ssbs-spread-quiet-result, ../rpi-nginx-port rpi-tlsf-spread, ../rpi-net-port rpi-irq-spread; then bash aligned-recheck.sh memory|sqlite|nginx|net
```

## 7. Remaining work

What remains of the measurements in this document:

- **The remaining differences of the three-way comparisons (§5.5).** The network three-way comparisons were measured again with the packet-work cores, the core clock and the state before measuring matched (2026-11-04). What was left, what SQLite measures (0.04–0.05%), the watchdog thread and watchdog extension only bare metal has (0.1% or less) and the different readiness checks (they do not reach the measurements), was checked on the night of 2026-11-04. The newly found difference in receive-interrupt batching was matched and measured again on 2026-11-05 (§1.7)
- **Why bare metal is slower than KVM (§4.4).** EL1 configuration, interrupts, code placement and SSBS were ruled out. We found that the firmware's core clock setting changes the speed. The SoC clocks and voltages read through the mailbox were the same as under Linux in the KVM conditions, and stopping the firmware's display made no difference (2026-10-25). The core, the heap's physical placement and the CPU being taken away were ruled out too (2026-10-29). On the afternoon of 2026-10-29 the code addresses of musl, the allocator and SQLite (the gap stays at 3.9% with the low 21 bits matched) and the CPU implementation-defined control registers (same values as Linux) were ruled out as well. Writes were found to stay in write streaming, but the effect on speedtest1 was 0.2–0.25%. The mapping size (2 MiB, 4 KiB; night of 2026-10-29) and the physical layout of the heap (2026-10-30) were ruled out too. On 2026-10-30 the PMU showed the same instructions and memory accesses with the same or fewer refills, but 14% longer back-end stalls, 86% of the extra cycles. Longer accesses to the memory side (mainly the write path) explain it; why they are longer is unknown (§4.6). That afternoon, write-backs from L1 and L2 and L3 reads were found to be the same too, and the L3 side (DSU) to be configured as under Linux. Counting traffic shows no difference any more, so the analysis stopped there; going on needs the DSU's PMU or information from the memory controller side (§4.7). Under this Pi 5's TF-A, the DSU PMU and WS_THR_L2 cannot be written from EL2; writing stops the whole Pi (§4.8). On 2026-10-31 we replaced TF-A with one that sets the enable bits in ACTLR_EL3, so they can be written. WS_THR_L2 = 0b11 had no effect, and the L3 and bus amounts and the DSU clock counted with the DSU PMU were the same as on KVM (§4.9). What remained was the time of each access at the memory controller and DRAM (§4.9). The cause was placement in DRAM: the Pi 5 Linux spreads its pages over eight 1 GiB regions with `numa=fake=8 numa_policy=interleave`; putting KVM's guest RAM in one region slows KVM down to bare-metal speed, and spreading the bare-metal heap the same way makes bare metal 3.3% faster, leaving 0.9% to KVM (§4.10, 2026-10-31)
- **The rest of the instruction count gap (§4.3, §4.5, §4.6).** With memcpy, memmove, memset and memcmp from AOR (2026-10-29) and without the memset call in musl's strcspn (2026-10-30), the gap to native is −0.7%. What still stands out is boot processing. `TLSF_NO_AREA_ZERO` stays at its default n. Neither the SQLite configuration nor the network configurations using TLSF have code that assumes allocated memory is zero (§4.8, evening of 2026-10-30 and 2026-10-31). The bug where the old ramfs does not clear the grown part of a file occurs regardless of the option and is fixed by patch 28
- **Whether to propose the musl string functions to lib-musl.** Patch 0003, which makes the AOR memcpy, memmove, memset and memcmp selectable (§4.5), is a candidate for a proposal to unikraft/lib-musl. The word-at-a-time C versions (patch 0002) are superseded by the AOR ones
- **memcached on 8 connections (§1.5, §1.6).** Before the conditions were matched, both Unikraft environments were slower than native (KVM 0.35×, bare metal 0.58×), mainly because of the number of cores doing packet work. Measured again with matched conditions, bare metal was 1.07× and KVM 0.57× (2026-11-04). Diagnosed on the evening of 2026-11-04: bare metal's CPU is busy only about 40% of the time on 8 connections, and native does not use its CPU up either, so the ratio is one of round-trip times, not of how much the servers can handle. Emulating poll with epoll accounted for 6%. Most of the longer round trip on bare metal with 8 connections arose inside the python client (§1.6). On 2026-11-06 the main cause turned out to be lwIP setting no PSH on the get answers (a `sendmsg` of 3 vectors); with it fixed, bare metal is faster than native with batching matched (§1.7). This item is closed
- **The differences left with batching matched (§1.7).** With batching matched, two apps became slower on bare metal than on native on 8 connections. nginx (0.63×) was first explained by opening a file per request (§1.4); on 2026-11-06 the missing PSH turned out to be the main cause. memcached (0.59×): the server does not hold the answers; the time grows after the GEM, between the client's NIC and kernel, and inside the client (§1.7 "Later analysis (afternoon of 2026-11-05)"). With a C client the ratio becomes 0.70–0.84×, so the python client explains part of it. The rest comes, as on 1 connection, from the client's NIC-to-kernel path taking longer, only for bare metal's answers. On the wire bare metal's round trip is 14 µs shorter, and bare metal's Pi spends only about 6 µs outside the server (§1.7 "Later analysis (evening of 2026-11-05)"). Linux stalls with batching at 0 because the second of two frames arriving 30–50 µs apart is left in the ring without an interrupt; in the pair test this miss did not happen on bare metal, so one INTMOD step is not needed. The RX interrupt does not come before the descriptor is visible. Of bare metal's 11.6 µs longer fixed path on 1 connection, about 2 µs came from leaving the GEM's AMP (AXI maximum pipeline) at its reset value; writing the Linux value made 1 connection 1.5–6.6% faster (`CONFIG_APPRPINET_RP1GEM_AMP`). Compared at the same points, bare metal's server part is 11 µs shorter and the part outside the server 18 µs longer; split with the GEM's and the client NIC's time stamps, those 18 µs are on the client's receive side. The cause is lwIP setting no PSH at the end of a multi-vector write, so the client's GRO held each answer for 20 µs; with that fixed (`CONFIG_LWIP_WRITEV_PSH`), 1 connection is 1.15–1.17× and 8 connections 1.45–1.55× native. PCIe ASPM is off on bare metal, so it is not the cause. Turning Common Clock Configuration on, or setting DMACFG, as under Linux, changed nothing. Redoing the seven-app three-way comparison with PSH leaves no measurement with bare metal slower than native (1 connection and reconnecting 1.06–1.21×, 8 connections 1.01–1.50×; §1.7 "The seven-app three-way comparison redone with PSH"). PSH mattered for nginx and memcached; nginx was checked by alternating builds with and without it (+53% on 8 connections). Redis writes each reply in one buffer and is not affected. Native on 8 connections in that run was 12–26% below 2026-11-05 because it was measured right after the Pi's boot; after a bulk transmit from the Pi it moves to the high values (BQL is involved but does not explain it alone). On 2026-11-06 AMP became the default of the seven apps and native was measured in both states. AMP made bare metal 2–8% faster on 1 connection and 6–12% on 8, and against native after the transmit bare metal is 1.12–1.24× on 1 connection and reconnecting and 0.97–1.25× on 8 (§1.7 "The three-way comparison redone with AMP as the default"). The two states differ in eth0 interrupts per request: after the transmit there are almost none and NAPI keeps polling on its 20 µs timer. Redis's two values on 8 connections depend on whether the client's `redis-benchmark` lands on core 0, which takes the client's eth0 interrupts; with the client off core 0, bare metal is 1.15× native (§1.7). With the clients of all seven apps pinned to cores 1–3, bare metal is 1.13–1.24× native after the transmit on 1 connection and reconnecting, and 1.16–1.26× on 8 connections (nginx 1.03×, Redis's pipeline 1.03×); pinning changed only bare metal's Redis on 8 connections. Native's two states are one where the TX NAPI re-enables its interrupt after each empty poll and one where timer-driven polls continue, and each sustains itself once entered (§1.7 "Native's two states seen in NAPI's behaviour"). This item is closed. nginx's small ratio on 8 connections was confirmed to come from opening the file per request (Unikraft's path walk; `rpi-nginx-port` §11). The path walk is costly because vfscore frees the dentries on every close and the next open walks the path again component by component; with the file held open, the per-request calls at depth 5 take 1,005 instead of 3,857 ns, faster than native (1,762 ns) (`rpi-nginx-port` §12). A cache of unused dentries (on by default since 2026-11-08, patch 29) raised bare-metal nginx on 8 connections from 59,350 to 82,475–83,300 req/s, 1.42–1.45× native after the transmit (`rpi-nginx-port` §13). With the cache as the default, the seven apps measured again give bare metal 1.14–1.24× native after the transmit on 1 connection and reconnecting and 1.15–1.43× on 8 connections; only nginx on 8 connections changed. SQLite does not change either (§1.7 "The three-way comparison redone with the dentry cache as the default"). In the low state a TXUBR interrupt comes on nearly every frame. Those that arrive while the TX NAPI is already scheduled (one every two frames) mark it MISSED, and the empty poll that follows re-enables TCOMP; this keeps the low state going. Masking TXUBR under the running driver moves native to the high state within 1 ms, and enabling it again does not bring the low state back (§1.7 "Masking TXUBR in the low state"). The low state is a state of the GEM (or of the TX ring as `macb_open` sets it up): nothing on the driver side brings it back, and taking eth0 down and up does. BQL's limit is a consequence (§1.7 "Why the GEM raises TXUBR only in the low state"). Which internal state it is cannot be settled without the GEM's documentation. The low state ends by itself in about one 8 s run in ten, and about five times as often with kprobes adding work on the server's core (§1.7 "What ends the low state by itself")
- **4 cores.** Measured for parwork under the same conditions (§1.3, 2026-10-29). Several cores for speedtest1 need a multi-core scheduler
- **The 23.67 ms lengthening under heavy load (§1.3, §4.4, §4.6).** The frequency stays at 2.400 GHz; the same computation takes more cycles, in steps of 0.32% (2026-10-29). It disappears with interrupts, so it comes from the core's internal state not being reset on bare metal, which takes no interrupts (2026-10-30). On 2026-10-31, repeated SVCs (an exception entry and return) or WFEs instead of interrupts also made the step constant, while ISB, ERET, DSB and other code did not (§4.11). On 2026-11-04, TLB invalidation, an SCTLR_EL1 write and an exception to EL3 made it constant too, while instruction-cache invalidation and CLREX did not: the state is on the address-translation side, but which one cannot be decided (§4.11)
- **UART.** The debug UART was not used (it needs a Debug Probe). Output to UART0 on the 40-pin header works (`rpi-net-port/rpiuart0.c`, received by a separate device); the whole speedtest1 output was read with it on 2026-10-29 (`rpi-sqlite-port` §3.7)
