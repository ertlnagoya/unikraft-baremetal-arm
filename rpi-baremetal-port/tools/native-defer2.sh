# native-defer2.sh — native lighttpd, 8 connections, as booted (ARM_NATIVE_BENCHMARK §1.7, 2026-11-06): the client unpinned and
# pinned to cores 1-3, then napi_defer_hard_irqs 2 (one empty TX repoll no longer re-enables the interrupt; native-napitrace).
# Uses start/irq/st from native-napitrace.sh's procedure.
set -u
D=${D:-/tmp/native-defer2}; mkdir -p "$D"
PI=pi5; IP=192.0.2.10; CL=pi5b
cd "$(dirname "$0")/../../rpi-lighttpd-port"
irq(){ ssh $PI "awk '/ eth0\$/{print \$3}' /proc/interrupts"; }
wrk8(){ ssh $CL 'export PATH=$HOME/wrk-bin:$PATH LD_LIBRARY_PATH=$HOME/wrk-bin; '"$1"' wrk -t2 -c8 -d8s --timeout 5s http://'$IP'/index.html' 2>&1 | awk '/Requests\/sec/{print $2}'; }
st(){ ssh $PI 'echo "defer=$(cat /sys/class/net/eth0/napi_defer_hard_irqs) bql_limit=$(cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit)"'; }
step(){ i0=$(irq); r=$(wrk8 "$2"); i1=$(irq); echo "$(date +%T) $1 c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5) $(st)" | tee -a "$D/log.txt"; }
w(){ ssh $PI "echo $2 | sudo tee /sys/class/net/eth0/$1 >/dev/null"; }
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
    ssh $PI 'u=$(cut -d. -f1 /proc/uptime); [ $u -lt 180 ] && sleep $((180-u)); echo up $(cut -d. -f1 /proc/uptime)' | tee -a "$D/log.txt"
}
echo "# $(date '+%F %T') native-defer2" | tee -a "$D/log.txt"
reboot_pi; start > /dev/null
step "cold, client unpinned" ""
step "cold, client on 1-3" "taskset -c 1-3"
step "cold, client unpinned" ""
step "cold, client on 0" "taskset -c 0"
w napi_defer_hard_irqs 2; step "cold, defer 2, client unpinned" ""
step "cold, defer 2, client on 1-3" "taskset -c 1-3"
w napi_defer_hard_irqs 1; step "after defer 2, defer back 1, client unpinned" ""
reboot_pi; start > /dev/null
w napi_defer_hard_irqs 2; step "cold (2nd boot), defer 2 before any run, client unpinned" ""
w napi_defer_hard_irqs 1; step "defer back 1, client unpinned" ""
ssh $PI 'sudo pkill -x lighttpd; sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49; echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null'
echo "# done $(date +%T)" | tee -a "$D/log.txt"
