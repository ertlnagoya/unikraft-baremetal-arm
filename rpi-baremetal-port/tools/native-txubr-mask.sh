#!/usr/bin/env bash
# native-txubr-mask.sh — follows native-napitrace2.sh (same setup and kprobes): in the low state right after boot, mask TXUBR
# (GEM interrupt bit 3, TX used bit read) by writing the GEM IDR under the running macb driver, trace and measure, then enable it
# again through IER, twice (STEPS changes the sequence; maskmid masks TXUBR in the middle of a traced run; tcompmid instead enables
# TCOMP through IER in the middle of a traced run, tstartmid writes TSTART (NCR bit 9, read-modify-write) 20 times 5 ms
# apart there; bqlmax3k caps BQL's limit_max at 3088 (bqlmaxoff
# sets it back to the default); catch traces a whole run and keeps
# the switch to the high state if one happens; linkcycle takes eth0 down and up
# (macb_close / macb_open); isrpoll reads ISR, IMR and TSR (0x24, 0x30, 0x14) during a run; reading ISR clears it;
# tsrpoll reads only IMR and TSR; NOTRACE=1 leaves kprobes and trace events off until a probes step; tsrclr clears TSR's used-bit-read bit 0 by writing 1 and then measures). Aim: is the second TX-side interrupt of each cycle TXUBR (it disappears, MISSED and the empty TX
# repoll go away) or a late TCOMP (nothing changes), and does the low state need it. macb enables TXUBR in macb_open and never
# writes it again, so the mask stays until IER is written. Also traced (2026-11-07): the ISR value each pass of macb_interrupt's
# loop acts on (w19 at macb_interrupt+0xb8, the TCOMP|TXUBR test, in 6.18.50+rpt-rpi-2712 only; disassembled from
# /boot/firmware/kernel_2712.img) with queue->tx_pending (+121 of the queue), macb_start_xmit entry (TSTART follows), and in
# macb_tx_restart the compare of the head index with TBQP's (+0x94, w1 head, w2 TBQP) and the TSTART write (+0xc0). GEM at 0x1f00100000 (RP1 BAR, /proc/iomem): IER 0x28, IDR 0x2c, IMR 0x30.
#   bash tools/native-txubr-mask.sh       reboots pi5 (Linux), leaves the traces in $D (default /tmp/native-txubr-mask)
set -u
D=${D:-/tmp/native-txubr-mask}; mkdir -p "$D"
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
echo \"p:nsp napi_schedule_prep napi=%x0\" >> \$T/kprobe_events
echo \"r:nspr napi_schedule_prep ret=%x0\" >> \$T/kprobe_events
echo \"p:txp macb_tx_poll napi=%x0\" >> \$T/kprobe_events
echo \"p:rxp macb_rx_poll napi=%x0\" >> \$T/kprobe_events
echo \"p:txr macb_tx_restart\" >> \$T/kprobe_events
echo \"p:isr macb_interrupt+0xb8 st=%x19:x32 txpend=+121(%x27):u8\" >> \$T/kprobe_events
echo \"p:sx macb_start_xmit\" >> \$T/kprobe_events
echo \"p:txrc macb_tx_restart+0x94 head=%x1:u32 tbqp=%x2:u32\" >> \$T/kprobe_events
echo \"p:txrs macb_tx_restart+0xc0\" >> \$T/kprobe_events
for e in irq/irq_handler_entry irq/irq_handler_exit napi/napi_poll timer/hrtimer_expire_entry net/net_dev_xmit net/netif_receive_skb swiotlb/swiotlb_bounced kprobes/ncd kprobes/ncdr kprobes/nsp kprobes/nspr kprobes/txp kprobes/rxp kprobes/txr kprobes/isr kprobes/sx kprobes/txrc kprobes/txrs; do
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
gem(){ ssh $PI "sudo busybox devmem $1 32 ${2:-}"; }
imr(){ echo "IMR=$(gem 0x1f00100030)"; }
txubr_off(){ gem 0x1f0010002c 0x8; echo "$(date +%T) TXUBR masked, $(imr)" | tee -a "$D/log.txt"; }
txubr_on(){ gem 0x1f00100028 0x8; echo "$(date +%T) TXUBR enabled, $(imr)" | tee -a "$D/log.txt"; }
isrpoll(){	# <label>: wrk for 8 s; from 3 s in, read ISR (clears it), IMR and TSR 20 times 0.1 s apart
    ssh $PI "sleep 3; for i in \$(seq 20); do echo isr=\$( [ -z "${NOISR:-}" ] && sudo busybox devmem 0x1f00100024 32) imr=\$(sudo busybox devmem 0x1f00100030 32) tsr=\$(sudo busybox devmem 0x1f00100014 32); sleep 0.1; done" > "$D/$1.txt" &
    i0=$(irq); r=$(wrk8); i1=$(irq); wait
    echo "$(date +%T) $1 c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5) $(st) $(sort "$D/$1.txt" | uniq -c | tr -s ' ' | tr '\n' ';')" | tee -a "$D/log.txt"
}
catchsw(){	# <label>: wrk for 8 s with tracing on all the time (128 MB ring, overwriting); a watcher on core 3 reads eth0's
    # interrupt count every 20 ms and stops tracing 40 ms after the count per 20 ms first falls below 100 (the low state
    # takes about 1,000), so the ring ends with the switch to the high state; it watches the first 7-8 s of the run only (not
    # its end); nothing caught if the run stays in one state
    ssh $PI "sudo taskset -c 3 sh -c 'T=/sys/kernel/tracing; echo 131072 > \$T/buffer_size_kb; echo > \$T/trace; echo 1 > \$T/tracing_on
      p=\$(awk \"/ eth0\\\$/{print \\\$3}\" /proc/interrupts); n=0; hit=0; end=\$((\$(date +%s)+8))
      while [ \$(date +%s) -lt \$end ]; do sleep 0.02; c=\$(awk \"/ eth0\\\$/{print \\\$3}\" /proc/interrupts); d=\$((c-p)); p=\$c; n=\$((n+1))
        if [ \$n -gt 5 ] && [ \$d -lt 100 ] && [ \$last -ge 500 ] 2>/dev/null; then hit=1; sleep 0.04; break; fi; last=\$d; done
      echo 0 > \$T/tracing_on; echo caught=\$hit at=\$n; [ \$hit = 1 ] && cat \$T/trace > /tmp/napitrace-$1.txt; echo 32768 > \$T/buffer_size_kb'" > "$D/$1.watch" &
    sleep 1; i0=$(irq); r=$(wrk8); i1=$(irq); wait
    echo "$(date +%T) $1 c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5) $(st) $(cat "$D/$1.watch")" | tee -a "$D/log.txt"
    grep -q caught=1 "$D/$1.watch" && scp -q $PI:/tmp/napitrace-$1.txt "$D/"
}
grabmid(){	# <label>: wrk for 8 s, trace 0.4 s from 3 s in, mask TXUBR 0.2 s into the trace (trace_marker lines mark the write; run on core 1,
# the only traced core, since a write from another core fails with EIO)
    ssh $PI "sudo taskset -c 1 sh -c 'T=/sys/kernel/tracing; echo > \$T/trace; sleep 3; echo 1 > \$T/tracing_on; sleep 0.2; echo txubr-mask > \$T/trace_marker; $( [ -n "${TSTART:-}" ] && echo 'for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do n=$(busybox devmem 0x1f00100000 32); busybox devmem 0x1f00100000 32 $((n|0x200)); sleep 0.005; done;' || echo "busybox devmem ${REG:-0x1f0010002c} 32 ${VAL:-0x8};") echo txubr-masked > \$T/trace_marker; sleep 0.2; echo 0 > \$T/tracing_on; cat \$T/trace > /tmp/napitrace-$1.txt'" &
    i0=$(irq); r=$(wrk8); i1=$(irq); wait
    echo "$(date +%T) $1 c8=$r eth0_irq_per_req=$(echo "($i1-$i0)/($r*8)" | bc -l | cut -c1-5) $(st) $(imr)" | tee -a "$D/log.txt"
    scp -q $PI:/tmp/napitrace-$1.txt "$D/"
}
echo "# $(date '+%F %T') native-txubr-mask, client wrk on cores 1-3" | tee -a "$D/log.txt"
reboot_pi; start > /dev/null; [ -z "${NOTRACE:-}" ] && setup_trace
echo "$(date +%T) $(imr)" | tee -a "$D/log.txt"
# STEPS: the sequence after boot; "idlemask" masks and enables again with no traffic (1 s apart), the others are grab labels
# with off*/on* masking/enabling TXUBR first
for s in ${STEPS:-cold off1 off1b on1 on1b off2 on2}; do
    case $s in
        idlemask) txubr_off; sleep 1; txubr_on ;;
        maskmid*) grabmid $s ;;
        tcompmid*) REG=0x1f00100028 VAL=0x80 grabmid $s ;;
        tstartmid*) TSTART=1 grabmid $s ;;
        isrpoll*) isrpoll $s ;;
        noprobes) ssh $PI 'sudo sh -c "T=/sys/kernel/tracing; echo 0 > \$T/tracing_on; for e in \$T/events/*/enable; do echo 0 > \$e; done; echo > \$T/kprobe_events"'; echo "$(date +%T) kprobes and trace events off" | tee -a "$D/log.txt" ;;
        probes) setup_trace; echo "$(date +%T) kprobes and trace events enabled" | tee -a "$D/log.txt" ;;
        tsrpoll*) NOISR=1 isrpoll $s ;;
        tsrclr*) ssh $PI 'sudo busybox devmem 0x1f00100014 32 0x1'; echo "$(date +%T) TSR UBR cleared, TSR=$(gem 0x1f00100014)" | tee -a "$D/log.txt"; grab $s ;;
        catch*) catchsw $s ;;
        bqlmax3k*) [ "$s" = "${s%b}" ] && ssh $PI 'echo 3088 | sudo tee /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit_max >/dev/null'; grab $s ;;
        bqlmaxoff*) ssh $PI 'echo 1879048191 | sudo tee /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit_max >/dev/null'; grab $s ;;
        linkcycle) ssh $PI 'sudo nohup sh -c "ip link set eth0 down; sleep 1; ip link set eth0 up" > /dev/null 2>&1 &'; sleep 15
                   until ssh -o ConnectTimeout=5 $PI true 2>/dev/null; do sleep 2; done
                   ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1'; echo "$(date +%T) eth0 down/up, $(imr)" | tee -a "$D/log.txt" ;;
        off*) [ "$s" = "${s%b}" ] && txubr_off; grab $s ;;
        on*)  [ "$s" = "${s%b}" ] && txubr_on;  grab $s ;;
        *) grab $s ;;
    esac
done
echo "$(date +%T) end $(imr)" | tee -a "$D/log.txt"
ssh $PI 'sudo sh -c "T=/sys/kernel/tracing; echo 0 > \$T/tracing_on; for e in \$T/events/*/enable; do echo 0 > \$e; done; echo > \$T/kprobe_events; echo f > \$T/tracing_cpumask; echo 1408 > \$T/buffer_size_kb"; sudo pkill -x lighttpd; sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49; echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null'
echo "# done $(date +%T)" | tee -a "$D/log.txt"
