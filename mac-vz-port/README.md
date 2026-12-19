[日本語版](README.ja.md)

# mac-vz-port — Unikraft on macOS Virtualization.framework (M1)

- Created: 2026-10-23 (updated 2026-10-24)
- Scope: M1, running under a lightweight VMM. Boots a Unikraft Lxboot image from macOS's built-in Virtualization.framework (VZ below), without going through QEMU
- Status: **Boots on an M3 Mac, and Unikraft's output appears on VZ's virtio console (patches 17–20). The speedtest1 (size 400) `TOTAL` was compared with native and QEMU/HVF using the same method (§3)**

## 1. What we did

- **Launcher `vzboot`.** We wrote a small Swift program that boots a kernel in Linux arm64 Image format with VZ's `VZLinuxBootLoader`.
  - Arguments: `<kernel> [--initrd] [--cmdline] [--mem MiB] [--cpus] [--timeout sec] [--net [--mac m]]`
  - `--net` (added on the evening of 2026-10-24): connects virtio-net (modern) to macOS NAT. Using it from Unikraft needs patch 22 ([`../rpi-net-port/`](../rpi-net-port/README.md))
  - Connects the virtio console to standard input/output
  - When the guest powers off, it prints `[vzboot] guest stopped` and exits. On timeout it exits with exit code 3
- **VMM type `KVM_VMM_VZ`** (patch 16). On the VZ machine, RAM starts at 0x70000000, unlike QEMU virt (0x40000000) and the Pi (0). So we adapted the RAM base and the initial page table (`plat/kvm/arm/vz_bpt64.S`) to VZ. 0x70000000–4 GiB is mapped as Normal, and below that as Device. Guest RAM is up to 2.25 GiB, and PCI (`HAVE_PCI`) can also be selected
- **VZ address map.** We booted a Debian Linux kernel with `vzboot` and read it from dmesg and `/sys/firmware/fdt` (extracted with busybox `base64`).
  - GICv3: 0x10000000
  - PCI ECAM: 0x40000000
  - PCI I/O window: 0x6fff0000 (64 KiB)
  - 32-bit PCI MMIO: 0x50000000–0x6ffdffff (up to just below the I/O window)
  - INTx: SPI 0x20 + slot via interrupt-map (no MSI)
  - The DTB is placed above the load address (0x70400000)

### 1.1 Console (patches 18–20)

VZ's only serial device is the virtio console, and it is a modern-only (virtio 1.0) PCI device (`1af4:1043`). There is neither a PL011 nor an ns16550. Unikraft 0.21's virtio-pci handles only legacy devices, so as is it could not print a single character on VZ. So we added the following three patches.

- **Patch 18: assign BARs in arm64 PCI.** The original arm64 PCI driver's assignment was incomplete, as follows (reported upstream).
  - It placed legacy I/O BAR 0 at "slot × 0x20" regardless of size. As a result, virtio-serial (64 bytes) in an odd slot is misaligned and does not work
  - It did not assign memory BARs
  - It read the device tree `ranges` with its own `#address-cells` instead of the parent's

  So we now size every BAR and place it from the I/O window and the 32-bit memory window, with the bus address aligned to its size. I/O is assigned from 0x1000, as in Linux (QEMU does not decode an I/O BAR at address 0). If any BAR of a type could not be placed, decoding of that type is not enabled. VZ has no devices with I/O BARs, so only memory BARs are used on VZ
- **Patch 19: modern virtio-pci.** Reads the virtio PCI capabilities (common / notify / ISR / device), and does feature negotiation and queue setup with the virtio 1.x procedure. Added for arm64 only. Interrupts are INTx, confirmed by reading the ISR. We also added `LIBVIRTIO_CONSOLE` to `VIRTIO_DEVICE` in Kconfig (without it, a configuration with only the virtio console does not link). Upstream has a similar PR #1884 for x86_64, which leaves out arm64 because arm64 lacks the BAR mechanism
- **Patch 20: the virtio console does not drop output when the TX ring is full.** It waits up to 100 ms for the host to drain it. This fixed part of the boot messages being lost

