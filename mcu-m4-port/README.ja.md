[English](README.md)

# mcu-m4-port — Unikraft を Cortex-M4 (QEMU の mps2-an386) で動かす

- 作成日: 2026-10-27
- 目的: MMU のないマイコンに，Unikraft と，Raspberry Pi 5 で動いたアプリケーションを，どこまで持って行けるかを調べる。対象は，QEMU が模擬する Arm の MPS2 ボード (AN386 のイメージ，Cortex-M4) で，実機ではまだ一度も動かしていない
- 状態 (2026-10-28): **試した 5 つのアプリケーションがすべて動いた** (§1)。hello，SQLite (speedtest1)，rpihello (スレッドを含む)，rpi-net-port のサーバ (lwIP，`main.c` は変更なし)，nginx である。nginx は nolibc の上ではビルドできなかったので，C ライブラリの musl を Cortex-M4 に載せて動かした (§1.5，§1.6)。hello と SQLite は musl の上でも動く。そのあと，イメージを小さくする設定を比べ (§1.8)，割込みコントローラ (NVIC) のドライバと PendSV による横取りを加えた (§1.9，§1.10)

この文書の数値は，すべて QEMU の模擬 (TCG) の上で得たもので，実際の Cortex-M4 の速さを示すものではない。

## 1. 結果

| アプリケーション | 出どころ | C ライブラリ | 結果 | アプリケーション側の変更 |
|---|---|---|---|---|
| hello | ここで作成 | nolibc，musl | 動く | — |
| SQLite 3.46.1 と speedtest1 | rpi-sqlite-port (同じソース) | nolibc，musl | 動く。`--size 20 --testset main` が最後まで通る | ソースは変更なし。nolibc では，ファイルを使わない VFS (`vfs.c`) と，ファイル関数の代わりを足した。musl では Pi 5 と同じ定義のまま (Unix VFS) |
| rpihello | rpi-baremetal-port/main.c | nolibc | 動く。`P1: OK` (時間待ち，スレッド，parwork，memtest) | 移植した。CPU のレジスタ，64 ビットの型，メモリの試験の大きさを変えた |
| rpi-net-port のサーバ | rpi-net-port/main.c | nolibc | 動く。HTTP，sink，source が `test-net.sh` に通る | 変更なし。同じファイルに，BSD の型のヘッダと，nolibc にない C ライブラリの関数 3 つを足した |
| nginx 1.28.3 | app-ports/nginx-port | musl | 動く。`test-nginx.sh` に通る (HTTP の要求 700 回，404) | 変更なし。64 ビット用に作られた `ngx_auto_config.h` の値のうち，32 ビットで違う 3 つをコンパイラの引数で与えた |

イメージの大きさ (`arm-none-eabi-size`，バイト。コード／データ／bss の順) は次のとおりである。実行の記録はこのリポジトリに入れていない。

| イメージ | コード | データ | bss |
|---|---|---|---|
| hello (nolibc) | 53,130 | 3,636 | 8,192 |
| hello (musl) | 647,088 | 9,252 | 12,340 |
| SQLite (nolibc) | 690,746 | 10,080 | 12,288 |
| SQLite (musl) | 1,300,148 | 16,324 | 16,436 |
| rpihello (nolibc) | 78,904 | 3,732 | 8,196 |
| rpi-net-port (nolibc) | 315,368 | 8,238 | 110,600 |
| nginx (musl) | 1,203,614 | 42,462 | 139,592 |

### 1.1 hello

リセットのベクタから起動し，ukprint と nolibc の `printf` で出力し，SysTick の割込みを使って `WFI` で 100 ms 眠り，semihosting で QEMU を終える。もう 1 つの defconfig (`mps2-an386-alloc`) では，同じことをメモリの割り当て器を入れて行う。割り当て器を入れると，TLS と補助スタックの準備も加わる。`mps2-an386-musl` は同じプログラムを musl でビルドしたもので，musl の初期化，main を別のスレッドで動かす設定 (`LIBUKBOOT_MAINTHREAD`，rpi-sqlite-port と同じ)，標準出力をコンソールにつなぐ posix-tty を含む。

### 1.2 SQLite (speedtest1)

rpi-sqlite-port が取得するソース (`../rpi-sqlite-port/fetch-sources.sh`) を使い，SQLite の定義も同じにした。違うのは OS の層だけで，`SQLITE_OS_OTHER` とし，ファイルを開かない小さな VFS (`app-sqlite/vfs.c`) を書いた。そのため，使えるのはメモリ上のデータベース (`--memdb`) だけで，時刻は単調増加の時計から取る。引数は，Pi 5 の `rpi-size20-*` の測定と同じ `--memdb --size 20 --testset main` とした。32 項目すべてが通った (模擬の時計で TOTAL 3.7〜6.5 s。QEMU の模擬の速さは Mac の負荷で変わる)。

