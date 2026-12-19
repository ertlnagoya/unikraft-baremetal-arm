[English](README.md)

# rpi-net-port — Unikraft (lwIP) のネットワークを ARM の各経路で (P4)

- 作成日: 2026-10-24
- 位置づけ: Unikraft のネットワークは、初めは Pi 5 の KVM (QEMU、virtio-net + vhost) で使った。ここでは、それ以外の経路 (Virtualization.framework・Firecracker、後に Pi 5 のベアメタル) で Unikraft のネットワークを動かす
- 状態: QEMU・Firecracker・Virtualization.framework で動いた (§2)。**Pi 5 ベアメタルでも、自作のドライバ (`rp1gem.c`) で RP1 の Ethernet が動き、DHCP・HTTP・TCP の送受信が通った** (§3・§4)。有線の客で、送受信とも 1 GbE の上限近くまで出て、HTTP の要求の速さはネイティブ・KVM より速い (§4.3)。同じドライバで nginx も動く ([`../rpi-nginx-port/`](../rpi-nginx-port/README.ja.md))

## 1. 中身

- `main.c`: lwIP のソケットで 3 つのポートを待つ小さなサーバ。1 本のスレッドで `poll()` を回す
  - 8080: HTTP。要求ごとに固定の応答 (本文 64 バイト、keep-alive)
  - 5001: sink。受け取って捨て、閉じられたら量と帯域を出す
  - 5002: source。256 MiB を送って閉じる
- defconfig: `qemu-virt` (virtio-net-pci、legacy と modern の両方)、`fc` (virtio-mmio)、`vz` (modern の virtio-net-pci、コンソールは virtio console)、`rpi`・`rpi-static` (Pi 5 のベアメタル、RP1 の Ethernet、DHCP・静的なアドレス、ポーリング)、`rpi-irq` (同じく割込み。比較に使う版)。切り分け用に `vz-poll` (割込みを使わない)、`vz-debug` (ドライバの uk_pr_debug を出す、`APPRPINET_DRVDEBUG`)、`rpi-notxgroup` (送りの記述子の待ちを外す)、`rpi-txdump` (送りが止まったときの記述子の環を残す)、`qemu-virt-wnd` (lwIP の TCP の窓を 2 MiB に)、`rpi-txterm` (終端の記述子、32 枠)、`rpi-txterm-nowrite` (隙間だけ)、`rpi-extbd`・`rpi-txcsum` (送りが止まる件の切り分け)、`rpi-100`・`rpi-10` (リンクを 100・10 Mbit/s に)
- Pi 5 のベアメタルの標準の設定 (`rpi`・`rpi-static`・`rpi-irq`): 送りは終端の記述子を書き (TXTERM)、送りの環は 128 枠、受けの環は 1024。`rpi-irq` は送りの止まり残しを 2 ms ごとに叩き直すスレッドも使う (§4.4)
- Pi 5 のベアメタル用のファイル:
  - `rp1gem.c`: RP1 の Ethernet (Cadence GEM) のドライバ (§4)。切り分け用の設定 EXTBD (拡張記述子)・TXCSUM (送りのチェックサムを GEM が作る) と defconfig `rpi-extbd`・`rpi-txcsum` は §5 の 1
  - `rpirng.c`: ハードウェアの乱数 (§4.1・§4.3)
  - `rpiwdt.c`: ウォッチドッグ (§4.3)
  - `ramlog.c`: 出力を RAM にも写す (切り分け用、`APPRPINET_RAMLOG`。読むのは `../rpi-baremetal-port/pi-ramlog.py`)
  - `rpiuart0.c`: 出力を 40 ピンの GPIO 14/15 の UART0 にも出す (`APPRPINET_UART0`、defconfig `rpi-uart0`。§4.5)
- 比較の手順 (§4.2・§4.3):
  - サーバを動かす: `run-native.sh`・`run-kvm.sh`・`run-baremetal.sh`
  - 客: `compare-client.sh` (Mac、ab)・`compare-remote.sh` (有線の Linux の客、wrk。`CLIENT_HOST` で指定)
  - ネイティブのビルド: `build-native.sh`
  - 仮想化の送受信の切り分け (QEMU の vhost あり・なし、1・2 コア): `run-tap-compare.sh` (§4.4 の 4)
- lib-lwip は `RELEASE-0.21.0` (`ec55ae1`) で、`../tools/setup-base.sh` が取り、`../rpi-baremetal-port/setup-workdir.sh` が写す。ビルド時に lwIP の本体を GitHub の unikraft/fork-lwip の `UNIKRAFT-2_1_x` ブランチの zip で取る (版は 2026-12-19 まで固定されていなかった。今は `../tools/fetch-lib-sources.sh` が、中身の同じコミット bef26c4 に固定している。2026-10-24 に取ったものの sha256 は `1cf15ac8a70946f49327cfa4bc6923555b8c4ceeb11e4dc4f20e530b674403af`)
- zip を展開するので、Docker のイメージ (`uk-build:trixie`) に `unzip` を足した。既にあるイメージは build.sh が作り直さないので、`docker build -t uk-build:trixie -f ../rpi-baremetal-port/Dockerfile.build ../rpi-baremetal-port` で作り直す

```bash
bash build.sh qemu-virt
qemu-system-aarch64 -accel hvf -cpu host -M virt -smp 1 -m 512M -nographic \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18080-:8080 -device virtio-net-pci,netdev=n0,disable-legacy=on \
  -kernel build-artifacts/net_qemu-virt.img
curl http://127.0.0.1:18080/
```

## 2. 確かめたこと (2026-10-24)

HTTP の応答、source (ゲストから 256 MiB を送る)、sink (ゲストへ送る) を 1 回ずつ試した (`run-qemu.sh`・`run-vz.sh`・`run-fc.sh`)。帯域は 1 回きりの参考値で、条件はそろえていない。記録は `evidence/` (差分 22 の最後の版で 19:40〜19:41 に取り直したもの)。

| 経路 | デバイス | 結果 | source | sink |
|---|---|---|---|---|
| QEMU/HVF (Mac、slirp) | virtio-net-pci (legacy) | 動いた | 1.41 Gbit/s | 1.43 Gbit/s (64 MiB) |
| QEMU/HVF (Mac、slirp) | virtio-net-pci (modern、`1af4:1041`) | 動いた (差分 19 の modern の virtio-pci) | 1.41 Gbit/s | 1.43 Gbit/s (64 MiB) |
| Virtualization.framework (Mac、NAT) | modern の virtio-net-pci | **差分 22 で動いた** | 3.31 Gbit/s | 1.82 Gbit/s (256 MiB) |
| Firecracker v1.17.0 (Pi 5、tap) | virtio-mmio | 動いた | 0.44 Gbit/s | 4.04 Gbit/s (256 MiB) |

帯域はゲストが出す `P4: source/sink ... mbit_s=` で、ゲストの時計による。同じ日の前の回 (記録なし) では VZ の source が 2.74 Gbit/s などで、1 回ごとのばらつきは大きい。

### 2.1 VZ で動かすまでに分かったこと

- **VZ の DTB には `rng-seed` が無い。** lwIP は起動時に乱数を要るので、`Could not obtain randomness (-19)` で落ちた。乱数の種をコマンドラインで渡す (`random.seed=[0x… ×8]`、要素は空白で区切る)
- **コマンドラインの先頭の語はプログラム名 (argv[0]) になる。** `random.seed=…` を先頭に書くと読まれない。またライブラリ引数の区切り `--` の後にも語が要る (`rpinet random.seed=[…] -- run`)
- **VZ の virtio-net は、ドライバの選んだ機能を断っていた (差分 22)。** 状態が ACK|DRIVER (0x3) のままで、FEATURES_OK も DRIVER_OK も立たず、送ったものは何も処理されなかった。Unikraft の virtio-net は FEATURES_OK を読み戻さないので、黙って進んでいた。切り分けで分かった原因は 2 つ:
  - デバイスの出していない `VIRTIO_NET_F_GUEST_ANNOUNCE` を、ドライバがいつも選ぶ (QEMU は出すので問題にならなかった)
  - VZ は `VIRTIO_NET_F_HOST_TSO4`・`HOST_TSO6` を出すのに、ドライバがそれを選ぶと断る (TSO4 だけでも、TSO4 と TSO6 の両方でも断った。外すと受け入れた)
  - 差分 22: 選ぶ機能をデバイスの出したものに限り、FEATURES_OK を読み戻し、断られたら TSO を外してやり直す (やり直しでは、状態の ACK・DRIVER・FEATURES_OK をまとめて書く。MMIO の経路は状態を OR せずにそのまま書くため)。QEMU の legacy・modern では断られないので、動作は変わらない
  - 残る点: `info_get` は機能の取り決めの前に呼ばれ、デバイスの出した機能を見て TSO4 を出すので、やり直しで TSO を外しても TSO4 を出したままになる。lwIP は TSO を使わないので実害は無い
- IP アドレスは macOS の DHCP の記録 (`/var/db/dhcpd_leases`) から MAC アドレスで引く。lwIP の割り当ての表示は、virtio console が使えるようになる前に出るので見えない

### 2.2 Firecracker

Pi に一時的な tap 装置を作り (`sudo ip tuntap`、終わったら消す)、ゲストには静的な IP アドレスを渡す (`netdev.ip=172.30.0.2/24:172.30.0.1`、`CONFIG_LIBUKNETDEV_EINFO_LIBPARAM`)。送信 (source) が受信の 1/9 と遅かった。原因は、`run-fc.sh` が Firecracker のプロセス全体を 1 コア (`taskset -c 1`) に固定し、vCPU と、virtio-net の送りを処理する VMM のスレッドが同じコアを取り合っていたこと (§4.3 の 7)。`CPUS=1,2` で分けると送信は 3.4 倍になった。

## 3. Pi 5 ベアメタル (2026-10-24 夕方)

Pi 5 の Ethernet は、RP1 (PCIe の先の南橋) の中の Cadence GEM (MACB) で、PHY は BCM54213PE。ベアメタルの Unikraft から確かめるプローブを作った (`../rpi-baremetal-port/rp1probe.c`、defconfig `rpi-rp1probe`)。tryboot.txt に `pciex4_reset=0` を足して 8 回起動し、8 回とも自力で戻った。記録は `../rpi-baremetal-port/evidence/rp1probe-20261024.txt` (1〜4 回目は前の版のプローブ) と `rp1-regs-*.txt`。

```bash
cd ../rpi-baremetal-port && bash build.sh rpi-rp1probe
TRYBOOT_EXTRA="pciex4_reset=0" bash pi-checkpoints.sh build-artifacts/rpihello_rpi-rp1probe.img
ssh pi5 "sudo python3 -" < pi-result.py      # 結果
ssh pi5 "sudo python3 -" < pi-dump.py        # RP1 のレジスタの写し (Linux の下の値は tools/rp1dump.py)
```