On QEMU, using an image without a PL011 (with the virtio console as the only output, as on VZ), we made both legacy (slot 1) and modern into tests (11–13 in `rpi-baremetal-port/test-qemu.sh`). We also confirmed that they fail when the patches are removed (§4). The hello output on VZ is in `evidence/vz-hello-console-20261024.log` (MIDR 0x610f0000, CNTFRQ 24 MHz, three 1-second waits, `P1: OK`).

### 1.2 Problems exposed by VZ

1. **Crash with an empty command line (patch 17, reported upstream).** If `--cmdline` is not given, VZ passes an empty `bootargs` (length 1). Unikraft reads this as "there is a command line", argc becomes 0, and it crashes on an ASSERT. We fixed it to use a default name when there are no arguments at all.
   - At first we mistook it for a PCI bug. We found it when we noticed that, with the same hello, the result changes only with the presence or absence of `--cmdline`
   - That the result seemed to change with the presence or absence of `--mem` was also only apparent, caused by the different argument order
2. **No halt after returning from main or after `exit()` (reported upstream).** Without `LIBUKBOOT_MAINTHREAD`, main runs on the boot thread (pid 1 itself). The first shutdown function, `pprocess_system_shutdown()`, sends SIGTERM to itself and waits for its own exit, so it hangs forever.
   - The same thing happened on QEMU. Earlier we thought "QEMU does not exit even after power-off" and had bench-m1.sh watch for the `Shutting down` line, but this was the real cause
   - We enabled `MAINTHREAD` in the SQLite defconfigs (`vz`, `qemu-virt`, `qemu-virt-memsys5`, `fc`, `fc-memsys5`). QEMU, VZ and Firecracker now all exit by themselves
3. **`posix-tty` crashes when there is no console at all (reported upstream).** Before patches 18–20, VZ had no console, and with `STDOUT_SERIAL` it crashed before main. Now there is a virtio console, so this does not happen. The bug itself remains, though

**How we debugged without a console.** Isolation of 1 and 3 was done with no output.

- We encoded the PC and state at the crash, one byte at a time, into the wait time before power-off (1 s + value × 0.1 s). We measured that from outside `vzboot` and read it out over several boots
- Care is needed when the PC read out points at the `udf` of an ASSERT. The compiler merges the `udf`s within the same function into one, so line numbers cannot be trusted. In 1, this once led us to suspect the wrong place
- All temporary changes have been reverted

## 2. Usage

```bash
bash build.sh                                         # build vzboot and ad-hoc sign it (with entitlement)
cd ../rpi-baremetal-port && bash build.sh vz-vcon     # hello (with virtio console). vz has no console
cd ../rpi-sqlite-port && bash build.sh vz             # speedtest1 (with virtio console)
cd .. && mac-vz-port/bin/vzboot rpi-baremetal-port/build-artifacts/rpihello_vz-vcon.img --cmdline "rpihello -- vz" --timeout 15
```

`bench-m1.sh` measures speedtest1 (size 400) 5 times each on native macOS, QEMU/HVF and VZ (`SKIP_NATIVE=1` skips native). All three read speedtest1's `TOTAL`, and the two virtual machines also report host-wall from start to exit. The native build `rpi-sqlite-port/native/speedtest1-macos` was built with Apple clang, with the same `-O2 -fno-omit-frame-pointer` and `-D` set as the guest (the command is in the note in §3).

## 3. Results (from 2026-10-23 23:53, Apple M3, macOS 27.0.1)

speedtest1 `--memdb --size 400 --testset main`, 5 runs each in the same time window. The guest has 1 vCPU, 2 GiB RAM, the binary buddy allocator, and `MAINTHREAD`. The record is `evidence/bench-m1-20261023-2353-all.txt`.

| Environment | `TOTAL` | host-wall (start to exit) | Ratio to native |
|---|---|---|---|
| Native macOS | 12.538–12.785 s | — | 1 |
| Unikraft + QEMU/HVF | 15.871–16.147 s | 16.07–16.35 s | about 1.27× |
| Unikraft + VZ | 16.305–16.499 s | 16.51–16.70 s | about 1.30× |

