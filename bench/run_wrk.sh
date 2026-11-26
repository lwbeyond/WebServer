#!/usr/bin/env bash
# One scenario: 5s warmup, then 3 x 30s wrk --latency.
# Usage: bench/run_wrk.sh NAME CONNECTIONS WRK_THREADS "Header: value"
set -euo pipefail

if [[ $# -ne 4 ]]; then
  echo "usage: $0 NAME CONNECTIONS WRK_THREADS HEADER" >&2
  exit 2
fi

NAME="$1"
CONNS="$2"
THREADS="$3"
HEADER="$4"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
ulimit -n 1048576 2>/dev/null || ulimit -n 65535 2>/dev/null || true

export LD_LIBRARY_PATH="${HOME}/.local/lib:${LD_LIBRARY_PATH:-}"
WRK="${WRK:-${HOME}/.local/bin/wrk}"
URL="${URL:-http://127.0.0.1:1316/index.html}"
OUT="$ROOT/bench/results/${NAME}"
PID_FILE="$ROOT/bench/results/server.pid"
mkdir -p "$OUT"

if [[ ! -x "$WRK" ]]; then
  echo "wrk not found: $WRK" >&2
  exit 1
fi
if [[ ! -f "$PID_FILE" ]]; then
  echo "server pid file missing" >&2
  exit 1
fi
PID="$(cat "$PID_FILE")"
if ! kill -0 "$PID" 2>/dev/null; then
  echo "server pid $PID is not running" >&2
  exit 1
fi

{
  echo "name=$NAME"
  echo "connections=$CONNS"
  echo "wrk_threads=$THREADS"
  echo "header=$HEADER"
  echo "url=$URL"
  echo "server_pid=$PID"
  echo "wrk=$WRK"
  echo "start=$(date -Is)"
  echo "nofile=$(ulimit -n)"
} >"$OUT/meta.txt"

echo "==== WARMUP $NAME c=$CONNS t=$THREADS ===="
set +e
"$WRK" -t "$THREADS" -c "$CONNS" -d 5s --latency -H "$HEADER" "$URL" >"$OUT/warmup.txt" 2>&1
echo $? >"$OUT/warmup.exit"
set -e

BASELINE_FILE="${BASELINE_FILE:-$ROOT/bench/results/baseline_idle.txt}"
for i in 1 2 3; do
  echo "==== RUN $NAME $i/3 loadavg=$(cat /proc/loadavg) ===="
  set +e
  "$WRK" -t "$THREADS" -c "$CONNS" -d 30s --latency -H "$HEADER" "$URL" >"$OUT/run${i}.txt" 2>&1 &
  WPID=$!
  python3 "$ROOT/bench/sample_proc.py" "$PID" "$WPID" "$OUT/cpu_run${i}.txt" &
  SPID=$!
  (
    sleep 2
    ss -Htan state established sport = :1316 >"$OUT/ss_established_run${i}.txt" 2>"$OUT/ss_established_run${i}.err" || true
    cat /proc/loadavg >"$OUT/loadavg_mid_run${i}.txt" || true
  ) &
  SNAP=$!
  wait "$WPID"
  RC=$?
  set -e
  echo "$RC" >"$OUT/run${i}.exit"
  wait "$SNAP" 2>/dev/null || true
  {
    echo "timewait_sport_1316=$(ss -Htan state time-wait sport = :1316 2>/dev/null | wc -l)"
    echo "timewait_all=$(ss -Htan state time-wait 2>/dev/null | wc -l)"
    echo "loadavg_after=$(cat /proc/loadavg)"
  } >"$OUT/ss_timewait_run${i}.txt" || true
  kill "$SPID" 2>/dev/null || true
  wait "$SPID" 2>/dev/null || true
  ps -p "$PID" -o pid,nlwp,rss,pcpu,comm >"$OUT/ps_run${i}.txt" 2>&1 || true
  echo "run $i exit=$RC loadavg=$(cat /proc/loadavg)"
done

echo "end=$(date -Is)" >>"$OUT/meta.txt"
set +e
python3 "$ROOT/bench/check_interference.py" "$BASELINE_FILE" \
  "$OUT/cpu_run1.txt" "$OUT/cpu_run2.txt" "$OUT/cpu_run3.txt" \
  >"$OUT/interference.txt"
IRC=$?
set -e
cat "$OUT/interference.txt"
echo "DONE $NAME interference_rc=$IRC"
exit "$IRC"
