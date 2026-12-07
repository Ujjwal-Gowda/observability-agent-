import dotenv from "dotenv";
import express, { type NextFunction, type Request, type Response } from "express";
import { timingSafeEqual } from "node:crypto";
import { readFileSync } from "node:fs";
import https from "node:https";
import path from "node:path";
import { closeDB, getLatestMetrics, getLogs, initDB, isValidBatch, saveBatch } from "./db.ts";

dotenv.config({ path: "../.env" });

const PORT = Number(process.env.RECEIVER_PORT ?? 8443);
const HOST = process.env.RECEIVER_HOST ?? "127.0.0.1";
const TLS_CERT_FILE = process.env.TLS_CERT_FILE ?? "../certs/cert.pem";
const TLS_KEY_FILE = process.env.TLS_KEY_FILE ?? "../certs/key.pem";
const EXPECTED_TOKEN = process.env.AGENT_TOKEN ?? "";

if (!EXPECTED_TOKEN) {
    console.error("[receiver] ERROR: AGENT_TOKEN environment variable must be set");
    process.exit(1);
}

const app = express();
app.use(express.static(path.resolve("public")));
app.use(express.json({ limit: "1mb" }));

function requireAuth(req: Request, res: Response, next: NextFunction): void {
    const header = req.headers.authorization ?? "";
    const token = header.startsWith("Bearer ") ? header.slice(7) : "";
    const providedToken = Buffer.from(token);
    const expectedToken = Buffer.from(EXPECTED_TOKEN);

    if (providedToken.length !== expectedToken.length || !timingSafeEqual(providedToken, expectedToken)) {
        res.status(401).json({ error: "unauthorized" });
        return;
    }
    next();
}

app.get("/health", (_req, res) => {
    res.json({ status: "ok" });
});

app.post("/ingest", requireAuth, async (req, res) => {
    if (!isValidBatch(req.body)) {
        res.status(400).json({ error: "invalid batch payload" });
        return;
    }

    try {
        const result = await saveBatch(req.body);
        console.log(`[receiver] batch=${req.body.batch_id} host=${req.body.hostname} events=${req.body.events.length} dup=${result.duplicate}`);
        res.json({ status: "ok", ...result });
    } catch (err) {
        console.error("[receiver] db error:", err);
        res.status(500).json({ error: "database error" });
    }
});

app.get("/api/logs", requireAuth, async (req, res) => {
    try {
        const logs = await getLogs({
            host: req.query.host as string | undefined,
            since: req.query.since as string | undefined,
            until: req.query.until as string | undefined,
            search: req.query.search as string | undefined,
            limit: req.query.limit ? Number(req.query.limit) : 50,
        });
        res.json({ count: logs.length, logs });
    } catch (err) {
        console.error("[receiver] query error:", err);
        res.status(500).json({ error: "database error" });
    }
});

app.get("/api/metrics/latest", requireAuth, async (req, res) => {
    try {
        const latest = await getLatestMetrics(req.query.host as string | undefined);
        if (!latest) {
            res.status(404).json({ error: "no metrics found" });
            return;
        }
        res.json(latest);
    } catch (err) {
        console.error("[receiver] query error:", err);
        res.status(500).json({ error: "database error" });
    }
});

async function start(): Promise<void> {
    await initDB();

    const server = https.createServer(
        {
            cert: readFileSync(TLS_CERT_FILE),
            key: readFileSync(TLS_KEY_FILE)
        },
        app
    );

    server.listen(PORT, HOST, () => {
        console.log(`[receiver] Listening on https://${HOST}:${PORT} (PostgreSQL)`);
    });

    const shutdown = () => {
        server.close(async () => {
            await closeDB();
            process.exit(0);
        });
    };
    process.on("SIGINT", shutdown);
    process.on("SIGTERM", shutdown);
}

start().catch((err) => {
    console.error("[receiver] failed to start:", err);
    process.exit(1);
});