| 確かめたこと | 結果 |
|---|---|
| Linux と同じ番地 (CPU 0x1f00000000 → PCIe 0) で RP1 を読む | `0xdeaddead` (RC が「応答なし」に返す値)。例外にはならない |
| PCIe の RC (0x1000120000) | ID 0x271214e4 (Broadcom 2712)、**リンクは上がっている** (PCIE_STATUS の bit 4・5) |
| ファームウェアの送り側の窓 | **CPU 0x1c00000000〜0x1c3fffffff → PCIe 0x80000000** (Linux の設定とは違う) |
| その窓で RP1 を読む | **chip id 0x20001927・GEM の module id 0x00070109** (Linux の記録と同じ) |
| ファームウェアの受け側の窓 | RC_BAR2 に PCIe 0 から 64 GiB (0x15) |
| RP1 の設定空間 | `0xffffffff`。RC のバス番号が 0 のまま (ファームウェアが列挙していない)。BAR は設定済みなので困らない |
| Linux の下とのレジスタの違い | PHY のリセットのピン (GPIO 32) のパッドの出力禁止 (bit 7)、Ethernet の送りと TSU のクロック (0x18084・0x18144 など) が止まっている、GEM が止まっている |
| クロックを点け、パッドの出力禁止を外し、リセットを解く | **PHY がアドレス 1 で応えた** (ID 0x600d・0x84a2 = BCM54213PE)。自動交渉をやり直すと 3.2〜4.2 秒でリンクが上がり、相手は 1000 Mbit/s 全二重 |
| RC の受け側の窓を PCIe 0x10_0000_0000 からにずらし、GEM で DHCPDISCOVER を送る | **送った 2 枠が出て、LAN の DHCP サーバの OFFER を受けた** (192.0.2.10、Linux と同じ MAC なので同じアドレス)。受けた枠の中身が読めたので、DMA (0x10_0000_0000 + 物理番地) も通る |

- RP1 の DMA は、ホストのメモリを 0x10_0000_0000 + 物理番地で指す (DT の rp1 の `dma-ranges`。Linux の下でも GEM の記述子の番地の上位は 0x10)。ファームウェアの受け側の窓 (PCIe 0〜64 GiB) からはちょうど外れるので、Linux と同じく窓をずらした
- PCIe は一貫性を持たない (DT に `dma-coherent` が無い) ので、記述子と緩衝域はキャッシュを掃き出し・無効にしてから渡す・読む
- GEM は送るたびに次の記述子へ進むので、送りの記述子は環として順に使う (同じ記述子を使い回すと 2 枚目から送られなかった)
- クロックのレジスタの名前は Linux の clk-rp1 で確かめていない。Linux の下の値との差を、止まっているものだけ点ける形で合わせた

## 4. Pi 5 ベアメタルのドライバ (rp1gem.c、2026-10-24 夜)

§3 で確かめた手順を、uknetdev のドライバにした (`rp1gem.c`、`CONFIG_APPRPINET_RP1GEM`)。

- 平台の初期化の段 (uk_plat_initcall) で、RP1 が見え GEM があれば uknetdev に登録する。lwIP は lib の段でこれを見つけて start を呼び、start が PHY を起こしてリンクを待ち (約 3 秒)、GEM を動かす
- 既定は割込みを使わずポーリング (lwIP は RXQ_INTR が無いとポーリングのスレッドを作る)。割込みの版は §4.1。DMA は静的な緩衝域で、netbuf との間で写す
- 乱数の種: lwIP は起動時に乱数を要る。ファームウェアの DT の chosen に rng-seed があるかは確かめられていない (Linux は読んだ後に消す) ので、kaslr-seed と generic timer の値を混ぜて ukrandom に渡す (暗号には使えない)。その後、BCM2712 のハードウェアの乱数のドライバを足した (§4.1)
- 静的なアドレスは `CONFIG_APPRPINET_RP1GEM_IPV4`・`_GW` (einfo で lwIP に渡す)。空なら DHCP
- 実機では `run-baremetal.sh` で試す: tryboot で起動し (tryboot.txt に `pciex4_reset=0`)、Mac から HTTP・source・sink を試し、ゲストは 120 秒で数えた量を RAM に残して再起動する。結果は戻った Linux から読む

```bash
bash build.sh rpi                 # DHCP。rpi-static は defconfigs/rpi-static の静的なアドレス
bash run-baremetal.sh             # 静的な版は bash run-baremetal.sh build-artifacts/net_rpi-static.img
```

- 環境に依る値: `run-baremetal.sh` の `IP=192.0.2.10`・`PI=pi5`、`defconfigs/rpi-static` の `192.0.2.10/24`・`192.0.2.1` は pi5 の LAN の値で、環境に合わせて変える。DHCP の版は、DHCP サーバが Linux と同じ MAC に同じアドレスを渡す前提で `IP=` を決めている
- 前提は `../rpi-baremetal-port` の実機の前提と同じ (Pi の Linux に `mem=8176M`、パスワードなしの sudo、`pi-checkpoints.sh` が `pi-tryboot.sh` を Pi に写して tryboot する)

最後の版 (`evidence/baremetal-20261024-2124.txt`、DHCP、1 回):

| 項目 | 結果 |
|---|---|
| アドレス | DHCP で 192.0.2.10 (Linux と同じ MAC なので同じアドレス)。HTTP は pi-checkpoints の開始から約 40 秒で応えた (およその値) |
| source (ゲスト → Mac) | 256 MiB を 7.04 秒 (約 305 Mbit/s) |
| sink (Mac → ゲスト) | 16 MiB を 0.66 秒 (約 205 Mbit/s) |
| HTTP | 10 回はすべて 11.5〜18.3 ms。100 回で 2.27 秒 (平均 23 ms) |

送りの止まり残しを叩き直す前の版 (2104) では、HTTP の 10 回のうち 2 回が 0.55・2.21 秒かかり、100 回で 31.4 秒 (平均 0.31 秒、2 割前後が止まる計算) だった。叩き直しは 120 秒で 2 万回あまり (`gem_tx_rekick`) 起きた。

動かすまでに直したこと (記録は `evidence/README.txt` に並べた):

1. **送りのチェックサムの生成 (DMACFG の bit 11)。** Linux の値をそのまま写すと、lwIP がソフトウェアで入れたチェックサムに GEM が重ねて計算するおそれがある (Linux の macb は欄を 0 にしてから渡す)。外した。ただし外しただけでは DHCP は通らず (2019)、これが原因だったかは確かめていない
2. **受けの長さ。** lwIP の受けの netbuf は `len` に使える大きさを入れて渡してくるのに、tailroom (0) で長さを切っていたので、長さ 0 の枠を lwIP に渡していた (2038 の受けの記述子の写しで、記述子の長さ 78 に対し渡した長さが 0。写しは記録に残していない)。受けた枠をすべて捨てていたことになる。直した後 (2044) に初めて HTTP に応えた
3. **送りの再開。** GEM は使用済みの記述子に当たると止まり、止まりかけの TSTART は効かないことがある。待ちのときも TSTART を叩き直す。DHCP でアドレスが取れたのは、2 と 3 を直した後 (2053) で、どちらが効いたのかは分けていない (2008〜2019 では DHCP の応答の枠は 1 枚も数えられておらず、OFFER がそもそも来ていなかった)
4. **記述子とキャッシュの行。** 記述子は 16 バイトで、4 つが 1 本のキャッシュの行に入る。1 つを書き換えて行を掃き出すと、同じ行の他の記述子に GEM が書いた結果 (送り終わり・受けた枠) を古い値で上書きしてしまう。受けは行の 4 つをまとめて返し、送りは同じ行の他の記述子が送り終わるまで次を書かないようにした。これで source が 581080 バイトで止まっていたのが (2057)、256 MiB 通った (2100)
5. **独立の検証の後に足したもの。** 送りの止まり残し (CPU の TSTART と GEM の停止が重なると最後の枠が残る) を、ポーリングのたびに見て叩き直す。jumbo の枠を受けない (記述子をまたぐ枠は捨てる)。受けの記述子を返すときに状態の語を 0 にする

### 4.1 残っていた 3 点を直した (2026-10-24 夜遅く)

1. **記述子をキャッシュの効かないメモリに。** BSS に 2 MiB に揃えた領域 (`nc_area`) を置き、起動後にページテーブル (TTBR0、4 KiB 粒度) をたどって、その 2 MiB のブロックの属性を Normal Non-cacheable (MAIR の 3 番) に替える (break-before-make: 無効にして TLB を消してから書き直す)。記述子の環はそこに置き、記述子ごとの掃き出し・無効化は要らなくなった (`gem_desc_nc=1`)。
   - ただし、**送りで同じ行の記述子の送り終わりを待つのを外すと、送りが止まる** (2141: source が 20 秒で 68 MB、叩き直し 5600 万回、HTTP 100 回に 110 秒)。待ちを残すと NC のメモリのまま 256 MiB を 6.8 秒で送れた (2150) ので、NC のメモリで問題は見えていない。待ちが要る理由と、それを外した方法は §4.3。待ちは `CONFIG_APPRPINET_RP1GEM_TXGROUP` (既定 1) で残し、0 の版を `defconfigs/rpi-notxgroup` に置いた
2. **割込み (RP1 の MSI-X)。** `CONFIG_APPRPINET_RP1GEM_IRQ` (`defconfigs/rpi-irq`)。経路は GEM → RP1 の MSI-X の 6 番 → PCIe の書き込み (0xff_ffff_f000) → RC の受け側の BAR3 → MIP0 (0x10_0013_0000) → GIC の SPI 128+6 (INTID 166、エッジ)。設定するもの:
   - RC: バス番号のレジスタ (0x18、これが無いと RP1 の設定空間が読めない)、受け側の BAR3 (0x403c/0x4040) と UBUS の写し先 (0x40bc/0x40c0)
   - MIP0: CFGL/H を全部エッジに、MASK_HOST を 0
   - RP1: MSI-X の表 (BAR0。ファームウェアが 0x80410000 に置いていた) の 6 番、MSI-X の有効化、MSIX_CFG(6) の ENABLE・IACK_EN。割込みのたびに IACK を書く
   - GEM の ISR は書いて消す型 (DCFG1 の IRQCOR = 0)。読んだ値を書き戻さないと割込みが鳴りやまない (2145: 120 秒で 5500 万回)。受けの割込みは uknetdev の約束に合わせ、環が空になったときに入れ直す (入れ直さないと 1 枚しか受けない、2158)。送りの止まり残し (TUBR) の割込みは鳴り続けるので使わず、送り終わり (TCOMP) で叩き直す
   - 結果 (2204): source 256 MiB 6.89 秒、HTTP 100 回 2.40 秒。割込みは 120 秒で 21.6 万回 (受け 1.4 万・送り 20.2 万)、叩き直しは 2 万回あまりから 122 回に減った (同じ負荷の 2150 との比較。比較の回 2211・2215 では 1918・2051 回で、負荷しだい)