musl でビルドした `defconfigs/mps2-an386-musl` では，SQLite の定義を rpi-sqlite-port と同じにした (Unix VFS を使い，`vfs.c`，`glue.c`，`math.h` は使わない)。ソースにも定義にも手を加えずに 32 項目すべてが通った (TOTAL は nolibc の版とほぼ同じ)。

必要だったことは次のとおりである。

- メモリ。SQLite は，Pi 5 の比較でも使った TLSF から `malloc` で取る。TLSF には，2 つの空き領域 (SSRAM2/3 と 16 MiB の PSRAM，計 約 20 MB) を両方渡す。バディ方式の割り当て器と SQLite 自身のヒープ (memsys5) の組み合わせでは，連続して取れるヒープが 8 MiB 弱に止まり，json の試験でメモリが足りなくなった。領域型の割り当て器では，ukboot がコンパイルできなかった (§3)。
- `math.h`。nolibc にはない。宣言だけのヘッダで足りた。`SQLITE_ENABLE_MATH_FUNCTIONS` を付けなければ，どの関数もリンクされない。
- `fopen`，`fclose`，`fwrite`，`fgets`，`unlink`。nolibc はファイルシステムの層があるときにしか定義しないので，代わりの関数を置いた (`app-sqlite/glue.c`)。speedtest1 がこれらを呼ぶのは，今回使わない引数のときだけである。
- `rtree` の試験には，Pi 5 と同じく `SQLITE_ENABLE_RTREE` が要る。`--testset main` を付けないと，speedtest1 はそこで終了コード 1 で止まる。`orm`，`cte`，`json`，`fp`，`parsenumber` の試験は，`--size 10` で通った。

### 1.3 rpihello

rpi-baremetal-port/main.c の確認のうち，Raspberry Pi に依存しないものを移した。

- CPU の識別 (ここでは Armv7-M の SCB のレジスタを読む) と，メモリの領域の一覧。
- `uk_sched_thread_sleep()` による 1 秒の時間待ちを 3 回 (いずれも 1,000,000 µs)。
- ここで足した試験として，2 本のスレッドが期待どおりの順に目覚めること。
- parwork を 1 コアで実行し，64 ビットの手元の計算と同じ値 (10^7 回で `0x0e6db1a4d29317e2`) を得ること。
- memtest で，16 MiB を 1 MiB ずつ書いて読み戻すこと (16 個のうち 13 個は PSRAM に入った)。

元のコードの移植性の問題が 2 つ見つかった。

- parwork と bench は，64 ビットの計算に `unsigned long` を使っている。これは arm64 (LP64) では 64 ビットだが，ここ (ILP32) では 32 ビットで，64 ビットの乗数が切り捨てられて結果が変わる。移植では `uint64_t` にした。
- memtest は `uk_palloc()` で割り当てるが，TLSF のつなぎのコードはこれを持たない。移植では `uk_malloc()` にした。

bench (AArch64 の PMU で CPU の周波数を測り，64〜256 MiB の領域を使う)，SMP，RP1，メールボックスは移していない。

### 1.4 rpi-net-port のサーバ

`../rpi-net-port/main.c` を変更せずにコンパイルした。1 本のスレッドで，POSIX のソケットの上で `poll()` を回し，8080 番で HTTP，5001 番で sink，5002 番で source を受ける。その下には，nolibc (Pi 5 では musl) の上の posix-socket，posix-poll と lwIP，協調型のスケジューラがある。さらに，ボードの SMSC LAN9118 の Ethernet のドライバ (`plat-mps2/lan9118.c`，FIFO を介した入出力，ポーリング) を新しく書いた。アドレスは QEMU の DHCP から受け取る (10.0.2.15)。

`test-net.sh` は，ユーザーモードのネットワークで QEMU を起動し，次の 3 つを確かめる。この試験は 5 回続けて通った。

- ab で 500 回の HTTP の要求 (keep-alive) を送る。
- sink に 4 MiB を送る。
- source から 4 MiB を受け取る。

ドライバのほかに必要だったことは次のとおりである。

- nolibc には，`perror`，`strcasestr`，`strncasecmp` がなく，lwIP の `<netinet/tcp.h>` が使う BSD の型 (`u_char` など) とバイト順の定義もない。`app-net/include/nolibc-compat.h` を `-include` で `main.c` より先に読み込ませ，関数は `app-net/compat.c` に書いた。
- posix-time が使うシステムコールの層 (syscall_shim) に，32 ビット ARM の対応がなかった (§3 の差分 07)。
- lwIP は乱数を求めるが，MPS2 には乱数の装置がない。`plat-mps2/rng.c` で，時計から作った種を登録した。**この種は予測できる**ので，試験用のネットワークでのポート番号やシーケンス番号に使うのが限度である。
- nolibc の `printf` は `%f` に対応しておらず，帯域の欄は `mbit_s=%.1f` のまま出る。

