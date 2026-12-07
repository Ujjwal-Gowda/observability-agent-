# Design Document: Mini Observability Agent

## 1. Architecture & Data Flow

```text
+-----------------------------------+        HTTPS (TLS + Bearer Token)        +------------------------------+
|          Monitored Host           | ---------------------------------------> |        Receiver Server       |
|                                   |                                          |  Express + Zod + TypeScript  |
|  Logs (demo_logs/*.log)           |                  ACK 200                 |              |               |
|     └─► tailer.c (glob + fseek)   | <--------------------------------------- |              v               |
|           │                       |                                          |  SQLite (WAL mode)           |
|  /proc/* + statvfs()              |                                          |  - received_batches (dedup)  |
|     └─► metrics.c                 |                                          |  - logs                      |
|           │                       |                                          |  - metrics                   |
|           ▼                       |                                          +--------------+---------------+
|  EventQueue -> shipper.c (cJSON)  |                                                         |
|     ├─► online: libcurl POST      |                                                         v
|     └─► offline: state/buffer/    |                                          Query CLI (query.ts) &         |
|  checkpoints.json (atomic write)  |                                          Web Dashboard (public/)        |
+-----------------------------------+
```

### End-to-End Flow
1. **Collection:** Every 1 second, `tailer_poll()` expands `log_globs`, detects rename or `copytruncate` rotation via `stat()`, reads complete `\n`-terminated lines from the saved byte offset, and pushes log `Event`s into `EventQueue`. Every `metrics_interval_sec`, `collect_host_metrics()` reads `/proc/stat`, `/proc/meminfo`, `/proc/mounts` + `statvfs()`, and `/proc/net/dev` and pushes a metric `Event` into the same queue.
2. **Batching & Shipping:** When `EventQueue` reaches `batch_max_events`, `MAX_QUEUED_EVENTS` (1000), or `batch_max_wait_sec`, `flush_queue()` serializes the batch with `cJSON` (assigning a unique `batch_id`) and sends it via `libcurl` over HTTPS with `Authorization: Bearer <AGENT_TOKEN>`.
3. **Reliability & Checkpoints:** If sending fails (`-1` or `5xx`), `ship_with_retry()` retries with exponential backoff + jitter (`500ms * 2^attempt`, capped at `10s`). If still unreachable, `buffer_save()` writes the batch to `state/buffer/*.json` (up to `buffer_max_bytes`). Log checkpoints (`state/checkpoints.json`) are written atomically (`tmp` -> `rename`) only after a batch is ACKed or durably buffered. On `SIGINT`/`SIGTERM`, pending events flush cleanly.
4. **Ingestion & Querying:** The Express receiver verifies the Bearer token with `timingSafeEqual`, validates the payload with Zod (`1 MB` body limit), and writes inside a SQLite transaction that checks `received_batches(batch_id)` first to ignore duplicate retries.

---

## 2. Key Design Decisions & Trade-offs

| Decision | Choice | Why & Trade-off |
| :--- | :--- | :--- |
| **Agent Language** | **C11** (`libcurl` + `cJSON`) | Small binary and minimal memory footprint (~13 MB RSS observed), direct Linux `/proc` & `stat` access. Trade-off: manual memory management and currently Linux-focused. |
| **Receiver Language** | **TypeScript** (`Express` + `pg`) | Fast development, plain async functions, readable API & dashboard layer. |
| **Database** | **PostgreSQL** (`pg`, Neon cloud or Docker) | Supports multiple concurrent writers/receivers, ACID `ON CONFLICT (batch_id) DO NOTHING` deduplication, `JSONB` for disks/networks, and indexes on `(hostname, timestamp)`. Trade-off: requires `DATABASE_URL` (unlike SQLite); at extreme log volumes, time-partitioned tables or ClickHouse would compress better. |
| **File Watching** | **1s Polling (`stat` + `glob`)** vs `inotify` | Simple, handles newly created glob files and both rename/`copytruncate` rotations uniformly. Trade-off: up to 1s latency vs instant `inotify` wakeups. |
| **Checkpointing vs Offline Buffer** | Advance checkpoint once ACKed **or** durably saved to `state/buffer/` | Prevents losing lines if a log rotates while the receiver is offline for minutes, while keeping `buffer_max_bytes` bounded. |
| **TLS & Auth** | Self-signed cert (`certs/cert.pem`) + Bearer `AGENT_TOKEN` via env | Zero hardcoded secrets; `libcurl` validates the cert against `tls_ca_file`. In production, server certs would be issued by a real/internal CA (e.g., Let's Encrypt or Vault PKI) and optionally use **mTLS** per agent. |

---

## 3. Known Limitations & Next Steps

### Limitations
- **Linux-only agent:** Metrics (`metrics.c`) and tailing (`glob`, `stat`, `scandir`) target Linux; Windows/macOS support was omitted to keep the codebase minimal and straightforward.
- **No log retention / rotation on SQLite:** Old rows stay in `data/observability.db` until deleted manually.
- **Single shared `AGENT_TOKEN`:** Demo uses one token in `.env`; multi-host production needs per-agent tokens or mTLS client certs.

### Next Steps With More Time
1. **Cross-platform support:** Add `#ifdef _WIN32` / `#ifdef __APPLE__` metric collectors and directory/file-ID wrappers, plus a Windows Service wrapper.
2. **Production DB & retention:** Add SQLite FTS5 or migrate `db.ts` to PostgreSQL/ClickHouse with automatic retention cleanup.
3. **Compression & multi-line logs:** Gzip/zstd batch compression in `libcurl`/Express and stack-trace merging in `tailer.c`.