- **VZ is about 2% slower than QEMU/HVF.** VZ was slower in all 5 runs, and the ranges do not overlap. Both are 1 vCPU on the same Hypervisor.framework, and instructions run directly on the real CPU. We have not investigated the cause of the difference (timer handling, memory mapping, etc.)
- **The fixed cost of boot and exit is about 0.2 s for both** (host-wall − `TOTAL`)
- **The ratio to native (about 1.3×) is smaller than on Pi 5 KVM (1.42×).** However, the native build uses Apple clang and the guest uses gcc 14 with `-mcpu=cortex-a72`, so the compilers differ. This cannot be read with the same precision as the Pi 5 comparison (same gcc 14, same `-mcpu`)
- **Values from 2026-10-23 (for reference).**
  - When there was no console, the time measured from outside minus the fixed cost was 16.48–17.43 s (`evidence/bench-m1-20261023-2250-vm.txt`, the version that signals with a wait time, `CONFIG_APPRPISQLITE_TIME_SIGNAL`)
  - `bench-m1-20261023-2224-vm-vzinvalid.txt` is the run that crashed before main because of item 3 in §1.2; its VZ rows are invalid
  - The Mac is an everyday machine, and values can shift by 1–2 s between sets. Compare within the same set

Note: the native build was done in `rpi-sqlite-port` as follows.

```bash
clang -O2 -fno-omit-frame-pointer -D_GNU_SOURCE -DHAVE_USLEEP=1 -DSQLITE_OS_UNIX=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_TEMP_STORE=3 -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED -DSQLITE_OMIT_AUTOINIT -DSQLITE_DEFAULT_MMAP_SIZE=0 -DSQLITE_DEFAULT_LOCKING_MODE=1 -DSQLITE_DISABLE_LFS -DSQLITE_OMIT_PROGRESS_CALLBACK -DSQLITE_DQS=0 -DSQLITE_THREADSAFE=0 -Isrc -o native/speedtest1-macos src/speedtest1.c src/sqlite3.c
```

## 4. Verified and remaining

Verified:
- All 13 QEMU tests pass (11–13 of them cover the virtio console and the empty command line)
- Negative controls: removing patch 17 makes test 13 fail. Removing 18–20 makes 11 and 12 fail (when the Kconfig fix is kept)
- Re-applying patches 01–20 to the source tree gives a tree identical to the working tree

Remaining:
- **x86_64.** `pci_device_config_read()`, which patch 18 added to the x86_64 PCI driver, was built on 2026-10-24 with an x86_64 cross compiler (gcc 14.2). An image with PCI and the virtio console enabled booted to main on QEMU (x86_64, TCG) with a virtio-serial-pci device inserted. That function itself is not called on x86_64 (the modern path is arm64 only)
- **The first part of the output is sometimes lost on the legacy virtio console.** In test 11 (legacy, slot 1), the first part of the output is sometimes lost (pass/fail is decided by `P1: OK`, so it passes). On 2026-10-24, in 10 consecutive runs, it was lost once without load (the first run) and 5 times with load filling the Mac's 8 cores. It also happened with the patch 20 wait limit raised from 100 ms to 1 s (tried by hand, no record kept), so the limit is not the cause. It has never been lost on modern (QEMU, VZ). The cause is unknown
- **The cause of VZ being about 2% slower than QEMU/HVF**
- **M4.** Not tried, as we only have an M3. We have also not checked whether VZ's address map is the same
- **RAM up to 2.25 GiB.** For larger guests, RAM goes above 4 GiB and out of the initial page table. The 64-bit PCI window is not mapped either
- **Paging (`HAVE_PAGING`) not tried.** The direct map in `vz_bpt64.S` starts at 0x80000000 and does not include the RAM at 0x70000000–0x80000000

## 5. Layout

```
mac-vz-port/
├── README.md           this document
├── vzboot.swift        launcher (VZLinuxBootLoader)
├── vzboot.entitlements com.apple.security.virtualization
├── build.sh            builds with swiftc and ad-hoc signs (bin/vzboot, not in the repository)
├── bench-m1.sh         speedtest1 on native, QEMU/HVF and VZ
└── evidence/           measurements and VZ console records
```
