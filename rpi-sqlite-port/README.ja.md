[English](README.md)

# rpi-sqlite-port — SQLite (speedtest1) を Raspberry Pi 5 のベアメタルで (P2)

- 作成日: 2026-10-23
- 位置づけ: P2。P1 ([`rpi-baremetal-port/`](../rpi-baremetal-port/README.ja.md)) の上で実アプリを動かし、同じ Pi 5 の Linux と仮想化抜きで比べる
- 状態: **Pi 5 実機 (pi5) でベアメタル実行に成功した。同じ機体でネイティブ・KVM・Firecracker と比べた (§3.4・§3.5)。ベアメタルは 2026-10-24 に、結果を RAM に残して再起動後に Linux から読む方法で直接測った ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md))。§3.3 と §3.4 の戻りの時刻からの見積もりは、それで置き換わった。Mac の Virtualization.framework 版 (M1) もあり、virtio console に出力する (§3.6)**

## 1. 何を動かすか

SQLite のベンチマークを、どの実行環境でも同じ作り方で動かす。
- SQLite 3.46.1 の amalgamation と、公式のベンチマーク `speedtest1`
- 定義は同じ `-D` 群 + `SQLITE_THREADSAFE=0`

`--memdb` で走らせるので、ネットワークもファイルシステムも通らない。比較は speedtest1 自身が出す `TOTAL` で行う。ベアメタルは `TOTAL` を外から取れないので、main 全体の時間 (`st_main_ns`、RAM 経由) を使う。

このポートに固有なのは次の 3 点である。
- **実行環境。** Unikraft を仮想化層なしで Pi 5 に直接載せる (`KVM_VMM_RPI`)
- **`main_wrap.c` で main を包む。** speedtest1 の引数は、argv のうち `--` で始まる最初の語から後とする。Pi のファームウェアが Linux 向けの語 (`reboot=w` など) を前に付けてくるので、それを読み飛ばすためで、該当が無ければ `CONFIG_APPRPISQLITE_DEFAULT_ARGS` を使う。終わったら `P2: done rc=… wall=… ms` を出し、実機用のイメージなら、成功したとき (rc == 0) だけ PSCI で再起動する。ukboot は main が返ると停止し、Pi 5 では電源が落ちて戻らないので、UART が無くても「自力で戻った = speedtest1 が成功した」と読める
- **CPU 指定。** `-mcpu=cortex-a72` (Pi 4 と Pi 5 の共通部分) でビルドする。比較のネイティブ版も同じ指定にした

Unikraft の木は `rpi-baremetal-port/workdir` (差分 01〜20 入り) を共用し、lib-musl も同じ場所に置く。差分 10 (`posix-process` の `shutdown.c` が `uk/config.h` より前に `CONFIG_` を見てビルドできない) は、このアプリを組んで初めて要った。

## 2. 使い方

```bash
cd ../rpi-baremetal-port && bash setup-workdir.sh   # 初回のみ (Unikraft と lib-musl)
cd ../rpi-sqlite-port
bash fetch-sources.sh                               # SQLite のソース (sha256 を確かめる)
bash build.sh qemu-virt                             # QEMU virt 向け
bash build.sh rpi-noreboot                          # QEMU raspi4b 向け
bash build.sh rpi-size400                           # 実機向け (size 400、終わったら再起動)
```

`rpi` は size 100、`rpi-size1` と `rpi-size400` はそれぞれの大きさで走る。実機での試行は `rpi-baremetal-port/pi-checkpoints.sh` にイメージのパスを渡す。

```bash
bash ../rpi-baremetal-port/pi-checkpoints.sh build-artifacts/sqlite_rpi-size400.img
```

## 3. 結果 (2026-10-23)

### 3.1 QEMU (TCG) — 機能の確認

| 機械 | DT | 進入 | 引数 | 結果 |
|---|---|---|---|---|
| virt (`virtualization=on`、GICv2) | QEMU 生成 | EL2 → EL1 | `--size 5` | `TOTAL 1.046s`、rc=0 |
| raspi4b | Pi 4 実機 | EL2 → EL1 | `--size 5` | `TOTAL 0.952s`、rc=0 |
| raspi4b | Pi 5 実機 (装置位置を付け替え) | EL2 → EL1 | 既定 (`--size 100`、ファームウェアの語を読み飛ばす) | `TOTAL 29.524s`、rc=0 |

記録は `evidence/qemu-*.log`。TCG なので時間に意味は無い。

### 3.2 ネイティブ Linux (pi5)

