[English](README.md)

# mac-vz-port — Unikraft を macOS の Virtualization.framework で (M1)

- 作成日: 2026-10-23 (2026-10-24 更新)
- 位置づけ: M1 (軽量 VMM での実行)。QEMU を通さず、macOS 標準の Virtualization.framework (以下 VZ) から Unikraft の Lxboot イメージを起動する
- 状態: **M3 の Mac で起動し、VZ の virtio console に Unikraft の出力が出る (差分 17〜20)。speedtest1 (size 400) の `TOTAL` を、ネイティブ・QEMU/HVF と同じ方法で比べた (§3)**

## 1. 何をしたか

- **起動役 `vzboot`。** VZ の `VZLinuxBootLoader` で Linux arm64 Image 形式のカーネルを起動する、小さな Swift のプログラムを書いた。
  - 引数は `<kernel> [--initrd] [--cmdline] [--mem MiB] [--cpus] [--timeout 秒] [--net [--mac m]]`
  - `--net` (2026-10-24 夕方に追加): virtio-net (modern) を macOS の NAT につなぐ。Unikraft で使うには差分 22 が要る ([`../rpi-net-port/`](../rpi-net-port/README.ja.md))
  - virtio console を標準入出力につなぐ
  - ゲストが電源を切ると `[vzboot] guest stopped` を出して終わる。時間切れなら終了コード 3 で終わる
- **VMM 種別 `KVM_VMM_VZ`** (差分 16)。VZ の機械は RAM が 0x70000000 から始まり、QEMU virt (0x40000000) とも Pi (0) とも違う。そこで RAM の基点と初期ページテーブル (`plat/kvm/arm/vz_bpt64.S`) を VZ に合わせた。0x70000000〜4 GiB を Normal、その下を Device で写す。ゲストの RAM は 2.25 GiB までで、PCI (`HAVE_PCI`) も選べる
- **VZ の番地の割り付け。** Debian の Linux カーネルを `vzboot` で起動し、dmesg と `/sys/firmware/fdt` (busybox の `base64` で取り出した) から読んだ。
  - GICv3: 0x10000000
  - PCI ECAM: 0x40000000
  - PCI の I/O 窓: 0x6fff0000 (64 KiB)
  - 32 ビットの PCI MMIO: 0x50000000〜0x6ffdffff (I/O 窓の手前まで)
  - INTx: interrupt-map で SPI 0x20 + スロット (MSI は無い)
  - DTB は読み込み位置の上 (0x70400000) に置かれる

### 1.1 コンソール (差分 18〜20)

VZ のシリアルは virtio console だけで、しかも PCI の modern (virtio 1.0) 専用のデバイス (`1af4:1043`) である。PL011 も ns16550 も無い。Unikraft 0.21 の virtio-pci は legacy しか扱わないので、そのままでは VZ で 1 文字も出せなかった。そこで次の 3 つの差分を足した。

- **差分 18: arm64 の PCI で BAR を割り当てる。** もとの arm64 の PCI ドライバの割り当ては、次のとおり不完全だった (上流へ報告済み)。
  - legacy の I/O BAR 0 を、大きさに関係なく「スロット × 0x20」に置いていた。そのため奇数スロットの virtio-serial (64 バイト) は境界がずれて動かない
  - メモリ BAR は割り当てていなかった
  - device tree の `ranges` を、親でなく自分の `#address-cells` で読んでいた

  そこで、すべての BAR の大きさを測り、I/O 窓と 32 ビットのメモリ窓から、バスの番地を大きさの境界にそろえて置くようにした。I/O は Linux と同じく 0x1000 から割り当てる (QEMU は 0 番地の I/O BAR を解読しない)。置けなかった種類の BAR があれば、その種類の解読は有効にしない。VZ には I/O BAR を持つデバイスが無いので、VZ ではメモリ BAR だけを使う
- **差分 19: modern の virtio-pci。** virtio の PCI capability (common / notify / ISR / device) を読み、virtio 1.x の手順で機能の取り決めと queue の設定をする。arm64 だけに入れた。割込みは INTx で、ISR を読んで確かめる。あわせて Kconfig の `VIRTIO_DEVICE` に `LIBVIRTIO_CONSOLE` を足した (無いと、virtio console だけの構成がリンクできない)。上流には x86_64 向けの同種の PR #1884 があり、arm64 は BAR の仕組みが無いことを理由に外している
- **差分 20: virtio console が TX のリングが満杯のときに出力を捨てない。** ホストが消化するのを最大 100 ms 待つ。起動時のメッセージの一部が欠けていたのが直った

