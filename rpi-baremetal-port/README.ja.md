[English](README.md)

# rpi-baremetal-port — Raspberry Pi 4/5 で Unikraft をベアメタル起動する (P1)

- 作成日: 2026-10-23
- 位置づけ: P1 (Pi 5 ベアメタルの hello world)
- 状態: **Pi 5 実機でベアメタル起動し、main・タイマ割込み 3 回・PSCI 再起動まで通った** (2026-10-23、§5.0.3)。**4 コアの SMP (コアの起動と、4 コアへの仕事の分配) と、4 GiB を超える RAM も実機で動いた** (§5.0.4・§5.0.5)。QEMU は 13 通りとも合格。UART の文字出力そのものはまだ見ていない。同じ木で、Pi 5 の Firecracker (P3) と macOS の Virtualization.framework (M1、差分 16〜20。virtio console に出力する) でも起動した (§5.0.6)

## 1. 要旨

Unikraft 0.21 の `plat/kvm` に、仮想化層なしで Raspberry Pi を直接起動する VMM 種別 `KVM_VMM_RPI` を足した。依頼の二点 (EL2→EL1 の降格、Pi 用の初期ページテーブル) に加え、**上流の不具合を 5 つ** 見つけて直した。4 つは QEMU で、1 つ (09) は実機で見つかった。04 は Pi に限らず、arm64 で Lxboot と PIE を組み合わせると必ず踏む。09 は実機で致命的になる (Pi 5 で止まった原因)。訂正の経緯は §2.5。

| # | 差分 | 内容 | 種別 |
|---|---|---|---|
| 01 | `01-arm64-el2-entry.diff` | EL2 で入られたら EL1 に降りる (`el2_to_el1` マクロ)。入った EL を起動ログに出す | 依頼 |
| 02 | `02-kvm-vmm-rpi.diff` | `KVM_VMM_RPI`、Pi 4/5 共通の初期ページテーブル `rpi_bpt64.S` | 依頼 |
| 03 | `03-mklinux-page-aligned-header.diff` | Linux arm64 ヘッダを 4 KiB に詰める | **上流の不具合** |
| 04 | `04-ukreloc-strict-align.diff` | 再配置処理を `-mstrict-align` でビルド | **上流の不具合** |
| 05 | `05-fdt-memory-cells-and-reserved.diff` | memory ノードのセル数を正しく読む。`/memreserve/` と no-map 予約を空き領域から外す | **上流の不具合** + 実機対応 |
| 06 | `06-psci-optional.diff` | PSCI が無い DT (Pi 4) で起動を止めない | 実機対応 |
| 07 | `07-pl011-skip-disabled.diff` | `status = "disabled"` の PL011 に触らない | **上流の不具合** (Pi 4 の DT で起きる) |
| 08 | `08-debug-reset-checkpoints.diff` | `KVM_DEBUG_RESET_AT=N`: 起動の段階 N ですぐ PSCI 再起動する (UART なしで停止箇所を探す) | 切り分け用 |
| 09 | `09-arm64-zero-bss.diff` | 入口で BSS を零クリアする。実機の RAM は零でない | **上流の不具合** (実機で致命的、§5.0.2) |
| 10 | `10-posix-process-shutdown-include-order.diff` | `shutdown.c` が `uk/config.h` より前に `CONFIG_` を見てビルドできない。rpi-sqlite-port で必要になった | 上流の不具合 (既報・修正済み) |
| 11 | `11-fdt-all-memory-banks-skip-page0.diff` | memory ノードの全バンク (複数ノード・複数の `reg`) を空き領域にする。0 番地のページは空き領域に入れない (割り当てが 0 を返して失敗と区別できなくなるため) | 上流の不具合 + 実機対応 |
| 12 | `12-rpi-map-3gib-ram.diff` | Pi の初期ページテーブルで RAM を 3 GiB まで写す (3〜4 GiB は Pi 4 の周辺機器の窓) | 実機対応 |
| 13 | `13-arm64-secondary-el2-entry.diff` | 2 番目以降のコアの入口 (`lcpu_start.S`) でも EL2→EL1 に降りる (TF-A の PSCI CPU_ON は EL2 で起こす) | 実機対応 (SMP) |
| 14 | `14-gicv2-ipi-target-cpu-interface.diff` | GICv2 の IPI の宛先を、各コアが GICD_ITARGETSR0 から記録した CPU インタフェースの番号にする。`1 << (MPIDR % 8)` では Pi 5 (Aff1 で区別) のすべての IPI がコア 0 に届く | **上流の不具合** (Pi 5 の SMP で致命的) |
| 15 | `15-rpi-ram-up-to-8gib.diff` | Pi の初期ページテーブルで RAM を 8 GiB まで写す。3〜4 GiB (Pi 4 の周辺機器の窓、Pi 5 では RAM) は Device のまま空き領域から外す | 実機対応 |
| 16 | `16-kvm-vmm-vz.diff` | `KVM_VMM_VZ`: macOS の Virtualization.framework 向け。RAM の基点 0x70000000 と初期ページテーブル `vz_bpt64.S` (0x70000000〜4 GiB を Normal、下を Device)、PCI あり | M1 ([`../mac-vz-port/`](../mac-vz-port/README.ja.md)) |
| 17 | `17-ukboot-empty-cmdline.diff` | 空の `bootargs` (長さ 1) で argc が 0 になり ASSERT で落ちるので、引数が無ければ既定の名前を使う (VZ はコマンドラインが無いと空の `bootargs` を渡す) | **上流の不具合** (M1) |
| 18 | `18-pci-arm64-assign-bars.diff` | arm64 の PCI で、すべての BAR の大きさを測り、I/O 窓と 32 ビットのメモリ窓から境界をそろえて割り当てる。`ranges` を親の `#address-cells` で読む。`pci_device_config_read()` を足す | **上流の不具合** (奇数スロットの legacy virtio が動かない) + M1 |
| 19 | `19-virtio-pci-modern.diff` | modern (virtio 1.0) の virtio-pci を arm64 に足す。Kconfig の `VIRTIO_DEVICE` に `LIBVIRTIO_CONSOLE` を足す | M1 (VZ のコンソール) + 上流の不具合 (Kconfig) |
| 20 | `20-virtio-console-wait-full-ring.diff` | virtio console が TX のリングが満杯のときに出力を捨てず、最大 100 ms 待つ | **上流の不具合** |
| 21 | `21-rpi5-map-rp1.diff` | Pi 5 の PCIe (RP1) の送り側の窓を Device として写す。ファームウェアが `pciex4_reset=0` で残す窓 (0x1c00000000、RP1 はここに見える) と、Linux の窓 (0x1f00000000) | P4 (ベアメタルのネットワーク) |
| 22 | `22-virtio-net-features-ok.diff` | virtio-net が、デバイスの出していない機能を受け入れない。FEATURES_OK を読み戻し、断られたら TSO を外してやり直す | **上流の不具合** + P4 (VZ のネットワーク) |
| 23 | `23-ukboot-heap-min-addr.diff` | ページングなしのときに、指定した番地より下の空きメモリをヒープに使わない (`LIBUKBOOT_HEAP_MIN_ADDR`、既定 0 = すべて使う)。ヒープの物理的な置き場所が速さに効くかを見る実験用 | ARM_NATIVE_BENCHMARK §4.4 |
| 24 | `24-rpi-read-impregs.diff` | Pi 5 (Cortex-A76) で EL2 から入ったときに、EL1 へ降りる前に実装定義の制御レジスタ (CPUACTLR・CPUACTLR2・CPUACTLR3・CPUECTLR) を読んで残す (`KVM_RPI_READ_IMPREGS`、既定 n)。読むだけで書かない。Linux と同じ設定で走っているかを見る実験用 | ARM_NATIVE_BENCHMARK §4.4 |
| 25 | `25-virtio-pci-msix-gicv2m.diff` | モダンな virtio-pci のデバイスで、キューごとに MSI-X のベクタを使う (`LIBVIRTIO_PCI_MSIX`、既定 n)。DT の GICv2m の窓 (`arm,gic-v2m-frame`) から SPI を割り当て、割込みで ISR を読まない。窓・SPI・ベクタが足りなければ INTx のまま。arm64 用の `pci_device_config_write()` も足す | P4 (KVM のネットワーク、rpi-net-port §4.7) |
| 26 | `26-rpi-a76-ws-thr-l2.diff` | Pi 5 (Cortex-A76) で EL2 から入ったときに、CPUECTLR_EL1 の WS_THR_L2 を 0b11 にする (`KVM_RPI_WS_THR_L2_MAX`、既定 n)。**この設定のイメージは Pi 5 で戻らなかった** (2026-10-30)。記録のために置く | ARM_NATIVE_BENCHMARK §4.6 |
| 27 | `27-rpi-read-dsuregs.diff` | 差分 24 の記録の場所に、CPU のレジスタの代わりに DSU (L3 のクラスタ) のレジスタ (CLUSTERECTLR・PWRCTLR・PWRSTAT・PARTCR・BUSQOS・ACTLR・CFR・IDR) を 2 つずつ詰めて残す (`KVM_RPI_READ_DSUREGS`、既定 n)。読むだけで書かない | ARM_NATIVE_BENCHMARK §4.7 |
| 28 | `28-ramfs-zero-extended-part.diff` | 古い ramfs (`lib/ramfs`) で、ファイルを ftruncate か末尾より先への書き込みで伸ばしたとき、伸ばした部分を 0 にする (POSIX)。新しい領域を malloc で取った場合と、縮めた後に同じ領域で伸ばし直した場合に、前の中身が見えていた。QEMU で確かめた |
| 29 | `29-vfscore-dentry-cache.diff` | vfscore で、参照が 0 になった dentry をすぐ解放せず、ハッシュに残したまま古い順の一覧に置く (`LIBVFSCORE_DENTRY_CACHE`、残す数、既定 0 で従来どおり)。rename の前には名前を変える dentry の下にある分を、マウントを外す前には一覧のすべてを消し、unlink と rmdir で外した dentry とマウントのルートは残さない。親の解放を再帰から繰り返しに変えた。キャッシュするのは `struct vfsops` の `vfs_flags` に `VFSOPS_DENTRY_CACHE` を立てたファイルシステムだけで、ramfs と devfs は常に、9pfs は `LIB9PFS_DENTRY_CACHE` (既定 n) のときに立てる。`rpi-vfs-port` と `rpi-nginx-port` の `*-dcache` の defconfig だけが 64 にする。キャッシュとは別に、rename の後に使用中の dentry が古いパスで残る不具合 2 つも直す (rpi-nginx-port README §15) | rpi-nginx-port README §13 |

