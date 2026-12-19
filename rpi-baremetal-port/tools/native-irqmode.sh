# native-irqmode.sh — native lighttpd, 8 connections (ARM_NATIVE_BENCHMARK §1.7, 2026-11-06): which runtime setting switches between the low (after boot) and high (after bulk transmit) states?
set -u
D=${D:-/tmp/native-irqmode}; mkdir -p "$D"
PI=pi5; IP=192.0.2.10; CL=pi5b
cd "$(dirname "$0")/../../rpi-lighttpd-port"
irq(){ ssh $PI "awk '/ eth0\$/{print \$3}' /proc/interrupts"; }
tmr(){ ssh $PI "awk '/arch_timer/{print \$3}' /proc/interrupts"; }
wrk8(){ ssh $CL 'export PATH=$HOME/wrk-bin:$PATH LD_LIBRARY_PATH=$HOME/wrk-bin; wrk -t2 -c8 -d8s --timeout 5s http://'$IP'/index.html' 2>&1 | awk '/Requests\/sec/{print $2}'; }
st(){ ssh $PI 'echo "defer=$(cat /sys/class/net/eth0/napi_defer_hard_irqs) gro_to=$(cat /sys/class/net/eth0/gro_flush_timeout) bql=$(cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit)"'; }
step(){ i0=$(irq); t0=$(tmr); r=$(wrk8); i1=$(irq); t1=$(tmr); echo "$(date +%T) $1 c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5) timer_per_req=$(echo "($t1-$t0)/($r*8)" | bc -l | cut -c1-5) $(st)" | tee -a "$D/log.txt"; }
w(){ ssh $PI "echo $2 | sudo tee /sys/class/net/eth0/$1 >/dev/null"; }
start(){
scp -q native/lighttpd $PI:/tmp/lighttpd
ssh $PI "rm -rf /tmp/lighttpd-native && mkdir -p /tmp/lighttpd-native" && scp -q -r ../app-ports/lighttpd-port/initrd/etc ../app-ports/lighttpd-port/initrd/www $PI:/tmp/lighttpd-native/ && ssh $PI "sed -i 's|\"/www\"|\"/tmp/lighttpd-native/www\"|' /tmp/lighttpd-native/etc/lighttpd.conf"
ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1; i=$(awk -F: "/ eth0\$/{print \$1+0}" /proc/interrupts); echo 1 | sudo tee /proc/irq/$i/smp_affinity_list >/dev/null
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
cd /tmp && sudo setsid -f taskset -c 1 /tmp/lighttpd -D -f /tmp/lighttpd-native/etc/lighttpd.conf < /dev/null > /tmp/lighttpd.log 2>&1; sleep 0.5; pgrep -nx lighttpd'
}
echo "# $(date '+%F %T') state probe 2" | tee -a "$D/log.txt"
ssh $PI 'sudo systemctl reboot'; sleep 60
until ssh -o ConnectTimeout=5 $PI true 2>/dev/null; do sleep 5; done
ssh $PI 'u=$(cut -d. -f1 /proc/uptime); [ $u -lt 180 ] && sleep $((180-u)); echo up $(cut -d. -f1 /proc/uptime)' | tee -a "$D/log.txt"
start >/dev/null
step cold
w napi_defer_hard_irqs 1; step "cold, defer rewritten 1"
w gro_flush_timeout 20000; step "cold, gro_flush_timeout rewritten 20000"
w gro_flush_timeout 50000; step "cold, gro_flush_timeout 50000"
w gro_flush_timeout 20000; step "cold, gro_flush_timeout back to 20000"
w napi_defer_hard_irqs 0; step "cold, defer 0"
w napi_defer_hard_irqs 1; step "cold, defer back to 1"
ssh $PI 'head -c 67108864 /dev/zero' | wc -c | tee -a "$D/log.txt"
step warm
w napi_defer_hard_irqs 0; step "warm, defer 0"
w napi_defer_hard_irqs 1; step "warm, defer back to 1"
w gro_flush_timeout 0; step "warm, gro_flush_timeout 0"
w gro_flush_timeout 20000; step "warm, gro_flush_timeout back to 20000"
ssh $PI 'sudo pkill -x lighttpd; sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49; echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null; echo "end: $(cat /sys/class/net/eth0/napi_defer_hard_irqs) $(cat /sys/class/net/eth0/gro_flush_timeout)"' | tee -a "$D/log.txt"
echo "# done $(date +%T)" | tee -a "$D/log.txt"
