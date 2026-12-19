[日本語版](README.ja.md)

# rpi-baremetal-port — booting Unikraft bare metal on Raspberry Pi 4/5 (P1)

- Created: 2026-10-23
- Context: P1, hello world on Pi 5 bare metal
- Status: **Booted bare metal on a real Pi 5 and got through main, 3 timer interrupts and the PSCI reboot** (2026-10-23, §5.0.3). **4-core SMP (bringing up the cores and distributing work to 4 cores) and RAM above 4 GiB also worked on the real board** (§5.0.4, §5.0.5). QEMU passes all 13 cases. We have not yet seen the UART character output itself. The same tree also boots on Firecracker on the Pi 5 (P3) and on macOS Virtualization.framework (M1, diffs 16–20; output goes to the virtio console) (§5.0.6)

## 1. Summary

We added a VMM type `KVM_VMM_RPI` to `plat/kvm` of Unikraft 0.21. It boots a Raspberry Pi directly, with no virtualization layer. Besides the two requested items (dropping from EL2 to EL1, and an initial page table for the Pi), we found and fixed **5 upstream bugs**. Four were found in QEMU and one (09) on the real board. 04 is not specific to the Pi: any arm64 build that combines Lxboot and PIE always hits it. 09 is fatal on real hardware (it is why the Pi 5 hung). §2.5 describes the corrections.

| # | Diff | Content | Kind |
|---|---|---|---|
| 01 | `01-arm64-el2-entry.diff` | If entered at EL2, drop to EL1 (`el2_to_el1` macro). Print the entry EL in the boot log | Requested |
| 02 | `02-kvm-vmm-rpi.diff` | `KVM_VMM_RPI`, and `rpi_bpt64.S`, an initial page table shared by Pi 4/5 | Requested |
| 03 | `03-mklinux-page-aligned-header.diff` | Pad the Linux arm64 header to 4 KiB | **Upstream bug** |
| 04 | `04-ukreloc-strict-align.diff` | Build the relocation code with `-mstrict-align` | **Upstream bug** |
| 05 | `05-fdt-memory-cells-and-reserved.diff` | Read the cell counts of the memory node correctly. Remove `/memreserve/` and no-map reservations from free memory | **Upstream bug** + real-hardware support |
| 06 | `06-psci-optional.diff` | Do not stop booting on a DT without PSCI (Pi 4) | Real-hardware support |
| 07 | `07-pl011-skip-disabled.diff` | Do not touch PL011s with `status = "disabled"` | **Upstream bug** (occurs with the Pi 4 DT) |
| 08 | `08-debug-reset-checkpoints.diff` | `KVM_DEBUG_RESET_AT=N`: PSCI reboot immediately at boot stage N (to find where it stops without a UART) | For diagnosis |
| 09 | `09-arm64-zero-bss.diff` | Zero the BSS at the entry point. RAM on real hardware is not zero | **Upstream bug** (fatal on real hardware, §5.0.2) |
| 10 | `10-posix-process-shutdown-include-order.diff` | `shutdown.c` looks at `CONFIG_` before `uk/config.h` and fails to build. Needed for rpi-sqlite-port | Upstream bug (already reported, fixed) |
| 11 | `11-fdt-all-memory-banks-skip-page0.diff` | Make all banks of the memory nodes (multiple nodes, multiple `reg` entries) free memory. Do not put the page at address 0 in free memory (an allocation would return 0 and could not be told apart from a failure) | Upstream bug + real-hardware support |
| 12 | `12-rpi-map-3gib-ram.diff` | Map RAM up to 3 GiB in the Pi initial page table (3–4 GiB is the Pi 4 peripheral window) | Real-hardware support |
| 13 | `13-arm64-secondary-el2-entry.diff` | Also drop from EL2 to EL1 at the entry of secondary cores (`lcpu_start.S`) (TF-A's PSCI CPU_ON starts them at EL2) | Real-hardware support (SMP) |
| 14 | `14-gicv2-ipi-target-cpu-interface.diff` | Target GICv2 IPIs at the CPU interface number that each core recorded from GICD_ITARGETSR0. With `1 << (MPIDR % 8)`, every IPI on the Pi 5 (cores distinguished by Aff1) goes to core 0 | **Upstream bug** (fatal for SMP on Pi 5) |
| 15 | `15-rpi-ram-up-to-8gib.diff` | Map RAM up to 8 GiB in the Pi initial page table. Keep 3–4 GiB (the Pi 4 peripheral window; RAM on the Pi 5) as Device and remove it from free memory | Real-hardware support |
| 16 | `16-kvm-vmm-vz.diff` | `KVM_VMM_VZ`: for macOS Virtualization.framework. RAM base 0x70000000 and initial page table `vz_bpt64.S` (0x70000000–4 GiB Normal, below that Device), with PCI | M1 ([`../mac-vz-port/`](../mac-vz-port/README.md)) |
| 17 | `17-ukboot-empty-cmdline.diff` | An empty `bootargs` (length 1) gives argc 0 and fails an ASSERT, so use a default name when there are no arguments (VZ passes an empty `bootargs` when there is no command line) | **Upstream bug** (M1) |
| 18 | `18-pci-arm64-assign-bars.diff` | On arm64 PCI, size every BAR and assign it, aligned, from the I/O window and the 32-bit memory window. Read `ranges` with the parent's `#address-cells`. Add `pci_device_config_read()` | **Upstream bug** (legacy virtio in odd slots does not work) + M1 |
| 19 | `19-virtio-pci-modern.diff` | Add modern (virtio 1.0) virtio-pci on arm64. Add `LIBVIRTIO_CONSOLE` to `VIRTIO_DEVICE` in Kconfig | M1 (VZ console) + upstream bug (Kconfig) |
| 20 | `20-virtio-console-wait-full-ring.diff` | When the TX ring is full, the virtio console waits up to 100 ms instead of dropping the output | **Upstream bug** |
| 21 | `21-rpi5-map-rp1.diff` | Map the outbound windows of the Pi 5 PCIe (RP1) as Device: the window the firmware leaves with `pciex4_reset=0` (0x1c00000000, where RP1 is visible) and the Linux window (0x1f00000000) | P4 (bare-metal networking) |
| 22 | `22-virtio-net-features-ok.diff` | virtio-net does not accept features the device did not offer. Read FEATURES_OK back; if refused, drop TSO and retry | **Upstream bug** + P4 (VZ networking) |
| 23 | `23-ukboot-heap-min-addr.diff` | Without paging, leave free memory below a given address out of the heap (`LIBUKBOOT_HEAP_MIN_ADDR`, default 0 = use all). An experiment on whether the physical placement of the heap affects speed | ARM_NATIVE_BENCHMARK §4.4 |
| 24 | `24-rpi-read-impregs.diff` | On a Pi 5 (Cortex-A76) entered at EL2, read the implementation-defined control registers (CPUACTLR, CPUACTLR2, CPUACTLR3, CPUECTLR) before dropping to EL1 and keep them (`KVM_RPI_READ_IMPREGS`, default n). Read only, never written. An experiment on whether bare metal runs with the same CPU configuration as Linux | ARM_NATIVE_BENCHMARK §4.4 |
| 25 | `25-virtio-pci-msix-gicv2m.diff` | Give each virtqueue of a modern virtio-pci device its own MSI-X vector (`LIBVIRTIO_PCI_MSIX`, default n): SPIs come from the GICv2m frame of the DT (`arm,gic-v2m-frame`), and the interrupt handler does not read the ISR. Without a frame, enough SPIs or vectors, the device stays on INTx. Also adds `pci_device_config_write()` for arm64 | P4 (KVM networking, rpi-net-port §4.7) |
| 26 | `26-rpi-a76-ws-thr-l2.diff` | On a Pi 5 (Cortex-A76) entered at EL2, set CPUECTLR_EL1.WS_THR_L2 to 0b11 (`KVM_RPI_WS_THR_L2_MAX`, default n). **An image with this setting never returned on the Pi 5** (2026-10-30). Kept for the record | ARM_NATIVE_BENCHMARK §4.6 |
| 27 | `27-rpi-read-dsuregs.diff` | Keep the DSU (L3 cluster) registers (CLUSTERECTLR, PWRCTLR, PWRSTAT, PARTCR, BUSQOS, ACTLR, CFR, IDR), two per slot, in patch 24's storage instead of the CPU registers (`KVM_RPI_READ_DSUREGS`, default n). Read only, never written | ARM_NATIVE_BENCHMARK §4.7 |
| 28 | `28-ramfs-zero-extended-part.diff` | In the old ramfs (`lib/ramfs`), clear the grown part when a file is extended with ftruncate or by writing past its end (POSIX). Earlier contents showed through when a new buffer came from malloc, and when a file was grown again within its buffer after a shrink. Checked on QEMU |
| 29 | `29-vfscore-dentry-cache.diff` | In vfscore, keep a dentry whose last reference goes in the hash table, on a least-recently-used list, instead of freeing it at once (`LIBVFSCORE_DENTRY_CACHE`, the number kept; default 0, as before). Before a rename the dentries below the renamed one are dropped from the list, and before an unmount the whole list, and dentries taken out by unlink and rmdir, and mount roots, are not kept. The release of parents is a loop instead of a recursion. Only file systems that set `VFSOPS_DENTRY_CACHE` in the new `vfs_flags` of `struct vfsops` are cached: ramfs and devfs always, 9pfs with `LIB9PFS_DENTRY_CACHE` (default n). Only the `*-dcache` defconfigs of `rpi-vfs-port` and `rpi-nginx-port` set it (64). Apart from the cache, it also fixes two bugs that left dentries in use under stale paths after a rename (rpi-nginx-port README §15) | rpi-nginx-port README §13 |

Tools for checking and analysis (2026-10-24):

- `mboxclk.c` (defconfig `rpi-mboxclk`): reads, via the VideoCore mailbox, the clocks, voltages and temperature left by the firmware (read only). Run `bash pi-checkpoints.sh build-artifacts/rpihello_rpi-mboxclk.img`, read the result with `pi-result.py`, and compare with the values under Linux (`ssh pi5 sudo python3 - < tools/mboxclk-linux.py`) ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.md) §4.4)
- `rp1probe.c` (defconfig `rpi-rp1probe`): checks RP1 and Ethernet on the Pi 5. Use it with `pciex4_reset=0` added to tryboot.txt (`TRYBOOT_EXTRA="pciex4_reset=0" bash pi-checkpoints.sh build-artifacts/rpihello_rpi-rp1probe.img`). Read the result with `pi-result.py` and the RP1 register dump with `pi-dump.py` (ukdump in `include/ukresult.h`). Details in [`../rpi-net-port/README.md`](../rpi-net-port/README.md) §3
- `pi-tryboot.sh prepare <img> [line ...]` and `TRYBOOT_EXTRA` in `pi-checkpoints.sh`: add config lines to tryboot.txt
- `tools/insncount.c`, `tools/insn-profile.py`, `insn-profile.sh`: count executed instructions per function and compare with native ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.md) §4.3)
- `tools/rp1dump.py`: reads RP1 registers under Linux (to compare with the bare-metal dump)
- `tools/memfast-test.sh`: randomized test of lib-musl diff 0002 (memcmp, memmove)
- `include/remap.h` (`APPRPIHELLO_REMAP`, defconfigs `rpi-wrplace-remap{2,3,4}`): map RAM held in 1 GiB blocks again at run time with 2 MiB, 4 KiB or contiguous 4 KiB entries. `rpi-wsthr` and `qemu-virt-wsthr` look for what makes the core enter write streaming (§4.4)
- `tools/impregs/`: a kernel module that reads the Cortex-A76 implementation-defined control registers on every core under Linux (read only). Build it on the Pi with `make`, run `sudo insmod impregs.ko regs=6` and read `dmesg | grep impregs` (loading always fails once it has printed, so no rmmod is needed). Bare metal reads them with patch 24 ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.md) §4.4)
- `tools/dsuregs/`: a kernel module that reads the DSU (L3 cluster) registers under Linux, one per load (read only). Build it on the Pi with `make`, run `sudo insmod dsuregs.ko idx=N` (N = 0–11; 12–15 are the DSU PMU ID registers) and read `dmesg | grep dsuregs`. Bare metal reads them with patch 27 ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.md) §4.7)
- `tools/wsthr/`, `tools/dsupmu/`: kernel modules that write CPUECTLR's WS_THR_L2 and count with the DSU PMU under Linux. On this Pi 5 any write stops the whole Pi (the watchdog brings it back), so they are kept as the record of that. Reading with `wsthr.ko val=-1` is safe ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.md) §4.8)
- `sweep-3way.sh` (defconfigs `qemu-virt-sweep`, `rpi-sweep`, `bench-native sweep`): read latency and bandwidth by working-set size. `rpi-wrpmu`, `rpi-wrplace` and `rpi-wrplace-tick` (`bench-native wrplace`) give PMU events during writes and write bandwidth by physical placement; `rpi-par{1,4}-slices` gives parwork times per slice with cycle counts (§4.4)

