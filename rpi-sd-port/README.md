[日本語](README.ja.md)

# rpi-sd-port — read the SD card's FAT32 as Unikraft files

Reads the files of the SD card's boot partition (FAT32) from bare-metal Unikraft on the Pi 5, with `open`, `read`, `readdir` and `stat`. The block device is `../rpi-baremetal-port/rpisd.c` (read only, ADMA2, [`../rpi-baremetal-port/README.md`](../rpi-baremetal-port/README.md) §5.0.8); the file system is the read-only FAT32 written here (`fatro.c`). On QEMU the same runs on a virtio-blk disk image.

- Last updated: 2026-11-03
- Status: on Pi 5 bare metal, the four files read from the boot partition match, in size and CRC32, what Linux reads from `/boot/firmware`. Writing is refused with `EROFS`

## 1. Files

| File | What it is |
|---|---|
| `fatro.c` | Read-only FAT32 (a vfscore file system, type `fatro`). `mount("blkdev0", "/boot", "fatro", MS_RDONLY, "1")` mounts the first MBR partition of block device 0 (`"0"`: no MBR). The BPB, the chain in the first FAT, 8.3 names (with the lower-case flags) and long names (VFAT, ASCII only; other characters read as `?`), names compared without regard to case. Clusters that follow each other on the disk are read with one request (up to 128 KiB). Every operation that would change something returns `EROFS`. Block reads wait for completion with `finish_reqs` after submitting, so drivers that complete at once (rpisd.c) and later (virtio-blk) both work |
| `main.c` | Mounts it, lists the root directory, reads the files given as arguments (default: the Pi 5 boot partition's `config.txt`, `cmdline.txt`, `kernel_2712.img`, `bcm2712-rpi-5-b.dtb`) twice, in 64 KiB and in 777-byte reads, and prints size and CRC32. Checks that writing and creating are refused. On bare metal it leaves the results at the top of RAM (`pi-result.py`) and reboots; a crash reboots instead of powering off |
| `defconfigs/qemu-virt` | QEMU virt (virtio-blk-pci), TLSF without clearing at boot |
| `defconfigs/rpi` | Pi 5 bare metal (rpisd.c, watchdog and UART0, results in RAM) |
| `build.sh` | `bash build.sh <defconfig>` → `build-artifacts/sd_<defconfig>.img` |
| `check-linux.sh` | runs it on bare metal (UART0 recorded on the serial console) and compares size and CRC32 with what Linux reads from `/boot/firmware` |

## 2. Checked (2026-11-03)

**QEMU (Mac, HVF, virtio-blk, read-only image).** With an MBR + FAT32 image made by the Mac's `hdiutil` (512-byte clusters):
- Seven files (long names, an 8.3 name, inside a subdirectory, an empty file, 9 MiB) match in size and CRC32 what the Mac read. `abc.txt` opens `ABC.TXT`; a missing name gives `ENOENT`
- Reading in 777-byte pieces gives the same CRC32
- An image where two files were written alternately in 4 KiB pieces (each of 2,400 clusters in 300 runs, checked in the FAT) also matches in size and CRC32
- `open` for writing and creating a file are refused with `EROFS`

**Pi 5 bare metal** (`evidence/check-20261103-1334.txt`, `check-20261103-1338.txt`):
- Mounted the boot partition (first MBR partition, from sector 16384, 512-byte clusters, 1,032,408 clusters) and listed the 58 entries of the root directory with their long names
- The size and CRC32 of all four files match what Linux reads from `/boot/firmware`, also when read in 777-byte pieces
- Writing and creating are refused with `EROFS`
- Reading `kernel_2712.img` (10,197,590 bytes) and computing its CRC32 took 9.79 s with one request per cluster and 4.73 s with consecutive clusters read together. The time includes the app's CRC32 (bit by bit), so reading alone is faster; not measured separately
- After the runs Linux had no SD I/O errors in dmesg and mounted its root file system read-write

## 3. Not done

- Writing (to be tried on a card without a root file system). FAT needs both FATs and the directory entries updated correctly
- exFAT and FAT16 are not read
- ext4 (the root file system) is not read
- Non-ASCII characters in long names (no UTF-8)
- Measuring the read speed apart from the CRC32
