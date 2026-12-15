#!/usr/bin/env node
// Companion chat bridge. Options:
//   --token-stdin   read a provider token from stdin and keep it in memory (staging; never written to disk)
//   --once          one poll, wait for the work it started, then exit (tests)
import { readFileSync } from "node:fs";

// No pi network lookups (catalogue, updates) before anything from pi is loaded.
process.env.PI_OFFLINE = "1";
const { createBridge } = await import("../src/bridge.mjs");
const { loadConfig } = await import("../src/config.mjs");
const { createModel } = await import("../src/model.mjs");
const { createStore } = await import("../src/store.mjs");
const { createWebSearch } = await import("../src/web.mjs");
const args = new Set(process.argv.slice(2));
const config = loadConfig();
const token = args.has("--token-stdin") ? readFileSync(0, "utf8").trim() : "";
const log = (entry) => process.stdout.write(`${JSON.stringify({ at: new Date().toISOString(), ...entry })}\n`);

const store = await createStore(config);
const model = await createModel(config, token);
const web = config.web.enabled ? createWebSearch({ model, config }) : null;
const bridge = createBridge({ store, model, config, web, log });
log({ event: "start", model: `${config.provider}/${config.model}`, reasoning: config.reasoning, concurrency: config.concurrency,
    compactTokens: config.compactTokens, lookups: config.lookups.enabled, web: !!web, webHourly: config.web.hourly });

let stopping = false;
const stop = () => { stopping = true; };
process.on("SIGTERM", stop);
process.on("SIGINT", stop);
do {
    try {
        await bridge.poll();
    } catch (error) {
        log({ event: "poll-failed", error: error.message });
    }
    if (args.has("--once")) break;
    await new Promise((resolve) => setTimeout(resolve, config.pollMs));
} while (!stopping);
await bridge.idle();
await model.settle();
await store.close();
log({ event: "stop", tokens: bridge.budget.used.tokens, cost: bridge.budget.used.cost });