同時接続が 4 本以上になると，ab はしばしば 1 回目の要求のあとに "Connection reset by peer" で止まる。パケットを記録すると，接続を切っているのは Mac 側の QEMU のユーザーネットワークだった。同じサーバの arm64 版を QEMU/HVF で動かしても同じことが起きたので，試験では接続を 1 本にした。

### 1.5 nginx

nginx-port (`../app-ports/nginx-port`，読み出しだけ) のソースの一覧とコンパイルの引数を，ビルドのたびに nginx-port の `Makefile.uk` から取り込む (`NGX_DIR` だけを替える)。ソースは変更していない。設定 (`nginx.conf`) と `index.html` は rpi-nginx-port の `root/` にあるものと同じで，`app-nginx/mkinitrd.sh` が cpio にまとめ，イメージに埋め込む (QEMU は M プロファイルのイメージに initrd を渡さない)。rpi-nginx-port が帯域の測定に使う 1 MiB のファイルは，イメージを 4 MB の SSRAM1 に収めるために入れていない。ネットワークは §1.4 と同じ LAN9118 のドライバと lwIP で，ライブラリの選び方は rpi-nginx-port の `defconfigs/qemu-virt` にそろえた。割り当て器だけは，バディ方式ではなく TLSF にした。

nginx-port の `ngx_auto_config.h` は 64 ビットの対象で生成されている。値はすべて `#ifndef` で囲まれているので，32 ビットで違う値 (`NGX_PTR_SIZE`，`NGX_MAX_SIZE_T_VALUE`，`NGX_SIZE_T_LEN`) を `app-nginx/Makefile.uk` でコンパイラに渡した。`off_t` と `time_t` は musl では 64 ビットのままなので，そのほかの値は同じである。

`test-nginx.sh` は，ユーザーモードのネットワークで QEMU を起動し，次の 4 つを確かめる。新しい作業場所でビルドしたイメージで通った (§1.7)。

- `/` の応答の本文が，rpi-nginx-port の `root/html/index.html` と同じであること。
- ab で 500 回の要求を 1 本の keep-alive の接続で送り，失敗がないこと。
- ab で 200 回の要求を，毎回新しい接続で送り，失敗がないこと。
- ないファイルに 404 を返すこと。

起動時に出る `uname()` と `gethostname()` の警告 (システムコールが実装されていない) は，Pi 5 の rpi-nginx-port でも出ている。

nolibc の上では，ビルドの途中で止まった。nolibc にないヘッダが 11 個 (`glob.h`，`grp.h`，`dlfcn.h`，`crypt.h`，`sys/resource.h` など) あり，それを空のまま置くと，型と定数の不足 (`sem_t`，`struct addrinfo`，`struct rlimit`，`RLIMIT_*` など) が出た。その先には関数の実装，シグナル，ファイルシステムも要るので，C ライブラリを載せることにした。newlib ではなく musl にしたのは，Unikraft の POSIX の層が musl の型を前提にしており，Pi 5 の nginx も musl で動かしたからである。

### 1.6 musl を Cortex-M4 に載せる

Unikraft の lib-musl (musl 1.2.3 とのつなぎ) は，arm64 と x86_64 にしか対応していなかった。必要だったことを，場所ごとに挙げる。lib-musl への変更は `patches-musl/`，Unikraft への変更は `patches-unikraft/` (差分 01，05，07，08) にある。

