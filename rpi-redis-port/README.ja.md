[English](README.md)

# rpi-redis-port — Redis を Raspberry Pi 5 のベアメタルで動かす

redis-server (Redis 7.4.5、[`../app-ports`](../app-ports/README.md) の `redis-port`) を、仮想化層なしで Pi 5 の Unikraft の上で動かす。Ethernet は [`../rpi-net-port`](../rpi-net-port/README.ja.md) の RP1 のドライバを使う。作りは [`../rpi-nginx-port`](../rpi-nginx-port/README.ja.md) と同じである。

- 最終更新: 2026-11-03
- 状態: ベアメタルと QEMU (Mac、HVF) で動く。2026-11-04 にネイティブ Linux (同じソース、`build-native.sh`・`run-native.sh`)・KVM (`run-kvm.sh`) と比べた: [`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §1.4・§2.2。3 者ともパケットの処理まで 1 コア、core 910 MHz、起動から 180 秒後にそろえて測った (`../ARM_NATIVE_BENCHMARK.ja.md` §5.5)。GET は 1 接続でネイティブ 6,173・KVM 4,633・ベアメタル 10,640 req/s、8 接続で 42,260・30,698・84,627 req/s

## 1. ファイル

| ファイル | 中身 |
|---|---|
| `libredis/` | redis-port の `Config.uk` から virtio と binary buddy の select を外したもの。`Makefile.uk` は redis-port のソースの一覧をそのまま読む |
| `Config.uk`、`Makefile.uk` | ベアメタルのドライバの設定 (`../rpi-nginx-port` の同じ名前の項目の写し) と runner |
| `runner.c` | `../rpi-nginx-port` の runner のスレッド (ウォッチドッグ、結果の表、120 秒後の再起動)。`__wrap_main` は、ファームウェアの bootargs を、redis-port が KVM で使うサーバの引数に置き換える。永続化を切るので `fork()` は呼ばれない |
| `defconfigs/rpi` | Pi 5 のベアメタル (RP1 の Ethernet を割込みで、DHCP、TLSF で起動時の 0 埋めなし) |
| `defconfigs/qemu-virt`、`qemu-virt-buddy` | QEMU/KVM (virtio-net-pci)。TLSF の版と binary buddy の版 |
| `build.sh` | `bash build.sh <defconfig>` で `build-artifacts/redis_<defconfig>.img` を作る (Docker、`uk-build:trixie`) |
| `run-baremetal.sh` | tryboot し、`PING` に答えるのを待って有線の客 (既定 `pi5b`) で `redis-client.sh` を走らせ、結果の表を読む |
| `build-native.sh`、`run-native.sh` | ネイティブの側: 同じソースと Redis のフラグ (redis-port の Makefile.uk から取る) を glibc の静的リンク・libc の malloc でビルドし、同じサーバの引数で 1 コアで走らせる (`RESOURCE=1` でメモリと CPU 時間も記録する) |
| `run-kvm.sh` | KVM の側 (macvtap + vhost-net、rpi-nginx-port の写し) |
| `defconfigs/rpi-stats`、`qemu-virt-stats` | TLSF 自身のメモリの統計 (`APPRPIREDIS_TLSFSTATS`) |
| `redis-client.sh` | redis-cli での確認、redis-benchmark (1 接続、8 接続、16 個ずつのパイプライン)、`INFO memory` |

客の redis-tools は Debian 13 の 8.0.2 で、`pi5b` の `~/redis-bin` にインストールせずに展開した (`apt-get download redis-tools libjemalloc2 liblzf1` の後に `dpkg-deb -x`)。

## 2. 結果 (2026-11-03)

**Mac の QEMU (HVF、slirp、`-m 128M`)。** `PING`、`SET`・`GET`、`INCR`、`INFO` は正しく答えた。redis-benchmark は 6 接続までは通り、8 接続にすると最初の応答の前にすべての接続がサーバから切られる。binary buddy の版 (`qemu-virt-buddy`) でも同じで、Pi の実際のネットワーク (下) では起きないので、割り当て器ではなく slirp の経路で起きている。原因は分かっていない。

**Pi 5 のベアメタル** (`evidence/baremetal-20261103-0603.txt`、1 回、客は `pi5b`、往復 約 0.11 ms):

| 測定 | 毎秒の要求の数 | p50 | p99 |
|---|---|---|---|
| 1 接続、PING_INLINE・SET・GET | 10,593〜10,695 | 0.095 ms | 0.095 ms |
| 8 接続、PING_INLINE・SET・GET | 84,246〜86,881 | 0.079 ms | 0.103 ms |
| 8 接続、16 個ずつのパイプライン、SET・GET | 609,756・684,931 | 0.199・0.167 ms | 0.271・0.239 ms |

再起動の指示から約 38 秒で `PING` に答えた。ドライバが数えた受けの取りこぼしは 0 (`gem_rx_dropped=0`)。`INFO memory` の `used_memory` は 1.0 MB、ピークは 1.2 MB だった。

## 3. まだしていないこと

- slirp で 8 接続にすると切られる件
