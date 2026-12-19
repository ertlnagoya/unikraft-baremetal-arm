[日本語](README.ja.md)

# rpi-vfs-port — the cost of file calls, three ways

Times the file calls nginx makes per request (open, fstat, read, close, stat) and a call that does nothing (getpid) on Linux native, Unikraft KVM and Unikraft bare metal (`vfsbench.c`). Results and conclusions are in [`../rpi-nginx-port/README.md`](../rpi-nginx-port/README.md) §10 and §12–§16.

| File | What it is |
|---|---|
| `vfsbench.c` | places a 314-byte file at depth 1 and at depth 5 (`usr/local/nginx/html/index.html`) and repeats each call 100,000 times. At depth 5 it also measures with the same file held open by another descriptor (held), with another directory renamed twice before each stat, and nginx's per-request sequence (stat, open, fstat, pread, close) (2026-11-07). At the end it looks up the same paths again after create, unlink, rename and rmdir and checks that what the file system now holds comes back (`VFS: check`, the number of failures in `vfs_check_fails`), to make sure the cache of unused dentries (§13–§15) does not return a stale one. One source for native and Unikraft; on bare metal it leaves the results at the top of RAM and reboots |
| `build.sh`, `build-native.sh` | the Unikraft images (`qemu-virt`, `rpi`, ramfs; the defconfigs ending in `-dcache` keep 64 unused dentries cached; the cache is 64 by default from 2026-11-08, but `qemu-virt`, `rpi` and `qemu-virt-9p` set 0 as the baseline for comparison; `qemu-virt-dcache-devfs` adds devfs and also checks after an unmount; `qemu-virt-9p`, `qemu-virt-dcache-9p` and `qemu-virt-dcache-9pc` are for the 9pfs check) and the native build (glibc, statically linked, `-O2 -mcpu=cortex-a72`) |
| `vfs-3way.sh` | runs native (tmpfs `/tmp` and the ext4 home), KVM and bare metal in turn, `REPS` times (default 3). `SUF=-dcache` uses the `-dcache` images. Records in `evidence/vfs3way<SUF>-<datetime>.txt` |
| `vfs-9p.sh` | runs the three 9pfs images on the Pi's KVM and measures how long the guest takes to see a share changed on the host, and the time of a 9pfs stat (`../rpi-nginx-port/README.md` §14). Records in `evidence/vfs9p-<datetime>.txt` |
