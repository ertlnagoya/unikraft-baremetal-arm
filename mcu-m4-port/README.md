[日本語版](README.ja.md)

# mcu-m4-port — Unikraft on a Cortex-M4 (QEMU mps2-an386)

- Created: 2026-10-27
- Purpose: find out how far Unikraft and the applications that ran on the Raspberry Pi 5 can be brought to a microcontroller without an MMU. The target is QEMU's model of the Arm MPS2 board with the AN386 image (Cortex-M4); nothing here has run on a real board
- Status (2026-10-28): **all five applications tried run** (§1): hello, SQLite (speedtest1), rpihello (with threads), rpi-net-port's server (lwIP, unchanged `main.c`) and nginx. nginx does not build on nolibc, so the musl C library was brought to the Cortex-M4 (§1.5, §1.6); hello and SQLite also run on musl. Then size options were compared (§1.8), and an interrupt controller driver (NVIC) and preemption through PendSV were added (§1.9, §1.10)

All numbers in this document come from QEMU's emulation (TCG) and say nothing about the speed of a real Cortex-M4.

## 1. Results

| Application | Origin | C library | Result | Changes to the application |
|---|---|---|---|---|
| hello | written here | nolibc, musl | runs | — |
| SQLite 3.46.1 + speedtest1 | rpi-sqlite-port (same sources) | nolibc, musl | runs: `--size 20 --testset main` completes | none to the sources; on nolibc a VFS without files (`vfs.c`) and stub file functions; on musl the Pi 5 definitions as they are (Unix VFS) |
| rpihello | rpi-baremetal-port/main.c | nolibc | runs: `P1: OK` (sleeps, threads, parwork, memtest) | a port: CPU registers, 64-bit types, smaller memory test |
| rpi-net-port server | rpi-net-port/main.c | nolibc | runs: HTTP, sink and source pass `test-net.sh` | none: the same file, plus a header of BSD types and three libc functions nolibc lacks |
| nginx 1.28.3 | app-ports/nginx-port | musl | runs: passes `test-nginx.sh` (700 HTTP requests, 404) | none; three values of the 64-bit `ngx_auto_config.h` that differ on 32-bit are given on the compiler command line |

Image sizes (`arm-none-eabi-size`, bytes). The run logs are not in this repository.

| Image | text | data | bss |
|---|---|---|---|
| hello (nolibc) | 53,130 | 3,636 | 8,192 |
| hello (musl) | 647,088 | 9,252 | 12,340 |
| SQLite (nolibc) | 690,746 | 10,080 | 12,288 |
| SQLite (musl) | 1,300,148 | 16,324 | 16,436 |
| rpihello (nolibc) | 78,904 | 3,732 | 8,196 |
| rpi-net-port (nolibc) | 315,368 | 8,238 | 110,600 |
| nginx (musl) | 1,203,614 | 42,462 | 139,592 |

### 1.1 hello

Boots from the reset vector, prints through ukprint and nolibc's `printf`, sleeps 100 ms with `WFI` on the SysTick interrupt, and shuts QEMU down through semihosting. A second defconfig (`mps2-an386-alloc`) does the same with an allocator, which brings in TLS and the auxiliary stack. `mps2-an386-musl` builds the same program on musl, with musl's initialization, main on its own thread (`LIBUKBOOT_MAINTHREAD`, as in rpi-sqlite-port) and posix-tty for standard output.

### 1.2 SQLite (speedtest1)

The sources rpi-sqlite-port fetches (`../rpi-sqlite-port/fetch-sources.sh`), with the same SQLite definitions, except for the OS layer: `SQLITE_OS_OTHER` and a small VFS (`app-sqlite/vfs.c`) that opens no files. Only in-memory databases work (`--memdb`); time comes from the monotonic clock. The arguments are those of the Pi 5's `rpi-size20-*` runs: `--memdb --size 20 --testset main`. All 32 tests pass (TOTAL 3.7-6.5 s on the emulated clock; QEMU's speed depends on the load of the Mac).

On musl (`defconfigs/mps2-an386-musl`) the SQLite definitions are those of rpi-sqlite-port (Unix VFS; `vfs.c`, `glue.c` and `math.h` are not used). All 32 tests pass with neither the sources nor the definitions changed (TOTAL about the same as on nolibc).

What it took:

