#!/usr/bin/env bash
# vfs-9p.sh — does a path looked up through vfscore see a 9pfs share changed on the host? (rpi-nginx-port README §13, 2026-11-07)
#
#   for d in qemu-virt-9p qemu-virt-dcache-9p qemu-virt-dcache-9pc; do bash build.sh $d; done && bash vfs-9p.sh
#
# qemu-virt-9p: no cache; qemu-virt-dcache-9p: cache of 64, but 9pfs does not ask for it (the default); qemu-virt-dcache-9pc: also
# LIB9PFS_DENTRY_CACHE=y
#
# On the Pi's KVM, shares /tmp/vfs9p as tag fs0 (virtio-9p-device, virtio-mmio: virtio-pci has no interrupts here without MSI-X). vfsbench mounts it at /9p (check_9p): the host makes gone
# (7 bytes) and repl (3 bytes) before boot, removes gone and makes repl anew with 30 bytes 4 s after the guest prints
# "VFS: 9p ready", and the guest reports after how long each change shows. Log: evidence/vfs9p-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
O="evidence/vfs9p-$(date +%Y%m%d-%H%M).txt"
{
echo "# vfs-9p on $PI ($(ssh "$PI" uname -r)), $(date '+%F %H:%M'): $(shasum -a 256 build-artifacts/vfs_qemu-virt-9p.img build-artifacts/vfs_qemu-virt-dcache-9p.img build-artifacts/vfs_qemu-virt-dcache-9pc.img | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
for img in vfs_qemu-virt-9p vfs_qemu-virt-dcache-9p vfs_qemu-virt-dcache-9pc; do
    scp -q build-artifacts/$img.img "$PI":/tmp/
    echo "### $img"
    ssh "$PI" "rm -rf /tmp/vfs9p && mkdir /tmp/vfs9p && printf 1234567 > /tmp/vfs9p/gone && printf abc > /tmp/vfs9p/repl
        taskset -c 1 timeout 120 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 256M -display none -monitor none \
          -no-reboot -nic none -serial stdio -kernel /tmp/$img.img \
          -fsdev local,id=f0,path=/tmp/vfs9p,security_model=none -device virtio-9p-device,fsdev=f0,mount_tag=fs0 \
          | while IFS= read -r l; do	# not tr -d: it holds the lines back until QEMU exits
              l=\${l%\$'\r'}; printf '%s\n' \"\$l\"
              case \"\$l\" in *'VFS: 9p ready'*) (sleep 4; rm /tmp/vfs9p/repl; rm /tmp/vfs9p/gone; printf 012345678901234567890123456789 > /tmp/vfs9p/repl; echo '# host: changed the share') & ;; esac
          done" | grep -aE "9p|check|failed|CRIT|done|host:"
done
} | tee "$O"