- スレッドのポインタ。musl の 32 ビット ARM 版は，スレッドのポインタを CP15 のレジスタか Linux の kuser helper から読む。Cortex-M4 にはどちらもないので，プラットフォームの `__aeabi_read_tp` を呼ぶようにした (musl への差分 0021)。TCB は `struct pthread` とちょうど同じ大きさ (32 ビットでは 112 バイト，arm64 では 200) で，スレッドのポインタの後ろの 8 バイトと重ねない。musl は TCB を「スレッドのポインタ − `sizeof(struct pthread)`」に置くので，大きさが違うと TLS の変数の場所がずれる。lib-musl のつなぎに，大きさが合っているかのコンパイル時の検査を入れた。
- システムコールの引数。Unikraft のシステムコールは 1 つの引数を 1 つの `long` として受け取り，番号は arm64 のものを使う (差分 07)。musl の 32 ビット ARM 版は，64 ビットの値を 2 つのレジスタに分けて渡すので，arm64 と同じく 1 つの値として渡すようにした (0022。4 GiB を超えるオフセットは切り捨てられる)。また，Unikraft の処理は musl 自身の構造体 (`time_t` が 64 ビット) を読み書きするので，時刻を扱うシステムコールはすべて time64 版として扱わせた。
- `fstatat`。musl は 32 ビットの Linux カーネルの `struct kstat` を渡し，それを `struct stat` に詰め直す。Unikraft の処理は `struct stat` を書くので，小さい `kstat` からはみ出して呼び出し元のスタックを壊し，nginx は番地 0 へ戻った。`kstat` を `struct stat` と同じ形にした (0023)。
- ソースの一覧。lib-musl の ARM の項目は古い musl のファイル名 (`memcpy_le.S` など) を挙げ，数学関数の表のデータを欠いていた。数学関数は arm64 の一覧からアセンブリを除いたものにした。musl のアセンブリは ARM 状態向けに書かれているので，Thumb-2 の IT ブロックをアセンブラに補わせる (`-mimplicit-it=always`，musl 自身のビルドと同じ)。32 ビットの `dlfcn.h` が `dlsym` を置き換える `__dlsym_time64` も加えた。
- スレッドの生成 (clone)。arm64 では，子のスレッドは execution environment (システムコールの時点のレジスタ) から再開する。ここではシステムコールが関数の呼び出しで，execution environment には引数しかないので，その方法は使えない。lib-musl の `__clone` が子のスタックの先頭に関数と引数を置き，子はそれを読んで関数を呼ぶ関数から始まるようにした (差分 08)。
- シグナル。ハンドラは今のスタックの上で関数として呼ぶ (sigaltstack には対応しない)。
- Linux の ABI のシグナル集合は 64 ビットだが，Unikraft の `uk_sigset_t` は `unsigned long` で，32 ビットでは 32 ビットしかない。musl が 8 バイトを渡すので，`rt_sigaction` が EINVAL を返し，nginx は起動時に止まった。64 ビットにした (差分 08)。
- 32 ビットで初めて表に出た upstream の問題がほかに 3 つあった。
  - シグナルのハンドラに渡す構造体のオフセットが，8 バイトのポインタを前提にしていた (差分 08)。
  - posix-process の `shutdown.c` が，`uk/config.h` を読み込む前に設定の値で分岐していた (差分 08)。
  - リンカの表の境界。§3 の差分 05 で述べる。
- ライブラリの順。lwIP の `include/sys/socket.h` は自前のヘッダを持たない C ライブラリ向けのもので，musl より先に置くと musl の型が見えなくなる。`build.sh` は musl を先に並べる (rpi-nginx-port と同じ)。

### 1.7 新しい作業場所での確認

2026-10-28 に，作業場所を消して `setup-workdir.sh` から作り直し (差分はすべて当たった)，イメージをビルドし直して動かした。musl を入れたときと，§1.8〜§1.10 を加えたときの 2 回で，どちらもすべて通った。2 回目は，割込みの版 (net，nginx) と横取りの版 (rpihello) と，§1.8 の大きさの比較も含む。記録は `evidence/*-20261028.txt` (2 回目のもの) にある。2 回目は Mac の負荷が高かった (負荷平均 40 以上) ので，SQLite の TOTAL は 1 回目 (約 3.7 s) より長い。

| イメージ | 結果 |
|---|---|
| hello (nolibc，`mps2-an386-alloc`，musl) | 3 つとも `WFI` で 100 ms 眠り，`main returned 0` |
| SQLite (nolibc，musl) | 32 項目が通る。TOTAL は 6.534 s と 6.473 s (2 回目) |
| rpihello | `P1: OK` |
| rpihello (横取りあり) | `PREEMPT: OK`，`P1: OK` |
| rpi-net-port のサーバ (ポーリング，割込み) | `NET: OK` |
| nginx (ポーリング，割込み) | `NGINX: OK` |

nolibc のイメージは，差分 05 と 08 を加えたあとも動きが変わらない。

### 1.8 イメージを小さくする

目的は，実機の候補 (内蔵の SRAM が 1〜2 MB の i.MX RT など) に収まる大きさを知ることである。手段は，Unikraft の 2 つの設定を defconfig に足してビルドし直すことで，`size-variants.sh` が `build.sh` の `VARIANT` と `EXTRA` を使って行う。

- `CONFIG_OPTIMIZE_SIZE`: `-O2` の代わりに `-Os` でコンパイルする。
- `CONFIG_OPTIMIZE_DEADELIM`: 関数とデータを別々のセクションに置き (`-ffunction-sections -fdata-sections`)，リンク時に使われないものを捨てる (`--gc-sections`)。

コードの大きさ (バイト) は次のとおりである。記録は `evidence/size-variants-20261028.txt` にある。

| イメージ | `-O2` (元の defconfig) | `-Os` | 未使用の削除 | `-Os` と未使用の削除 |
|---|---|---|---|---|
| hello (nolibc) | 53,130 | — | — | 14,224 (27%) |
| hello (musl) | 647,088 | — | — | 81,408 (13%) |
| SQLite (musl) | 1,300,148 | — | — | 554,300 (43%) |
| nginx (musl) | 1,203,614 | 1,020,910 | 754,546 | 644,710 (54%) |

