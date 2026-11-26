#!/usr/bin/env bash
# Start or stop the Release bench server. Defaults match code/main.cpp
# except OPEN_LOG, which the benchmark sets to 0.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PID_FILE="$ROOT/bench/results/server.pid"
BIN="$ROOT/build-bench/server"

raise_nofile() {
  ulimit -n 1048576 2>/dev/null || ulimit -n 65535 2>/dev/null || true
}

stop_server() {
  if [[ ! -f "$PID_FILE" ]]; then
    return 0
  fi
  local pid
  pid="$(cat "$PID_FILE")"
  if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
    kill "$pid" 2>/dev/null || true
    local i
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
      if ! kill -0 "$pid" 2>/dev/null; then
        break
      fi
      sleep 0.25
    done
    if kill -0 "$pid" 2>/dev/null; then
      kill -9 "$pid" 2>/dev/null || true
    fi
  fi
  rm -f "$PID_FILE"
}

start_server() {
  local threads="${1:-6}"
  local open_log="${2:-0}"
  local tag="${3:-manual}"
  raise_nofile
  mkdir -p "$ROOT/bench/results"
  stop_server
  if [[ ! -x "$BIN" ]]; then
    echo "missing binary: $BIN" >&2
    return 1
  fi
  cd "$ROOT"
  export THREAD_NUM="$threads"
  export OPEN_LOG="$open_log"
  export DB_HOST="${DB_HOST:-127.0.0.1}"
  export DB_PORT="${DB_PORT:-3306}"
  export DB_USER="${DB_USER:-webserver}"
  export DB_PASS="${DB_PASS:-webserver}"
  export DB_NAME="${DB_NAME:-webserver}"
  # Static pages do not query MySQL, but WebServer refuses to listen if the pool fails.
  nohup "$BIN" >"$ROOT/bench/results/server_${tag}.stdout" 2>"$ROOT/bench/results/server_${tag}.stderr" </dev/null &
  echo $! >"$PID_FILE"
  ps -p "$(cat "$PID_FILE")" -o pid,nlwp,cmd >"$ROOT/bench/results/server_${tag}.ps" || true
  local i
  for i in $(seq 1 50); do
    if curl -fsS -o /dev/null --max-time 1 "http://127.0.0.1:1316/index.html"; then
      echo "UP pid=$(cat "$PID_FILE") THREAD_NUM=$threads OPEN_LOG=$open_log nofile=$(ulimit -n)"
      return 0
    fi
    if ! kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
      echo "server exited during startup" >&2
      cat "$ROOT/bench/results/server_${tag}.stderr" >&2 || true
      return 1
    fi
    sleep 0.2
  done
  echo "server did not answer /index.html" >&2
  cat "$ROOT/bench/results/server_${tag}.stderr" >&2 || true
  return 1
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
  cmd="${1:-}"
  case "$cmd" in
    start) start_server "${2:-6}" "${3:-0}" "${4:-manual}" ;;
    stop) stop_server ;;
    *) echo "usage: $0 start [threads] [open_log] [tag] | stop" >&2; exit 2 ;;
  esac
fi
