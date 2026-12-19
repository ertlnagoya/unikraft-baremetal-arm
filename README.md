# unikraft-baremetal-arm — Unikraft on the Raspberry Pi 5 without a hypervisor

This repository runs the Unikraft unikernel (v0.21) directly on a Raspberry Pi 5, with no hypervisor,
and compares it with Linux and with Unikraft under KVM on the same board. It also has ports to
Firecracker, macOS Virtualization.framework and a Cortex-M4 (QEMU mps2-an386). The Raspberry Pi 5 is the only
board on which the bare-metal images have run.

- A bare-metal platform for the Pi: EL2 to EL1 entry, the memory map of the BCM2712 with RAM above
  4 GiB, four-core SMP, PSCI reboot, and unattended runs that leave their results in RAM for Linux to read
  after the next boot (`rpi-baremetal-port/`).
- A driver for the Pi 5 Ethernet controller (the Cadence GEM inside the RP1 chip), plus random number
  generator, watchdog and UART drivers (`rpi-net-port/`).
- Seven applications built for the Pi, KVM and Firecracker: SQLite (speedtest1), nginx, Redis, memcached,
  lighttpd, HAProxy and dnsmasq (`rpi-*-port/`), and a file system test (`rpi-vfs-port/`).
- Patches to Unikraft, lib-musl and lib-lwip (`rpi-baremetal-port/patches-*/`).

This is a research project of its own, not part of the Unikraft project.

## Results in brief

On the same Raspberry Pi 5, the seven network servers on bare-metal Unikraft served 1.14–1.43× the requests
per second of the same programs on native Linux, against 0.37–0.75× under KVM. Two tests are outside these ranges: with
16-request pipelines Redis gained only 1.02× (0.51× under KVM), and HAProxy on eight connections, limited by its
backend, was level on all three (0.99× and 0.98×). SQLite's speedtest1 took
0.981× the native time on bare metal. The paper in preparation describes the design, the
implementation and the measurements, including the corrections the comparison needed to be fair.

## Layout

| Path | Contents |
|---|---|
| `tools/setup-base.sh` | clones Unikraft, lib-musl and lib-lwip at pinned commits into `base/` and applies `upstream-patches/` |
| `upstream-patches/` | 18 common Unikraft patches the measured base tree had ([README](upstream-patches/README.md)) |
| `app-ports/` | what the ports add to each application: source lists, configuration headers, glue and patches ([README](app-ports/README.md)); the application sources are downloaded by `app-ports/fetch-sources.sh` |
| `rpi-baremetal-port/` | the Pi 5 platform, its Unikraft patches and the QEMU test suite |
| `rpi-net-port/` | the RP1 Ethernet driver and a small HTTP server |
| `rpi-sqlite-port/`, `rpi-nginx-port/`, `rpi-redis-port/`, `rpi-memcached-port/`, `rpi-lighttpd-port/`, `rpi-haproxy-port/`, `rpi-dnsmasq-port/` | the applications |
| `rpi-vfs-port/`, `rpi-sd-port/` | file system and SD card experiments |
| `mac-vz-port/` | a launcher for macOS Virtualization.framework |
| `mcu-m4-port/` | the Cortex-M4 prototype |
| `tools/pse51-check/` | checks which POSIX PSE51 functions an image provides |

## Getting started

[GETTING_STARTED.md](GETTING_STARTED.md) builds the images and runs the QEMU tests from a fresh clone, then
explains how to run them on a Raspberry Pi 5. Builds run in an arm64 Debian container (Docker).

## The measurement record, and the raw logs that are not here

[ARM_NATIVE_BENCHMARK.md](ARM_NATIVE_BENCHMARK.md) ([Japanese](ARM_NATIVE_BENCHMARK.ja.md)) is the authors' record
of the measurements: conditions, results, analysis, corrections and the commands to repeat them. Comments and
READMEs cite it by section number. It and the READMEs also name files under `evidence/`. These are the raw logs;
they are not in this repository, and the names are kept only so that a number can be traced to its log.

## Defects reported upstream

[UPSTREAM_REPORTS.md](UPSTREAM_REPORTS.md) lists the defects found during this work, with links to the reports.

## License

Our own files are under the BSD-3-Clause license ([LICENSE](LICENSE)). Patches keep the license of the
project they modify, and the application sources are downloaded under their own licenses; see
[THIRD_PARTY.md](THIRD_PARTY.md).
