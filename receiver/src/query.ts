import { Command } from "commander";
import { closeDB, getLatestMetrics, getLogs, initDB } from "./db.ts";

const program = new Command();

program
  .command("logs")
  .option("--host <host>", "Filter by hostname")
  .option("--since <iso>", "Start timestamp (ISO-8601)")
  .option("--until <iso>", "End timestamp (ISO-8601)")
  .option("--search <keyword>", "Keyword in log message")
  .option("--limit <n>", "Max rows", "50")
  .action(async (opts) => {
    await initDB();
    const logs = await getLogs({
      host: opts.host,
      since: opts.since,
      until: opts.until,
      search: opts.search,
      limit: Number(opts.limit),
    });
    await closeDB();
    console.log(JSON.stringify({ count: logs.length, logs }, null, 2));
  });

program
  .command("metrics")
  .option("--host <host>", "Filter by hostname")
  .action(async (opts) => {
    await initDB();
    const latest = await getLatestMetrics(opts.host);
    await closeDB();
    console.log(latest ? JSON.stringify(latest, null, 2) : "No metrics found.");
  });

program.parseAsync().catch(async (err) => {
  console.error(err);
  await closeDB();
  process.exit(1);
});
