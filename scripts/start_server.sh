#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

SERVER_PID=""
cleanup() {
  if [[ -n "${SERVER_PID:-}" ]]; then
    kill "$SERVER_PID" >/dev/null 2>&1 || true
    wait "$SERVER_PID" >/dev/null 2>&1 || true
  fi
  docker rm -f oj_worker_1 oj_worker_2 >/dev/null 2>&1 || true
}
trap cleanup EXIT INT TERM

stop_existing_server() {
  local pids pid cwd
  pids="$(pgrep -f 'build-cmake/server' || true)"
  for pid in $pids; do
    [[ "$pid" == "$$" ]] && continue
    cwd="$(readlink "/proc/$pid/cwd" 2>/dev/null || true)"
    if [[ "$cwd" == "$ROOT_DIR" ]]; then
      echo "Stopping stale server process: $pid"
      kill "$pid" >/dev/null 2>&1 || true
    fi
  done
}

if ! command -v docker >/dev/null 2>&1; then
  echo "docker not found. Please install Docker first." >&2
  exit 1
fi

if ! docker compose version >/dev/null 2>&1; then
  echo "docker compose not available. Please install Docker Compose." >&2
  exit 1
fi

mkdir -p oj_tasks

docker compose up -d

export DB_HOST=${DB_HOST:-127.0.0.1}
export DB_USER=${DB_USER:-webserver}
export DB_PASS=${DB_PASS:-webserver}
export DB_NAME=${DB_NAME:-webserver}

for i in {1..30}; do
  if docker exec webserver-mysql mysqladmin ping -uroot -proot --silent >/dev/null 2>&1; then
    break
  fi
  sleep 1
done

if ! docker exec webserver-mysql mysqladmin ping -uroot -proot --silent >/dev/null 2>&1; then
  echo "MySQL root auth failed. Run: docker exec -it webserver-mysql mysql -uroot -proot" >&2
  exit 1
fi

if [[ "${RESET_DB:-0}" == "1" ]]; then
  ./scripts/reset_db.sh
fi

for i in {1..30}; do
  if docker exec webserver-mysql mysql -u"$DB_USER" -p"$DB_PASS" "$DB_NAME" \
      -e "SELECT COUNT(*) FROM problems;" >/dev/null 2>&1; then
    break
  fi
  sleep 1
done

if ! docker exec webserver-mysql mysql -u"$DB_USER" -p"$DB_PASS" "$DB_NAME" \
    -e "SELECT COUNT(*) FROM problems;" >/dev/null 2>&1; then
  echo "webserver database is not ready. Try: RESET_DB=1 ./start.sh" >&2
  exit 1
fi

docker rm -f oj_worker_1 >/dev/null 2>&1 || true
docker rm -f oj_worker_2 >/dev/null 2>&1 || true

docker run -d --name oj_worker_1 \
  --network none \
  --user "$(id -u):$(id -g)" \
  -e HOME=/tmp \
  --read-only \
  --pids-limit 128 \
  --cpus 1 \
  --memory 512m \
  --cap-drop ALL \
  --security-opt no-new-privileges \
  --tmpfs /tmp:rw,noexec,nosuid,size=64m \
  --tmpfs /var/tmp:rw,noexec,nosuid,size=64m \
  -v "$ROOT_DIR/oj_tasks:/oj/tasks" \
  gcc:12 sleep infinity

docker run -d --name oj_worker_2 \
  --network none \
  --user "$(id -u):$(id -g)" \
  -e HOME=/tmp \
  --read-only \
  --pids-limit 128 \
  --cpus 1 \
  --memory 512m \
  --cap-drop ALL \
  --security-opt no-new-privileges \
  --tmpfs /tmp:rw,noexec,nosuid,size=64m \
  --tmpfs /var/tmp:rw,noexec,nosuid,size=64m \
  -v "$ROOT_DIR/oj_tasks:/oj/tasks" \
  gcc:12 sleep infinity

export OJ_DOCKER_CONTAINERS=oj_worker_1,oj_worker_2

cmake -S . -B build-cmake
cmake --build build-cmake -j

stop_existing_server

./build-cmake/server &
SERVER_PID=$!
sleep 1

if ! kill -0 "$SERVER_PID" >/dev/null 2>&1; then
  wait "$SERVER_PID" >/dev/null 2>&1 || true
  echo "server failed to start. Recent log:" >&2
  find log -type f -name '*.log' -print 2>/dev/null | sort | tail -1 | xargs -r tail -40 >&2
  exit 1
fi

./build-cmake/oj_client --user demo --problem 2 || true

wait $SERVER_PID