Diffs to lib-musl (`patches-musl/`; setup-workdir.sh applies them and records what it applied in `workdir/libs/musl/.patches-musl-applied`; all options are off by default):

| Diff | Content |
|---|---|
| `0001-aarch64-asm-memcpy-memset.patch` | Option `LIBMUSL_AARCH64_ASM_STRING`: build memcpy and memset from musl's own aarch64 assembly versions (memset uses SIMD, so it requires FPSIMD) |
| `0002-aarch64-fast-memcmp-memmove.patch` | Option `LIBMUSL_AARCH64_FAST_MEMCMP_MEMMOVE`: C versions (`string/aarch64/`) where memcmp works 8 bytes at a time and memmove 16 bytes at a time, even when the buffers overlap |
| `0003-aarch64-aor-string.patch` | Option `LIBMUSL_AARCH64_AOR_STRING`: build memcpy, memmove (Advanced SIMD), memset and memcmp from the Arm Optimized Routines (v26.07, MIT OR Apache-2.0; the source of glibc's aarch64 versions). The AOR files sit unchanged in `string/aarch64/aor/`; small wrappers rename the entry points. Takes precedence over 0001 and 0002 (../ARM_NATIVE_BENCHMARK.md §4.5) |
| `0004-strcspn-no-memset-call.patch` | Option `LIBMUSL_STRCSPN_INIT`: musl's strcspn clears its 32-byte set with memset; clear it with an initializer instead, as strspn does (musl is built without builtins, so the memset was a function call every time; ../ARM_NATIVE_BENCHMARK.md §4.6) |
| `0005-shared-archive.patch` | No option: use the musl 1.2.3 tarball in lib-musl's own directory when there is one. `setup-workdir.sh` puts it there (`../tools/fetch-lib-sources.sh`: one download with its sha256 checked, a mirror as the second source), so builds no longer download musl into every build directory |

Diffs to lib-lwip (`patches-lwip/`; also applied by setup-workdir.sh and recorded in `workdir/libs/lwip/.patches-lwip-applied`; all keep the original default values and behavior, except 0005 and 0007, which are on by default):

| Diff | Content |
|---|---|
| `0001-tcp-window-kconfig.patch` | Options `LWIP_TCP_WND`, `LWIP_TCP_SND_BUF`, `LWIP_WND_SCALE_FACTOR`: make the TCP window and send buffer selectable (originally fixed at 262142, 1 MiB, 4). Used to confirm that RX bandwidth from a client with a long round trip is capped by the window ([`../rpi-net-port/`](../rpi-net-port/README.md) §4.3) |
| `0002-uknetdev-tx-yield.patch` | Option `LWIP_UKNETDEV_TX_YIELD` (default 0): in the TX retry in `uknetdev_output()`, yield after N consecutive not-ready results. Used to check whether this reduces RX drops under the cooperative scheduler. Drops fell by about half but did not go away, and bandwidth fell ([`../rpi-net-port/`](../rpi-net-port/README.md) §4.4 item 10) |
| `0003-uknetdev-tx-csum-offload.patch` | Option `LWIP_UKNETDEV_TX_CSUM_OFFLOAD` (default n): if the device supports partial checksums (virtio-net), lwIP does not compute the TX checksum for IPv4 TCP and UDP; it puts only the pseudo-header sum and leaves the rest to the device. The TX difference on QEMU/KVM is 1.4–2.7% (1 run each), within the variation ([`../rpi-net-port/`](../rpi-net-port/README.md) §4.4 item 12) |
| `0004-tcp-timewait-limit.patch` | Option `LWIP_TCP_TIMEWAIT_MAX` (default 0 = no limit): limit TIME_WAIT connections to this number. With the default `LWIP_HEAP`, pcbs come from malloc, so the limit does not apply; TIME_WAIT connections keep piling up for 2 minutes and a server that closes many connections slows down. Also adds a diff to the lwIP core (`patches/0015-tcp-limit-timewait.patch` in lib-lwip). It does not get applied to an existing build dir, so delete `liblwip` in that dir and rebuild ([`../rpi-nginx-port/`](../rpi-nginx-port/README.md) §4) |
| `0005-writev-psh.patch` | Option `LWIP_WRITEV_PSH` (default y from 2026-11-06; earlier records were built without it, set n to reproduce them): set PSH at the end of a multi-vector write (`sendmsg`, `writev`). lwIP keeps `TCP_WRITE_FLAG_MORE` set for the last vector, so such a write goes out without PSH and a Linux receiver holds it in GRO (with Pi OS's `gro_flush_timeout`, for 20 µs). Adds a diff to the lwIP core (`patches/0016-api-writev-psh.patch` in lib-lwip). As with 0004, it does not get applied to an existing build dir; `Makefile.uk` then stops the build with a message, and deleting `liblwip` in that dir fixes it ([`../rpi-memcached-port/`](../rpi-memcached-port/README.md), `../ARM_NATIVE_BENCHMARK.md` §1.7) |
| `0006-shared-archive.patch` | No option: the same for lwIP. The archive is fork-lwip at commit bef26c4, the head of `UNIKRAFT-2_1_x` the measurements used (same files); without it, lib-lwip downloads whatever the branch's head is then |
| `0007-tcp-isn-clock.patch` | Option `LWIP_TCP_ISN_CLOCK` (default y from 2026-12-20; earlier records were built without it, set n to reproduce them): take TCP's initial sequence numbers from a clock with a step of 4.096 µs. lwIP's own counter can give a reused local port a lower number than before (after a restart, with a fixed port, or after 18 h of uptime with many connections), and each connection to a Linux peer that still has the old one in TIME_WAIT then needs a second SYN. On QEMU/KVM and Firecracker the clock starts from the PL031, so the numbers also keep growing across a restart. Without a real-time clock (Pi bare metal, Virtualization.framework) it starts at boot. The lwIP core is not changed (`../ARM_NATIVE_BENCHMARK.md` §1.8) |

## 2. What changed

### 2.1 Dropping from EL2 to EL1 (01)

The Pi firmware enters the kernel at **EL2**, via TF-A. The Unikraft entry point (`plat/kvm/arm/entry64.S`), however, writes only `*_EL1` registers and did not expect to be entered at EL2.

We call the `el2_to_el1` macro in `plat/common/include/arm/arm64/el2.S` at the start of the entry point. It checks `CurrentEL` and, only at EL2, does the following and then uses `eret` to drop to EL1h. When entered at EL1 (in a virtual machine) it does nothing. The content is a minimal version modeled on Linux's `init_kernel_el`.

- `HCR_EL2.RW=1` (EL1 is AArch64, no VHE)
- `CNTHCTL_EL2` gives EL1 the physical counter and timer; `CNTVOFF_EL2=0`
- `CPTR_EL2` does not trap FP/SIMD
- `MDCR_EL2` does not trap the PMU or debug
- If GICv3 is present, `ICC_SRE_EL2` lets EL1 use the system register interface
- `VPIDR`/`VMPIDR`, `VTTBR_EL2=0`, `SCTLR_EL1` set to RES1 bits only

Entry at EL3 is not handled. The entry EL is kept in `x24`, written to `_libkvmplat_boot_el` after the MMU is enabled, and `setup.c` prints `Entered at EL2, dropped to EL1`.

As a side change, for `KVM_VMM_RPI` the cache invalidation range used with PIE while the MMU is off now starts at `_base_addr` instead of `_start_ram_addr`. The 1 MiB before the image is reserved for the DTB under a VMM, but on real hardware it belongs to the firmware (on the Pi 5, TF-A sits at address 0). Invalidating it without writing back would discard that code's dirty cache lines.

### 2.2 Initial page table for the Pi (02)

`plat/kvm/arm/rpi_bpt64.S` maps RAM from address 0 for 1 GiB, and maps the peripheral windows as Device nGnRE.

| Range | Content | Attributes |
|---|---|---|
| 0x0000_0000–0x3fff_ffff | RAM (first bank; the firmware places the image, DTB and initrd here) | Normal RWX, 2 MiB blocks |
| 0xc000_0000–0xffff_ffff | Pi 4 peripherals (low mode), GIC-400 @ 0xff84_0000 | Device |
| 0x4_4000_0000–0x4_7fff_ffff | Pi 4 peripherals (high mode) | Device |
| 0x10_0000_0000–0x10_7fff_ffff | Pi 5 peripherals, PL011 @ 0x10_7d00_1000, GIC-400 @ 0x10_7fff_9000 | Device |

The other model's windows are also mapped, so that one image can boot both the Pi 4 and the Pi 5. Device memory is not read speculatively, so mapping an empty window does no harm. `bpt_unmap_mrd` is set to 0–1 GiB, so `ukplat_mem_init()` removes RAM above 1 GiB from free memory.

Copying the QEMU table was not enough in one respect. The direct map (`l2_pt511` under `CONFIG_HAVE_PAGING`) for QEMU maps 0–512 GiB as **Normal**, and on real hardware this includes the peripheral windows. Normal memory can be read speculatively, which can cause accidents such as reading the UART receive register and advancing the FIFO. For the Pi we limited it to the first 1 GiB.

`KVM_VMM_RPI` selects `KVM_BOOT_PROTO_LXBOOT` and `OPTIMIZE_PIE`, because the firmware decides the load address. For the CPU, the defconfig specifies `MCPU_ARM64_CORTEX_A72`, the common subset of the Pi 4 (A72, Armv8.0) and the Pi 5 (A76, Armv8.2).

### 2.3 Upstream bugs

**(03) The `text_offset` in the Linux arm64 header is not on a 4 KiB boundary.** Unikraft puts the 64-byte header **in front of** code that is aligned to 4 KiB. As a result, `text_offset` becomes "1 MiB − 64 = 0xFFFC0". The boot protocol (`Documentation/arch/arm64/booting.rst`) only says "place the image `text_offset` bytes from a 2 MiB boundary"; it does not specify any alignment of `text_offset`. So this is not a protocol violation. However, it works only with loaders that honor `text_offset`. QEMU and U-Boot's `booti` honor it, so they work. With a loader that ignores `text_offset` and places the file on a 4 KiB boundary, the code is off by 64 bytes. Every PC-relative address computed with ADRP is wrong, and it breaks immediately. We padded the header to 4 KiB so that `text_offset` is 0xFF000. This works both with loaders that honor `text_offset` and with loaders that ignore it and place the image on a 4 KiB boundary (test 5).

**(04) Lxboot + PIE does not boot on arm64.** Relocation (`do_uk_reloc`) runs before the MMU is enabled. At that point all memory is treated as Device, and an unaligned access is an alignment fault. The relocation table is packed (a 4-byte header + 24-byte entries), so the 64-bit fields are not on 8-byte boundaries. gcc reads them with a single unaligned load instruction, which faults on the first entry (ESR 0x96000021). With the EFI stub, UEFI calls the code with the MMU already enabled, so the problem did not show. We build only `reloc.c` with `-mstrict-align`.

**(05) The cell counts of the memory node are hard-coded.** `fdt_bootinfo_mem_mrd()` read `reg` as two 64-bit values. Worse, it took the cell counts from the node itself instead of its parent. The Pi 4 DT uses 2 address cells and 1 size cell, so the RAM size came out as garbage (it worked by chance because we cut at 1 GiB). It now reads according to the parent's `#address-cells` / `#size-cells`.

**(09) The BSS is not zeroed.** Found on real hardware; details in §5.0.2.

**(07) The PL011 driver also registers disabled UARTs.** It registered every node matching `"arm,pl011"` without looking at `status`. With the Pi 4 DT, the 4 disabled ones (uart2–5, whose clocks are stopped) are also registered as con1–con4. QEMU returns 0 on reads and ignores writes, so it does not show there; we have not checked whether real hardware hangs or crashes. The Pi 5 DT also has 6 UARTs with `status = "disabled"` (inside RP1), but their compatible is only `"arm,pl011-axi"`, which does not match the driver's `"arm,pl011"`, so this bug does not occur on the Pi 5. The driver now skips anything other than `okay`.

### 2.4 Real-hardware support

**(Second half of 05) Reserved memory.** The Pi 5 firmware places TF-A (BL31) at 0–0x80000 and announces it in the DT as `reserved-memory/atf@0` (no-map). Unikraft did not look at this and made the RAM before the image free memory as is. So the allocator could overwrite TF-A (which would break PSCI and every later SMC). We now register `/memreserve/` and no-map child nodes as `UKPLAT_MEMRT_RESERVED`. Entries that overlap the DTB or the kernel are ignored with a warning (U-Boot sometimes puts the DTB itself in `/memreserve/`, and the existing merge logic does not allow that).

**(06) No PSCI.** The Pi 4 64-bit stub uses spin-table, and the DT has no `psci` node. Unikraft treated the PSCI init failure as an early-init failure and called `UK_CRASH` before the console came up (so the cause was invisible). When the node is missing (`-ENOENT`), we now only warn.

### 2.5 Corrections (2026-10-23)

While writing the upstream reports, we checked the upstream source and documentation and revised 3 claims in this document.

- **(03) is not a violation of the boot protocol.** `booting.rst` does not specify the alignment of `text_offset`. The problem is one of robustness: it breaks with loaders that ignore `text_offset`
- **(07) does not occur on the Pi 5.** The RP1 UARTs have only `"arm,pl011-axi"` as compatible and do not match the driver. It occurs with the Pi 4 DT (the disabled uart2–5 get registered), and what happens on real hardware is not verified
- **Zeroing the BSS is not a job the boot protocol assigns.** `booting.rst` does not mention the BSS. Linux zeroes it itself

Also, investigating for the upstream reports turned up one new problem. On a machine whose RAM starts at physical address 0, the first allocation can be at address 0. `ukplat_memregion_alloc()` returns 0, and the caller reads that as a failure. It does not show only because the reserved-memory handling in 05 makes address 0 a reserved region. If you take only the cell-count fix from 05 and drop the reservation handling, boot stops with "Boot stack alloc failed" with both the Pi 4 and the Pi 5 DT. Diff 05 does not fix this.

### 2.6 SMP, RAM above 1 GiB, address 0 (diffs 11–14, evening of 2026-10-23)

- **(11) All banks of the memory nodes.** The Pi 5 (8 GB) firmware announces RAM as 3 banks: 0–0x3fc00000, 0x40000000–4 GiB, and 4–8 GiB. Reading only the first bank gives a little under 1 GiB, so we made every `reg` of every node free memory. As before, `ukplat_mem_init()` drops the part outside the initial page table
- **(11) Address 0.** On a machine whose RAM starts at address 0, the first allocation lands at address 0, `ukplat_memregion_alloc()` returns 0, and the caller reads it as a failure. The page at address 0 is no longer put in free memory
- **(12) Map up to 3 GiB.** 1–3 GiB is mapped as Normal and `bpt_unmap_mrd` is set to 3 GiB. 3–4 GiB is the Pi 4 peripheral window, so it stays Device
- **(15) Map up to 8 GiB.** In addition, 4–8 GiB is mapped as Normal and `bpt_unmap_mrd` is set to 8 GiB. On the Pi 5, 3–4 GiB is also RAM, but it is Device in the page table, so for the Pi configuration (`KVM_VMM_RPI`) the FDT code removes this range from free memory (`FDT_MEM_HOLE_*`). The direct map also leaves out 3–4 GiB. On boards with less than 8 GiB of RAM (the 1–4 GB Pi 4/5 models), this maps empty ranges as Normal. We have not checked whether speculative reads cause problems there (pi5 has 8 GB)
- **(13) Dropping EL on secondary cores.** TF-A's PSCI `CPU_ON` starts secondary cores at EL2. We put the same `el2_to_el1` as on the boot core at the start of `lcpu_start`. QEMU starts them at EL1, so this path runs only on real hardware
- **(14) GICv2 IPI target.** `uk_lcpu_run()` passes the MPIDR of the target core, and the GICv2 driver converted it into a CPU interface number with `1 << (cpuid % 8)`. On QEMU virt the MPIDRs are 0–3, so this matches by chance. Pi 5 cores are 0x000, 0x100, 0x200, 0x300 (distinguished by Aff1), so every IPI goes to core 0 and secondary cores never receive work. As Linux's `gic_get_cpumask()` does, each core now records its own number from the banked `GICD_ITARGETSR0` when it initializes its CPU interface, and that number is used as the target (reported upstream)

**Splitting work across cores.** The Unikraft 0.21 scheduler does not support multiple cores (`lib/uksched/sched.c` has a TODO "once SMP is supported", and we found no work on it in upstream issues or PRs). So we built a test that hands work directly to each core with `uk_lcpu_run()` (`CONFIG_APPRPIHELLO_PARWORK`, `parwork.h`). It runs 4 units of a fixed amount of computation (10^10 iterations of xorshift64*; 29.6 seconds on one native core) either sequentially on 1 core (`rpi-par1`) or one unit per core on 4 cores at the same time (`rpi-par4`), and returns if all results match the expected values. The handed-over work runs in interrupt context on cores 2–4, so handing over long work is a convenience for the test; we do not recommend it as a way to write applications.

**Test of RAM above 4 GiB.** `CONFIG_APPRPIHELLO_MEMTEST` takes 256 MiB chunks with `uk_palloc`, up to 6 GiB, writes an address-derived value over all of it and reads it back. It returns if the total is 4 GiB or more, some chunk is above 4 GiB, no chunk is in 3–4 GiB, and the readback matches. For diagnosis we also built a version (`rpi-memtest-report`) that waits (number of chunks above 4 GiB) × 20 seconds before returning. Even without a UART, the number can be read from the time it takes to come back.

For checking, we added an SMP test to `rpihello` (`CONFIG_APPRPIHELLO_SMP`, defconfigs `rpi-smp` and `qemu-virt-smp`). It starts cores 2–4 with `uk_lcpu_start()`, waits with `uk_lcpu_wait()`, and runs a function on each with `uk_lcpu_run()` that writes its MPIDR. If all of them reply it prints `SMP: OK`; otherwise it halts without rebooting (so even without a UART, "does not come back" means failure).

## 3. Usage

```bash
bash setup-workdir.sh                 # copy ../base (made by ../tools/setup-base.sh) and apply patches-unikraft/
bash build.sh rpi                     # for real hardware (reboots via PSCI when done)
for c in qemu-virt qemu-virt-gicv3 qemu-virt-reboot qemu-virt-smp qemu-virt-par4 qemu-virt-vcon rpi-noreboot; do bash build.sh $c; done
bash test-qemu.sh                     # the 13 QEMU tests
```

Builds run in arm64 Debian (trixie, gcc 14) under Docker. On Apple Silicon this is native, about 10 seconds per configuration. The outputs are `build-artifacts/rpihello_<config>.img` (Linux arm64 Image format) and `.dbg`.

| defconfig | VMM | Purpose |
|---|---|---|
| `rpi` | RPI | Real hardware. PSCI reboot after three 1-second waits |
| `rpi-noreboot` | RPI | QEMU raspi4b |
| `qemu-virt` | QEMU | QEMU virt (EL1 / EL2 entry) |
| `qemu-virt-gicv3` | QEMU | QEMU virt + GICv3 (the GICv3 path of the EL drop) |
| `qemu-virt-reboot` | QEMU | Checks the return path of the real-hardware image (PSCI SYSTEM_RESET) |
| `fc` | FIRECRACKER | Firecracker on the Pi 5 (P3). ns16550; needs `console=ttyS0` |
| `vz` | VZ | macOS Virtualization.framework (M1). No console |
| `vz-vcon` | VZ | Same, with output to the virtio console (diffs 18–20) |
| `qemu-virt-vcon` | QEMU | No PL011; the virtio console is the only output (tests 11–13, same shape as VZ) |

The application (`main.c`) uses nolibc and prints CurrentEL, MIDR, MPIDR, CNTFRQ, argv and the list of memory regions to the serial port. It then waits 1 second three times with `uk_sched_thread_sleep()`. Each wait wakes from WFI in the idle thread on a timer interrupt, so it hangs here unless generic timer and GIC-400 interrupts get through. Finally it prints `P1: OK`.

## 4. Results on QEMU (2026-10-23)

QEMU 11.0.0 (TCG), Apple M3 / macOS 27.0.1. Evidence is in `evidence/qemu-*.log`. Test 9 (SMP) was added on the evening of 2026-10-23, and tests 11–13 (virtio console, empty command line) on 2026-10-24.

| Test | Machine | DT | Entry | Result |
|---|---|---|---|---|
| 1 virt-el1 | virt, GICv2 | QEMU-generated | EL1 | Pass |
| 2 virt-el2 | virt, `virtualization=on`, GICv2 | QEMU-generated | **EL2 → EL1** | Pass |
| 3 raspi4b | raspi4b | Real `bcm2711-rpi-4-b.dtb` | **EL2 → EL1** | Pass |
| 4 raspi4b-pi5dt | raspi4b | **DT from a real Pi 5** (only device addresses relocated) | **EL2 → EL1** | Pass |
| 5 raspi4b-off0 | raspi4b | Real Pi 4 DT, `text_offset` rewritten to 0 | **EL2 → EL1** | Pass |
| 6 virt-el2-gicv3 | virt, `virtualization=on`, GICv3 | QEMU-generated | **EL2 → EL1** | Pass |
| 7 virt-el2-reboot | virt, `virtualization=on` | QEMU-generated | EL2 → EL1 | Pass (PSCI reboot at 7 seconds; QEMU exits by itself) |
| 10 virt-el2-par4 | virt (`virtualization=on`, GICv2, `-smp 4`) | QEMU-generated | **EL2 → EL1** | Pass (work split across 4 cores, all results as expected; `PARWORK: OK`) |
| 9 virt-el2-smp | virt (`virtualization=on`, GICv2, `-smp 4`) | QEMU-generated | **EL2 → EL1** | Pass (3 cores started and replied; `SMP: OK`) |
| 8 raspi4b-dirtyram | raspi4b | Real Pi 4 DT, the addresses covering the BSS filled with 0xa5 before boot | **EL2 → EL1** | Pass (without 09 it hangs with 0 bytes of output) |
| 11 virt-vcon-legacy | virt, GICv3, legacy virtio-serial-pci in slot 1 (`addr=1`) | QEMU-generated | EL2 → EL1 | Pass (no PL011, output only on the virtio console. Without diffs 18–20 it hangs with 0 bytes of output, with the Kconfig fix kept) |
| 12 virt-vcon-modern | virt, GICv3, modern virtio-serial-pci (`disable-legacy=on`) | QEMU-generated | EL2 → EL1 | Pass (same shape as VZ. Without diffs 18–20, 0 bytes of output, with the Kconfig fix kept) |
| 13 virt-vcon-emptycmdl | Same as 12, `-append " "` | QEMU-generated | EL2 → EL1 | Pass (argv[0] is the default name `w`, which comes from the build directory /w. Without diff 17, 0 bytes of output) |

The DT in test 4 is the one the firmware on a real Pi 5 passed (`/sys/firmware/fdt`). We removed the unit identifiers from it and relocated only the `ranges` of `soc` and the `reg` of uart10 and GIC-400 to raspi4b device addresses ([`dtb/rpi5-on-raspi4b.dts`](dtb/rpi5-on-raspi4b.dts)). memory (2/2 cells, 3 banks), reserved-memory, `/memreserve/`, chosen (the 23-word Linux bootargs the firmware prepends, initrd), aliases and psci are as on the real board. The memory region list is below: TF-A at 0–0x80000 and the bootloader's nvram are reserved, and the allocator uses memory right after them.

```
000000000000-000000080000 reserved    ← reserved-memory/atf@0 (no-map)
000000080000-000000090000 stack
000000090000-000000100000 free
000000100000-000000191000 kernel      ← split into 3 lines (text, rodata, data) in the log
000000191000-000008000000 free
000008000000-00000802d000 dtb
00000802d000-00002da20000 free
00002da20000-00002f000000 initrd      ← chosen/linux,initrd-*
00002f000000-00003c000000 free
00003fd22000-00003fd23000 reserved    ← reserved-memory/nvram@0
```

Running test 4 with the unmodified DT gives an external abort at 0x10_7d00_1038 (the Pi 5 uart10). That is because QEMU has no such device; conversely, it shows that resolving the `serial10` alias, translating `ranges`, and mapping the Pi 5 peripheral window all work correctly.

In test 5, QEMU placed the image with `text_offset` 0 at 0x200000, and the entry was 0x201804. Before the 03 fix, this placement would shift the code by 64 bytes and break it.

## 5. Procedure for trying it on real hardware (Pi 5)

### 5.0 First result (2026-10-23, pi5b) — did not come back

| Time | Event |
|---|---|
| 06:20:31 | `pi-tryboot.sh prepare` (image sha256 `967513ac…`) |
| around 06:20 | `reboot '0 tryboot'`. ssh dropped 17 seconds later |
| +827 s | Did not come back (no response to ping or ARP). A normal reboot takes under 1 minute |
| 06:35 | Power-cycled by hand. Booted with the original configuration (tryboot=0; sha256 of `config.txt` and `cmdline.txt` identical to before). `clean` done |

Neither the debug UART nor HDMI was connected, so we do not know where it stopped. The only certain thing is that it stopped somewhere in "reach main, finish three 1-second waits, reboot via PSCI". There are 4 candidates.

1. The firmware did not boot the image (load address, `os_check`, header interpretation)
2. It stopped right after starting, or around UART initialization
3. Timer interrupts did not arrive (interrupt group configuration of the GIC by TF-A; not reproducible on QEMU)
4. PSCI `SYSTEM_RESET` did not work

The reliable next step is to capture the UART log. Without a UART, try images that reboot immediately at each stage, in order, and find the last stage that comes back (if it comes back, no power cycle is needed).

### 5.0.1 Second attempt: diagnosis by rebooting at each stage (2026-10-23)

We tryboot-ed `KVM_DEBUG_RESET_AT=N` images (diff 08) in order (`pi-checkpoints.sh`, log in `evidence/pi-checkpoints.log`). At stage N the image immediately calls PSCI `SYSTEM_RESET` with a raw SMC. On QEMU virt (EL2 entry) we confirmed that all 7 stages reboot at the intended point (`evidence/qemu-virt-el2-cp*.log`).

| Stage | Location | Result |
|---|---|---|
| cp1 | First instruction of the image (EL2) | Came back in 113 seconds |
| cp2 | Right after dropping to EL1 | Came back, but took 402 seconds |
| cp3 | After relocation and MMU enable | Did not come back (over 9 minutes). Power-cycled |

From cp1 we know that **the firmware loads the image and jumps to the entry point, and PSCI `SYSTEM_RESET` from EL2 works**. The first failure was not because "the firmware did not boot it".

The 402 seconds for cp2 could not be investigated from the Pi's boot history. journald on Raspberry Pi OS uses `Storage=volatile` (`/usr/lib/systemd/journald.conf.d/40-rpi-volatile-storage.conf`), rsyslog is not running, and nothing from the previous boot is kept. What we know is only about the measurement side. The monitoring loop at the time did not start a new ssh after 300 seconds, so the last ssh, which returned at 402 seconds, took over 100 seconds by itself. `ConnectTimeout=4` applies only to the TCP connect; if the peer does not respond after connecting, ssh keeps waiting. So the 402 seconds very likely include ssh waiting. However, we could not rule out that the SMC from EL1 did not work and the board rebooted later for some other reason.

**Re-measurement (08:17–08:28).** Times were taken from the Pi's own boot time (btime in `/proc/stat`). On a reboot without power-off, the Pi's RTC and NTP time are kept, and the Mac and Pi clocks agreed to the second.

| Stage | Reboot command → new kernel boot | Until ssh gets through |
|---|---|---|
| cp1 | **27 seconds** | 148 seconds |
| cp2 | **27 seconds** | 458 seconds |
| (cp1 at 08:00, wrongly recorded as "did not come back" due to a monitoring bug) | 37 seconds | — |

**PSCI `SYSTEM_RESET` via SMC from EL1 also works, as fast as from EL2.** The 402 and 458 seconds have nothing to do with Unikraft; they are the delay until ssh from the Mac to the Pi gets through. The Pi has eth0 (.62) and wlan0 (.65) on the same /22. On the boot after cp2, eth0 got .62 14 seconds after kernel start, but ssh to .62 did not get through until 458 seconds. To .65, TCP connects but ssh stalls after the banner. We think it stalls the same way while the ARP entry for .62 points at the wlan0 MAC (ARP flux, with two NICs on the same subnet). The ping that the first monitoring relied on kept getting replies throughout the reboot and was not reliable either.

**Redo of cp3 (08:47–09:08, waited 20 minutes).** Did not come back. This time neither .62 nor .65 responded after 20 minutes, and the ARP entry for .62 was incomplete. Unlike cp2, where only ssh was slow, it really is stuck. **The stopping point is now pinned between cp2 (right after dropping to EL1) and cp3 (after relocation and MMU enable).** This section does: cache invalidation of the whole image, boot stack setup, `do_uk_reloc`, setting `VBAR_EL1`, and `start_mmu`.

We checked the points in this section that could differ between QEMU/KVM and real hardware, with these results.

- The MMU settings (MAIR, TCR, SCTLR) are the same values that worked under KVM on this A76 earlier. TCR sets `EPD1`, so it never walks `TTBR1_EL1`, whose reset value is undefined
- The end marker of the relocation table (`r_sz = 0`) is inside the image file. The BSS variable that `do_uk_reloc` uses (`rt_baddr`) is also written before it is read. The KVM arm64 platform does not zero the BSS (only Xen does), but this section does not rely on the BSS being zero

The next diagnosis step is to split this section further, or to capture logs over UART.

At the time of the re-measurement above, we considered **the results of cp3 and of the first (full) run doubtful**. Both were judged by ssh and ping only, and we power-cycled after 9–14 minutes, so they may actually have rebooted. They need to be rechecked with btime. Monitoring was changed to use btime and ssh calls cut off at 10 seconds each.

### 5.0.2 Cause: the BSS was not zeroed (2026-10-23)

We split the range between cp2 and cp3 further (09:27–09:43).

| Stage | Location | Result |
|---|---|---|
| cp21 | After cache invalidation of the image | **Came back in 28 seconds** |
| cp22 | After `do_uk_reloc` (MMU still off) | **Did not come back** (15 minutes, ARP for .62 incomplete) |

It stopped somewhere between boot stack setup and the end of `do_uk_reloc`. The disassembly shows the call chain `do_uk_reloc_kmrds` → `ukplat_memregion_get` → `ukplat_bootinfo_get()`. The last function caches its result in `bi_bootinfo` and searches for the real bootinfo only when that is empty (0). **`bi_bootinfo` is in the BSS** (`0x33f048 b bi_bootinfo`).

Unikraft's KVM arm64 platform does not zero the BSS (only Xen does). A virtual machine's RAM starts as zero, so this never showed before. On real hardware the BSS keeps its previous contents. So `bi_bootinfo` is a random non-zero pointer and is returned as is. `do_uk_reloc_kmrds` walks a garbage "memory region list", writes relocations to garbage addresses, and hangs. `VBAR_EL1` is not set yet either, so if an exception occurs, where it goes is undefined.

**Reproduced on QEMU.** If we fill the addresses covering the BSS (from 0x13e000 on raspi4b) with 0xa5 using QEMU's generic loader before booting, the unfixed image hangs without printing anything, and the fixed image gets to `P1: OK` (test 8 `raspi4b-dirtyram`).

**Fix (09).** At the entry point, right after cache invalidation and before using the boot stack, zero `[__bss_start, _end)` with 16-byte aligned stores. Both ends are page boundaries, so this is safe even with the MMU off (Device memory). The boot protocol (`booting.rst`) does not mention the BSS; it only requires that `image_size` bytes be left free. Linux zeroes its BSS itself. When running in a virtual machine, zeroing is harmless (we have not measured the time cost).

### 5.0.3 Results on real hardware after the fix (2026-10-23 09:51–09:59) — every stage came back

With an image containing 09, we tryboot-ed the remaining stages and the full version in order (`pi-checkpoints.sh 22 23 3 4 5 6 7 full`). Times are from the Pi's btime.

| Stage | Location | Command → new kernel boot |
|---|---|---|
| cp22 | After `do_uk_reloc` | 27 seconds |
| cp23 | After `VBAR_EL1` | 23 seconds |
| cp3 | After MMU enable | 25 seconds |
| cp4 | After early init (DTB parsing, console registration) | 27 seconds |
| cp5 | After GIC-400 and boot CPU initialization | 24 seconds |
| cp6 | Start of `main()` | 118 seconds (outlier; we think Linux shutdown or boot was slow) |
| cp7 | After the first 1-second wait (a timer interrupt arrived via the GIC) | 21 seconds |
| **full** | Full version: three 1-second waits + a 3-second wait, then reboot by Unikraft's PSCI driver | **26 seconds** |

**The P1 goal (boot Unikraft bare metal on the Pi 5) is achieved, as far as we can observe.** For the full version to come back by itself, all of the following are needed.

- Dropping from EL2 to EL1
- PIE relocation and enabling the MMU
- DTB parsing (memory, reserved regions, PSCI)
- Registering the console (PL011)
- GIC-400 initialization
- Starting the scheduler and reaching `main()`
- Three timed waits driven by generic timer interrupts
- `SYSTEM_RESET` via PSCI (smc) found in the DT

If it crashes along the way, Unikraft goes to `uk_pm_syscrash` → PSCI `SYSTEM_OFF`, so it does not come back by itself.

The only thing not verified is whether characters are actually output correctly on the UART (the baud rate setting is left to the firmware).

Both the first run (full version, 06:20) not coming back and cp3 not coming back are explained by the same BSS problem.

### 5.0.4 SMP and RAM above 1 GiB (evening of 2026-10-23, pi5)

| Time | Image | Result |
|---|---|---|
| 17:45 | `rpihello_rpi-smp` (before diff 14) | **Did not come back** (power-cycled). The cause was the GICv2 IPI target fixed in diff 14 |
| 18:02 | `rpihello_rpi-smp` (after diff 14, sha256 `65e475c8…`) | **Came back in 32 seconds**. All 4 cores started and replied (the image does not come back on failure) |
| 18:03 | `sqlite_rpi-size1000` (speedtest1, up to 924 MB) | **Came back in 132 seconds**. Completed while using more than fits in the first bank |
| 18:37 | `sqlite_rpi-size400-heap` (MEMSYS5, a 1 GiB − 64 KiB region) | Came back in 53 seconds |

Times are from the Pi's btime. The speedtest1 results are in [`../rpi-sqlite-port/README.md`](../rpi-sqlite-port/README.md) §3.4.

**Monitoring caveat.** On pi5 as well, twice it took 6–10 minutes after the Pi came back before ssh from the Mac got through. On the Pi side, eth0 had .65 12 seconds after boot and sshd was listening, so we think the delay is on the path between the Mac and the Pi (the router). `pi-checkpoints.sh` judges by btime, starts querying 45 seconds after the command, and should be given a long `WAIT` (e.g. 1800). A DHCP reservation on the router is not done yet either.

### 5.0.5 Distributing work to 4 cores, and RAM above 4 GiB (night of 2026-10-23, pi5, after the DHCP reservation)

| Time | Image | Result (command to new kernel boot) |
|---|---|---|
| 20:05 | `rpihello_rpi-memtest` (success condition: exactly 24 chunks) | **Did not come back** (power-cycled) |
| 20:27 | `rpihello_rpi` (page table from diff 15) | Came back in 37 seconds. Booting itself works |
| 20:28 | `rpihello_rpi-par4` (one unit per core on 4 cores) | **Came back in 58 seconds** |
| 20:29 | `rpihello_rpi-par1` (4 units on 1 core) | **Came back in 180 seconds** |
| 20:33 | `rpihello_rpi-memtest-nowrite` (allocation only, condition 24 chunks) | **Did not come back** (power-cycled) |
| 20:47 | `rpihello_rpi-memtest-report` (waits chunks above 4 GiB × 20 seconds) | **Came back in 328 seconds** → 14–15 chunks (about 3.5–3.75 GiB) |
| 20:54 | `rpihello_rpi-memtest` (condition fixed to "total 4 GiB or more, including some above 4 GiB") | Came back in 27 seconds |

- **Distributing work to 4 cores works on real hardware.** Both versions came back, so all results are as expected. The 4-core version finished about 2 minutes earlier than the 1-core version, so the 4 units run at the same time. Assuming a fixed cost of 37 seconds, one unit takes about 36 seconds in the 1-core version (native: 29.6 seconds). On 2026-10-24 we confirmed that the CPU frequency on bare metal is 2.40 GHz, the same as native (`../ARM_NATIVE_BENCHMARK.md`)
- **RAM above 4 GiB is usable on real hardware.** 14–15 chunks of 256 MiB (at most 16) were obtained above 4 GiB, close to 6 GiB was written and read back without error, and no chunk was placed in 3–4 GiB (if any of these failed, it would not come back)
- **The first 2 failures were due to a test condition that was too strict.** The binary buddy allocator puts its metadata at the start of each region it is given. On the Pi 5, free memory is split into 3 regions, so each region loses some 256 MiB chunks and the total did not reach "6 GiB = 24 chunks". On QEMU (one region) it got 24 chunks. The version with the fixed condition came back

### 5.0.6 Firecracker (P3) and Virtualization.framework (M1) (night of 2026-10-23)

- **Firecracker.** The hello built with defconfig `fc` (`KVM_VMM_FIRECRACKER`, Lxboot + PIE, ns16550, GICv2) booted on Firecracker v1.17.0 on pi5. It got as far as `P1: OK` (MIDR 0x414fd0b1, CNTFRQ 54 MHz). Serial output needs `console=ttyS0` in `boot_args`. The only thing added to the upstream Firecracker configuration is the defconfig; no new diff was needed (it runs on top of diffs 01–15. Which diffs are needed was isolated on 2026-10-24; see below). The speedtest1 results are in [`../rpi-sqlite-port/README.md`](../rpi-sqlite-port/README.md) §3.5
- **Virtualization.framework.** The hello built with defconfig `vz` (diff 16) stopped at 3.2 seconds, including three 1-second waits. There is no console, so the result is read from the time ([`../mac-vz-port/README.md`](../mac-vz-port/README.md))
- Diff 16 also touches `entry64.S` and `plat/kvm/Config.uk`, so we reran the 10 QEMU cases, and all passed
- **2026-10-24: output to the VZ virtio console now works** (diffs 17–20). The `vz-vcon` hello printed the banner, MIDR 0x610f0000 (an Apple core), CNTFRQ 24 MHz, the memory regions, three 1-second waits, and `P1: OK` (`../mac-vz-port/evidence/vz-hello-console-20261024.log`). We increased the QEMU tests to 13 cases (11–13 cover the virtio console and the empty command line), and all passed. Without diff 17 test 13 fails; without 18–20 (with the Kconfig fix kept) tests 11 and 12 fail
- **2026-10-24: Firecracker needs only diff 04.** On a tree with no diffs applied, the Firecracker PIE hello hangs without printing anything (the same symptom as upstream #1062). With only 04 applied it runs to `P1: OK`; with all applied except 04 it hangs. It worked without 03 and 09. The logs are not in this repository

### 5.0.7 Reading the SD card (read only, 2026-11-03)

**Aim.** Apps that write files or use large data (llama.cpp models, for example) on bare metal need an SD card driver. As its first step, check that bare metal reads the SD card correctly.

**Means.** The SD card of pi5 holds Linux's root file system, so the probe reads only (`sdprobe.c`, `defconfigs/rpi-sdprobe`). It uses CMD0, 2, 3, 7, 8, 9, 17, 55 and ACMD41 only; there is no command that writes to the card (CMD24, CMD25 and the like). It does not touch the power, the signalling voltage or the full reset of the controller. The controller is the BCM2712 SDHCI (DT `/soc@107c000000/mmc@fff000`, host 0x1000fff000); the base clock the firmware leaves is 200 MHz (capabilities). The card is identified at 400 kHz and read at 25 MHz on a 1-bit bus with CMD17 (one block at a time, PIO). CRC32 of the MBR, of the start of both partitions and of the first 1 MiB of partition 2 are compared with what Linux reads from `/dev/mmcblk0` (`sdprobe-check.sh`).

**Results.**
- In the first two runs (06:12, 06:31) the Pi did not come back and was power-cycled by hand. In the second, UART0 showed the probe reaching the end (rc=0) and then crashing on an SError (`evidence/sdprobe-20261103-0631.txt`). After a crash Unikraft calls PSCI SYSTEM_OFF, which on the Pi 5 powers the board off and stops the watchdog too. The probe now calls PSCI reset instead (a handler of `UK_PM_EVENT_SYSCRASH`), and lets a pending SError in after each step so that the step that caused it is known
- The third run (06:52) crashed on an SError right after reading the cfg block of the controller (0x1000fff400–0x1000fff5ff), rebooted by itself and came back to Linux. The cfg block is no longer read (that record has its copy)
- The fourth and fifth runs (06:57, 07:02) finished. The capacity (500,695,040 sectors), the MBR and sectors 0–7 are the same as Linux. Of the first 8 sectors of partition 1, 2 differ (the FAT boot sector and FSInfo); of the first 2,048 sectors of partition 2, 13 differ (the ext4 superblock and the group descriptor range). All are written on every mount; the other 2,049 sectors are the same (`evidence/sdprobe-20261103-0702.txt`)
- Reading 1 MiB takes 0.82 s (about 1.3 MB/s; 25 MHz, 1 bit, PIO)
- The Linux that came back has no SD I/O errors in dmesg and mounted its root file system read-write

**Conclusion.** Bare metal reads the SD card. Next are the 4-bit bus and a faster clock, ADMA, registering with Unikraft's ukblkdev, and a file system. Writing is not added until it can be tried on a card without a root file system.

### 5.0.8 The SD card as a ukblkdev block device (read only, 2026-11-03)

**Aim.** Turn the probe of §5.0.7 into a driver that apps use through Unikraft's standard interface (ukblkdev), and make it faster.

**Means.** `rpisd.c` (`CONFIG_APPRPIHELLO_RPISD`). Read only, as §5.0.7: the device is registered as `O_RDONLY`, write requests return `-EROFS`, and the driver has no command that writes to the card.
- Identification as in §5.0.7, then ACMD6 (bus width; changes no data) for a 4-bit bus, read at 25 MHz. A faster clock (50 MHz and up) needs CMD6 to switch the card's speed and is not in yet
- Reads are CMD18 (with auto CMD12) by ADMA2. The DMA goes to a bounce buffer in the BSS (128 KiB), which is then copied to the caller, because the caller's buffer may be at a virtual address that is not its physical address (e.g. `RPI_HEAPSPREAD`). The SD controller sees memory at its physical addresses (no `dma-ranges` in the DT). `CONFIG_APPRPIHELLO_RPISD_PIO` reads by PIO (CMD17) instead
- Requests complete inside `submit_one` (polling; no interrupts)
- Test `rpisd-test.c`: through the block device interface, read the sectors of §5.0.7, read the first 64 MiB of partition 2 one MiB at a time (a CRC32 per MiB), and check that a write request is refused. `IMG=build-artifacts/rpihello_rpi-rpisd.img bash sdprobe-check.sh` compares with what Linux reads

**Results** (one run each, `evidence/sdprobe-20261103-1217.txt` (ADMA2), `1221` (PIO)):

| | ADMA2 | PIO |
|---|---|---|
| 1 MiB | 0.110 s | 0.623 s |
| 64 MiB | 6.31 s (10.6 MB/s) | 32.7 s (2.0 MB/s) |
| Capacity, MBR, sectors 0–7 | same as Linux | same as Linux |
| First 64 MiB of partition 2 | 58 MiB the same, 6 MiB differ | the same 6 MiB differ |
| Write request | `-EROFS` | `-EROFS` |

- The 6 MiB that differ (MiB 0–3, 21 and 27) are all ext4 metadata: MiB 0–3 hold the superblock, group descriptors and bitmaps; MiB 21 and 27 fall in the flex group's inode tables (blocks 403 to about 8,466) and belong to no file (`debugfs icheck`). Linux rewrites them on every boot, and both the ADMA2 and the PIO run show the same 6 MiB
- ADMA2 reaches about 85% of the 25 MHz 4-bit limit (12.5 MB/s), about 5 times PIO
- The first PIO run (`1212`) was reset by the watchdog in the middle of the 64 MiB: reading one MiB per call never met the condition for extending it (every 8 MiB within one call). It is now extended every MiB

**Not done.** A read-only FAT32 is now in `../rpi-sd-port` (`fatro.c`; the boot partition's files match Linux). A faster clock (CMD6), interrupts, and writing (on a card without a root file system) are not done. The options of `rpisd.c` are named `RPISD_PIO` and `RPISD_DMA_OFFSET` so that `../rpi-sd-port` can share them.

### 5.1 Procedure

`pi-checkpoints.sh` uses tryboot through `pi-tryboot.sh`. It does not write to `config.txt` or similar files; it boots once with `tryboot.txt` (`kernel=uk-rpihello.img`, `os_check=0`, `enable_uart=1`, `uart_2ndstage=1`).

```bash
bash build.sh rpi
bash pi-checkpoints.sh full      # default target is the dedicated dev board pi5. Does prepare, tryboot, judging by btime, and cleanup
```

- **Target.** The default is the dedicated development Pi 5 (`pi5`, 192.0.2.10, wired only). For another board, point to it with `PI=` and `PI_ADDRS=`
- **How to observe.** Output goes to the debug UART connector (3-pin JST, 115200 8N1), so with a USB serial adapter (such as the Raspberry Pi Debug Probe) you can capture the full log. Even without one, **coming back to Linux with no human help is itself evidence of a pass**. If it stops along the way it does not come back; coming back requires reaching main, three timer interrupts and PSCI `SYSTEM_RESET`.
- **If it hangs.** Someone has to power-cycle it. Power loss clears the tryboot setting, and Linux boots with the original configuration.
- **Unverified assumptions.**
  - Where the firmware places this image. It is built to work whether `text_offset` is honored or ignored
  - Whether `enable_uart=1` leaves the uart10 baud rate configured. The PL011 driver does not set the baud rate
  - Whether the Pi 5 TF-A `SYSTEM_RESET`, combined with tryboot, returns to the original configuration

## 6. Remaining work and known limitations

- RAM used is up to 8 GiB (excluding 3–4 GiB). On boards with less than 8 GiB, empty ranges are mapped as Normal. For SMP, on the Pi 5 we confirmed starting 4 cores, IPIs, and distributing work with `uk_lcpu_run()`. The scheduler runs on 1 core, and there is no mechanism to distribute application threads to other cores
- No storage driver. Networking (RP1's Ethernet) is in [`../rpi-net-port/`](../rpi-net-port/README.md), output to UART0 on GPIO 14/15 in `../rpi-net-port/rpiuart0.c`. For P2 (SQLite on an initrd), loading the initrd has been confirmed via the DT (test 4)
- 03, 04, 05, 07, 09, 11 (address 0) and 14 are fixes that do not depend on the Pi, so they are candidates for upstream. 09 was already reported upstream as issue #360, and fix PR #443 taking the same approach has been stalled since 2022. 03 also affects every other Lxboot image (the QEMU load address does not change)
- The diffs are applied only to the copy in `workdir/`, not to `../base/unikraft`. A diff that every port should get belongs in `../upstream-patches/unikraft/`