3. **ハードウェアの乱数。** `rpirng.c` (`CONFIG_APPRPINET_RPIRNG`、`rpi`・`rpi-static`・`rpi-irq` で有効)。BCM2712 の iproc-rng200 (0x10_7d20_8000) を ukrandom のドライバとして登録する。この時点では**実際には使われていなかった**: `rng_words=1` は rpirng.c が動作の確認で読んだ 1 語で、ukrandom は 1 語も読んでいない。ファームウェアが DT の chosen に rng-seed を入れ、`CONFIG_LIBUKRANDOM_DTB_SEED` (既定 y) で ukrandom がそちらを先に使い、このドライバの登録を無視していた (独立の検証の指摘)。直した後は §4.3

### 4.2 ネイティブ・KVM・ベアメタルの比較 (2026-10-24 22:08〜22:22)

同じ `main.c` のサーバを 3 通りで動かし、Mac から同じ `compare-client.sh` で測った。

- **ネイティブ**: Pi 5 の Linux で動かす (`build-native.sh`・`run-native.sh`、静的リンク、`taskset -c 1`)
- **KVM**: Pi 5 の QEMU/KVM で動かす (`run-kvm.sh`、`net_qemu-virt.img`、1 vCPU、macvtap + vhost-net で LAN に直接出す)
- **ベアメタル**: `net_rpi-irq.img` (割込み・NC の記述子・乱数を入れた版)
- 測る項目:
  - `ab -k` は同時 1 と 8
  - `ab` (keep-alive なし) は同時 1
  - source はサーバ → Mac で 256 MiB
  - sink は Mac → サーバで 64 MiB
- governor はネイティブと KVM では測る間 performance。ベアメタルには Linux の governor が無く、周波数はファームウェアが残した値のまま (確かめていない)
- 順番は ネイティブ → KVM → ベアメタル を 1 巡とし、3 巡した。ベアメタルは 2 巡分しか取れていない
- source・sink の値はサーバの側の時間 (Mac の側は nc の待ちを含みうる)。ネイティブ (Linux) の source は、送りの緩衝域に写した時点で write が返るので、サーバの側の時間が数 % 短く出る

| 平均 (巡の数) | ab -k 同時 1 (req/s) | ab -k 同時 8 (req/s) | ab 同時 1 (req/s) | source (Mbit/s) | sink (Mbit/s) |
|---|---|---|---|---|---|
| ネイティブ (3) | 170.8 (165.6〜178.8) | 964.8 (905.6〜1058.4) | 65.3 (59.0〜70.4) | 361.5 (204.1〜474.5) | 441.8 (366.6〜570.5) |
| KVM (3) | 170.0 (158.2〜176.4) | 1009.1 (914.7〜1059.8) | 68.9 (66.1〜70.8) | 456.9 (442.6〜464.1) | 196.7 (192.1〜201.2) |
| ベアメタル (2) | 171.5 (170.8〜172.1) | 967.9 (962.7〜973.1) | 59.8 (59.7〜60.0) | 296.4 (292.2〜300.6) | 174.4 (172.3〜176.6) |

読み方:

- **Mac は Wi-Fi でつないでいる** (往復 約 5.7 ms)。要求の速さ (ab) は 3 通りでほぼ同じで、Wi-Fi の往復で決まっている。サーバの差は見えない。帯域の値も Wi-Fi で上が抑えられ、揺れも大きい (ネイティブの source は 204〜475 Mbit/s)
- それでも帯域には差が出た:
  - source (サーバから送る): KVM > ネイティブ ≒ ベアメタル。ベアメタルは送りで同じ行の記述子を待つので (`gem_tx_busy` が送りの呼び出しの 98%)、それが上限になっていると見ている
  - sink (サーバが受ける): ネイティブが KVM・ベアメタルの 2 倍以上。lwIP の側 (受け窓・写し) が律速と見ている。Unikraft の 2 通りがそろって低いので、ドライバよりは lwIP の設定を疑う。確かめていない
- 有線の機械から iperf3 相当で測り直すまで、サーバの性能の差としては扱わない
- 記録: `evidence/compare-{native,kvm,baremetal}-*.txt`。ネイティブの 2208 は keep-alive なしの ab が空の、`main.c` を直す前の 1 回目で、平均に入れていない

`main.c` は、HTTP/1.0 で keep-alive の無い要求に応えたら接続を閉じるように直した (`ab` の keep-alive なしが終わらなかった)。

ここで残った点 (送りの記述子の待ち、sink の低さ、有線での比較、リンクの交渉) は §4.3 で片付けた。

### 4.3 有線の客での比較と、残りを片付けた記録 (2026-10-24 22:30〜25 0:00)

(客を pi5b に、割り当て器を TLSF に替えた 2026-11-03 の値は §4.9 にある)


**客。** `client` (Raspberry Pi、Debian 13、有線 1 GbE、pi5 との往復 約 0.7 ms、wrk 4.1・OpenBSD nc・curl)。`compare-remote.sh` を写して走らせる (`CLIENT_HOST=client bash run-{native,kvm,baremetal}.sh`)。pi5b は LAN の上に見つからなかった (登録の 192.0.2.12 は応えず、/22 を走査して ssh が開いていたのは pi5 とこの機械だけ)。 2026-11-02 からスクリプトの既定は `pi5b` (192.0.2.15、wrk は `~/wrk-bin`) で、`client` は使わない。この注より前の表は `client` から測った。

測る項目 (`compare-remote.sh`):
- `wrk -t1 -c1` と `wrk -t2 -c8` (keep-alive、8 秒ずつ)
- `wrk -t1 -c1 -H "Connection: close"` (要求ごとに接続し直す)
- source はサーバ → 客で 256 MiB
- sink は客 → サーバで 256 MiB (`nc -N`)

source・sink はサーバの側の時間。ベアメタルは `net_rpi-irq.img` (割込み、NC の記述子、TXSPLIT、乱数、ウォッチドッグ)。ネイティブ → KVM → ベアメタルを 1 巡とし、3 巡した。

条件の違い: ネイティブはサーバを `taskset -c 1` で固定したが、カーネルの割込みと softirq は別のコアで動きうる。KVM の vhost-net のスレッドも別のコアで動く。ベアメタルだけが、ドライバ・TCP/IP・サーバの全部を 1 コアで処理する。

| 平均 (3 巡) | wrk 同時 1 (req/s) | 同時 1 の平均遅延 (ms) | wrk 同時 8 (req/s) | 接続し直し (req/s) | source (Mbit/s) | sink (Mbit/s) |
|---|---|---|---|---|---|---|
| ネイティブ | 3,772 (3,770〜3,773) | 0.263 | 27,114 (26,957〜27,276) | 519 (485〜546) | 941.4 (940.6〜942.2) | 936.0 (935.5〜936.2) |
| KVM | 3,365 (3,364〜3,366) | 0.296 | 22,345 (22,273〜22,391) | 508 (492〜519) | 932.0 (922.8〜945.9) | 944.3 (944.2〜944.3) |
| ベアメタル | 5,027 (5,019〜5,034) | 0.197 | 39,072 (38,922〜39,274) | 537 (509〜568) | 829.7 (807.4〜847.4) | 944.4 (944.4〜944.4) |

読み方:
- **要求の速さはベアメタルが最も速い。** 同時 1 でネイティブの 1.33 倍・KVM の 1.49 倍、同時 8 でネイティブの 1.44 倍・KVM の 1.75 倍。往復 1 回あたりの時間はネイティブより 66 µs 短い。サーバは 1 本のスレッドの poll のループ (`main.c`) で、Linux のシステムコールとネットワークのスタックを通らない分が効いていると見ている (内訳は測っていない)
- 接続し直し (`Connection: close`) は 3 通りとも平均 508〜537 req/s で、差がほとんど無い。客の側 (wrk の接続の確立と TIME_WAIT) で決まっているとみられる。2026-11-03 の客 (pi5b) では、Unikraft の側の lwIP に TIME_WAIT の接続が溜まってネイティブの 0.2 倍に落ちることが分かり、上限 64 (`LWIP_TCP_TIMEWAIT_MAX`、rpi-nginx-port と同じ) を既定の構成に入れた (`../ARM_NATIVE_BENCHMARK.md` §1.4)
- sink は 3 通りとも 1 GbE の上限 (TCP のペイロードで約 940 Mbit/s)。Wi-Fi の比較 (§4.2) で Unikraft の sink が低かったのは、下の 1 のとおり往復の長さと TCP の窓によるとみている
- source はベアメタルだけが 830 Mbit/s で、上限の 9 割。送りの帯域が上がったのは下の 2 による。残りの 1 割の内訳は調べていない
- 記録:
  - `evidence/compare-native-20261024-2336・2340・2344.txt`
  - `evidence/compare-kvm-20261024-2336・2340・2345.txt`
  - `evidence/compare-baremetal-20261024-2337・2341・2345.txt`

片付けたこと:

1. **sink が低かったのは、往復の長さと TCP の窓によるとみている。** lwIP の受けの窓は 262142 バイト (lib-lwip の lwipopts.h に固定)。Wi-Fi の往復 (負荷のもとで 5〜10 ms) では窓 ÷ 往復が上限になる。窓を広げて確かめたのは KVM の 1 回だけで、ベアメタルは Wi-Fi で測り直していない。
   - lib-lwip に差分 (`../rpi-baremetal-port/patches-lwip/0001-tcp-window-kconfig.patch`) を足し、窓・送りの緩衝域・窓の拡大の係数を設定で選べるようにした (既定は元の値のまま)
   - 窓を 2 MiB (係数 6) にした KVM の版 (`defconfigs/qemu-virt-wnd`) では、Wi-Fi の客で sink が 197 → 552 Mbit/s、source が 457 → 540 Mbit/s になった (`evidence/compare-kvm-20261024-2237.txt`、1 回)
   - 有線 (往復 0.7 ms) では既定の窓で上限に届くので、比較の版は既定のままにした
