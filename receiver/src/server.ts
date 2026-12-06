import express from "express";
import { getLatestMetrics, getLogs, initDB, saveEvents } from "./db.ts";

const PORT = Number(process.env.RECEIVER_PORT ?? 8443);
const app = express();
app.use(express.json());

app.get("/health", (_req, res) => res.json({ status: "ok" }));
app.post("/ingest", async (req, res) => {
  await saveEvents(req.body);
  res.json({ status: "ok" });
});
app.get("/api/logs", async (req, res) => {
  res.json({ logs: await getLogs(req.query.search as string | undefined) });
});
app.get("/api/metrics/latest", async (_req, res) => {
  res.json(await getLatestMetrics());
});

initDB().then(() => {
  app.listen(PORT, "127.0.0.1", () => console.log(`[receiver] HTTP listening on 127.0.0.1:${PORT}`));
});
