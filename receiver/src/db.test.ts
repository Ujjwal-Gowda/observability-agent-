import assert from "node:assert/strict";
import test from "node:test";
import { closeDB, getLatestMetrics, getLogs, initDB, isValidBatch, saveBatch, type TelemetryBatch } from "./db.ts";

test("isValidBatch validates payloads cleanly", () => {
  assert.equal(isValidBatch(null), false);
  assert.equal(isValidBatch({ batch_id: "1" }), false);
  assert.equal(
    isValidBatch({
      batch_id: "b-1",
      agent_id: "a-1",
      hostname: "h-1",
      events: [{ type: "log", timestamp: "2026-12-07T00:00:00Z", message: "hello" }],
    }),
    true
  );
});

test("PostgreSQL saves, deduplicates, and queries logs/metrics", { skip: !process.env.DATABASE_URL }, async () => {
  await initDB();

  try {
    const batchId = `test-batch-${Date.now()}`;
    const batch: TelemetryBatch = {
      batch_id: batchId,
      agent_id: "test-agent",
      hostname: "test-host-pg",
      events: [
        { type: "log", timestamp: "2026-12-07T10:00:00Z", file_path: "/var/log/app.log", message: "ERROR db down" },
        {
          type: "metric",
          timestamp: "2026-12-07T10:00:00Z",
          metrics: { cpu_percent: 22.5, mem_used_bytes: 1024, mem_total_bytes: 4096, disks: [], networks: [] },
        },
      ],
    };

    const first = await saveBatch(batch);
    assert.equal(first.duplicate, false);
    assert.equal(first.inserted, 2);

    const retry = await saveBatch(batch);
    assert.equal(retry.duplicate, true);
    assert.equal(retry.inserted, 0);

    const errs = await getLogs({ host: "test-host-pg", search: "ERROR" });
    assert.ok(errs.length >= 1);

    const latest = await getLatestMetrics("test-host-pg");
    assert.ok(latest);
    assert.equal(latest.cpu_percent, 22.5);
  } finally {
    await closeDB();
  }
});
