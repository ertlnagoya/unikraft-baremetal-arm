[日本語版](README.ja.md)

# rpi-nginx-port — Run nginx on Pi 5 bare metal and compare it with native and KVM (P4)

- Created: 2026-10-25
- Context:
  - The nginx port is [`../app-ports/nginx-port`](../app-ports/README.md) (nginx 1.28.3, HTTP only, 1 process, poll), first made for KVM
  - Here, without changing that source, we also run it on bare metal with the Pi 5 Ethernet driver (`rp1gem.c`) from `../rpi-net-port`
  - We compare it with native (Linux) and KVM, using the same source and the same configuration
- Status: **It runs on bare metal.** We compared the three with the wired client (§3)

## 1. Contents

- `root/html/index.html`: the page the request-rate benchmarks served. It names a stage of earlier work; that line has no meaning here and is kept because changing it would change the number of bytes served
- `libnginx/`: a wrapper to use nginx-port as a Unikraft library
  - `Makefile.uk` reads nginx-port's `Makefile.uk` (source list and flags) as is
  - `Config.uk` is a copy of nginx-port's, with the selects of virtio-net, virtio-pci and initrd (`-initrd`) removed. Bare-metal rpi has no PCI, and the configuration is passed in an embedded initrd
  - `build.sh` places nginx-port at `/np` inside Docker and makes `libnginx/src` a link to `/np/src`
- `root/`: configuration (`conf/nginx.conf`) and HTML
  - All three use the same files. On Unikraft they are in the embedded initrd at `/usr/local/nginx/`; on native they are placed at `/tmp/ngx/` and pointed to with `-p`
  - `html/1m.bin` (1 MiB, for measuring TX bandwidth) is created by `build.sh`
  - The configuration is based on nginx-port's, with the listen port changed to 8080, paths made relative to the prefix, and `keepalive_requests` increased. 1 process, poll, no sendfile and no access_log are the same
- `runner.c` (bare metal, `CONFIG_APPRPINGINX_RUNNER`): a thread separate from nginx's main
  - Extends the watchdog every second
  - After 120 seconds, it leaves the driver's counters in RAM and reboots
  - Wraps main (`--wrap=main`) and discards the Linux command line that the firmware passes in the DT bootargs. Without this, nginx stops on unknown options
  - Records how far it got in the result (`ngx_stage`)
- `tracewrap.c` (for diagnosis, `CONFIG_APPRPINGINX_TRACE`): wraps nginx's startup-stage functions with `--wrap` and records progress
- defconfigs:
  - `rpi`: Pi 5 bare metal. rp1gem.c (interrupts, TXSPLIT), random numbers, watchdog, ramlog. DHCP
  - `qemu-virt`: QEMU/KVM (virtio-net-pci)
  - `rpi-trace`: for diagnosis. rpi plus tracewrap and strace
  - `rpi-nokick`: for diagnosis. rpi without the kicker thread (KICKER) (§4)
  - `rpi-stats`, `qemu-virt-stats`: for the resource comparison. Print allocator statistics every 10 seconds and at the end (runner.c `MEMSTATS`, §7)
  - `rpi-demo`: for the video. rpi plus output to UART0, display of the URL and of per-second RX/TX volume, request logging, and a demo page (§5)
- Procedure:
  - `build.sh`, `build-native.sh` (builds the same source statically with glibc)
  - `run-native.sh`, `run-kvm.sh`, `run-baremetal.sh`. `MODE=close` runs only reconnect-per-request, 9 times (§4); `RESOURCE=1` also prints resident memory and CPU time (native and KVM, §7). For KVM, `MEM=` changes the guest RAM
  - The client is `nginx-client.sh`. It is copied to the wired client `client` and run there

```bash
bash build.sh rpi && bash build.sh qemu-virt && bash build-native.sh
bash run-native.sh; bash run-kvm.sh; bash run-baremetal.sh
```

Prerequisites:
- `../rpi-baremetal-port/setup-workdir.sh` has been run
- `../app-ports/nginx-port` exists
- The hardware prerequisites are the same as `../rpi-net-port` (pi5, `mem=8176M`, passwordless sudo)

## 2. What we learned while getting it to run (2026-10-24 23:40 – 25 1:00)

1. **rpi has no PCI.** nginx-port's `Config.uk` always selects virtio-pci, so the build fails (`uk/bus/pci.h` is missing). We removed the select in `libnginx/Config.uk`
2. **Bare-metal argv.** The Pi 5 firmware passes Linux's `cmdline.txt` plus its own arguments (29 in total) in the DT bootargs. There is no `--`, so ukboot makes all of them argv. We wrapped main in `runner.c` and reduced argv to just `nginx`
3. **`--wrap=main` was applied twice, and it kept calling itself.** We also had `--wrap=main` on the partial link of this app's library, so the symbol was replaced twice, in this order:
   - In the partial link, `__real_main` is replaced by `main`
   - In the final link, that `main` is replaced again by `__wrap_main`
   As a result, `__wrap_main` kept calling itself, never yielded, and was reset by the watchdog (all 5 times it returned to Linux without manual intervention). Before finding this we added:
   - A progress record (`ngx_stage`)
   - `ramlog.c`, which copies output to RAM (it wraps console 0, so posix-tty output is also kept)
   - A startup-stage record (`tracewrap.c`)
   All of them showed "it does not go past right after main". We found it when the disassembly showed the end of `__wrap_main` was a branch to itself
4. **Shortage of RX descriptors.** Sending a 1 MiB file 8 at a time gave 61.6 MB/s, with a latency p99 of 4 seconds. The RX frames counted by GEM (441,921) were more than the number the driver received (413,648), and RSR showed BNA and RXOVR.
   - lib-lwip's TX retries without yielding until the TX ring has space, so the RX thread cannot run meanwhile
   - Raising the RX descriptors 64 → 256 → 1024 gave 61.6 → 84.4 → 107 MB/s (rp1gem.c, `../rpi-net-port` README §4.3 item 6)
   - Even in the first run with 1024 (0057), RSR showed BNA, and there was a gap of 124 frames from GEM's RX count. In the 3 rounds of the comparison (0111 onward) the gap was 0, and RSR was 3 (received, BNA. The BNA flag remains, but there is no difference in the counts. We did not check when it was set)
   - We also tried yielding on the TX side, but it dropped to 8.1 MB/s, so we dropped it

5. **The cause of 1 MiB being at 96% of the limit was the TX ring size (2026-10-25 morning).** Changing the TX style to a terminating descriptor (TXTERM), the same as Linux, still gave 107.4 MiB/s. Raising the TX ring from 32 → 128 slots gave 110.9 MiB/s (99.3% of native). We changed `defconfigs/rpi` to this form (`../rpi-net-port` README §4.4)

## 3. Native vs KVM vs bare metal (2026-10-25 1:10 – 1:23)

(The values of 2026-11-03, with pi5b as the client and TLSF as the allocator, are in §8)


