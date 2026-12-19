#!/usr/bin/env bash
# native-tsr-state.sh — does the GEM read a used TX descriptor in native's high state too? (ARM_NATIVE_BENCHMARK §1.7, 2026-11-07)
#
#   bash tools/native-tsr-state.sh       reboots pi5 (Linux); log in $D (default /tmp/native-tsr-state)
#   CYCLES=3 bash tools/native-tsr-state.sh   also 3 more rounds of eth0 down/up and the masked send
#
# UG585 (Zynq-7000 TRM, the same Cadence GEM), "TX Buffers": transmit halts (tx_go, TSR bit 3, clears) when a descriptor with its
# used bit set is read, and starts again when TSTART is written. TSR bit 0 (used bit read) stays set until 1 is written to it.
# In the low state right after boot, and again in the high state (after the 64 MiB sent with TXUBR masked, as apps-3way.sh does),
# this script: reads TSR (0x14) and TBQP (0x1c) idle 5 times; clears TSR (writes 0xf7: its write-1-to-clear status bits, not tx_go); has the
# client make 10 curl requests; reads TSR and TBQP again; then runs wrk for 8 s to classify the state (eth0 interrupts per
# request). ISR is not read (reading clears it under the driver). GEM at 0x1f00100000 (RP1 BAR). Server: native lighttpd on core 1.
set -u
D=${D:-/tmp/native-tsr-state}; mkdir -p "$D"
PI=pi5; IP=192.0.2.10; CL=pi5b
cd "$(dirname "$0")/../../rpi-lighttpd-port"
irq(){ ssh $PI "awk '/ eth0\$/{print \$3}' /proc/interrupts"; }
wrk8(){ ssh $CL 'export PATH=$HOME/wrk-bin:$PATH LD_LIBRARY_PATH=$HOME/wrk-bin; taskset -c 1-3 wrk -t2 -c8 -d8s --timeout 5s http://'$IP'/index.html' 2>&1 | awk '/Requests\/sec/{print $2}'; }
gem(){ ssh $PI "sudo busybox devmem $1 32 ${2:-}"; }
regs(){ ssh $PI 'for i in 1 2 3 4 5; do echo "tsr=$(sudo busybox devmem 0x1f00100014 32) tbqp=$(sudo busybox devmem 0x1f0010001c 32)"; sleep 0.2; done' | sort | uniq -c | tr -s ' ' | tr '\n' ';'; }
start(){
scp -q native/lighttpd $PI:/tmp/lighttpd
ssh $PI "rm -rf /tmp/lighttpd-native && mkdir -p /tmp/lighttpd-native" && scp -q -r ../app-ports/lighttpd-port/initrd/etc ../app-ports/lighttpd-port/initrd/www $PI:/tmp/lighttpd-native/ && ssh $PI "sed -i 's|\"/www\"|\"/tmp/lighttpd-native/www\"|' /tmp/lighttpd-native/etc/lighttpd.conf"
ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1; i=$(awk -F: "/ eth0\$/{print \$1+0}" /proc/interrupts); echo 1 | sudo tee /proc/irq/$i/smp_affinity_list >/dev/null
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
cd /tmp && sudo setsid -f taskset -c 1 /tmp/lighttpd -D -f /tmp/lighttpd-native/etc/lighttpd.conf < /dev/null > /tmp/lighttpd.log 2>&1; sleep 0.5; pgrep -nx lighttpd'
}
probe(){	# <label>
    echo "$(date +%T) $1 idle: $(regs)" | tee -a "$D/log.txt"
    gem 0x1f00100014 0xf7	# the status bits, not bit 3 (tx_go, read only)
    echo "$(date +%T) $1 after clearing TSR: $(regs)" | tee -a "$D/log.txt"
    ssh $CL "for i in \$(seq 10); do curl -s -o /dev/null http://$IP/index.html; done"
    echo "$(date +%T) $1 after 10 requests: $(regs)" | tee -a "$D/log.txt"
    i0=$(irq); r=$(wrk8); i1=$(irq)
    echo "$(date +%T) $1 wrk c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5); after: $(regs)" | tee -a "$D/log.txt"
}
echo "# $(date '+%F %T') native-tsr-state" | tee -a "$D/log.txt"
ssh $PI 'sudo systemctl reboot'; sleep 60
until ssh -o ConnectTimeout=5 $PI true 2>/dev/null; do sleep 5; done
ssh $PI 'u=$(cut -d. -f1 /proc/uptime); [ $u -lt 180 ] && sleep $((180-u)); echo up $(cut -d. -f1 /proc/uptime) $(uname -r)' | tee -a "$D/log.txt"
start > /dev/null
probe boot
# low again for a second look if the wrk above moved it to the high state: eth0 down/up
ssh $PI 'sudo nohup sh -c "ip link set eth0 down; sleep 1; ip link set eth0 up" > /dev/null 2>&1 &'; sleep 15
until ssh -o ConnectTimeout=5 $PI true 2>/dev/null; do sleep 2; done
ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1'; echo "$(date +%T) eth0 down/up" | tee -a "$D/log.txt"
probe linkcycle
gem 0x1f0010002c 0x8; n=$(ssh $PI 'head -c 67108864 /dev/zero' | wc -c | tr -d ' '); gem 0x1f00100028 0x8
echo "$(date +%T) sent $n bytes with TXUBR masked, IMR $(gem 0x1f00100030)" | tee -a "$D/log.txt"
probe high
probe high2
# CYCLES more rounds of eth0 down/up (low) and the masked send (high), to see whether TBQP's descriptor index parity follows the
# state (2026-11-07: index = (TBQP - ring base) / 24; the ring base is page aligned and any page that leaves a multiple of 24
# lies 512 descriptors away, so the parity does not depend on which one it is)
for c in $(seq ${CYCLES:-0}); do
    ssh $PI 'sudo nohup sh -c "ip link set eth0 down; sleep 1; ip link set eth0 up" > /dev/null 2>&1 &'; sleep 15
    until ssh -o ConnectTimeout=5 $PI true 2>/dev/null; do sleep 2; done
    ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1'; echo "$(date +%T) eth0 down/up" | tee -a "$D/log.txt"
    probe low-c$c
    gem 0x1f0010002c 0x8; n=$(ssh $PI 'head -c 67108864 /dev/zero' | wc -c | tr -d ' '); gem 0x1f00100028 0x8
    echo "$(date +%T) sent $n bytes with TXUBR masked, IMR $(gem 0x1f00100030)" | tee -a "$D/log.txt"
    probe high-c$c
done
ssh $PI 'sudo pkill -x lighttpd; sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49; echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null'
echo "# done $(date +%T)" | tee -a "$D/log.txt"