2. **送りの記述子の待ちを外した (`CONFIG_APPRPINET_RP1GEM_TXSPLIT`)。** 1 つの枠に記述子 1 つのまま待ちを外すと、送りが止まる。
   - 止まったとき、GEM の送りの位置 (TBQP) は最後に渡した記述子の次を指し、その記述子は未送信の印のままだった (2254、`gem_kick_tbqp` = `gem_kick_last` + 1)
   - 記述子の環を写す版 (`CONFIG_APPRPINET_RP1GEM_TXDUMP`、`defconfigs/rpi-txdump`、2310、写しは `evidence/txdump-20261024-2310.txt`) では、TBQP は 20 で止まり、送り終わりの印は飛び飛びだった (20〜22 は済、23 は未、24・25 は済、26〜29 は未)
   - GEM は記述子を順に処理するので、ふつうは起きない形。HAVE_PAGING の直接写像 (0xff80_0000_0000 + 物理番地、キャッシュあり) に同じメモリの別名があるので、そちらも NC にした (`rp1gem_nc_setup`)。それでも止まった (2304) ので、別名は原因ではない
   - 枠を記述子 2 つに分けると (`CONFIG_APPRPINET_RP1GEM_TXD=2`)、待ちなしで止まらず、source が 337 → 848 Mbit/s になった (2248 → 2324)。後に、Linux と同じく終端の記述子を書く形 (TXTERM) で、分けずに済むことが分かった (§4.4 の 1)
   - 4 つに分けると 449 Mbit/s (2318)。断片が多いほど GEM の DMA の手間が増えるためと見ている
   - なぜ 1 つだと止まり 2 つだと止まらないかは、確かめていない。Linux の macb は 24 バイトの拡張記述子 (DMACFG の bit 28・29) と、送りのチェックサムの生成を使う。比較のために Linux の下で読んだ値は DMACFG 0x70180f10、AMP 0x00010808、DCFG10 0x24444444
3. **ハードウェアの乱数を実際に使うようにした。** `defconfigs/rpi*` で `CONFIG_LIBUKRANDOM_DTB_SEED` を切った。ukrandom が rpirng.c から種の 8 語を読む (`rng_words=8`。確かめの 1 語は数えないようにした)
4. **リンクの交渉の結果を見る。** PHY の 1000BASE-T の状態 (reg 10)・広告 (reg 9)・相手の能力 (reg 5・4) から速さと全二重を決め、GEM の NCFGR に入れる (`gem_speed=10001` は 1000 Mbit/s 全二重)。10・100 Mbit/s では RGMII の送りのクロックも替える必要があるが、扱っていない (1000 だけ確かめた)
5. **ウォッチドッグ (`rpiwdt.c`、`CONFIG_APPRPINET_RPIWDT`)。** BCM2712 の PM のウォッチドッグを、起動の早い段階で 15 秒に仕掛ける。main の繰り返し・受けの処理・リンクの待ちで延ばし、止まれば全体をリセットする (tryboot は 1 回限りなので Linux に戻る)。人が電源を入れ直さなくてよい
   - 残りの時間は結果に残る (`wdt_left`、1/65536 秒単位。14〜15 秒)
   - 実際に効いた: nginx の版が起動直後に止まった回 (`../rpi-nginx-port/evidence/baremetal-20261024-2355.txt` など 5 回) は、どれも人手なしで 40〜70 秒で Linux に戻った
6. **受けの記述子を 64 → 1024 にした (2026-10-25 1:00)。** nginx の 1 MiB を 8 本同時に送ると、受けの記述子が尽きて枠を落とした (GEM の数えた受けと、ドライバが受けた数の差。RSR の BNA と RXOVR)。
   - lib-lwip の送り (`uknetdev.c`) は、送りの環が空くまで譲らずに呼び直す。協調型のスケジューラでは、その間 受けのスレッドが走れない
   - 送りの側で 1 度譲る (`uk_sched_yield`) と、送りの帯域が 1/10 に落ちたので、やめた
   - 記述子を増やすと、nginx の 1 MiB は 61.6 → 107 MB/s になった ([`../rpi-nginx-port/`](../rpi-nginx-port/README.ja.md))
   - `main.c` の source (サーバの側) も 830 → 928 Mbit/s (3 回とも 928.2〜928.4) になった (`evidence/compare-baremetal-20261025-0107・0122・0125.txt`)。上の表のベアメタルは 64 のときの値。客の ACK を落としていたためと見ている。HTTP の要求の速さは変わらない (同時 1 で 4,917〜5,038、同時 8 で 39,126〜39,256 req/s)
7. **Firecracker の送信が遅かった原因 (§2.2)。** `run-fc.sh` は Firecracker のプロセス全体を `taskset -c 1` で 1 コアに固定していた。Firecracker の virtio-net は vhost を使わず、ゲストの送りは VMM のスレッドが処理するので、送りのたびに vCPU と VMM のスレッドが同じコアを取り合う。
   - `CPUS=1,2` (vCPU と VMM のスレッドが別のコアに乗れる) にすると、source は 442 → 1,522 Mbit/s、sink は 4,091 → 6,610 Mbit/s になった (1 回ずつ。客は Pi の Linux 自身で、tap を通る)
   - 記録は `evidence/fc-20261025-0000.txt` (2 コア) と `evidence/fc-20261025-0128.txt` (1 コア。最初の 1 コアの回は同じ分のうちに 2 コアの回を走らせて上書きしたので、取り直した)
8. **独立の検証の指摘を直した:**
   - 割込みの準備を登録のとき (`rp1gem_init`) に移した。lwIP は start の前に `info_get` を読むので、失敗したら割込みなし (ポーリング) を返す
   - 受けの割込みを止めたまま戻る経路を 2 つ直した (記述子をまたぐ枠を捨てる経路と、netbuf が取れない経路)
   - NC に替えた後に、もう一度掃き出して無効にする
   - `main.c`:
     - `Connection: close` でも閉じ、閉じるときは `Connection: close` を返す
     - 要求を 1 つずつ見る
     - ネイティブでは SIGPIPE を無視する
   - `run-kvm.sh`・`run-native.sh`:
     - 途中で止めても、QEMU・macvtap・governor を片付ける (trap)
     - kill する前に、pid が qemu・rpinet か確かめる
     - governor は前の回の保存が残っていなければ保存する
     - `run-kvm.sh` は、root が作った前の回のログを消せずに QEMU を起こさないまま、古いログを読んでいた (22:37 の 1 回目)。これも直した

### 4.4 ネットワークの残りを一通り試した (2026-10-25 朝)

1. **終端の記述子を書くと、1 つの枠に記述子 1 つでも送りが止まらなくなった (叩き直しは続く)。** Linux の macb は、枠を渡す前に次の記述子に使用済みの印を CPU が書き (終端)、環に 1 つ隙間を残す (`macb_tx_map`)。同じようにすると (`CONFIG_APPRPINET_RP1GEM_TXTERM`)、記述子 1 つ・送りの待ちなしでも止まらず、source は 928.7 Mbit/s になった (`evidence/compare-baremetal-20261025-0500.txt`、1 回)。ただし叩き直し (`gem_tx_rekick`) はその回で 85,505 回あり、止まりかけては叩き直されている。記述子がキャッシュの効くメモリに置けなかったとき (desc_nc = 0) は、終端を使わず行の待ちに戻る
   - それまで試して外れたもの: 直接写像の別名を NC にする、24 バイトの拡張記述子 (EXTBD)、送りのチェックサムを GEM に作らせる (TXCSUM)。2 つに分ける形 (TXSPLIT) は、たまたま終端の代わりになっていたとみている
   - 隙間だけを残す形 (印を書かない) でも止まらなかった (§4.4 の 7、1 回)。隙間も印も無い形 (前の TXTERM なしの形) では止まっていたので、環を埋めきらないことが効いているとみている
   - 止まる仕組みは確かめていない。環が埋まりきると、GEM が先読みした一周前の記述子を読み違えるとみている (写しの送り終わりの印が飛び飛びだったこと、TBQP が最後に渡した記述子を越えていたこと)
2. **nginx の 1 MiB が上限の 96% だった原因: 送りの環の大きさ。** 終端の形でも 107.4 MiB/s のままだった (`../rpi-nginx-port/evidence/baremetal-20261025-0506.txt`)。送りの環を 32 → 128 枠にすると 110.9 MiB/s (ネイティブの 99.3%) になった (`0512`)。設定 `CONFIG_APPRPINET_RP1GEM_TXFRAMES`
   - これで標準の設定 (`defconfigs/rpi`・`rpi-static`・`rpi-irq`、`../rpi-nginx-port/defconfigs/rpi`) を、TXSPLIT から TXTERM + 128 枠に替えた。TXSPLIT は残してある
3. **100 Mbit/s のリンク。** PHY の 1000BASE-T の広告を外して 100 Mbit/s で上げると (`CONFIG_APPRPINET_RP1GEM_FORCE100`、`defconfigs/rpi-100`)、RGMII のクロックを替えなくても通り、送受信とも 94.5 Mbit/s (100 Mbit/s の上限) だった (`0519`、`gem_speed=1001`)。NCFGR の速さのビットだけでよい。10 Mbit/s は試していない
4. **Firecracker の送信が受信より遅い件は、Firecracker に限らない。** 同じ tap・同じ客 (Pi の Linux 自身) で QEMU/KVM を測ると (`run-tap-compare.sh`、`evidence/tapcmp-20261025-0523.txt`。この回は客の nc のコアを固定していない。後で、客をコア 3 に置くよう手順を直した):

   | | source (Mbit/s) | sink (Mbit/s) |
   |---|---|---|
   | QEMU、vhost あり、1 コア | 1,046 | 4,875 |
   | QEMU、vhost あり、2 コア | 1,690 | 5,934 |
   | QEMU、vhost なし、1 コア | 567 | 2,541 |
   | QEMU、vhost なし、2 コア | 956 | 3,140 |
   | Firecracker、1 コア (§4.3 の 7) | 442 | 4,091 |
   | Firecracker、2 コア | 1,522 | 6,610 |

   - QEMU ではどの形でも送りは受けの 1/3〜1/5 (Firecracker の 1 コアは約 1/9)。Firecracker の 2 コアは、vhost なしの QEMU より速い
   - Firecracker の行は §4.3 の 7 の別の回の値 (`run-tap-compare.sh` は QEMU だけを動かす)
   - Unikraft の virtio-net は通知の抑制 (EVENT_IDX) を使っている。受けはホストから大きな枠 (GUEST_TSO) を受けられるが、lwIP には TSO が無く、送りは 1,460 バイトごとになる。これが差の主因とみている (確かめていない)

