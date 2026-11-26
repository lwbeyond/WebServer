#!/usr/bin/env bash
# Full static-page matrix. Holds the machine; do not run other load beside it.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# shellcheck source=start_server.sh
source "$ROOT/bench/start_server.sh"

export LD_LIBRARY_PATH="${HOME}/.local/lib:${LD_LIBRARY_PATH:-}"
WRK="${HOME}/.local/bin/wrk"
RESULTS="$ROOT/bench/results"
mkdir -p "$RESULTS"
raise_nofile

{
  echo "date=$(date -Is)"
  echo "uname=$(uname -a)"
  echo "---- lscpu ----"
  lscpu
  echo "---- meminfo ----"
  awk '/MemTotal|MemFree|MemAvailable|SwapTotal|SwapFree/ {print}' /proc/meminfo
  echo "---- compiler ----"
  g++ --version
  cmake --version
  echo "---- wrk ----"
  "$WRK" -v || true
  echo "---- nofile ----"
  ulimit -n
  ulimit -Hn
  echo "---- sysctl ----"
  cat /proc/sys/net/core/somaxconn
  cat /proc/sys/net/ipv4/tcp_max_syn_backlog
  cat /proc/sys/net/ipv4/ip_local_port_range
  cat /proc/sys/net/ipv4/tcp_fin_timeout
  cat /proc/sys/net/ipv4/tcp_tw_reuse 2>/dev/null || true
  echo "---- index ----"
  wc -c "$ROOT/resources/index.html"
  echo "---- clocks ----"
  getconf CLK_TCK
  getconf PAGESIZE
} >"$RESULTS/env.txt" 2>&1

cleanup() {
  stop_server || true
}
trap cleanup EXIT

echo "MATRIX_START $(date -Is)"
MATRIX_EPOCH=$(date +%s)

start_server 6 0 base
PID="$(cat "$RESULTS/server.pid")"
echo "$PID" >"$RESULTS/server_base.pid"
export BASELINE_FILE="$RESULTS/baseline_idle.txt"

# Single-request checks are saved as evidence. They are not the load test.
curl -sS -D "$RESULTS/curl_index_default.hdr" -o "$RESULTS/curl_index_default.body" \
  "http://127.0.0.1:1316/index.html"
curl -sS -D "$RESULTS/curl_index_keepalive.hdr" -o "$RESULTS/curl_index_keepalive.body" \
  -H "Connection: keep-alive" "http://127.0.0.1:1316/index.html"
curl -sS -D "$RESULTS/curl_root.hdr" -o "$RESULTS/curl_root.body" \
  -H "Connection: keep-alive" "http://127.0.0.1:1316/"
set +e
cmp -s "$ROOT/resources/index.html" "$RESULTS/curl_index_default.body"
echo "cmp_index_default=$?" | tee "$RESULTS/curl_cmp.txt"
cmp -s "$ROOT/resources/index.html" "$RESULTS/curl_index_keepalive.body"
echo "cmp_index_keepalive=$?" | tee -a "$RESULTS/curl_cmp.txt"
cmp -s "$ROOT/resources/index.html" "$RESULTS/curl_root.body"
echo "cmp_root=$?" | tee -a "$RESULTS/curl_cmp.txt"
set -e
wc -c "$RESULTS/curl_index_keepalive.body" "$RESULTS/curl_index_keepalive.hdr" | tee -a "$RESULTS/curl_cmp.txt"

capture_baseline() {
  local attempt sp
  for attempt in 1 2 3 4 5 6; do
    echo "BASELINE_ATTEMPT $attempt $(date -Is) loadavg=$(cat /proc/loadavg)"
    python3 "$ROOT/bench/sample_proc.py" "$PID" 0 "$BASELINE_FILE" &
    sp=$!
    sleep 15
    kill "$sp" 2>/dev/null || true
    wait "$sp" 2>/dev/null || true
    set +e
    python3 "$ROOT/bench/check_interference.py" "$BASELINE_FILE" "$BASELINE_FILE" \
      >"$RESULTS/baseline_check.txt"
    local brc=$?
    set -e
    cat "$RESULTS/baseline_check.txt"
    if [[ "$brc" -eq 0 ]]; then
      echo "BASELINE_QUIET"
      return 0
    fi
    echo "BASELINE_BUSY attempt=$attempt"
    sleep 15
  done
  echo "BASELINE_NOT_QUIET_PROCEEDING" | tee "$RESULTS/baseline_not_quiet.txt"
}