Conditions:
- All three use the same nginx 1.28.3 source (the nginx-port import, the same hand-written autoconf output, the same set of modules) and the same `nginx.conf` (1 process, poll)
- **Native**: built on Pi 5 Linux with static glibc linking (`build-native.sh`). `taskset -c 1`, governor performance. The same optimization -O2 -mcpu=cortex-a72, but without the flags Unikraft adds globally (-fno-stack-protector, -fPIE, -mno-outline-atomics, etc.)
- **KVM**: QEMU/KVM on Pi 5 (`nginx_qemu-virt.img`). 1 vCPU, `taskset -c 1`, directly on the LAN via macvtap + vhost-net. Governor performance
- **Bare metal**: `nginx_rpi.img`. rp1gem.c with interrupts and 1024 RX descriptors. For TX, row 1 of the table is TXSPLIT with 32 slots, row 2 is TXTERM with 128 slots. The frequency is whatever the firmware left (not checked). The diagnostic ramlog is still included (it writes only the boot log; there is no output during measurement)
- Core usage differs: native kernel interrupts and softirqs, and KVM's vhost-net thread, can run on other cores. Only bare metal processes everything (driver, TCP/IP, nginx) on 1 core
- The client is `client` (wired 1 GbE, round trip about 0.7 ms). `wrk` runs 8 seconds each
- One round is native → KVM → bare metal; we ran 3 rounds

| Average (3 rounds) | `/` concurrency 1 (req/s) | concurrency 1 mean latency (ms) | `/` concurrency 8 (req/s) | concurrency 8 p99 (ms) | `/` reconnect per request (req/s) | `/1m.bin` concurrency 8 (MiB/s) | `/1m.bin` p99 (ms) |
|---|---|---|---|---|---|---|---|
| Native | 3,339 (3,328–3,350) | 0.298 | 25,370 (25,278–25,478) | 0.34 | 515 (483–535) | 111.6 | 72.4 |
| KVM | 2,759 (2,739–2,771) | 0.361 | 20,196 (19,990–20,318) | 0.52 | 494 (483–504) | 112.7 | 84.4 |
| Bare metal (TXSPLIT, TX ring 32 slots) | 3,815 (3,814–3,815) | 0.260 | 32,195 (32,076–32,423) | 0.30 | 520 (496–552) | 107.2 | 92.0 |
| Bare metal (TXTERM, 128 slots, 5:39–5:50) | 3,815 (3,815–3,815) | 0.260 | 31,673 (31,320–32,006) | 0.29 | 552 (539–559) | 110.1 | 98.2 |

How to read it:
- **For requests for a small page (index.html, 314 bytes), bare metal is the fastest.**
  - At concurrency 1: 1.14 times native, 1.38 times KVM
  - At concurrency 8: 1.27 times native, 1.59 times KVM
  - Variation across the 3 rounds is within 1%
  - With the small server in `../rpi-net-port` (`main.c`) it was 1.33 times and 1.44 times, so the gap narrows by the amount of nginx's processing
- KVM is 0.80–0.83 times native (the cost of vhost-net and virtualization)
- Reconnect per request (`Connection: close`) is 490–520 req/s for all three, with almost no difference. It appears to be determined by the client side (connection setup)
- For the 1 MiB file (TX bandwidth), native and KVM are at the 1 GbE limit (111–113 MiB/s, about 940 Mbit/s of TCP payload). Bare metal is at 96% (107 MiB/s) with a 32-slot TX ring, and 98.6% (110.1 MiB/s) with 128 slots (§2 item 5)
- Records:
  - `evidence/native-20261025-0110, 0114, 0118.txt`
  - `evidence/kvm-20261025-0111, 0115, 0119.txt`
  - `evidence/baremetal-20261025-0111, 0115, 0119.txt` (TXSPLIT, 32 slots)
  - `evidence/baremetal-20261025-0539, 0544, 0550.txt` (TXTERM, 128 slots. Before the stall re-kick added after this (`../rpi-net-port` README §4.4 item 5))

## 4. Remaining

- (Done, 2026-10-25 21:27–21:39) **The issue where the p99 of reconnect per request (`Connection: close`) sometimes reaches 120–165 ms is resolved by the kicker thread (`CONFIG_APPRPINET_RP1GEM_KICKER`).** Before, it also occurred 0 times in 4 without the thread, so we could not say it helped. We changed to measuring only reconnect per request 9 times within one boot (`MODE=close bash run-baremetal.sh`, `MODE=close` in `nginx-client.sh`), and booted with the thread (`rpi`) and without (`defconfigs/rpi-nokick`) alternately, 2 times each:

  | Version | Boot | p99 of the 9 runs (ms) | Runs over 100 ms |
  |---|---|---|---|
  | `rpi` (with thread) | 2127 | 1.04–1.79 | 0 |
  | `rpi-nokick` | 2130 | 0.97–1.23, only the 8th 127.4 | 1 |
  | `rpi` | 2132 | 1.00–1.92 | 0 |
  | `rpi-nokick` | 2135 | 1st 72.8, 4th–8th 121.6–184.2 | 5 (6 counting 72.8) |

  With the thread, all 18 runs were under 2 ms; without it, 7 of 18 runs were 72–184 ms (`evidence/baremetal-20261025-2127–2135.txt`). This is a manifestation of the issue where received frames are left in the ring (`../rpi-net-port` README §4.4 item 14), and the kicker picks them up within 2 ms. The root cause of frames being left behind (whether RCOMP is not raised, or RX runs before the descriptor is visible) remains open in `../rpi-net-port`
- (Done, 2026-10-25 22:38–23:11) **The issue where the request rate keeps dropping under continued reconnect per request was due to lwIP TIME_WAIT connections accumulating without bound.** We added a patch that sets a limit (`../rpi-baremetal-port/patches-lwip/0004`, `CONFIG_LWIP_TCP_TIMEWAIT_MAX=64`) to the nginx defconfigs (`rpi`, `qemu-virt`, `rpi-demo`, `rpi-nokick`)
  - Over 9 repetitions, both versions dropped run by run from 512 → 58 req/s. Native, with the same client and procedure, does not drop (540–785 req/s, `evidence/native-20261025-2139.txt`). KVM dropped in the same way (459 → 60 req/s, `kvm-20261025-2238.txt`). It is on the Unikraft side, not the driver
  - Waiting 75 seconds without load, connection time stays at 1.0–1.25 ms. It got worse after many connections were closed, and did not recover with rest (5.9 ms after a total of 38 seconds of load, 18 ms after a further 30 seconds of rest). After 40 seconds of load, the client's `connect()` went 1.0 → 5.7 ms, of which the SYN round trip measured by the kernel (TCP_INFO rtt) went 1.0 → 2.5 ms (we did not keep a record of this diagnosis. It was measured with a small script on the client side)
  - **Cause:** lwIP in this configuration takes pcbs with malloc rather than from a fixed table (`LWIP_HEAP` → `MEMP_MEM_MALLOC 1`). The limit `MEMP_NUM_TCP_PCB` (64) has no effect, and the code that kills the oldest TIME_WAIT when pcbs run out (`tcp_alloc` → `tcp_kill_timewait`) does not run either. TIME_WAIT connections stay in the list for 2 × MSL (120 seconds); closing 500 per second gives tens of thousands. lwIP walks this list from the front for every received frame (native Linux uses a hash table)
  - **Fix:** when taking a new pcb, if there are at least the limit (64) TIME_WAIT pcbs, kill the oldest. This gives the same behavior as the fixed-table configuration (`LWIP_POOLS`). We added a patch to the lwIP core (lib-lwip `patches/0015-tcp-limit-timewait.patch`) and a Kconfig option (default 0 = no limit). In existing build dirs the lwIP source is already extracted and the new patch is not applied, so `build.sh` stops if it is not applied
  - **Result:** repeating 9 times (`kvm-20261025-2246.txt`) and 12 times (`2247`) on KVM, and 9 times on bare metal (`baremetal-20261025-2306.txt`), it no longer kept dropping (bare metal: 578, 599, 607, 213, 216, 219, 215, 343, 592 req/s). The SYN round trip stayed at 1.0–1.3 ms (measured during 2247). A single reconnect-per-request run went 520 → 602 req/s (`2309`)
  - **Remaining dips (client side):** dips to 190–343 req/s in some middle runs remain. Even then the SYN round trip is 1.0 ms, and only the client's `connect()` is slow (5.6 ms). The client has 15,000–20,000 TIME_WAIT connections to this server, and we think it is the search for a free port. Native also accumulates TIME_WAIT on the client (3,502 in 8 seconds), and we do not know why its dips are smaller
  - **(2026-10-29) It did not reproduce today.** To count the client's TIME_WAIT, each line of `nginx-client.sh` `MODE=close` now also gives the client's TIME_WAIT count at the end of the round (`tw=`). Native (`evidence/native-20261029-1118.txt`) and bare metal (`evidence/baremetal-20261029-1119.txt`, `rpi`) were measured 9 rounds each:

    | | Request rate (req/s, 9 rounds) | Client TIME_WAIT (after round 9) |
    |---|---|---|
    | Native | 3,386–3,388 | 15 |
    | Bare metal | rounds 1–6 4,541–4,555, rounds 7–9 4,340–4,347 | 14 |

    - The client's TIME_WAIT stayed at 15 or fewer over 9 rounds in both: almost no connection was closed first by the client, unlike the 15,000–20,000 of 10-25. The only dip was 4.5% from round 7 on bare metal
    - Today the request rate itself is 4–8 times that of 10-25 (native 540–785, bare metal 213–607 req/s), and the client's round trip shrank from 0.8 ms to 0.24 ms. Something seems to have changed on the client (client), but what has not been examined. Whether the 10-25 dips were the client's free-port search remains unverified
