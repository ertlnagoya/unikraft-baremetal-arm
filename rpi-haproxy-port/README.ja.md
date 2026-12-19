[English](README.md)

# rpi-haproxy-port — HAProxy 3.0.11 を Raspberry Pi 5 のベアメタルで動かす

HAProxy 3.0.11 (HTTP の負荷分散・プロキシ) を、仮想化層なしで Pi 5 の Unikraft の上で動かす。ソースは [`../app-ports`](../app-ports/README.md) の `haproxy-port` を変えずに使い、Ethernet は [`../rpi-net-port`](../rpi-net-port/README.ja.md) の RP1 のドライバを使う。作りは [`../rpi-redis-port`](../rpi-redis-port/README.ja.md) と同じで、そこから生成した。

- 最終更新: 2026-11-04
- 状態: ベアメタルと QEMU (Mac、HVF) で動く。同じ Pi 5 でネイティブ Linux・KVM と比べた (`../ARM_NATIVE_BENCHMARK.ja.md` §1.5・§2.3)

## 1. ファイル

| ファイル | 中身 |
|---|---|
| `libhaproxy/` | haproxy-port の `Config.uk` から virtio・binary buddy・`-initrd` の select を外したもの。`Makefile.uk` は haproxy-port のソースの一覧をそのまま読む |
| `Config.uk`、`Makefile.uk`、`runner.c` | `../rpi-redis-port` と同じ (ドライバの設定、ウォッチドッグ、結果の表、120 秒後の再起動)。`__wrap_main` はファームウェアの bootargs を `haproxy -f /etc/haproxy.cfg -db` に置き換える |
| `defconfigs/rpi`、`qemu-virt` | Pi 5 のベアメタル (RP1 の Ethernet、DHCP、TLSF で起動時の 0 埋めなし) と QEMU/KVM。haproxy-port の `initrd/` に、`root-lan/etc/haproxy.cfg` (後ろのサーバを LAN の pi5b:9000 にしたもの) を重ねて埋め込む |
| `build.sh` | `bash build.sh <defconfig>` で `build-artifacts/haproxy_<defconfig>.img` を作る。アプリのソースが要る (`bash ../app-ports/fetch-sources.sh haproxy`) |
| `run-baremetal.sh`、`haproxy-client.sh` | tryboot し、応答するのを待って有線の客 (既定 `pi5b`) で確かめる。客の手順: 客の機械で後ろのサーバ (python3 の http.server、9000 番) を立て、HAProxy を通した頁を curl で取り、wrk で 1 接続・8 接続を測り、後ろのサーバを直接測る。各 wrk の前後で客の機械の listen の溢れを記録する。`BACKLOG=<n>` で後ろのサーバの待ち行列を n にする (§4、run-*.sh が客に渡す) |
| `build-native.sh`、`run-native.sh`、`run-kvm.sh` | 比較のためのネイティブのビルド (`../rpi-baremetal-port/tools/build-native-port.sh`、`native/haproxy`) と、Pi のネイティブ・KVM での実行 (客は同じ) |
| `defconfigs/rpi-stats`、`qemu-virt-stats` | TLSF の使用量とピークを出す統計のビルド。`WAIT_EXIT=1 bash run-kvm.sh` でゲストが終わるまで待つと、最後の行が残る |

QEMU では、引数を `-append` でそのまま渡す (`--` を挟むと、それも引数として渡る)。

## 2. 結果