5. **最後の設定での測り直しと、接続し直しの遅れ。** 標準の設定 (TXTERM・128 枠・受け 1024) の `rpi-irq` を 3 回測った (`evidence/compare-baremetal-20261025-0542・0547・0553.txt`):
   - 要求の速さ: 同時 1 で 5,034 req/s、同時 8 で 40,475 req/s
   - source 945.7 Mbit/s・sink 944.4 Mbit/s (サーバの側)。送りもネイティブ (941.4) と並んだ
   - ただし接続し直しの試験で、3 回とも p99 が 0.35〜1.1 秒になった
   - 原因とみたもの: 送り終わり (TCOMP) の割込みの時点では GEM がまだ動いていて叩き直さず、その直後に止まると、次の受けか lwIP の時計まで最後の枠が残る。直し方は 2 つ:
     - (a) 使用済みの記述子を読んで止まった割込み (TUBR、Linux の macb も使う) でも叩き直す (`CONFIG_APPRPINET_RP1GEM_TUBR`)
     - (b) 送りの直後に、前の枠が送り終わっているのに GEM が動いていたら (止まりかけ)、止まるのを待ってもう一度叩く (`gem_tx_settle`)

   | 形 | p99 が長かった回 | 同時 8 (req/s) |
   |---|---|---|
   | どちらも無し | 3 回中 3 回 (0.35〜1.1 秒) | 40,475 |
   | (a) だけ | 3 回中 2 回 (約 120 ms) | 40,255 |
   | (a) と、割込みの中で止まるのを待つ形 | 3 回中 2 回 (約 120 ms) | 40,466 |
   | (b) だけ | 2 回中 1 回 (約 120 ms) | 38,731 |
   | (a) と (b) | 10 回中 0 回 | 38,670 |

   - (a) と (b) の 10 回は 3 つのビルドにまたがる。待ちの上限を回数 (2,000 回の読み) にした版 (0611・0613 の c1facedfe612、0616〜0629 の 59a2fd0f7cf7) と、時間 (20 µs) にした版 (0805〜0811)
   - (b) が実際に叩き直したのは、10 回中 7 回で 0 回 (ほかは 13・19・1 回)。叩き直しより、送りの直後に待つこと自体 (GEM がこの枠を送り始めたときも、送り終わるまで待つ) が効いている可能性が高い。仕組みは分かっていない
   - 待つ分、同時 8 の要求の速さが 4.5% ほど落ちる (40,475 → 38,670)
   - `rpi-irq` は一時 `CONFIG_APPRPINET_RP1GEM_TUBR` で (a) と (b) を使ったが、後に 6 のスレッドに替えた。ポーリングの版 (`rpi`) は (a)・(b) なしで、接続し直しの p99 は 0.99 ms だった (0759、1 回。source 945.8 Mbit/s)
   - nginx では逆の傾向だった (`../rpi-nginx-port/evidence/`):
     - どちらも無し: 4 回中 0 回 (0539・0544・0550・0801)
     - (a) だけ: 1 回中 1 回 (0607)
     - (a) と (b): 2 回中 2 回 (0631・0634)
     - (b) だけ: 2 回中 1 回 (0645・0651)
     - 長いときは 120〜165 ms。TXSPLIT のころにも 5 回中 1 回あった (0140)
   - nginx の `defconfigs/rpi` は (a)・(b) を使わない。どちらの傾向も回数が少なく、確かとは言えない
   - 記録: `evidence/compare-baremetal-20261025-0557〜0811.txt` (README.txt に一覧)

6. **接続し直しの遅れの対策を、送りの止まり残しを 2 ms ごとに見て叩き直すスレッドに替えた** (`CONFIG_APPRPINET_RP1GEM_KICKER=2`、2026-10-25 9:00)。5 の (a)・(b) の代わりで、送りの直後には待たない:
   - rpinet (`rpi-irq`) の 3 回: 接続し直しの p99 は 0.95・1.09・1.18 ms。同時 1 で 5,031 req/s、同時 8 で 40,364 req/s (落ちない)、source 945.7 Mbit/s・sink 944.4 Mbit/s (`evidence/compare-baremetal-20261025-0907・0913・0918.txt`)
   - nginx の 3 回: p99 は 0.96・1.09・1.00 ms。同時 8 で 32,131 req/s、1 MiB は 109.6 MiB/s (`../rpi-nginx-port/evidence/baremetal-20261025-0910・0916・0921.txt`)
   - スレッドが最後の記述子を未送信で見つけたのは、1 回の測定で 2,148〜3,912 回 (GEM が送っている最中も数えている)。実際に叩き直した回数は数えていなかった。rpinet では `gem_tx_rekick` がスレッドなしの回より約 2,000 増えたので、多くは実際に叩き直しているらしい。nginx では増えていない
   - 数え方を直した後の 1 回 (12:14、`evidence/compare-baremetal-20261025-1214.txt`): 未送信を見つけたのが 2,143 回、実際に叩き直したのが 561 回。nginx (12:17) では 3,987 回と 428 回
   - ただしその rpinet の回は、接続し直しの p99 が 125 ms だった。スレッドありの rpinet は 4 回中 1 回が長い。スレッドなし (3 回中 3 回、0.35〜1.1 秒) よりは良いが、無くなってはいない。送りの止まり残しを 2 ms 以内に拾っても残るので、残りの遅れは送りの止まり残しではない別の原因とみている
   - nginx はスレッドなしでも 4 回中 0 回だったので、nginx では効いたとは言えない
   - `rpi-irq` と nginx の `defconfigs/rpi` をこの形にした。TUBR (5 の (a)・(b)) は設定として残してある
7. **終端の記述子の、どちらの働きが効くか** (`defconfigs/rpi-txterm-nogap`・`rpi-txterm-nowrite`、32 枠):
   - 隙間だけを残し、印を書かない: 止まらず、source 928.4 Mbit/s (`0859`、1 回)
   - 隙間も印も無い形 (TXTERM なし、待ちなし) は止まっていた (§4.3 の 2 の 2254・2304 など)。この 2 つの比べから、環を埋めきらないことが効いているとみている (印を書くこと (Linux の macb の順) は要らないらしい)。今の TXTERM は両方をする
   - 「印だけ書き、隙間を残さない」形も試したが (`0856`、source 9.6 Mbit/s)、その作りは、環を一周した最古の未送信の枠の記述子に印を上書きして、その枠を消していた (送った枠が渡した枠より 448 少ない)。比べには使えないので、設定ごと外した
8. **10 Mbit/s のリンク。** PHY の広告を 10 Mbit/s だけにすると (`CONFIG_APPRPINET_RP1GEM_FORCE10`、`defconfigs/rpi-10`)、10 Mbit/s 全二重で上がり (`gem_speed=101`)、送受信とも 9.4〜9.5 Mbit/s (上限) だった (`0837`)。100 Mbit/s と同じく、RGMII のクロックは替えなくてよい
9. **仮想化の送りの差と TSO。** QEMU で、ゲストの受けの大きな枠 (GUEST_TSO4・6) を切ると (`DEVOPT=",guest_tso4=off,..."`)、受けは 1 コアで 4,981 → 1,937 Mbit/s、2 コアで 6,188 → 3,969 Mbit/s に落ち、送りは 1,052 → 1,086 Mbit/s で変わらなかった (`evidence/tapcmp-20261025-0833・0834.txt`、各 1 回)。送りと受けの差は、1 コアで約 8 割 (4.7 倍 → 1.8 倍)、2 コアで約半分が、受けだけが大きな枠を使えることによる。残りは送りの 1 枠ごとの手間 (lwIP の写しと通知) とみている
10. **lib-lwip の送りの呼び直しで譲る差分** (`../rpi-baremetal-port/patches-lwip/0002-uknetdev-tx-yield.patch`、`CONFIG_LWIP_UKNETDEV_TX_YIELD`、既定 0 = 譲らない)。nginx の 1 MiB で試した:
    - 受けの環 64、譲らない: 72.9 MiB/s、GEM の数えた受けとの差 28,598 枠 (`../rpi-nginx-port/evidence/baremetal-20261025-0935.txt`)
    - 受けの環 64、64 回ごとに譲る: 49.1 MiB/s、差 12,697 枠 (`0938`)。譲っても枠を落とし、遅くなった
    - 受けの環 1024、64 回ごとに譲る: 110.2 MiB/s、差 0 (`0941`)。譲らないときと同じ
    - 受けの記述子が尽きるのは、送りの呼び直しで譲らないことだけが原因ではない。対策は受けの環を大きくすること (1024) のまま

11. **残っていた接続し直しの遅れ (約 120 ms) は、受けの取り残しと相関があった。** 6 のスレッドに、受けの割込みを待っているのに環の先頭に受けた枠があれば受けのスレッドを起こす働きを足した (`gem_kicker_rx`)。
    - 起こす働きあり: rpinet の 7 回 (`evidence/compare-baremetal-20261025-1222〜1245.txt`) で、接続し直しの p99 はどれも 0.99〜1.15 ms
    - 数えるだけ (起こさない、`CONFIG_APPRPINET_RP1GEM_KICKER_RX_COUNTONLY`、`defconfigs/rpi-rxcount`) の 3 回 (`1250・1253・1256`): p99 が 121 ms の回 (1253) だけ、受けた枠が残っていた見回りが 100 回あり (`gem_kicker_rx_stale`)、ほかの 2 回は 0 回
    - 起こす働きなしでは 7 回中 2 回 (1214 を含むスレッドの 4 回で 1 回、数えるだけの 3 回で 1 回) が長く、起こす働きありでは 7 回中 0 回。回数が少なく、偶然の差である可能性も残る (Fisher の正確検定で p ≈ 0.23)。支えになるのは、長かった回だけに取り残しがあったという相関
    - `gem_kicker_rx` (220〜330 回) は、受けのスレッドがまだ走っていないだけの普通の場合も数えていて、取りこぼしの回数ではない。後で、割込みが止められていない (IMR の RCOMP が 0) のに枠がある回を `gem_kicker_rx_lost` に分け、`gem_kicker_rx_stale` は前の見回りでも枠があったときだけ数えるよう直した
    - lwIP の TCP のメモリ不足の誤り (`lwip_tcp_memerr`) はどの回も 0。ただし LWIP_HEAP (malloc) の構成では memp・mem の統計が無く、malloc の失敗は数えられていない
    - 直した数え方で、数えるだけの版をもう 4 回測った (`1428・1431・1433・1437`、割込みのハンドラが ISR を空になるまで読み直す形 (Linux の macb) も入れた版): 長かったのは 2 回 (121・162 ms) で、その 2 回だけ取り残しの見回りが 99・201 回、短かった 2 回は 0 回。割込みが止められていないのに枠があった回 (`gem_kicker_rx_lost`) は、長い回で 147・240 回、短い回でも 45・46 回
    - ここまで合わせて、長かった 3 回はどれも取り残しがあり、短かった 5 回はどれも 0 回だった。割込みが止められていない (IMR の RCOMP が 0) のに受けの割込みが来ないことがある。ISR を読み直しても減らなかったので、ハンドラの 1 回読みが原因ではない (読み直しは戻した)。どこで落ちるか (RP1 の MSI-X の IACK、MIP0、GIC) は分かっていない
    - 見回りのスレッドが 2 ms 以内に拾うので、`rpi-irq` と nginx の `defconfigs/rpi` では起こす働きも標準にした (最後の版の確かめ: `1441`、p99 1.02 ms、取り残しの見回り 0 回)
