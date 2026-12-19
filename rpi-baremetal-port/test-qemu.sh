#!/usr/bin/env bash
# test-qemu.sh — the P1 QEMU test suite. Before loading onto real hardware, check the boot paths in 13 ways
#
#   for c in qemu-virt qemu-virt-gicv3 qemu-virt-reboot qemu-virt-smp qemu-virt-par4 qemu-virt-vcon rpi-noreboot; do bash build.sh $c; done; bash test-qemu.sh
#
# 1 virt-el1      QEMU virt, entering at EL1 (same as a virtual machine; must pass through the drop code untouched)
# 2 virt-el2      QEMU virt, entering at EL2 with virtualization=on (EL2→EL1 drop)
# 3 raspi4b       the Pi image with the Pi 4 device tree (bcm2711-rpi-4-b.dtb from real hardware)
# 4 raspi4b-pi5dt the device tree of a real Pi 5 with devices moved to the raspi4b positions
#                 (memory 2/2 cells, TF-A no-map reservation, serial10 alias, psci smc)
# 5 raspi4b-off0  rewrite text_offset in the header to 0, emulating the case where the image is placed
#                 as is on a 4 KiB boundary (a loader that ignores text_offset)
# 6 virt-el2-gicv3 QEMU virt, entering at EL2, with GICv3 (the ICC_SRE_EL2 path of the drop code)
# 7 virt-el2-reboot return path of the real-hardware image. After P1: OK, QEMU exits by itself on PSCI SYSTEM_RESET
# 9 virt-el2-smp  QEMU virt (-smp 4), entering at EL2, waking cores 2-4 with PSCI CPU_ON and
#                 running a function on each (SMP: OK). The Pi 5 Aff1 difference is not reproduced on QEMU
# 10 virt-el2-par4 perform a fixed amount of work on 4 cores, 1 unit each concurrently, and all results must
#                 match the expected values (PARWORK: OK). 1 unit is 20 million iterations (shortened for QEMU)
# 8 raspi4b-dirtyram boot after filling the addresses of the BSS with 0xa5 (RAM on real hardware is not zero).
#                 If the BSS is not zeroed, the ukplat_bootinfo_get() cache points to garbage and it halts silently
# 11 virt-vcon-legacy image without PL011 (output only to virtio console, same as VZ). Places a legacy
#                 (transitional) virtio-serial-pci in slot 1. Checks that the I/O BAR (64 bytes) is
#                 allocated aligned to its size boundary (patch 18)
# 12 virt-vcon-modern the same image with a modern (virtio 1.0) virtio-serial-pci (disable-legacy=on).
#                 checks memory BAR allocation and modern virtio-pci (patches 18, 19)
# 13 virt-vcon-emptycmdl 12 with a command line of only whitespace. Without --cmdline, VZ passed empty
#                 bootargs, argc became 0 and it crashed; checks this (patch 17)
# On Pi 4 stdout-path is the mini UART, so point to the PL011 with pl011.base=. The first word is treated as argv[0]
# and not read as a library argument, so the name (rpihello) is put in front (on real hardware the firmware's words come first)
# Results go to evidence/qemu-<name>.log. Each passes with "P1: OK" (the three 1-second waits finished)
set -u
cd "$(dirname "$0")"
V=build-artifacts/rpihello_qemu-virt.img
V3=build-artifacts/rpihello_qemu-virt-gicv3.img
R=build-artifacts/rpihello_rpi-noreboot.img
T=$(mktemp -d)
mkdir -p evidence
dtc -q -I dts -O dtb -o "$T/rpi5.dtb" dtb/rpi5-on-raspi4b.dts
# 8: raspi4b places it at 0xff000 according to text_offset, so the BSS starts at 0x13e000 (layout of the rpi image)
python3 -c "open('$T/dirty.bin','wb').write(b'\\xa5'*0x60000)"
# 5: set text_offset (8 bytes at offset 8) to 0
cp "$R" "$T/off0.img"; printf '\0\0\0\0\0\0\0\0' | dd of="$T/off0.img" bs=1 seek=8 conv=notrunc 2>/dev/null

