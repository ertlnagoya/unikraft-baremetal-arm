[English](README.md)

# rpi-sd-port — SD カードの FAT32 を Unikraft のファイルとして読む

Pi 5 のベアメタルの Unikraft から、SD カードのブートパーティション (FAT32) のファイルを、`open`・`read`・`readdir`・`stat` で読む。ブロックデバイスは `../rpi-baremetal-port/rpisd.c` (読むだけ、ADMA2、[`../rpi-baremetal-port/README.md`](../rpi-baremetal-port/README.ja.md) §5.0.8)、ファイルシステムはここで書いた読むだけの FAT32 (`fatro.c`) である。QEMU では virtio-blk のディスクイメージで同じものが動く。

- 最終更新: 2026-11-03
- 状態: Pi 5 のベアメタルで、ブートパーティションの 4 つのファイルを読み、Linux が `/boot/firmware` から読んだものと大きさ・CRC32 がすべて一致した。書きは `EROFS` で断る

## 1. ファイル

| ファイル | 中身 |
|---|---|
| `fatro.c` | 読むだけの FAT32 (vfscore のファイルシステム、型名 `fatro`)。`mount("blkdev0", "/boot", "fatro", MS_RDONLY, "1")` で、ブロックデバイス 0 の MBR の 1 番目のパーティションを付ける (`"0"` は MBR なし)。BPB、1 つ目の FAT の鎖、8.3 の名前 (小文字の印を含む) と長い名前 (VFAT、ASCII のみ。ほかの文字は `?`)、大文字と小文字を区別しない名前の比較。ディスクの上で続いているクラスタは 1 つの要求で読む (最大 128 KiB)。変更を伴う操作はすべて `EROFS`。ブロックの読みは、要求を出してから終わるまで `finish_reqs` で待つので、すぐ終わるドライバ (rpisd.c) でも後で終わるドライバ (virtio-blk) でも動く |
| `main.c` | 付けて、根のディレクトリを列挙し、引数のファイル (既定は Pi 5 のブートパーティションの `config.txt`・`cmdline.txt`・`kernel_2712.img`・`bcm2712-rpi-5-b.dtb`) を 64 KiB ずつと 777 バイトずつの 2 通りで読み、大きさと CRC32 を出す。書きと作成が断られることも確かめる。ベアメタルでは結果を RAM の上端に残して (`pi-result.py`) 再起動する。落ちたときは電源を切らずに再起動する |
| `defconfigs/qemu-virt` | QEMU virt (virtio-blk-pci)。TLSF で起動時の 0 埋めなし |
| `defconfigs/rpi` | Pi 5 のベアメタル (rpisd.c、ウォッチドッグと UART0、結果を RAM に残す) |
| `build.sh` | `bash build.sh <defconfig>` で `build-artifacts/sd_<defconfig>.img` を作る |
| `check-linux.sh` | ベアメタルで走らせ (UART0 を the serial console で記録)、Linux が `/boot/firmware` から読んだ大きさと CRC32 と比べる |

## 2. 確かめたこと (2026-11-03)

**QEMU (Mac、HVF、virtio-blk、読むだけのイメージ)。** Mac の `hdiutil` で作った MBR と FAT32 のイメージ (512 バイトのクラスタ) で確かめた。
- 7 つのファイル (長い名前、8.3 の名前、サブディレクトリの中、空のファイル、9 MiB) の大きさと CRC32 が、Mac で読んだ値と一致した。`abc.txt` で `ABC.TXT` が開け、無い名前は `ENOENT` になった
- 777 バイトずつ読んでも、同じ CRC32 になった
- 2 つのファイルを 4 KiB ずつ交互に書いて断片化させたイメージ (それぞれ 2,400 クラスタが 300 か所に分かれていることを FAT で確かめた) でも、大きさと CRC32 が一致した
- 書きのための `open` も作成も `EROFS` で断られた

**Pi 5 のベアメタル** (`evidence/check-20261103-1334.txt`、`check-20261103-1338.txt`):
- ブートパーティション (MBR の 1 番目、セクタ 16384 から、512 バイトのクラスタ、1,032,408 クラスタ) を付け、根のディレクトリの 58 項目を長い名前で列挙した
- 4 つのファイルの大きさと CRC32 が、Linux が `/boot/firmware` から読んだ値とすべて一致した。777 バイトずつ読んでも同じだった
- 書きと作成は `EROFS` で断られた
- `kernel_2712.img` (10,197,590 バイト) を読んで CRC32 を計算するのに、クラスタを 1 つずつ読む版で 9.79 秒、続いたクラスタをまとめて読む版で 4.73 秒かかった。この時間はアプリの CRC32 の計算 (1 ビットずつ) を含むので、読みだけの速さはこれより速い。分けては測っていない
- 走らせた後、Linux の dmesg に SD の I/O エラーは無く、ルート FS は読み書きでマウントされた

## 3. まだしていないこと

- 書き込み (ルート FS の無い別のカードで試す)。FAT は 2 つの FAT とディレクトリの項目を正しく更新する必要がある
- exFAT と FAT16 は読めない
- ext4 (ルート FS) は読めない
- 長い名前の ASCII 以外の文字 (UTF-8 にしていない)
- 読みの速さを CRC32 の計算と分けて測る