- Memory. SQLite allocates with `malloc` from TLSF, the allocator the Pi 5 comparison also used, over both free regions (SSRAM2/3 and the 16 MiB PSRAM, about 20 MB). With the binary buddy allocator and SQLite's own memsys5 heap the largest contiguous heap is just under 8 MiB, and the json test set runs out of memory; with the region allocator ukboot does not even compile (§3).
- `math.h`. nolibc has none. A header with declarations is enough: without `SQLITE_ENABLE_MATH_FUNCTIONS` none of the functions is linked.
- `fopen`, `fclose`, `fwrite`, `fgets` and `unlink`, which nolibc only has with a file system, are stubs (`app-sqlite/glue.c`); speedtest1 only reaches them with options this build does not use.
- The `rtree` test set needs `SQLITE_ENABLE_RTREE`, as on the Pi 5; without `--testset main` speedtest1 stops there with status 1. The `orm`, `cte`, `json`, `fp` and `parsenumber` test sets passed at `--size 10`.

### 1.3 rpihello

The checks of rpi-baremetal-port/main.c that do not depend on the Raspberry Pi: CPU identification (here the Armv7-M SCB registers), memory regions, three 1-second `uk_sched_thread_sleep()` (1,000,000 µs each), and, added here, two threads that wake up in the expected order. parwork runs on one core and gives the same value as a 64-bit host (`0x0e6db1a4d29317e2` for 10^7 iterations). memtest writes and checks 16 MiB in 1 MiB chunks (13 of them in PSRAM).

Two portability problems of the original code showed up:

- parwork and bench use `unsigned long` for 64-bit arithmetic. That is 64 bits on arm64 (LP64) but 32 bits here (ILP32): the 64-bit multiplier is truncated and the result changes. The port uses `uint64_t`.
- memtest allocates with `uk_palloc()`, which the TLSF glue does not provide; the port uses `uk_malloc()`.

bench (CPU clock from the AArch64 PMU, 64-256 MiB buffers), SMP, RP1 and the mailbox are left out.

### 1.4 rpi-net-port server

`../rpi-net-port/main.c` is compiled unchanged: one thread, `poll()` over POSIX sockets, HTTP on 8080, sink on 5001, source on 5002. Under it: posix-socket, posix-poll and lwIP on nolibc (instead of musl), the cooperative scheduler, and a new driver for the board's SMSC LAN9118 Ethernet (`plat-mps2/lan9118.c`, programmed I/O, polling). The address comes from QEMU's DHCP (10.0.2.15).

`test-net.sh` starts QEMU with user networking and checks 500 HTTP requests with ab (keep-alive), 4 MiB into the sink and 4 MiB out of the source; it passed 5 times in a row.

What it took, besides the driver:

- nolibc lacks `perror`, `strcasestr`, `strncasecmp` and the BSD types (`u_char` ...) and byte order macros that lwIP's `<netinet/tcp.h>` uses; `app-net/include/nolibc-compat.h` is included before `main.c` with `-include`, and `app-net/compat.c` has the functions.
- syscall_shim, which posix-time needs, had no 32-bit Arm support (§3, patch 07).
- lwIP wants random numbers and the MPS2 has no generator. `plat-mps2/rng.c` registers a seed made from the clock. **It is predictable** and only good enough for port numbers and sequence numbers in a test network.
- nolibc's `printf` has no `%f`, so the throughput field is printed as `mbit_s=%.1f`.

With four or more concurrent connections ab often stops after one request with "Connection reset by peer". A packet capture shows that the reset comes from QEMU's user network on the host side, and the arm64 build of the same server on QEMU/HVF behaves the same, so the test uses one connection.

### 1.5 nginx

The source list and compiler flags are taken from nginx-port's `Makefile.uk` (`../app-ports/nginx-port`, read-only) at build time, with only `NGX_DIR` changed; the sources are unchanged. The configuration (`nginx.conf`) and `index.html` are those in rpi-nginx-port's `root/`; `app-nginx/mkinitrd.sh` packs them into a cpio archive that is embedded in the image (QEMU does not pass an initrd to an M-profile image). The 1 MiB file rpi-nginx-port uses for bandwidth runs is left out so that the image fits in the 4 MB SSRAM1. The network is the LAN9118 driver and lwIP of §1.4; the libraries follow rpi-nginx-port's `defconfigs/qemu-virt`, except the allocator (TLSF instead of the binary buddy allocator).