確認と分析の道具 (2026-10-24):

- `mboxclk.c` (defconfig `rpi-mboxclk`): VideoCore のメールボックスで、ファームウェアが残したクロック・電圧・温度を読む (読むだけ)。`bash pi-checkpoints.sh build-artifacts/rpihello_rpi-mboxclk.img` の後に `pi-result.py` で読み、Linux の下の値 (`ssh pi5 sudo python3 - < tools/mboxclk-linux.py`) と比べる ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §4.4)
- `rp1probe.c` (defconfig `rpi-rp1probe`): Pi 5 の RP1 と Ethernet を確かめる。tryboot.txt に `pciex4_reset=0` を足して使う (`TRYBOOT_EXTRA="pciex4_reset=0" bash pi-checkpoints.sh build-artifacts/rpihello_rpi-rp1probe.img`)。結果は `pi-result.py`、RP1 のレジスタの写しは `pi-dump.py` (`include/ukresult.h` の ukdump) で読む。詳しくは [`../rpi-net-port/README.md`](../rpi-net-port/README.ja.md) §3
- `pi-tryboot.sh prepare <img> [行 ...]`・`pi-checkpoints.sh` の `TRYBOOT_EXTRA`: tryboot.txt に設定の行を足す
- `tools/insncount.c`・`tools/insn-profile.py`・`insn-profile.sh`: 実行した命令の数を関数ごとに数え、ネイティブと比べる ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §4.3)
- `tools/rp1dump.py`: Linux の下で RP1 のレジスタを読む (ベアメタルの写しと比べる)
- `tools/memfast-test.sh`: lib-musl の差分 0002 (memcmp・memmove) の無作為の試験
- `include/remap.h` (`APPRPIHELLO_REMAP`、defconfig `rpi-wrplace-remap{2,3,4}`): 1 GiB のブロックで写した RAM を、実行中に 2 MiB・4 KiB・4 KiB 連続に写し直す。`rpi-wsthr`・`qemu-virt-wsthr` は write streaming に入る条件を探す測定 (§4.4)
- `tools/impregs/`: Linux の下で Cortex-A76 の実装定義の制御レジスタを全コアで読むカーネルモジュール (読むだけ)。Pi で `make` し、`sudo insmod impregs.ko regs=6` の後 `dmesg | grep impregs` で読む (読み終わると必ず読み込みに失敗して終わるので、rmmod は要らない)。ベアメタルの値は差分 24 で読む ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §4.4)
- `tools/dsuregs/`: Linux の下で DSU (L3 のクラスタ) のレジスタを 1 回に 1 個ずつ読むカーネルモジュール (読むだけ)。Pi で `make` し、`sudo insmod dsuregs.ko idx=N` (N は 0〜11、12〜15 は DSU の PMU の ID レジスタ) の後 `dmesg | grep dsuregs` で読む。ベアメタルの値は差分 27 で読む ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §4.7)
- `tools/wsthr/`・`tools/dsupmu/`: Linux の下で CPUECTLR の WS_THR_L2 を書くモジュールと、DSU の PMU で数えるモジュール。この Pi 5 では書き込むと Pi 全体が止まる (ウォッチドッグで戻る) ので、その記録のために残してある。読むだけの `wsthr.ko val=-1` は安全 ([`../ARM_NATIVE_BENCHMARK.md`](../ARM_NATIVE_BENCHMARK.ja.md) §4.8)
- `sweep-3way.sh` (defconfig `qemu-virt-sweep`・`rpi-sweep`、`bench-native sweep`): 作業集合の大きさごとの読み出しの遅延と帯域。`rpi-wrpmu`・`rpi-wrplace`・`rpi-wrplace-tick` (`bench-native wrplace`) は書き込みの PMU のイベントと、物理的な置き方ごとの書き込みの帯域、`rpi-par{1,4}-slices` は parwork の区間ごとの時間とサイクルの数 (§4.4)

lib-musl への差分 (`patches-musl/`、setup-workdir.sh が当て、当てたものを `workdir/libs/musl/.patches-musl-applied` に記録する。どれも既定で切ってある):

| 差分 | 中身 |
|---|---|
| `0001-aarch64-asm-memcpy-memset.patch` | 設定 `LIBMUSL_AARCH64_ASM_STRING`: memcpy・memset を musl 本体の aarch64 のアセンブリ版でビルドする (memset は SIMD を使うので FPSIMD が前提) |
| `0002-aarch64-fast-memcmp-memmove.patch` | 設定 `LIBMUSL_AARCH64_FAST_MEMCMP_MEMMOVE`: memcmp を 8 バイトずつ、memmove を重なるときも 16 バイトずつ扱う C の版 (`string/aarch64/`) |
| `0003-aarch64-aor-string.patch` | 設定 `LIBMUSL_AARCH64_AOR_STRING`: memcpy・memmove (SIMD 版)・memset・memcmp を Arm Optimized Routines (v26.07、MIT または Apache-2.0。glibc の aarch64 の版の元) でビルドする。AOR のファイルは `string/aarch64/aor/` に手を加えずに置き、ラッパーで名前を付け替える。0001・0002 より優先する (../ARM_NATIVE_BENCHMARK.md §4.5) |
| `0004-strcspn-no-memset-call.patch` | 設定 `LIBMUSL_STRCSPN_INIT`: musl の strcspn が 32 バイトの文字の集合を memset で 0 にするのを、strspn と同じく初期化子にする (musl は builtin なしでビルドするので、memset が毎回の関数呼び出しになっていた。../ARM_NATIVE_BENCHMARK.md §4.6) |
| `0005-shared-archive.patch` | 設定なし: lib-musl のディレクトリに musl 1.2.3 の tarball があれば、それを使う。`setup-workdir.sh` が置く (`../tools/fetch-lib-sources.sh`: 1 回だけ取り、sha256 を確かめる。本家から取れなければミラーから取る)。ビルドのディレクトリごとに musl を取りに行くことはなくなる |

lib-lwip への差分 (`patches-lwip/`、同じく setup-workdir.sh が当て、`workdir/libs/lwip/.patches-lwip-applied` に記録する。既定で有効にした 0005 と 0007 のほかは、既定の値・動きは元のまま):

