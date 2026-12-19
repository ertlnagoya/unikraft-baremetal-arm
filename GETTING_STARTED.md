# Getting started

This page is for someone who has just cloned the repository and wants to build the images and run them, first on QEMU and then on a Raspberry Pi 5. The QEMU part of this public version was checked by following it in a fresh clone, with no other repository present. The Raspberry Pi part describes the setup the measurements used; it was checked on our Pi, not on a freshly installed one.

The other documents explain what each port does and what we measured. Read them after this one: [README.md](README.md) for the overall status, and the README in each `*-port` directory.

## What you need

We build on an Apple Silicon Mac (an M3 with macOS 27.0.1). The builds run inside an arm64 Debian container, so a Linux arm64 machine with Docker should also work, but we have not tried it. On an x86 machine Docker would have to emulate arm64; we have not tried that either.

- Docker (Docker Desktop on the Mac). The build scripts create the build image `uk-build:trixie` the first time.
- QEMU 11 (`qemu-system-aarch64`; `brew install qemu`) and `dtc` (`brew install dtc`), for the QEMU tests.
- git, curl, python3. On the Mac, the Xcode command line tools also give you `swiftc`, which only the macOS Virtualization.framework launcher needs.
- About 10 GB of free disk space for the sources, the build image and the builds of all ports.

## 1. Prepare the source trees

This repository does not contain Unikraft itself. `tools/setup-base.sh` clones Unikraft v0.21.0 (`f6f00b2`), lib-musl (`5fed64e`), lib-lwip (`ec55ae1`, RELEASE-0.21.0) and lib-tlsf (`8f00ced`) at the commits the measurements used into `base/`, and applies the 18 common patches of `upstream-patches/unikraft/` (see [upstream-patches/README.md](upstream-patches/README.md)).

```bash
git clone <this repository> unikraft-baremetal-arm
cd unikraft-baremetal-arm
bash tools/setup-base.sh
```

It prints `[apply] … OK` for each of the 18 patches. Then prepare the tree the ports build with. `setup-workdir.sh` copies `base/` into `rpi-baremetal-port/workdir/`, applies our patches 01–29 to Unikraft and our patches to lib-musl and lib-lwip. It also downloads the sources of musl, lwIP and TLSF once (`tools/fetch-lib-sources.sh`, with the sha256 checked and a second source for musl and TLSF) and keeps them in `downloads/`; the builds of all ports use those copies.

```bash
cd rpi-baremetal-port
bash setup-workdir.sh
```

It prints one line per patch. `[skip] 10-… (already in the base)` is not expected here (the base does not have patch 10); if it stops with `[FAIL]`, `base/` is not what the patches expect: delete `base/` and `workdir/` and start again.

## 2. Build and test on QEMU

The test application `rpihello` checks the boot path (exception level, memory map, timer interrupts, SMP, reboot through PSCI). Build the eight images the tests use and run the tests:

```bash
cd rpi-baremetal-port
for c in qemu-virt qemu-virt-gicv3 qemu-virt-reboot qemu-virt-smp qemu-virt-par4 qemu-virt-vcon rpi-noreboot rpi; do bash build.sh $c; done
bash test-qemu.sh
```

The first build also builds the Docker image, which takes a few minutes; later builds take about a minute each. Images go to `build-artifacts/<app>_<defconfig>.img`. `test-qemu.sh` runs 13 tests under QEMU's emulation (no hardware acceleration) and prints one line per test; all 13 should say `PASS`. The QEMU logs go to `evidence/qemu-*.log`. Three of the tests use the Raspberry Pi 4 device tree, which is not in this repository; without it they print `SKIP` (see [rpi-baremetal-port/dtb/README.md](rpi-baremetal-port/dtb/README.md)).

## 3. The other ports

Each port has its own `build.sh <defconfig>`, and the defconfig names follow the same pattern: `qemu-virt` for QEMU, `rpi` for the Raspberry Pi 5 on bare metal, `fc` for Firecracker, `vz` for Virtualization.framework. Run `setup-workdir.sh` (section 1) before building any of them.

SQLite (speedtest1). The SQLite sources are not in the repository; `fetch-sources.sh` downloads the pinned versions and checks their sha256.