`-Os` と未使用の削除を組み合わせたイメージは，4 つとも動作した (hello の 2 つ，SQLite の 32 項目，nginx の `test-nginx.sh`)。表から次のことが言える。

- 削れる量のほとんどは未使用の削除による (nginx の行)。musl とその周りのライブラリは，使わない関数を多く含む。hello (musl) は 647 KB が 81 KB になり，musl を載せた分の大部分は使われていなかった。
- nginx は 645 KB になる。データと bss は 41 KB と 135 KB で，ほかにヒープとスタックが要る。1 MB の内蔵 SRAM で動かすにはまだ大きく，SDRAM のあるボードか，フラッシュから直接実行する必要がある。

さらに LTO (`CONFIG_OPTIMIZE_LTO`，Unikraft では試験的) を加えると，hello (musl) は 79,104，nginx は 630,386 になったが，nginx は起動の途中で止まった (コンパイラが入れたトラップ命令 `udf`)。得られる差も小さいので，採らなかった。

### 1.9 割込みコントローラ (NVIC) と LAN9118 の割込み

目的は，受信を待つ間に CPU を眠らせることである。ポーリングでは，lwIP のスレッドが装置を読み続けるので CPU は眠らない。手段は次の 3 つである。

- `plat-mps2/nvic.c`: Armv7-M の NVIC を Unikraft の `uk_intctlr` のドライバとして書いた。外部割込みはすべて `_mps2_irq` (`start.S`) に入り，割込みの番号 (IPSR − 16) で `uk_intctlr_irq_handle()` を呼ぶ。
- LAN9118 の受信の割込み (`CONFIG_MPS2_LAN9118_IRQ`，AN386 では NVIC の 13 番)。rpi-net-port の rp1gem.c と同じく，割込みで受信の割込みを止め，lwIP が FIFO を空にしたときにもう一度有効にする。lwIP の受信の処理は，uknetdev のディスパッチャのスレッドで動かす (`LIBUKNETDEV_DISPATCHERTHREADS`。これがないと，lwIP が割込みの処理の中で動く)。
- `time.c`: 割込みが仕事を持ってきたら，idle の待機から抜ける (`sched_have_pending_events`)。眠った時間を `mps2_idle_ns` に数える。

結果は次のとおりである。ゲストが WFI で眠った時間は，起動から約 7.9 秒の時点でデバッガ (lldb) から読んだ (`evidence/idle-poll-vs-irq-20261028.txt`)。

| アプリケーション | 受信 | 試験 | 起動から約 7.9 秒のうち WFI で眠った時間 |
|---|---|---|---|
| rpi-net-port のサーバ | ポーリング | `NET: OK` (HTTP 2,594 回/秒) | 0 ms |
| rpi-net-port のサーバ | 割込み | `NET: OK` (HTTP 4,117 回/秒) | 7,886 ms |
| nginx | ポーリング | `NGINX: OK` | 0 ms |
| nginx | 割込み | `NGINX: OK` | 7,857 ms |

割込みにすると，待機中のゲストは時間の 99% 以上を眠って過ごす。ポーリングでは一度も眠らない。毎秒の要求の数は QEMU 上の値で，この測定のときは Mac の負荷が高かった (負荷平均 40 以上) ので，ポーリングと割込みの差を表すものではない。なお，Mac の上の QEMU のプロセスは，ゲストが眠っていても CPU を 100% 使うので，比べるにはゲストの中の時間を使った。

不具合が 1 つあった。受信の関数は，FIFO が空の状態で呼ばれたときにしか割込みを有効に戻しておらず，最後のフレームを読んだあとは止めたままだった。lwIP はそれ以上読みに来ないので，最初のフレームのあと受信が止まった。最後のフレームを読んだあと，バッファが取れなかったとき，壊れたフレームを捨てたときにも，有効に戻すようにした。

### 1.10 PendSV による横取り

目的は，yield しないスレッドがあっても，ほかのスレッドが動けるようにすることである。Unikraft のスケジューラは協調型なので，手段は「横取りされるスレッドに自分で yield させる」ことにした (`CONFIG_MPS2_PREEMPT`，`plat-mps2/pendsv.S` と `preempt.c`)。

1. SysTick が 10 ms (`CONFIG_MPS2_PREEMPT_SLICE_MS`) ごとに PendSV を保留にする。PendSV の優先度は最も低いので，ほかの例外がないときにだけ入る。
2. PendSV の処理は，割り込まれたコードの例外フレームの下に，もう 1 つ例外フレームを積む。その戻り先は `_mps2_preempt_tramp` である。
3. 例外から戻ると，スレッドは自分のスタックの上でトランポリンを実行し，`uk_sched_yield()` を呼ぶ。ふたたび選ばれると，元のフレームから r0〜r3，r12，lr，フラグ，PC を戻して，割り込まれた所から続ける (r4〜r11 は yield の関数呼び出しで保たれる)。
4. 横取りしないのは次の場合である。IT ブロックの途中 (戻る先を変えると条件の状態が失われる)，idle スレッド，すでに待ちに入ろうとしているスレッド，idle の待機の間 (BASEPRI で PendSV を止める)。

