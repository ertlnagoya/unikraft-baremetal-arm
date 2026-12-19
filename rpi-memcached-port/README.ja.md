[English](README.md)

# rpi-memcached-port — memcached 1.6.30 を Raspberry Pi 5 のベアメタルで動かす

memcached 1.6.30 (キャッシュサーバ) を、仮想化層なしで Pi 5 の Unikraft の上で動かす。ソースは [`../app-ports`](../app-ports/README.md) の `memcached-port` を変えずに使い、Ethernet は [`../rpi-net-port`](../rpi-net-port/README.ja.md) の RP1 のドライバを使う。作りは [`../rpi-redis-port`](../rpi-redis-port/README.ja.md) と同じで、そこから生成した。

- 最終更新: 2026-11-04
- 状態: ベアメタルと QEMU (Mac、HVF) で動く。同じ Pi 5 でネイティブ Linux・KVM と比べた (`../ARM_NATIVE_BENCHMARK.ja.md` §1.5・§2.3)

## 1. ファイル

| ファイル | 中身 |
|---|---|
| `libmemcached/` | memcached-port の `Config.uk` から virtio・binary buddy・`-initrd` の select を外したもの。`Makefile.uk` は memcached-port のソースの一覧をそのまま読む |
| `Config.uk`、`Makefile.uk`、`runner.c` | `../rpi-redis-port` と同じ (ドライバの設定、ウォッチドッグ、結果の表、120 秒後の再起動)。`__wrap_main` はファームウェアの bootargs を `memcached -p 11211 -U 0 -m 64 -t 1` に置き換える |
| `defconfigs/rpi`、`qemu-virt` | Pi 5 のベアメタル (RP1 の Ethernet、DHCP、TLSF で起動時の 0 埋めなし) と QEMU/KVM。ファイルは要らない (ルートは空の ramfs) |
| `build.sh` | `bash build.sh <defconfig>` で `build-artifacts/memcached_<defconfig>.img` を作る。アプリのソースが要る (`bash ../app-ports/fetch-sources.sh memcached`) |
| `run-baremetal.sh`、`memcached-client.sh` | tryboot し、応答するのを待って有線の客 (既定 `pi5b`) で確かめる。客の手順: python3 だけで、テキストのプロトコルの set・get・delete の答えを確かめ、1 つのキーの get を 1 接続と 8 接続 (8 プロセス) で 5 秒ずつ繰り返す |
| `build-native.sh`、`run-native.sh`、`run-kvm.sh` | 比較のためのネイティブのビルド (`../rpi-baremetal-port/tools/build-native-port.sh`、`native/memcached`) と、Pi のネイティブ・KVM での実行 (客は同じ)。ネイティブは libevent の `arc4random_buf` を glibc と二重に定義しないようにしてビルドする |
| `defconfigs/rpi-stats`、`qemu-virt-stats` | TLSF の使用量とピークを出す統計のビルド。`WAIT_EXIT=1 bash run-kvm.sh` でゲストが終わるまで待つと、最後の行が残る |
| `defconfigs/rpi-epoll`、`qemu-virt-epoll`、`epoll-compare.sh` | libevent に poll の代わりに epoll を使わせる版 (`APPRPIMEMCACHED_EPOLL`、ネイティブは `EPOLL=1 bash build-native.sh` で `native/memcached-epoll`、`BIN=native/memcached-epoll bash run-native.sh`) と、poll の版と 3 者で交互に測るスクリプト (`../ARM_NATIVE_BENCHMARK.ja.md` §1.6) |
| `defconfigs/rpi-busy`、`rpi-epoll-busy`、`busy-run.sh` | ベアメタルで、CPU が idle のスレッド以外を走っていた時間を 1 秒ごとに数え、最も忙しかった 1 秒の値とスレッドごとの時間を結果の表に残す版 (`APPRPIMEMCACHED_BUSY`) と、それを測るスクリプト |
| `defconfigs/rpi-lat`、`rpi-epoll-lat` | `rpi-busy`・`rpi-epoll-busy` に、ドライバの中で 1 要求の時間の内訳を数える仕組み (`../rpi-net-port` の `APPRPINET_RP1GEM_LAT`) を足した版。`IMGS=... bash busy-run.sh` で測る |
| `memcached-client.sh` の `CAPTURE=1`・`CLOAD=1` (測る部分を C の客で行う)、`native-idle.sh`、`native-napi.sh` | 客の側でパケットを拾い、往復をサーバとネットワークの側と客の中に分ける (run スクリプトに `CAPTURE=1` を付ける)。ネイティブで割込みの置き方と CPU の休み方を変える (`run-native.sh` の `SPIN=`)、Pi OS の受信の設定 (`rx-usecs` など) を測る間だけ変える (`../ARM_NATIVE_BENCHMARK.ja.md` §1.6) |
| `kvm-local.sh`、`kvm-local-pi.sh`、`memcached-load.py` | 8 接続の切り分け (`../ARM_NATIVE_BENCHMARK.ja.md` §1.6)。KVM のゲストを Pi の上の専用の tap につなぎ、客を Pi 自身のコア 2・3 で走らせて、QEMU 全体をコア 1 に置く形、vCPU だけをコア 1 に置く形、ネイティブ (ループバック) を測る。Pi のほかに機械は要らない |