```bash
cd rpi-sqlite-port
bash fetch-sources.sh
bash build.sh qemu-virt
qemu-system-aarch64 -accel hvf -cpu host -M virt -m 1G -nographic -no-reboot \
  -kernel build-artifacts/sqlite_qemu-virt.img -append "speedtest1 -- --memdb --size 5 --testset main"
```

It prints the time of each test and a `TOTAL` line (about 0.1 s for size 5), then shuts down and QEMU exits.

The network test server (lwIP, HTTP on port 8080):

```bash
cd rpi-net-port
bash build.sh qemu-virt
qemu-system-aarch64 -accel hvf -cpu host -M virt -smp 1 -m 512M -nographic \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18080-:8080 -device virtio-net-pci,netdev=n0,disable-legacy=on \
  -kernel build-artifacts/net_qemu-virt.img
```

From another terminal, `curl http://127.0.0.1:18080/` answers with a short page starting with `unikraft`. Stop QEMU with Ctrl-A X.

nginx. The application ports in `app-ports/` keep only what they add to each application (see [app-ports/README.md](app-ports/README.md)), so download the rest once:

```bash
cd rpi-nginx-port
bash ../app-ports/fetch-sources.sh nginx
bash build.sh qemu-virt
qemu-system-aarch64 -accel hvf -cpu host -M virt -m 512M -nographic -no-reboot \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18081-:8080 -device virtio-net-pci,netdev=n0 \
  -kernel build-artifacts/nginx_qemu-virt.img -append nginx
```

`curl http://127.0.0.1:18081/` should return the test page.

Most `qemu-virt` and `rpi` defconfigs use the TLSF allocator. `tools/setup-base.sh` clones lib-tlsf (`8f00ced`) with the patches of `rpi-sqlite-port/patches-tlsf/`, and `setup-workdir.sh` copies it and adds the TLSF 2.4.6 core.

The macOS Virtualization.framework launcher is built with `bash build.sh` in `mac-vz-port`; how to use it is in [mac-vz-port/README.md](mac-vz-port/README.md).

## 4. Running on a Raspberry Pi 5

On real hardware the image replaces Linux for one boot. The firmware's tryboot feature boots a different `tryboot.txt` exactly once, so the next reboot (or a power cycle) brings back the normal Linux. The images we use for measurements reboot by themselves when they are done and leave their results in a fixed area at the top of RAM, which the Linux that comes back reads. No serial cable is needed for that.

What the Pi needs:

- A Raspberry Pi 5 with 8 GB and Raspberry Pi OS (64-bit), on wired Ethernet. Ours runs the image with the desktop (2026-10-06, Debian 13); Lite should work as well, but we have not tried it. We disabled Wi-Fi and Bluetooth in `config.txt` (`dtoverlay=disable-wifi`, `dtoverlay=disable-bt`) so that the board has only one address. The bootloader is the release of 2026-09-25.
- ssh login from your machine with a key, under a host name in `~/.ssh/config`, and passwordless sudo for that user. The scripts copy a helper (`pi-tryboot.sh`) to the Pi and run it with sudo.
- `mem=8176M` added to `/boot/firmware/cmdline.txt`. This keeps Linux away from the result area (from `0x1fff00000`), so the results survive the reboot.
- python3 on the Pi (it is there by default); the result readers run as `sudo python3 -` over ssh.

Set the variables below for your machines; the defaults are placeholders.

A first run with the test application:

```bash
cd rpi-baremetal-port
bash build.sh rpi
PI=mypi PI_ADDRS=192.0.2.50 bash pi-checkpoints.sh full
```

`pi-checkpoints.sh` copies the image, prepares `tryboot.txt`, reboots the Pi into it, and waits for Linux to come back. It decides whether the run came back by comparing the Pi's boot time (`btime` in `/proc/stat`) with the time it asked for the reboot, and writes one line per run to `evidence/pi-checkpoints.log`. Coming back on its own within a minute or two means the image reached `main`, got timer interrupts and rebooted through PSCI. Any image can be given instead of `full`, for example `../rpi-sqlite-port/build-artifacts/sqlite_rpi-size400.img`.

Reading the results that an image left in RAM:

```bash
ssh mypi sudo python3 - < pi-result.py
```

The test application `rpihello` (defconfig `rpi`) does not leave results. The results stay in RAM until they are read, so after a run of `rpihello` this command prints whatever an earlier image left there, possibly someone else's run. `pi-result.py` clears the results after printing them (`--keep` keeps them). The run scripts of the network and nginx ports read the results themselves at the end.

