#!/usr/bin/env python3
import re
import statistics
from pathlib import Path

ROOT = Path(__file__).resolve().parent / "results"
LAT_RE = re.compile(r"^\s*(\d+)%\s+([0-9.]+)(us|ms|s)\s*$", re.M)
RPS_RE = re.compile(r"Requests/sec:\s+([0-9.]+)")
XFER_RE = re.compile(r"Transfer/sec:\s+(\S+)")
NON2XX_RE = re.compile(r"Non-2xx or 3xx responses:\s+(\d+)")
SOCK_RE = re.compile(
    r"Socket errors:\s+connect\s+(\d+),\s+read\s+(\d+),\s+write\s+(\d+),\s+timeout\s+(\d+)"
)
SUM_RE = re.compile(
    r"(\d+) requests in ([0-9.]+)s,\s+(\S+) read"
)
THREAD_RE = re.compile(r"(\d+) threads and (\d+) connections")

def to_ms(num, unit):
    value = float(num)
    if unit == "us":
        return value / 1000.0
    if unit == "ms":
        return value
    if unit == "s":
        return value * 1000.0
    raise ValueError(unit)

def med(xs):
    return statistics.median(xs)

def parse_run(text):
    lats = {m.group(1): (m.group(2) + m.group(3), to_ms(m.group(2), m.group(3))) for m in LAT_RE.finditer(text)}
    rps = float(RPS_RE.search(text).group(1))
    xfer = XFER_RE.search(text).group(1)
    non = NON2XX_RE.search(text)
    sock = SOCK_RE.search(text)
    summary = SUM_RE.search(text)
    tc = THREAD_RE.search(text)
    return {
        "rps": rps,
        "xfer": xfer,
        "p50_raw": lats["50"][0],
        "p75_raw": lats["75"][0],
        "p90_raw": lats["90"][0],
        "p99_raw": lats["99"][0],
        "p50": lats["50"][1],
        "p75": lats["75"][1],
        "p90": lats["90"][1],
        "p99": lats["99"][1],
        "non2xx": int(non.group(1)) if non else 0,
        "connect": int(sock.group(1)) if sock else 0,
        "read": int(sock.group(2)) if sock else 0,
        "write": int(sock.group(3)) if sock else 0,
        "timeout": int(sock.group(4)) if sock else 0,
        "requests": int(summary.group(1)) if summary else None,
        "seconds": summary.group(2) if summary else None,
        "read_total": summary.group(3) if summary else None,
        "threads": tc.group(1) if tc else None,
        "conns": tc.group(2) if tc else None,
    }

def cpu_rows(path):
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines()[1:]:
        p = line.split()
        if len(p) < 11:
            continue
        rows.append(p)
    return rows

def cpu_med(path, idx):
    rows = cpu_rows(path)
    vals = [float(r[idx]) for r in rows]
    return len(vals), med(vals), max(vals)

lines = []
for meta in sorted(ROOT.glob("*/meta.txt")):
    name = meta.parent.name
    lines.append("=" * 20 + " " + name)
    runs = []
    for i in (1, 2, 3):
        text = (meta.parent / f"run{i}.txt").read_text(encoding="utf-8", errors="replace")
        item = parse_run(text)
        n, host_m, host_x = cpu_med(meta.parent / f"cpu_run{i}.txt", 4)
        _, srv_m, _ = cpu_med(meta.parent / f"cpu_run{i}.txt", 5)
        _, wrk_m, _ = cpu_med(meta.parent / f"cpu_run{i}.txt", 6)
        _, oth_m, oth_x = cpu_med(meta.parent / f"cpu_run{i}.txt", 7)
        _, load_m, load_x = cpu_med(meta.parent / f"cpu_run{i}.txt", 1)
        _, rss_m, _ = cpu_med(meta.parent / f"cpu_run{i}.txt", 8)
        _, th_m, _ = cpu_med(meta.parent / f"cpu_run{i}.txt", 9)
        est = (meta.parent / f"ss_established_run{i}.txt").read_text(encoding="utf-8", errors="replace")
        est_n = sum(1 for line in est.splitlines() if line.strip())
        item.update(dict(host=host_m, host_max=host_x, server=srv_m, wrk=wrk_m, other=oth_m, other_max=oth_x, load=load_m, load_max=load_x, rss=rss_m, threads_proc=th_m, est=est_n, samples=n))
        runs.append(item)
        lines.append(
            f"run{i} rps={item['rps']:.2f} xfer={item['xfer']} "
            f"p50={item['p50_raw']}({item['p50']:.4f}ms) p75={item['p75_raw']} p90={item['p90_raw']} p99={item['p99_raw']}({item['p99']:.4f}ms) "
            f"non2xx={item['non2xx']} c={item['connect']} r={item['read']} w={item['write']} t={item['timeout']} "
            f"req={item['requests']} dur={item['seconds']} read={item['read_total']} "
            f"est={est_n} samples={n} load1_med={load_m:.3f} load1_max={load_x:.3f} "
            f"host_med={host_m:.2f} host_max={host_x:.2f} srv={srv_m:.2f} wrk={wrk_m:.2f} "
            f"other_med={oth_m:.3f} other_max={oth_x:.3f} rss={rss_m:.0f} nlwp={th_m:.0f}"
        )
    def col(k):
        return [r[k] for r in runs]
    lines.append(
        "MEDIAN "
        f"rps={med(col('rps')):.2f} "
        f"p50_ms={med(col('p50')):.4f} p75_ms={med(col('p75')):.4f} "
        f"p90_ms={med(col('p90')):.4f} p99_ms={med(col('p99')):.4f} "
        f"non2xx={med(col('non2xx'))} connect={med(col('connect'))} "
        f"read={med(col('read'))} write={med(col('write'))} timeout={med(col('timeout'))} "
        f"requests={med(col('requests'))} est={med(col('est'))} "
        f"load1={med(col('load')):.3f} host={med(col('host')):.2f} "
        f"server_cpu={med(col('server')):.2f} wrk_cpu={med(col('wrk')):.2f} "
        f"other={med(col('other')):.3f} rss_kb={med(col('rss')):.0f} nlwp={med(col('threads_proc')):.0f}"
    )
    # median run by rps for raw xfer string
    order = sorted(runs, key=lambda r: r["rps"])
    mid = order[1]
    lines.append(f"MEDIAN_RPS_RUN xfer={mid['xfer']} p50_raw={mid['p50_raw']} p99_raw={mid['p99_raw']} read_total={mid['read_total']} dur={mid['seconds']}")

text = "\n".join(lines) + "\n"
out = ROOT / "summary.txt"
out.write_text(text, encoding="utf-8")
print(text)
