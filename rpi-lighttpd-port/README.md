[日本語](README.ja.md)

# rpi-lighttpd-port — lighttpd 1.4.76 on Raspberry Pi 5 bare metal

Runs lighttpd 1.4.76 (HTTP server) on Unikraft on the Pi 5 without a hypervisor. The sources are those of [`../app-ports`](../app-ports/README.md) (`lighttpd-port`), unchanged; Ethernet is the RP1 driver of [`../rpi-net-port`](../rpi-net-port/README.md). The layout is that of [`../rpi-redis-port`](../rpi-redis-port/README.md), from which it was generated.

- Last updated: 2026-11-04
- Status: runs on bare metal and on QEMU (Mac, HVF). Compared with native Linux and KVM on the same Pi 5 (`../ARM_NATIVE_BENCHMARK.md` §1.5, §2.3)

## 1. Files

| File | What it is |
|---|---|
| `liblighttpd/` | `Config.uk` of lighttpd-port with the virtio, binary buddy and `-initrd` selects removed; `Makefile.uk` includes lighttpd-port's source list as is |
| `Config.uk`, `Makefile.uk`, `runner.c` | as in `../rpi-redis-port` (driver options, watchdog, result table, reboot after 120 s). `__wrap_main` replaces the firmware's bootargs with `lighttpd -D -f /etc/lighttpd.conf` |
| `defconfigs/rpi`, `qemu-virt` | Pi 5 bare metal (RP1 Ethernet, DHCP, TLSF without clearing at boot) and QEMU/KVM; lighttpd-port's `initrd/` (configuration and pages) is embedded in the image |
| `build.sh` | `bash build.sh <defconfig>` → `build-artifacts/lighttpd_<defconfig>.img`. Needs the application's sources (`bash ../app-ports/fetch-sources.sh lighttpd`) |
| `run-baremetal.sh`, `lighttpd-client.sh` | tryboot, wait for an answer, check from the wired client (default `pi5b`). The client curl fetches index.html and hello.txt; wrk measures 1 and 8 connections (keep-alive) and a new connection per request, 8 s each |
| `build-native.sh`, `run-native.sh`, `run-kvm.sh` | the native build for the comparison (`../rpi-baremetal-port/tools/build-native-port.sh`, `native/lighttpd`) and runs natively and on KVM on the Pi (same client); lighttpd points stdout at /dev/null during start-up, so `runner.c` takes a copy of stdout before main and writes the statistics lines there |
| `defconfigs/rpi-stats`, `qemu-virt-stats` | statistics builds printing TLSF's use and peak. With `WAIT_EXIT=1 bash run-kvm.sh` the guest runs to its end and the last lines remain |

On QEMU, give the arguments with `-append` as they are (a `--` in between is passed on as an argument too).

## 2. Results

- On the Mac's QEMU, index.html and hello.txt come back
- Pi 5 bare metal (`evidence/baremetal-20261104-0647.txt`, client pi5b): answered about 22 s after the reboot order. index.html (200, 218 bytes) and hello.txt come back correctly. 9,793 req/s on 1 connection, 91,715 on 8, 4,774 with a new connection per request, no errors
- Three-way comparison (2026-11-04; rates are the mean of 3 runs, TLSF peaks from one run; `../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`, `apps3way-apps4-stats-20261104-0937.txt`; all three measured with the packet work on one core, core at 910 MHz and 180 s after boot, `../ARM_NATIVE_BENCHMARK.md` §5.5): 5,763 (native), 4,557 (KVM) and 9,805 (bare metal) req/s on 1 connection; 48,765, 30,872 and 92,044 on 8; 3,378, 2,356 and 4,976 with a new connection per request. App memory (TLSF peak) is 0.35 MiB on KVM and 0.29 MiB on bare metal; native peak resident memory is 1.33 MiB.

## 3. Not done

- Nothing (overall remaining work in `../ARM_NATIVE_BENCHMARK.md` §7)
