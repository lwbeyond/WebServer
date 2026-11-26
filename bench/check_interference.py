#!/usr/bin/env python3
"""Decide whether a measured group saw CPU outside this benchmark.

Exit 4 when the group should be rerun. Rules, applied to per-second samples:

- median other_cores > 1.5
  other_cores = whole-machine busy cores minus this server minus this wrk.
- at least 3 one-second samples with other_cores > 1.5
- median load1 > idle baseline median load1 + 10
  The 1-minute load average only moves part way during a 30s run, so +10
  is above what server+wrk alone produced on this 20-core host in trials
  of the threshold, and is checked against the captured idle baseline.

A run with fewer than 10 samples is treated as contaminated.
"""
import statistics
import sys
from pathlib import Path


def rows(path):
    out = []
    for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        if not line or line.startswith("#") or line.startswith("unix"):
            continue
        parts = line.split()
        if len(parts) < 11:
            continue
        out.append(
            {
                "load1": float(parts[1]),
                "host": float(parts[4]),
                "server": float(parts[5]),
                "wrk": float(parts[6]),
                "other": float(parts[7]),
                "rss": int(float(parts[8])),
                "threads": int(float(parts[9])),
            }
        )
    return out


def med(values):
    return statistics.median(values)


def main():
    baseline = rows(sys.argv[1])
    run_files = sys.argv[2:]
    if len(baseline) < 8:
        print(f"baseline_n={len(baseline)} contaminated=1")
        print("reasons=baseline_short")
        return 4
    base_load = med([r["load1"] for r in baseline])
    base_host = med([r["host"] for r in baseline])
    base_other = med([r["other"] for r in baseline])
    print(
        f"baseline_n={len(baseline)} median_load1={base_load:.3f} "
        f"median_host_cpu_percent={base_host:.2f} median_other_cores={base_other:.3f}"
    )
    bad = False
    reasons = []
    for idx, path in enumerate(run_files, 1):
        data = rows(path)
        if len(data) < 10:
            bad = True
            reasons.append(f"run{idx}_short n={len(data)}")
            print(f"run{idx} n={len(data)} SHORT")
            continue
        other = med([r["other"] for r in data])
        load1 = med([r["load1"] for r in data])
        host = med([r["host"] for r in data])
        server = med([r["server"] for r in data])
        wrk = med([r["wrk"] for r in data])
        print(
            f"run{idx} n={len(data)} median_load1={load1:.3f} "
            f"max_load1={max(r['load1'] for r in data):.3f} "
            f"median_host_cpu_percent={host:.2f} "
            f"max_host_cpu_percent={max(r['host'] for r in data):.2f} "
            f"median_server_cpu_percent={server:.2f} "
            f"median_wrk_cpu_percent={wrk:.2f} "
            f"median_other_cores={other:.3f} "
            f"max_other_cores={max(r['other'] for r in data):.3f} "
            f"median_rss_kb={med([r['rss'] for r in data])} "
            f"median_threads={med([r['threads'] for r in data])}"
        )
        burst = sum(1 for r in data if r["other"] > 1.5)
        print(f"run{idx} burst_samples_other_gt_1.5={burst}")
        if other > 1.5:
            bad = True
            reasons.append(f"run{idx}_other_cores={other:.3f}")
        if burst >= 3:
            bad = True
            reasons.append(f"run{idx}_burst={burst}")
        if load1 > base_load + 10:
            bad = True
            reasons.append(f"run{idx}_load1={load1:.3f}")
    print("contaminated=" + ("1" if bad else "0"))
    if reasons:
        print("reasons=" + ",".join(reasons))
    return 4 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
