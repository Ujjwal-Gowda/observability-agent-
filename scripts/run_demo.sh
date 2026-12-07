#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"

if [[ -f "$ROOT_DIR/.env" ]]; then
  set -a
  source "$ROOT_DIR/.env"
  set +a
fi

if [[ -z "${DATABASE_URL:-}" ]]; then
  echo "ERROR: DATABASE_URL is not set. Add your Neon PostgreSQL URL to $ROOT_DIR/.env"
  exit 1
fi

export AGENT_TOKEN="${AGENT_TOKEN:-demo-local-token-change-me}"
export RECEIVER_PORT="${RECEIVER_PORT:-8443}"
export RECEIVER_HOST="${RECEIVER_HOST:-127.0.0.1}"
export TLS_CERT_FILE="${TLS_CERT_FILE:-$ROOT_DIR/certs/cert.pem}"
export TLS_KEY_FILE="${TLS_KEY_FILE:-$ROOT_DIR/certs/key.pem}"

mkdir -p "$ROOT_DIR/demo_logs" "$ROOT_DIR/state/buffer"

if [[ ! -f "$TLS_CERT_FILE" || ! -f "$TLS_KEY_FILE" ]]; then
  "$ROOT_DIR/scripts/gen_certs.sh"
fi

echo "Building C agent..."
make -C "$ROOT_DIR/agent"

RECEIVER_PID=""
AGENT_PID=""
cleanup() {
  echo ""
  echo "Stopping demo processes..."
  [[ -n "$AGENT_PID" ]] && kill "$AGENT_PID" 2>/dev/null || true
  [[ -n "$RECEIVER_PID" ]] && kill "$RECEIVER_PID" 2>/dev/null || true
}
trap cleanup EXIT INT TERM

echo "Starting TypeScript Express Receiver on https://${RECEIVER_HOST}:${RECEIVER_PORT}..."
(cd "$ROOT_DIR/receiver" && npm start) &
RECEIVER_PID=$!
sleep 2

echo "Starting C Mini Agent (watching ./demo_logs/*.log)..."
(cd "$ROOT_DIR/agent" && ./mini-agent -config "$ROOT_DIR/agent.example.json") &
AGENT_PID=$!

echo ""
echo "Demo is live!"
echo "  Dashboard:     https://${RECEIVER_HOST}:${RECEIVER_PORT}/"
echo "  Token for UI:  ${AGENT_TOKEN}"
echo "  1) Append logs:  echo \"\$(date -Iseconds) ERROR sample failure\" >> $ROOT_DIR/demo_logs/app.log"
echo "  2) Query logs:   cd $ROOT_DIR/receiver && npm run query -- logs --search ERROR"
echo "  3) Query metrics: cd $ROOT_DIR/receiver && npm run query -- metrics"
echo ""
echo "Press Ctrl+C to stop."
wait
