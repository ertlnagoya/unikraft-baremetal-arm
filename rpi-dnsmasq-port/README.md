[日本語](README.ja.md)

# rpi-dnsmasq-port — dnsmasq 2.91 on Raspberry Pi 5 bare metal

Runs dnsmasq 2.91 (DNS forwarder and server) on Unikraft on the Pi 5 without a hypervisor. The sources are those of [`../app-ports`](../app-ports/README.md) (`dnsmasq-port`), unchanged; Ethernet is the RP1 driver of [`../rpi-net-port`](../rpi-net-port/README.md). The layout is that of [`../rpi-redis-port`](../rpi-redis-port/README.md), from which it was generated.

- Last updated: 2026-11-04
- Status: runs on bare metal and on QEMU (Mac, HVF). Compared with native Linux and KVM on the same Pi 5 (`../ARM_NATIVE_BENCHMARK.md` §1.5, §2.3)

## 1. Files

| File | What it is |
|---|---|
| `libdnsmasq/` | `Config.uk` of dnsmasq-port with the virtio, binary buddy and `-initrd` selects removed; `Makefile.uk` includes dnsmasq-port's source list as is |
| `Config.uk`, `Makefile.uk`, `runner.c` | as in `../rpi-redis-port` (driver options, watchdog, result table, reboot after 120 s). `__wrap_main` replaces the firmware's bootargs with `dnsmasq --no-daemon --log-facility=- --no-resolv --no-hosts --bind-interfaces --listen-address=0.0.0.0 --address=/test.unikraft/192.0.2.1 --local=/nx.test/` |
| `defconfigs/rpi`, `qemu-virt` | Pi 5 bare metal (RP1 Ethernet, DHCP, TLSF without clearing at boot) and QEMU/KVM; no files are needed |
| `build.sh` | `bash build.sh <defconfig>` → `build-artifacts/dnsmasq_<defconfig>.img`. Needs the application's sources (`bash ../app-ports/fetch-sources.sh dnsmasq`) |
| `run-baremetal.sh`, `dnsmasq-client.sh` | tryboot, wait for an answer, check from the wired client (default `pi5b`). The client python3 (`../rpi-baremetal-port/tools/dnsq.py`, as the client has no dig) looks up test.unikraft and nx.test, then test.unikraft 2,000 times one at a time |
| `build-native.sh`, `run-native.sh`, `run-kvm.sh` | the native build for the comparison (`../rpi-baremetal-port/tools/build-native-port.sh`, `native/dnsmasq`) and runs natively and on KVM on the Pi (same client); the native build uses upstream `netlink.c` instead of `shim/netlink_shim.c` (which reads lwIP's interface list), and `native-shim.c` gives `uk_netif_indextoname()` with `if_indextoname()` |
| `defconfigs/rpi-stats`, `qemu-virt-stats` | statistics builds printing TLSF's use and peak. With `WAIT_EXIT=1 bash run-kvm.sh` the guest runs to its end and the last lines remain |

On QEMU, give the arguments with `-append` as they are (a `--` in between is passed on as an argument too).

## 2. Results

- On the Mac's QEMU, test.unikraft and nx.test answer correctly
- Pi 5 bare metal (`evidence/baremetal-20261104-0655.txt`, client pi5b): answered about 32 s after the reboot order. test.unikraft gives 192.0.2.1 and nx.test NXDOMAIN (rcode 3). 10,443 queries per second, one at a time
- Three-way comparison (2026-11-04; rates are the mean of 3 runs, TLSF peaks from one run; `../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`, `apps3way-apps4-stats-20261104-0937.txt`; all three measured with the packet work on one core, core at 910 MHz and 180 s after boot, `../ARM_NATIVE_BENCHMARK.md` §5.5): One query at a time: 5,992 (native), 4,734 (KVM) and 10,495 (bare metal) queries per second. App memory (TLSF peak) is 0.26 MiB on both KVM and bare metal; native peak resident memory is 1.17 MiB.

## 3. Not done

- Nothing (overall remaining work in `../ARM_NATIVE_BENCHMARK.md` §7)