- Mac の QEMU で、Mac の上の後ろのサーバの頁が HAProxy を通して返った
- Pi 5 のベアメタル (`evidence/baremetal-20261104-0712.txt`、客は pi5b): 再起動の指示から約 24 秒で応答した。HAProxy を通して後ろのサーバの頁が返った。HAProxy を通して 1 接続 1,688 req/s、8 接続 2,622 req/s、後ろのサーバを直接 8 接続で 2,934 req/s で、速さは後ろの python3 で決まっている。HAProxy を通した 8 接続の p99 は 2.68 秒だった。原因は後ろのサーバの listen の待ち行列の溢れである (§4)
- 最初の 2 回 (`0649`・`0703`) は、応答を待つ確かめを HTTP の 200 にしていたため通らなかった。後ろのサーバは客の手順の中で立てるので、それまで HAProxy は後ろのサーバを数秒試してから 503 を返す。確かめを TCP の接続に替えた
- 3 者比較 (2026-11-04。速さは 3 回の平均、TLSF のピークは 1 回。`../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`・`apps3way-apps4-stats-20261104-0937.txt`。3 者ともパケットの処理まで 1 コア、core 910 MHz、起動から 180 秒後にそろえて測った (`../ARM_NATIVE_BENCHMARK.ja.md` §5.5)): HAProxy を通して 1 接続でネイティブ 1,325・KVM 1,092・ベアメタル 1,938 req/s。8 接続は 3 者とも約 3,000 req/s で、後ろの python3 のサーバで決まる。アプリのメモリ (TLSF のピーク) は KVM 2.27 MiB・ベアメタル 2.21 MiB、ネイティブの常駐メモリのピークは 4.16 MiB。

## 3. まだしていないこと

- なし (`../ARM_NATIVE_BENCHMARK.ja.md` §7 に全体の残り)

## 4. 8 接続の遅延の裾 (2026-11-07)

**目的。** HAProxy を通した 8 接続では、3 者とも速さは同じ (約 3,100 req/s) だが、p99 はネイティブ 894 ms、ベアメタル 2,580 ms、KVM 3.8 ms と大きく違った (`../ARM_NATIVE_BENCHMARK.ja.md` §1.7 の 3 者比較)。この裾がどこから来るかを明らかにする。

**見込み。** 後ろのサーバ (python3 の `http.server`) は、HTTP/1.0 で返事ごとに接続を閉じる。そのため HAProxy は要求ごとに後ろへ新しく接続を張る。`http.server` の listen の待ち行列は socketserver の既定の 5 である。接続が次々に来ると待ち行列が溢れ、捨てられた SYN は HAProxy の側の再送を待つ。最初の再送までの時間は、Linux が 1 秒、lwIP が 3 秒 (`tcp.c` の `pcb->rto = 3000 / TCP_SLOW_INTERVAL`) で、ネイティブとベアメタルの p99 の違いと合う。

**手段。** `haproxy-client.sh` で、客の機械 (後ろのサーバのある pi5b) の listen の溢れ (`nstat` の `TcpExtListenOverflows`、`TcpExtListenDrops`) を、各 wrk の前後で記録するようにした。`BACKLOG=<n>` で、後ろのサーバの待ち行列を n にして立てられるようにした。ネイティブ・KVM・ベアメタルを、待ち行列 5 (既定) と 128 で 1 回ずつ測った。客の道具はコア 1〜3 に固定した (`evidence/native-20261107-1635.txt`・`kvm-20261107-1636.txt`・`baremetal-20261107-1636.txt`、128 は `-1639`・`-1640`・`-1640`)。

**結果** (HAProxy を通した 8 接続):

| | 待ち行列 5: req/s | p99 | 溢れ | 待ち行列 128: req/s | p99 | 溢れ |
|---|---|---|---|---|---|---|
| ネイティブ | 3,188 | 877 ms | 22 回 | 3,075 | 3.81 ms | 0 回 |
| KVM | 3,009 | 4.07 ms | 1 回 | 3,041 | 3.95 ms | 0 回 |
| ベアメタル | 3,081 | 2,550 ms | 6 回 | 3,056 | 3.88 ms | 0 回 |

**結論。**
- **8 接続の遅延の裾は、後ろのサーバの listen の待ち行列が溢れて SYN が捨てられ、HAProxy がその SYN を再送するまで待つことで生じていた。** 待ち行列を 128 にすると、3 者とも溢れは 0 回になり、p99 は 3.8〜4.0 ms にそろった。表の「溢れ」と「p99」の列から言える
- 裾の長さの違いは、SYN の最初の再送までの時間 (Linux 1 秒、lwIP 3 秒) の違いである。HAProxy の側の処理の速さの違いではない
- KVM で裾が出なかったのは、溢れがほとんど起きなかった (1 回) ためである。なぜ KVM では溢れにくいかは確かめていない
- 速さ (req/s) は待ち行列を広げても変わらず、後ろのサーバで決まっている。これまでの 3 者比較の速さの値は、そのまま使える
