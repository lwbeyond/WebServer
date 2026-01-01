#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

if ! docker ps --format '{{.Names}}' | grep -q '^webserver-mysql$'; then
  echo "mysql container is not running. Start with ./start.sh first." >&2
  exit 1
fi

if ! docker exec webserver-mysql mysqladmin ping -uroot -proot --silent >/dev/null 2>&1; then
  echo "MySQL root auth failed. Run: docker exec -it webserver-mysql mysql -uroot -proot" >&2
  exit 1
fi

docker exec webserver-mysql mysql -uroot -proot -e "DROP DATABASE IF EXISTS webserver; CREATE DATABASE webserver;"

docker exec webserver-mysql mysql -uroot -proot -e \
  "CREATE USER IF NOT EXISTS 'webserver'@'%' IDENTIFIED BY 'webserver'; \
  ALTER USER 'webserver'@'%' IDENTIFIED WITH mysql_native_password BY 'webserver'; \
  GRANT ALL PRIVILEGES ON webserver.* TO 'webserver'@'%'; \
  FLUSH PRIVILEGES;"

docker exec webserver-mysql sh -c "mysql -uroot -proot webserver < /docker-entrypoint-initdb.d/schema.sql"
docker exec webserver-mysql sh -c "mysql -uroot -proot webserver < /docker-entrypoint-initdb.d/seed.sql"

echo "Database reset complete."
