// The bridge loop: claim scenes from the queue, answer each companion in order, keep
// personalities, compact long histories, and stay within a daily budget.
import * as P from "./prompt.mjs";

export class Budget {
    constructor({ tokens, cost }, now = () => new Date()) {
        this.limits = { tokens, cost };
        this.now = now;
        this.day = "";
        this.used = { tokens: 0, cost: 0 };
    }
    roll() {
        const day = this.now().toDateString();
        if (day !== this.day) {
            this.day = day;
            this.used = { tokens: 0, cost: 0 };
        }
    }
    allow() {
        this.roll();
        return (!this.limits.tokens || this.used.tokens < this.limits.tokens) && (!this.limits.cost || this.used.cost < this.limits.cost);
    }
    add(usage) {
        this.roll();
        this.used.tokens += (usage?.input ?? 0) + (usage?.cacheRead ?? 0) + (usage?.cacheWrite ?? 0) + (usage?.output ?? 0);
        this.used.cost += usage?.cost?.total ?? 0;
    }
}

export function promptTokens(usage) {
    return (usage?.input ?? 0) + (usage?.cacheRead ?? 0) + (usage?.cacheWrite ?? 0);
}

function parseContext(text) {
    try {
        const value = JSON.parse(text);
        return value && typeof value === "object" ? value : {};
    } catch {
        return {};
    }
}