nginx-port's `ngx_auto_config.h` was generated for 64-bit targets. Every value is under `#ifndef`, so `app-nginx/Makefile.uk` passes the ones that differ on 32-bit (`NGX_PTR_SIZE`, `NGX_MAX_SIZE_T_VALUE`, `NGX_SIZE_T_LEN`) to the compiler. `off_t` and `time_t` stay 64-bit on musl, so the rest is the same.

`test-nginx.sh` starts QEMU with user networking and checks four things; it passed with images built from a fresh work directory (§1.7):

- the body of `/` is rpi-nginx-port's `root/html/index.html`;
- 500 requests with ab on one keep-alive connection, none failed;
- 200 requests with ab, a new connection each, none failed;
- a missing file gives 404.

The `uname()` and `gethostname()` warnings at startup (system calls not implemented) also appear with rpi-nginx-port on the Pi 5.

On nolibc the build stopped: 11 headers are missing (`glob.h`, `grp.h`, `dlfcn.h`, `crypt.h`, `sys/resource.h`, ...), and with empty stand-ins for them, types and constants are missing (`sem_t`, `struct addrinfo`, `struct rlimit`, `RLIMIT_*`, ...). Functions, signals and a file system would come after that, so a C library was brought in. musl rather than newlib, because Unikraft's POSIX layers expect musl's types and nginx ran on musl on the Pi 5 too.

### 1.6 musl on the Cortex-M4

Unikraft's lib-musl (the glue around musl 1.2.3) only supported arm64 and x86_64. What it took, by area; the lib-musl changes are in `patches-musl/`, the Unikraft ones in `patches-unikraft/` (patches 01, 05, 07, 08):

- Thread pointer. musl's 32-bit Arm port reads it from a CP15 register or a Linux kuser helper; a Cortex-M4 has neither, so it calls the platform's `__aeabi_read_tp` (musl patch 0021). The TCB is exactly `struct pthread` (112 bytes on 32-bit, 200 on arm64) and does not overlap the 8 bytes after the thread pointer: musl puts the TCB at the thread pointer minus `sizeof(struct pthread)`, and a different size moves every TLS variable. The lib-musl glue checks the size at compile time.
- System call arguments. Unikraft's system calls take each argument as one `long` and use the arm64 numbering (patch 07). musl's 32-bit Arm port splits 64-bit values over two registers; it now passes them as one value, as on arm64 (0022; offsets above 4 GiB are cut). Unikraft's handlers read and write musl's own structures (64-bit `time_t`), so every time system call is treated as the time64 one.
- `fstatat`. musl passes the 32-bit kernel's `struct kstat` and converts it to `struct stat`. Unikraft's handler writes a `struct stat`, which overran the smaller `kstat` and the caller's stack, and nginx returned to address 0. `kstat` now has the layout of `struct stat` (0023).
- Source lists. lib-musl's Arm entries named files of older musl versions (`memcpy_le.S`, ...) and left out the math data tables; the math list is now arm64's without its assembly. musl's assembly is written for ARM state, so the assembler inserts the Thumb-2 IT blocks (`-mimplicit-it=always`, as musl's own build does). `__dlsym_time64`, which 32-bit `dlfcn.h` puts in place of `dlsym`, is added.
- Thread creation (clone). On arm64 the child resumes from the execution environment (the registers at the system call). Here system calls are function calls and the execution environment holds only the arguments, so lib-musl's `__clone` puts the function and its argument at the top of the child stack, and the child starts in a function that reads them and calls it (patch 08).
- Signals. The handler is called as a function on the current stack (no sigaltstack).
- The Linux ABI signal set is 64 bits, but Unikraft's `uk_sigset_t` is an `unsigned long`, 32 bits on 32-bit targets. musl passes 8 bytes, `rt_sigaction` returned EINVAL and nginx stopped at startup; it is 64-bit now (patch 08).
- Three more upstream problems first showed up on 32-bit:
  - the offsets of the structure passed to the signal handler assumed 8-byte pointers (patch 08);
  - posix-process's `shutdown.c` tested a configuration value before including `uk/config.h` (patch 08);
  - the bounds of the linker tables, described with patch 05 in §3.
- Library order. lwIP's `include/sys/socket.h` is for C libraries without one, and placed before musl it hides musl's types; `build.sh` lists musl first (as rpi-nginx-port does).

### 1.7 Check in a fresh work directory

