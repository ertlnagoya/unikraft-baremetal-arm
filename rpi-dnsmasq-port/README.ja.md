[English](README.md)

# rpi-dnsmasq-port — dnsmasq 2.91 を Raspberry Pi 5 のベアメタルで動かす

dnsmasq 2.91 (DNS の転送・応答) を、仮想化層なしで Pi 5 の Unikraft の上で動かす。ソースは [`../app-ports`](../app-ports/README.md) の `dnsmasq-port` を変えずに使い、Ethernet は [`../rpi-net-port`](../rpi-net-port/README.ja.md) の RP1 のドライバを使う。作りは [`../rpi-redis-port`](../rpi-redis-port/README.ja.md) と同じで、そこから生成した。

- 最終更新: 2026-11-04
- 状態: ベアメタルと QEMU (Mac、HVF) で動く。同じ Pi 5 でネイティブ Linux・KVM と比べた (`../ARM_NATIVE_BENCHMARK.ja.md` §1.5・§2.3)

## 1. ファイル

| ファイル | 中身 |
|---|---|
| `libdnsmasq/` | dnsmasq-port の `Config.uk` から virtio・binary buddy・`-initrd` の select を外したもの。`Makefile.uk` は dnsmasq-port のソースの一覧をそのまま読む |
| `Config.uk`、`Makefile.uk`、`runner.c` | `../rpi-redis-port` と同じ (ドライバの設定、ウォッチドッグ、結果の表、120 秒後の再起動)。`__wrap_main` はファームウェアの bootargs を `dnsmasq --no-daemon --log-facility=- --no-resolv --no-hosts --bind-interfaces --listen-address=0.0.0.0 --address=/test.unikraft/192.0.2.1 --local=/nx.test/` に置き換える |
| `defconfigs/rpi`、`qemu-virt` | Pi 5 のベアメタル (RP1 の Ethernet、DHCP、TLSF で起動時の 0 埋めなし) と QEMU/KVM。ファイルは要らない |
| `build.sh` | `bash build.sh <defconfig>` で `build-artifacts/dnsmasq_<defconfig>.img` を作る。アプリのソースが要る (`bash ../app-ports/fetch-sources.sh dnsmasq`) |
| `run-baremetal.sh`、`dnsmasq-client.sh` | tryboot し、応答するのを待って有線の客 (既定 `pi5b`) で確かめる。客の手順: python3 で (客に dig が無いので `../rpi-baremetal-port/tools/dnsq.py`) test.unikraft と nx.test を引き、test.unikraft を 2,000 回 1 回ずつ引く |
| `build-native.sh`、`run-native.sh`、`run-kvm.sh` | 比較のためのネイティブのビルド (`../rpi-baremetal-port/tools/build-native-port.sh`、`native/dnsmasq`) と、Pi のネイティブ・KVM での実行 (客は同じ)。ネイティブは、lwIP のインタフェースの一覧を読む `shim/netlink_shim.c` の代わりに upstream の `netlink.c` を使い、`native-shim.c` が `uk_netif_indextoname()` を `if_indextoname()` で与える |
| `defconfigs/rpi-stats`、`qemu-virt-stats` | TLSF の使用量とピークを出す統計のビルド。`WAIT_EXIT=1 bash run-kvm.sh` でゲストが終わるまで待つと、最後の行が残る |

QEMU では、引数を `-append` でそのまま渡す (`--` を挟むと、それも引数として渡る)。

## 2. 結果

- Mac の QEMU で test.unikraft と nx.test が正しく返った
- Pi 5 のベアメタル (`evidence/baremetal-20261104-0655.txt`、客は pi5b): 再起動の指示から約 32 秒で応答した。test.unikraft は 192.0.2.1、nx.test は NXDOMAIN (rcode 3) が返った。1 回ずつで 10,443 問い合わせ/秒
- 3 者比較 (2026-11-04。速さは 3 回の平均、TLSF のピークは 1 回。`../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`・`apps3way-apps4-stats-20261104-0937.txt`。3 者ともパケットの処理まで 1 コア、core 910 MHz、起動から 180 秒後にそろえて測った (`../ARM_NATIVE_BENCHMARK.ja.md` §5.5)): 1 回ずつの問い合わせで、ネイティブ 5,992・KVM 4,734・ベアメタル 10,495 問い合わせ/秒。アプリのメモリ (TLSF のピーク) は KVM・ベアメタルとも 0.26 MiB、ネイティブの常駐メモリのピークは 1.17 MiB。

## 3. まだしていないこと

- なし (`../ARM_NATIVE_BENCHMARK.ja.md` §7 に全体の残り)
