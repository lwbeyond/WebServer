#!/usr/bin/env python3
"""Sample server, wrk, host CPU and /proc/loadavg once a second until SIGTERM.

Usage: sample_proc.py SERVER_PID WRK_PID OUTFILE
WRK_PID 0 means wrk is not running (idle baseline).
CPU percents for processes are per-core (600 means six cores).
host_cpu_percent is whole-machine utilization, 0-100.
other_cores = host_busy_cores - server_cores - wrk_cores.
"""
import os
import signal
import sys
import time

server_pid = int(sys.argv[1])
wrk_pid = int(sys.argv[2])
out_path = sys.argv[3]
stop = False

def _stop(signum, frame):
    global stop
    stop = True

signal.signal(signal.SIGTERM, _stop)
signal.signal(signal.SIGINT, _stop)

clk = os.sysconf("SC_CLK_TCK")
nproc = os.cpu_count() or 1

def read_load():
    parts = open("/proc/loadavg", "r", encoding="ascii").read().split()
    return float(parts[0]), float(parts[1]), float(parts[2])

def read_cpu_jiffies():
    parts = open("/proc/stat", "r", encoding="ascii").readline().split()
    nums = [int(x) for x in parts[1:9]]
    total = sum(nums)
    idle = nums[3] + nums[4]
    return total, idle

def read_proc(pid):
    if pid <= 0:
        return 0, 0, 0
    with open(f"/proc/{pid}/stat", "r", encoding="ascii") as fh:
        st = fh.read()
    fields = st[st.rfind(")") + 2 :].split()
    ticks = int(fields[11]) + int(fields[12])
    rss_kb = 0
    threads = 0
    with open(f"/proc/{pid}/status", "r", encoding="ascii", errors="replace") as fh:
        for line in fh:
            if line.startswith("VmRSS:"):
                rss_kb = int(line.split()[1])
            elif line.startswith("Threads:"):
                threads = int(line.split()[1])
    return ticks, rss_kb, threads

def take(pid):
    try:
        return read_proc(pid)
    except FileNotFoundError:
        return None

prev_srv = take(server_pid)
prev_wrk = take(wrk_pid)
prev_total, prev_idle = read_cpu_jiffies()
prev_t = time.time()

with open(out_path, "w", encoding="utf-8") as fh:
    fh.write(
        "unix_ts load1 load5 load15 host_cpu_percent server_cpu_percent "
        "wrk_cpu_percent other_cores server_rss_kb server_threads nproc\n"
    )
    fh.flush()
    while not stop:
        try:
            time.sleep(1)
        except InterruptedError:
            break
        if stop:
            break
        now = time.time()
        dt = now - prev_t
        load1, load5, load15 = read_load()
        total, idle = read_cpu_jiffies()
        srv = take(server_pid)
        wrk = take(wrk_pid)
        if dt <= 0 or srv is None:
            prev_t = now
            continue
        host = (total - prev_total - (idle - prev_idle)) / (total - prev_total) * 100.0 if total != prev_total else 0.0
        srv_cpu = (srv[0] - prev_srv[0]) / clk / dt * 100.0 if prev_srv is not None else 0.0
        if wrk is None or prev_wrk is None:
            wrk_cpu = 0.0
        else:
            wrk_cpu = (wrk[0] - prev_wrk[0]) / clk / dt * 100.0
        other = (host / 100.0) * nproc - srv_cpu / 100.0 - wrk_cpu / 100.0
        fh.write(
            f"{now:.3f} {load1:.3f} {load5:.3f} {load15:.3f} {host:.2f} "
            f"{srv_cpu:.2f} {wrk_cpu:.2f} {other:.3f} {srv[1]} {srv[2]} {nproc}\n"
        )
        fh.flush()
        prev_srv = srv
        if wrk is not None:
            prev_wrk = wrk
        prev_total, prev_idle = total, idle
        prev_t = now
