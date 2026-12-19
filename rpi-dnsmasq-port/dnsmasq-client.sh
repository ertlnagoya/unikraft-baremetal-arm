#!/usr/bin/env bash
# dnsmasq-client.sh — check and measure dnsmasq from the wired client (python3; dnsq.py is copied next to this script)
#
#   bash dnsmasq-client.sh <IP>
#
# 1. A of test.unikraft (dnsmasq answers 192.0.2.1 itself, --address) and of nx.test (--local: NXDOMAIN, rcode 3)
# 2. 2,000 queries for test.unikraft, one at a time, queries per second
set -u
IP="${1:?usage: dnsmasq-client.sh <IP>}"
D="$(dirname "$0")"
echo "client: $(hostname) $(uname -r), rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2)"
echo "check: test.unikraft=$(python3 "$D/dnsq.py" "$IP" test.unikraft) nx.test=$(python3 "$D/dnsq.py" "$IP" nx.test)"
echo "rate: $(python3 "$D/dnsq.py" "$IP" test.unikraft 2000)"