The network and nginx ports have their own run scripts that boot the Pi, wait for HTTP and run a client:

```bash
cd rpi-nginx-port
bash build.sh rpi
PI=mypi IP=192.0.2.50 CLIENT_HOST=myclient bash run-baremetal.sh
```

They add `pciex4_reset=0` to `tryboot.txt`, so that the firmware leaves the PCIe link to RP1 (the chip that holds the Ethernet controller) up. The client is a second machine on wired 1 GbE with `wrk`, `curl` and `nc`; without `CLIENT_HOST` some scripts fall back to the Mac. The bare-metal network images run for 120 s (the nginx demo image for 300 s) and then reboot.

Seeing the output. Unikraft prints to the Pi 5's debug UART (the 3-pin connector next to the HDMI ports, 115200 8N1). Images built with `CONFIG_APPRPINET_UART0` (`rpi-net-port` defconfig `rpi-uart0`, `rpi-nginx-port` defconfig `rpi-demo`) also print to UART0 on GPIO 14/15 (pins 8 and 10 of the 40-pin header). Linux uses the same UART0 as its console if `config.txt` has `enable_uart=1` and `dtparam=uart0_console`.

If a run hangs, someone has to power-cycle the Pi; the tryboot setting is cleared by the power loss and Linux comes back. The network and nginx images enable the hardware watchdog (15 s), so a hang there usually resets the Pi by itself.

## Environment variables of the scripts

| Variable | Used by | Meaning | Default |
|---|---|---|---|
| `PI` | `pi-checkpoints.sh`, `run-*.sh`, measurement scripts | ssh host name of the Pi | `pi5` |
| `PI_ADDRS` | `pi-checkpoints.sh` | address(es) used to see when the Pi is back | `192.0.2.10` |
| `IP` | `run-baremetal.sh`, `run-native.sh`, `demo-baremetal.sh` | address the bare-metal image gets (by DHCP, the same as the Pi's Linux) | `192.0.2.10` |
| `CLIENT_HOST` | `run-*.sh` | ssh host name of the client machine | `client` |
| `WAIT` | `pi-checkpoints.sh` | seconds to wait for the Pi to come back | 300 |
| `TRYBOOT_EXTRA` | `pi-checkpoints.sh` | extra lines for `tryboot.txt`, separated by spaces | none |
| `MODE`, `REPEAT` | nginx `run-*.sh` | `MODE=close` repeats only the reconnect test, `REPEAT` times | none, 9 |
| `RESOURCE` | nginx `run-native.sh`, `run-kvm.sh` | also print memory and CPU time | none |
| `MEM` | nginx `run-kvm.sh` | guest RAM | 512M |
| `SERIAL` | nginx `run-kvm.sh` | `uart0` puts the KVM guest's serial on the Pi's UART0 | none |
| `BASE`, `WORKDIR` | `setup-workdir.sh` | where the Unikraft tree is copied from and to | `../base/unikraft`, `./workdir` |
| `INV` | `rpi-sqlite-port/fetch-sources.sh` | a directory to copy the SQLite sources from instead of downloading them | none |

## When something goes wrong

- `setup-workdir.sh` says `was applied with different contents`: a patch in `patches-musl/` or `patches-lwip/` changed after it was applied to your `workdir`. Delete `workdir/libs/musl` or `workdir/libs/lwip` and run it again.
- The nginx build stops with `lacks patches/0015`: the build directory was made before the lwIP patch for TIME_WAIT was added. Delete `build/<defconfig>/liblwip` and build again.
- After the Pi reboots, the Mac may take up to 20 s longer than the Pi to notice that it is answering again. macOS treats a host that stopped answering ARP as down for 20 s (`net.link.ether.inet.host_down_time`). Keep this in mind when timing a boot from the Mac.
- The Pi does not come back within a few minutes: power-cycle it and wait until its clock is synchronized (NTP) before trusting `btime`. `pi-checkpoints.sh` removes `tryboot.txt` itself if the Pi comes back while it is still waiting. If it has already given up, copy the helper again and clean up by hand: `scp pi-tryboot.sh mypi: && ssh mypi sudo bash pi-tryboot.sh clean`.
