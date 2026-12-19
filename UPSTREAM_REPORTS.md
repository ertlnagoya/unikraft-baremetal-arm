# Defects reported upstream

Defects found during this work and where they were reported. For the present state, follow the links.

| Where | Defect | Report | Filed |
|---|---|---|---|
| Unikraft | relocation uses unaligned loads with the MMU off, so arm64 PIE images do not boot (Firecracker) | [comment on #1062](https://github.com/unikraft/unikraft/issues/1062#issuecomment-7121317280) | 2026-11-24 |
| Unikraft | device tree memory nodes are read with fixed cell counts, and reserved memory is not excluded | [#1992](https://github.com/unikraft/unikraft/issues/1992) | 2026-11-24 |
| Unikraft | PL011 UARTs marked as disabled are registered as consoles | [#1993](https://github.com/unikraft/unikraft/issues/1993) | 2026-11-24 |
| Unikraft | the arm64 entry does not zero the BSS | [comment on #360](https://github.com/unikraft/unikraft/issues/360#issuecomment-7121317938) | 2026-11-24 |
| Unikraft | GICv2 inter-processor interrupts go to the wrong CPU interface on some SoCs | [#1994](https://github.com/unikraft/unikraft/issues/1994) | 2026-11-24 |
| Unikraft | posix-tty crashes when no console is registered | [#1995](https://github.com/unikraft/unikraft/issues/1995) | 2026-11-24 |
| Unikraft | without `LIBUKBOOT_MAINTHREAD`, shutdown waits for itself | [#1996](https://github.com/unikraft/unikraft/issues/1996) | 2026-11-24 |
| Unikraft | an empty `bootargs` stops the boot | [#1997](https://github.com/unikraft/unikraft/issues/1997) | 2026-11-24 |
| Unikraft | PCI on arm64: BARs are placed wrongly or not assigned | [#1998](https://github.com/unikraft/unikraft/issues/1998) | 2026-11-24 |
| Unikraft | virtio-console: a missing Kconfig dependency, and output lost when the ring is full | [#1999](https://github.com/unikraft/unikraft/issues/1999) | 2026-11-24 |
| Unikraft | virtio-net accepts a feature the device did not offer and does not check `FEATURES_OK` | [#2000](https://github.com/unikraft/unikraft/issues/2000) | 2026-11-24 |
| Unikraft | ramfs does not zero the part a file grows by | [comment on PR #1975](https://github.com/unikraft/unikraft/pull/1975#issuecomment-7121318721) | 2026-11-24 |
| lib-lwip | the transmit path spins on a full queue without yielding | [#86](https://github.com/unikraft/lib-lwip/issues/86) | 2026-11-24 |
| lib-lwip | connections in TIME_WAIT are not bounded | [comment on PR #74](https://github.com/unikraft/lib-lwip/pull/74#issuecomment-7121318346) | 2026-11-24 |
| lwIP | `writev()` and `sendmsg()` with several vectors never set PSH on the last segment | [lib-lwip #87](https://github.com/unikraft/lib-lwip/issues/87), [lwIP bug #69096](https://savannah.nongnu.org/bugs/?69096) | 2026-11-24, 2026-12-20 |
| lwIP | default initial sequence numbers can go backwards on a reused port | [lwIP bug #69095](https://savannah.nongnu.org/bugs/?69095) | 2026-12-20 |
| lib-musl | the control block of threads not made by pthread is only partly initialised | [PR #101](https://github.com/unikraft/lib-musl/pull/101) | 2026-12-17 |