capture_baseline

# Keep-alive probe: server-side established sockets whose local port is 1316.
echo "PROBE $(date -Is)"
"$WRK" -t 4 -c 100 -d 8s --latency -H "Connection: keep-alive" \
  "http://127.0.0.1:1316/index.html" >"$RESULTS/probe_keepalive.txt" 2>&1 &
PROBE_PID=$!
sleep 3
ss -Htan state established sport = :1316 >"$RESULTS/probe_ss.txt" 2>"$RESULTS/probe_ss.err" || true
PROBE_EST="$(wc -l <"$RESULTS/probe_ss.txt" | tr -d ' ')"
echo "probe_established_sport_1316=$PROBE_EST" | tee "$RESULTS/probe_established.txt"
set +e
wait "$PROBE_PID"
echo "probe_wrk_exit=$?" | tee -a "$RESULTS/probe_established.txt"
set -e
if [[ "${PROBE_EST:-0}" -lt 50 ]]; then
  echo "KEEPALIVE_PROBE_FAILED established=$PROBE_EST" >&2
  exit 3
fi

run() {
  local name="$1"
  if [[ -f "$RESULTS/$name/still_interfered.txt" ]]; then
    echo "SKIP_STILL $name"
    return 0
  fi
  if [[ -f "$RESULTS/$name/interference.txt" ]] && grep -q '^contaminated=0$' "$RESULTS/$name/interference.txt"; then
    echo "SKIP_DONE $name"
    return 0
  fi
  local elapsed=$(( $(date +%s) - MATRIX_EPOCH ))
  if (( elapsed > 1100 )); then
    echo "$name $elapsed" >>"$RESULTS/deferred.txt"
    echo "DEFER $name elapsed=$elapsed"
    return 0
  fi
  echo "SCENARIO $name $(date -Is) elapsed=$elapsed loadavg=$(cat /proc/loadavg)"
  set +e
  bash "$ROOT/bench/run_wrk.sh" "$@"
  local rc=$?
  set -e
  if [[ "$rc" -eq 0 ]]; then
    return 0
  fi
  if [[ "$rc" -ne 4 ]]; then
    echo "SCENARIO_FAIL $name rc=$rc" >&2
    return "$rc"
  fi
  echo "RERUN $name interference $(date -Is) loadavg=$(cat /proc/loadavg)"
  mv "$RESULTS/$name" "$RESULTS/${name}_interfered1"
  set +e
  bash "$ROOT/bench/run_wrk.sh" "$@"
  rc=$?
  set -e
  if [[ "$rc" -eq 4 ]]; then
    echo "STILL_INTERFERED $name" | tee "$RESULTS/$name/still_interfered.txt"
    return 0
  fi
  return "$rc"
}

# Primary matrix: thread pool 6 (code default), logging off.
run ka_c100 100 8 "Connection: keep-alive"
run ka_c1000 1000 8 "Connection: keep-alive"
run ka_c5000 5000 8 "Connection: keep-alive"
run close_c100 100 8 "Connection: close"
run close_c1000 1000 8 "Connection: close"

# Thread-pool sweep at one concurrency. Restart between configs.
start_server 1 0 thr1
run thr1_c1000 1000 8 "Connection: keep-alive"
start_server 4 0 thr4
run thr4_c1000 1000 8 "Connection: keep-alive"
start_server 8 0 thr8
run thr8_c1000 1000 8 "Connection: keep-alive"

# Same c=100 keep-alive with the default log switch left on, for comparison.
start_server 6 1 logon
run logon_ka_c100 100 8 "Connection: keep-alive"
{
  echo "---- log dir after logon ----"
  find "$ROOT/log" -type f -printf '%s %p\n' 2>/dev/null | sort -n || true
  echo "---- newest log line count ----"
  newest="$(find "$ROOT/log" -type f -name '*.log' -printf '%T@ %p\n' 2>/dev/null | sort -n | tail -1 | cut -d' ' -f2- || true)"
  echo "newest=$newest"
  if [[ -n "${newest:-}" && -f "$newest" ]]; then
    wc -l "$newest"
    wc -c "$newest"
  fi
} >"$RESULTS/logon_ka_c100/log_files.txt" 2>&1 || true

echo "MATRIX_END $(date -Is)"