| 差分 | 中身 |
|---|---|
| `0001-tcp-window-kconfig.patch` | 設定 `LWIP_TCP_WND`・`LWIP_TCP_SND_BUF`・`LWIP_WND_SCALE_FACTOR`: TCP の窓と送りの緩衝域を選べるようにする (元は 262142・1 MiB・4 の固定)。往復の長い客で受けの帯域が窓で頭打ちになるのを確かめるため ([`../rpi-net-port/`](../rpi-net-port/README.ja.md) §4.3) |
| `0002-uknetdev-tx-yield.patch` | 設定 `LWIP_UKNETDEV_TX_YIELD` (既定 0): `uknetdev_output()` の送りの呼び直しで、続けて N 回 not ready なら譲る。協調型のスケジューラで受けの取りこぼしが減るかを確かめるため。半分ほどに減ったが無くならず、帯域が落ちた ([`../rpi-net-port/`](../rpi-net-port/README.ja.md) §4.4 の 10) |
| `0003-uknetdev-tx-csum-offload.patch` | 設定 `LWIP_UKNETDEV_TX_CSUM_OFFLOAD` (既定 n): 装置が部分チェックサムに対応していれば (virtio-net)、IPv4 の TCP・UDP の送りのチェックサムを lwIP で作らず、擬似ヘッダの和だけを入れて装置に任せる。QEMU/KVM での送りの差は 1.4〜2.7% (各 1 回) で、ばらつきの範囲 ([`../rpi-net-port/`](../rpi-net-port/README.ja.md) §4.4 の 12) |
| `0004-tcp-timewait-limit.patch` | 設定 `LWIP_TCP_TIMEWAIT_MAX` (既定 0 = 上限なし): TIME_WAIT の接続をこの数までにする。既定の `LWIP_HEAP` では pcb を malloc で取るので上限が効かず、TIME_WAIT が 2 分間溜まり続けて、接続を多く閉じるサーバが遅くなる。lwIP の本体への差分 (lib-lwip の `patches/0015-tcp-limit-timewait.patch`) も足す。既存のビルドの dir には当たらないので、その dir の `liblwip` を消して作り直す ([`../rpi-nginx-port/`](../rpi-nginx-port/README.ja.md) §4) |
| `0005-writev-psh.patch` | 設定 `LWIP_WRITEV_PSH` (2026-11-06 から既定 y。それより前の記録は無しで作ったもので、再現するには n にする): 複数の iovec の書き込み (`sendmsg`、`writev`) の最後に PSH を付ける。lwIP は最後の iovec でも `TCP_WRITE_FLAG_MORE` を立てたままにするので、この書き込みは PSH 無しで出て、受け手の Linux は GRO に抱える (Pi OS の `gro_flush_timeout` では 20 µs)。lwIP の本体への差分 (lib-lwip の `patches/0016-api-writev-psh.patch`) も足す。0004 と同じく既存のビルドの dir には当たらない。その場合は `Makefile.uk` が理由を出してビルドを止めるので、その dir の `liblwip` を消して作り直す ([`../rpi-memcached-port/`](../rpi-memcached-port/README.ja.md)、`../ARM_NATIVE_BENCHMARK.ja.md` §1.7) |
| `0006-shared-archive.patch` | 設定なし: lwIP でも同じことをする。置くのは fork-lwip のコミット bef26c4 で、測定に使った `UNIKRAFT-2_1_x` の先頭と同じ (中身のファイルも同じ)。これが無いと、lib-lwip はその時点のブランチの先頭を取る |
| `0007-tcp-isn-clock.patch` | 設定 `LWIP_TCP_ISN_CLOCK` (2026-12-20 から既定 y。それより前の記録は無しで作ったもので、再現するには n にする): TCP の最初のシーケンス番号を 4.096 µs 刻みの時計から作る。lwIP の数え方では、使い直したポートの番号が前より小さくなることがある (再起動の後、ポートを固定したとき、起動から 18 時間以上たって接続が多いとき)。前の接続を TIME_WAIT で覚えている Linux の相手へは、接続ごとに SYN を 2 度送ることになる。QEMU/KVM と Firecracker では PL031 の時刻から始めるので、再起動の後も番号は増え続ける。時計の無い所 (Pi のベアメタル、Virtualization.framework) では起動の時点から始める。lwIP の本体は変えていない (`../ARM_NATIVE_BENCHMARK.ja.md` §1.8) |

## 2. 変更の中身

### 2.1 EL2→EL1 の降格 (01)

Pi のファームウェアは TF-A を経て **EL2** でカーネルに入る。一方 Unikraft の入口 (`plat/kvm/arm/entry64.S`) は `*_EL1` のレジスタしか書かず、EL2 で入られることを想定していなかった。

`plat/common/include/arm/arm64/el2.S` の `el2_to_el1` マクロを入口の先頭で呼ぶ。`CurrentEL` を見て EL2 のときだけ次を行い、`eret` で EL1h に降りる。EL1 で入ったとき (仮想機械) は何もしない。内容は Linux の `init_kernel_el` に倣った最小限である。

- `HCR_EL2.RW=1` (EL1 は AArch64、VHE なし)
- `CNTHCTL_EL2` で EL1 に物理カウンタ・タイマを許し、`CNTVOFF_EL2=0`
- `CPTR_EL2` で FP/SIMD を捕まえない
- `MDCR_EL2` で PMU とデバッグを捕まえない
- GICv3 があれば `ICC_SRE_EL2` で EL1 にシステムレジスタ経由の操作を許す
- `VPIDR`/`VMPIDR`、`VTTBR_EL2=0`、`SCTLR_EL1` を RES1 だけにする

EL3 での進入は扱わない。入った EL は `x24` に残し、MMU を有効にした後で `_libkvmplat_boot_el` に書き、`setup.c` が `Entered at EL2, dropped to EL1` と出す。

副次的に、PIE で MMU が無効のときのキャッシュ無効化の範囲を、`KVM_VMM_RPI` では `_start_ram_addr` ではなく `_base_addr` から始めた。イメージの前 1 MiB は VMM では DTB 用の予約だが、実機ではファームウェアのもの (Pi 5 では TF-A が 0 番地にいる) で、書き戻さずに無効化すると相手の dirty なキャッシュ行を捨ててしまう。

### 2.2 Pi 用の初期ページテーブル (02)

`plat/kvm/arm/rpi_bpt64.S` は、RAM を 0 番地から 1 GiB、周辺機器の窓を Device nGnRE で写す。

| 範囲 | 中身 | 属性 |
|---|---|---|
| 0x0000_0000–0x3fff_ffff | RAM (第 1 バンク。ファームウェアはイメージ・DTB・initrd をここに置く) | Normal RWX、2 MiB ブロック |
| 0xc000_0000–0xffff_ffff | Pi 4 の周辺機器 (low mode)、GIC-400 @ 0xff84_0000 | Device |
| 0x4_4000_0000–0x4_7fff_ffff | Pi 4 の周辺機器 (high mode) | Device |
| 0x10_0000_0000–0x10_7fff_ffff | Pi 5 の周辺機器、PL011 @ 0x10_7d00_1000、GIC-400 @ 0x10_7fff_9000 | Device |

一つのイメージで Pi 4 と Pi 5 の両方を起こせるよう、相手の窓も写してある。Device 属性は投機的に読まれないので、何も無い窓を写しても害は無い。`bpt_unmap_mrd` を 0–1 GiB にしたので、1 GiB より上の RAM は `ukplat_mem_init()` が空き領域から外す。

QEMU 用の表を写しただけでは足りない点が一つあった。直接写像 (`CONFIG_HAVE_PAGING` の `l2_pt511`) は QEMU 用では 0–512 GiB を **Normal** で写しており、実機ではこれに周辺機器の窓が含まれる。Normal は投機的に読まれうるので、UART の受信レジスタを読んで FIFO を進める、といった事故になる。Pi 用では最初の 1 GiB だけにした。

`KVM_VMM_RPI` は `KVM_BOOT_PROTO_LXBOOT` と `OPTIMIZE_PIE` を選ぶ。読み込み先はファームウェアが決めるからである。CPU は Pi 4 (A72, Armv8.0) と Pi 5 (A76, Armv8.2) の共通部分として `MCPU_ARM64_CORTEX_A72` を defconfig で指定した。

### 2.3 上流の不具合

**(03) Linux arm64 ヘッダの `text_offset` が 4 KiB 境界からずれている。** Unikraft は 64 バイトのヘッダを、4 KiB 境界に揃ったコードの**前に**付ける。その結果、`text_offset` は「1 MiB − 64 = 0xFFFC0」になる。起動プロトコル (`Documentation/arch/arm64/booting.rst`) は「2 MiB 境界から `text_offset` バイトの位置に置く」と定めるだけで、`text_offset` の整列は定めていない。したがってプロトコル違反ではない。ただし、`text_offset` を守るローダでしか動かない。QEMU や U-Boot の `booti` は守るので動く。`text_offset` を無視してファイルを 4 KiB 境界に置くローダでは、コードが 64 バイトずれる。ADRP による PC 相対のアドレス計算がすべて狂い、即座に壊れる。ヘッダを 4 KiB に詰めて `text_offset` を 0xFF000 にした。これで `text_offset` を守るローダでも、無視して 4 KiB 境界に置くローダでも動く (試験 5)。

