#!/usr/bin/env bash
# dramtime-run.sh — rpi-dramtime image: speed, temperature and clocks every 8 s from boot (ARM_NATIVE_BENCHMARK §4.10)
#
#   bash dramtime-run.sh <label> [image, default build-artifacts/rpihello_rpi-dramtime.img]   TRYBOOT_EXTRA adds lines to tryboot.txt
#
# Prints: <seconds> write read (MB/s) loop-ms temp-mC arm core (MHz) throttled; sdram is not given by the firmware on the Pi 5
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"; L="$1"; I="${2:-build-artifacts/rpihello_rpi-dramtime.img}"
echo "## $L $I TRYBOOT_EXTRA='${TRYBOOT_EXTRA:-}' $(date '+%F %T')"
bash pi-checkpoints.sh "$I" >/dev/null 2>&1
res=""
for _ in $(seq 40); do res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null) && [ -n "$res" ] && break; sleep 15; done
echo "$res" | tr '\n' ' ' | python3 -c "
import re,sys
r=dict((k,int(v)) for k,v in re.findall(r'(\w+)=(\d+)',sys.stdin.read()))
for i in range(22):
    k='%02d'%i
    if 't'+k in r: print(i*8,r['t'+k]>>32,r['t'+k]&0xffffffff,round((r['l'+k]&0xffffffff)/1e6,1),r['s'+k]>>32,r['s'+k]&0xffffffff,r['c'+k]>>32,hex(r['l'+k]>>32))
"