- 環境: Raspberry Pi OS (trixie、glibc 2.41)
- ビルド: Docker の Debian trixie (gcc 14.2.0、Pi と同じ版) で、同じ定義・`-O2 -fno-omit-frame-pointer -mcpu=cortex-a72`
- 実行条件: `taskset -c 1`、governor は performance

| size | TOTAL (7 回、size 400 は 5 回) | 最大メモリ (VmHWM) |
|---|---|---|
| 100 | 3.329〜3.340 s | 77 MB |
| 400 | 19.877〜19.943 s | 352 MB |
| 1000 | 67.646〜67.819 s | 924 MB |

記録は `evidence/native-pi5-*.txt`。測った当時 (2026-10-23 の昼) は、ベアメタルが最初の 1 GiB しか使えなかったので、実機では size 400 を使った。その後、差分 11・12・15 で 8 GiB まで使えるようになり、size 1000 も完走した (§3.4)。

### 3.3 ベアメタル (pi5) — 所要時間の見積もり

UART が無いので `TOTAL` は読めない。代わりに、次の 2 つのイメージを交互に 3 回ずつ tryboot した。
- size 400 のイメージ
- size 1 のイメージ (仕事はほぼ無い)

測ったのは、再起動の指示から新しい Linux のカーネルが起動するまでの時間 (Pi の btime) である。size 1 は「Linux の終了 + ファームウェア + Unikraft の起動 + PSCI 再起動 + ファームウェア」の固定費になる。size 400 との差が、speedtest1 の仕事の時間である。

| イメージ | 1 回目 | 2 回目 | 3 回目 | 平均 |
|---|---|---|---|---|
| size 1 | 26 s | 19 s | 26 s | 23.7 s |
| size 400 | 49 s | 55 s | 55 s | 53.0 s |

**差は約 29 秒で、ネイティブの 19.9 秒に対して約 1.47 倍である。** ただし幅は大きい。差の取りうる範囲は 23〜36 秒、比にして 1.2〜1.8 倍になる。記録は `evidence/baremetal-pi5-20261023.txt`。

**読み方 (暫定)。** 同じ Pi 5 の KVM ゲストの Unikraft も、ネイティブよりほぼ同じ比だけ遅い (1.42 倍、§3.4)。仮想化を外しても差は縮んでいない。差のうち割り当て器 (binary buddy) の分は §3.4 で調べる。見積もりの幅は ±0.3 倍ほどある。

### 3.4 三者比較と割り当て器の切り分け (2026-10-23 夕方)

同じ pi5 で、同じ size 400・同じ `-mcpu=cortex-a72` で測った。ネイティブと KVM は speedtest1 の `TOTAL` を 5 回ずつ取った (1 コア、governor は performance)。KVM のゲストは QEMU 10.0.13 + KVM、`-m 3G` である。記録は `evidence/native-pi5-*`・`evidence/kvm-pi5-*`・`evidence/native-kvm-pi5-*`。

| 実行環境 | 既定の割り当て器 | MEMSYS5 (`--heap` 1 GiB − 64 KiB) |
|---|---|---|
| ネイティブ (glibc) | 19.90 s | 21.36 s |
| KVM ゲスト (Unikraft、binary buddy) | 28.24 s (**1.42 倍**) | 26.57 s (**1.24 倍**) |
| Firecracker ゲスト (Unikraft、§3.5) | 28.19〜28.23 s (1.42 倍) | 26.52〜26.56 s (1.24 倍) |
| ベアメタル (Unikraft) | **28.31 s (1.42 倍)**。2026-10-24、RAM 経由で直接測った。UART の出力待ちを除いた静かな版で、比はその日のネイティブ 19.88 s に対して ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md))。下の見積もり (約 1.3 倍) は小さすぎた | **27.70 s (1.30 倍)** (同。その日のネイティブ 21.37 s に対して) |

- **KVM では、割り当て器を経路から外すと差が 1.42 倍から 1.24 倍に縮む。** 割り当て器が差の一部を占めるのは確かだが、半分には届かない
- **MEMSYS5 の領域は 1 GiB ちょうどだとベアメタルで失敗する。** binary buddy は 2 のべき乗の塊しか出せないので、1 GiB に `malloc` の管理用の数十バイトが加わると、2 GiB 境界にそろった 2 GiB の塊が要る。測った当時 (差分 11 の前) に Pi で使えた RAM (0x40000000〜0xC0000000) には、それが無かった (KVM の 3 GiB のゲストにはある)。8 GiB まで使える今は取れるかもしれないが、確かめていない。QEMU の 2 GiB のゲストで再現した (1 GiB は "Out of memory"、1 GiB − 64 KiB は完走)。そこで 3 者とも 1 GiB − 64 KiB にそろえた (ネイティブと KVM は 1 GiB でも同じ値)