export function createBridge({ store, model, config, log = () => {}, random = Math.random, now = () => new Date() }) {
    const busy = new Set(); // binding keys with a scene or compaction in progress
    const running = new Set();
    const budget = new Budget(config.budget, now);
    const key = (row) => `${row.generation}:${row.memory_epoch}`;

    async function call(system, user, maxTokens, reasoning) {
        if (!budget.allow()) throw Object.assign(new Error("daily budget reached"), { budget: true });
        const result = await model.complete(system, user, { maxTokens, timeoutMs: config.requestTimeoutMs, reasoning });
        budget.add(result.usage);
        return result;
    }

    async function persona(companion, bot) {
        const stored = await store.persona(bot);
        if (stored?.card) return stored.card;
        const seed = P.drawSeed(random);
        try {
            // With thinking (it shares the token cap), cards keep to the era and come out clean, at about
            // 10 s and $0.001 once per character instead of 4 s without (staging, Dec 15).
            const result = await call("You write characters for a fantasy role-playing game.", P.personaPrompt(companion, seed), 4000);
            const card = result.text.trim();
            if (!card || result.stopReason === "length")
                log({ event: "persona-failed", bot, error: card ? "card cut off at the token cap" : "empty card", stop: result.stopReason });
            else {
                await store.savePersona(bot, card, P.seedText(seed));
                const saved = await store.persona(bot);
                log({ event: "persona", bot, seed: P.seedText(seed), tokens: promptTokens(result.usage), output: result.usage?.output ?? 0,
                    saved: !!saved });
                if (saved?.card) return saved.card;
                return card;
            }
        } catch (error) {
            log({ event: "persona-failed", bot, error: error.message });
        }
        return P.fallbackPersona(companion);
    }

    async function answer(row, sceneReplies) {
        const context = parseContext(row.context);
        const companion = context.companion ?? { name: "Companion", race: "", class: "" };
        const ownerName = context.owner?.name ?? "your companion";
        const ownerGuid = await store.owner(row.generation, row.memory_epoch);
        if (ownerGuid === null) return null; // released or forgotten
        const card = await persona(companion, row.bot_guid);
        const history = await store.history(row.generation, row.memory_epoch);
        const speaker = { guid: row.speaker_guid };
        const items = P.timeline(history, speaker);
        const ownerSpeaking = !!row.owner_speaking;
        const system = P.systemPrompt({ companion, owner: ownerName, persona: card, summary: history.summary, items, ownerSpeaking });
        const user = P.userPrompt({ row, context, items, sceneReplies, ownerName });
        const started = Date.now();
        const result = await call(system, user, 1000);
        // Cut off at the token cap: keep whole sentences only.
        const reply = P.tidyReply(result.stopReason === "length" ? P.wholeSentences(result.text) : result.text);
        const tokens = promptTokens(result.usage);
        log({ event: "reply", scene: String(row.scene), seq: row.seq, ms: Date.now() - started, tokens, output: result.usage?.output ?? 0,
            ...(result.stopReason && result.stopReason !== "stop" ? { stop: result.stopReason } : {}),
            cacheRead: result.usage?.cacheRead ?? 0, cost: result.usage?.cost?.total ?? 0, chars: reply.length,
            ...(config.debugText ? { text: row.text, reply } : {}) });
        return { reply, tokens, ownerGuid, companion, ownerName };
    }

    async function compact(row, answered) {
        const history = await store.history(row.generation, row.memory_epoch);
        // Strangers' whispers are never folded into the summary; they are dropped with the rows they sit between.
        const items = P.timeline(history, { guid: answered.ownerGuid });
        const { fold } = P.splitForCompaction(items, config.keepTokens);
        if (!fold.length) return;
        const prompt = P.summaryPrompt({ companion: answered.companion, owner: answered.ownerName, summary: history.summary, items: fold });
        const result = await call("You keep a character's memories for a fantasy role-playing game.", prompt, 12000);
        if (result.stopReason === "length") {
            log({ event: "compact-failed", generation: String(row.generation), reason: "summary cut off at the token cap" });
            return;
        }
        const summary = P.parseSummary(result.text);
        if (!summary) {
            log({ event: "compact-failed", generation: String(row.generation), reason: "unreadable summary" });
            return;
        }
        const journalId = Math.max(0, ...fold.filter((i) => i.type === "journal").map((i) => Number(i.id)));
        const lineId = Math.max(0, ...fold.filter((i) => i.type === "line").map((i) => Number(i.id)));
        const done = await store.compact(row.generation, row.memory_epoch, summary, journalId, lineId);
        log({ event: "compact", generation: String(row.generation), folded: fold.length, kept: items.length - fold.length, done,
            tokens: promptTokens(result.usage) });
    }

    async function scene(rows) {
        const replies = [];
        const compactions = [];
        for (const row of rows) {
            try {
                const answered = await answer(row, replies);
                if (!answered || !answered.reply) {
                    await store.decline(row.id);
                    continue;
                }
                const kept = await store.reply(row.id, answered.reply, answered.tokens);
                if (!kept) continue; // the world gave up on it, or the binding changed
                replies.push({ name: answered.companion.name, reply: answered.reply });
                if (answered.tokens >= config.compactTokens) compactions.push([row, answered]);
            } catch (error) {
                log({ event: "failed", scene: String(row.scene), seq: row.seq, error: error.message, budget: !!error.budget });
                await store.decline(row.id).catch(() => {});
            }
        }
        for (const [row, answered] of compactions) {
            try {
                await compact(row, answered);
            } catch (error) {
                log({ event: "compact-failed", generation: String(row.generation), error: error.message });
            }
        }
    }

    // One pass: start scenes whose bindings are free, up to the concurrency limit.
    async function poll() {
        if (running.size >= config.concurrency) return 0;
        const pending = await store.pending(64);
        const scenes = new Map();
        for (const row of pending) {
            if (!scenes.has(String(row.scene))) scenes.set(String(row.scene), []);
            scenes.get(String(row.scene)).push(row);
        }
        let started = 0;
        for (const [id, members] of scenes) {
            if (running.size >= config.concurrency) break;
            const keys = members.map(key);
            if (keys.some((k) => busy.has(k))) continue; // per binding, strictly in order
            keys.forEach((k) => busy.add(k));
            const task = (async () => {
                try {
                    const rows = await store.claim(id);
                    if (rows.length) await scene(rows);
                } finally {
                    keys.forEach((k) => busy.delete(k));
                }
            })().catch((error) => log({ event: "scene-failed", scene: id, error: error.message }));
            running.add(task);
            task.finally(() => running.delete(task));
            started++;
        }
        return started;
    }

    return { poll, budget, idle: () => Promise.allSettled([...running]), running };
}