**(04) arm64 で Lxboot + PIE は起動しない。** 再配置 (`do_uk_reloc`) は MMU を有効にする前に走る。そのとき全メモリは Device 扱いで、非整列アクセスは整列違反になる。再配置表は packed (4 バイトのヘッダ + 24 バイトの要素) なので 64 ビットの欄が 8 バイト境界に乗らない。gcc はそれを 1 命令の非整列ロードで読み、最初の要素で整列違反 (ESR 0x96000021) で落ちる。EFI stub では UEFI が MMU を有効にした状態で呼ぶので表に出なかった。`reloc.c` だけを `-mstrict-align` でビルドする。

**(05) memory ノードのセル数を決め打ち。** `fdt_bootinfo_mem_mrd()` は `reg` を 64 ビット×2 として読んでいた。しかもセル数を親ではなくノード自身から取っていた。Pi 4 の DT はアドレス 2 セル・サイズ 1 セルなので、RAM の大きさがでたらめになる (1 GiB で切るので偶然動いていた)。親の `#address-cells` / `#size-cells` に従って読むようにした。

**(09) BSS を零クリアしない。** 実機で見つかったもので、詳細は §5.0.2。

**(07) PL011 driver が無効な UART も登録する。** `"arm,pl011"` に合うノードを `status` を見ずにすべて登録していた。Pi 4 の DT では、無効な 4 個 (uart2〜5、クロックが止まっている) も con1〜con4 として登録される。QEMU は読めば 0、書いても無視するので表に出ないが、実機で止まるか落ちるかは確かめていない。Pi 5 の DT にも `status = "disabled"` の UART が 6 個 (RP1 の中) あるが、compatible が `"arm,pl011-axi"` だけで driver の `"arm,pl011"` に合わないので、Pi 5 ではこの不具合は起きない。`okay` 以外は飛ばすようにした。

### 2.4 実機対応

**(05 の後半) 予約メモリ。** Pi 5 のファームウェアは TF-A (BL31) を 0–0x80000 に置き、DT で `reserved-memory/atf@0` (no-map) として知らせる。Unikraft はこれを見ておらず、イメージより前の RAM をそのまま空き領域にしていた。そのため割り当て器が TF-A を上書きしうる (そうなると PSCI も以後の SMC も壊れる)。`/memreserve/` と no-map の子ノードを `UKPLAT_MEMRT_RESERVED` として登録するようにした。DTB やカーネルと重なるものは無視して警告を出す (U-Boot は DTB 自身を `/memreserve/` に入れることがあり、既存の合併処理はそれを許さないため)。

**(06) PSCI が無い。** Pi 4 の 64 ビットのスタブは spin-table で、DT に `psci` ノードが無い。Unikraft は PSCI の初期化失敗を early init の失敗として扱い、コンソールが立つ前に `UK_CRASH` していた (原因が見えない)。ノードが無い (`-ENOENT`) ときは警告にとどめる。

### 2.5 訂正 (2026-10-23)

上流への報告を書くとき、上流のソースと文書に当たって、この文書の主張を 3 点改めた。

- **(03) は起動プロトコルの違反ではない。** `booting.rst` は `text_offset` の整列を定めていない。問題は、`text_offset` を無視するローダでは壊れる、という頑健さの側にある
- **(07) は Pi 5 では起きない。** RP1 の UART は compatible が `"arm,pl011-axi"` だけで、driver に合わない。起きるのは Pi 4 の DT (無効な uart2〜5 が登録される) で、実機で何が起きるかは未確認である
- **BSS の零クリアは起動プロトコルが定める仕事ではない。** `booting.rst` は BSS に触れていない。Linux は自分で零にしている

あわせて、上流の報告の調査で新しい問題が一つ見つかった。RAM が物理 0 番地から始まる機械では、最初の割り当てが 0 番地になりうる。`ukplat_memregion_alloc()` は 0 を返し、呼び出し側はそれを失敗と読む。05 の予約メモリの処理が 0 番地を予約域にするので表に出ていないだけで、05 のセル数の修正だけを入れて予約の処理を外すと、Pi 4 と Pi 5 の DT のどちらでも "Boot stack alloc failed" で止まる。差分 05 はこれを直していない。

### 2.6 SMP・1 GiB を超える RAM・0 番地 (差分 11〜14、2026-10-23 夕方)

- **(11) memory ノードの全バンク。** Pi 5 (8 GB) のファームウェアは RAM を 0〜0x3fc00000、0x40000000〜4 GiB、4〜8 GiB の 3 バンクで知らせる。最初のバンクだけを読むと 1 GiB 弱しか使えないので、すべてのノードのすべての `reg` を空き領域にした。初期ページテーブルの外の分は、これまでどおり `ukplat_mem_init()` が落とす
- **(11) 0 番地。** RAM が 0 番地から始まる機械では、最初の割り当てが 0 番地になり、`ukplat_memregion_alloc()` が 0 を返して呼び出し側が失敗と読む。0 番地のページは空き領域に入れないようにした
- **(12) 3 GiB まで写す。** 1〜3 GiB を Normal で写し、`bpt_unmap_mrd` を 3 GiB にした。3〜4 GiB は Pi 4 の周辺機器の窓なので Device のままにした
- **(15) 8 GiB まで写す。** さらに 4〜8 GiB を Normal で写し、`bpt_unmap_mrd` を 8 GiB にした。Pi 5 では 3〜4 GiB も RAM だが、ページテーブルでは Device なので、Pi の構成 (`KVM_VMM_RPI`) では FDT の処理がこの範囲を空き領域から外す (`FDT_MEM_HOLE_*`)。直接写像も同じく 3〜4 GiB を抜いた。RAM が 8 GiB に満たない機体 (Pi 4/5 の 1〜4 GB 版) では、何も無い範囲を Normal で写すことになる。投機的な読み出しで問題が起きないかは確かめていない (pi5 は 8 GB)
- **(13) 2 番目以降のコアの降格。** TF-A の PSCI `CPU_ON` は、2 番目以降のコアを EL2 で起こす。起動時のコアと同じ `el2_to_el1` を `lcpu_start` の先頭に入れた。QEMU は EL1 で起こすので、この経路は実機でしか通らない
- **(14) GICv2 の IPI の宛先。** `uk_lcpu_run()` は宛先のコアの MPIDR を渡し、GICv2 driver はそれを `1 << (cpuid % 8)` で CPU インタフェースの番号に読み替えていた。QEMU の virt では MPIDR が 0〜3 なので偶然合う。Pi 5 のコアは 0x000・0x100・0x200・0x300 (Aff1 で区別) なので、すべての IPI がコア 0 に届き、2 番目以降のコアは仕事を受け取れない。Linux の `gic_get_cpumask()` と同じく、各コアが CPU インタフェースの初期化のときに、バンク化された `GICD_ITARGETSR0` から自分の番号を記録し、それを宛先にした (上流へ報告済み)

**SMP で仕事を分ける。** Unikraft 0.21 のスケジューラは複数コアに対応していない (`lib/uksched/sched.c` に「SMP に対応したら」の TODO があり、上流の issue・PR にも取り組みは見当たらない)。そこで `uk_lcpu_run()` で各コアに直接仕事を渡す試験を作った (`CONFIG_APPRPIHELLO_PARWORK`、`parwork.h`)。決まった量の計算 (xorshift64* を 10^10 回、ネイティブの 1 コアで 29.6 秒) 4 単位を、1 コアで順に行う版 (`rpi-par1`) と、4 コアで 1 単位ずつ同時に行う版 (`rpi-par4`) で、結果がすべて期待値に合えば戻る。渡した仕事は 2〜4 番目のコアの割込みの文脈で走るので、長い仕事を渡すのは試験の便宜であって、アプリの書き方としては勧めない。

**4 GiB を超える RAM の試験。** `CONFIG_APPRPIHELLO_MEMTEST` は 256 MiB の塊を `uk_palloc` で最大 6 GiB 取り、全体に番地から決まる値を書いて読み戻す。合計 4 GiB 以上で、4 GiB より上の塊があり、3〜4 GiB に塊が無く、読み戻しが合えば戻る。切り分け用に、4 GiB より上の塊の数 × 20 秒待ってから戻る版 (`rpi-memtest-report`) も作った。UART が無くても、戻るまでの時間から数を読める。

