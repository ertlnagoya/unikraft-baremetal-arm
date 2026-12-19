[日本語](README.ja.md)

# rpi-redis-port — Redis on Raspberry Pi 5 bare metal

Runs redis-server (Redis 7.4.5, [`../app-ports`](../app-ports/README.md), `redis-port`) on Unikraft on the Pi 5 without a hypervisor, with the RP1 Ethernet driver of [`../rpi-net-port`](../rpi-net-port/README.md). The layout is the same as [`../rpi-nginx-port`](../rpi-nginx-port/README.md).

- Last updated: 2026-11-03
- Status: runs on bare metal and on QEMU (Mac, HVF). Compared with native Linux (the same sources, `build-native.sh`, `run-native.sh`) and KVM (`run-kvm.sh`) on 2026-11-04: [`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.md) §1.4 and §2.2. All three were measured with the packet work on one core, core at 910 MHz and 180 s after boot (`../ARM_NATIVE_BENCHMARK.md` §5.5). GET gives 6,173 native, 4,633 KVM and 10,640 bare metal req/s on 1 connection, and 42,260, 30,698 and 84,627 req/s on 8 connections

## 1. Files

| File | What it is |
|---|---|
| `libredis/` | `Config.uk` of redis-port with the virtio and binary buddy selects removed; `Makefile.uk` includes redis-port's source list as is |
| `Config.uk`, `Makefile.uk` | the bare-metal driver options (copies of the entries in `../rpi-nginx-port`) and the runner |
| `runner.c` | the runner thread of `../rpi-nginx-port` (watchdog, result table, reboot after 120 s). `__wrap_main` replaces the firmware's bootargs with the server options redis-port uses on KVM: persistence off, so there is no `fork()` |
| `defconfigs/rpi` | Pi 5 bare metal (RP1 Ethernet with interrupts, DHCP, TLSF without clearing at boot) |
| `defconfigs/qemu-virt`, `qemu-virt-buddy` | QEMU/KVM (virtio-net-pci) with TLSF, and the same with binary buddy |
| `build.sh` | `bash build.sh <defconfig>` → `build-artifacts/redis_<defconfig>.img` (Docker, `uk-build:trixie`) |
| `run-baremetal.sh` | tryboot, wait for `PING`, run `redis-client.sh` on the wired client (default `pi5b`), read the result table |
| `build-native.sh`, `run-native.sh` | native side: the same sources and Redis flags (from redis-port's Makefile.uk) built with glibc, statically linked, libc malloc; run on one core with the same server options (`RESOURCE=1` also records memory and CPU time) |
| `run-kvm.sh` | KVM side (macvtap + vhost-net, copied from rpi-nginx-port) |
| `defconfigs/rpi-stats`, `qemu-virt-stats` | TLSF's own memory statistics (`APPRPIREDIS_TLSFSTATS`) |
| `redis-client.sh` | redis-cli checks, redis-benchmark with 1 and 8 connections and with 16-deep pipelining, `INFO memory` |

The client uses redis-tools 8.0.2 from Debian 13, unpacked without installing into `~/redis-bin` on `pi5b` (`apt-get download redis-tools libjemalloc2 liblzf1`, then `dpkg-deb -x`).

## 2. Results (2026-11-03)

**QEMU on the Mac (HVF, slirp, `-m 128M`).** `PING`, `SET`/`GET`, `INCR` and `INFO` answer correctly. redis-benchmark with up to 6 connections works; with 8 connections every connection is reset by the server before the first reply. The same happens with the binary buddy build (`qemu-virt-buddy`), and not on the Pi's real network (below), so it is in the slirp path, not in the allocator; the cause is not known.

**Pi 5 bare metal** (`evidence/baremetal-20261103-0603.txt`, one run, client `pi5b`, round trip about 0.11 ms):

| Test | Requests per second | p50 | p99 |
|---|---|---|---|
| 1 connection, PING_INLINE / SET / GET | 10,593–10,695 | 0.095 ms | 0.095 ms |
| 8 connections, PING_INLINE / SET / GET | 84,246–86,881 | 0.079 ms | 0.103 ms |
| 8 connections, 16-deep pipelining, SET / GET | 609,756 / 684,931 | 0.199 / 0.167 ms | 0.271 / 0.239 ms |

Redis answered `PING` about 38 s after the reboot order. The driver counted no dropped frames (`gem_rx_dropped=0`). `INFO memory` gives `used_memory` 1.0 MB, peak 1.2 MB.

## 3. Not done

- The 8-connection reset on slirp
