[日本語版](README.ja.md)

# rpi-net-port — Unikraft (lwIP) networking on each ARM path (P4)

- Created: 2026-10-24
- Context: Unikraft networking was first used on the Pi 5 under KVM (QEMU, virtio-net + vhost). Here we run it on the other paths (Virtualization.framework, Firecracker, and later Pi 5 bare metal)
- Status: works on QEMU, Firecracker and Virtualization.framework (§2). **On Pi 5 bare metal too, the RP1 Ethernet works with our own driver (`rp1gem.c`), and DHCP, HTTP and TCP TX/RX pass** (§3, §4). With a wired client, both TX and RX reach close to the 1 GbE limit, and the HTTP request rate is higher than native and KVM (§4.3). nginx also runs with the same driver ([`../rpi-nginx-port/`](../rpi-nginx-port/README.md))

## 1. Contents

- `main.c`: a small server that listens on 3 ports with lwIP sockets. A single thread runs `poll()`
  - 8080: HTTP. A fixed response per request (64-byte body, keep-alive)
  - 5001: sink. Receives and discards; when closed, prints the amount and bandwidth
  - 5002: source. Sends 256 MiB and closes
- defconfigs: `qemu-virt` (virtio-net-pci, both legacy and modern), `fc` (virtio-mmio), `vz` (modern virtio-net-pci, console is virtio console), `rpi` and `rpi-static` (Pi 5 bare metal, RP1 Ethernet, DHCP / static address, polling), `rpi-irq` (same, with interrupts; the version used for comparison). For diagnosis: `vz-poll` (no interrupts), `vz-debug` (prints the driver's uk_pr_debug, `APPRPINET_DRVDEBUG`), `rpi-notxgroup` (removes the wait on TX descriptors), `rpi-txdump` (saves the descriptor ring when TX stalls), `qemu-virt-wnd` (lwIP TCP window set to 2 MiB), `rpi-txterm` (terminating descriptor, 32 slots), `rpi-txterm-nowrite` (gap only), `rpi-extbd` and `rpi-txcsum` (isolation of the TX stall issue), `rpi-100` and `rpi-10` (link at 100 / 10 Mbit/s)
- Standard settings for Pi 5 bare metal (`rpi`, `rpi-static`, `rpi-irq`): TX writes a terminating descriptor (TXTERM), the TX ring has 128 slots, the RX ring 1024. `rpi-irq` also uses a thread that re-kicks leftover TX stalls every 2 ms (§4.4)
- Files for Pi 5 bare metal:
  - `rp1gem.c`: driver for the RP1 Ethernet (Cadence GEM) (§4). The diagnosis options EXTBD (extended descriptors) and TXCSUM (GEM generates TX checksums), and the defconfigs `rpi-extbd` and `rpi-txcsum`, are in §5 item 1
  - `rpirng.c`: hardware random number generator (§4.1, §4.3)
  - `rpiwdt.c`: watchdog (§4.3)
  - `ramlog.c`: also copies output to RAM (for diagnosis, `APPRPINET_RAMLOG`; read with `../rpi-baremetal-port/pi-ramlog.py`)
  - `rpiuart0.c`: also sends output to UART0 on GPIO 14/15 of the 40-pin header (`APPRPINET_UART0`, defconfig `rpi-uart0`; §4.5)
- Comparison procedure (§4.2, §4.3):
  - Run the server: `run-native.sh`, `run-kvm.sh`, `run-baremetal.sh`
  - Client: `compare-client.sh` (Mac, ab), `compare-remote.sh` (wired Linux client, wrk; set with `CLIENT_HOST`)
  - Native build: `build-native.sh`
  - Isolation of virtualized TX/RX (QEMU with and without vhost, 1 and 2 cores): `run-tap-compare.sh` (§4.4 item 4)
- lib-lwip is `RELEASE-0.21.0` (`ec55ae1`), cloned by `../tools/setup-base.sh` and copied by `../rpi-baremetal-port/setup-workdir.sh`. At build time, the lwIP core is fetched as a zip of the `UNIKRAFT-2_1_x` branch of unikraft/fork-lwip on GitHub (the version was not pinned until 2026-12-19, when `../tools/fetch-lib-sources.sh` fixed it to commit bef26c4, the same files; the sha256 of the one fetched on 2026-10-24 is `1cf15ac8a70946f49327cfa4bc6923555b8c4ceeb11e4dc4f20e530b674403af`)
- Because the zip is extracted, we added `unzip` to the Docker image (`uk-build:trixie`). build.sh does not rebuild an existing image, so rebuild it with `docker build -t uk-build:trixie -f ../rpi-baremetal-port/Dockerfile.build ../rpi-baremetal-port`

```bash
bash build.sh qemu-virt
qemu-system-aarch64 -accel hvf -cpu host -M virt -smp 1 -m 512M -nographic \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18080-:8080 -device virtio-net-pci,netdev=n0,disable-legacy=on \
  -kernel build-artifacts/net_qemu-virt.img
curl http://127.0.0.1:18080/
```

## 2. What we verified (2026-10-24)

We tried the HTTP response, source (guest sends 256 MiB) and sink (send to the guest) once each (`run-qemu.sh`, `run-vz.sh`, `run-fc.sh`). The bandwidths are one-off reference values, and conditions are not matched. Records are in `evidence/` (re-taken at 19:40–19:41 with the final version of diff 22).

| Path | Device | Result | source | sink |
|---|---|---|---|---|
| QEMU/HVF (Mac, slirp) | virtio-net-pci (legacy) | works | 1.41 Gbit/s | 1.43 Gbit/s (64 MiB) |
| QEMU/HVF (Mac, slirp) | virtio-net-pci (modern, `1af4:1041`) | works (modern virtio-pci from diff 19) | 1.41 Gbit/s | 1.43 Gbit/s (64 MiB) |
| Virtualization.framework (Mac, NAT) | modern virtio-net-pci | **works with diff 22** | 3.31 Gbit/s | 1.82 Gbit/s (256 MiB) |
| Firecracker v1.17.0 (Pi 5, tap) | virtio-mmio | works | 0.44 Gbit/s | 4.04 Gbit/s (256 MiB) |

The bandwidth is the guest's `P4: source/sink ... mbit_s=` output and is based on the guest clock. In an earlier run the same day (no record), VZ source was 2.74 Gbit/s, among others; run-to-run variation is large.

### 2.1 What we learned getting VZ to work

- **The VZ DTB has no `rng-seed`.** lwIP needs randomness at startup, so it failed with `Could not obtain randomness (-19)`. We pass the random seed on the command line (`random.seed=[0x… ×8]`, elements separated by spaces)
- **The first word of the command line becomes the program name (argv[0]).** If `random.seed=…` is written first, it is not read. A word is also needed after the library argument separator `--` (`rpinet random.seed=[…] -- run`)
- **VZ's virtio-net was rejecting the features the driver selected (diff 22).** The status stayed at ACK|DRIVER (0x3), neither FEATURES_OK nor DRIVER_OK was set, and nothing sent was processed. Unikraft's virtio-net does not read back FEATURES_OK, so it silently continued. Isolation found 2 causes:
  - The driver always selects `VIRTIO_NET_F_GUEST_ANNOUNCE`, which the device does not offer (QEMU offers it, so this was not a problem there)
  - VZ offers `VIRTIO_NET_F_HOST_TSO4` and `HOST_TSO6`, but rejects them when the driver selects them (rejected with TSO4 alone and with both TSO4 and TSO6; accepted when removed)
  - Diff 22: limit the selected features to those the device offered, read back FEATURES_OK, and if rejected, remove TSO and retry (on retry, write ACK, DRIVER and FEATURES_OK of the status together, because the MMIO path writes the status as is without OR-ing). QEMU legacy and modern do not reject, so behavior there is unchanged
  - Remaining point: `info_get` is called before feature negotiation and reports TSO4 based on the features the device offered, so it keeps reporting TSO4 even after the retry removes TSO. lwIP does not use TSO, so there is no actual harm
- The IP address is looked up by MAC address in macOS's DHCP record (`/var/db/dhcpd_leases`). lwIP's address assignment message is printed before the virtio console becomes usable, so it is not visible

### 2.2 Firecracker

We create a temporary tap device on the Pi (`sudo ip tuntap`, removed afterwards) and give the guest a static IP address (`netdev.ip=172.30.0.2/24:172.30.0.1`, `CONFIG_LIBUKNETDEV_EINFO_LIBPARAM`). TX (source) was slow, 1/9 of RX. The cause was that `run-fc.sh` pinned the whole Firecracker process to 1 core (`taskset -c 1`), so the vCPU and the VMM thread that processes virtio-net TX competed for the same core (§4.3 item 7). Separating them with `CPUS=1,2` made TX 3.4 times faster.

## 3. Pi 5 bare metal (2026-10-24 evening)

The Pi 5 Ethernet is a Cadence GEM (MACB) inside the RP1 (the south bridge behind PCIe), and the PHY is a BCM54213PE. We wrote a probe to check it from bare-metal Unikraft (`../rpi-baremetal-port/rp1probe.c`, defconfig `rpi-rp1probe`). With `pciex4_reset=0` added to tryboot.txt, we booted 8 times, and all 8 returned on their own. Records are `../rpi-baremetal-port/evidence/rp1probe-20261024.txt` (runs 1–4 used an earlier version of the probe) and `rp1-regs-*.txt`.

```bash
cd ../rpi-baremetal-port && bash build.sh rpi-rp1probe
TRYBOOT_EXTRA="pciex4_reset=0" bash pi-checkpoints.sh build-artifacts/rpihello_rpi-rp1probe.img
ssh pi5 "sudo python3 -" < pi-result.py      # result
ssh pi5 "sudo python3 -" < pi-dump.py        # dump of RP1 registers (values under Linux: tools/rp1dump.py)
```

| What we checked | Result |
|---|---|
| Read RP1 at the same address as Linux (CPU 0x1f00000000 → PCIe 0) | `0xdeaddead` (the value the RC returns for "no response"). No exception |
| PCIe RC (0x1000120000) | ID 0x271214e4 (Broadcom 2712), **link is up** (PCIE_STATUS bits 4 and 5) |
| Firmware's outbound window | **CPU 0x1c00000000–0x1c3fffffff → PCIe 0x80000000** (differs from the Linux setup) |
| Read RP1 through that window | **chip id 0x20001927, GEM module id 0x00070109** (same as the Linux record) |
| Firmware's inbound window | 64 GiB (0x15) from PCIe 0 in RC_BAR2 |
| RP1 config space | `0xffffffff`. The RC bus number is still 0 (the firmware did not enumerate). The BARs are already set, so this is not a problem |
| Register differences from under Linux | Output disable (bit 7) of the pad for the PHY reset pin (GPIO 32); Ethernet TX and TSU clocks (0x18084, 0x18144, etc.) are stopped; GEM is stopped |
| Turn on the clocks, clear the pad output disable, release reset | **The PHY answered at address 1** (ID 0x600d, 0x84a2 = BCM54213PE). After restarting autonegotiation, the link came up in 3.2–4.2 s; link partner at 1000 Mbit/s full duplex |
| Move the RC inbound window to start at PCIe 0x10_0000_0000, send DHCPDISCOVER with GEM | **The 2 frames sent went out, and an OFFER from the LAN DHCP server was received** (192.0.2.10; same MAC as Linux, so the same address). The content of the received frame was readable, so DMA (0x10_0000_0000 + physical address) also works |

- RP1 DMA addresses host memory as 0x10_0000_0000 + physical address (the DT rp1 `dma-ranges`; under Linux too, the upper part of the GEM descriptor addresses is 0x10). This falls just outside the firmware's inbound window (PCIe 0–64 GiB), so, like Linux, we moved the window
- PCIe is not coherent (no `dma-coherent` in the DT), so descriptors and buffers are cleaned / invalidated in the cache before handing over / reading
- GEM advances to the next descriptor after each send, so TX descriptors are used in order as a ring (reusing the same descriptor did not send from the second frame on)
- We did not check the clock register names against Linux clk-rp1. We matched the values under Linux by turning on only those that were stopped

## 4. Pi 5 bare-metal driver (rp1gem.c, 2026-10-24 night)

We turned the procedure verified in §3 into a uknetdev driver (`rp1gem.c`, `CONFIG_APPRPINET_RP1GEM`).

- In the platform init stage (uk_plat_initcall), if RP1 is visible and GEM is present, it registers with uknetdev. lwIP finds it in the lib stage and calls start; start wakes the PHY, waits for the link (about 3 s), and starts GEM
- The default is polling without interrupts (lwIP creates a polling thread when there is no RXQ_INTR). The interrupt version is in §4.1. DMA uses static buffers, copied to and from netbufs
- Random seed: lwIP needs randomness at startup. We could not confirm whether the firmware DT chosen node has rng-seed (Linux deletes it after reading), so we mix kaslr-seed and the generic timer value and pass it to ukrandom (not usable for cryptography). Later we added a driver for the BCM2712 hardware random number generator (§4.1)
- Static address: `CONFIG_APPRPINET_RP1GEM_IPV4` and `_GW` (passed to lwIP via einfo). If empty, DHCP
- On real hardware, test with `run-baremetal.sh`: it boots with tryboot (`pciex4_reset=0` in tryboot.txt), tests HTTP, source and sink from the Mac, and the guest leaves the counted amounts in RAM after 120 s and reboots. The result is read from the Linux it returns to

```bash
bash build.sh rpi                 # DHCP. rpi-static uses the static address in defconfigs/rpi-static
bash run-baremetal.sh             # static version: bash run-baremetal.sh build-artifacts/net_rpi-static.img
```

- Environment-dependent values: `IP=192.0.2.10` and `PI=pi5` in `run-baremetal.sh`, and `192.0.2.10/24` and `192.0.2.1` in `defconfigs/rpi-static`, are the pi5 LAN values; change them for your environment. For the DHCP version, `IP=` assumes the DHCP server gives the same address to the same MAC as Linux
- Prerequisites are the same as for real hardware in `../rpi-baremetal-port` (`mem=8176M` on the Pi's Linux, passwordless sudo, `pi-checkpoints.sh` copies `pi-tryboot.sh` to the Pi and tryboots)

Final version (`evidence/baremetal-20261024-2124.txt`, DHCP, 1 run):

| Item | Result |
|---|---|
| Address | 192.0.2.10 by DHCP (same MAC as Linux, so the same address). HTTP answered about 40 s after pi-checkpoints started (approximate) |
| source (guest → Mac) | 256 MiB in 7.04 s (about 305 Mbit/s) |
| sink (Mac → guest) | 16 MiB in 0.66 s (about 205 Mbit/s) |
| HTTP | all 10 requests 11.5–18.3 ms. 100 requests in 2.27 s (mean 23 ms) |

In the version before re-kicking leftover TX stalls (2104), 2 of the 10 HTTP requests took 0.55 and 2.21 s, and 100 requests took 31.4 s (mean 0.31 s, which works out to roughly 20% stalling). Re-kicks happened just over 20,000 times in 120 s (`gem_tx_rekick`).

What we fixed to get it working (records listed in `evidence/README.txt`):

1. **TX checksum generation (DMACFG bit 11).** Copying the Linux value as is risks GEM computing over the checksum that lwIP inserted in software (Linux macb zeroes the field before handing over). We removed it. However, removing it alone did not make DHCP pass (2019), and we did not confirm whether this was a cause
2. **RX length.** lwIP's RX netbuf comes with the usable size in `len`, but we were cutting the length by tailroom (0), so we passed zero-length frames to lwIP (in the dump of RX descriptors in 2038, the descriptor length was 78 versus 0 passed; the dump is not kept in the records). This means all received frames were discarded. After the fix (2044), it answered HTTP for the first time
3. **TX restart.** GEM stops when it hits a used descriptor, and TSTART while it is about to stop can be ineffective. We re-kick TSTART also while waiting. DHCP got an address after fixing 2 and 3 (2053); we did not separate which one helped (in 2008–2019 not a single DHCP response frame was counted, so the OFFER was not arriving at all)
4. **Descriptors and cache lines.** A descriptor is 16 bytes, and 4 fit in one cache line. Rewriting one and cleaning the line overwrites, with stale values, the results GEM wrote to the other descriptors in the same line (TX done, frame received). For RX, we return the 4 descriptors of a line together; for TX, we do not write the next one until the other descriptors in the same line have finished sending. With this, source, which had stopped at 581080 bytes (2057), passed 256 MiB (2100)
5. **Added after the independent review.** Check for leftover TX stalls (the last frame is left when a CPU TSTART coincides with GEM stopping) on every poll and re-kick. Do not receive jumbo frames (discard frames spanning descriptors). Zero the status word when returning RX descriptors

### 4.1 Fixed the 3 remaining points (2026-10-24 late night)

1. **Descriptors in non-cacheable memory.** We place a 2 MiB-aligned region (`nc_area`) in BSS, and after boot walk the page table (TTBR0, 4 KiB granule) to change the attributes of that 2 MiB block to Normal Non-cacheable (MAIR index 3) (break-before-make: invalidate, flush the TLB, then rewrite). The descriptor rings are placed there, and per-descriptor clean / invalidate is no longer needed (`gem_desc_nc=1`).
   - However, **removing the TX wait for the other descriptors in the same line to finish makes TX stall** (2141: source 68 MB in 20 s, 56 million re-kicks, 110 s for 100 HTTP requests). Keeping the wait, 256 MiB was sent in 6.8 s with NC memory (2150), so no problem is visible with NC memory. Why the wait is needed and how we removed it are in §4.3. The wait is kept by `CONFIG_APPRPINET_RP1GEM_TXGROUP` (default 1); the 0 version is in `defconfigs/rpi-notxgroup`
2. **Interrupts (RP1 MSI-X).** `CONFIG_APPRPINET_RP1GEM_IRQ` (`defconfigs/rpi-irq`). The path is GEM → RP1 MSI-X vector 6 → PCIe write (0xff_ffff_f000) → RC inbound BAR3 → MIP0 (0x10_0013_0000) → GIC SPI 128+6 (INTID 166, edge). What we set:
   - RC: bus number register (0x18; without it the RP1 config space cannot be read), inbound BAR3 (0x403c/0x4040) and the UBUS remap (0x40bc/0x40c0)
   - MIP0: all CFGL/H to edge, MASK_HOST to 0
   - RP1: entry 6 of the MSI-X table (BAR0; the firmware had placed it at 0x80410000), MSI-X enable, ENABLE and IACK_EN in MSIX_CFG(6). Write IACK on every interrupt
   - GEM's ISR is write-to-clear (IRQCOR = 0 in DCFG1). Unless the read value is written back, the interrupt never stops (2145: 55 million in 120 s). The RX interrupt, following the uknetdev contract, is re-enabled when the ring becomes empty (without re-enabling, only 1 frame is received, 2158). The TX used-bit-read (TUBR) interrupt keeps firing, so it is not used; we re-kick on TX complete (TCOMP)
   - Result (2204): source 256 MiB in 6.89 s, 100 HTTP requests in 2.40 s. 216,000 interrupts in 120 s (14,000 RX, 202,000 TX); re-kicks dropped from just over 20,000 to 122 (compared with 2150 under the same load; in the comparison runs 2211 and 2215 it was 1918 and 2051, depending on load)
3. **Hardware random number generator.** `rpirng.c` (`CONFIG_APPRPINET_RPIRNG`, enabled in `rpi`, `rpi-static` and `rpi-irq`). Registers the BCM2712 iproc-rng200 (0x10_7d20_8000) as a ukrandom driver. At this point it was **not actually used**: `rng_words=1` was the 1 word rpirng.c read as a self-check, and ukrandom read no words. The firmware puts rng-seed in the DT chosen node, and with `CONFIG_LIBUKRANDOM_DTB_SEED` (default y) ukrandom used that first and ignored this driver's registration (pointed out by the independent review). The fix is in §4.3

### 4.2 Native vs KVM vs bare metal (2026-10-24 22:08–22:22)

We ran the same `main.c` server in 3 ways and measured from the Mac with the same `compare-client.sh`.

- **Native**: runs on the Pi 5 Linux (`build-native.sh`, `run-native.sh`, statically linked, `taskset -c 1`)
- **KVM**: runs on Pi 5 QEMU/KVM (`run-kvm.sh`, `net_qemu-virt.img`, 1 vCPU, directly on the LAN with macvtap + vhost-net)
- **Bare metal**: `net_rpi-irq.img` (the version with interrupts, NC descriptors and the RNG)
- Items measured:
  - `ab -k` at concurrency 1 and 8
  - `ab` (no keep-alive) at concurrency 1
  - source: server → Mac, 256 MiB
  - sink: Mac → server, 64 MiB
- The governor was performance during measurement for native and KVM. Bare metal has no Linux governor; the frequency stays at whatever the firmware left (not checked)
- One round is native → KVM → bare metal, and we did 3 rounds. Only 2 rounds were obtained for bare metal
- source and sink values are server-side times (the Mac side can include nc waiting). For native (Linux) source, write returns once data is copied to the send buffer, so the server-side time comes out a few % shorter

| Mean (rounds) | ab -k conc. 1 (req/s) | ab -k conc. 8 (req/s) | ab conc. 1 (req/s) | source (Mbit/s) | sink (Mbit/s) |
|---|---|---|---|---|---|
| Native (3) | 170.8 (165.6–178.8) | 964.8 (905.6–1058.4) | 65.3 (59.0–70.4) | 361.5 (204.1–474.5) | 441.8 (366.6–570.5) |
| KVM (3) | 170.0 (158.2–176.4) | 1009.1 (914.7–1059.8) | 68.9 (66.1–70.8) | 456.9 (442.6–464.1) | 196.7 (192.1–201.2) |
| Bare metal (2) | 171.5 (170.8–172.1) | 967.9 (962.7–973.1) | 59.8 (59.7–60.0) | 296.4 (292.2–300.6) | 174.4 (172.3–176.6) |

How to read it:

- **The Mac is connected over Wi-Fi** (round trip about 5.7 ms). The request rate (ab) is almost the same for all 3 and is determined by the Wi-Fi round trip. Server differences are not visible. Bandwidth values are also capped by Wi-Fi and fluctuate a lot (native source 204–475 Mbit/s)
- Even so, bandwidth showed differences:
  - source (server sends): KVM > native ≒ bare metal. Bare metal waits for the descriptors in the same line on TX (`gem_tx_busy` is 98% of TX calls), and we think this is the cap
  - sink (server receives): native is more than 2 times KVM and bare metal. We think the lwIP side (receive window, copying) is the bottleneck. Both Unikraft variants are equally low, so we suspect the lwIP configuration rather than the driver. Not verified
- Until re-measured with something like iperf3 from a wired machine, we do not treat these as server performance differences
- Records: `evidence/compare-{native,kvm,baremetal}-*.txt`. Native 2208 is the first run, before `main.c` was fixed, with empty no-keep-alive ab; it is not included in the mean

We fixed `main.c` to close the connection after answering an HTTP/1.0 request without keep-alive (`ab` without keep-alive did not finish).

The points left here (TX descriptor wait, low sink, wired comparison, link negotiation) were resolved in §4.3.

### 4.3 Comparison with a wired client, and record of resolving the remaining items (2026-10-24 22:30 – 25 0:00)

(The values of 2026-11-03, with pi5b as the client and TLSF as the allocator, are in §4.9)


**Client.** `client` (Raspberry Pi, Debian 13, wired 1 GbE, round trip to pi5 about 0.7 ms, wrk 4.1, OpenBSD nc, curl). `compare-remote.sh` is copied over and run (`CLIENT_HOST=client bash run-{native,kvm,baremetal}.sh`). pi5b was not found on the LAN (the registered 192.0.2.12 did not answer, and scanning the /22, only pi5 and this machine had ssh open). From 2026-11-02 the scripts default to `pi5b` (192.0.2.15, wrk in `~/wrk-bin`), and `client` is no longer used; the tables above this note were measured from `client`.

Items measured (`compare-remote.sh`):
- `wrk -t1 -c1` and `wrk -t2 -c8` (keep-alive, 8 s each)
- `wrk -t1 -c1 -H "Connection: close"` (reconnect per request)
- source: server → client, 256 MiB
- sink: client → server, 256 MiB (`nc -N`)

source and sink are server-side times. Bare metal is `net_rpi-irq.img` (interrupts, NC descriptors, TXSPLIT, RNG, watchdog). One round is native → KVM → bare metal, and we did 3 rounds.

Differences in conditions: for native, the server was pinned with `taskset -c 1`, but kernel interrupts and softirqs can run on other cores. The KVM vhost-net thread also runs on another core. Only bare metal handles the driver, TCP/IP and server all on 1 core.

| Mean (3 rounds) | wrk conc. 1 (req/s) | conc. 1 mean latency (ms) | wrk conc. 8 (req/s) | reconnect per request (req/s) | source (Mbit/s) | sink (Mbit/s) |
|---|---|---|---|---|---|---|
| Native | 3,772 (3,770–3,773) | 0.263 | 27,114 (26,957–27,276) | 519 (485–546) | 941.4 (940.6–942.2) | 936.0 (935.5–936.2) |
| KVM | 3,365 (3,364–3,366) | 0.296 | 22,345 (22,273–22,391) | 508 (492–519) | 932.0 (922.8–945.9) | 944.3 (944.2–944.3) |
| Bare metal | 5,027 (5,019–5,034) | 0.197 | 39,072 (38,922–39,274) | 537 (509–568) | 829.7 (807.4–847.4) | 944.4 (944.4–944.4) |

How to read it:
- **Bare metal has the highest request rate.** At concurrency 1, 1.33 times native and 1.49 times KVM; at concurrency 8, 1.44 times native and 1.75 times KVM. Time per round trip is 66 µs shorter than native. The server is a single-thread poll loop (`main.c`), and we think not going through Linux system calls and the network stack is what helps (the breakdown was not measured)
- Reconnect per request (`Connection: close`) averages 508–537 req/s for all 3, with almost no difference. It appears to be determined by the client side (wrk connection setup and TIME_WAIT). With the client of 2026-11-03 (pi5b), lwIP's TIME_WAIT connections piling up on the Unikraft side turned out to drop it to 0.2× native, so the limit of 64 (`LWIP_TCP_TIMEWAIT_MAX`, as rpi-nginx-port) went into the default configurations (`../ARM_NATIVE_BENCHMARK.md` §1.4)
- sink is at the 1 GbE limit (about 940 Mbit/s of TCP payload) for all 3. We think the low Unikraft sink in the Wi-Fi comparison (§4.2) was due to the round-trip length and the TCP window, as in item 1 below
- For source, only bare metal is at 830 Mbit/s, 90% of the limit. The TX bandwidth went up because of item 2 below. We did not investigate the breakdown of the remaining 10%
- Records:
  - `evidence/compare-native-20261024-2336, 2340, 2344.txt`
  - `evidence/compare-kvm-20261024-2336, 2340, 2345.txt`
  - `evidence/compare-baremetal-20261024-2337, 2341, 2345.txt`

What we resolved:

1. **We think the low sink was due to the round-trip length and the TCP window.** lwIP's receive window is 262142 bytes (fixed in lib-lwip's lwipopts.h). At the Wi-Fi round trip (5–10 ms under load), window ÷ round trip is the cap. We confirmed by widening the window only once, on KVM; bare metal was not re-measured over Wi-Fi.
   - We added a diff to lib-lwip (`../rpi-baremetal-port/patches-lwip/0001-tcp-window-kconfig.patch`) so that the window, send buffer and window scale factor can be chosen by config (defaults stay at the original values)
   - With the KVM version with a 2 MiB window (scale 6) (`defconfigs/qemu-virt-wnd`), with the Wi-Fi client, sink went 197 → 552 Mbit/s and source 457 → 540 Mbit/s (`evidence/compare-kvm-20261024-2237.txt`, 1 run)
   - Wired (round trip 0.7 ms), the default window reaches the limit, so the comparison version keeps the default
2. **Removed the TX descriptor wait (`CONFIG_APPRPINET_RP1GEM_TXSPLIT`).** With one descriptor per frame, removing the wait makes TX stall.
   - When stalled, the GEM TX position (TBQP) pointed to the one after the last descriptor handed over, and that descriptor was still marked unsent (2254, `gem_kick_tbqp` = `gem_kick_last` + 1)
   - In the version that dumps the descriptor ring (`CONFIG_APPRPINET_RP1GEM_TXDUMP`, `defconfigs/rpi-txdump`, 2310, dump in `evidence/txdump-20261024-2310.txt`), TBQP stopped at 20, and the TX-done marks were scattered (20–22 done, 23 not, 24 and 25 done, 26–29 not)
   - GEM processes descriptors in order, so this pattern should not normally occur. The HAVE_PAGING direct map (0xff80_0000_0000 + physical address, cacheable) has an alias of the same memory, so we made that NC too (`rp1gem_nc_setup`). It still stalled (2304), so the alias is not the cause
   - Splitting a frame into 2 descriptors (`CONFIG_APPRPINET_RP1GEM_TXD=2`) did not stall without the wait, and source went 337 → 848 Mbit/s (2248 → 2324). Later we found that writing a terminating descriptor like Linux (TXTERM) makes splitting unnecessary (§4.4 item 1)
   - Splitting into 4 gave 449 Mbit/s (2318). We think more fragments add more GEM DMA work
   - Why 1 stalls and 2 does not was not verified. Linux macb uses 24-byte extended descriptors (DMACFG bits 28 and 29) and TX checksum generation. Values read under Linux for comparison: DMACFG 0x70180f10, AMP 0x00010808, DCFG10 0x24444444
3. **Made the hardware RNG actually used.** We turned off `CONFIG_LIBUKRANDOM_DTB_SEED` in `defconfigs/rpi*`. ukrandom reads 8 seed words from rpirng.c (`rng_words=8`; the 1 self-check word is no longer counted)
4. **Read the link negotiation result.** From the PHY's 1000BASE-T status (reg 10), advertisement (reg 9) and link partner abilities (reg 5, 4), determine speed and full duplex and set them in GEM's NCFGR (`gem_speed=10001` is 1000 Mbit/s full duplex). At 10 / 100 Mbit/s the RGMII TX clock also needs changing, but this is not handled (only 1000 was verified)
5. **Watchdog (`rpiwdt.c`, `CONFIG_APPRPINET_RPIWDT`).** Arms the BCM2712 PM watchdog at 15 s early in boot. It is extended in the main loop, RX processing and link wait; if things hang, the whole system resets (tryboot is one-shot, so it returns to Linux). No one needs to power-cycle by hand
   - The remaining time is left in the result (`wdt_left`, in units of 1/65536 s; 14–15 s)
   - It actually worked: the runs where the nginx version hung right after boot (5 runs, such as `../rpi-nginx-port/evidence/baremetal-20261024-2355.txt`) all returned to Linux in 40–70 s without human intervention
6. **Increased RX descriptors 64 → 1024 (2026-10-25 1:00).** When nginx sent 1 MiB on 8 connections at once, RX descriptors ran out and frames were dropped (the difference between GEM's RX count and the number the driver received; BNA and RXOVR in RSR).
   - lib-lwip's TX (`uknetdev.c`) keeps retrying without yielding until the TX ring has room. With the cooperative scheduler, the RX thread cannot run during that time
   - Yielding once on the TX side (`uk_sched_yield`) dropped TX bandwidth to 1/10, so we dropped that
   - Increasing descriptors raised nginx 1 MiB from 61.6 → 107 MB/s ([`../rpi-nginx-port/`](../rpi-nginx-port/README.md))
   - `main.c` source (server side) also went 830 → 928 Mbit/s (928.2–928.4 in all 3 runs) (`evidence/compare-baremetal-20261025-0107, 0122, 0125.txt`). The bare-metal row in the table above is the value with 64. We think client ACKs were being dropped. The HTTP request rate did not change (4,917–5,038 at concurrency 1, 39,126–39,256 req/s at concurrency 8)
7. **Cause of slow Firecracker TX (§2.2).** `run-fc.sh` pinned the whole Firecracker process to 1 core with `taskset -c 1`. Firecracker's virtio-net does not use vhost, and guest TX is processed by the VMM thread, so on every send the vCPU and the VMM thread compete for the same core.
   - With `CPUS=1,2` (the vCPU and VMM thread can run on different cores), source went 442 → 1,522 Mbit/s and sink 4,091 → 6,610 Mbit/s (1 run each; the client is the Pi's own Linux, through tap)
   - Records: `evidence/fc-20261025-0000.txt` (2 cores) and `evidence/fc-20261025-0128.txt` (1 core; the first 1-core run was overwritten by a 2-core run in the same minute, so it was re-taken)
8. **Fixed the points from the independent review:**
   - Moved interrupt setup to registration (`rp1gem_init`). lwIP reads `info_get` before start, so on failure it reports no interrupts (polling)
   - Fixed 2 paths that returned with the RX interrupt still disabled (the path that discards frames spanning descriptors, and the path where a netbuf cannot be obtained)
   - Clean and invalidate once more after switching to NC
   - `main.c`:
     - Also close on `Connection: close`, and return `Connection: close` when closing
     - Process requests one at a time
     - Ignore SIGPIPE on native
   - `run-kvm.sh`, `run-native.sh`:
     - Clean up QEMU, macvtap and governor even if stopped midway (trap)
     - Check that the pid is qemu / rpinet before killing
     - Save the governor only if no save from a previous run remains
     - `run-kvm.sh` could not delete the previous run's log created by root, did not start QEMU, and read the old log (the first run at 22:37). This was fixed too

### 4.4 Tried the remaining network items (2026-10-25 morning)

1. **Writing a terminating descriptor stops the TX stall even with one descriptor per frame (re-kicks continue).** Linux macb has the CPU write a used mark into the next descriptor before handing a frame over (terminator), leaving one gap in the ring (`macb_tx_map`). Doing the same (`CONFIG_APPRPINET_RP1GEM_TXTERM`), it did not stall even with one descriptor and no TX wait, and source was 928.7 Mbit/s (`evidence/compare-baremetal-20261025-0500.txt`, 1 run). However, there were 85,505 re-kicks (`gem_tx_rekick`) in that run; it keeps nearly stalling and being re-kicked. If the descriptors could not be placed in non-cacheable memory (desc_nc = 0), it does not use the terminator and goes back to the line wait
   - Things tried before that did not help: making the direct-map alias NC, 24-byte extended descriptors (EXTBD), having GEM generate TX checksums (TXCSUM). We think the 2-way split (TXSPLIT) was acting as a substitute for the terminator by chance
   - Leaving only the gap (without writing the mark) also did not stall (§4.4 item 7, 1 run). The form with neither gap nor mark (the earlier form without TXTERM) did stall, so we think not filling the ring completely is what helps
   - The stall mechanism was not verified. We think that when the ring is completely full, GEM misreads a descriptor from one lap earlier that it prefetched (the TX-done marks in the dump were scattered, and TBQP went past the last descriptor handed over)
2. **Why nginx 1 MiB was at 96% of the limit: the TX ring size.** Even with the terminator it stayed at 107.4 MiB/s (`../rpi-nginx-port/evidence/baremetal-20261025-0506.txt`). Increasing the TX ring from 32 → 128 slots gave 110.9 MiB/s (99.3% of native) (`0512`). Config `CONFIG_APPRPINET_RP1GEM_TXFRAMES`
   - With this, we changed the standard settings (`defconfigs/rpi`, `rpi-static`, `rpi-irq`, `../rpi-nginx-port/defconfigs/rpi`) from TXSPLIT to TXTERM + 128 slots. TXSPLIT is kept
3. **100 Mbit/s link.** Removing the PHY's 1000BASE-T advertisement and bringing the link up at 100 Mbit/s (`CONFIG_APPRPINET_RP1GEM_FORCE100`, `defconfigs/rpi-100`) worked without changing the RGMII clock, with both TX and RX at 94.5 Mbit/s (the 100 Mbit/s limit) (`0519`, `gem_speed=1001`). Only the speed bits in NCFGR are needed. 10 Mbit/s was not tried
4. **Firecracker TX being slower than RX is not specific to Firecracker.** Measuring QEMU/KVM with the same tap and same client (the Pi's own Linux) (`run-tap-compare.sh`, `evidence/tapcmp-20261025-0523.txt`. In this run the client nc core was not pinned. Later we fixed the procedure to put the client on core 3):

   | | source (Mbit/s) | sink (Mbit/s) |
   |---|---|---|
   | QEMU, with vhost, 1 core | 1,046 | 4,875 |
   | QEMU, with vhost, 2 cores | 1,690 | 5,934 |
   | QEMU, without vhost, 1 core | 567 | 2,541 |
   | QEMU, without vhost, 2 cores | 956 | 3,140 |
   | Firecracker, 1 core (§4.3 item 7) | 442 | 4,091 |
   | Firecracker, 2 cores | 1,522 | 6,610 |

   - In QEMU, TX is 1/3–1/5 of RX in every configuration (Firecracker 1 core is about 1/9). Firecracker with 2 cores is faster than QEMU without vhost
   - The Firecracker rows are values from a separate run in §4.3 item 7 (`run-tap-compare.sh` runs only QEMU)
   - Unikraft's virtio-net uses notification suppression (EVENT_IDX). RX can receive large frames from the host (GUEST_TSO), but lwIP has no TSO, so TX goes out every 1,460 bytes. We think this is the main cause of the difference (not verified)

5. **Re-measurement with the final settings, and the reconnect-per-request delay.** We measured `rpi-irq` with the standard settings (TXTERM, 128 slots, RX 1024) 3 times (`evidence/compare-baremetal-20261025-0542, 0547, 0553.txt`):
   - Request rate: 5,034 req/s at concurrency 1, 40,475 req/s at concurrency 8
   - source 945.7 Mbit/s, sink 944.4 Mbit/s (server side). TX also matched native (941.4)
   - However, in the reconnect-per-request test, p99 was 0.35–1.1 s in all 3 runs
   - Suspected cause: at the time of the TX complete (TCOMP) interrupt, GEM is still running so no re-kick happens; if it stops right after, the last frame stays until the next RX or the lwIP timer. Two fixes:
     - (a) Also re-kick on the interrupt for stopping after reading a used descriptor (TUBR, also used by Linux macb) (`CONFIG_APPRPINET_RP1GEM_TUBR`)
     - (b) Right after a send, if the previous frame has finished sending but GEM is still running (about to stop), wait for it to stop and kick again (`gem_tx_settle`)

   | Form | Runs with long p99 | conc. 8 (req/s) |
   |---|---|---|
   | Neither | 3 of 3 (0.35–1.1 s) | 40,475 |
   | (a) only | 2 of 3 (about 120 ms) | 40,255 |
   | (a) plus waiting for the stop inside the interrupt | 2 of 3 (about 120 ms) | 40,466 |
   | (b) only | 1 of 2 (about 120 ms) | 38,731 |
   | (a) and (b) | 0 of 10 | 38,670 |

   - The 10 runs of (a) and (b) span 3 builds: versions with the wait limit as a count (2,000 reads) (c1facedfe612 for 0611 and 0613, 59a2fd0f7cf7 for 0616–0629), and a version with it as a time (20 µs) (0805–0811)
   - (b) actually re-kicked 0 times in 7 of the 10 runs (13, 19 and 1 times in the others). It is likely that the waiting right after a send itself (also waiting until done when GEM has started sending this frame) is what helps, rather than the re-kick. The mechanism is not understood
   - Because of the wait, the concurrency-8 request rate drops by about 4.5% (40,475 → 38,670)
   - `rpi-irq` temporarily used (a) and (b) with `CONFIG_APPRPINET_RP1GEM_TUBR`, but was later switched to the thread in item 6. The polling version (`rpi`) had no (a)/(b), and its reconnect-per-request p99 was 0.99 ms (0759, 1 run; source 945.8 Mbit/s)
   - nginx showed the opposite tendency (`../rpi-nginx-port/evidence/`):
     - Neither: 0 of 4 (0539, 0544, 0550, 0801)
     - (a) only: 1 of 1 (0607)
     - (a) and (b): 2 of 2 (0631, 0634)
     - (b) only: 1 of 2 (0645, 0651)
     - When long, 120–165 ms. It also happened in 1 of 5 runs back in the TXSPLIT days (0140)
   - nginx's `defconfigs/rpi` does not use (a)/(b). Both tendencies are based on few runs and cannot be called certain
   - Records: `evidence/compare-baremetal-20261025-0557–0811.txt` (listed in README.txt)

6. **Replaced the reconnect-per-request delay fix with a thread that checks for leftover TX stalls every 2 ms and re-kicks** (`CONFIG_APPRPINET_RP1GEM_KICKER=2`, 2026-10-25 9:00). It replaces (a)/(b) of item 5 and does not wait right after a send:
   - rpinet (`rpi-irq`), 3 runs: reconnect-per-request p99 0.95, 1.09, 1.18 ms. 5,031 req/s at concurrency 1, 40,364 req/s at concurrency 8 (no drop), source 945.7 Mbit/s, sink 944.4 Mbit/s (`evidence/compare-baremetal-20261025-0907, 0913, 0918.txt`)
   - nginx, 3 runs: p99 0.96, 1.09, 1.00 ms. 32,131 req/s at concurrency 8, 1 MiB at 109.6 MiB/s (`../rpi-nginx-port/evidence/baremetal-20261025-0910, 0916, 0921.txt`)
   - The thread found the last descriptor unsent 2,148–3,912 times per measurement (this also counts while GEM is sending). The number of actual re-kicks was not counted. In rpinet, `gem_tx_rekick` increased by about 2,000 over runs without the thread, so it seems most were actual re-kicks. In nginx it did not increase
   - One run after fixing the counting (12:14, `evidence/compare-baremetal-20261025-1214.txt`): found unsent 2,143 times, actually re-kicked 561 times. nginx (12:17): 3,987 and 428
   - However, in that rpinet run the reconnect-per-request p99 was 125 ms. With the thread, 1 of 4 rpinet runs is long. Better than without the thread (3 of 3, 0.35–1.1 s), but not eliminated. It remains even though leftover TX stalls are picked up within 2 ms, so we think the remaining delay has a cause other than leftover TX stalls
   - nginx was 0 of 4 even without the thread, so we cannot say it helped for nginx
   - `rpi-irq` and nginx's `defconfigs/rpi` were switched to this form. TUBR ((a)/(b) of item 5) is kept as an option
7. **Which function of the terminating descriptor helps** (`defconfigs/rpi-txterm-nogap`, `rpi-txterm-nowrite`, 32 slots):
   - Leave only the gap, do not write the mark: no stall, source 928.4 Mbit/s (`0859`, 1 run)
   - The form with neither gap nor mark (no TXTERM, no wait) stalled (2254, 2304, etc. in §4.3 item 2). From comparing these 2, we think not filling the ring completely is what helps (writing the mark (Linux macb's order) seems unnecessary). The current TXTERM does both
   - We also tried a "write the mark only, no gap" form (`0856`, source 9.6 Mbit/s), but that implementation overwrote the mark onto the descriptor of the oldest unsent frame one lap around the ring, destroying that frame (448 fewer frames sent than handed over). It is not usable for comparison, so we removed it, option and all
8. **10 Mbit/s link.** With the PHY advertisement limited to 10 Mbit/s only (`CONFIG_APPRPINET_RP1GEM_FORCE10`, `defconfigs/rpi-10`), it came up at 10 Mbit/s full duplex (`gem_speed=101`), with both TX and RX at 9.4–9.5 Mbit/s (the limit) (`0837`). As with 100 Mbit/s, the RGMII clock need not be changed
9. **The virtualized TX gap and TSO.** In QEMU, turning off large frames on guest RX (GUEST_TSO4, 6) (`DEVOPT=",guest_tso4=off,..."`) dropped RX from 4,981 → 1,937 Mbit/s on 1 core and 6,188 → 3,969 Mbit/s on 2 cores, while TX did not change, 1,052 → 1,086 Mbit/s (`evidence/tapcmp-20261025-0833, 0834.txt`, 1 run each). About 80% of the TX/RX gap on 1 core (4.7x → 1.8x) and about half on 2 cores is due to only RX being able to use large frames. We think the rest is per-frame TX overhead (lwIP copying and notification)
10. **Diff that yields in lib-lwip's TX retry** (`../rpi-baremetal-port/patches-lwip/0002-uknetdev-tx-yield.patch`, `CONFIG_LWIP_UKNETDEV_TX_YIELD`, default 0 = no yield). Tried with nginx 1 MiB:
    - RX ring 64, no yield: 72.9 MiB/s, difference from GEM's RX count 28,598 frames (`../rpi-nginx-port/evidence/baremetal-20261025-0935.txt`)
    - RX ring 64, yield every 64 retries: 49.1 MiB/s, difference 12,697 frames (`0938`). Even with yielding, frames were dropped, and it got slower
    - RX ring 1024, yield every 64 retries: 110.2 MiB/s, difference 0 (`0941`). Same as without yielding
    - Not yielding in the TX retry is not the only cause of RX descriptors running out. The fix remains a larger RX ring (1024)

11. **The remaining reconnect-per-request delay (about 120 ms) correlated with frames left unprocessed in RX.** We added to the thread of item 6 a function that wakes the RX thread if, while waiting for an RX interrupt, there is a received frame at the head of the ring (`gem_kicker_rx`).
    - With waking: in 7 rpinet runs (`evidence/compare-baremetal-20261025-1222–1245.txt`), reconnect-per-request p99 was 0.99–1.15 ms in all
    - Count only (no waking, `CONFIG_APPRPINET_RP1GEM_KICKER_RX_COUNTONLY`, `defconfigs/rpi-rxcount`), 3 runs (`1250, 1253, 1256`): only the run with p99 121 ms (1253) had 100 kicker checks with received frames left (`gem_kicker_rx_stale`); the other 2 had 0
    - Without waking, 2 of 7 runs were long (1 of the 4 thread runs including 1214, 1 of the 3 count-only runs); with waking, 0 of 7. The number of runs is small, and the difference may still be chance (Fisher's exact test p ≈ 0.23). The supporting evidence is the correlation that only the long runs had leftover frames
    - `gem_kicker_rx` (220–330 times) also counts the normal case where the RX thread simply has not run yet, so it is not a count of misses. Later we split out the cases where frames exist while the interrupt is not masked (IMR RCOMP is 0) into `gem_kicker_rx_lost`, and fixed `gem_kicker_rx_stale` to count only when the previous check also saw frames
    - lwIP TCP out-of-memory errors (`lwip_tcp_memerr`) were 0 in every run. However, in the LWIP_HEAP (malloc) configuration there are no memp / mem statistics, and malloc failures are not counted
    - With the fixed counting, we measured the count-only version 4 more times (`1428, 1431, 1433, 1437`, a version that also includes the interrupt handler re-reading ISR until empty (as Linux macb does)): 2 were long (121, 162 ms), and only those 2 had 99 and 201 checks with leftover frames; the 2 short ones had 0. Runs with frames present while the interrupt was not masked (`gem_kicker_rx_lost`): 147 and 240 in the long runs, and 45 and 46 even in the short runs
    - Taken together so far, all 3 long runs had leftover frames, and all 5 short runs had 0. Sometimes the RX interrupt does not arrive even though the interrupt is not masked (IMR RCOMP is 0). Re-reading ISR did not reduce it, so the handler's single read is not the cause (re-reading was reverted). Where it is lost (RP1 MSI-X IACK, MIP0, GIC) is not known
    - The kicker thread picks it up within 2 ms, so for `rpi-irq` and nginx's `defconfigs/rpi` we made waking standard too (check of the final version: `1441`, p99 1.02 ms, 0 checks with leftover frames)
12. **Per-frame overhead of virtualized TX: offloading checksums to the device.** We added a diff to lib-lwip (`../rpi-baremetal-port/patches-lwip/0003-uknetdev-tx-csum-offload.patch`, `CONFIG_LWIP_UKNETDEV_TX_CSUM_OFFLOAD`, default n). If the device supports partial checksums (virtio-net), lwIP does not compute TCP/UDP checksums, puts in only the pseudo-header sum, and leaves the rest to virtio-net with `NEEDS_CSUM`. On QEMU/KVM (`defconfigs/qemu-virt-csum`, `evidence/tapcmp-20261025-1302, 1303.txt`, 1 run each):

    | | not offloaded | offloaded |
    |---|---|---|
    | with vhost, 1 core | 1,078 | 1,104 (+2.4%) |
    | with vhost, 2 cores | 1,689 | 1,735 (+2.7%) |
    | without vhost, 1 core | 687 | 696 (+1.4%) |

    - The TX bandwidth (Mbit/s, server side) difference is 1.4–2.7%, about the same as the difference between the runs in item 9 (TX 1,052 → 1,086, +3.2%). With 1 run each, the difference is within the variation, and we can say offloading checksums barely changes TX. We think most of the per-frame overhead is not the checksum but the per-frame VM exits (virtio notifications) and copying. Reducing it would need TSO in lwIP (a large job)
13. **Even in the form that can fill the ring, it stalled only when the ring had 32 slots.** Without the terminating descriptor and without the TX wait (the form that can fill the ring), we changed only the TX ring size (`defconfigs/rpi-noterm32`, `64`, `128`, 1 run each, source server side):
    - 32 slots: stalls at 0.7 Mbit/s (`1314`). The numbers of frames handed over and sent match; no frames were lost
    - 64 slots: no stall, 945.2 Mbit/s (`1318`)
    - 128 slots: no stall, 945.8 Mbit/s (`1306`)
    - Even with 32 slots, leaving a gap prevents the stall (0859 in item 7). GEM's descriptor prefetch is 16 (TXBD_RDBUFF = 4 in DCFG10, 2 << 3 by Linux macb's formula), and we think that with a small ring, it misreads when the prefetch window overlaps a full ring (not verified)
    - With 1 run each, we cannot claim that 64 slots never stalls. The current standard (128 slots + gap) is on the side that did not stall under either condition

14. **Read the interrupt path at the moment of leftover RX frames** (`rp1gem_irq_probe`, count-only version `rpi-rxcount`). At kicker checks where the RX interrupt was not masked but frames had been left for 2 ms or more, we read GEM ISR RCOMP, RP1 INTSTATL bit 6, GIC pending / active (INTID 166), and RP1 MSIX_CFG(6) (`evidence/compare-baremetal-20261025-1607–1619.txt`, 5 runs):
    - 465 checks in total had leftover frames (559 over 6 runs including 94 in 1631 of the same version). In all of them, ISR RCOMP was not set, and neither RP1 nor GIC had the interrupt pending. The last MSIX_CFG read was 9 (ENABLE and IACK_EN)
    - What we can say is only that the interrupt is not left pending anywhere in GEM, RP1 or GIC (it is not the case that an MSI failed to deliver an RCOMP left in GEM's ISR). Reading ISR once afterwards cannot distinguish "RCOMP never fired" from "RCOMP fired and the handler cleared it"
    - At every check with leftover frames, the RCOMP interrupt was not masked (IMR was open). The handler always masks RCOMP on receiving it, and only the RX thread unmasks it, so the RX thread had already run. Consistent with the data are either (a) RCOMP did not fire for that frame, or (b) when the RX thread ran, the descriptor's USED was not yet visible, it saw the ring as empty, and re-enabled the interrupt (an ordering issue between GEM's descriptor write-back and RP1's MSI)
    - The path that leaves frames because an RX netbuf cannot be obtained (UNDERRUN) was 0 times (`gem_rx_underrun`, 4 runs `1623–1631`, 0 even in the long run 1631). This is not the cause either
    - If a wake-up were lost at the uknetdev semaphore, IMR should stay closed, which does not match the data. To distinguish, one could count whether the RX interrupt (`irq_rx`) increased between checks, or read an RP1 register once before re-enabling the interrupt on the empty path to flush upstream writes, etc. We stop here. The kicker thread picks it up within 2 ms, so there is no actual harm
15. **The ring-size threshold for TX stalls.** Without the terminator and without the wait (the form that can fill the ring), we also tried 40 and 48 slots (`1641`, `1644`, 1 run each): neither stalled, source 944.1 and 944.8 Mbit/s (server side). With the current version, 32 slots was tried only once, 1314, and it stalled. The older 2254 and 2304 also stalled with 32 slots. The threshold is somewhere in 33–40 slots; that 32 is exactly twice GEM's descriptor prefetch (16) is just one possible fit (we think it is related to the prefetch, but have not verified it)

### 4.5 Also sending output to UART0 on GPIO 14/15 (2026-10-25 evening)

Until now, Unikraft output went only to the debug UART (the 3-pin connector, uart10), and with no USB serial it could not be seen. We connected a the serial console (192.0.2.13, `ssh serial-console`) to UART0 on pins 8 and 10 (GPIO 14/15) of the 40-pin header, so we also send output there (`rpiuart0.c`, `CONFIG_APPRPINET_UART0`, defconfig `rpi-uart0` = `rpi-irq` + this).

- UART0 is a PL011 inside the RP1 (BAR1 + 0x30000), behind PCIe. As in rp1gem.c, it is accessed through the firmware's window (0x1c00000000, `pciex4_reset=0` in tryboot.txt). If the PCIe link is down, it is not used
- The required settings were matched to values read under Linux (`enable_uart=1`, `dtparam=uart0_console`):
  - GPIO 14/15 function set to UART0 (CTRL 0x84 = FUNCSEL 4), pads to 0x52 and 0x5a
  - Baud rate IBRD 27, FBRD 8 (115200 with a 50 MHz UART clock), LCR_H 0x70 (8N1, FIFO)
  - The UART clock did not need turning on. The RP1 clock registers left by the firmware were the same as the values under Linux, except for the Ethernet ones (which rp1gem.c turns on) (compared with `../rpi-baremetal-port/evidence/rp1-regs-baremetal-20261024-1930.txt`)
- As in ramlog.c, it wraps the operations of console 0 (the debug UART PL011) and writes the same output to UART0 too. posix-tty stdout goes only to console 0, so making it a separate console would lose the application output. On UART0, `\r` is added before `\n`
- It starts in the first platform init stage (`uk_plat_initcall_prio`, `UK_PRIO_EARLIEST`), so console output before that does not appear on UART0
- Each write waits until fully sent. In the version without waiting (the run in `evidence/baremetal-20261025-1758.txt`), the last line (`P4: done ...`) was cut off by the reboot right after (the UART0 record of that run is not kept)
- What we verified (`evidence/uart0-20261025-1805.txt`, the run of `baremetal-20261025-1802.txt`): on the the serial console's `/dev/ttyS1` (115200 8N1), the Linux reboot log → the first `rpiuart0:` line → the boot log and banner → the `P4:` lines (through `done`) → `login:` of the returned Linux could be read continuously. HTTP, source and sink also passed (client is the Mac, 1 run each; no speed comparison with the version without the extra output)
- Whether output still goes to the debug UART was not checked, since nothing is receiving it
- On Linux, the kernel command line (`console=ttyAMA0,115200`) and config.txt can send output to the same UART0 (the current pi5 setup; `login:` appeared on the the serial console). KVM guest output goes to QEMU's virtual PL011, so connecting QEMU's `-serial` to the Pi's `/dev/ttyAMA0` (`-serial /dev/ttyAMA0`; stop the host getty) sends it to the same line. The guest image need not change (tried 2026-10-25 22:08. `SERIAL=uart0 bash run-kvm.sh` in `../rpi-nginx-port`, README §6)

### 4.6 The remaining three items, tried (2026-10-29)

Items 1–3 of §5 were tried. The client is the wired client throughout.

**1. RX frames left in the ring.** Tried the method §4.4 item 14 named as the next step: after re-enabling the RX interrupt on the empty path, read GEM's ISR once before the last look at the ring (`CONFIG_APPRPINET_RP1GEM_RXFLUSH`, defconfig `rpi-rxcount-flush`). A PCIe read does not complete before the RP1's earlier upstream writes (descriptor write-backs) have arrived, so if the case is "the interrupt was handled but the descriptor was not yet visible", this should remove it. Booted alternately with the counting-only `rpi-rxcount`, 3 runs each (`evidence/compare-baremetal-20261029-1036` to `-1050.txt`).

| Build | Checks with a frame at the head while the RX interrupt was open (kicker_rx_lost) | Checks where a frame stayed across two checks with no frame received in between (kicker_rx_stale) |
|---|---|---|
| `rpi-rxcount` | 163, 182, 176 | 0, 0, 0 |
| `rpi-rxcount-flush` | 153, 151, 148 | 0, 0, 0 |

- With the read, kicker_rx_lost dropped by about a tenth but did not disappear. kicker_rx_lost also counts frames whose interrupt is on its way (a few µs), so counts of this size appear without any frame being left
- **The truly stuck case (kicker_rx_stale) did not occur today with either build.** On 2026-10-25 the same counting build showed it in 5 of 7 runs (4–258). Today each run served about 600,000 HTTP requests against about 370,000 on 10-25, so the conditions differ. Since the stall did not reproduce, whether the read helps cannot be said. It stays off by default

**2. Why a small TX ring stalls.** Tried 32 slots and the untried 36, without the terminating descriptor or TX waits, alternately, 2 runs each (`defconfigs/rpi-noterm36`, `evidence/compare-baremetal-20261029-1106` to `-1114.txt`).

| Ring | source (Mbit/s, server side) | Refused because the ring was full (gem_tx_busy) | GEM re-kicks (gem_tx_rekick) |
|---|---|---|---|
| 32 slots (2 runs) | 0.1, 0.1 | 5,249, 5,470 | 66,065, 74,297 |
| 36 slots (2 runs) | 0.4, 0.5 | 12,392, 12,553 | 60,647, 58,217 |
| 40 slots (10-25, 1 run) | 939.6 | 2,692,939 | 7,352 |
| 48 slots (10-25, 1 run) | 940.3 | 2,379,658 | 6,814 |
| 64 slots (10-25, 1 run) | 940.7 | 2,090,725 | 6,796 |

- 36 slots stall too. The boundary is somewhere in 37–40, not just at 32 (exactly twice the prefetch of 16)
- **The stall is not "the ring becomes full".** Rings of 40–64 that do not stall are refused as full more than 2 million times. Rings of 32 and 36 that stall are full only a few thousand times, but GEM stopped and was re-kicked 58,000–74,000 times (about 10 times the non-stalling rings). GEM stops in the middle of sending and cannot keep going even when re-kicked
- The link to the prefetch (16) is still not verified. The current standard (128 slots + a gap) is on the non-stalling side under both conditions, so there is no practical problem

**3. VM exits on virtualized TX.** Before thinking about how to reduce them, they were counted. While the KVM guest (vhost-net, 1 vCPU) was measured from the wired client, the host's KVM exit counters (debugfs) were read every second (`kvm-exits.sh`, `evidence/kvmexits-20261029-1122.txt`).

| Phase | Exits per second | of which in-kernel MMIO (virtio notifications) | of which MMIO handled in QEMU | of which WFI |
|---|---|---|---|---|
| keep-alive, 1 connection (4,874 req/s) | 19,600 (4.0 per request) | 4,890 | 4,890 | 4,890 |
| keep-alive, 8 connections (37,112 req/s) | 49,400 (1.3 per request) | 20,400 | 9,700 | 7,600 |
| source (928.6 Mbit/s, about 80,000 frames/s) | 50,000 | 44,500 (about 0.55 per frame) | 300–400 | 60–110 |
| sink (942.4 Mbit/s) | 50,700 | 25,400 | 8,400 | 8,100 |

- **TX already reaches nearly the line rate (928.6 Mbit/s).** On 1 GbE the exits do not limit bandwidth; they cost CPU time
- TX notifications are about 0.55 per frame: virtio's EVENT_IDX (no notification while the host says it needs none) already works (`virtqueue_notify_enabled` in `drivers/virtio/ring/virtio_ring.c`). Reducing them further needs TSO, carrying more per notification (a large job), or delaying notifications over a few frames
- On RX and keep-alive there are 5,000–10,000 MMIO exits per second handled in QEMU, heavier than exits handled in the kernel. Unikraft's virtio-pci does not use MSI-X and acknowledges each interrupt by reading the ISR register (`drivers/virtio/pci/virtio_pci.c` line 179). The ISR sits in a BAR handled by QEMU, so we think these reads are most of the MMIO handled in QEMU (the counts have not been matched). With MSI-X that read is not needed, so this is a candidate smaller than TSO

### 4.7 TX ring stalls, MSI-X and TSO (night of 2026-10-29)

Items 2 and 3 of §5. The client is the wired client throughout.

**1. The TX ring does not stall because of its size.** The noterm builds so far use one descriptor per frame, so the boundary (37–40) could be frames or descriptors. Builds that split each frame over 2 or 4 descriptors (`TXSPLIT`), with frames and descriptors set apart, were run once each (`defconfigs/rpi-split{2x16,2x20,4x8,4x12}`, `evidence/compare-baremetal-20261029-2346` to `-2354.txt`).

| Build | Frames × descriptors | source (Mbit/s) | GEM re-kicks (gem_tx_rekick) |
|---|---|---|---|
| `rpi-split2x16` | 16 × 2 = 32 | 909.0 | 281,408 |
| `rpi-split2x20` | 20 × 2 = 40 | 916.8 | 294,234 |
| `rpi-split4x8` | 8 × 4 = 32 | 603.1 | 135,395 |
| `rpi-split4x12` | 12 × 4 = 48 | 608.2 | 133,440 |

- None of the four stalled. Even a ring of 32 descriptors and 8 frames does not stall, so the stall depends neither on frames nor on descriptors: **it only happens with one descriptor per frame**
- The split builds re-kick 130,000–290,000 times, but sending continues after each. The drop to about 600 Mbit/s with 4 descriptors is the cost of splitting (the same direction as the TXD effect in §4.4 item 1)
- What happens with one descriptor per frame is not verified yet. In the dump of §4.3 item 2 (2026-10-24) the done marks were scattered when TX stalled. Our reading is that GEM's write-back overwrites a descriptor the CPU has just written nearby (the smaller the ring, the closer the CPU's write position is to GEM's write-back). Confirming it needs repeated dumps in the stalling mode
- The standard builds (`rpi`, `rpi-irq`, `rpi-static`) use one descriptor per frame (with the terminator, TXTERM) and 128 slots, so they are not on the stalling side. They give more bandwidth than the split mode (TXSPLIT), so the standard stays as it is

**2. MSI-X support for virtio-pci.** Unikraft's virtio-pci used INTx only and read the ISR register to acknowledge each interrupt; under KVM that read is an MMIO exit handled by QEMU (§4.6 item 3). A patch gives each virtqueue of a modern device its own MSI-X vector (`../rpi-baremetal-port/patches-unikraft/25-virtio-pci-msix-gicv2m.diff`, option `LIBVIRTIO_PCI_MSIX`, defconfig `qemu-virt-msix`).

- MSIs are delivered as SPIs through the GICv2m frame of the DT (`arm,gic-v2m-frame`, present on QEMU virt with a GICv2). Vector i of queue i gets the frame's `MSI_SETSPI_NS` address and the SPI number, and the handler processes that queue without reading the ISR. Without a frame, enough SPIs or vectors, the device stays on INTx
- The MSI-X table is written 32 bits at a time with `virtio_cwrite32()`. In the first version the compiler merged two word stores into an `stp`, which a VMM cannot emulate, and QEMU (HVF) aborted
- As it only works with modern devices, KVM is started with `VNET_OPTS=,disable-legacy=on` (`run-kvm.sh`). The baseline is the INTx build (`qemu-virt`) on the same modern device (`evidence/kvmexits-20261029-2357.txt`, `-2358.txt`)

| KVM (vhost-net, 1 vCPU, modern device) | INTx (`qemu-virt`) | MSI-X (`qemu-virt-msix`) |
|---|---|---|
| keep-alive, 1 connection | 4,917 req/s | **5,884 req/s (+19.7%)** |
| keep-alive, 8 connections | 37,366 req/s | **45,454 req/s (+21.6%)** |
| source | 895.1 Mbit/s | 922.2 Mbit/s |
| sink | 939.0 Mbit/s | 942.7 Mbit/s |
| MMIO handled by QEMU (during keep-alive 8, per second) | 9,500–10,000 | **0** |
| All exits (same, per second) | about 50,000 (1.36 per request) | about 50,500 (1.11 per request) |

- As expected in §4.6 item 3, most MMIO handled by QEMU was the ISR read. With MSI-X it is 0, and the CPU time freed raises the request rate by 20%
- The total exits per second stay about the same: more requests are served with the same number of exits. What remains are the virtio notifications handled in the kernel (MMIO) and WFI

**3. TSO was not attempted.** The virtio-net driver already sends a buffer with TSO when it carries `UK_NETBUF_F_GSO_TCPV4`. But lwIP never builds TCP segments larger than the peer's MSS, and the lib-lwip glue does not set the flag. Using TSO would need changes to how lwIP's TCP cuts segments, splits them on retransmission and counts the congestion window. That is a large change upstream lwIP does not have either, so it was left out

### 4.8 How the TX ring stalls, and TSO (2026-10-31)

Items 2 and 3 of §5. The client is the wired client.

**1. At the stall, the GEM had stopped beyond descriptors it had not sent.** We added to the stalling form (`rpi-noterm32`: one descriptor per frame, no terminator, no TX wait, 32 slots) the function that leaves the descriptor ring and a record of the last 16 sends in RAM when TX stalls (`TXDUMP`), as `defconfigs/rpi-noterm32-txdump`, and ran it once. source stalled at 0.3 Mbit/s (`evidence/compare-baremetal-20261031-1346.txt`, dump `evidence/txdump-20261031-1346.txt`). In the interrupt build only the 2 ms kicker thread calls tx_kick during a stall, so the number of calls before the dump was reduced from 100,000 to 500 (about 1 s)

| In the dump | Value |
|---|---|
| Descriptors not sent in memory (USED 0) | Only 11, 12, 13. The other 29 are USED |
| GEM's TBQP (next descriptor to read) | **17** |
| TSR | 0x21 (stopped on reading a USED mark, TX complete) |
| TBQP just before the CPU wrote descriptor 10 | 10 (the GEM was stopped there, waiting) |
| TBQP just before the CPU wrote descriptor 11 | **17** |

- When the CPU wrote 10 and woke the GEM, the GEM sent 10 and did not stop at 11–16, which are USED in memory, but went on to 17. It read USED there and stopped, and 11–13, written by the CPU afterwards, were left behind the GEM's position. A re-kick (TSTART) only rereads 17, so no number of re-kicks moves it. This is what the stall is
- Our reading is that the GEM did not stop at 11–16 because it used stale copies of those descriptors that it had prefetched on the previous lap (when their USED was 0). If so, those six re-sent frames of the previous lap. This fits the prefetch depth (16) and the ring sizes (stalls at 32–36, not at 40 or more), but the GEM's prefetched contents cannot be read, so it is not verified
- The dump of 2026-10-24 (`evidence/txdump-20261024-2310.txt`) was taken before the descriptors moved to non-cacheable memory (§4.1); its TX-done marks were stale in groups of 4 (one cache line each). It is mixed with the cache-line overwrite (§4 item 4) and is a different effect from this one
- The terminating descriptor (TXTERM) writes USED into the next descriptor before handing over the current one, which gives the GEM a place to stop before it can run ahead on stale copies. Why splitting a frame over 2 or more descriptors (§4.7 item 1) also avoids the stall is not known yet

**2. Putting TBQP back on the first unsent descriptor did not work.** We added a function that, when the GEM is stopped and TBQP does not point at the first unsent descriptor, disables TX (NCR TE = 0), writes TBQP to that descriptor and enables TX again (`RP1GEM_TXRESYNC`, `defconfigs/rpi-noterm32-resync`). Both doing it on every re-kick (`evidence/compare-baremetal-20261031-1354.txt`) and doing it only from the kicker thread when the same frame had been left for 2 ms (`-1357.txt`), the guest hung after the keep-alive tests and the watchdog brought the Pi back (no result was left in RAM). The same day, a build that also prints to UART0 (`defconfigs/rpi-noterm32-resync-uart0`) let us read the first 16 resyncs on the the serial console (`evidence/uart0-20261031-1444.txt`, `compare-baremetal-20261031-1444.txt`). There were 8 resyncs between 17.8 and 18.8 s, with TBQP one past the first unsent descriptor (5 times) or one before it (3 times). After the 8th nothing more was printed, with no Unikraft crash message, and the watchdog brought the Pi back. It is not an exception: the CPU stays stuck somewhere. Our reading is that a read or write to the RP1 (over PCIe) stopped returning while TX was being disabled and re-enabled, but this is not verified. We stopped here. The function stays, default n, as a record. The standard builds (TXTERM, 128 slots) are not in this form and do not need it

**3. TSO.** On the Pi 5's Linux (macb driver) TSO is enabled on eth0, so the RP1 GEM has TSO hardware (ETHTOOL_GTSO via the ethtool ioctl returns 1). But bare-metal source is already 944 Mbit/s, close to the 1 GbE limit, so there is little to gain. Where it would help is virtualized TX (about 1 Gbit/s on KVM, against about 5 Gbit/s for RX, §4.4 item 9), and the constraint of §4.7 item 3, that lwIP's TCP never builds segments larger than the MSS, is unchanged. It stays left out

### 4.9 Three-way comparison with the current build and client (2026-11-04)

The comparisons of §4.2–§4.4 were made with client as the client and the binary buddy allocator. They were measured again, three times each, with pi5b as the client (Debian 13, wired 1 GbE, round trip about 0.1–0.3 ms) and the current defaults (TLSF without clearing at boot), in the same rounds as SQLite, nginx and Redis (`../ARM_NATIVE_BENCHMARK.md` §1.4 and §2.2, `../rpi-baremetal-port/apps-3way.sh`). All three keep the packet work on one core (native on `taskset -c 1` with the Ethernet interrupts also on core 1; KVM 1 vCPU and `-m 512M` with the whole QEMU and the host's interrupts on core 1), the clocks are ARM 2.4 GHz and core 910 MHz (bare metal with `force_turbo=1` in tryboot.txt), and native and KVM were measured 180 s after the Pi booted (`../ARM_NATIVE_BENCHMARK.md` §5.5).

| Test (mean of 3) | Linux native | Unikraft KVM | Unikraft bare metal |
|---|---|---|---|
| 1 connection (req/s) | 6,230 | 4,738 (0.76×) | 10,777 (1.73×) |
| 8 connections (req/s) | 46,878 | 32,902 (0.70×) | 108,421 (2.31×) |
| New connection per request (req/s) | 3,396 | 2,488 (0.73×) | 5,296 (1.56×) |
| Send and receive 256 MiB (Mbit/s) | 935, 935 | 946, 943 | 943, 941 |
| Server memory (2026-11-03) | peak resident 0.70 MiB | TLSF peak 3.86 MiB (may include the boot) | TLSF peak 2.61 MiB |
| CPU time during the client run (s) | server 6.20, whole Pi 7.99 | QEMU 17.19, whole Pi 17.82 | cannot be measured |

- In the 2026-11-03 run, the new connection per request dropped to 0.2× on Unikraft (KVM 680, bare metal 701 req/s). lwIP's TIME_WAIT connections piled up, so the limit rpi-nginx-port uses (`LWIP_TCP_TIMEWAIT_MAX=64`, `../rpi-baremetal-port/patches-lwip/0004`) went into the default configurations (`rpi`, `rpi-irq`, `qemu-virt`, `fc`, `vz`). `build.sh` stops on a build directory whose lwIP is the old one without that patch
- In the 2026-11-03 run, the packet-work cores (native handled the interrupts on core 0), the bare-metal core clock (500 MHz) and the state before measuring were not matched. With them matched, native on 8 connections went from 51,904 to 46,878 req/s (−10%), and bare metal's ratio went from 2.07× to 2.31×
- Records: `../rpi-baremetal-port/evidence/apps3way-perf-20261104-1533.txt` and the `evidence/compare-{native,kvm,baremetal}-20261104-*.txt` it names. The 2026-11-03 run is `apps3way-perf-20261103-0907.txt`; the check after adding the limit: `compare-kvm-20261103-1111.txt`, `compare-baremetal-20261103-1112.txt`

## 5. Remaining (as of 2026-10-29)

1. RX frames left in the ring (§4.4 item 14, §4.6 item 1). In the 6 runs of 2026-10-29 the truly stuck case never occurred; what makes it occur is unknown. No actual harm thanks to the kicker thread. 2026-11-05: native Linux leaves a frame arriving 27–50 µs after another in the ring when its moderation is 0, and one 800 ns step avoids it there (`../ARM_NATIVE_BENCHMARK.md` §1.7). `CONFIG_APPRPINET_RP1GEM_INTMOD_RX` (default 0 = INTMOD not written) writes that step here; with `defconfigs/rpi-rxcount` and `rpi-rxcount-intmod1`, 3 runs each (`intmod-ab.sh`, `evidence/intmod-ab-20261105-1211.txt`), and the same pair in `../rpi-haproxy-port`, no frame was stuck with either. In a two-datagram test (`gap-pairs-bm.sh`, `defconfigs/rpi-rxcount-trace` and `rpi-rxcount-intmod1-trace`, `evidence/gap-pairs-bm-20261105-1356.txt`) no second datagram was left at any gap from 5.9 to 55.6 µs with INTMOD 0 or 1, while native Linux with moderation 0 left 16% at 35.7 µs: the Linux miss does not happen with this driver, and the step is not needed. What left frames on 2026-10-25 is still unknown. `CONFIG_APPRPINET_RP1GEM_TRACE` keeps a per-frame record (read with `../rpi-baremetal-port/pi-trace.py`)
2. The TX ring stalling at 36 slots or fewer with one descriptor per frame (§4.4 items 13, 15; §4.6 item 2; §4.7 item 1; §4.8 items 1, 2). At the stall the GEM had run past descriptors that are USED in memory, on stale copies, and stopped beyond the unsent ones (2026-10-31). Recovery by putting TBQP back hung the guest. Why splitting a frame over 2 or more descriptors avoids it is not known. The standard 128 slots (TXTERM) do not stall
3. VM exits under virtualization (§4.6 item 3, §4.7 item 2). With MSI-X the MMIO handled by QEMU is 0. Whether to make MSI-X the default (it needs a modern device) is open. TSO needs lwIP changes and was left out. The RP1 GEM has TSO, but bare-metal source is already close to the 1 GbE limit (§4.8 item 3)
4. Whether to report the busy loop on a full TX ring to lib-lwip (`../rpi-baremetal-port/patches-lwip/0002-uknetdev-tx-yield.patch`)
