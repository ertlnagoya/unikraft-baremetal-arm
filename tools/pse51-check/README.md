# pse51-check

A check of the POSIX PSE51 functions against Unikraft and lib-musl (2026-12-03): a source-level check (this directory) and a test that calls the functions on QEMU (`app/`).

- `functions.txt`: the functions, one group per line. Taken from Zephyr's PSE51 and option-group tables, not from the text of IEEE 1003.13-2003. Checked against the P1003.13/D2.1 draft (2003-02) and an extract of the published standard: message queues, barriers and read-write locks are not in PSE51; posix_devctl and sched_rr_get_interval are missing from the list.
- `check.sh`: for each function, it finds the musl file that defines it and checks whether lib-musl builds that file. It then lists the system calls the file uses that no Unikraft library defines; syscall_shim returns ENOSYS for these. It runs nothing. Empty bodies (`UK_WARN_STUBBED()`) and calls rejected for some arguments were read by hand.
- `result-upstream-0.21.0.txt`: upstream `RELEASE-0.21.0`.
- `result-workdir.txt`: this repository's working tree (`rpi-baremetal-port/workdir/unikraft`, Unikraft v0.21.0 with the patches of this repository).

```bash
tools/pse51-check/check.sh UNIKRAFT_DIR rpi-baremetal-port/workdir/libs/musl MUSL_1.2.3_SRC_DIR > result.txt
```

`MUSL_1.2.3_SRC_DIR` is the musl source that a build extracts, for example `<build>/libmusl/origin/musl-1.2.3`. Rows for `*_time64`, `mmap2`, `mlock2`, `pread` and `pwrite` flag 32-bit-only or aliased system call names. They are not real gaps on arm64.

## Test on QEMU (`app/`)

`app/pse51test.c` calls about 60 items and prints `PSE51 OK|NG|LIMITED <group> <item>: <detail>` per item. Every wait has a time limit. It builds with the same Docker image as `rpi-baremetal-port` and the same lib-musl.

```bash
bash tools/pse51-check/app/build.sh workdir                       # this repository's working tree
bash tools/pse51-check/app/run-qemu.sh workdir                    # EL2 entry
git clone --depth 1 --branch RELEASE-0.21.0 https://github.com/unikraft/unikraft.git /path/uk021
git -C /path/uk021 apply "$PWD/tools/pse51-check/app/upstream-0.21.0-buildfix.diff"
DEFCONFIG=qemu-virt-upstream bash tools/pse51-check/app/build.sh upstream /path/uk021
VIRT_OPTS= bash tools/pse51-check/app/run-qemu.sh upstream        # EL1 entry
```

- `upstream-0.21.0-buildfix.diff`: the four changes upstream 0.21.0 needs to build here: `shutdown.c` (patch 10), the arm64 `signal.S` (assembler syntax), and missing includes in `syscall_handler.c` and `ukpod/anon.c`. All are copies of the working tree's versions and change no behaviour.
- `defconfigs/qemu-virt-upstream`: `qemu-virt` without PIE. With PIE, upstream 0.21.0 printed nothing even from EL1; ukreloc's unaligned access with the MMU off is the likely cause, not confirmed here. Upstream also printed nothing when entered at EL2 (patch 01 here adds EL2 entry), so it is run with `VIRT_OPTS=` (EL1).
- `evidence/qemu-upstream.log`, `evidence/qemu-workdir.log`: console logs (QEMU 11.0.0, TCG, Apple M3), first taken on 2026-12-03 and taken again on 2026-12-04 after the test changes below. `evidence/summary.md` puts the two side by side (2026-12-03).

## More configurations and Linux (2026-12-04)

```bash
DEFCONFIG=qemu-virt-posixmmap bash tools/pse51-check/app/build.sh posixmmap   # posix-mmap + ukvmem in place of ukmmap
bash tools/pse51-check/app/run-qemu.sh posixmmap
DEFCONFIG=rpi bash tools/pse51-check/app/build.sh rpi                         # Pi 5 bare metal
(cd rpi-baremetal-port && bash pi-checkpoints.sh ../tools/pse51-check/app/build-artifacts/pse51test_rpi.img)
ssh pi5 'sudo python3 - --keep' < rpi-baremetal-port/pi-ramlog.py         # the console output, copied to RAM
python3 tools/pse51-check/app/compare.py                                     # evidence/compare.md
```