確認用に、`rpihello` に SMP の試験を足した (`CONFIG_APPRPIHELLO_SMP`、defconfig `rpi-smp`・`qemu-virt-smp`)。`uk_lcpu_start()` で 2〜4 番目のコアを起こし、`uk_lcpu_wait()` で待ち、`uk_lcpu_run()` でそれぞれに関数を走らせて MPIDR を書かせる。すべてから返事が来れば `SMP: OK` を出し、来なければ再起動せずに止まる (UART が無くても「戻らない」で失敗が分かる)。

## 3. 使い方

```bash
bash setup-workdir.sh                 # ../base (../tools/setup-base.sh が作る) を写して patches-unikraft/ を当てる
bash build.sh rpi                     # 実機向け (終わったら PSCI で再起動)
for c in qemu-virt qemu-virt-gicv3 qemu-virt-reboot qemu-virt-smp qemu-virt-par4 qemu-virt-vcon rpi-noreboot; do bash build.sh $c; done
bash test-qemu.sh                     # QEMU 試験 13 通り
```

ビルドは Docker の arm64 Debian (trixie、gcc 14) で行う。Apple Silicon ではネイティブで、1 構成あたり約 10 秒。成果物は `build-artifacts/rpihello_<構成>.img` (Linux arm64 Image 形式) と `.dbg`。

| defconfig | VMM | 用途 |
|---|---|---|
| `rpi` | RPI | 実機。3 回の 1 秒待ちのあと PSCI で再起動 |
| `rpi-noreboot` | RPI | QEMU raspi4b |
| `qemu-virt` | QEMU | QEMU virt (EL1 / EL2 進入) |
| `qemu-virt-gicv3` | QEMU | QEMU virt + GICv3 (降格処理の GICv3 系統) |
| `qemu-virt-reboot` | QEMU | 実機用イメージの戻り道 (PSCI SYSTEM_RESET) の確認 |
| `fc` | FIRECRACKER | Pi 5 の Firecracker (P3)。ns16550、`console=ttyS0` が要る |
| `vz` | VZ | macOS の Virtualization.framework (M1)。コンソール無し |
| `vz-vcon` | VZ | 同上、virtio console に出力する (差分 18〜20) |
| `qemu-virt-vcon` | QEMU | PL011 なし、virtio console だけが出力先 (試験 11〜13、VZ と同じ形) |

アプリ (`main.c`) は nolibc で、シリアルに CurrentEL・MIDR・MPIDR・CNTFRQ・argv・メモリ領域の一覧を出す。そのあと `uk_sched_thread_sleep()` で 1 秒待ちを 3 回行う。待ちはアイドルスレッドの WFI からタイマ割込みで起きるので、generic timer と GIC-400 の割込みが通っていないとここで止まる。最後に `P1: OK` を出す。

## 4. QEMU での結果 (2026-10-23)

QEMU 11.0.0 (TCG)、Apple M3 / macOS 27.0.1。証拠は `evidence/qemu-*.log`。2026-10-23 夕方に試験 9 (SMP) を、2026-10-24 に試験 11〜13 (virtio console、空のコマンドライン) を足した。

| 試験 | 機械 | DT | 進入 | 結果 |
|---|---|---|---|---|
| 1 virt-el1 | virt, GICv2 | QEMU 生成 | EL1 | 合格 |
| 2 virt-el2 | virt, `virtualization=on`, GICv2 | QEMU 生成 | **EL2 → EL1** | 合格 |
| 3 raspi4b | raspi4b | 実機の `bcm2711-rpi-4-b.dtb` | **EL2 → EL1** | 合格 |
| 4 raspi4b-pi5dt | raspi4b | **Pi 5 実機の DT** (装置位置だけ付け替え) | **EL2 → EL1** | 合格 |
| 5 raspi4b-off0 | raspi4b | 実機の Pi 4 DT、`text_offset` を 0 に書き換え | **EL2 → EL1** | 合格 |
| 6 virt-el2-gicv3 | virt, `virtualization=on`, GICv3 | QEMU 生成 | **EL2 → EL1** | 合格 |
| 7 virt-el2-reboot | virt, `virtualization=on` | QEMU 生成 | EL2 → EL1 | 合格 (7 秒で PSCI 再起動、QEMU が自ら終了) |
| 10 virt-el2-par4 | virt (`virtualization=on`、GICv2、`-smp 4`) | QEMU 生成 | **EL2 → EL1** | 合格 (4 コアで仕事を分け、結果がすべて期待値どおり。`PARWORK: OK`) |
| 9 virt-el2-smp | virt (`virtualization=on`、GICv2、`-smp 4`) | QEMU 生成 | **EL2 → EL1** | 合格 (3 つのコアが起動して返事。`SMP: OK`) |
| 8 raspi4b-dirtyram | raspi4b | 実機の Pi 4 DT、BSS に当たる番地を 0xa5 で埋めて起動 | **EL2 → EL1** | 合格 (09 を外すと出力 0 バイトで止まる) |
| 11 virt-vcon-legacy | virt, GICv3, legacy の virtio-serial-pci をスロット 1 に (`addr=1`) | QEMU 生成 | EL2 → EL1 | 合格 (PL011 なし、出力は virtio console だけ。差分 18〜20 を外すと出力 0 バイトで止まる。Kconfig の修正は残した場合) |
| 12 virt-vcon-modern | virt, GICv3, modern の virtio-serial-pci (`disable-legacy=on`) | QEMU 生成 | EL2 → EL1 | 合格 (VZ と同じ形。差分 18〜20 を外すと出力 0 バイト。Kconfig の修正は残した場合) |
| 13 virt-vcon-emptycmdl | 12 と同じ、`-append " "` | QEMU 生成 | EL2 → EL1 | 合格 (argv[0] は既定の名前 `w`。ビルドの作業場所 /w から付く。差分 17 を外すと出力 0 バイト) |

試験 4 の DT は、Pi 5 実機のファームウェアが渡したもの (`/sys/firmware/fdt`) である。そこから個体識別子を消し、`soc` の `ranges` と uart10・GIC-400 の `reg` だけを raspi4b の装置位置に付け替えた ([`dtb/rpi5-on-raspi4b.dts`](dtb/rpi5-on-raspi4b.dts))。memory (2/2 セル、3 バンク)、reserved-memory、`/memreserve/`、chosen (ファームウェアが前に付ける Linux 向けの 23 語の bootargs、initrd)、aliases、psci は実機のままである。メモリ領域の一覧は次のとおりで、TF-A の 0–0x80000 と bootloader の nvram が予約になり、割り当て器はその直後から使っている。

```
000000000000-000000080000 reserved    ← reserved-memory/atf@0 (no-map)
000000080000-000000090000 stack
000000090000-000000100000 free
000000100000-000000191000 kernel      ← ログでは 3 行 (text・rodata・data) に分かれている
000000191000-000008000000 free
000008000000-00000802d000 dtb
00000802d000-00002da20000 free
00002da20000-00002f000000 initrd      ← chosen/linux,initrd-*
00002f000000-00003c000000 free
00003fd22000-00003fd23000 reserved    ← reserved-memory/nvram@0
```

試験 4 を付け替えなしの DT で走らせると、0x10_7d00_1038 (Pi 5 の uart10) で外部アボートになる。QEMU にその装置が無いからだが、裏を返せば `serial10` の別名解決、`ranges` の変換、Pi 5 の周辺機器の窓の写像までは正しく働いている。

試験 5 では、QEMU は `text_offset` が 0 のイメージを 0x200000 に置き、入口は 0x201804 だった。03 の修正前なら、コードが 64 バイトずれて壊れる配置である。

## 5. 実機 (Pi 5) で試す手順

### 5.0 1 回目の結果 (2026-10-23、pi5b) — 戻らなかった

| 時刻 | 出来事 |
|---|---|
| 06:20:31 | `pi-tryboot.sh prepare` (イメージ sha256 `967513ac…`) |
| 06:20 頃 | `reboot '0 tryboot'`。17 秒後に ssh 切断 |
| +827 s | 戻らず (ping・ARP とも応答なし)。通常の再起動は 1 分以内 |
| 06:35 | 人手で電源を入れ直し。元の設定で起動 (tryboot=0、`config.txt`・`cmdline.txt` の sha256 は実施前と同一)。`clean` 済み |

デバッグ用 UART も HDMI もつないでいなかったので、どこで止まったかは分からない。「main まで進み、3 回の 1 秒待ちを終え、PSCI で再起動する」のどこかで止まったことだけが確かである。候補は次の 4 つ。