12. **仮想化の送りの 1 枠ごとの手間: チェックサムを装置に任せる。** lib-lwip に差分を足した (`../rpi-baremetal-port/patches-lwip/0003-uknetdev-tx-csum-offload.patch`、`CONFIG_LWIP_UKNETDEV_TX_CSUM_OFFLOAD`、既定 n)。装置が部分チェックサムに対応していれば (virtio-net)、lwIP は TCP・UDP のチェックサムを作らず、擬似ヘッダの和だけを入れて virtio-net に `NEEDS_CSUM` で任せる。QEMU/KVM で (`defconfigs/qemu-virt-csum`、`evidence/tapcmp-20261025-1302・1303.txt`、各 1 回):

    | | 任せない | 任せる |
    |---|---|---|
    | vhost あり、1 コア | 1,078 | 1,104 (+2.4%) |
    | vhost あり、2 コア | 1,689 | 1,735 (+2.7%) |
    | vhost なし、1 コア | 687 | 696 (+1.4%) |

    - 送りの帯域 (Mbit/s、サーバの側) の差は 1.4〜2.7% で、9 の回どうしの差 (送り 1,052 → 1,086、+3.2%) と同じ程度。各 1 回なので、差はばらつきの範囲で、チェックサムを任せても送りはほとんど変わらないと言える。1 枠ごとの手間の大半はチェックサムではなく、枠ごとの VM の出入り (virtio の通知) と写しとみている。減らすには lwIP に TSO が要る (大きい)
13. **環を埋めきれる形でも、止まったのは環が 32 枠のときだけだった。** 終端の記述子なし・送りの待ちなし (環を埋めきれる形) で、送りの環の大きさだけを替えた (`defconfigs/rpi-noterm32`・`64`・`128`、各 1 回、source はサーバの側):
    - 32 枠: 0.7 Mbit/s で止まる (`1314`)。渡した枠と送った枠の数は合っていて、枠は失っていない
    - 64 枠: 止まらず 945.2 Mbit/s (`1318`)
    - 128 枠: 止まらず 945.8 Mbit/s (`1306`)
    - 32 枠でも、隙間を残すと止まらない (7 の 0859)。GEM の記述子の先読みは 16 個 (DCFG10 の TXBD_RDBUFF = 4、Linux の macb の式で 2 << 3) で、環が小さいと、先読みの窓が埋まった環と重なるときに読み違えるとみている (確かめていない)
    - 1 回ずつなので、64 枠で止まらないと言い切れるわけではない。今の標準 (128 枠 + 隙間) は、どちらの条件でも止まらなかった側にある

14. **受けの取り残しの瞬間に、割込みの経路を読んだ** (`rp1gem_irq_probe`、数えるだけの版 `rpi-rxcount`)。受けの割込みが止められていないのに 2 ms 以上枠が残っている見回りで、GEM の ISR の RCOMP、RP1 の INTSTATL の bit 6、GIC の保留・処理中 (INTID 166)、RP1 の MSIX_CFG(6) を読んだ (`evidence/compare-baremetal-20261025-1607〜1619.txt`、5 回):
    - 取り残しのあった見回りは計 465 回 (同じ版の 1631 の 94 回を足すと 6 回で 559 回)。その全部で、ISR の RCOMP は立っておらず、RP1 も GIC も割込みを保留していなかった。最後に読んだ MSIX_CFG は 9 (ENABLE と IACK_EN)
    - 言えるのは、GEM・RP1・GIC のどこにも割込みが保留されたまま残ってはいない (GEM の ISR に残った RCOMP を MSI が届けそこねた形ではない) ことまで。後から ISR を 1 回読むだけでは、「RCOMP がそもそも出なかった」と「RCOMP は出てハンドラが消した」を区別できない
    - 取り残しのあった見回りでは、毎回 RCOMP の割込みは止められていなかった (IMR が開いていた)。ハンドラは RCOMP を受けると必ず止め、開けるのは受けのスレッドだけなので、受けのスレッドは走った後である。データと合うのは、(a) その枠で RCOMP が出なかった、または (b) 受けのスレッドが走ったときに記述子の USED がまだ見えず、環を空と見て割込みを開け直した (GEM の記述子の書き戻しと、RP1 の MSI の順序の問題)、のどちらか
    - 受けの netbuf が取れずに枠を残す経路 (UNDERRUN) は 0 回 (`gem_rx_underrun`、`1623〜1631` の 4 回、長かった 1631 でも 0 回)。これも原因ではない
    - uknetdev のセマフォで起こしを取りこぼしたのなら、IMR は閉じたままになるはずで、データと合わない。区別するには、見回りの間に受けの割込み (`irq_rx`) が増えたかを数える、空の経路で割込みを開け直す前に RP1 のレジスタを 1 回読んで上り向けの書き込みを押し出す、などを試す。ここで止める。見回りのスレッドが 2 ms 以内に拾うので、実害は無い
15. **送りが止まる環の大きさの境目。** 終端なし・待ちなし (環を埋めきれる形) で、40 枠と 48 枠も試した (`1641`・`1644`、各 1 回): どちらも止まらず、source は 944.1・944.8 Mbit/s (サーバの側)。今の版で 32 枠を試したのは 1314 の 1 回で、止まった。古い版の 2254・2304 も 32 枠で止まっている。境目は 33〜40 枠のどこかで、32 が GEM の記述子の先読み (16 個) のちょうど 2 倍なのは合わせ方の一つにすぎない (先読みとの関係とみているが、確かめてはいない)

### 4.5 出力を GPIO 14/15 の UART0 にも出す (2026-10-25 夕方)

これまで Unikraft の出力は、デバッグ用 UART (3 ピンの端子、uart10) にしか出ず、USB シリアルが無いので見られなかった。40 ピンの 8・10 番 (GPIO 14/15) の UART0 に the serial console (192.0.2.13、`ssh serial-console`) をつないだので、そこにも出すようにした (`rpiuart0.c`、`CONFIG_APPRPINET_UART0`、defconfig `rpi-uart0` = `rpi-irq` + これ)。

- UART0 は RP1 の中の PL011 (BAR1 + 0x30000) で、PCIe の先にある。rp1gem.c と同じく、ファームウェアの窓 (0x1c00000000、tryboot.txt に `pciex4_reset=0`) で触る。PCIe のリンクが落ちていれば使わない
- 要る設定は、Linux (`enable_uart=1`・`dtparam=uart0_console`) の下で読んだ値に合わせた:
  - GPIO 14/15 の機能を UART0 に (CTRL 0x84 = FUNCSEL 4)、パッドを 0x52・0x5a に
  - ボーレートは IBRD 27・FBRD 8 (UART のクロック 50 MHz で 115200)、LCR_H 0x70 (8N1、FIFO)
  - UART のクロックは点ける必要が無かった。ファームウェアが残す RP1 のクロックのレジスタと Linux の下の値は、Ethernet の分 (rp1gem.c が点けている) を除いて同じだった (`../rpi-baremetal-port/evidence/rp1-regs-baremetal-20261024-1930.txt` と比べた)
- ramlog.c と同じく、コンソール 0 (デバッグ用 UART の PL011) の操作を包んで同じものを UART0 にも書く。posix-tty の stdout はコンソール 0 にだけ出るので、別のコンソールにするとアプリの出力が出ない。UART0 では `\n` の前に `\r` を足す
- 平台の初期化の最初の段 (`uk_plat_initcall_prio`、`UK_PRIO_EARLIEST`) で始めるので、それより前のコンソールの出力は UART0 には出ない
- 書くたびに送り切るまで待つ。待たない版 (`evidence/baremetal-20261025-1758.txt` の回) では、最後の行 (`P4: done ...`) が直後の再起動で途中で切れた (この回の UART0 の記録は残していない)
- 確かめたこと (`evidence/uart0-20261025-1805.txt`、`baremetal-20261025-1802.txt` の回): the serial console の `/dev/ttyS1` (115200 8N1) で、Linux の再起動の記録 → `rpiuart0:` の最初の行 → 起動の記録・バナー → `P4:` の行 (`done` まで) → 戻った Linux の `login:` が続けて読めた。HTTP・source・sink も通った (客は Mac、1 回ずつ。出力を足さない版との速さの比較はしていない)
- デバッグ用 UART に今も出ているかは、受けるものが無いので見ていない
- Linux では、カーネルのコマンド行 (`console=ttyAMA0,115200`) と config.txt で同じ UART0 に出せる (今の pi5 の設定。the serial console に `login:` が出た)。KVM のゲストの出力は QEMU の仮想の PL011 に出るので、QEMU の `-serial` を Pi の `/dev/ttyAMA0` につなげば (`-serial /dev/ttyAMA0`。ホストの getty は止める) 同じ線に出せる。ゲストのイメージは替えなくてよい (2026-10-25 22:08 に試した。`../rpi-nginx-port` の `SERIAL=uart0 bash run-kvm.sh`、README §6)

### 4.6 残りの 3 件を試した (2026-10-29)

§5 の 1〜3 を試した。客はどれも有線の client である。

**1. 受けの枠が環に残る件。** §4.4 の 14 が次に試すこととして挙げた方法を試した。空の経路で受けの割込みを開け直した後に GEM の ISR を 1 回読み、それから環を最後に見る (`CONFIG_APPRPINET_RP1GEM_RXFLUSH`、defconfig `rpi-rxcount-flush`)。PCIe の読み出しは、RP1 がそれより前に上り向けに出した書き込み (記述子の書き戻し) が届くまで完了しないので、「割込みは処理したが記述子がまだ見えなかった」形なら、これで取り残しが消えるはずである。数えるだけの版 `rpi-rxcount` と交互に 3 回ずつ起動した (`evidence/compare-baremetal-20261029-1036〜1050.txt`)。

| 版 | 割込みが開いているのに先頭に枠があった見回り (kicker_rx_lost) | 2 回続けて残り、その間に 1 枠も受けなかった見回り (kicker_rx_stale) |
|---|---|---|
| `rpi-rxcount` | 163・182・176 | 0・0・0 |
| `rpi-rxcount-flush` | 153・151・148 | 0・0・0 |