- **Measurements around 23:00 on 2026-10-25 were made with the client link at 100 Mbit/s.** After rebooting the client (client), the link repeatedly came up at 1 Gbit/s and dropped, then fell to 100 Mbit/s (client dmesg). It appears to be a cable or port problem. Keep-alive concurrency 8 in `baremetal-20261025-2309.txt` etc. (19,754 req/s, 10.4 MB/s) and the 1 MiB bandwidth (about 9.5 MB/s) are capped by the link and cannot be compared with §3. On the morning of 2026-10-26 we replaced the cable and it returned to 1 Gbit/s (1 MiB at 111.6 MB/s on native, `native-20261026-0646.txt`), and we re-measured the values in §7 and §7.1
- (Done) The TX bandwidth being at 96% of the limit became 98.6% with a 128-slot TX ring (§2 item 5). Having GEM generate the TX checksum made no difference (`defconfigs/rpi-txcsum`, `evidence/baremetal-20261025-0205.txt`)
- For `--wrap` in `rpi-trace`, the partial link is sometimes not rebuilt when `LDFLAGS` changes, so delete the build dir before building

## 5. How to record the video (2026-10-25 evening)

We made a version `rpi-demo` to record bare-metal nginx running. There are 2 screens:

1. **UART0** (GPIO 14/15 on the 40-pin header. In the serial console, "Terminal → Serial Port Terminal", `/dev/ttyS1`, 115200). The following appear in order:
   - Linux reboot log → Unikraft boot log (Ethernet link, DHCP) → banner
   - `*** nginx 1.28.3 on Unikraft, Raspberry Pi 5 bare metal: http://<IP>:8080/ ***`
   - One line per browser or curl request (`nginx: <client address> "GET / HTTP/1.1" -> 200, 2114 bytes`)
   - Under load, every second the number of frames received and sent and Mbit/s (`[  31 s] in 1725 pkt 0.8 Mbit/s | out 82861 pkt 945.5 Mbit/s`)
   - After 300 seconds, it reboots after `runner: 300 s elapsed` and returns to Linux `login:`
2. **Browser** at `http://<IP>:8080/`. A page nginx builds with SSI, showing the nginx version, server and client addresses, the connection number, the number of requests on that connection, and the software layers

Procedure:

```bash
bash build.sh rpi-demo
bash demo-baremetal.sh            # boots with tryboot; when HTTP responds, prints ready and the URL (about 30–40 seconds after the reboot command). Waits until it returns to Linux
bash demo-baremetal.sh curl       # (in another terminal) fetch once. One request log line appears on UART0
bash demo-baremetal.sh load 10    # (in another terminal) fetch the 1 MiB file 8 at a time for 10 seconds. Per-second volume appears on UART0
```

Suggested recording order: have the the serial console serial screen open → `demo-baremetal.sh` (Linux goes down and Unikraft boots) → open the page in the browser and reload a few times (one request line at a time on UART0) → `load` (lines around 900 Mbit/s on UART0) → after 5 minutes, the return to Linux.

Implementation:
- The configuration and page in `root-rpi-demo/` are overlaid on `root/` and put in the initrd (`build.sh`. If `root-<defconfig>/` exists it is overlaid). The initrd of `rpi` used in the comparison does not change
- The request log goes to `access_log /dev/stdout`. For this we added devfs (`CONFIG_LIBDEVFS`, `CONFIG_LIBDEVFS_AUTOMOUNT`). Requests without a User-Agent (wrk, ab in `load`) are not logged. Each line waits until it is fully sent to the UART, so logging all load requests would slow things down
- This nginx has no rewrite and no PCRE. `return` and map regular expressions (to tell client types apart) could not be used
- The per-second volume is computed by runner.c (`CONFIG_APPRPINGINX_LIVE`) from rp1gem.c's counters (`rp1gem_traffic`, which adds frames and bytes sent and bytes received). It is Ethernet frame volume (excluding FCS); seconds under 0.1 Mbit/s are not printed
- The run time is 300 seconds (`rpi` is 120 seconds)
- What we checked (2 runs, `evidence/demo-20261025-2052.txt`, `2058.txt`):
  - From the reboot command until HTTP responded: about 42 seconds and 26 seconds (values seen by `demo-baremetal.sh` polling every 2 seconds). These were measured from the Mac, so they may include up to 20 s of delay: macOS treats a host that stops answering ARP as down for 20 s (`net.link.ether.inet.host_down_time`), so the first answer after the reboot can be noticed late (found on 2026-10-26). The page, the request log, the per-second volume and the return to Linux (`login:`) appeared
  - Load: in the 1st run the wired client (client) was not up, so we used ab on the Mac (1,022 requests in 10 seconds, 0 failures). In the 2nd run, after ab on the Mac (1,064 requests), wrk on the wired client for 10 seconds, 108.70 MB/s (1,082 requests)
  - The per-second TX volume on UART0 was 862–960 Mbit/s excluding the first and last seconds (940–954 Mbit/s during wrk in the 2nd run)
  - The per-second volume is divided by runner.c's 1-second interval (the time difference after sleeping), so second boundaries are not aligned with load boundaries
- We also checked with the image after fixing the placement of `rp1gem_traffic` (`evidence/demo-20261025-2202.txt`): the page, request log, URL and return to Linux appeared; ab on the Mac gave 108.8 MB/s for 8 seconds (847 requests, 0 failures), and the per-second lines on UART0 were 895–960 Mbit/s. wrk on the wired client was capped at about 100 Mbit/s because the client link was 100 Mbit/s at that time (it had become so on the client side after a reboot), and 6 timeouts occurred

## 6. Sending KVM guest output to UART0 (2026-10-25 22:08)

