#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
TMP_DIR="$(mktemp -d)"
export AGENT_TOKEN="test-secret-token-123"
export RECEIVER_PORT="18443"
export RECEIVER_HOST="127.0.0.1"
export TLS_CERT_FILE="$ROOT_DIR/certs/cert.pem"
export TLS_KEY_FILE="$ROOT_DIR/certs/key.pem"

RECEIVER_PID=""
AGENT_PID=""
PG_CONTAINER=""

cleanup() {
  [[ -n "$AGENT_PID" ]] && kill "$AGENT_PID" 2>/dev/null || true
  [[ -n "$RECEIVER_PID" ]] && kill "$RECEIVER_PID" 2>/dev/null || true
  [[ -n "$PG_CONTAINER" ]] && docker rm -f "$PG_CONTAINER" >/dev/null 2>&1 || true
  rm -rf "$TMP_DIR"
}
trap cleanup EXIT

if [[ -z "${DATABASE_URL:-}" ]]; then
  echo "[e2e] Starting temporary PostgreSQL container for test..."
  PG_CONTAINER="mini-obs-e2e-pg-$$"
  docker run -d --rm --name "$PG_CONTAINER" \
    -e POSTGRES_USER=obs -e POSTGRES_PASSWORD=obs -e POSTGRES_DB=observability \
    -p 55432:5432 postgres:16-alpine >/dev/null
  export DATABASE_URL="postgresql://obs:obs@127.0.0.1:55432/observability"
  for _ in {1..30}; do
    if docker exec "$PG_CONTAINER" pg_isready -U obs -d observability >/dev/null 2>&1; then
      break
    fi
    sleep 0.5
  done
fi

if [[ ! -f "$TLS_CERT_FILE" || ! -f "$TLS_KEY_FILE" ]]; then
  "$ROOT_DIR/scripts/gen_certs.sh"
fi

mkdir -p "$TMP_DIR/logs" "$TMP_DIR/buffer"
cat > "$TMP_DIR/agent.json" <<EOF
{
  "agent_id": "e2e-c-agent",
  "receiver_url": "https://127.0.0.1:${RECEIVER_PORT}/ingest",
  "tls_ca_file": "${TLS_CERT_FILE}",
  "log_globs": ["${TMP_DIR}/logs/*.log"],
  "poll_interval_ms": 1000,
  "metrics_interval_sec": 2,
  "batch_max_events": 5,
  "batch_max_wait_sec": 1,
  "checkpoint_file": "${TMP_DIR}/checkpoints.json",
  "buffer_dir": "${TMP_DIR}/buffer",
  "buffer_max_bytes": 1048576
}
EOF

echo "[e2e] Running DB unit tests against PostgreSQL..."
(cd "$ROOT_DIR/receiver" && npm test)

echo "[e2e] Building C agent binary..."
make -C "$ROOT_DIR/agent"

start_receiver() {
  (cd "$ROOT_DIR/receiver" && npx tsx src/server.ts > "$TMP_DIR/receiver.log" 2>&1) &
  RECEIVER_PID=$!
  for _ in {1..30}; do
    if curl -sk "https://127.0.0.1:${RECEIVER_PORT}/health" | grep -q '"ok"'; then
      return 0
    fi
    sleep 0.2
  done
  echo "[e2e] Receiver failed to start"
  cat "$TMP_DIR/receiver.log"
  exit 1
}

echo "[e2e] 1. Starting Express receiver & C agent..."
start_receiver
"$ROOT_DIR/agent/mini-agent" -config "$TMP_DIR/agent.json" > "$TMP_DIR/agent.log" 2>&1 &
AGENT_PID=$!

echo "[e2e] 2. Checking dashboard HTML and unauthenticated request rejection (expect 200 and 401)..."
DASH_CODE=$(curl -sk -o /dev/null -w "%{http_code}" "https://127.0.0.1:${RECEIVER_PORT}/")
if [[ "$DASH_CODE" != "200" ]]; then
  echo "[e2e] FAIL: expected 200 for dashboard /, got $DASH_CODE"
  exit 1
fi
HTTP_CODE=$(curl -sk -o /dev/null -w "%{http_code}" -X POST "https://127.0.0.1:${RECEIVER_PORT}/ingest" -H "Content-Type: application/json" -d '{}')
if [[ "$HTTP_CODE" != "401" ]]; then
  echo "[e2e] FAIL: expected 401 for unauthenticated POST, got $HTTP_CODE"
  exit 1
fi

TAG="e2e-$$"
echo "[e2e] 3. Writing 5 lines before receiver outage..."
for i in 1 2 3 4 5; do
  echo "${TAG}-before-$i" >> "$TMP_DIR/logs/app.log"
done
sleep 3

echo "[e2e] 4. Stopping receiver to simulate outage..."
kill "$RECEIVER_PID"
wait "$RECEIVER_PID" 2>/dev/null || true
RECEIVER_PID=""

echo "[e2e] 5. Writing 5 lines WHILE receiver is down (C agent buffers to disk)..."
for i in 1 2 3 4 5; do
  echo "${TAG}-during-$i" >> "$TMP_DIR/logs/app.log"
done
sleep 4

echo "[e2e] 6. Restarting receiver and waiting for C agent to drain disk buffer..."
start_receiver
sleep 5

echo "[e2e] 7. Querying PostgreSQL to verify all 10 lines + metrics arrived..."
LOG_OUTPUT=$(cd "$ROOT_DIR/receiver" && npx tsx src/query.ts logs --search "${TAG}-" --limit 50)
COUNT=$(echo "$LOG_OUTPUT" | node -e "const d = JSON.parse(require('fs').readFileSync(0,'utf8')); console.log(d.count);")

if [[ "$COUNT" != "10" ]]; then
  echo "[e2e] FAIL: expected 10 log lines in DB, got $COUNT"
  cat "$TMP_DIR/agent.log"
  cat "$TMP_DIR/receiver.log"
  exit 1
fi

METRICS_OUT=$(cd "$ROOT_DIR/receiver" && npx tsx src/query.ts metrics)
if ! echo "$METRICS_OUT" | grep -q "cpu_percent"; then
  echo "[e2e] FAIL: expected metrics in DB, got: $METRICS_OUT"
  exit 1
fi

echo "[e2e] PASS: All 10 log lines (including 5 written during outage) and host metrics verified in PostgreSQL!"
