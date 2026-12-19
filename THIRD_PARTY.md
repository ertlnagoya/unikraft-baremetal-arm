# Third-party code and licenses

This repository does not contain copies of Unikraft, musl, lwIP or the applications. The build scripts fetch
them at pinned versions and apply the patches kept here. The patches are modifications of those projects and
are distributed under the license of the project they modify. Our own files are under the BSD 3-Clause
license in [LICENSE](LICENSE).

| Path | Modifies / derived from | License of the patched code |
|---|---|---|
| `rpi-baremetal-port/patches-unikraft/`, `mcu-m4-port/patches-unikraft/` | [Unikraft](https://github.com/unikraft/unikraft) v0.21.0 | BSD-3-Clause |
| `mcu-m4-port/patches-unikraft/01-arch-arm32-cortex-m4.diff` | contains Unikraft files whose headers name their original authors (kept unchanged) | BSD-3-Clause |
| `rpi-baremetal-port/patches-musl/`, `mcu-m4-port/patches-musl/` | [lib-musl](https://github.com/unikraft/lib-musl) (BSD-3-Clause) and musl (MIT) | BSD-3-Clause / MIT |
| `rpi-baremetal-port/patches-musl/0003-aarch64-aor-string.patch` | adds files from [Arm Optimized Routines](https://github.com/ARM-software/optimized-routines) v26.07 with their LICENSE | MIT OR Apache-2.0 WITH LLVM-exception |
| `rpi-baremetal-port/patches-lwip/` | [lib-lwip](https://github.com/unikraft/lib-lwip) and lwIP | BSD-3-Clause |
| `rpi-sqlite-port/patches-tlsf/` | [lib-tlsf](https://github.com/unikraft/lib-tlsf) glue (BSD-3-Clause) | BSD-3-Clause. TLSF 2.4.6 itself (GPL/LGPL) is downloaded when the work directory is prepared (or at build time) and not shipped; images built with it carry its terms if distributed |
| `rpi-baremetal-port/tfa/` | [Trusted Firmware-A](https://github.com/ARM-software/arm-trusted-firmware) | BSD-3-Clause |
| `rpi-baremetal-port/dtb/rpi5-on-raspi4b.dts` | the device tree that the Raspberry Pi 5 firmware passes at boot, with identifiers zeroed and three changes (see its header) | derived from the Raspberry Pi Linux device trees (GPL-2.0 or GPL-2.0/MIT, per source file) |
| `rpi-baremetal-port/dtb/bcm2711-rpi-4-b.dtb` | binary from the Raspberry Pi firmware distribution | GPL-2.0 (source in raspberrypi/linux). Not in this repository; [`dtb/README.md`](rpi-baremetal-port/dtb/README.md) says how to get it |
| Application ports (`app-ports/`, `rpi-*-port/lib*/`) | nginx (BSD-2-Clause), Redis 7.4.5 (RSALv2 or SSPLv1, the license of Redis since 7.4; its bundled hiredis, Lua and others BSD/MIT), memcached (BSD-3-Clause), lighttpd (BSD-3-Clause), HAProxy (GPL-2.0+/LGPL-2.1), dnsmasq (GPL-2.0/3.0), SQLite (public domain) | `app-ports/` keeps the source lists, hand-written configuration headers, a few modified source files, glue and patches; these carry the application's license. The rest of each application is downloaded at build time by `app-ports/fetch-sources.sh` (SQLite: `rpi-sqlite-port/fetch-sources.sh`), with pinned sha256. Redis: no source file is kept, only a patch; see [NOTICE](app-ports/redis-port/NOTICE.md) |