`SERIAL=uart0 bash run-kvm.sh` connects the KVM guest's serial port (QEMU's PL011) to the Pi's UART0 on GPIO 14/15 (`/dev/ttyAMA0`). The guest image is the same `nginx_qemu-virt.img` used in the comparison; only the host side changes:

- Pass `-chardev serial,id=s0,path=/dev/ttyAMA0,logfile=/tmp/kvm.log -serial chardev:s0` to QEMU (it is also kept in the log file, so reading the guest IP works as before)
- UART0 is also the host Linux console, so we stop `serial-getty@ttyAMA0` and set `/proc/sys/kernel/printk` to 1 (emergency only). When finished (even if interrupted), cleanup restores them
- QEMU puts the opened terminal in raw mode (no output conversion), so `stty opost onlcr` restores only the `\n` → `\r\n` conversion
- What we checked (`evidence/kvm-uart0-20261025-2208.txt`, measured values in `kvm-20261025-2208.txt`): on the serial console `/dev/ttyS1`, the guest boot log, banner, `Calling main(1, ['nginx'])` and nginx warnings were readable with line breaks. After finishing, the getty and kernel output settings were restored and `pi5 login:` appeared. The request rate was about 10% lower than KVM in §3 (2,426 at concurrency 1, 18,290 req/s at concurrency 8). Conditions differed (e.g. the client link was 100 Mbit/s), so we do not know whether it is due to UART0. The 1 MiB bandwidth was capped by the client link
- Linux native outputs to the same UART0 via config.txt (`enable_uart=1`, `dtparam=uart0_console`) and the kernel command line (`console=ttyAMA0,115200`) (`../rpi-net-port` README §4.5)

## 7. Resource usage comparison (2026-10-26 6:54–7:20, client link 1 Gbit/s)

(The values of 2026-11-03 are in §8)


We ran the same client procedure (the 5 items of `nginx-client.sh`, about 41 seconds) and measured the resources of the three. Counting is the same as the SQLite comparison (`../ARM_NATIVE_BENCHMARK.md` §2): for Unikraft we used resource-measurement images (`rpi-stats`, `qemu-virt-stats`, runner.c `CONFIG_APPRPINGINX_MEMSTATS`) that print allocator statistics (`LIBUKALLOC_IFSTATS_GLOBAL`, including page-granularity rounding). We measured once the previous night (from 23:25), but the client link had dropped to 100 Mbit/s (§4), so we replaced the cable and re-measured. All values below are re-measured

