import dotenv from "dotenv";
import { Pool } from "pg";

dotenv.config({ path: "../.env" });

export interface HostMetrics {
    cpu_percent: number;
    mem_used_bytes: number;
    mem_total_bytes: number;
    disks: Array<{ mount: string; used_bytes: number; total_bytes: number }>;
    networks: Array<{ interface: string; rx_bytes: number; tx_bytes: number }>;
}

export interface TelemetryEvent {
    type: "log" | "metric";
    timestamp: string;
    hostname?: string;
    agent_id?: string;
    file_path?: string;
    message?: string;
    metrics?: HostMetrics;
}

export interface TelemetryBatch {
    batch_id: string;
    agent_id: string;
    hostname: string;
    events: TelemetryEvent[];
}

let pool: Pool | null = null;

function getPool(): Pool {
    if (pool) return pool;

    const url = process.env.DATABASE_URL;
    if (!url) {
        throw new Error("DATABASE_URL is missing. Add your PostgreSQL URL to .env");
    }

    const useSSL = url.includes("neon.tech") || url.includes("sslmode=require");
    pool = new Pool({
        connectionString: url,
        ssl: useSSL ? { rejectUnauthorized: false } : undefined,
    });
    return pool;
}

export function isValidBatch(body: unknown): body is TelemetryBatch {
    if (!body || typeof body !== "object") return false;
    const b = body as Record<string, unknown>;

    if (typeof b.batch_id !== "string" || b.batch_id === "") return false;
    if (typeof b.agent_id !== "string" || b.agent_id === "") return false;
    if (typeof b.hostname !== "string" || b.hostname === "") return false;
    if (!Array.isArray(b.events) || b.events.length === 0) return false;

    for (const item of b.events) {
        if (!item || typeof item !== "object") return false;
        const ev = item as Record<string, unknown>;
        if (ev.type !== "log" && ev.type !== "metric") return false;
        if (typeof ev.timestamp !== "string" || ev.timestamp === "") return false;
        if (ev.type === "log" && typeof ev.message !== "string") return false;
        if (ev.type === "metric" && (!ev.metrics || typeof ev.metrics !== "object")) return false;
    }
    return true;
}

export async function initDB(): Promise<void> {

    const migrationUrl = process.env.DATABASE_URL_UNPOOLED || process.env.DATABASE_URL;
    if (!migrationUrl) {
        throw new Error("DATABASE_URL is missing. Add  Neon PostgreSQL URL to .env");
    }
    const useSSL = migrationUrl.includes("neon.tech") || migrationUrl.includes("sslmode=require");
    const migrationPool = new Pool({
        connectionString: migrationUrl,
        ssl: useSSL ? { rejectUnauthorized: false } : undefined,
    });

    try {
        await migrationPool.query(`
    CREATE TABLE IF NOT EXISTS received_batches (
      batch_id TEXT PRIMARY KEY,
      agent_id TEXT NOT NULL,
      hostname TEXT NOT NULL,
      received_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
    );

    CREATE TABLE IF NOT EXISTS logs (
      id SERIAL PRIMARY KEY,
      batch_id TEXT NOT NULL,
      timestamp TEXT NOT NULL,
      hostname TEXT NOT NULL,
      agent_id TEXT NOT NULL,
      file_path TEXT NOT NULL,
      message TEXT NOT NULL
    );
    CREATE INDEX IF NOT EXISTS idx_logs_host_ts ON logs(hostname, timestamp);

    CREATE TABLE IF NOT EXISTS metrics (
      id SERIAL PRIMARY KEY,
      batch_id TEXT NOT NULL,
      timestamp TEXT NOT NULL,
      hostname TEXT NOT NULL,
      agent_id TEXT NOT NULL,
      cpu_percent DOUBLE PRECISION NOT NULL,
      mem_used_bytes BIGINT NOT NULL,
      mem_total_bytes BIGINT NOT NULL,
      disks_json JSONB NOT NULL,
      networks_json JSONB NOT NULL
    );
    CREATE INDEX IF NOT EXISTS idx_metrics_host_ts ON metrics(hostname, timestamp);
  `);
    } finally {
        await migrationPool.end();
    }
}

