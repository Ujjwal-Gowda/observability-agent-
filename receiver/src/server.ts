import dotenv from "dotenv";
import express from "express";
import { closeDB, getLatestMetrics, getLogs, initDB, isValidBatch, saveBatch } from "./db.ts";

dotenv.config({ path: "../.env" });

const PORT = Number(process.env.RECEIVER_PORT ?? 8443);
const HOST = process.env.RECEIVER_HOST ?? "127.0.0.1";
const app = express();
app.use(express.json({ limit: "1mb" }));

app.get("/health", (_req, res) => res.json({ status: "ok" }));

app.post("/ingest", async (req, res) => {
  if (!isValidBatch(req.body)) {
    res.status(400).json({ error: "invalid batch payload" });
    return;
  }
  const result = await saveBatch(req.body);
  res.json({ status: "ok", ...result });
});

app.get("/api/logs", async (req, res) => {
  const logs = await getLogs({
    host: req.query.host as string | undefined,
    since: req.query.since as string | undefined,
    until: req.query.until as string | undefined,
    search: req.query.search as string | undefined,
    limit: req.query.limit ? Number(req.query.limit) : 50,
  });
  res.json({ count: logs.length, logs });
});

app.get("/api/metrics/latest", async (req, res) => {
  const latest = await getLatestMetrics(req.query.host as string | undefined);
  if (!latest) {
    res.status(404).json({ error: "no metrics found" });
    return;
  }
  res.json(latest);
});

initDB().then(() => {
  const server = app.listen(PORT, HOST, () => console.log(`[receiver] HTTP listening on http://${HOST}:${PORT}`));
  const shutdown = () => server.close(async () => { await closeDB(); process.exit(0); });
  process.on("SIGINT", shutdown);
  process.on("SIGTERM", shutdown);
});
