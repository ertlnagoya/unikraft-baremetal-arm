#!/usr/bin/env python3
# apps-3way-summary.py — tables from the records of apps-3way.sh (ARM_NATIVE_BENCHMARK §1.4 and §2.2)
#
#   python3 apps-3way-summary.py evidence/apps3way-perf-<...>.txt [evidence/apps3way-sqlite-<...>.txt ...]
#   ENVS=native-coal49,native-coal0,kvm-coal49,kvm-coal0,baremetal python3 apps-3way-summary.py evidence/apps3way-coal-<...>.txt \
#       evidence/apps3way-perf-<...>.txt evidence/apps3way-apps4-<...>.txt   (the coal run with the bare-metal rounds of the others)
#
# For each app and environment: the mean of the rounds and, in brackets, the lowest and highest. SQLite native and KVM
# lines are taken from the sqlite record when it is given (the perf run of 2026-11-03 lost rounds 2 and 3 of them).
# CPU time is the server's (native) or QEMU's (KVM) ticks during the client run, at USER_HZ=100.
import os, re, sys
from collections import defaultdict

vals = defaultdict(list)	# (app, env, metric) -> [values]


def add(app, env, metric, v):
    vals[(app, env, metric)].append(float(v))


def server_block(app, env, lines):
    res = {}
    for l in lines:
        m = re.match(r"wrk -t\d -c(\d) (keep-alive|close)( /1m\.bin| /)?( \(through haproxy\))?:?\s+.*req_per_s=([\d.]+)", l)
        if m:
            kind = "close" if m.group(2) == "close" else "c" + m.group(1)
            add(app, env, kind + " req/s", m.group(5))
        m = re.match(r"wrk -t\d -c(\d) \(backend directly\):\s+.*req_per_s=([\d.]+)", l)
        if m:
            add(app, env, "c%s backend directly req/s" % m.group(1), m.group(2))
        m = re.match(r"c(1|8) get: req_per_s=([\d.]+)", l)
        if m:
            add(app, env, "c%s get req/s" % m.group(1), m.group(2))
        m = re.match(r"rate: .*queries_per_s=([\d.]+)", l)
        if m:
            add(app, env, "queries/s (one at a time)", m.group(1))
        m = re.match(r"wrk -t2 -c8 /1m\.bin:.*transfer_per_s=([\d.]+)MB", l)
        if m:
            add(app, env, "1 MiB x 8, MB/s", m.group(1))
        m = re.match(r"(source|sink): bytes=\d+ sec=[\d.]+ mbit_s=([\d.]+)", l)
        if m:
            add(app, env, m.group(1) + " Mbit/s", m.group(2))
        m = re.match(r"c(1|8)( P16)? (PING_INLINE|SET|GET): req_per_s=([\d.]+)", l)
        if m:
            add(app, env, "c%s%s %s req/s" % (m.group(1), " P16" if m.group(2) else "", m.group(3)), m.group(4))
        m = re.match(r"(before|after) (\w+) VmHWM: (\d+) kB VmRSS: (\d+) kB (?:cpu|qemu)_ticks=(\d+).*pi_busy_ticks=(\d+)", l)
        if m:
            res[m.group(1)] = (int(m.group(3)), int(m.group(5)), int(m.group(6)))
        m = re.match(r"(\w+) up: about (\d+) s", l)
        if m:
            add(app, env, "ready after reboot order, s", m.group(2))
    if "before" in res and "after" in res:
        add(app, env, "peak RSS, MiB", res["after"][0] / 1024)
        add(app, env, "CPU time (process), s", (res["after"][1] - res["before"][1]) / 100)
        add(app, env, "CPU time (whole Pi), s", (res["after"][2] - res["before"][2]) / 100)


def read_perf(path, take_sqlite_native_kvm):
    lines = open(path, errors="replace").read().splitlines()
    cur, block = None, []
    for l in lines + ["### end"]:
        if l.startswith("### "):
            if cur:
                server_block(cur[0], cur[1], block)
            m = re.match(r"### rpi-(\w+)-port (\S+) rep=\d+", l)
            cur, block = ((m.group(1), m.group(2)) if m else None), []
            continue
        if l.startswith("sqlite "):
            if cur:
                server_block(cur[0], cur[1], block)
                cur, block = None, []
            env = l.split()[1]
            if env != "baremetal" and not take_sqlite_native_kvm:
                continue
            m = re.search(r"total=([\d.]+)s", l)
            if m:
                add("sqlite", env, "speedtest1 s", m.group(1))
            m = re.search(r"wall_us=(\d+)", l)
            if m:
                add("sqlite", env, "speedtest1 s", int(m.group(1)) / 1e6)
            m = re.search(r"st_main_ns=(\d+)", l)
            if m:
                add("sqlite", env, "speedtest1 s", int(m.group(1)) / 1e9)
            m = re.search(r"(?:maxrss_kib|qemu_maxrss_kib)=(\d+)", l)
            if m and (" total=" in l or "wall_us=" in l):
                add("sqlite", env, "peak RSS, MiB", int(m.group(1)) / 1024)
            continue
        if cur:
            block.append(l)


read_perf(sys.argv[1], len(sys.argv) < 3)
for extra in sys.argv[2:]:
    read_perf(extra, True)

envs = os.environ.get("ENVS", "native,kvm,baremetal").split(",")
for app in [a for a in ["sqlite", "net", "nginx", "redis", "memcached", "lighttpd", "haproxy", "dnsmasq"] if any(k[0] == a for k in vals)]:
    metrics = []
    for (a, e, m) in vals:
        if a == app and m not in metrics:
            metrics.append(m)
    print("\n## %s\n" % app)
    print("| metric | " + " | ".join(envs) + " |")
    print("|---|" + "---|" * len(envs))
    for m in metrics:
        row = []
        for e in envs:
            v = vals.get((app, e, m))
            if not v:
                row.append("—")
                continue
            fmt = "%.2f" if max(v) < 100 else "%.0f"
            row.append((fmt % (sum(v) / len(v))) + (" (%s–%s, n=%d)" % (fmt % min(v), fmt % max(v), len(v)) if len(v) > 1 else ""))
        print("| %s | %s |" % (m, " | ".join(row)))