On 2026-10-28 the work directory was removed and recreated with `setup-workdir.sh` (every patch applied), and the images were rebuilt and run, twice: when musl was added, and after §1.8-§1.10. Everything passed both times. The second time also covers the interrupt variants (net, nginx), the preemption variant (rpihello) and the size comparison of §1.8. The logs are `evidence/*-20261028.txt` (from the second time); the Mac was heavily loaded then (load average above 40), so the SQLite TOTAL is longer than the first time (about 3.7 s).

| Image | Result |
|---|---|
| hello (nolibc, `mps2-an386-alloc`, musl) | all three sleep 100 ms with `WFI`, `main returned 0` |
| SQLite (nolibc, musl) | 32 tests pass; TOTAL 6.534 s and 6.473 s (second time) |
| rpihello | `P1: OK` |
| rpihello (preemption) | `PREEMPT: OK`, `P1: OK` |
| rpi-net-port server (polling, interrupt) | `NET: OK` |
| nginx (polling, interrupt) | `NGINX: OK` |

The nolibc images behave the same after patches 05 and 08.

### 1.8 Smaller images

The aim is to know what fits on the real boards considered (i.MX RT and others with 1-2 MB of on-chip SRAM). The means is to add two Unikraft options to the defconfigs and rebuild, which `size-variants.sh` does with `build.sh`'s `VARIANT` and `EXTRA`:

- `CONFIG_OPTIMIZE_SIZE`: `-Os` instead of `-O2`;
- `CONFIG_OPTIMIZE_DEADELIM`: functions and data in their own sections (`-ffunction-sections -fdata-sections`), and unused ones dropped at link time (`--gc-sections`).

Code size (bytes); the record is `evidence/size-variants-20261028.txt`:

| Image | `-O2` (the defconfig) | `-Os` | dead code removal | `-Os` and dead code removal |
|---|---|---|---|---|
| hello (nolibc) | 53,130 | — | — | 14,224 (27%) |
| hello (musl) | 647,088 | — | — | 81,408 (13%) |
| SQLite (musl) | 1,300,148 | — | — | 554,300 (43%) |
| nginx (musl) | 1,203,614 | 1,020,910 | 754,546 | 644,710 (54%) |