QEMU では、PL011 の無いイメージ (VZ と同じく virtio console だけが出力先) で、legacy (スロット 1) と modern の両方を試験にした (`rpi-baremetal-port/test-qemu.sh` の 11〜13)。差分を外すと落ちることも確かめた (§4)。VZ での hello の出力は `evidence/vz-hello-console-20261024.log` にある (MIDR 0x610f0000、CNTFRQ 24 MHz、1 秒の待ち 3 回、`P1: OK`)。

### 1.2 VZ で露呈した問題

1. **空のコマンドラインで落ちる (差分 17、上流へ報告済み)。** VZ は `--cmdline` を渡さないと、空の `bootargs` (長さ 1) を渡す。Unikraft はこれを「コマンドラインあり」として読み、argc が 0 になって ASSERT で落ちる。引数が一つも無ければ既定の名前を使うように直した。
   - 最初は PCI の不具合と取り違えた。同じ hello でも `--cmdline` の有無だけで結果が変わることに気づいて分かった
   - `--mem` の有無で結果が変わるように見えたのも、引数の並びの違いによる見かけだった
2. **main から戻った後、または `exit()` の後に止まらない (上流へ報告済み)。** `LIBUKBOOT_MAINTHREAD` が無いと、main は起動時のスレッド (pid 1 そのもの) で走る。終了処理の最初の関数 `pprocess_system_shutdown()` は、自分自身に SIGTERM を送り、自分の終了を待つので、永久に止まる。
   - QEMU でも同じことが起きていた。前は「QEMU は電源断の後も終わらない」と考え、bench-m1.sh で `Shutting down` の行を見張っていたが、本当の原因はこれだった
   - SQLite 版の defconfig (`vz`・`qemu-virt`・`qemu-virt-memsys5`・`fc`・`fc-memsys5`) に `MAINTHREAD` を入れた。QEMU・VZ・Firecracker とも、自分で終わるようになった
3. **コンソールが一つも無いと `posix-tty` が落ちる (上流へ報告済み)。** 差分 18〜20 の前は VZ にコンソールが無く、`STDOUT_SERIAL` だと main の前に落ちていた。今は virtio console があるので起きない。ただし不具合そのものは残っている

**コンソールが無いときの調べ方。** 1・3 の切り分けは、出力の無い状態で行った。

- 落ちたときの PC や状態を 1 バイトずつ、電源を切るまでの待ち時間 (1 秒 + 値 × 0.1 秒) に符号化した。それを `vzboot` の外から測り、数回の起動で読み出した
- 読み出した PC が ASSERT の `udf` を指していた場合は注意が要る。コンパイラは同じ関数の中の `udf` を一つにまとめるので、行番号は当てにならない。1 では、それで一度ずれた箇所を疑った
- 一時的な変更はすべて元に戻してある

## 2. 使い方

```bash
bash build.sh                                         # vzboot をビルドして ad-hoc 署名する (entitlement つき)
cd ../rpi-baremetal-port && bash build.sh vz-vcon     # hello (virtio console あり)。vz はコンソール無し
cd ../rpi-sqlite-port && bash build.sh vz             # speedtest1 (virtio console あり)
cd .. && mac-vz-port/bin/vzboot rpi-baremetal-port/build-artifacts/rpihello_vz-vcon.img --cmdline "rpihello -- vz" --timeout 15
```

`bench-m1.sh` は、ネイティブ macOS・QEMU/HVF・VZ の 3 つで speedtest1 (size 400) を 5 回ずつ測る (`SKIP_NATIVE=1` でネイティブを飛ばす)。3 つとも speedtest1 の `TOTAL` を読み、仮想機械の 2 つは起動から終了までの host-wall も出す。ネイティブ版 `rpi-sqlite-port/native/speedtest1-macos` は、Apple clang で、ゲストと同じ `-O2 -fno-omit-frame-pointer` と `-D` 群でビルドした (コマンドは §3 の注)。

## 3. 結果 (2026-10-23 23:53〜、Apple M3、macOS 27.0.1)

speedtest1 `--memdb --size 400 --testset main`、同じ時間帯に 5 回ずつ。ゲストは 1 vCPU、RAM 2 GiB、割り当て器は binary buddy、`MAINTHREAD` あり。記録は `evidence/bench-m1-20261023-2353-all.txt`。

| 実行環境 | `TOTAL` | host-wall (起動から終了まで) | ネイティブ比 |
|---|---|---|---|
| ネイティブ macOS | 12.538〜12.785 s | — | 1 |
| Unikraft + QEMU/HVF | 15.871〜16.147 s | 16.07〜16.35 s | 約 1.27 倍 |
| Unikraft + VZ | 16.305〜16.499 s | 16.51〜16.70 s | 約 1.30 倍 |

