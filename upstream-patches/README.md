# Common patches to the upstream trees

`tools/setup-base.sh` clones Unikraft v0.21.0 (`f6f00b2`), lib-musl (`5fed64e`) and lib-lwip (`ec55ae1`,
RELEASE-0.21.0) and applies the patches in `unikraft/` in the order of `unikraft/series`. The result,
`base/`, is the tree every port starts from; the ports then add their own patches
(`rpi-baremetal-port/patches-unikraft/`, `patches-musl/`, `patches-lwip/`).

These 18 patches were written for earlier application ports on KVM, before this Arm work started, and
were carried in the base tree that all measurements in this repository used. They are reproduced here
unchanged except for their header comments, so that `base/unikraft` is byte-for-byte the tree that
was measured (checked by comparing the two trees). lib-musl and lib-lwip are used unmodified in `base/`.

| Patch | What it does |
|---|---|
| `pagetable64.S.diff` | arm64 boot page tables: derive TxSZ from the 48-bit virtual address size of the static tables instead of the CPU's physical address range (PARange). The Cortex-A76 has a 40-bit PARange. Later work found the A76 boot problem it was written for had another cause (an over-specified `-march`, handled in the defconfigs by disabling `LIBUKRANDOM_LCPU`); the patch stays because the measured tree had it |
| `serial.c.diff`, `tty.c.diff` | register the console init calls at priorities that the linker's `.uk_inittab[1-6][0-9]` glob actually picks up, so stdin, stdout and stderr are connected |
| `signal.S.diff` | align the stack pointer to `UKARCH_AUXSP_ALIGN` on the arm64 signal path |
| `syscall_handler.c.diff` | add a missing include in the arm64 system call handler |
| `posix-time-*.diff` (4) | a disciplined realtime clock: `clock_settime`, `clock_adjtime` and `adjtimex` on top of the free-running platform clock |
| `syscalls-posix-mmap-*.diff` (3), `syscalls-ukmmap-*.diff` (3) | `mlock`, `munlock`, `mlockall` and `munlockall` succeed: there is no swap, so memory is always resident |
| `syscalls-posix-process-rt_sigtimedwait.c.diff` | compare the signal set size with the kernel's sigset size, not the C library's `sigset_t` |
| `syscalls-posix-process-signal.c.diff` | `sigwait`/`sigtimedwait` consume a pending signal from the wait set even when it is blocked, as POSIX expects |
| `workaround-hvf-idle-halt-cap-schedcoop.c.diff` | cap the idle sleep of the cooperative scheduler, because on Apple Silicon HVF the timer wake-up from WFI was occasionally lost |

Patch 10 of `rpi-baremetal-port/patches-unikraft/` (include order in `posix-process/shutdown.c`) has the
same content as a common fix made after the measured base. It is applied once, as patch 10.

License: the patches modify Unikraft and are under its BSD-3-Clause license.
