[English](README.md)

# rpi-lighttpd-port — lighttpd 1.4.76 を Raspberry Pi 5 のベアメタルで動かす

lighttpd 1.4.76 (HTTP サーバ) を、仮想化層なしで Pi 5 の Unikraft の上で動かす。ソースは [`../app-ports`](../app-ports/README.md) の `lighttpd-port` を変えずに使い、Ethernet は [`../rpi-net-port`](../rpi-net-port/README.ja.md) の RP1 のドライバを使う。作りは [`../rpi-redis-port`](../rpi-redis-port/README.ja.md) と同じで、そこから生成した。

- 最終更新: 2026-11-04
- 状態: ベアメタルと QEMU (Mac、HVF) で動く。同じ Pi 5 でネイティブ Linux・KVM と比べた (`../ARM_NATIVE_BENCHMARK.ja.md` §1.5・§2.3)

## 1. ファイル

| ファイル | 中身 |
|---|---|
| `liblighttpd/` | lighttpd-port の `Config.uk` から virtio・binary buddy・`-initrd` の select を外したもの。`Makefile.uk` は lighttpd-port のソースの一覧をそのまま読む |
| `Config.uk`、`Makefile.uk`、`runner.c` | `../rpi-redis-port` と同じ (ドライバの設定、ウォッチドッグ、結果の表、120 秒後の再起動)。`__wrap_main` はファームウェアの bootargs を `lighttpd -D -f /etc/lighttpd.conf` に置き換える |
| `defconfigs/rpi`、`qemu-virt` | Pi 5 のベアメタル (RP1 の Ethernet、DHCP、TLSF で起動時の 0 埋めなし) と QEMU/KVM。lighttpd-port の `initrd/` (設定と頁) をイメージに埋め込む |
| `build.sh` | `bash build.sh <defconfig>` で `build-artifacts/lighttpd_<defconfig>.img` を作る。アプリのソースが要る (`bash ../app-ports/fetch-sources.sh lighttpd`) |
| `run-baremetal.sh`、`lighttpd-client.sh` | tryboot し、応答するのを待って有線の客 (既定 `pi5b`) で確かめる。客の手順: curl で index.html と hello.txt を取り、wrk で 1 接続・8 接続 (keep-alive) と要求ごとに接続し直す形を 8 秒ずつ測る |
| `build-native.sh`、`run-native.sh`、`run-kvm.sh` | 比較のためのネイティブのビルド (`../rpi-baremetal-port/tools/build-native-port.sh`、`native/lighttpd`) と、Pi のネイティブ・KVM での実行 (客は同じ)。lighttpd は起動の途中で標準出力を /dev/null に向けるので、`runner.c` は main の前に標準出力の複製を取り、統計の行をそこに書く |
| `defconfigs/rpi-stats`、`qemu-virt-stats` | TLSF の使用量とピークを出す統計のビルド。`WAIT_EXIT=1 bash run-kvm.sh` でゲストが終わるまで待つと、最後の行が残る |

QEMU では、引数を `-append` でそのまま渡す (`--` を挟むと、それも引数として渡る)。

## 2. 結果

- Mac の QEMU で index.html と hello.txt が返った
- Pi 5 のベアメタル (`evidence/baremetal-20261104-0647.txt`、客は pi5b): 再起動の指示から約 22 秒で応答した。index.html (200、218 バイト) と hello.txt が正しく返った。1 接続 9,793 req/s、8 接続 91,715 req/s、接続し直し 4,774 req/s、エラーなし
- 3 者比較 (2026-11-04。速さは 3 回の平均、TLSF のピークは 1 回。`../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`・`apps3way-apps4-stats-20261104-0937.txt`。3 者ともパケットの処理まで 1 コア、core 910 MHz、起動から 180 秒後にそろえて測った (`../ARM_NATIVE_BENCHMARK.ja.md` §5.5)): 1 接続でネイティブ 5,763・KVM 4,557・ベアメタル 9,805 req/s、8 接続で 48,765・30,872・92,044、接続し直しで 3,378・2,356・4,976。アプリのメモリ (TLSF のピーク) は KVM 0.35 MiB・ベアメタル 0.29 MiB、ネイティブの常駐メモリのピークは 1.33 MiB。

## 3. まだしていないこと

- なし (`../ARM_NATIVE_BENCHMARK.ja.md` §7 に全体の残り)