- **VZ は QEMU/HVF より約 2% 遅い。** 5 回とも VZ が遅く、範囲も重ならない。どちらも同じ Hypervisor.framework の上の 1 vCPU で、命令は実 CPU で直接動く。差の原因 (タイマの扱い、メモリの写し方など) は調べていない
- **起動と終了の固定費はどちらも約 0.2 秒** (host-wall − `TOTAL`)
- **ネイティブとの比 (約 1.3 倍) は、Pi 5 の KVM (1.42 倍) より小さい。** ただしネイティブ版は Apple clang、ゲストは gcc 14 の `-mcpu=cortex-a72` で、コンパイラがそろっていない。Pi 5 の比較 (同じ gcc 14、同じ `-mcpu`) と同じ精度では読めない
- **2026-10-23 の値 (参考)。**
  - コンソールが無かったときは、外から測った時間から固定費を引いて 16.48〜17.43 秒だった (`evidence/bench-m1-20261023-2250-vm.txt`、待ち時間で合図する版 `CONFIG_APPRPISQLITE_TIME_SIGNAL`)
  - `bench-m1-20261023-2224-vm-vzinvalid.txt` は、§1.2 の 3 で main の前に落ちていた回で、VZ の行は無効
  - Mac は普段使いの機械で、組の間で 1〜2 秒揺れることがある。同じ組の中で比べる

注: ネイティブ版のビルドは `rpi-sqlite-port` で次のとおり。

```bash
clang -O2 -fno-omit-frame-pointer -D_GNU_SOURCE -DHAVE_USLEEP=1 -DSQLITE_OS_UNIX=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_TEMP_STORE=3 -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED -DSQLITE_OMIT_AUTOINIT -DSQLITE_DEFAULT_MMAP_SIZE=0 -DSQLITE_DEFAULT_LOCKING_MODE=1 -DSQLITE_DISABLE_LFS -DSQLITE_OMIT_PROGRESS_CALLBACK -DSQLITE_DQS=0 -DSQLITE_THREADSAFE=0 -Isrc -o native/speedtest1-macos src/speedtest1.c src/sqlite3.c
```

## 4. 確かめたこと・残り

確かめたこと:
- QEMU 試験 13 通りすべてに合格した (うち 11〜13 が virtio console と空のコマンドライン)
- 陰性対照: 差分 17 を外すと試験 13 が落ちる。18〜20 を外すと 11・12 が落ちる (Kconfig の修正は残した場合)
- 差分 01〜20 を写し元に当て直すと、作業用の木と同一になる

残り:
- **x86_64。** 差分 18 が x86_64 の PCI ドライバに足した `pci_device_config_read()` は、2026-10-24 に x86_64 のクロスコンパイラ (gcc 14.2) でビルドした。PCI と virtio console を有効にしたイメージは、virtio-serial-pci を挿した QEMU (x86_64、TCG) で main まで起動した。その関数自体は x86_64 では呼ばれない (modern の経路は arm64 だけ)
- **legacy の virtio console で前半が欠けることがある。** 試験 11 (legacy、スロット 1) で、出力の前半が欠けることがある (合否は `P1: OK` で決めるので合格)。2026-10-24 に続けて 10 回走らせると、負荷なしで 1 回 (最初の回)、Mac の 8 コアを埋めた負荷ありで 5 回欠けた。差分 20 の待ちの上限を 100 ms から 1 秒にしても起きたので (手で試し、記録は残していない)、上限は原因ではない。modern (QEMU・VZ) では欠けたことが無い。原因は分かっていない
- **VZ が QEMU/HVF より約 2% 遅い原因**
- **M4。** 手元は M3 なので試していない。VZ の番地の割り付けが同じかも確かめていない
- **RAM は 2.25 GiB まで。** それより大きいゲストでは、RAM が 4 GiB を超えて初期ページテーブルの外に出る。64 ビットの PCI 窓も写していない
- **ページング (`HAVE_PAGING`) は試していない。** `vz_bpt64.S` の直接写像は 0x80000000 からで、0x70000000〜0x80000000 の RAM を含まない

## 5. 構成

```
mac-vz-port/
├── README.md           この文書
├── vzboot.swift        起動役 (VZLinuxBootLoader)
├── vzboot.entitlements com.apple.security.virtualization
├── build.sh            swiftc でビルドし ad-hoc 署名する (bin/vzboot、リポジトリに入れない)
├── bench-m1.sh         ネイティブ・QEMU/HVF・VZ の speedtest1
└── evidence/           測定と VZ のコンソールの記録
```
