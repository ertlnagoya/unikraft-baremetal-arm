# Application ports

The Pi ports (`../rpi-<app>-port/`) build six applications as Unikraft libraries. What each of them
needs beyond the release tarball is here, one directory per application:

| Directory | Application | Kept here |
|---|---|---|
| `nginx-port/` | nginx 1.28.3 (BSD-2-Clause) | `Makefile.uk`, hand-written autoconf output, three modified source files, two source patches (already contained in those files), configuration and test pages |
| `redis-port/` | Redis 7.4.5 (RSALv2 or SSPLv1 since Redis 7.4; hiredis and the other bundled libraries BSD/MIT) | `Makefile.uk`, hand-written `release.h`, one source patch; no Redis source file. License: [NOTICE](redis-port/NOTICE.md) |
| `memcached-port/` | memcached 1.6.30 (BSD-3-Clause) and libevent 2.1.12 (BSD-3-Clause) | `Makefile.uk`, hand-written `config.h` and libevent configuration headers |
| `lighttpd-port/` | lighttpd 1.4.76 (BSD-3-Clause) | `Makefile.uk`, generated configuration parser and `config.h`, configuration and test pages |
| `haproxy-port/` | HAProxy 3.0.11 (GPL-2.0-or-later, some files LGPL-2.1) | `Makefile.uk`, glue headers, one source patch, configuration |
| `dnsmasq-port/` | dnsmasq 2.91 (GPL-2.0 or GPL-3.0) | `Makefile.uk`, shim headers, a netlink shim, two source patches |

`fetch-sources.sh` downloads the pinned release of each (`<app>-port/src/SOURCES.pin` has the version
and the sha256 of the tarball), applies the patches where the port keeps them as patches, and fills
`src/` without overwriting the files kept here. The Pi ports' `build.sh` reads these directories.

These ports were made for KVM before the work in this repository, and the Pi ports use their source
lists and flags unchanged, so that the comparison with native Linux builds the same code.
The files derived from an application carry that application's license.

Two texts name a stage of earlier work and have no meaning here: a line of the nginx test page
(`nginx-port/initrd/usr/local/nginx/html/index.html`, the same page as `../rpi-nginx-port/root/html/`) and the build
ID in `redis-port/src/release.h`. They are kept as they were in the measured images; another page would change
the number of bytes each benchmark request served.