1. ファームウェアがイメージを起動しなかった (読み込み番地、`os_check`、ヘッダの解釈)
2. 起動直後か UART の初期化前後で止まった
3. タイマ割込みが届かなかった (TF-A による GIC の割込みグループの設定。QEMU では再現しない)
4. PSCI `SYSTEM_RESET` が効かなかった

次に試すときは UART のログを取るのが確実である。UART が無い場合は、段階ごとにすぐ再起動するイメージを順に試して、戻ってくる最後の段階を探す (戻れば電源の入れ直しは要らない)。

### 5.0.1 2 回目: 段階ごとの再起動による切り分け (2026-10-23)

`KVM_DEBUG_RESET_AT=N` (差分 08) のイメージを順に tryboot した (`pi-checkpoints.sh`、記録は `evidence/pi-checkpoints.log`)。段階 N ですぐ生の SMC で PSCI `SYSTEM_RESET` を呼ぶ。QEMU virt (EL2 進入) では 7 段階とも狙った箇所で再起動することを確かめてある (`evidence/qemu-virt-el2-cp*.log`)。

| 段階 | 位置 | 結果 |
|---|---|---|
| cp1 | イメージの最初の命令 (EL2) | 113 秒で戻った |
| cp2 | EL1 に降りた直後 | 戻ったが 402 秒かかった |
| cp3 | 再配置と MMU 有効化の後 | 戻らない (9 分以上)。電源を入れ直した |

cp1 から、**ファームウェアはイメージを読み込んで入口に入り、EL2 からの PSCI `SYSTEM_RESET` も効く**ことが分かった。1 回目の失敗は「ファームウェアが起動しなかった」ためではない。

cp2 の 402 秒は Pi の起動履歴からは調べられなかった。Raspberry Pi OS の journald は `Storage=volatile` (`/usr/lib/systemd/journald.conf.d/40-rpi-volatile-storage.conf`) で、rsyslog も動いておらず、前の起動の記録が残らない。分かるのは測り方の側の事実だけである。当時の監視ループは 300 秒を過ぎたら新しい ssh を出さないので、402 秒で返った最後の ssh は 1 回で 100 秒以上かかっている。`ConnectTimeout=4` は TCP の接続にしか効かず、つながった後に相手が応答しなければ ssh は待ち続ける。したがって 402 秒には ssh の待ちが含まれている疑いが強い。ただし、EL1 からの SMC が効かずに別の要因で後から再起動した、という可能性も消せていない。

**測り直し (08:17〜08:28)。** 時刻は Pi 自身の起動時刻 (`/proc/stat` の btime) で取った。電源を切らない再起動では Pi の RTC と NTP の時刻が保たれ、Mac と Pi の時計は秒まで一致していた。

| 段階 | 再起動の指示 → 新しいカーネルの起動 | ssh が通るまで |
|---|---|---|
| cp1 | **27 秒** | 148 秒 |
| cp2 | **27 秒** | 458 秒 |
| (08:00 の cp1、監視の不具合で「戻らない」と誤記録) | 37 秒 | — |

**EL1 からの SMC による PSCI `SYSTEM_RESET` も、EL2 からと同じ速さで効く。** 402 秒や 458 秒は Unikraft とは無関係で、Mac から Pi へ ssh が通るまでの遅れである。Pi は eth0 (.62) と wlan0 (.65) が同じ /22 にいる。cp2 の後の起動では、eth0 はカーネルの起動 14 秒後に .62 を得ていたが、.62 への ssh は 458 秒まで通らなかった。.65 へは TCP はつながるが、ssh のバナーの後で止まる。.62 の ARP が wlan0 側の MAC を指している間は同じ止まり方をすると見られる (2 つの NIC が同じサブネットにいるときの ARP flux)。最初の監視が頼った ping も、再起動の間ずっと応答が返り続けていて当てにならなかった。

**cp3 のやり直し (08:47〜09:08、待ち 20 分)。** 戻らなかった。今回は 20 分たっても .62・.65 のどちらも応答せず、.62 の ARP は incomplete だった。ssh が遅れただけの cp2 とは違い、本当に止まっている。**止まった場所は、cp2 (EL1 に降りた直後) から cp3 (再配置と MMU 有効化の後) の間で確定した。** この区間でしていることは、イメージ全体のキャッシュ無効化、ブート用スタックの設定、`do_uk_reloc`、`VBAR_EL1` の設定、`start_mmu` である。

この区間で、QEMU や KVM と実機で違いうる点を確かめた結果は次のとおり。

- MMU の設定 (MAIR・TCR・SCTLR) は、以前にこの A76 上の KVM で動いていた値と同じである。TCR は `EPD1` を立てており、リセット値が不定の `TTBR1_EL1` を辿ることもない
- 再配置表の終端 (`r_sz = 0`) はイメージのファイル内にある。`do_uk_reloc` が使う BSS の変数 (`rt_baddr`) も、読む前に書いている。KVM の arm64 プラットフォームは BSS を零クリアしない (Xen だけがする) が、この区間では BSS が零であることに頼っていない

次の切り分けは、この区間をさらに細かく分けるか、UART でログを取るかである。

上の測り直しの時点では、**cp3 と 1 回目 (完全版) の結果は疑わしい**としていた。どちらも ssh と ping だけで判断し、9〜14 分で電源を入れ直したので、実際には再起動していた可能性がある。btime で確かめ直す必要がある。監視は btime と、1 回 10 秒で打ち切る ssh に改めた。

### 5.0.2 原因: BSS が零クリアされていなかった (2026-10-23)

cp2 と cp3 の間をさらに分けて試した (09:27〜09:43)。

| 段階 | 位置 | 結果 |
|---|---|---|
| cp21 | イメージのキャッシュ無効化の後 | **28 秒で戻った** |
| cp22 | `do_uk_reloc` の後 (MMU はまだ無効) | **戻らない** (15 分、.62 の ARP は incomplete) |

止まった場所は、ブート用スタックの設定から `do_uk_reloc` の終わりまでの間である。逆アセンブルすると、`do_uk_reloc_kmrds` → `ukplat_memregion_get` → `ukplat_bootinfo_get()` を呼んでいた。最後の関数は結果を `bi_bootinfo` にキャッシュし、それが空 (0) のときだけ本物の bootinfo を探す。**`bi_bootinfo` は BSS にある** (`0x33f048 b bi_bootinfo`)。

Unikraft の KVM arm64 プラットフォームは BSS を零クリアしない (Xen だけがする)。仮想機械の RAM は最初から零なので、これまで表に出なかった。実機では BSS に前の中身が残っている。そのため `bi_bootinfo` はでたらめな非零のポインタになり、そのまま返る。`do_uk_reloc_kmrds` はでたらめな「メモリ領域の一覧」を辿って、でたらめな番地に再配置を書き込み、止まる。`VBAR_EL1` もまだ設定されていないので、例外になっても行き先は不定である。

**QEMU で再現した。** BSS に当たる番地 (raspi4b では 0x13e000 から) を QEMU の generic loader で 0xa5 に埋めてから起動すると、修正前のイメージは何も出さずに止まり、修正後は `P1: OK` まで進む (試験 8 `raspi4b-dirtyram`)。

**修正 (09)。** 入口で、キャッシュ無効化の直後、ブート用スタックを使う前に、`[__bss_start, _end)` を 16 バイトの整列ストアで零にする。両端はページ境界で、MMU 無効 (Device 扱い) でも安全である。起動プロトコル (`booting.rst`) は BSS に触れておらず、`image_size` バイトを空けておくことだけを求める。Linux は自分で BSS を零にする。仮想機械で動かすときも、零クリアは無害である (時間の費用は測っていない)。

### 5.0.3 修正後の実機結果 (2026-10-23 09:51〜09:59) — 全段階が戻った

09 を入れたイメージで、残りの段階と完全版を順に tryboot した (`pi-checkpoints.sh 22 23 3 4 5 6 7 full`)。時刻は Pi の btime による。

| 段階 | 位置 | 指示 → 新しいカーネルの起動 |
|---|---|---|
| cp22 | `do_uk_reloc` の後 | 27 秒 |
| cp23 | `VBAR_EL1` の後 | 23 秒 |
| cp3 | MMU 有効化の後 | 25 秒 |
| cp4 | early init の後 (DTB 解析、コンソール登録) | 27 秒 |
| cp5 | GIC-400 と起動 CPU の初期化の後 | 24 秒 |
| cp6 | `main()` の先頭 | 118 秒 (外れ値。Linux の終了か起動が遅れたとみられる) |
| cp7 | 1 回目の 1 秒待ちの後 (タイマ割込みが GIC 経由で届いた) | 21 秒 |
| **full** | 完全版: 3 回の 1 秒待ち + 3 秒待ちのあと、Unikraft の PSCI ドライバで再起動 | **26 秒** |