app-rpihello に試験を足した。2 本のスレッドが，yield せずに 200 ms ずつ計算する。計算は短い parwork を繰り返し，前もって求めた値と比べるので，横取りで戻し損ねたレジスタやフラグがあれば結果が合わなくなる。

| 設定 | 各スレッドが見た中断の回数 (3 ms を超える空き) | 強制した yield | 計算の誤り |
|---|---|---|---|
| 横取りなし (`mps2-an386`) | 0 と 0 | — | 0 |
| 横取りあり (`mps2-an386-preempt`) | 21 と 21 | 42 | 0 |

横取りなしでは，1 本目が終わるまで 2 本目は動かない。横取りありでは 10 ms ごとに交代し，計算の誤りはなかった。同じイメージで，時間待ち，スレッドの順序，parwork，memtest の試験も通った。

ただし，**横取りは試験用であり，初期値では無効にしてある。** Unikraft の多くの部分 (割り当て器，lwIP，posix の層) は，スレッドが途中で CPU を失わないことを前提に，鍵をかけずに共有の状態を扱う。横取りを有効にすると，割込みが有効な所ならどこでも CPU を失うので，計算だけをするスレッドのほかには使えない。

## 2. 構成，ビルド，実行

| 場所 | 内容 |
|---|---|
| `patches-unikraft/` | Unikraft への差分 8 件 (§3)。`setup-workdir.sh` が専用の写しに当てる |
| `patches-musl/` | lib-musl への差分 (§1.6)。musl 本体への差分 3 件 (0021〜0023) は，lib-musl の `patches/` に足す形で含む |
| `plat-mps2/` | 外部プラットフォーム (`P=` で渡す)。ベクタ表とリセット (`start.S`)，起動情報 (`setup.c`)，CMSDK の UART0 のコンソール (`uart.c`)，SysTick の時刻 (`time.c`)，例外の報告 (`fault.c`)，終了 (`shutdown.c`)，LAN9118 のドライバ (`lan9118.c`)，ukrandom 用の時計の種 (`rng.c`)，リンカスクリプト (`link.lds.S`) |
| `plat-mps2/nvic.c`，`plat-mps2/include/uk-intctlr/` | NVIC の `uk_intctlr` のドライバと，割込みの番号の範囲 (§1.9) |
| `plat-mps2/pendsv.S`，`plat-mps2/preempt.c` | PendSV による横取り (§1.10，`CONFIG_MPS2_PREEMPT`) |
| `plat-mps2/pal/include/uk/plat/pal/` | 1 コアで MMU のない前提のプラットフォーム抽象層 (PRIMASK による割込みのマスク，TLS と補助スタックのポインタは変数に置く，ページ表のない 4 KiB のページ) |
| `app-hello/`，`app-sqlite/`，`app-rpihello/`，`app-net/`，`app-nginx/` | §1 のアプリケーション。それぞれ `defconfigs/mps2-an386` を持つ (app-nginx は musl)。app-hello と app-sqlite は，musl でビルドする `defconfigs/mps2-an386-musl` も持つ |
| `app-nginx/mkinitrd.sh` | nginx の設定と `index.html` を cpio にまとめる (`build.sh` が呼ぶ。出力は `workdir/initrd-nginx.cpio`) |
| `setup-workdir.sh` | `../base` (`../tools/setup-base.sh` が作る) から Unikraft，lib-lwip，lib-musl を写し，lib-tlsf を取得し，差分を当てる。musl，lwIP，TLSF の本体は 1 回だけ取得する (`../tools/fetch-lib-sources.sh`) |
| `build.sh [defconfig] [app]`，`run-qemu.sh [defconfig] [app]`，`test-net.sh`，`test-nginx.sh` | ビルド (Docker，`arm-none-eabi-gcc`)，実行，ネットワークの試験 (rpi-net-port のサーバ，nginx) |
| `size-variants.sh` | 大きさを減らす設定でビルドし，大きさを並べる (§1.8) |

Unikraft の写しは `rpi-baremetal-port/workdir` とは別に持つので，ここでの変更は Raspberry Pi のビルドには影響しない。

前提は次のとおりである (詳しくは [`../GETTING_STARTED.md`](../GETTING_STARTED.md)，英語)。