- `defconfigs/qemu-virt-posixmmap`: `qemu-virt` with `LIBUKPAGING`, `LIBUKVMEM` and `LIBPOSIX_MMAP` in place of `LIBUKMMAP` (`Config.uk` now selects ukmmap only without posix-mmap).
- `defconfigs/rpi`: the platform part of `rpi-baremetal-port/defconfigs/rpi`, the rest as `qemu-virt`, and `CONFIG_APPPSE51TEST_RPI`. That option builds `rpi-net-port/rpiwdt.c` (BCM2712 watchdog, 15 s, extended at each result line) and `rpi-net-port/ramlog.c` (console copy in RAM) into the image, and reboots via PSCI at the end. With a one-time tryboot, the board is meant to return to Linux either way (but see the 2026-12-04 run below).
- Logs: `evidence/qemu-posixmmap.log`; `evidence/kvm-pi5-workdir.log` (the `workdir` image under KVM on the Pi 5, `-cpu host`, EL1); `evidence/linux-pi5-glibc.log` and `linux-pi5-glibc-root.log` (the same source built with gcc on the Pi 5's Linux, as an ordinary user and as root); `evidence/linux-docker-musl.log` (built with musl 1.2.5 in an Alpine container on the Mac, root with `CAP_SYS_NICE`).
- Linux build: `gcc -O2 pse51test.c -o pse51test -lrt -pthread`. As an ordinary user, `mlockall`, real-time scheduling and creating `/pse51.dat` fail for lack of privilege, so the root runs are the reference.
- Test changes on 2026-12-04: "sigqueue value via sigtimedwait" now blocks SIGRTMIN, drops what is pending and queues a new value. Before, it passed on Unikraft only because the earlier handler never ran and left the signal pending; on Linux the handler took it. "msync (private read-only map)" also checks the mapped bytes. The counts on QEMU did not change.
- Pi 5 bare metal, 2026-12-04: the `rpi` image did not return to Linux, and the watchdog did not reset the board either (`rpi-baremetal-port/evidence/pi-checkpoints.log`, 08:27–08:43). At first we read this as a stop before the watchdog is armed. But on a crash or halt Unikraft calls PSCI SYSTEM_OFF, which on the Pi 5 powers the board off and stops the watchdog too (`rpi-baremetal-port/README.md`, 2026-11-03), so it could have stopped anywhere. `pse51test.c` now handles `UK_PM_EVENT_SYSCRASH` and `UK_PM_EVENT_SYSHALT` with a PSCI reset under `CONFIG_APPPSE51TEST_RPI`; that image is built but not yet run on the board. The same defconfig without `CONFIG_APPPSE51TEST_RPI` ran to the end on QEMU `raspi4b` (`-dtb rpi-baremetal-port/dtb/bcm2711-rpi-4-b.dtb -append "pse51test pl011.base=0xfe201000 --"`) with the same results as on QEMU virt. If it still does not return, the cause needs the debug UART. `compare.py` adds a column for `evidence/baremetal-pi5.log` when it exists.
- Pi 5 bare metal, 2026-12-17: the same image (rebuilt, byte-identical to the 2026-12-04 one) returned to Linux 34 s after the reboot request, through the new crash handler, so no debug UART was needed. The console copy in RAM (`evidence/baremetal-pi5-unpatched.log`) stops after "select (no fds, 20 ms)": `flockfile(stdout)` faulted at a garbage address (`Cannot deliver SIGSEGV for pf at 0x9d623ac541be7f51`; the printed PC, 0x12373c at load offset 0x200000, is `sys_error_handler` in `deliver.c:391`, the report of the fault, not the fault itself). The cause: with `CONFIG_LIBUKBOOT_MAINTHREAD`, `main` runs on a uksched thread whose `struct pthread` (the TCB) is set up by lib-musl's `uk_thread_uktcb_init()` (`__uk_init_tls.c`). That function sets only `stack`, `stack_size`, `self`, `tsd`, `locale`, `next` and `prev`, and leaves the rest as the allocator returned it. Only the first TCB is cleared (`__uk_init_tp()`). On QEMU and KVM the guest RAM starts as zeros, so `stdio_locks` and `tid` read as 0; on the board they are whatever was in RAM, and `ftrylockfile()` writes through `self->stdio_locks`. An image with `memset(td, 0, sizeof(*td))` at the top of `uk_thread_uktcb_init()` (`app/musl-uktcb-zero.diff`, built as `rpi-tcbfix`; the working tree is unchanged) ran to the end on the board (`evidence/baremetal-pi5.log`): ok=39 ng=20 limited=1, and every item has the same result as on KVM and QEMU (`evidence/compare.md`). This defect is in lib-musl, not specific to the Pi; it shows on any platform whose RAM is not zeroed at boot.