**P1 の目標 (Pi 5 のベアメタルで Unikraft を起動する) は、観察できる範囲で達成した。** 完全版が自力で戻るには、次のすべてが要る。

- EL2 から EL1 への降格
- PIE の再配置と MMU の有効化
- DTB の解析 (memory、予約域、PSCI)
- コンソール (PL011) の登録
- GIC-400 の初期化
- スケジューラの起動と `main()` への到達
- generic timer の割込みによる 3 回の時限待ち
- DT から見つけた PSCI (smc) による `SYSTEM_RESET`

途中で落ちた場合、Unikraft は `uk_pm_syscrash` → PSCI `SYSTEM_OFF` に進むので、自力では戻らない。

未確認なのは、UART に文字が正しく出ているかどうか (ボーレートの設定はファームウェア任せ) だけである。

1 回目 (完全版、06:20) が戻らなかったのも、cp3 が戻らなかったのも、同じ BSS の問題で説明がつく。

### 5.0.4 SMP と 1 GiB を超える RAM (2026-10-23 夕方、pi5)

| 時刻 | イメージ | 結果 |
|---|---|---|
| 17:45 | `rpihello_rpi-smp` (差分 14 の前) | **戻らない** (電源を入れ直した)。原因は差分 14 の GICv2 の IPI の宛先 |
| 18:02 | `rpihello_rpi-smp` (差分 14 の後、sha256 `65e475c8…`) | **32 秒で戻った**。4 コアとも起動して返事した (失敗なら戻らないイメージ) |
| 18:03 | `sqlite_rpi-size1000` (speedtest1、最大 924 MB) | **132 秒で戻った**。最初のバンクに収まらない量を使って完走した |
| 18:37 | `sqlite_rpi-size400-heap` (MEMSYS5、1 GiB − 64 KiB の領域) | 53 秒で戻った |

時刻は Pi の btime による。speedtest1 の結果は [`../rpi-sqlite-port/README.md`](../rpi-sqlite-port/README.ja.md) §3.4。

**監視の注意。** pi5 でも、Pi が戻った後に Mac から ssh が通るまで 6〜10 分かかることが 2 回あった。Pi の側は起動後 12 秒で eth0 に .65 を得て sshd も待ち受けていたので、遅れは Mac と Pi の間の経路 (ルータ) にあるとみられる。`pi-checkpoints.sh` は判定を btime で行い、問い合わせは指示の 45 秒後から始め、`WAIT` を長め (例: 1800) に取る。ルータでの DHCP 予約もまだである。

### 5.0.5 4 コアへの仕事の分配と、4 GiB を超える RAM (2026-10-23 夜、pi5、DHCP 予約後)

| 時刻 | イメージ | 結果 (指示から新しいカーネルの起動まで) |
|---|---|---|
| 20:05 | `rpihello_rpi-memtest` (成功の条件が 24 塊ちょうど) | **戻らない** (電源を入れ直した) |
| 20:27 | `rpihello_rpi` (差分 15 のページテーブル) | 37 秒で戻った。起動そのものは通る |
| 20:28 | `rpihello_rpi-par4` (4 コアで 1 単位ずつ) | **58 秒で戻った** |
| 20:29 | `rpihello_rpi-par1` (1 コアで 4 単位) | **180 秒で戻った** |
| 20:33 | `rpihello_rpi-memtest-nowrite` (割り当てだけ、条件は 24 塊) | **戻らない** (電源を入れ直した) |
| 20:47 | `rpihello_rpi-memtest-report` (4 GiB より上の塊 × 20 秒待つ) | **328 秒で戻った** → 14〜15 塊 (約 3.5〜3.75 GiB) |
| 20:54 | `rpihello_rpi-memtest` (条件を「合計 4 GiB 以上、4 GiB より上を含む」に直した) | 27 秒で戻った |

- **4 コアへの仕事の分配は実機で動く。** どちらの版も戻ったので、結果はすべて期待値どおりである。4 コア版は 1 コア版より約 2 分早く終わり、4 単位が同時に進んでいる。1 単位の時間は、固定費を 37 秒とすると 1 コア版から約 36 秒 (ネイティブは 29.6 秒)。CPU の周波数は、2026-10-24 にベアメタルでもネイティブと同じ 2.40 GHz であることを確かめた (`../ARM_NATIVE_BENCHMARK.md`)
- **4 GiB を超える RAM は実機で使える。** 4 GiB より上で 256 MiB の塊が 14〜15 個 (最大 16 個) 取れ、6 GiB 近くを書いて読み戻して誤りが無く、3〜4 GiB には塊が置かれなかった (どれかが崩れていれば戻らない)
- **最初の 2 回の失敗は、試験の条件の厳しすぎだった。** binary buddy は渡された領域ごとに先頭へ管理情報を置くので、空き領域が 3 つに分かれる Pi 5 では 256 MiB の塊が領域ごとに減り、「6 GiB = 24 塊」に届かなかった。QEMU (領域が 1 つ) では 24 塊取れていた。条件を直した版は戻った

### 5.0.6 Firecracker (P3) と Virtualization.framework (M1) (2026-10-23 夜)