- 読み出しを足すと kicker_rx_lost は 1 割ほど減ったが、なくならなかった。kicker_rx_lost は、割込みが届く途中 (数 µs) の枠も数えるので、この程度の数は取り残しでなくても出る
- **本当に詰まった形 (kicker_rx_stale) は、今日はどちらの版でも 0 回だった。** 2026-10-25 には同じ数えるだけの版で 7 回中 5 回出ていた (4〜258)。今日は HTTP の要求の数が 1 回あたり約 60 万件と、10-25 (約 37 万件) より多く、条件がそろっていない。詰まりが再現しないので、読み出しが効いたかどうかは言えない。読み出しは既定で切ったままにする

**2. 送りの環が小さいと止まる仕組み。** 32 枠と、まだ試していなかった 36 枠を、終端なし・待ちなしの形で交互に 2 回ずつ試した (`defconfigs/rpi-noterm36`、`evidence/compare-baremetal-20261029-1106〜1114.txt`)。

| 環 | source (Mbit/s、サーバの側) | 環が満杯で断った回 (gem_tx_busy) | GEM を叩き直した回 (gem_tx_rekick) |
|---|---|---|---|
| 32 枠 (2 回) | 0.1・0.1 | 5,249・5,470 | 66,065・74,297 |
| 36 枠 (2 回) | 0.4・0.5 | 12,392・12,553 | 60,647・58,217 |
| 40 枠 (10-25、1 回) | 939.6 | 2,692,939 | 7,352 |
| 48 枠 (10-25、1 回) | 940.3 | 2,379,658 | 6,814 |
| 64 枠 (10-25、1 回) | 940.7 | 2,090,725 | 6,796 |

- 36 枠でも止まった。境目は 37〜40 枠のどこかで、32 枠 (先読みの 16 個のちょうど 2 倍) だけの話ではない
- **止まる形は「環が満杯になる」ことではなかった。** 止まらない 40〜64 枠では、環が満杯で断った回が 200 万回を超える。止まる 32・36 枠では満杯は数千回だけで、そのかわり GEM が止まって叩き直した回が 5.8〜7.4 万回 (止まらない環の約 10 倍) ある。GEM が送りの途中で止まり、叩き直しても続けて送れない状態になっている
- 先読み (16 個) との関係は、まだ確かめられていない。今の標準 (128 枠 + 隙間) は、どちらの条件でも止まらない側にあるので、使う上の問題は無い

**3. 仮想化での送りの VM の出入り。** 減らし方を考える前に、数を測った。KVM のゲスト (vhost-net、1 vCPU) を有線の客から測る間、ホストの KVM の出入りの数 (debugfs) を 1 秒ごとに読んだ (`kvm-exits.sh`、`evidence/kvmexits-20261029-1122.txt`)。

| 段階 | 1 秒あたりの出入り | うちカーネルの中の MMIO (virtio の通知) | うち QEMU で処理する MMIO | うち WFI |
|---|---|---|---|---|
| keep-alive 1 本 (4,874 req/s) | 19,600 (1 要求あたり 4.0) | 4,890 | 4,890 | 4,890 |
| keep-alive 8 本 (37,112 req/s) | 49,400 (1 要求あたり 1.3) | 20,400 | 9,700 | 7,600 |
| source (928.6 Mbit/s、毎秒約 8 万枠) | 50,000 | 44,500 (1 枠あたり約 0.55) | 300〜400 | 60〜110 |
| sink (942.4 Mbit/s) | 50,700 | 25,400 | 8,400 | 8,100 |

- **送りの帯域は、すでに回線の上限近く (928.6 Mbit/s) まで出ている。** 1 GbE では、出入りは帯域を縛っておらず、効くのは CPU の時間である
- 送りの通知は 1 枠あたり約 0.55 回で、virtio の EVENT_IDX (ホストが要らないと言う間は通知しない) は既に効いている (`drivers/virtio/ring/virtio_ring.c` の `virtqueue_notify_enabled`)。さらに減らすには、1 回の通知で運ぶ量を増やす TSO (大きい作業) か、通知を数枠まとめて遅らせる工夫が要る
- 受けと keep-alive では、QEMU で処理する MMIO が 1 秒に 5,000〜10,000 回ある。カーネルの中で済む出入りより重い。Unikraft の virtio-pci は MSI-X を使わず、割込みのたびに ISR のレジスタを読んで割込みを受け付ける (`drivers/virtio/pci/virtio_pci.c` の 179 行)。ISR は QEMU が処理する BAR にあるので、この読み出しが QEMU で処理する MMIO の大半とみている (数の対応は確かめていない)。MSI-X にすれば要らなくなる読み出しで、TSO より小さい作業で減らせる候補である

### 4.7 送りの環の止まりと MSI-X、TSO (2026-10-29 夜)

§5 の 2 と 3 を進めた。客はどれも有線の client である。

**1. 送りの環が止まるのは、環の大きさのせいではなかった。** これまでの noterm の版は 1 枠に記述子 1 個なので、境目 (37〜40) が枠の数なのか記述子の数なのか区別できなかった。1 枠を記述子 2 個・4 個に分ける版 (`TXSPLIT`) で、枠の数と記述子の数をずらして 1 回ずつ測った (`defconfigs/rpi-split{2x16,2x20,4x8,4x12}`、`evidence/compare-baremetal-20261029-2346〜2354.txt`)。

| 版 | 枠 × 記述子 | source (Mbit/s) | GEM を叩き直した回 (gem_tx_rekick) |
|---|---|---|---|
| `rpi-split2x16` | 16 × 2 = 32 | 909.0 | 281,408 |
| `rpi-split2x20` | 20 × 2 = 40 | 916.8 | 294,234 |
| `rpi-split4x8` | 8 × 4 = 32 | 603.1 | 135,395 |
| `rpi-split4x12` | 12 × 4 = 48 | 608.2 | 133,440 |

- 4 つとも止まらなかった。記述子 32 個・枠 8 つの環でも止まらないので、止まるのは枠の数でも記述子の数でもなく、**1 枠に記述子 1 個の形でだけ起きる**
- 分けた版では、叩き直しは 13〜29 万回あるが、そのたびに送りが続いている。4 分割で帯域が 600 Mbit/s 台に落ちるのは、分割の手間の分である (§4.4 の 1 で見た TXD の効き目と同じ向き)
- 1 枠に記述子 1 個の形で何が起きているかは、まだ確かめていない。§4.3 の 2 の写し (2026-10-24) では、止まったとき送り終わりの印が飛び飛びだった。GEM の書き戻しが、CPU が同じ近くに書いたばかりの記述子を上書きしている形とみている (環が小さいほど、CPU の書く位置と GEM の書き戻す位置が近い)。確かめるには、止まる形で何度も写しを取る必要がある
- 標準の版 (`rpi`・`rpi-irq`・`rpi-static`) は、1 枠に記述子 1 個 (終端の記述子つき、TXTERM) で 128 枠なので、止まる側にない。分ける形 (TXSPLIT) より帯域が出るので、標準はこのままにする

**2. virtio-pci の MSI-X に対応した。** Unikraft の virtio-pci は INTx だけで、割込みのたびに ISR のレジスタを読んで受け付けていた。KVM ではこの読み出しが QEMU で処理する MMIO になる (§4.6 の 3)。モダンなデバイスで、キューごとに MSI-X のベクタを使う差分を足した (`../rpi-baremetal-port/patches-unikraft/25-virtio-pci-msix-gicv2m.diff`、設定 `LIBVIRTIO_PCI_MSIX`、defconfig `qemu-virt-msix`)。

- MSI は、DT の GICv2m の窓 (`arm,gic-v2m-frame`、QEMU virt の GICv2 にある) の SPI に届ける。キュー i のベクタ i に、窓の `MSI_SETSPI_NS` の番地と SPI の番号を書き、割込みの処理は ISR を読まずにそのキューを処理する。窓・SPI・ベクタが足りなければ INTx のままにする
- MSI-X の表は 32 ビットずつ `virtio_cwrite32()` で書く。最初の版は 2 語の書き込みがコンパイラで `stp` にまとめられ、VMM がエミュレートできずに QEMU (HVF) が止まった
- モダンなデバイスでしか使わないので、KVM では `VNET_OPTS=,disable-legacy=on` を付けて起動する (`run-kvm.sh`)。比べる相手も同じモダンなデバイスで INTx の版 (`qemu-virt`) にした (`evidence/kvmexits-20261029-2357.txt`・`-2358.txt`)

| KVM (vhost-net、1 vCPU、モダンなデバイス) | INTx (`qemu-virt`) | MSI-X (`qemu-virt-msix`) |
|---|---|---|
| keep-alive 1 本 | 4,917 req/s | **5,884 req/s (+19.7%)** |
| keep-alive 8 本 | 37,366 req/s | **45,454 req/s (+21.6%)** |
| source | 895.1 Mbit/s | 922.2 Mbit/s |
| sink | 939.0 Mbit/s | 942.7 Mbit/s |
| QEMU で処理する MMIO (keep-alive 8 本の間、毎秒) | 9,500〜10,000 | **0** |
| 出入りの合計 (同、毎秒) | 約 50,000 (1 要求あたり 1.36) | 約 50,500 (1 要求あたり 1.11) |

- §4.6 の 3 で見込んだとおり、QEMU で処理する MMIO の大半は ISR の読み出しだった。MSI-X にすると 0 になり、その分 CPU の時間が空いて要求の速さが 2 割上がった
- 1 秒あたりの出入りの合計はほぼ同じで、要求が増えた分を同じ数の出入りでこなしている。残る出入りは、カーネルの中で済む virtio の通知 (MMIO) と WFI である

**3. TSO は手を付けなかった。** virtio-net のドライバは、送るバッファに `UK_NETBUF_F_GSO_TCPV4` が付いていれば TSO で渡す道を持っている。しかし lwIP は TCP のセグメントを相手の MSS 以下にしか作らず、lib-lwip のつなぎもこの印を付けない。使うには、lwIP の TCP にセグメントの切り方・再送のときの分け方・輻輳窓の数え方の変更が要る。upstream の lwIP にも無い大きな変更なので、見送った

### 4.8 送りの環が止まる仕組みと TSO (2026-10-31)

§5 の 2・3。客は有線の client。