**ベアメタルの見積もり (差分 11〜14 入り)。** 再起動の指示から新しいカーネルの起動まで (Pi の btime)。記録は `../rpi-baremetal-port/evidence/pi-checkpoints.log`。

| イメージ | 各回 (秒) | 平均 |
|---|---|---|
| size 1 (固定費) | 19・27・23・44 (前回の 26・19・26 を合わせて 7 回) | 26.3 |
| size 400 | 48・46・49・65 (前回の 49・55・55 を合わせて 7 回) | 52.4 |
| size 400 + MEMSYS5 | 53・72・73 | 66.0 |
| size 1000 | 132 (1 回) | — |

- size 400 と size 1 の差は約 26 秒で、ネイティブの約 1.3 倍になる。KVM の 1.42 倍と大差は無い
- 固定費 (size 1) が 19〜44 秒とばらつく。主に、再起動の指示から Linux が止まるまでの時間がばらつくためとみられる。そのため MEMSYS5 との差 (KVM なら 1〜2 秒) はこの方法では読めない。MEMSYS5 の見積もり (約 40 秒、1.9 倍) は KVM と逆向きで、方法の誤差の内と考える。この時点では、ベアメタルの割り当て器の効果は未確定だった。2026-10-24 の直接の測定で、MEMSYS5 は 28.31 → 27.70 秒と縮むことが分かった ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md))
- **size 1000 (最大 924 MB) と size 400 + MEMSYS5 (1 GiB − 64 KiB の領域) が、ベアメタルで完走した。** どちらも最初のバンク (1 GiB 未満) には収まらないので、差分 11・12 で 1 GiB を超える RAM が使えるようになったことの確認になる。失敗したら再起動しないイメージなので、戻ったこと自体が成功の印である

### 3.5 Firecracker (P3、2026-10-23 夜)

同じ pi5 で、Firecracker v1.17.0 (aarch64 の公式リリース) のゲストとして走らせた。1 vCPU、RAM 3072 MiB、`taskset -c 1`、size 400 を 5 回ずつ。記録は `evidence/firecracker-pi5-20261023-size400.txt`。

| 割り当て器 | TOTAL (5 回) | QEMU + KVM (§3.4) |
|---|---|---|
| 既定 (binary buddy) | 28.194〜28.233 s | 28.24 s |
| MEMSYS5 | 26.516〜26.559 s | 26.57 s |

- **VMM を QEMU から Firecracker に替えても、値は変わらない (差は 0.1% 未満)。** この測定は CPU とメモリだけを使い、VMM を通る処理 (I/O、割込み) がほとんど無いので、予想どおりである。ネイティブとの差 (1.42 倍・1.24 倍) は VMM ではなく、ゲストの中 (Unikraft と割り当て器) で生じている
- defconfig は `fc` と `fc-memsys5`。Firecracker の aarch64 は、ホストの GIC が GICv2 (Pi 5 の GIC-400) なので仮想の GICv2 を作り、シリアルは ns16550 を出す。シリアルは `console=ttyS0` を渡さないと出力されない (`boot_args` の先頭に付ける。speedtest1 の引数は `--` の後なので影響しない)
- Firecracker は 16 KiB ページの Pi 5 のカーネル (`6.18.50+rpt-rpi-2712`) でも動いた
- **差分 04 (再配置の修正) が Firecracker に必要十分である** (2026-10-24)。差分を当てていない木では、PIE の hello は Firecracker で何も出さない (上流の #1062 と同じ症状)。04 だけを当てれば動き、すべて当てて 04 だけ外すと動かない。03 (`text_offset`) と 09 (BSS) は Firecracker には要らなかった。記録はこのリポジトリに入れていない
- **2026-10-24: `LIBUKBOOT_MAINTHREAD` を入れた後も値は変わらない。** `fc`・`fc-memsys5` に `MAINTHREAD` を入れ (§3.6)、差分 17〜20 も当てた木でビルドし直して 3 回ずつ測った。28.237〜28.303 秒と 26.592〜26.648 秒で、前との差は 0.3% 以内である。ゲストが終わると Firecracker も自分で終了するようになった (前は timeout で止めていた)。記録は `evidence/firecracker-pi5-20261024-0011-mainthread.txt`

### 3.6 Mac の Virtualization.framework (M1) と `MAINTHREAD`

`defconfigs/vz` は macOS の Virtualization.framework 向けである。2026-10-24 から、VZ の virtio console (PCI の modern デバイス) に出力する (差分 18〜20)。M3 の Mac で同じ時間帯に 5 回ずつ測り、`TOTAL` は次のとおりだった。

- ネイティブ macOS: 12.54〜12.79 秒
- QEMU/HVF: 15.87〜16.15 秒
- Virtualization.framework: 16.31〜16.50 秒

結果と経緯は [`../mac-vz-port/README.md`](../mac-vz-port/README.ja.md)。2026-10-23 の版はコンソールが無く、`CONFIG_APPRPISQLITE_TIME_SIGNAL` で、main に入ってから 2 秒待って電源を切り、時間で結果を読んでいた。この設定は残してあるが、どの defconfig でも使っていない。

**`CONFIG_LIBUKBOOT_MAINTHREAD`。** `vz`・`qemu-virt`・`qemu-virt-memsys5`・`fc`・`fc-memsys5` に入れた。

- 無いと、main から戻った後、あるいは speedtest1 が `exit()` した後に、posix-process の終了処理が自分自身 (pid 1) の終了を待って止まる (上流へ報告済み)
- 前に QEMU が終わらず「Shutting down」の行を見張っていたのは、これが原因だった
- 実機用の `rpi*` には入れていない。成功したら main の中で再起動するので影響しない。失敗したときは、今までどおり戻らない

### 3.7 ベアメタルの `TOTAL` を UART0 で読んだ (2026-10-29)

**目的。** ベアメタルの値は、結果を RAM に残して再起動後に Linux から読む方法 ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §5.3) で測ってきた。この方法で読めるのは main 全体の時間だけで、speedtest1 自身が出す `TOTAL` とテストごとの時間は読めていなかった。RAM 経由の値が正しいかを、speedtest1 の出力そのもので確かめる。