QEMU では、引数を `-append` でそのまま渡す (`--` を挟むと、それも引数として渡る)。

## 2. 結果

- Mac の QEMU (HVF、slirp) で、set・get・version が正しく答えた
- Pi 5 のベアメタル (`evidence/baremetal-20261103-1443.txt`、客は pi5b): 再起動の指示から約 22 秒で応答した。set・get・delete が正しく答えた。get は 1 接続で 8,841 req/s、8 接続で 50,594 req/s。客が python3 なので、この値は客の側で頭打ちになっている可能性がある
- 3 者比較 (2026-11-04。速さは 3 回の平均、TLSF のピークは 1 回。`../rpi-baremetal-port/evidence/apps3way-apps4-20261104-1640.txt`・`apps3way-apps4-stats-20261104-0937.txt`。3 者ともパケットの処理まで 1 コア、core 910 MHz、起動から 180 秒後にそろえて測った (`../ARM_NATIVE_BENCHMARK.ja.md` §5.5)): get は 1 接続でネイティブ 6,294・KVM 4,262・ベアメタル 9,102 req/s、8 接続で 47,857・27,175・51,376 req/s。条件をそろえる前の回 (`apps3way-apps4-20261104-0833.txt`) では、8 接続だけ Unikraft の 2 つがネイティブより遅かった (82,332・28,926・47,906 req/s)。主な原因は、パケットの処理に使えるコアの数の違いだった。ネイティブは Ethernet の割込みの処理をコア 0 で行い、KVM は vhost のスレッドまでコア 1 に置いていた。KVM で vCPU だけをコア 1 に置くと 8 接続は 1.66 倍になった (`evidence/kvm-local-20261104-1322.txt`、`../ARM_NATIVE_BENCHMARK.ja.md` §1.6)。アプリのメモリ (TLSF のピーク) は KVM 3.90 MiB・ベアメタル 3.86 MiB、ネイティブの常駐メモリのピークは 2.94 MiB

## 3. まだしていないこと