- Docker と `qemu-system-arm` (QEMU 11.0.0 で確かめた)。`test-net.sh` には `ab` と `nc`，`test-nginx.sh` には `ab` と `curl` も要る。
- `../tools/setup-base.sh` で `../base` を用意しておく。
- SQLite のソースを `../rpi-sqlite-port/fetch-sources.sh` で取得しておく。
- nginx には，`../app-ports/nginx-port/src` (ソース。`../app-ports/fetch-sources.sh nginx` で取得する) と `../rpi-nginx-port/root/` (設定と HTML) を使う。

```bash
bash mcu-m4-port/setup-workdir.sh
```

```bash
bash mcu-m4-port/build.sh mps2-an386 sqlite
```

```bash
bash mcu-m4-port/run-qemu.sh mps2-an386 sqlite
```

```bash
bash mcu-m4-port/build.sh mps2-an386 net && bash mcu-m4-port/test-net.sh
```

```bash
bash mcu-m4-port/build.sh mps2-an386 nginx && bash mcu-m4-port/test-nginx.sh
```

比べるための版は，`VARIANT` と `EXTRA` で defconfig に設定を足してビルドする。結果は `build-artifacts/<app>_<defconfig>-<VARIANT>.elf` で，`run-qemu.sh` と試験には `<defconfig>-<VARIANT>` を渡す。

```bash
VARIANT=irq EXTRA="CONFIG_MPS2_LAN9118_IRQ=y" bash mcu-m4-port/build.sh mps2-an386 nginx
```

```bash
bash mcu-m4-port/test-nginx.sh mps2-an386-irq
```

`run-qemu.sh` は，`TIMEOUT` 秒 (既定 20) を過ぎると QEMU を止め，124 を返す。QEMU に渡す追加の引数は `QEMU_ARGS` で指定する。終了コードは終了の種類を表し，通常の停止で 0，クラッシュで 1，想定外の例外で 255 になる。`main()` の戻り値は ukboot が終了の処理に渡さないので，終了コードには現れない。結果は出力 (`P1: OK`，`TOTAL`，`NET: OK`，`NGINX: OK`) で判断する。

メモリの使い方は次のとおりである。

- イメージ (番地 0 のベクタ表，コード，データ，bss) は，0x00000000 からの SSRAM1 に置く。
- 起動用のスタックは，SSRAM2/3 の末尾 (0x203f0000〜0x20400000) に置く。
- SSRAM2/3 の残りと PSRAM (0x21000000，16 MiB) は，空きメモリとして渡す。

QEMU は M プロファイルのイメージに `-append` を渡さないので，コマンドラインはイメージに組み込む (`CONFIG_MPS2_CMDLINE`)。

## 3. Unikraft に加えた変更

元にしたのは，Unikraft v0.21.0 に `../upstream-patches` の共通パッチを当てたものである。この中の 32 ビット ARM のアーキテクチャは名前だけで，あるのは，数個のヘッダ，ARM 状態用の除算の補助ルーチン，arm64 の命令を含む `ctx.c`，32 ビットの Linux のシステムコールの番号表だけだった。

| 差分 | 内容 |
|---|---|
| 01 | `ARCH_ARM_32` のプロセッサの選択肢に Cortex-M4 を足す (`-mthumb -mcpu=cortex-m4 -mfloat-abi=soft`)。Armv7-M 用の `uk/arch/arch.h`，`__isr`，`uk/asm/ctx.h`。TLS (`arm/tls.c`，AArch32 EABI の variant 1，arm64 のものから作った。lib-musl が求めたときは，arm64 と同じく TCB をスレッドのポインタの後ろの 8 バイトと重ねない)。文脈切り替え (`arm/ctx.S`，協調型のスケジューラ用) |
| 02 | uklcpu，ukpal，ukpcpuvar の 32 ビット ARM 用のアーキテクチャのヘッダ。CPU ごとの変数は直接読み書きする (1 コア) |
| 03 | ukdebug の ARM 用の `uk/arch/crash.h` と `uk_crash_populate_descr()`。クラッシュ画面を切ったときもビルドする |
| 04 | nolibc 用に，musl の `arch/arm/bits/signal.h` と `float.h` を足す (musl v1.2.5) |
| 05 | リンカの表 (要素を配列として順にたどるセクション) の境界を，32 ビットの対象でも正しくする |
| 06 | `heap_init()` を `LIBUKBOOT_INITALLOC` のときだけコンパイルする |
| 07 | 32 ビット ARM のシステムコールの層を，関数の呼び出しとして実装する (引数を，AArch32 の Linux の ABI と同じレジスタに置く)。番号表は，32 ビットの Linux のものから arm64 のものに替える |
| 08 | posix-process の 32 ビット ARM 版 (clone，シグナル，ucontext，execve)。シグナル集合を 64 ビットにし，シグナルの構造体のオフセットをポインタの大きさから求め，`shutdown.c` で `uk/config.h` を先に読み込む |

差分 03，05，06 と，08 の一部は，Cortex-M に限らない問題の修正である。