export async function saveBatch(batch: TelemetryBatch): Promise<{ duplicate: boolean; inserted: number }> {
    const client = await getPool().connect();
    try {
        await client.query("BEGIN");

        const check = await client.query(
            "INSERT INTO received_batches (batch_id, agent_id, hostname) VALUES ($1, $2, $3) ON CONFLICT (batch_id) DO NOTHING RETURNING batch_id",
            [batch.batch_id, batch.agent_id, batch.hostname]
        );

        if (check.rowCount === 0) {
            await client.query("COMMIT");
            return { duplicate: true, inserted: 0 };
        }

        let inserted = 0;
        for (const ev of batch.events) {
            const host = ev.hostname || batch.hostname;
            const agent = ev.agent_id || batch.agent_id;

            if (ev.type === "log") {
                await client.query(
                    "INSERT INTO logs (batch_id, timestamp, hostname, agent_id, file_path, message) VALUES ($1, $2, $3, $4, $5, $6)",
                    [batch.batch_id, ev.timestamp, host, agent, ev.file_path ?? "", ev.message ?? ""]
                );
                inserted++;
            } else if (ev.type === "metric" && ev.metrics) {
                await client.query(
                    `INSERT INTO metrics (batch_id, timestamp, hostname, agent_id, cpu_percent, mem_used_bytes, mem_total_bytes, disks_json, networks_json)
           VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9)`,
                    [
                        batch.batch_id,
                        ev.timestamp,
                        host,
                        agent,
                        ev.metrics.cpu_percent,
                        Math.round(ev.metrics.mem_used_bytes),
                        Math.round(ev.metrics.mem_total_bytes),
                        JSON.stringify(ev.metrics.disks ?? []),
                        JSON.stringify(ev.metrics.networks ?? []),
                    ]
                );
                inserted++;
            }
        }

        await client.query("COMMIT");
        return { duplicate: false, inserted };
    } catch (err) {
        await client.query("ROLLBACK");
        throw err;
    } finally {
        client.release();
    }
}

export async function getLogs(opts: {
    host?: string;
    since?: string;
    until?: string;
    search?: string;
    limit?: number;
}) {
    const conditions: Array<string> = [];
    const values: Array<string | number> = [];

    if (opts.host) {
        values.push(opts.host);
        conditions.push(`hostname = $${values.length}`);
    }
    if (opts.since) {
        values.push(opts.since);
        conditions.push(`timestamp >= $${values.length}`);
    }
    if (opts.until) {
        values.push(opts.until);
        conditions.push(`timestamp <= $${values.length}`);
    }
    if (opts.search) {
        values.push(`%${opts.search}%`);
        conditions.push(`message ILIKE $${values.length}`);
    }

    const whereClause = conditions.length > 0 ? `WHERE ${conditions.join(" AND ")}` : "";
    const limit = Math.min(Math.max(opts.limit ?? 50, 1), 500);
    values.push(limit);

    const sql = `
    SELECT id, timestamp, hostname, agent_id, file_path, message
    FROM logs
    ${whereClause}
    ORDER BY timestamp DESC, id DESC
    LIMIT $${values.length}
  `;
    const res = await getPool().query(sql, values);
    return res.rows;
}

export async function getLatestMetrics(host?: string) {
    const cols = "timestamp, hostname, agent_id, cpu_percent, mem_used_bytes, mem_total_bytes, disks_json, networks_json";
    const sql = host
        ? `SELECT ${cols} FROM metrics WHERE hostname = $1 ORDER BY timestamp DESC, id DESC LIMIT 1`
        : `SELECT ${cols} FROM metrics ORDER BY timestamp DESC, id DESC LIMIT 1`;
    const res = host
        ? await getPool().query(sql, [host])
        : await getPool().query(sql);

    const row = res.rows[0];
    if (!row) return null;

    return {
        timestamp: row.timestamp,
        hostname: row.hostname,
        agent_id: row.agent_id,
        cpu_percent: Number(row.cpu_percent),
        mem_used_bytes: Number(row.mem_used_bytes),
        mem_total_bytes: Number(row.mem_total_bytes),
        disks: row.disks_json,
        networks: row.networks_json,
    };
}

export async function closeDB(): Promise<void> {
    if (pool) {
        await pool.end();
        pool = null;
    }
}