| Item | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| App memory | nginx resident memory 2.0 MB (idle) → peak 2.6 MB. Socket buffers are on the kernel side and not counted | Guest allocator: 10.6 MB before main → peak 64.5 MB (13,778 live allocations at once) | Allocator: 2.1 MB before main → peak 50.7 MB (11,812) |
| Image size in memory (text + data + bss) | nginx 1.9 MB (static link) | 3.9 MB (including the 1 MiB embedded initrd) | 12.3 MB (holds 1024 RX buffers and a 2 MiB descriptor region in BSS) |
| RAM needed by the guest | — | All 5 items passed with `-m 64M`. With 48M small pages pass, but responses broke off when sending 1 MiB 8 at a time | (can use all of the Pi's RAM. Peak above + image is about 63 MB) |
| Resident memory seen from the host | (same as above) | QEMU 74.5 MB (idle) → peak 123–124 MB (same with `-m 512M` and `64M`. 108 MB with 48M) | — |
| Memory of the OS itself | Linux idle 426–437 MiB (value from the SQLite comparison) | Host Linux (same as left) + QEMU | None (Unikraft is one with the app) |
| CPU time (during the client's about 41 seconds of measurement) | nginx 3.65 s, whole Pi 4.01 s | QEMU (including vCPU and vhost threads) 21.0–21.9 s, whole Pi 22.4–23.0 s (2 runs) | Cannot be measured (occupies 1 core. The other 3 cores are stopped) |

Speed at this time (same client for all three, 1–2 runs each):

| | concurrency 1 (req/s) | concurrency 8 (req/s) | reconnect per request (req/s) | 1 MiB bandwidth (MB/s) |
|---|---|---|---|---|
| Native | 3,341 | 26,188 | 561 | 111.6 |
| KVM (2 runs) | 2,755–2,772 | 20,228–20,443 | 574–586 | 112.4–112.7 |
| Bare metal (2 runs) | 3,814 | 30,198–30,431 | 627–631 | 109.4–109.5 |

How to read it:
- **App memory for Unikraft looks about 20–25 times native.** The difference in how the allocator counts is large. binary buddy's `malloc` rounds any small request up to a 4 KiB page (same as SQLite comparison §2). At the peak there are 12,000–14,000 live allocations, and 4 KiB × 12,000 ≈ 48 MB roughly matches. We did not break down the contents (lwIP pbufs or nginx buffers). Switching the allocator to TLSF reduced it to about one fifth (§7.1)
- The difference between KVM's 10.6 MB before main and bare metal's 2.1 MB is due to where RX buffers are placed (virtio-net takes them from the allocator, rp1gem.c holds them statically in BSS), and the totals cancel out against the difference in image size (3.9 + 10.6 ≈ 12.3 + 2.1)
- **CPU time for KVM is about 5.9 times native** (average of 2 runs 21.4 s vs 3.65 s). Besides RX/TX going through vhost and VM entries/exits, it includes the host KVM spinning for up to 0.5 ms after the guest waits (WFI) (`halt_poll_ns=500000`). We did not measure the value excluding this spinning. At 100 Mbit/s it was about 4.7 times (less data was sent)
- CPU time for bare metal cannot be measured from outside. The other 3 cores stay stopped, so the Pi as a whole uses only 1 core's worth
- Speed: bare metal at concurrency 8 (30,198–30,431) is about 4% lower than the TXTERM, 128-slot row in §3 (31,673, average of 3 runs). We did not check which of the changes in between (TIME_WAIT limit, kicker thread, etc.) had an effect. Reconnect per request is faster than §3's 552 (627–631)
- Records: native `evidence/native-20261026-0654.txt` (`RESOURCE=1 bash run-native.sh`), KVM `kvm-20261026-0655.txt`, `0656-56` (standard image, 2 runs), `0658` (stats version), `0718` (-m 64M), `0718-56` (-m 48M), bare metal `baremetal-20261026-0659.txt`, `0705` (standard, 2 runs), `0711` (stats version). Records at 100 Mbit/s: `native-20261025-2331`, `kvm-20261025-2327–2331`, `baremetal-20261025-2332`

### 7.1 Switching the allocator to TLSF (2026-10-26)

We made the same TLSF as SQLite (`../rpi-baremetal-port/workdir/libs/tlsf`, `LIBUKBOOT_INITTLSF`) usable for nginx as well (`build.sh` adds lib-tlsf if the defconfig has `CONFIG_LIBTLSF=y`. defconfigs `rpi-tlsf`, `qemu-virt-tlsf`, and stats versions `rpi-tlsf-stats`, `qemu-virt-tlsf-stats`). Unikraft's allocator statistics do not count TLSF's malloc path, so the stats versions print TLSF's own counters (usage and its peak, including block management overhead) as the increase from the time the runner thread is created (before nginx's main) (runner.c `CONFIG_APPRPINGINX_TLSFSTATS`). We first measured while the client link was 100 Mbit/s (4:56–5:10), then replaced the cable and re-measured at 1 Gbit/s (6:55–7:20). The values below are re-measured

| Peak increase from before main | binary buddy (default) | TLSF |
|---|---|---|
| KVM | 53.9 MB (64.5 − 10.6) | 11.9 MB |
| Bare metal | 48.6 MB (50.7 − 2.1) | 10.2 MB |

| KVM guest RAM (`-m`) | binary buddy | TLSF |
|---|---|---|
| Minimum at which all 5 items pass | 64M (with 48M, 1 MiB×8 breaks off) | 24M (with 16M, responses broke off on 1 MiB×8, and reconnect per request also dropped to 489 req/s) |
| QEMU peak resident memory at that point (VmHWM) | 124.1 MB | 86.9 MB |
| QEMU resident memory with `-m 512M` | 74.5 MB (idle) → 123–124 MB | 583 MB (right from boot) |

| Speed (2 runs each, alternating) | concurrency 1 | concurrency 8 | reconnect per request | 1 MiB bandwidth (MB/s) |
|---|---|---|---|---|
| KVM buddy | 2,755–2,772 | 20,228–20,443 | 574–586 | 112.4–112.7 |
| KVM TLSF | 2,766–2,773 | 20,301–20,416 | 579–582 | 112.9 |
| Bare metal buddy | 3,814 | 30,198–30,431 | 627–631 | 109.4–109.5 |
| Bare metal TLSF | 3,814 | 30,262–30,465 | 620–623 | 110.9–111.0 |

- **Peak app memory dropped to about one fifth** (KVM 11.9 MB, bare metal 10.2 MB). We think this is the removal of binary buddy's page-granularity rounding. It still does not reach native nginx's resident memory (peak 2.6 MB). On native, socket buffers are on the kernel side and not counted
- **RAM needed by the guest went 64M → 24M.** QEMU's resident memory seen from the host also drops 124.1 → 86.9 MB if a just-sufficient -m is chosen
- **However, TLSF touches all of the guest RAM at boot**, so with a large -m all of it becomes resident (583 MB with 512M). With binary buddy only touched pages become resident. If using TLSF, match -m to the needed amount
- **Speed does not change.** Only the 1 MiB bandwidth on bare metal with TLSF was 1.4% higher in both runs (110.9–111.0 vs 109.4–109.5). The difference is small and there are 2 runs each, so we cannot say for certain it is an effect of TLSF
- The stats lines showed a flag that "a peak during boot remains in the record" (`WARNING: max != used at init`). The values grow beyond the value at the point before main, so the peak during load is read correctly
- Records (1 Gbit/s): KVM `evidence/kvm-20261026-0656.txt`, `0657` (standard, 2 runs), `0659` (stats version, P4: tlsf line), `0719` (-m 24M), `0720` (16M), bare metal `baremetal-20261026-0702.txt`, `0708` (standard, 2 runs), `0713` (stats version). At 100 Mbit/s: `kvm-20261026-0459–0502`, `baremetal-20261026-0506` (same trend, peak increase 10.2 MB, passed with -m 24M. The record of the 32M run was overwritten and does not remain)

## 8. Three-way comparison with the current build and client (2026-11-04)

§3 and §7 were made with client as the client and the binary buddy allocator. They were measured again, three times each, with pi5b as the client (Debian 13, wired 1 GbE) and the current defaults (TLSF without clearing at boot), in the same rounds as SQLite, the small server and Redis (`../ARM_NATIVE_BENCHMARK.md` §1.4 and §2.2, `../rpi-baremetal-port/apps-3way.sh`). All three keep the packet work on one core (native on `taskset -c 1` with the Ethernet interrupts also on core 1; KVM 1 vCPU and `-m 512M` with the whole QEMU and the host's interrupts on core 1), the clocks are ARM 2.4 GHz and core 910 MHz (bare metal with `force_turbo=1` in tryboot.txt), and native and KVM were measured 180 s after the Pi booted (`../ARM_NATIVE_BENCHMARK.md` §5.5).

| Test (mean of 3) | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| 1 connection (req/s) | 5,543 | 3,838 (0.69×) | 7,217 (1.30×) |
| 8 connections (req/s) | 45,888 | 21,755 (0.47×) | 36,553 (0.80×) |
| New connection per request (req/s) | 3,396 | 2,288 (0.67×) | 4,755 (1.40×) |
| 1 MiB, 8 at a time (MB/s) | 112 | 112 | 111 |
| nginx memory (2026-11-03) | peak resident 2.50 MiB | TLSF peak 10.48 MiB | TLSF peak 9.65 MiB |
| QEMU's peak resident memory, seen from the host | — | 79.8 MiB | — |
| CPU time during the client run (s) | nginx 10.32, whole Pi 11.83 | QEMU 24.30, whole Pi 24.93 | cannot be measured |

- Bare metal is fastest with one connection and with a new connection per request, but at 0.80× native with 8 connections. In §3 (2026-10-25) bare metal was faster than native with 8 connections (30,198–31,673 against 26,188). With the new client native rose from 26,188 to 45,888 while bare metal stayed in the 30,000s (36,553), so a limit on the bare-metal side seems to have become visible. The cause was opening the file on every request (§9)
- Compared with the 2026-11-03 run (packet-work cores, bare-metal core clock and the state before measuring not matched), every value was the same within 3%
- Records: `../rpi-baremetal-port/evidence/apps3way-perf-20261104-1533.txt` and the `evidence/{native,kvm,baremetal}-20261104-*.txt` it names. The 2026-11-03 run is `apps3way-perf-20261103-0907.txt`. Resources in `apps3way-stats-20261103-0947.txt`

## 9. Why bare metal is slow with 8 connections: opening the file on every request (2026-11-03)

**Aim.** In §8 bare metal stayed at 0.77× native with 8 connections only. Find out why.

**Means.** A client mode that repeats only the 8-connection test (8 s) five times (`MODE=c8`, `nginx-client.sh`), run once on bare metal for each of the following (`arm_freq_min=2400` in tryboot.txt), and the same two on native:
- A: the current default (`rpi`). The driver's count of send calls that found the ring full (`gem_tx_busy`) then belongs to the 8-connection test alone
- B: nginx keeping opened files (`open_file_cache max=16`, `root-rpi-ofc/conf/nginx.conf`, defconfig `rpi-ofc`), which removes the per-request open, fstat and close of the file

**Results** (range of the five, req/s):

| | Default | `open_file_cache` |
|---|---|---|
| Bare metal | 35,270–36,291 (`gem_tx_busy=0`) | 46,332–46,492 (`gem_tx_busy=0`) |
| Native | 45,615–46,447 | 46,050–47,266 |

**Conclusion.**
- **The send path is not the cause.** With the 8-connection test alone the ring was never full. The 9 in 10 `gem_tx_busy` taken as evidence in §8 and in `../ARM_NATIVE_BENCHMARK.md` §1.4 came from the 1 MiB test of the same runs, where a full ring is expected at full bandwidth
- **The cause is opening the file on every request.** With the opened file kept, bare metal is 30% faster and equal to native; native does not change. What is heavy on Unikraft is walking the path (§10)
- With the file kept, bare metal and native give almost the same value, so the client (wrk on pi5b, 2 threads) may be the limit; which is faster cannot be said from this
- The default `nginx.conf` is unchanged (all three are compared with the same configuration)
- Records: `evidence/baremetal-20261103-1203.txt` (A), `1206` (B), `native-20261103-1209.txt` (default), `1210` (B's configuration)

## 10. What makes opening a file costly: the depth of the path (2026-11-03 to 04)

**Aim.** §9 found that bare-metal nginx is slow with 8 connections because it opens the file on every request. Find which part of that is heavier on Unikraft than on Linux.

**Means.** `../rpi-vfs-port/vfsbench.c` times open, fstat, read, close and stat, and a call that does nothing (getpid), 100,000 times each. The file has 314 bytes (the size of this port's index.html) and is placed at depth 1 (`/vfsbench-index.html`) and at nginx's depth of 5 (`usr/local/nginx/html/index.html`). The same source ran natively (tmpfs and ext4, `taskset -c 1`) and on Unikraft KVM and bare metal (ramfs) (`../rpi-vfs-port/vfs-3way.sh`, three times each).

**Results** (nanoseconds per call, range of three; `../rpi-vfs-port/evidence/vfs3way-20261104-0658.txt`, the run with depth 1 only in `vfs3way-20261103-1440.txt`):

| Operation | Native tmpfs | Native ext4 | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|---|
| getpid | 168–170 | 169–170 | 10 | 10 |
| open + close (depth 1) | 913–923 | 1,094–1,112 | 1,218–1,221 | 1,218–1,222 |
| fstat | 258–263 | 265–272 | 107 | 107 |
| pread 314 bytes | 322–323 | 400–407 | 200–201 | 201–206 |
| stat (depth 1) | 543–552 | 593–619 | 1,053–1,054 | 1,053–1,055 |
| open + fstat + read + close (depth 1) | 1,561–1,579 | 1,872–1,917 | 1,541–1,543 | 1,541–1,547 |
| open + close (depth 5) | 1,117–1,138 | 1,225–1,240 | 3,535–3,537 | 3,521–3,522 |
| stat (depth 5) | 723–731 | 763–771 | 3,377 | 3,368–3,374 |
| open + fstat + read + close (depth 5) | 1,747–1,768 | 1,942–1,966 | 3,857–3,864 | 3,845–3,855 |

**Conclusion.**
- **What is heavy on Unikraft is walking the path.** Each extra level adds about 0.58 µs on Unikraft (stat from 1,054 to 3,370 ns) and about 0.05 µs on Linux. fstat, read and the system call itself (getpid; a function call on Unikraft, 10 ns) are faster on Unikraft
- At depth 1, one request's file work (open + fstat + read + close) costs the same as native; at nginx's depth of 5 it is about 2.1 µs slower. If nginx walks the path about three times per request, that is close to what keeping opened files saved in §9 (about 6.6 µs per request, 35,600 to 46,400 req/s). How many times nginx really walks it was not counted
- KVM and bare metal give the same values, so virtualisation plays no part. The cause seems to be vfscore's path resolution (vfs_lookup and the dentry handling), not measured per function. It is a candidate for an improvement upstream

## 11. The share of opening the file with PSH and AMP as defaults (2026-11-06)

**Aim.** In the three-way comparison with the client pinned (`../ARM_NATIVE_BENCHMARK.md` §1.7), bare-metal nginx on 8 connections was only 1.03× native after the transmit, below the other apps (1.16–1.26×). We check whether opening the file per request (§9) still explains this with the current build, which has the PSH fix (`LWIP_WRITEV_PSH`) and AMP as defaults.

**Means.** As in §9, the 8-connection test (8 s) alone repeated 5 times (`MODE=c8`), default against `open_file_cache` (`rpi-ofc`, `root-rpi-ofc/conf`). The conditions match the three-way comparison: the client's processes on its cores 1–3; bare metal with `pciex4_reset=0 force_turbo=1` in tryboot.txt; native with `ONECORE=1`, `SETTLE=180` and the Pi's eth0 coalescing at 1 µs, measured after sending 64 MiB from the Pi. Native ran default and `open_file_cache` alternately, twice each (`ofc-ab.sh`).

**Results** (req/s; mean and range of 5 runs for bare metal, 10 for native. `evidence/ofc-ab-20261106-2238.txt`):

| | Default | `open_file_cache` | Gain | Time saved per request |
|---|---|---|---|---|
| Bare metal | 59,135 (58,963–59,363) | 90,270 (89,951–90,467) | +53% | 5.8 µs |
| Native | 57,055 (56,550–57,479) | 74,454 (74,325–74,530) | +30% | 4.1 µs |
| Bare metal / native | 1.04× | 1.21× | | |

**Conclusion.**
- **With the current build too, bare-metal nginx's small ratio on 8 connections comes from opening the file per request.** With the files kept open, bare metal is 1.21× native, in line with the other apps on 8 connections (1.16–1.26×)
- The file work per request takes about 1.7 µs longer on bare metal (5.8 vs 4.1 µs), which agrees with the 2.1 µs measured in §10 for a path of depth 5
- In §9 (2026-11-03) native did not change with `open_file_cache`; this time it rose 30%. We think §9's native was held back by the client or by the Pi's coalescing (49 µs) under that day's conditions, before the PSH fix; this was not checked
- The first five native lines of this record (42,700–43,200 req/s) were measured with the Pi's eth0 coalescing at the Pi OS default (49 µs) and are not comparable. `ofc-ab.sh` now sets it to 1 µs, as the three-way comparison does
- The default `nginx.conf` is unchanged (all three are compared with the same configuration)

## 12. Why walking the path is costly: a dentry is freed on every close (2026-11-07)

**Aim.** §10 showed that Unikraft gets about 0.58 µs slower per extra path component, and §11 confirmed that this keeps bare metal's ratio small on 8 connections. The aim here is to find which part of vfscore takes that time.

**Means.** We read vfscore's path resolution (`namei_resolve` in `lib/vfscore/lookup.c`, and `dentry.c`), which suggested that the cause is that dentries are freed every time the file is closed. To test that, we added to `../rpi-vfs-port/vfsbench.c` a form that holds the depth-5 file open on another descriptor while timing the same calls (held). We ran it 3 times on native (tmpfs) and on Unikraft KVM; bare metal was not run, since §10 found KVM and bare metal equal (`../rpi-vfs-port/evidence/vfs-held-20261107-0935.txt`).

**What the source shows.**
- `namei_resolve` first looks up the dentry hash with the full path, and returns at once on a hit
- On a miss it walks from the root, and for each component it:
  - rebuilds the path (`strlcat`)
  - locks the directory's vnode
  - looks up the hash with the partial path
  - if there is no entry, calls the file system's lookup (`VOP_LOOKUP`)
  - allocates a dentry (`calloc` and `strdup`)
- `drele` removes a dentry from the hash and frees it when its last reference goes, and drops one reference on its parent. There is no cache that keeps unused dentries
- nginx opens and closes index.html on every request. On the close, the dentries of the file and of the four directories above it are all freed, so the next request walks the path again component by component

**Results** (ns per call, range of 3 runs):

| Call (depth 5) | Native tmpfs | Unikraft KVM | Unikraft KVM (held open) |
|---|---|---|---|
| open + close | 1,120–1,143 | 3,532–3,553 | 677–679 |
| stat | 720–735 | 3,376–3,378 | 478–479 |
| open + fstat + read + close | 1,758–1,768 | 3,857–3,858 | 1,005–1,006 |

**Conclusions.**
- **Walking the path is costly because the dentries are freed on every close.** With the file held open, so that the dentries stay, Unikraft's per-request calls at depth 5 drop from 3,857 to 1,005 ns, 0.76 µs faster than native (1,762 ns). Native does not change
- With a cache that keeps dentries in vfscore, bare-metal nginx should take about 2.9 µs less per request. We expect it to come close to §11's result with `open_file_cache` (bare metal 1.21× native), but this has not been tried
- Adding the cache needs matching changes to how dentries are handled in unlink (`dentry_remove`), rename (`dentry_move`), rmdir and unmount. It changes the Unikraft tree that every port uses, so it is off by default; §13 tries it as a prototype

## 13. A prototype cache of unused dentries (2026-11-07)

**Goal.** §12 found that Unikraft's path walk is slow because vfscore frees a dentry at every close. This section checks how much a cache that keeps unused dentries in vfscore changes the file calls and nginx's 8 connections. It also checks that no stale dentry comes back after a file is removed or renamed, or a directory is removed.

**Means.**
- We wrote `../rpi-baremetal-port/patches-unikraft/29-vfscore-dentry-cache.diff`. It changes the following.
  - `drele` does not free a dentry at once when its last reference goes. The dentry stays in the hash table, on a least-recently-used list.
  - `LIBVFSCORE_DENTRY_CACHE` sets how many dentries the list keeps. Beyond that, the oldest is freed. The default is 0, which frees at once, as before.
  - A dentry found in the hash table that is on the list is taken off it and used.
  - Dentries taken out by unlink and rmdir (`dentry_remove`) are marked. They are freed at their last release and never go on the list.
  - The list is emptied before a rename and before an unmount. A rename's `dentry_move` only fixes dentries in use, and an unmount cannot have leftover dentries holding references to the mount's root and vnodes.
  - The release of parents is a loop instead of a recursion. Pushing a dentry out of the list can put its parent on the list, which can push out another.
  - A dentry without a parent (the root of a mount) never goes on the list. devfs and 9pfs release the root dentry when they are unmounted; left on the list, it would be pushed out after the mount was freed and touch the freed mount. `umount2` asserts, before it frees the mount, that no dentry of that mount is on the list.
- The tree is shared by all ports, so the default stays 0. Defconfigs that set 64 (`*-dcache`) were added to `../rpi-vfs-port` and to this port. Later, after the three-way comparison was measured three times each, the default became 64 on 2026-11-08.
- `../rpi-vfs-port/vfsbench.c` gained 15 checks. Each looks the same paths up again after create, unlink, rename and rmdir. One creates 200 files and looks each up twice, so dentries are also pushed out of the list.
- To see that the checks can catch a stale dentry, we removed the emptying before rename for one build. On KVM that build stopped at `dentry.c`'s reference-count assert, because a child dentry was on the list.
- The handling of mount roots was checked with a defconfig that adds devfs (`../rpi-vfs-port/defconfigs/qemu-virt-dcache-devfs`). It mounts devfs, looks up `null`, unmounts, and pushes 400 files through the list, three times. A build without the rule that keeps roots off the list stopped at `umount2`'s assert. Without that assert, though, the checks passed even though the freed mount was touched. The fault does not show, so the assert is what catches it.
- vfsbench ran twice each on native, KVM and bare metal (`../rpi-vfs-port/evidence/vfs3way-dcache-20261107-1125.txt`; without the cache, `vfs3way-20261107-1127.txt`).
- nginx ran with `../rpi-baremetal-port/apps-3way.sh amp-pin`: twice with the cache (`UKSUF=-dcache`) and once without (`../rpi-baremetal-port/evidence/apps3way-amp-pin-20261107-1138.txt` and `-1151.txt`). Native was put in the high state by the procedure of `../ARM_NATIVE_BENCHMARK.md` §1.7 first.

**Results.** All 15 checks passed on native, KVM and bare metal, with and without the cache. The devfs check also passed all three rounds on KVM.

vfsbench (nanoseconds per round; range of 2 runs, 4 for native):

| Call | Native tmpfs | Bare metal, no cache | Bare metal, cache |
|---|---|---|---|
| depth 5 open + close | 1,119–1,148 | 3,622–3,631 | 674 |
| depth 5 stat | 715–728 | 3,466–3,478 | 483 |
| depth 5 open + fstat + read + close | 1,751–1,774 | 3,963–3,968 | 991–992 |
| depth 1 open + fstat + read + close | | 1,553 | 919 |

KVM gave about the same values as bare metal (the depth 5 request went from 3,957–3,961 ns to 986–990 ns). With the cache, the values match §12's run with the file held open (1,005 ns).

nginx (req/s; two runs with the cache, one without):

| | No cache | Cache |
|---|---|---|
| Bare metal, 1 connection | 9,205 | 9,685, 9,996 |
| Bare metal, 8 connections | 59,350 | 83,300, 83,137 |
| Bare metal, reconnect per request | 4,944 | 5,140, 5,138 |
| KVM, 1 connection | 5,506 | 5,752, 5,782 |
| KVM, 8 connections | 21,339 | 25,458, 25,458 |
| Native, 8 connections (same run, high state) | 58,339 | 57,600, 57,925 |
| Bare metal / native (8 connections) | 1.02× | 1.45×, 1.44× |

No run had errors or non-2xx responses.

After the fix that keeps mount roots off the list, vfsbench ran twice each and nginx once with the cache (`../rpi-vfs-port/evidence/vfs3way-dcache-20261107-1241.txt`, `vfs3way-20261107-1244.txt`, `../rpi-baremetal-port/evidence/apps3way-amp-pin-20261107-1245.txt`). All checks passed. Bare metal's depth 5 request took 955 ns with the cache and 3,870–3,884 ns without. Bare-metal nginx on 8 connections served 82,475 req/s, 1.42× native in the same run (58,231). Both are within a few percent of the tables above.

**Conclusions.**
- **With the cache of unused dentries, bare-metal nginx's 8 connections rose 40%, to 1.42–1.45× native after the send.** The "Bare metal / native" row and the run after the fix (1.42×) show it. This is short of §11's `open_file_cache` (90,270 req/s, 1.21×). Still, without any change to nginx's configuration, it is above the other apps' 8 connections (1.16–1.26×). The ratio is larger than for the other apps because native still spends 1.75 µs on the same file calls.
- Bare metal's time per request at 8 connections fell from 16.8 µs to 12.0 µs, by 4.8 µs. This is more than vfsbench's difference for the depth 5 request (about 3.0 µs). nginx looks the path up twice per request, and with that sequence the file calls become 5.8 µs shorter (§16).
- At 1 connection the rise is small, 5–9%. There the file calls are a small part of the time spent waiting for the response.
- A cached dentry is used without asking the file system again, so only file systems that ask for the cache use it (ramfs and devfs; 9pfs by a setting, §14).
- This is a candidate for an upstream improvement. §15 changed rename to drop only the dentries below the renamed directory.

## 14. The cache of unused dentries on 9pfs (2026-11-07)

**Goal.** A dentry kept by §13's cache is used without asking the file system again. A 9pfs share can also change on the host. This section checks whether a stale file then comes back, and decides whether 9pfs should use the cache.

**Means.**
- `../rpi-vfs-port/vfsbench.c` gained a 9pfs check (`check_9p`).
  - The guest mounts the share at `/9p` and looks up `gone` (7 bytes) and `repl` (3 bytes).
  - 4 s after the guest says it is ready, the host removes `gone` and makes `repl` anew with 30 bytes.
  - Every 100 ms the guest stats `gone`, opens and reads `repl`, and reports how long the changes took to show (at most 15 s).
  - It also times 2,000 stats of `/9p/gone`.
- `../rpi-vfs-port/vfs-9p.sh` runs it. On the Pi's KVM it passes `/tmp/vfs9p` with virtio-9p (virtio-mmio; virtio-pci gets no interrupts here without MSI-X) and QEMU's local backend.
- The first runs used a build that caches dentries of every file system (`../rpi-vfs-port/evidence/vfs9p-20261107-1400.txt`, `-1401.txt`). After those results, the cache was changed so that it is used only when a file system asks for it, and measured again (`vfs9p-20261107-1409.txt`).
  - `struct vfsops` gained `vfs_flags`, and only dentries of file systems that set `VFSOPS_DENTRY_CACHE` go on the list.
  - ramfs and devfs always set it, since their contents change only through vfscore.
  - 9pfs sets it only with `LIB9PFS_DENTRY_CACHE` (default n).

**Results.**

| Image | One 9pfs stat | Until the host's changes show |
|---|---|---|
| No cache | 182–184 µs | 4.1 s (both `gone` and `repl`) |
| Cache of 64, every file system (before the change) | 49 µs | 4.1 s |
| Cache of 64, 9pfs not cached (the default) | 187 µs | 4.1 s |
| Cache of 64, `LIB9PFS_DENTRY_CACHE=y` | 51 µs | 4.1 s |

- On every image the other checks (ramfs's 15) passed.
- After the change, ramfs's depth 5 request still took 999 ns with the cache and 3,998 ns without (KVM). The devfs check passed too.

**Conclusions.**
- **With QEMU's local backend, the host's changes showed after 4.1 s with the cache, as without it.** This backend resolves fids by path. A stat or open through a stale dentry's fid therefore reaches the file at that path at that time. A server that binds fids to the file itself could return the stale file. That kind of server was not tried.
- On 9pfs a cache hit took a stat from 182 µs to 49 µs. Without the cache each stat makes three round trips (walk, getattr, clunk); a hit needs only getattr.
- So whether 9pfs uses the cache is now a setting. By default 9pfs is not cached and asks the host every time, as before. With a server that resolves fids by path, `LIB9PFS_DENTRY_CACHE=y` makes a stat 3.6× faster.

## 15. Dentries on rename, and two bugs found on the way (2026-11-07)

**Goal.** §13's cache emptied the whole list on every rename, so renaming an unrelated directory freed every unused dentry. This section checks that dropping only the dentries below the renamed directory still never returns a dentry with a stale path.

**Means.**
- The emptying before a rename became `dentry_cache_purge_below`. It frees only the unused dentries from which the renamed dentry can be reached through their parents.
- `../rpi-vfs-port/vfsbench.c` gained 7 checks (22 in all). It also gained a measurement that renames another directory twice before each depth 5 stat. The checks are:
  - rename a directory while a file two levels below it is held open;
  - the old path then gives ENOENT, and the new path finds the file;
  - the old path still gives ENOENT after the file is closed;
  - unlink and rmdir work at the new path.
- On KVM we compared no cache, emptying the whole list, dropping only what lies below, and dropping nothing, twice each. The two designs compared against were made by changing one line of the fixed build's `sys_rename` (`../rpi-vfs-port/evidence/vfs-rename-variants-20261107-1428.txt`). The fixed build then ran twice each on native, KVM and bare metal (`../rpi-vfs-port/evidence/vfs3way-dcache-20261107-1418.txt`, `vfs3way-20261107-1420.txt`).

**Two bugs found on the way.** Both are in upstream vfscore and have nothing to do with the cache.

1. **A file held open can still be found by its old path after a directory above it is renamed.** `dentry_children_remove` takes only the direct children off the hash table, so dentries in use two or more levels down stay there under their old paths. On vfscore without the cache, the check "the old path then gives ENOENT" failed (it passes on native). It now takes every dentry below off the table.
2. **A renamed directory's dentry gets its last name instead of its full path.** `sys_rename` passes the last name (for example `y`) to `dentry_move`. A lookup of `/ck/y` then misses that dentry, and a second dentry is made for the same vnode. Without the cache the renamed dentry is freed at once, so this hardly shows. With the cache it stays, the vnode has two references, and rmdir of the renamed directory returned EBUSY. The earlier design hid this, because the next rename emptied the list. `sys_rename` now passes the new parent's path joined with the name.

Both fixes are in patch 29.

**Results.** With the fixes, all 22 checks passed on native, KVM and bare metal, with and without the cache. A build without the dropping below the renamed directory stopped at `dentry_children_remove`'s assert, because a child dentry was on the list.

Depth 5 stat after renaming another directory twice (nanoseconds per round):

| | KVM | Bare metal |
|---|---|---|
| No cache | 7,451–7,464 | 7,454–7,480 |
| Cache, empty the whole list (earlier design) | 6,678–6,702 | |
| Cache, drop only what lies below | 3,605–3,632 | 3,598–3,616 |
| Cache, drop nothing (the checks stop at the assert) | 3,568–3,575 | |
| Native tmpfs | 4,556–4,748 | |

The devfs check and the 9pfs check (§14) also passed with the fixes.

**Conclusions.**
- **A rename now drops only what lies below the renamed directory.** With unrelated renames in between, the depth 5 stat still hits the cache and is faster than native. The rows "drop only what lies below" and "native tmpfs" show it. The earlier design's 6,678–6,702 ns is close to no cache (7,451–7,464 ns): every rename emptied the cache. Dropping what lies below costs 30–60 ns, the difference from dropping nothing.
- The bug that lets a stale path be found after a rename is in upstream vfscore even without the cache.

## 16. The file calls nginx makes per request (2026-11-07)

**Goal.** In §13 the cache took 4.8 µs off bare-metal nginx's time per request on 8 connections. That is more than vfsbench's difference for depth 5 open, fstat, read and close (about 3.0 µs), and §13 did not check why. This section checks which file calls nginx makes per request, and whether they explain the time saved.

**Means.**
- Native nginx (same sources, same `root/conf/nginx.conf`) ran under strace on the Pi while curl sent 3 keep-alive requests.
- For Unikraft, a KVM image had one temporary line in vfscore's path lookup (`namei_resolve`) that prints the path of the first 80 lookups; the client then sent requests. The line is not committed.
- The record is `evidence/paths-per-request-20261107.txt`.
- The sequence found (stat, open, fstat, pread, close) was added to `../rpi-vfs-port/vfsbench.c` (`vfs_deep_nginx_ns`) and measured twice each on native, KVM and bare metal (`../rpi-vfs-port/evidence/vfs3way-dcache-20261107-1435.txt`, `vfs3way-20261107-1437.txt`).

**Results.**
- Per request, native nginx called `newfstatat`, `openat`, `fstat`, `pread64`, `writev` and `close`, in that order. It looks the path up twice: stat and open.
- Unikraft's nginx also looked up `/usr/local/nginx/html/index.html` twice per request.
- vfsbench's "request" (open, fstat, read, close) left this stat out.

The same sequence, per round (nanoseconds, range of 2 runs):

| | Native tmpfs | KVM | Bare metal |
|---|---|---|---|
| No cache | 2,490–2,514 | 7,292–7,293 | 7,256–7,262 |
| Cache | 2,503–2,508 | 1,483–1,484 | 1,466–1,467 |

**Conclusions.**
- **nginx looks the path up twice per request, with stat and open.** §13's estimate of 3.0 µs left the stat out.
- With this sequence the cache makes bare metal's file calls 5.8 µs shorter. nginx on 8 connections saved 4.7–4.8 µs per request (§13's three runs), about 83% of that. Not all of the time saved in processing shows up as throughput. Why the rest does not was not checked.
- With the cache, bare metal's sequence takes 1.47 µs, 1.0 µs faster than native tmpfs (2.50 µs).
