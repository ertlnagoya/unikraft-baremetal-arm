# native-napitrace.sh — native lighttpd, 8 connections (ARM_NATIVE_BENCHMARK §1.7): trace eth0's interrupts and NAPI polls on the
# Pi's core 1 for 0.2 s in the middle of a wrk run, in three states: as booted (cold), as booted with the BQL floor of eth0 tx-0
# raised (cold-bqlmin, which gave the high rate on 2026-11-06), and after 64 MiB sent from the Pi (warm). Follows native-irqmode.sh.
#   bash tools/native-napitrace.sh        reboots pi5 (Linux), leaves the traces in $D (default /tmp/native-napitrace)
# Events (core 1 only): irq_handler_entry/exit, napi_poll (napi pointer: RX and TX NAPI are separate in macb), hrtimer_expire_entry
# (napi_watchdog is the gro_flush_timeout timer), net_dev_xmit, netif_receive_skb, swiotlb_bounced, and kprobes on
# napi_complete_done (work) and its return (true: the driver re-enables its interrupt).
set -u
D=${D:-/tmp/native-napitrace}; mkdir -p "$D"
PI=pi5; IP=192.0.2.10; CL=pi5b
cd "$(dirname "$0")/../../rpi-lighttpd-port"
irq(){ ssh $PI "awk '/ eth0\$/{print \$3}' /proc/interrupts"; }
wrk8(){ ssh $CL 'export PATH=$HOME/wrk-bin:$PATH LD_LIBRARY_PATH=$HOME/wrk-bin; taskset -c 1-3 wrk -t2 -c8 -d8s --timeout 5s http://'$IP'/index.html' 2>&1 | awk '/Requests\/sec/{print $2}'; }
st(){ ssh $PI 'echo "bql_limit=$(cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit) limit_min=$(cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit_min) inflight=$(cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/inflight)"'; }
setup_trace(){ ssh $PI 'sudo sh -c "
T=/sys/kernel/tracing
echo 0 > \$T/tracing_on; echo > \$T/trace; echo > \$T/kprobe_events
echo 2 > \$T/tracing_cpumask; echo 32768 > \$T/buffer_size_kb; echo mono > \$T/trace_clock
echo \"p:ncd napi_complete_done napi=%x0 work=%x1\" >> \$T/kprobe_events
echo \"r:ncdr napi_complete_done ret=%x0\" >> \$T/kprobe_events
for e in irq/irq_handler_entry irq/irq_handler_exit napi/napi_poll timer/hrtimer_expire_entry net/net_dev_xmit net/netif_receive_skb swiotlb/swiotlb_bounced kprobes/ncd kprobes/ncdr; do
  [ -e \$T/events/\$e/enable ] && echo 1 > \$T/events/\$e/enable || echo missing \$e >&2; done
"'; }
grab(){	# <label>: wrk for 8 s, trace 0.2 s from 3 s in
    ssh $PI "sudo sh -c 'T=/sys/kernel/tracing; echo > \$T/trace; sleep 3; echo 1 > \$T/tracing_on; sleep 0.2; echo 0 > \$T/tracing_on; cat \$T/trace > /tmp/napitrace-$1.txt'" &
    i0=$(irq); r=$(wrk8); i1=$(irq); wait
    echo "$(date +%T) $1 c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5) $(st)" | tee -a "$D/log.txt"
    scp -q $PI:/tmp/napitrace-$1.txt "$D/"
}
start(){
scp -q native/lighttpd $PI:/tmp/lighttpd
ssh $PI "rm -rf /tmp/lighttpd-native && mkdir -p /tmp/lighttpd-native" && scp -q -r ../app-ports/lighttpd-port/initrd/etc ../app-ports/lighttpd-port/initrd/www $PI:/tmp/lighttpd-native/ && ssh $PI "sed -i 's|\"/www\"|\"/tmp/lighttpd-native/www\"|' /tmp/lighttpd-native/etc/lighttpd.conf"
ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1; i=$(awk -F: "/ eth0\$/{print \$1+0}" /proc/interrupts); echo 1 | sudo tee /proc/irq/$i/smp_affinity_list >/dev/null
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
cd /tmp && sudo setsid -f taskset -c 1 /tmp/lighttpd -D -f /tmp/lighttpd-native/etc/lighttpd.conf < /dev/null > /tmp/lighttpd.log 2>&1; sleep 0.5; pgrep -nx lighttpd'
}
reboot_pi(){
    ssh $PI 'sudo systemctl reboot'; sleep 60
    until ssh -o ConnectTimeout=5 $PI true 2>/dev/null; do sleep 5; done
    ssh $PI 'u=$(cut -d. -f1 /proc/uptime); [ $u -lt 180 ] && sleep $((180-u)); echo up $(cut -d. -f1 /proc/uptime) $(uname -r)' | tee -a "$D/log.txt"
}
bqlmin(){ ssh $PI "echo $1 | sudo tee /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit_min >/dev/null"; }
echo "# $(date '+%F %T') native-napitrace, client wrk on cores 1-3" | tee -a "$D/log.txt"
reboot_pi; start > /dev/null; setup_trace
grab cold
bqlmin 131480; grab cold-bqlmin
bqlmin 0; grab cold-bqlmin-back
reboot_pi; start > /dev/null; setup_trace
grab cold2
ssh $PI 'head -c 67108864 /dev/zero' | wc -c | sed 's/^/sent /' | tee -a "$D/log.txt"
grab warm
ssh $PI 'sudo sh -c "T=/sys/kernel/tracing; echo 0 > \$T/tracing_on; for e in \$T/events/*/enable; do echo 0 > \$e; done; echo > \$T/kprobe_events; echo f > \$T/tracing_cpumask; echo 1408 > \$T/buffer_size_kb"; sudo pkill -x lighttpd; sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49; echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null'
echo "# done $(date +%T)" | tee -a "$D/log.txt"
