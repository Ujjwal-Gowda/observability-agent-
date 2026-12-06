import dotenv from "dotenv";
import { Pool } from "pg";

dotenv.config({ path: "../.env" });

const pool = new Pool({ connectionString: process.env.DATABASE_URL });

export async function initDB(): Promise<void> {
  await pool.query(`
    CREATE TABLE IF NOT EXISTS logs (
      id SERIAL PRIMARY KEY, timestamp TEXT NOT NULL, hostname TEXT NOT NULL,
      agent_id TEXT NOT NULL, file_path TEXT NOT NULL, message TEXT NOT NULL
    );
    CREATE TABLE IF NOT EXISTS metrics (
      id SERIAL PRIMARY KEY, timestamp TEXT NOT NULL, hostname TEXT NOT NULL,
      agent_id TEXT NOT NULL, cpu_percent DOUBLE PRECISION NOT NULL,
      mem_used_bytes BIGINT NOT NULL, mem_total_bytes BIGINT NOT NULL,
      disks_json JSONB NOT NULL, networks_json JSONB NOT NULL
    );
  `);
}

export async function saveEvents(batch: { agent_id: string; hostname: string; events: Array<any> }) {
  for (const ev of batch.events) {
    if (ev.type === "log") {
      await pool.query(
        "INSERT INTO logs (timestamp, hostname, agent_id, file_path, message) VALUES ($1, $2, $3, $4, $5)",
        [ev.timestamp, ev.hostname || batch.hostname, ev.agent_id || batch.agent_id, ev.file_path ?? "", ev.message ?? ""]
      );
    } else if (ev.type === "metric" && ev.metrics) {
      await pool.query(
        "INSERT INTO metrics (timestamp, hostname, agent_id, cpu_percent, mem_used_bytes, mem_total_bytes, disks_json, networks_json) VALUES ($1, $2, $3, $4, $5, $6, $7, $8)",
        [ev.timestamp, ev.hostname || batch.hostname, ev.agent_id || batch.agent_id,
         ev.metrics.cpu_percent, Math.round(ev.metrics.mem_used_bytes), Math.round(ev.metrics.mem_total_bytes),
         JSON.stringify(ev.metrics.disks ?? []), JSON.stringify(ev.metrics.networks ?? [])]
      );
    }
  }
}

export async function getLogs(search?: string) {
  if (search) {
    const res = await pool.query("SELECT * FROM logs WHERE message ILIKE $1 ORDER BY id DESC LIMIT 50", [`%${search}%`]);
    return res.rows;
  }
  const res = await pool.query("SELECT * FROM logs ORDER BY id DESC LIMIT 50");
  return res.rows;
}

export async function getLatestMetrics() {
  const res = await pool.query("SELECT * FROM metrics ORDER BY id DESC LIMIT 1");
  return res.rows[0] ?? null;
}