run() {  # name qemu-args...
    local n="$1"; shift
    case " $* " in *bcm2711-rpi-4-b.dtb*) [ -f dtb/bcm2711-rpi-4-b.dtb ] || {
        printf '%-14s SKIP  (no dtb/bcm2711-rpi-4-b.dtb, see dtb/README.md)\n' "$n"; return; } ;; esac
    bash run-qemu.sh 30 "evidence/qemu-$n.log" "$@" >/dev/null 2>&1
    local el; el=$(tr -d '\r' < "evidence/qemu-$n.log" | grep -ao 'Entered at EL[0-9][^ ]*\( dropped to EL1\)\?' | head -1)
    if tr -d '\r' < "evidence/qemu-$n.log" | grep -aq 'P1: OK'; then
        printf '%-14s PASS  %s\n' "$n" "$el"
    else
        printf '%-14s FAIL  %s (evidence/qemu-%s.log)\n' "$n" "$el" "$n"
    fi
}
run virt-el1      -M virt,gic-version=2 -cpu cortex-a72 -m 512M -kernel "$V" -append "rpihello -- virt-el1"
run virt-el2      -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -m 512M -kernel "$V" -append "rpihello -- virt-el2"
run raspi4b       -M raspi4b -kernel "$R" -dtb dtb/bcm2711-rpi-4-b.dtb -append "rpihello pl011.base=0xfe201000 -- raspi4b"
run raspi4b-pi5dt -M raspi4b -kernel "$R" -dtb "$T/rpi5.dtb"
run raspi4b-off0  -M raspi4b -kernel "$T/off0.img" -dtb dtb/bcm2711-rpi-4-b.dtb -append "rpihello pl011.base=0xfe201000 -- off0"
run virt-el2-smp  -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -smp 4 -m 512M -kernel build-artifacts/rpihello_qemu-virt-smp.img -append "rpihello -- smp"
run virt-el2-par4 -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -smp 4 -m 512M -kernel build-artifacts/rpihello_qemu-virt-par4.img -append "rpihello -- par4"
run virt-el2-gicv3 -M virt,virtualization=on,gic-version=3 -cpu cortex-a72 -m 512M -kernel "$V3" -append "rpihello -- virt-el2-gicv3"
run raspi4b-dirtyram -M raspi4b -kernel "$R" -dtb dtb/bcm2711-rpi-4-b.dtb -append "rpihello pl011.base=0xfe201000 -- dirty" \
    -device loader,file="$T/dirty.bin",addr=0x13e000
# 11-13: output goes to the virtio console (a chardev file). There is no PL011, so -serial null
runvc() {  # name extra-virtio-serial-pci-options extra-qemu-args...
    local n="$1" opt="$2"; shift 2
    local L="evidence/qemu-$n.log"
    rm -f "$L"
    qemu-system-aarch64 -accel tcg -display none -monitor none -no-reboot -serial null -net none \
        -M virt,virtualization=on,gic-version=3 -cpu cortex-a72 -m 512M \
        -chardev "file,id=vc0,path=$L" -device "virtio-serial-pci,id=vs0$opt" -device virtconsole,chardev=vc0 \
        -kernel build-artifacts/rpihello_qemu-virt-vcon.img "$@" >/dev/null 2>&1 &
    local P=$!
    for _ in $(seq 30); do
        sleep 1
        kill -0 $P 2>/dev/null || break
        grep -aq "P1: OK" "$L" 2>/dev/null && { sleep 1; break; }
    done
    kill $P 2>/dev/null; wait $P 2>/dev/null
    if tr -d '\r' < "$L" | grep -aq 'P1: OK'; then
        printf '%-14s PASS  %s\n' "$n" "$(tr -d '\r' < "$L" | grep -ao 'argv\[0\] *: [^ ]*' | head -1)"
    else
        printf '%-14s FAIL  (%s)\n' "$n" "$L"
    fi
}
runvc virt-vcon-legacy ",addr=1" -append "rpihello -- vcon-legacy"
runvc virt-vcon-modern ",disable-legacy=on" -append "rpihello -- vcon-modern"
runvc virt-vcon-emptycmdl ",disable-legacy=on" -append " "
# 7: with -no-reboot, QEMU exits when the guest reboots. Passes if it exits within 30 s
L=evidence/qemu-virt-el2-reboot.log
qemu-system-aarch64 -accel tcg -display none -monitor none -no-reboot -serial "file:$L" \
    -M virt,virtualization=on,gic-version=2 -cpu cortex-a72 -m 512M \
    -kernel build-artifacts/rpihello_qemu-virt-reboot.img -append "rpihello -- reboot" &
P=$!; S0=$(date +%s)
for _ in $(seq 30); do sleep 1; kill -0 $P 2>/dev/null || break; done
if kill -0 $P 2>/dev/null; then
    kill $P; printf '%-14s FAIL  still running after 30 s (%s)\n' virt-el2-reboot "$L"
elif tr -d '\r' < "$L" | grep -aq 'P1: OK'; then
    printf '%-14s PASS  reset by PSCI after %ss\n' virt-el2-reboot $(( $(date +%s) - S0 ))
else
    printf '%-14s FAIL  exited without P1: OK (%s)\n' virt-el2-reboot "$L"
fi
wait $P 2>/dev/null
rm -rf "$T"