All four images with `-Os` and dead code removal work (both hellos, the 32 SQLite tests, nginx's `test-nginx.sh`). From the table:

- Most of the saving comes from dead code removal (the nginx row): musl and the libraries around it contain many functions that are not used. hello on musl goes from 647 KB to 81 KB, so most of what musl added was unused.
- nginx ends at 645 KB, plus 41 KB of data and 135 KB of bss, the heap and the stacks. That is still too much for 1 MB of on-chip SRAM: it needs a board with SDRAM, or execute-in-place from flash.

With LTO as well (`CONFIG_OPTIMIZE_LTO`, experimental in Unikraft), hello on musl is 79,104 and nginx 630,386, but nginx stops during startup on a trap instruction (`udf`) the compiler inserted. The gain is small too, so LTO is not used.

### 1.9 Interrupt controller (NVIC) and LAN9118 interrupts

The aim is to let the CPU sleep while waiting for frames: with polling, lwIP's thread keeps reading the device and the CPU never sleeps. The means:

- `plat-mps2/nvic.c`: the Armv7-M NVIC as a Unikraft `uk_intctlr` driver. Every external interrupt enters `_mps2_irq` (`start.S`), which calls `uk_intctlr_irq_handle()` with the interrupt number (IPSR - 16).
- The LAN9118 receive interrupt (`CONFIG_MPS2_LAN9118_IRQ`, NVIC line 13 on the AN386). As in rpi-net-port's rp1gem.c, the interrupt masks itself and is enabled again when lwIP has emptied the FIFO. lwIP's receive path runs on uknetdev's dispatcher thread (`LIBUKNETDEV_DISPATCHERTHREADS`; without it lwIP would run in the interrupt handler).
- `time.c`: the idle wait ends when an interrupt brings work (`sched_have_pending_events`), and the time spent in WFI is counted in `mps2_idle_ns`.

Results. The time in WFI was read with a debugger (lldb) about 7.9 s after boot (`evidence/idle-poll-vs-irq-20261028.txt`):

| Application | Receive | Test | Time in WFI out of about 7.9 s since boot |
|---|---|---|---|
| rpi-net-port server | polling | `NET: OK` (2,594 HTTP requests/s) | 0 ms |
| rpi-net-port server | interrupt | `NET: OK` (4,117 HTTP requests/s) | 7,886 ms |
| nginx | polling | `NGINX: OK` | 0 ms |
| nginx | interrupt | `NGINX: OK` | 7,857 ms |

With the interrupt, the waiting guest sleeps more than 99% of the time; with polling it never sleeps. Requests per second are QEMU numbers taken while the Mac was heavily loaded (load average above 40), so they say nothing about polling versus interrupts. QEMU on the Mac uses 100% of a host CPU even while the guest sleeps, so the guest's own time is used for the comparison.

One bug showed up: the receive function only enabled the interrupt again when called with an empty FIFO, and left it masked after reading the last frame. lwIP does not read again after that, so reception stopped after the first frame. The interrupt is now enabled again after the last frame, when no buffer can be allocated, and after dropping a bad frame.

### 1.10 Preemption through PendSV

The aim is that other threads can run even when one thread never yields. Unikraft's scheduler is cooperative, so the means is to make the preempted thread yield by itself (`CONFIG_MPS2_PREEMPT`, `plat-mps2/pendsv.S` and `preempt.c`):

1. SysTick pends PendSV every 10 ms (`CONFIG_MPS2_PREEMPT_SLICE_MS`). PendSV has the lowest priority, so it only runs when no other exception is active.
2. The PendSV handler stacks a second exception frame below the one of the interrupted code, returning to `_mps2_preempt_tramp`.
3. After the exception return the thread runs the trampoline on its own stack, which calls `uk_sched_yield()`. When the thread is picked again, the trampoline restores r0-r3, r12, lr, the flags and the PC from the original frame and continues where the thread was interrupted (r4-r11 are kept by the function call to yield).
4. No preemption inside an IT block (changing the return address would lose the condition state), of the idle thread, of a thread already on its way to block, or during the idle wait (BASEPRI keeps PendSV out).

app-rpihello got a test: two threads compute for 200 ms each without yielding. They repeat a short parwork unit and compare it with a value computed beforehand, so a register or flag the preemption fails to restore shows up as a wrong result.

| Configuration | Interruptions each thread saw (gaps above 3 ms) | Forced yields | Wrong results |
|---|---|---|---|
| no preemption (`mps2-an386`) | 0 and 0 | — | 0 |
| preemption (`mps2-an386-preempt`) | 21 and 21 | 42 | 0 |

Without preemption the second thread only starts when the first is done; with preemption they take turns every 10 ms, without wrong results. The same image passes the sleep, thread order, parwork and memtest checks.

However, **preemption is for experiments and off by default.** Much of Unikraft (the allocators, lwIP, the posix layers) shares state without locks, relying on a thread never losing the CPU halfway. With preemption a thread can lose it wherever interrupts are enabled, so it is only usable for threads that only compute.

## 2. Layout, build and run

| Path | What it is |
|---|---|
| `patches-unikraft/` | 8 patches to Unikraft (§3), applied to a private copy by `setup-workdir.sh` |
| `patches-musl/` | The patch to lib-musl (§1.6); the three patches to musl itself (0021-0023) are part of it, added to lib-musl's `patches/` |
| `plat-mps2/` | External platform (`P=`): vector table and reset (`start.S`), boot information (`setup.c`), CMSDK UART0 console (`uart.c`), SysTick time (`time.c`), fault report (`fault.c`), shutdown (`shutdown.c`), LAN9118 driver (`lan9118.c`), clock seed for ukrandom (`rng.c`), linker script (`link.lds.S`) |
| `plat-mps2/nvic.c`, `plat-mps2/include/uk-intctlr/` | NVIC as a `uk_intctlr` driver, and its interrupt number range (§1.9) |
| `plat-mps2/pendsv.S`, `plat-mps2/preempt.c` | Preemption through PendSV (§1.10, `CONFIG_MPS2_PREEMPT`) |
| `plat-mps2/pal/include/uk/plat/pal/` | Platform abstraction layer for a single core without an MMU (PRIMASK, TLS and auxiliary stack pointers in variables, a flat 4 KiB page with no page tables) |
| `app-hello/`, `app-sqlite/`, `app-rpihello/`, `app-net/`, `app-nginx/` | The applications of §1, each with `defconfigs/mps2-an386` (musl for app-nginx); app-hello and app-sqlite also have `defconfigs/mps2-an386-musl` |
| `app-nginx/mkinitrd.sh` | Packs nginx's configuration and `index.html` into a cpio archive (run by `build.sh`; output `workdir/initrd-nginx.cpio`) |
| `setup-workdir.sh` | Copies Unikraft, lib-lwip and lib-musl from `../base` (made by `../tools/setup-base.sh`), clones lib-tlsf, applies the patches. The sources of musl, lwIP and TLSF are downloaded once (`../tools/fetch-lib-sources.sh`) |
| `build.sh [defconfig] [app]`, `run-qemu.sh [defconfig] [app]`, `test-net.sh`, `test-nginx.sh` | Build (Docker, `arm-none-eabi-gcc`), run, network tests (rpi-net-port's server, nginx) |
| `size-variants.sh` | Builds with size options and lists the sizes (§1.8) |

The Unikraft copy is separate from `rpi-baremetal-port/workdir`; nothing here changes the Raspberry Pi builds.

Prerequisites: Docker, `qemu-system-arm` (QEMU 11.0.0 used), `ab` and `nc` for `test-net.sh`, `ab` and `curl` for `test-nginx.sh`, `../base` made by `../tools/setup-base.sh`, the nginx sources fetched by `../app-ports/fetch-sources.sh nginx`, and the SQLite sources fetched by `../rpi-sqlite-port/fetch-sources.sh` (see [`../GETTING_STARTED.md`](../GETTING_STARTED.md)). nginx uses `../app-ports/nginx-port/src` (sources) and `../rpi-nginx-port/root/` (configuration and HTML).

```bash
bash mcu-m4-port/setup-workdir.sh
```

```bash
bash mcu-m4-port/build.sh mps2-an386 sqlite
```

```bash
bash mcu-m4-port/run-qemu.sh mps2-an386 sqlite
```

```bash
bash mcu-m4-port/build.sh mps2-an386 net && bash mcu-m4-port/test-net.sh
```

```bash
bash mcu-m4-port/build.sh mps2-an386 nginx && bash mcu-m4-port/test-nginx.sh
```

Variants for comparisons are built with `VARIANT` and `EXTRA`, which add options to the defconfig. The result is `build-artifacts/<app>_<defconfig>-<VARIANT>.elf`; `run-qemu.sh` and the tests take `<defconfig>-<VARIANT>`:

```bash
VARIANT=irq EXTRA="CONFIG_MPS2_LAN9118_IRQ=y" bash mcu-m4-port/build.sh mps2-an386 nginx
```

```bash
bash mcu-m4-port/test-nginx.sh mps2-an386-irq
```

`run-qemu.sh` stops QEMU after `TIMEOUT` seconds (default 20; exit status 124) and passes extra QEMU options from `QEMU_ARGS`. Its exit status is that of the shutdown: 0 for a normal halt, 1 for a crash, 255 for an unexpected exception. The value `main()` returns does not reach it, because ukboot does not hand it to the shutdown; read the output (`P1: OK`, `TOTAL`, `NET: OK`, `NGINX: OK`) instead.

Memory map: the image (vector table at 0, code, data, bss) in SSRAM1 at 0x00000000; the boot stack at the top of SSRAM2/3 (0x203f0000-0x20400000); the rest of SSRAM2/3 and the PSRAM (0x21000000, 16 MiB) are free memory. The command line is built in (`CONFIG_MPS2_CMDLINE`), since QEMU does not pass `-append` to an M-profile image.

## 3. What had to change in Unikraft

The base is Unikraft v0.21.0 with the common patches of `../upstream-patches`. Its 32-bit Arm architecture exists in name only: a few headers, ARM-state division helpers, a `ctx.c` with arm64 instructions, and a 32-bit Linux system call table.

| Patch | Content |
|---|---|
| 01 | Cortex-M4 as a processor choice of `ARCH_ARM_32` (`-mthumb -mcpu=cortex-m4 -mfloat-abi=soft`), `uk/arch/arch.h` for Armv7-M, `__isr`, `uk/asm/ctx.h`; TLS (`arm/tls.c`, AArch32 EABI variant 1, from arm64's; like arm64, the TCB does not overlap the 8 bytes after the thread pointer when lib-musl asks for it); the context switch (`arm/ctx.S`, for the cooperative scheduler) |
| 02 | Architecture headers for uklcpu, ukpal and ukpcpuvar on 32-bit Arm; per-CPU variables accessed directly (single core) |
| 03 | ukdebug: `uk/arch/crash.h` and `uk_crash_populate_descr()` for Arm, built without the crash screen too |
| 04 | musl's `arch/arm/bits/signal.h` and `float.h` for nolibc (musl v1.2.5) |
| 05 | Correct bounds of the linker tables (sections walked as arrays of entries) on 32-bit targets |
| 06 | `heap_init()` compiled only with `LIBUKBOOT_INITALLOC` |
| 07 | syscall_shim for 32-bit Arm as function calls (arguments put into the registers the AArch32 Linux ABI would use), and the arm64 numbering instead of the 32-bit Linux table |
| 08 | posix-process for 32-bit Arm (clone, signals, ucontext, execve); a 64-bit signal set, signal structure offsets from the pointer size, and `uk/config.h` first in `shutdown.c` |

Patches 03, 05 and 06, and part of 08, fix problems that are not specific to Cortex-M:

- 05: table entries are declared with `__align(8)`. On a 32-bit target, entries whose size is not a multiple of 8 (earlytab: one pointer; thread inittab: 12 bytes; the system call enter/exit tables: one pointer; libparam: 28 bytes) get padding between them, and the code walking the table reads the padding as an entry. This was the first crash (`uk_boot_early_init()` branched to address 0) and the crash that restarted the boot of hello on musl. They are now aligned to the pointer size (still 8 on 64-bit targets). Also, the inittab start symbol is set outside its output section; right after the 4-byte constructor table it pointed 4 bytes before the first 8-byte aligned entry, and every init call was shifted by one pointer (nginx called a term function as an init function). It is aligned to 8 first.
- 08: the `unsigned long` signal set, offsets that assume 8-byte pointers, and the include order of `shutdown.c` all break on 32-bit targets.
- 06: `LIBUKBOOT_INITNOALLOC` does not compile when another library selects `LIBUKALLOC`.
- 03: `uk/assert.h` always includes `uk/arch/crash.h` and `crash.c` always calls `uk_crash_populate_descr()`, but both are only built with `LIBUKDEBUG_CRASH_SCREEN`.

One more was found but not patched, because TLSF was used instead: with `LIBUKBOOT_INITREGION`, ukboot assigns the `struct uk_allocregion *` that `uk_allocregion_init()` now returns to a `struct uk_alloc *`, which GCC 14 rejects. Whether 03 and 06 also break arm64 or x86_64 builds with those options has not been checked.

## 4. Limitations

- **No memory protection**: no MMU, the MPU is not used.
- **Threads are cooperative by design.** The context switch saves the callee-saved registers inside a function call. Preemption through PendSV (§1.10) is experimental and only usable for threads that only compute. The FPU is not part of any context (soft-float). Thread functions must end with `uk_sched_thread_exit()`.
- **No system call entry** (no SVC handler): system calls are function calls, and execution-environment ones get a register set built from their arguments. Signal handlers therefore run on the current stack (no sigaltstack), `execve` and `vfork` do not work, and threads are created as described in §1.6.
- **64-bit system call arguments from musl are cut to 32 bits** (§1.6): file offsets above 4 GiB cannot be used.
- **Interrupts**: SysTick and the NVIC's external interrupts, all at one priority without nesting. The only device driven by an interrupt is the LAN9118 receive path; the UART is written by polling.
- **Runs from RAM** (QEMU loads the ELF into SSRAM1). A board with flash needs a load address for `.data` in flash and a copy at reset.
- **Predictable random seed** (§1.4).
- **QEMU only**, and its timing is not that of a Cortex-M4.
- ukprint writes a NUL byte after each message prefix (an empty `LVLC_RESET` written with `sizeof`); this is upstream behaviour on every architecture. `-Wformat` warnings for 32-bit `__vaddr_t`/`__paddr_t` printed with `%lx` are left as they are.

## 5. Possible next steps

1. A real board: NXP i.MX RT1170/1060 (1-2 MB SRAM, 32 MB SDRAM, Ethernet) or STM32H7; this needs execute-in-place from flash and a driver for the board's Ethernet.
2. Hard-float and FPU contexts. Using preemption widely needs locks in the allocators and elsewhere.
3. nginx with dead code removal (645 KB) executing in place from flash (copy of `.data`, linker script).
4. rpihello and rpi-net-port's server on musl too, without the nolibc fill-ins (`nolibc-compat.h`, ...).
5. Report the generic parts of patches 05 and 08 (table bounds, signal set size, `shutdown.c`) upstream.
