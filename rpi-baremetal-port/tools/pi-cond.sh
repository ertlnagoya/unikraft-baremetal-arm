# pi-cond.sh — sourced by run-native.sh and run-kvm.sh of the ports (needs $PI): measurement conditions of ARM_NATIVE_BENCHMARK §5.5
#
#   ONECORE=1    handle the Pi's Ethernet interrupt (eth0) on core 1, the core the server (native) or the whole QEMU (KVM) runs on, so the
#                packet work fits in one core in all three environments (bare metal does everything on one core anyway). cond_restore
#                puts the previous affinity back (a reboot also resets it)
#   SETTLE=<s>   before measuring, wait until the Pi has been up for <s> seconds (in apps-3way.sh a bare-metal run reboots the Pi just
#                before the next app's native run)
# cond_setup prints what it did, so call it inside the logged block; call cond_restore from cleanup.
cond_setup() {
    if [ -n "${SETTLE:-}" ]; then
        ssh "$PI" "u=\$(cut -d. -f1 /proc/uptime); [ \$u -lt $SETTLE ] && sleep \$(( $SETTLE - u )); echo \"cond: up \$(cut -d. -f1 /proc/uptime) s (SETTLE=$SETTLE)\""
    fi
    if [ -n "${ONECORE:-}" ]; then
        ssh "$PI" 'i=$(awk -F: "/ eth0\$/{print \$1+0}" /proc/interrupts)
[ -n "$i" ] || { echo "cond: no eth0 interrupt found"; exit 1; }
[ -f /tmp/pi-cond.irq ] || echo "$i $(cat /proc/irq/$i/smp_affinity_list)" > /tmp/pi-cond.irq
echo 1 | sudo tee /proc/irq/$i/smp_affinity_list > /dev/null
echo "cond: eth0 interrupt $i on core $(cat /proc/irq/$i/effective_affinity_list) (was $(cut -d" " -f2 /tmp/pi-cond.irq)), rps_cpus $(cat /sys/class/net/eth0/queues/rx-0/rps_cpus)"' || return 1
    fi
}
cond_restore() {
    [ -n "${ONECORE:-}" ] || return 0
    ssh "$PI" '[ -f /tmp/pi-cond.irq ] && read i a < /tmp/pi-cond.irq && echo "$a" | sudo tee /proc/irq/$i/smp_affinity_list > /dev/null && rm -f /tmp/pi-cond.irq; true'
}