- **Firecracker。** defconfig `fc` (`KVM_VMM_FIRECRACKER`、Lxboot + PIE、ns16550、GICv2) の hello を、pi5 の Firecracker v1.17.0 で起動した。`P1: OK` まで出た (MIDR 0x414fd0b1、CNTFRQ 54 MHz)。シリアルは `boot_args` に `console=ttyS0` が要る。上流の Firecracker 構成に足したのは defconfig だけで、新しい差分は要らなかった (差分 01〜15 の上で動く。どの差分が要るかは 2026-10-24 に切り分けた。下記)。speedtest1 の結果は [`../rpi-sqlite-port/README.md`](../rpi-sqlite-port/README.ja.md) §3.5
- **Virtualization.framework。** defconfig `vz` (差分 16) の hello は、1 秒の待ち 3 回を含めて 3.2 秒で止まった。コンソールが無いので、結果は時間で読む ([`../mac-vz-port/README.md`](../mac-vz-port/README.ja.md))
- 差分 16 は `entry64.S` と `plat/kvm/Config.uk` も触るので、QEMU の 10 通りを走らせ直し、すべて合格した
- **2026-10-24: VZ の virtio console に出力できるようになった** (差分 17〜20)。`vz-vcon` の hello は、バナー、MIDR 0x610f0000 (Apple のコア)、CNTFRQ 24 MHz、メモリ領域、1 秒の待ち 3 回、`P1: OK` まで出した (`../mac-vz-port/evidence/vz-hello-console-20261024.log`)。QEMU の試験を 13 通りに増やし (11〜13 は virtio console と空のコマンドライン)、すべて合格した。差分 17 を外すと試験 13 が、18〜20 を外すと (Kconfig の修正は残した場合) 11・12 が落ちる
- **2026-10-24: Firecracker に要る差分は 04 だけ。** 差分を当てていない木では、Firecracker の PIE の hello は何も出さずに止まる (上流の #1062 と同じ症状)。04 だけを当てると `P1: OK` まで動き、すべて当てて 04 だけ外すと止まる。03 と 09 は無くても動いた。記録はこのリポジトリに入れていない

### 5.0.7 SD カードを読む (読むだけ、2026-11-03)

**目的。** ベアメタルでファイルを書くアプリや大きなデータ (llama.cpp のモデルなど) を使うには、SD カードのドライバが要る。その最初の段として、ベアメタルから SD カードを正しく読めるかを確かめる。

**手段。** pi5 の SD カードには Linux のルート FS がある。壊さないように、読むだけのプローブ (`sdprobe.c`、`defconfigs/rpi-sdprobe`) にした。使うコマンドは CMD0・2・3・7・8・9・17・55 と ACMD41 だけで、カードに書くコマンド (CMD24・25 など) は無い。電源、信号の電圧、制御器の全体のリセットには触れない。制御器は BCM2712 の SDHCI (DT の `/soc@107c000000/mmc@fff000`、host 0x1000fff000) で、ファームウェアが渡したときの基準のクロックは 200 MHz だった (capabilities)。400 kHz でカードを識別し、25 MHz・1 ビットで CMD17 (1 ブロックずつ、PIO) で読む。MBR、2 つのパーティションの先頭、パーティション 2 の先頭 1 MiB の CRC32 を、Linux が `/dev/mmcblk0` から読んだ値と比べる (`sdprobe-check.sh`)。

**結果。**
- 1・2 回目 (06:12・06:31) は Pi が戻らず、人が電源を入れ直した。2 回目は UART0 で、プローブが最後まで進んで (rc=0) から SError で落ちたのが見えた (`evidence/sdprobe-20261103-0631.txt`)。Unikraft は落ちたあと PSCI の SYSTEM_OFF を呼び、Pi 5 ではこれで基板の電源が切れてウォッチドッグも止まる。落ちたら PSCI のリセットを呼ぶようにし (`UK_PM_EVENT_SYSCRASH` の受け手)、各段の後で保留中の SError を受け入れて、どの段で起きたかが分かるようにした
- 3 回目 (06:52) は、制御器の cfg の側 (0x1000fff400〜0x1000fff5ff) を読んだ直後に SError で落ち、自分で再起動して Linux に戻った。cfg の側は読まないことにした (この回の記録に cfg の写しがある)
- 4・5 回目 (06:57・07:02) は最後まで進んだ。カードの容量 (500,695,040 セクタ)、MBR、セクタ 0〜7 は Linux と同じだった。パーティション 1 の先頭 8 セクタのうち 2 つ (FAT のブートセクタと FSInfo)、パーティション 2 の先頭 2,048 セクタのうち 13 個 (ext4 のスーパーブロックとグループ記述子の範囲) が違った。どれもマウントのたびに書き換わる場所で、それ以外の 2,049 セクタは同じだった (`evidence/sdprobe-20261103-0702.txt`)
- 読みの速さは 1 MiB で 0.82 秒 (約 1.3 MB/s。25 MHz・1 ビット・PIO)
- 戻った Linux の dmesg に SD の I/O エラーは無く、ルート FS は読み書きでマウントされた

**結論。** ベアメタルから SD カードを読める。次は 4 ビットの幅と速いクロック、ADMA、Unikraft の ukblkdev への登録と、ファイルシステムである。書き込みは、ルート FS の無いカードで試すまで足さない。

### 5.0.8 SD カードを ukblkdev のブロックデバイスにする (読むだけ、2026-11-03)

**目的。** §5.0.7 のプローブを、アプリが Unikraft の標準の口 (ukblkdev) から使えるドライバにし、速くする。

**手段。** `rpisd.c` (`CONFIG_APPRPIHELLO_RPISD`)。§5.0.7 と同じく読むだけで、デバイスを `O_RDONLY` として登録し、書きの要求は `-EROFS` で返す。カードに書くコマンドは持たない。
- カードの識別は §5.0.7 と同じ。その後 ACMD6 (バス幅の設定。データは変えない) で 4 ビットにし、25 MHz で読む。速いクロック (50 MHz 以上) はカードの速さを切り替える CMD6 が要るので、まだ入れていない
- 読みは CMD18 (自動の CMD12 つき) を ADMA2 で行う。DMA は BSS の中の受け皿 (128 KiB) に取り、呼び出し元の領域へ写す。呼び出し元の領域は、`RPI_HEAPSPREAD` のように物理番地と違う仮想番地にあることがあるためである。SD の制御器から見たメモリは物理番地のままである (DT に `dma-ranges` が無い)。`CONFIG_APPRPIHELLO_RPISD_PIO` で PIO (CMD17) にもできる
- 要求は `submit_one` の中で待って終える (割込みは使わない)
- 試験 `rpisd-test.c`: ブロックデバイスの口で、§5.0.7 と同じセクタを読み、パーティション 2 の先頭 64 MiB を 1 MiB ずつ読み (CRC32 を MiB ごとに残す)、書きの要求が断られることを確かめる。`IMG=build-artifacts/rpihello_rpi-rpisd.img bash sdprobe-check.sh` で、Linux が読んだ値と比べる

**結果** (各 1 回、`evidence/sdprobe-20261103-1217.txt` (ADMA2)・`1221` (PIO)):

| | ADMA2 | PIO |
|---|---|---|
| 1 MiB | 0.110 秒 | 0.623 秒 |
| 64 MiB | 6.31 秒 (10.6 MB/s) | 32.7 秒 (2.0 MB/s) |
| 容量、MBR、セクタ 0〜7 | Linux と同じ | Linux と同じ |
| パーティション 2 の先頭 64 MiB | 58 MiB が同じ、6 MiB が違う | 同じ 6 MiB が違う |
| 書きの要求 | `-EROFS` | `-EROFS` |

- 違った 6 MiB (0〜3 MiB 目、21・27 MiB 目) は、どれも ext4 のメタデータだった。0〜3 MiB 目はスーパーブロック・グループ記述子・ビットマップ、21・27 MiB 目は flex group の inode の表の範囲 (403〜約 8,466 ブロック目) で、どのファイルのデータでもない (`debugfs icheck`)。Linux が起動のたびに書き換える場所で、ADMA2 と PIO の 2 回とも同じ 6 MiB だった
- ADMA2 は 25 MHz・4 ビットの上限 (12.5 MB/s) の約 85% で、PIO の約 5 倍速い
- 最初の PIO の回 (`1212`) は 64 MiB の途中でウォッチドッグに再起動された。1 MiB ずつの読みで、ウォッチドッグを延ばす条件 (1 回の呼び出しで 8 MiB ごと) が成り立たなかったためで、MiB ごとに延ばすように直した

**残り。** ファイルシステムは、読むだけの FAT32 を `../rpi-sd-port` に書いた (`fatro.c`。ブートパーティションのファイルが Linux と一致した)。速いクロック (CMD6)、割込み、書き込み (ルート FS の無いカードで) はまだである。`rpisd.c` の設定の名前は、`../rpi-sd-port` と共用にするため `RPISD_PIO`・`RPISD_DMA_OFFSET` にした。

### 5.1 手順

`pi-checkpoints.sh` が `pi-tryboot.sh` で tryboot を使う。`config.txt` などには書き込まず、1 回だけ `tryboot.txt` (`kernel=uk-rpihello.img`、`os_check=0`、`enable_uart=1`、`uart_2ndstage=1`) で起動する。

```bash
bash build.sh rpi
bash pi-checkpoints.sh full      # 既定の接続先は開発専用の pi5。用意・tryboot・btime での判定・片付けまで行う
```

- **接続先。** 既定は開発専用の Pi 5 (`pi5`、192.0.2.10、有線だけ)。別の機体なら `PI=` と `PI_ADDRS=` で指す
- **観察手段。** 出力はデバッグ用 UART 端子 (3 ピン JST、115200 8N1) に出るので、USB シリアル (Raspberry Pi Debug Probe など) があれば全ログが取れる。無くても、**人手なしで Linux に戻ってくること自体が合格の証拠になる**。途中で止まれば戻らないからで、戻るには main 到達、3 回のタイマ割込み、PSCI `SYSTEM_RESET` がすべて要る。
- **止まった場合。** 誰かが電源を入れ直す必要がある。電源断で tryboot の指定は消え、元の設定で Linux が起動する。
- **未確認の前提。**
  - ファームウェアがこのイメージをどこに置くか。`text_offset` を守っても無視しても動くようにはしてある
  - `enable_uart=1` で uart10 のボーレートが設定済みになるか。PL011 driver はボーレートを設定しない
  - Pi 5 の TF-A の `SYSTEM_RESET` が tryboot と組み合わさって元の設定に戻るか

## 6. 残り・既知の制限

- 使う RAM は 8 GiB まで (3〜4 GiB を除く)。8 GiB に満たない機体では、何も無い範囲を Normal で写している。SMP は Pi 5 で 4 コアの起動、IPI、`uk_lcpu_run()` による仕事の分配まで確認した。スケジューラは 1 コアで、アプリのスレッドを他のコアに配る仕組みは無い
- ストレージのドライバは無い。ネットワーク (RP1 の Ethernet) は [`../rpi-net-port/`](../rpi-net-port/README.ja.md)、GPIO 14/15 の UART0 への出力は `../rpi-net-port/rpiuart0.c` にある。P2 (initrd 上の SQLite) は initrd の取り込みまでは DT で確認済み (試験 4)
- 03・04・05・07・09・11 (0 番地)・14 は Pi に依らない修正なので、上流へ出す候補である。09 は上流の issue #360 として既に報告され、同じ方針の修正 PR #443 が 2022 年から止まっている。03 はほかの Lxboot イメージすべてにも効く (QEMU の読み込み番地は変わらない)
- 差分は `workdir/` の写しにだけ当て、`../base/unikraft` には当てていない。すべてのポートに要る差分は `../upstream-patches/unikraft/` に置く