**1. 止まったとき、GEM は送っていない記述子を飛び越えた先で止まっていた。** 止まる形 (`rpi-noterm32`: 1 枠に記述子 1 個、終端なし、送りの待ちなし、32 枠) に、止まったときの記述子の環と直前 16 回の送りの記録を RAM に残す機能 (`TXDUMP`) を足した `defconfigs/rpi-noterm32-txdump` で 1 回走らせた。source は 0.3 Mbit/s で止まった (`evidence/compare-baremetal-20261031-1346.txt`、写しは `evidence/txdump-20261031-1346.txt`)。割込みの版では、止まっている間に tx_kick を呼ぶのは 2 ms ごとの見回りのスレッドだけなので、写しを残すまでの回数を 100,000 回から 500 回 (約 1 秒) に減らした

| 写しの中身 | 値 |
|---|---|
| メモリ上で送っていない記述子 (USED が 0) | 11・12・13 だけ。ほかの 29 個は USED |
| GEM の TBQP (次に読む記述子) | **17** |
| TSR | 0x21 (USED の印を読んで止まった、送り終わり) |
| CPU が記述子 10 を書く直前の TBQP | 10 (GEM は 10 で止まって待っていた) |
| CPU が記述子 11 を書く直前の TBQP | **17** |

- CPU が 10 を書いて GEM を起こすと、GEM は 10 を送った後、メモリ上では USED になっている 11〜16 で止まらず、17 まで進んだ。そこで USED を読んで止まり、その後に CPU が書いた 11〜13 は、GEM の位置より後ろに残った。叩き直し (TSTART) は 17 から読み直すだけなので、何度叩いても進まない。これが止まりの正体である
- 11〜16 で止まらなかったのは、GEM が前の周で先読みした記述子 (そのときは USED が 0) の古い写しを使ったからとみている。そうであれば、この 6 個は前の周の枠を送り直している。先読みの深さ (16) と環の大きさ (32〜36 で止まり、40 以上で止まらない) の関係と合うが、GEM の先読みの中身は読めないので、確かめてはいない
- 2026-10-24 の写し (`evidence/txdump-20261024-2310.txt`) は、記述子を非キャッシュのメモリに置く前 (§4.1) のもので、送り終わりの印が 4 個ずつ (キャッシュの 1 行ずつ) そろって古くなっていた。キャッシュの行の上書き (§4 の 4) と混ざっており、今回の写しとは別の現象である
- 終端の記述子 (TXTERM) は、CPU が次の記述子に USED を書いてから今の記述子を渡すので、GEM が古い写しで先に進む前に止まる場所を作る。1 枠を記述子 2 個以上に分ける形 (§4.7 の 1) で止まらない理由はまだ分からない

**2. TBQP を最初の未送信の記述子へ戻す回復は、うまく行かなかった。** GEM が止まっていて、TBQP が最初の未送信の記述子を指していないとき、送りを止め (NCR の TE を 0)、TBQP をその記述子に書き、送りを戻す機能 (`RP1GEM_TXRESYNC`、`defconfigs/rpi-noterm32-resync`) を足した。叩き直しのたびに行う形 (`evidence/compare-baremetal-20261031-1354.txt`) でも、見回りのスレッドで同じ枠が 2 ms 前から残っているときだけ行う形 (`-1357.txt`) でも、keep-alive の試験の後でゲストが止まり、ウォッチドッグで戻った (結果は RAM に残らなかった)。同じ日に、UART0 に出す版 (`defconfigs/rpi-noterm32-resync-uart0`) で、回復の最初の 16 回を the serial console で読んだ (`evidence/uart0-20261031-1444.txt`、`compare-baremetal-20261031-1444.txt`)。回復は 17.8〜18.8 s の間に 8 回起き、TBQP は最初の未送信の記述子から 1 つ先 (5 回) か 1 つ手前 (3 回) にずれていた。8 回目の後は何も出ず、Unikraft の異常終了の表示も無いまま、ウォッチドッグで戻った。例外ではなく、CPU がどこかで止まったままになっている。送りを止めて戻す途中で、RP1 への読み書き (PCIe) が返らなくなったとみているが、確かめてはいない。ここで打ち切った。機能は既定 n のまま記録として残す。標準の版 (TXTERM、128 枠) はこの形に入らないので、使う必要は無い

**3. TSO。** Pi 5 の Linux (macb のドライバ) では eth0 の TSO が有効で、RP1 の GEM は TSO の仕組みを持っている (ethtool の ioctl の ETHTOOL_GTSO で 1)。ただし、ベアメタルの source は既に 944 Mbit/s で 1 GbE の上限に近く、TSO で速くなる余地は小さい。効くのは仮想化の送り (KVM で約 1 Gbit/s、受けは約 5 Gbit/s、§4.4 の 9) だが、lwIP の TCP が MSS より大きなセグメントを作らないという §4.7 の 3 の制約は変わらない。見送ったままにする

### 4.9 今の版と客での 3 者比較 (2026-11-04)

§4.2〜§4.4 の比較は、客が client、割り当て器が binary buddy のときのものである。客を pi5b (Debian 13、有線 1 GbE、往復 約 0.1〜0.3 ms) に替え、今の既定 (TLSF で起動時の 0 埋めなし) で、SQLite・nginx・Redis と同じ回の中で 3 回ずつ測り直した (`../ARM_NATIVE_BENCHMARK.ja.md` §1.4・§2.2、`../rpi-baremetal-port/apps-3way.sh`)。3 者ともパケットの処理まで 1 コアに収め (ネイティブは `taskset -c 1` で Ethernet の割込みもコア 1、KVM は 1 vCPU・`-m 512M` で QEMU 全体とホストの割込みをコア 1)、クロックは ARM 2.4 GHz・core 910 MHz (ベアメタルは tryboot.txt に `force_turbo=1`)、ネイティブと KVM は Pi の起動から 180 秒後に測った (`../ARM_NATIVE_BENCHMARK.ja.md` §5.5)。

| 測定 (3 回の平均) | Linux ネイティブ | Unikraft KVM | Unikraft ベアメタル |
|---|---|---|---|
| 1 接続 (req/s) | 6,230 | 4,738 (0.76×) | 10,777 (1.73×) |
| 8 接続 (req/s) | 46,878 | 32,902 (0.70×) | 108,421 (2.31×) |
| 要求ごとに接続し直す (req/s) | 3,396 | 2,488 (0.73×) | 5,296 (1.56×) |
| 送り・受け 256 MiB (Mbit/s) | 935・935 | 946・943 | 943・941 |
| サーバのメモリ (2026-11-03) | 常駐メモリのピーク 0.70 MiB | TLSF のピーク 3.86 MiB (起動の分を含むおそれ) | TLSF のピーク 2.61 MiB |
| 客の測定の間の CPU 時間 (秒) | サーバ 6.20、Pi 全体 7.99 | QEMU 17.19、Pi 全体 17.82 | 測れない |

- 2026-11-03 の回では、接続し直しが Unikraft で 0.2 倍 (KVM 680、ベアメタル 701 req/s) に落ちていた。lwIP の TIME_WAIT の接続が溜まるためで、rpi-nginx-port と同じ上限 (`LWIP_TCP_TIMEWAIT_MAX=64`、`../rpi-baremetal-port/patches-lwip/0004`) を既定の構成 (`rpi`・`rpi-irq`・`qemu-virt`・`fc`・`vz`) に入れた。`build.sh` は、この差分の入っていない古い lwIP のままのビルドの場所では止まる
- 2026-11-03 の回は、パケットの処理のコア (ネイティブはコア 0 で割込みを処理)、ベアメタルの core のクロック (500 MHz)、測る前の状態がそろっていなかった。そろえると、ネイティブの 8 接続は 51,904 → 46,878 req/s (−10%) になり、ベアメタルの比は 2.07 → 2.31 倍になった
- 記録: `../rpi-baremetal-port/evidence/apps3way-perf-20261104-1533.txt` と、その中の `evidence/compare-{native,kvm,baremetal}-20261104-*.txt`。2026-11-03 の回は `apps3way-perf-20261103-0907.txt`、上限を入れた後の確認は `compare-kvm-20261103-1111.txt`・`compare-baremetal-20261103-1112.txt`

## 5. 残り (2026-10-29 の整理)

1. 受けの枠が環に残る件 (§4.4 の 14、§4.6 の 1)。2026-10-29 の 6 回では、本当に詰まった形は一度も出なかった。出る条件が分かっていない。見回りのスレッドで実害は無い。2026-11-05: ネイティブの Linux はまとめ 0 で、別の枠の 27〜50 µs 後に届いた枠を環に残し、800 ns の 1 単位でそれを避けられた (`../ARM_NATIVE_BENCHMARK.ja.md` §1.7)。その 1 単位をここで書く `CONFIG_APPRPINET_RP1GEM_INTMOD_RX` を足した (既定 0 = INTMOD に書かない)。`defconfigs/rpi-rxcount` と `rpi-rxcount-intmod1` を 3 回ずつ (`intmod-ab.sh`、`evidence/intmod-ab-20261105-1211.txt`)、`../rpi-haproxy-port` でも同じ組を測ったが、どちらでも詰まった枠は出なかった。2 つずつ送る試験 (`gap-pairs-bm.sh`、`defconfigs/rpi-rxcount-trace` と `rpi-rxcount-intmod1-trace`、`evidence/gap-pairs-bm-20261105-1356.txt`) では、INTMOD 0 でも 1 でも、5.9〜55.6 µs のどの間隔でも 2 つ目は残らなかった。ネイティブの Linux はまとめ 0 で 35.7 µs のとき 16% 残した。Linux の取りこぼしはこのドライバでは起きず、1 単位は要らない。2026-10-25 に枠を残した条件はまだ分からない。`CONFIG_APPRPINET_RP1GEM_TRACE` は枠ごとの記録を残す (`../rpi-baremetal-port/pi-trace.py` で読む)
2. 1 枠に記述子 1 個の形で、送りの環が 36 枠以下で止まる件 (§4.4 の 13・15、§4.6 の 2、§4.7 の 1、§4.8 の 1・2)。止まったとき、GEM はメモリ上で USED の記述子を古い写しで飛び越え、送っていない記述子より先で止まっていた (2026-10-31)。TBQP を戻す回復はゲストが止まり、うまく行かなかった。1 枠を記述子 2 個以上に分ければ止まらない理由は分からない。標準の 128 枠 (TXTERM) では止まらない
3. 仮想化での VM の出入り (§4.6 の 3、§4.7 の 2)。MSI-X で、QEMU で処理する MMIO は 0 になった。MSI-X を既定にするか (モダンなデバイスが前提) は決めていない。TSO は lwIP の変更が要り、見送った。RP1 の GEM は TSO を持つが、ベアメタルの source は既に 1 GbE の上限に近い (§4.8 の 3)
4. 送信リングが満杯のときの空回り (`../rpi-baremetal-port/patches-lwip/0002-uknetdev-tx-yield.patch`) を lib-lwip へ報告するかどうか