- 8 接続でベアメタルの比 (ネイティブの 1.07 倍) が lighttpd (1.89 倍) より小さいのは、2026-11-04 夜に切り分けた。ベアメタルの CPU は 8 接続でも約 4 割しか働いておらず (`evidence/busy-20261104-2044.txt`)、ネイティブも CPU を使い切っていなかった。速さは 1 つの要求の往復の時間で決まっている。libevent を epoll にすると、ベアメタルの 8 接続は +6.0% だった (`evidence/epoll-compare-20261104-2008.txt`)。ベアメタルで 8 接続にすると往復が約 50 µs 延びる分の大部分は、客 (python の 8 プロセスが 4 コアを取り合う) の中で生じていた。サーバの中の延びは約 8 µs だった (`evidence/busy-20261104-2211.txt`、`evidence/capture-20261104.txt`)
- ネイティブは Pi OS の既定で受信の割込みを最大 49 µs まとめていた。まとめを 8 µs にすると、ネイティブの 1 接続は約 1.5 倍、割込みをサーバと同じコアに置いた 8 接続は 1.59 倍になった (`evidence/native-napi-20261104-2242.txt`)。2026-11-05 にまとめを 1 µs にそろえて 3 者を測り直すと、ネイティブは 1 接続 10,027・8 接続 87,721 req/s、ベアメタルの比は 0.91 倍・0.59 倍、KVM は 0.57 倍・0.34 倍になった (`../ARM_NATIVE_BENCHMARK.ja.md` §1.7)。8 接続のベアメタルの 0.59 倍では、ベアメタルの返事が客に 8 つまとまって届く (`evidence/c8-groups-20261105.txt`、`capture-groups.py`)。朝はこれを客の受信の割込みのまとめ (49 µs) で説明したが、客のまとめを 1 µs にしても比は 0.58〜0.67 倍のままだった (`client-coal.sh`)。INTMOD を 1 単位にしても変わらなかった (`defconfigs/rpi-intmod1`、`intmod-ab.sh`、`evidence/c8-hold-20261105.txt`)。ドライバの中でフレームごとの時刻を残すと (`defconfigs/rpi-trace`、`trace-run.sh`、`trace-analyze.py`)、サーバは要求をほぼ 1 つずつ取り出し、約 6 µs で 1 つずつ返していた。客の記録と突き合わせると (`trace-align.py`、ネイティブは `native-trace.sh`)、ベアメタルの往復は GEM に渡した後、客のカーネルが受け取るまでで 55〜63 µs 延び、客の中の時間も長い (`evidence/trace-20261105.txt`)。0.59 倍は python の客の受け取り方で決まっている。GEM の AXI の最大パイプライン (AMP) を Linux の値にすると (`defconfigs/rpi-amp`、`CONFIG_APPRPINET_RP1GEM_AMP`)、1 接続は 1.5〜6.6%、8 接続は 2% 速くなった (`evidence/amp-20261105.txt`)。C の客 (`memcached-client.sh` の `CLOAD=1`) で測ると、ベアメタルの 8 接続は約 66,000 req/s、比は 0.70〜0.84 倍で、python の客は 0.59 倍の一部しか説明しない。ネイティブにも割込みとドライバの送信の時刻を取らせて同じ点で比べると (`native-trace.sh` の `FTRACE=1`、`trace-align.py --at-irq`)、1 接続でサーバの中はベアメタルが 11 µs 短く、サーバの外 (Pi の側の線から割込みまでと、NIC に渡してから線に出るまで) が 18 µs 長い。8 接続の速さもこの往復の長さで決まる (`evidence/cclient-20261105.txt`)。GEM の時刻印 (`defconfigs/rpi-trace-hwts`、`hwts-align.py`) と客の NIC の時刻印 (`memcached-client.sh` の `HWTS=1`、`client-coal.sh` の `CLI_TX=`) で分けると、この 18 µs は Pi の側ではなく、客の NIC から客のカーネルまでにあった。線の上の往復はベアメタルが 14 µs 速い (`evidence/hwts-20261105.txt`)。客の受信を ftrace で追うと (`CFTRACE=1`、`client-irq.py`)、客の GRO がベアメタルの返事を 20 µs 抱えていた。lwIP が複数の iovec の `sendmsg` の最後に PSH を付けていなかったためで、直すと (`../rpi-baremetal-port/patches-lwip/0005-writev-psh.patch`、`defconfigs/rpi-amp-psh`)、客を Pi OS の設定のままで 1 接続 1.15〜1.17 倍、8 接続 1.45〜1.55 倍になった (`evidence/psh-20261106.txt`)。2026-11-06 から、この直しは lwIP を使う全アプリの既定である。同じ日に AMP も全アプリの既定 (0x00010808) にした。7 本の 3 者比較をやり直すと、memcached のベアメタルは 1 接続 11,634・8 接続 104,236 req/s で、Pi から大量に送った後のネイティブ (9,990・87,800) の 1.16 倍・1.19 倍、KVM は 0.68 倍・0.41 倍だった (`../ARM_NATIVE_BENCHMARK.ja.md` §1.7「AMP を既定にして 3 者比較をやり直した」。起動の直後のネイティブは 8 接続が低い)