**手段。** 40 ピンの GPIO 14/15 の UART0 にコンソールを写す `../rpi-net-port/rpiuart0.c` を、この移植でも使えるようにした (`CONFIG_APPRPISQLITE_UART0`)。`rpi-size400-tlsf-asmstr-ssbs-quiet-result` の標準出力をコンソールに戻し、UART0 を足した `defconfigs/rpi-size400-tlsf-asmstr-ssbs-uart0-result` を 1 回 tryboot し、the serial console の `/dev/ttyS1` (115200 8N1) で受けた。tryboot.txt には `pciex4_reset=0` を足した。

**結果** (`evidence/uart0-size400-tlsf-asmstr-ssbs-20261029-0953.txt`)。

| 読み方 | 値 |
|---|---|
| UART0 で読んだ `TOTAL` (テストごとの時間の和) | 22.746 s |
| 同じ回の RAM 経由の main 全体 (`st_main_ns`) | 23.211 s |
| 2026-10-24 の静かな版の RAM 経由の main 全体 (2 回) | 22.974 s・22.943 s |

**結論。** 同じ回の差 (0.47 s) は、main 全体が `TOTAL` に加えて、32 個のテストの行を 115200 baud で送る時間と初期化の時間を含むことで説明できる。静かな版の RAM 経由の値 (22.94〜22.97 s) は、出力ありの `TOTAL` より 0.2 s 長いだけで、RAM 経由の方法で測ってきたベアメタルの値は `TOTAL` と同じ量を測っていたと言える。§3.4 の表のベアメタルの値 (RAM 経由) は、そのまま `TOTAL` と比べてよい。§3.3 の戻りの時刻からの値は、見積もりのままである。テストごとの時間も読めるようになったので、ベアメタルと KVM の差がどのテストに集まるかを比べられる (まだ比べていない)。ベアメタルでの割り当て器の効果は、2026-10-24 に RAM 経由で直接測った (§3.4 の表、28.31 → 27.70 s)。

## 4. 構成

```
rpi-sqlite-port/
├── README.md        この文書
├── Config.uk        依存と、REBOOT・DEFAULT_ARGS・TIME_SIGNAL の設定
├── Makefile.uk      ソースと SQLite の定義 (ネイティブ版と同じ)、--wrap=main
├── main_wrap.c      引数の読み替え、結果の行、PSCI 再起動、待ち時間による合図 (VZ)
├── defconfigs/      rpi (size 100)、rpi-size1・400・1000、rpi-size400-heap (MEMSYS5)、rpi-noreboot、qemu-virt、qemu-virt-memsys5、fc・fc-memsys5 (Firecracker)、vz (Virtualization.framework、virtio console)
├── build.sh         Docker でビルド (Unikraft と lib-musl は ../rpi-baremetal-port/workdir)
├── fetch-sources.sh SQLite のソースを sqlite.org から取る
├── src/SOURCES.pin  ソースの版と sha256 (ソース本体はリポジトリに入れない)
└── evidence/        QEMU・ネイティブ・KVM・Firecracker・ベアメタルの記録
```