- 05: 表の要素は `__align(8)` で宣言されている。32 ビットの対象では，要素の大きさが 8 の倍数でないもの (earlytab はポインタ 1 つ，スレッドの初期化表は 12 バイト，システムコールの前後に呼ぶ表はポインタ 1 つ，libparam は 28 バイト) の間に詰め物が入り，表をたどるコードが詰め物を要素として読む。最初のクラッシュ (`uk_boot_early_init()` が番地 0 へ分岐した) と，musl の hello で起動処理がやり直しになったクラッシュはこれだった。ポインタの大きさの境界にそろえるようにした (64 ビットでは 8 のままで変わらない)。また，初期化表の開始の記号はセクションの外で決まるので，4 バイトのコンストラクタの表の直後では，8 バイト境界にそろった最初の要素より 4 バイト前を指し，初期化関数の呼び出しがすべて 1 つずれた (nginx では，終了用の関数を初期化関数として呼んだ)。先に 8 バイト境界にそろえるようにした。
- 08: シグナル集合が `unsigned long` であること，構造体のオフセットが 8 バイトのポインタを前提にしていること，`shutdown.c` の読み込みの順は，どれも 32 ビットの対象で問題になる。
- 06: ほかのライブラリが `LIBUKALLOC` を選ぶと，`LIBUKBOOT_INITNOALLOC` の設定ではコンパイルできない。
- 03: `uk/assert.h` は常に `uk/arch/crash.h` を読み込み，`crash.c` は常に `uk_crash_populate_descr()` を呼ぶ。しかし，どちらも `LIBUKDEBUG_CRASH_SCREEN` のときにしかビルドされない。

もう 1 つ問題を見つけたが，TLSF を使ったので差分にはしていない。`LIBUKBOOT_INITREGION` の設定では，ukboot が，`uk_allocregion_init()` が今は返す `struct uk_allocregion *` を `struct uk_alloc *` に代入しており，GCC 14 ではエラーになる。03 と 06 が，同じ設定の arm64 や x86_64 のビルドでも問題になるかは確かめていない。

## 4. 制約

- **メモリ保護がない。** MMU がなく，MPU も使っていない。
- **スレッドは協調型が基本である。** 文脈切り替えは，関数の呼び出しの中で callee-saved のレジスタを保存するものである。PendSV による横取り (§1.10) は試験用で，計算だけをするスレッドにしか使えない。FPU の状態はどの文脈にも含めていない (soft-float)。スレッドの関数は `uk_sched_thread_exit()` で終える必要がある。
- **システムコールの入口がない** (SVC のハンドラがない)。システムコールは関数の呼び出しで，execution environment を受け取るものには引数から作ったレジスタの組を渡す。そのため，シグナルのハンドラは今のスタックの上で呼び (sigaltstack に対応しない)，`execve` と `vfork` は動かない。スレッドの生成は §1.6 の方法による。
- **musl のシステムコールの 64 ビットの引数は 32 ビットに切り捨てる** (§1.6)。4 GiB を超えるファイルのオフセットは扱えない。
- **割込み**は，SysTick と NVIC の外部割込みを扱う。外部割込みはすべて同じ優先度で，入れ子にしない。割込みで扱う装置は LAN9118 の受信だけで，UART はポーリングで書く。
- **RAM の上で動かしている** (QEMU が ELF を SSRAM1 に読み込む)。フラッシュのあるボードでは，`.data` の読み込み先をフラッシュに置き，リセット時に複製する必要がある。
- **乱数の種は予測できる** (§1.4)。
- **QEMU でしか動かしていない。** QEMU の時間の進み方は，Cortex-M4 のものではない。
- ukprint は，各メッセージの見出しの後ろに NUL の文字を 1 つ書く (空の `LVLC_RESET` を `sizeof` の長さで書き出すため)。これはどのアーキテクチャでも起きる upstream の動作である。32 ビットの `__vaddr_t` と `__paddr_t` を `%lx` で書く `-Wformat` の警告は，そのままにした。

## 5. 次に考えられること

1. 実機に載せる。候補は NXP i.MX RT1170/1060 (SRAM 1〜2 MB，SDRAM 32 MB，Ethernet) ないしは STM32H7 である。フラッシュからの直接実行と，ボードの Ethernet のドライバが要る。
2. hard-float と FPU の文脈を入れる。横取りを広く使うには，割り当て器などに鍵をかける必要がある。
3. 未使用の削除をした nginx (645 KB) を，フラッシュから直接実行する形にする (`.data` の複製，リンカスクリプト)。
4. rpihello と rpi-net-port のサーバも musl でビルドし，nolibc のための補い (`nolibc-compat.h` など) をなくす。
5. 差分 05 と 08 の汎用の部分 (表の境界，シグナル集合の大きさ，`shutdown.c`) を upstream に報告する。
