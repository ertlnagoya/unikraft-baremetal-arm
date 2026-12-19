[English](README.md)

# rpi-vfs-port — ファイル操作の重さを 3 者で測る

nginx が要求ごとに行うファイル操作 (open・fstat・read・close・stat) と、何もしないシステムコール (getpid) の 1 回あたりの時間を、Linux ネイティブ・Unikraft KVM・Unikraft ベアメタルで測る (`vfsbench.c`)。結果と結論は [`../rpi-nginx-port/README.md`](../rpi-nginx-port/README.ja.md) §10、§12〜§16。

| ファイル | 中身 |
|---|---|
| `vfsbench.c` | 314 バイトのファイルを 1 階層と 5 階層 (`usr/local/nginx/html/index.html`) に置き、各操作を 10 万回ずつ繰り返す。5 階層では、同じファイルを別の fd で開いたままにした場合 (held) と、毎回別のディレクトリの名前を 2 回変えてから stat する場合、nginx が 1 要求で行う並び (stat・open・fstat・pread・close) も測る (2026-11-07)。最後に、作成・unlink・rename・rmdir の後に同じパスを引き直し、ファイルシステムの今の中身が返るかを検査する (`VFS: check`、失敗の数は `vfs_check_fails`)。使い終わった dentry のキャッシュ (§13〜§15) が古い dentry を返さないことを確かめるためのものである。ネイティブ用と Unikraft 用は同じソース。ベアメタルでは結果を RAM の上端に残して再起動する |
| `build.sh`、`build-native.sh` | Unikraft のイメージ (`qemu-virt`、`rpi`、ramfs。`-dcache` の付く defconfig は dentry のキャッシュを 64 個にする。キャッシュは 2026-11-08 から既定で 64 個だが、比べる基準として `qemu-virt`・`rpi`・`qemu-virt-9p` には 0 を明記した。`qemu-virt-dcache-devfs` は devfs を足し、マウントを外した後の検査も行う。`qemu-virt-9p`、`qemu-virt-dcache-9p`、`qemu-virt-dcache-9pc` は 9pfs の検査用) と、ネイティブ (glibc の静的リンク、`-O2 -mcpu=cortex-a72`) |
| `vfs-3way.sh` | ネイティブ (tmpfs の `/tmp` と ext4 のホーム)、KVM、ベアメタルを順に、`REPS` 回 (既定 3) 走らせる。`SUF=-dcache` で `-dcache` のイメージを使う。記録は `evidence/vfs3way<SUF>-<日時>.txt` |
| `vfs-9p.sh` | 9pfs の 3 つのイメージを Pi の KVM で走らせ、ホストの側で共有を変えたときに、ゲストが変化に気付くまでの時間と、9pfs の stat の時間を測る (`../rpi-nginx-port/README.md` §14)。記録は `evidence/vfs9p-<日時>.txt` |
