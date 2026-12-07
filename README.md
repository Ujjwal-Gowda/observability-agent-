# Mini Observability Agent (Linux C + TypeScript + PostgreSQL)

Lightweight Linux observability agent (**C11** + `libcurl` + `cJSON`) paired with an HTTPS receiver, **PostgreSQL (Neon)** storage, CLI query tool, and minimal web dashboard (**TypeScript** + `Express` + `pg`).

---

## 1. Setup

Prerequisites: `gcc`, `make`, `libcurl4-openssl-dev`, `node` (>=20), `openssl`.

```bash
cd /home/ujjwal/mini-observability-agent-git
cp .env.example .env
# Edit .env:
#   AGENT_TOKEN=$(openssl rand -hex 32)
#   DATABASE_URL=<paste your Neon PostgreSQL connection string>
./scripts/gen_certs.sh
npm --prefix receiver install
```

---

## 2. Running the System

### Option A: One-command local run

```bash
cd /home/ujjwal/mini-observability-agent-git
./scripts/run_demo.sh
```

### Option B: Run manually in two terminals

> **Why `set -a && source .env && set +a`?**
> `source .env` only sets variables inside the current shell; without exporting them, child processes like `./mini-agent` cannot read `AGENT_TOKEN` via `getenv()`. `set -a` turns on auto-export so every variable loaded from `.env` is inherited by child processes, and `set +a` turns auto-export back off afterward.

- **Terminal 1 (Receiver):**
  ```bash
  cd /home/ujjwal/mini-observability-agent-git
  set -a && source .env && set +a
  cd receiver && npm start
  ```

- **Terminal 2 (Agent):**
  ```bash
  cd /home/ujjwal/mini-observability-agent-git
  set -a && source .env && set +a
  mkdir -p demo_logs
  cd agent && make && ./mini-agent -config ../agent.example.json
  ```

### Option C: Docker Compose

```bash
cd /home/ujjwal/mini-observability-agent-git
mkdir -p demo_logs
docker compose up --build
```

Docker Compose runs only the agent and receiver containers. The receiver sends
database requests directly to Neon using `DATABASE_URL` from the root `.env`;
there is no local PostgreSQL container. Both `AGENT_TOKEN` and `DATABASE_URL`
must be filled in before starting Compose.

Then append test logs from another terminal:
```bash
echo "$(date -Iseconds) ERROR sample database timeout" >> demo_logs/app.log
```

## Reading the C Agent

The C program lives in `agent/src/`. Start with `main.c`: it loads the settings,
then repeats a simple cycle of reading log lines, collecting host metrics, and
sending a group of events to the receiver.

| File | What it does |
| :--- | :--- |
| `main.c` | Starts the agent and runs the collection/send loop. |
| `config.c` | Reads JSON settings and has shared helpers for files, time, and event memory. |
| `tailer.c` | Reads new complete lines from matching log files and remembers their positions. |
| `metrics.c` | Reads CPU, memory, disk, and network information from Linux. |
| `shipper.c` | Turns events into JSON, sends HTTPS requests, and saves batches when offline. |
| `agent.h` | Defines the structs and function declarations shared by the files. |

The main data path is:

```text
log files ─┐
           ├─> EventQueue ─> JSON batch ─> receiver
Linux data ┘                    └─> disk buffer if offline
```

Some C details that help when reading the code:

- `Config`, `Event`, and `EventQueue` are structs: named groups of related values.
- Functions that return `int` often use `0` for success and a negative value for failure. For shipping, `0` means delivered, a positive result means the receiver permanently rejected the batch, and a negative result means sending failed.
- A log event's `message` is separately allocated memory. The queue owns it and `free_events()` releases it after the batch is handled.
- The tailer tracks two positions. `read_offset` is where this run has read up to; `committed_offset` is the position saved to disk after the batch was sent or buffered. That way a restart can reread work that was not safely handled.
- `agent.h` is a useful index: it shows the main data structures and the functions each source file provides.

To build or run the C agent on its own:

```bash
cd agent
make
AGENT_TOKEN=your-token ./mini-agent -config ../agent.example.json
```

---

## 3. Configuration (`agent.example.json` & `.env`)

Never put secrets in `agent.example.json`—`AGENT_TOKEN` is loaded from `.env` / environment variables.

| Field | Purpose | Example |
| :--- | :--- | :--- |
| `agent_id` | Identifier attached to every event | `"laptop-agent-01"` |
| `receiver_url` | HTTPS `/ingest` endpoint | `"https://127.0.0.1:8443/ingest"` |
| `tls_ca_file` | CA/self-signed cert used by `libcurl` to verify TLS | `"../certs/cert.pem"` |
| `log_globs` | One or more log file paths or globs to tail | `["../demo_logs/*.log"]` |
| `poll_interval_ms` | Log polling interval | `1000` |
| `metrics_interval_sec` | Host metrics collection interval | `5` |
| `batch_max_events` | Flush batch once this many events accumulate | `20` |
| `batch_max_wait_sec` | Max seconds before flushing a non-empty batch | `3` |
| `checkpoint_file` | Atomic file storing last committed byte offsets | `"../state/checkpoints.json"` |
| `buffer_dir` | Directory for disk-buffered batches during outages | `"../state/buffer"` |
| `buffer_max_bytes` | Max disk buffer cap for backpressure | `5242880` |

---

## 4. Querying Data & Dashboard

- **Web Dashboard:** Open `https://127.0.0.1:8443/` (accept the self-signed cert warning), paste `AGENT_TOKEN`, and click **Connect**.
- **Query CLI:**
  ```bash
  cd /home/ujjwal/mini-observability-agent-git/receiver
  npm run query -- logs --search ERROR --limit 20
  npm run query -- logs --host debian --since 2026-12-06T00:00:00Z
  npm run query -- metrics
  ```

---

## 5. Running as a `systemd` Service (Linux)

A sample unit file is provided in `deploy/mini-agent.service` (configured for a non-root `mini-agent` user):
```bash
sudo cp agent/mini-agent /usr/local/bin/mini-agent
sudo mkdir -p /etc/mini-agent /var/lib/mini-agent
sudo cp agent.example.json /etc/mini-agent/agent.json
sudo cp deploy/mini-agent.service /etc/systemd/system/mini-agent.service
sudo systemctl daemon-reload && sudo systemctl enable --now mini-agent
```

---

## 6. Tests

```bash
cd /home/ujjwal/mini-observability-agent-git

# Build both the C agent and TypeScript receiver
npm run build

# C unit tests (tailing, checkpoints, rename & copytruncate rotation, buffer cap, backoff)
make -C agent test

# TypeScript typecheck & DB deduplication/query unit tests (runs against DATABASE_URL in .env)
set -a && source .env && set +a
npm --prefix receiver run typecheck && npm --prefix receiver test

# End-to-end no-data-loss test (stops receiver mid-run, verifies disk buffer drain)
./scripts/test_e2e.sh
```

---

## 7. AI Usage Note

- **Tools used:** Antigravity / Gemini AI coding assistant.
- **What it was used for:** Scaffolding the C agent modules (`tailer.c`, `metrics.c`, `shipper.c`), Express + SQLite receiver boilerplate, test scripts, Docker/systemd configs, and drafting `DESIGN.md`, code generation.
