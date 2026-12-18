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

// Web lookups per owner per hour.
export class WebLimit {
    constructor(hourly, clock = () => Date.now()) {
        this.hourly = hourly;
        this.clock = clock;
        this.used = new Map();
    }
    recent(owner) {
        const since = this.clock() - 3600000;
        const times = (this.used.get(String(owner)) ?? []).filter((t) => t > since);
        this.used.set(String(owner), times);
        return times;
    }
    allow(owner) {
        return this.recent(owner).length < this.hourly;
    }
    note(owner) {
        this.recent(owner).push(this.clock());
    }
}

export function createBridge({ store, model, config, web = null, log = () => {}, random = Math.random, now = () => new Date(),
    clock = () => Date.now() }) {
    const busy = new Set(); // binding keys with a scene or compaction in progress
    const running = new Set();
    const budget = new Budget(config.budget, now);
    const lookups = { enabled: false, timeoutMs: 4000, rounds: 3, ...(config.lookups ?? {}) };
    const webConfig = { enabled: false, hourly: 0, minRemainingMs: 9000, timeoutMs: 12000, ...(config.web ?? {}) };
    const webLimit = new WebLimit(webConfig.hourly, clock);
    const key = (row) => `${row.generation}:${row.memory_epoch}`;

    async function call(system, input, maxTokens, reasoning, extra = {}) {
        if (!budget.allow()) throw Object.assign(new Error("daily budget reached"), { budget: true });
        const result = await model.complete(system, input, { maxTokens, timeoutMs: config.requestTimeoutMs, reasoning, ...extra });
        budget.add(result.usage);
        return result;
    }

    // Tools for this answer: realm lookups when the world offers them for the owner, then web search.
    function toolsFor(row, context, ownerGuid, ownerName) {
        if (!row.owner_speaking || !lookups.enabled || context.lookups !== true) return [];
        const tools = [P.realmTool(ownerName)];
        if (context.actions === true) tools.push(P.actionTool(ownerName));
        if (web && webConfig.enabled && webLimit.allow(ownerGuid)) tools.push(P.WEB_TOOL);
        return tools;
    }

    async function useTool(request, row, ownerGuid, deadline, looked) {
        const args = request.arguments ?? {};
        const started = clock();
        if (request.name === "realm_lookup") {
            const about = String(args.about ?? "");
            const name = String(args.name ?? "").replace(/[\u0000-\u001f|]/g, " ").trim().slice(0, 100);
            if (!P.LOOKUP_KINDS.includes(about)) return "Unknown kind of lookup.";
            const wait = Math.min(lookups.timeoutMs, deadline - clock() - 2000);
            const found = wait > 0 ? await store.lookup(row.id, about, name, wait) : null;
            looked.push(about);
            log({ event: "lookup", scene: String(row.scene), seq: row.seq, about, ms: clock() - started,
                state: found ? found.state : "timeout", chars: found?.result?.length ?? 0,
                ...(config.debugText ? { name, result: found?.result } : {}) });
            return found ? found.result || "Nothing found." : "The realm's data did not answer in time.";
        }
        if (request.name === "companion_action") {
            const action = String(args.action ?? "");
            const target = String(args.target ?? "").replace(/[\u0000-\u001f|]/g, " ").trim().slice(0, 100);
            if (action === "cannot") {
                looked.push("cannot");
                log({ event: "declined", scene: String(row.scene), seq: row.seq, asked: target.slice(0, 60) });
                return P.CANNOT;
            }
            const kind = P.actionKind(action, args.confirm === true);
            if (!kind) return "Unknown action.";
            if (P.actionNeedsTarget(action) && !target) return "Say what: the specialization, item or slot.";
            const wait = Math.min(lookups.timeoutMs, deadline - clock() - 2000);
            const found = wait > 0 ? await store.lookup(row.id, kind, target, wait) : null;
            looked.push(kind);
            log({ event: "action", scene: String(row.scene), seq: row.seq, kind, ms: clock() - started,
                state: found ? found.state : "timeout", ...(config.debugText ? { target, result: found?.result } : {}) });
            return found ? found.result || "Nothing happened." : "No answer in time; nothing was done.";
        }
        if (request.name === "web_lookup") {
            const query = String(args.query ?? "").replace(/\s+/g, " ").trim().slice(0, 200);
            const wait = Math.min(webConfig.timeoutMs, deadline - clock() - 2500);
            if (!web || !query || wait < 1000 || !webLimit.allow(ownerGuid)) return "No time to find out more; answer from what you know.";
            if (!budget.allow()) throw Object.assign(new Error("daily budget reached"), { budget: true });
            webLimit.note(ownerGuid);
            looked.push("web");
            try {
                const found = await web.lookup(query, { signal: AbortSignal.timeout(wait) });
                budget.add(found.usage);
                log({ event: "web", scene: String(row.scene), seq: row.seq, ms: clock() - started, searches: found.searches,
                    cost: found.usage.cost.total, ...(config.debugText ? { query, note: found.note } : {}) });
                return found.note;
            } catch (error) {
                log({ event: "web-failed", scene: String(row.scene), seq: row.seq, ms: clock() - started, error: error.message });
                return "Could not find out; answer from what you know.";
            }
        }
        return "Unknown tool.";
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

    async function answer(row, sceneReplies, claimedAt) {
        const context = parseContext(row.context);
        // The world's own limit for this answer counts from when the scene was queued (about when it was claimed).
        const within = Number(context.within) || 0;
        const deadline = within ? claimedAt + within - 1500 : clock() + (config.answerMs ?? 17000);
        const companion = context.companion ?? { name: "Companion", race: "", class: "" };
        const ownerName = context.owner?.name ?? "your companion";
        const ownerGuid = await store.owner(row.generation, row.memory_epoch);
        if (ownerGuid === null) return null; // released or forgotten
        const card = await persona(companion, row.bot_guid);
        const history = await store.history(row.generation, row.memory_epoch);
        const speaker = { guid: row.speaker_guid };
        const items = P.timeline(history, speaker);
        const ownerSpeaking = !!row.owner_speaking;
        const tools = toolsFor(row, context, ownerGuid, ownerName);
        const rules = tools.length ? P.lookupRules({ owner: ownerName, web: tools.some((t) => t.name === "web_lookup") }) : "";
        const acting = tools.some((t) => t.name === "companion_action") ? P.actionRules({ owner: ownerName }) : "";
        const system = P.systemPrompt({ companion, owner: ownerName, persona: card, summary: history.summary, items, ownerSpeaking,
            lookups: rules, actions: acting });
        const user = P.userPrompt({ row, context, items, sceneReplies, ownerName });
        const started = clock();
        const looked = [];
        let unused = null;
        let retried = false;
        let input = user;
        let first = null;
        let result;
        let cost = 0;
        const everOffered = new Set();
        for (let round = 0; ; round++) {
            const remaining = deadline - clock();
            if (remaining < 1000) throw new Error("no time left to answer");
            // The web only while there is time for it; no tools after the last round. Tools offered once stay
            // defined (the conversation refers to them), but are not offered again.
            const offered = round < lookups.rounds ? tools.filter((t) => t.name !== "web_lookup" || remaining >= webConfig.minRemainingMs) : [];
            offered.forEach((t) => everOffered.add(t.name));
            const defined = tools.filter((t) => everOffered.has(t.name));
            const extra = defined.length ? { tools: defined, toolChoice: offered.length ? "auto" : "none" } : {};
            result = await call(system, input, 1000, undefined, { ...extra, timeoutMs: Math.min(config.requestTimeoutMs, remaining) });
            first ??= result;
            cost += result.usage?.cost?.total ?? 0;
            const requests = result.toolCalls ?? [];
            if (!requests.length || !offered.length) break;
            const messages = typeof input === "string" ? [{ role: "user", content: input, timestamp: Date.now() }] : [...input];
            messages.push(result.message);
            for (const request of requests) {
                const usable = offered.some((t) => t.name === request.name);
                if (!usable) unused = [...(unused ?? []), request.name];
                messages.push({ role: "toolResult", toolCallId: request.id, toolName: request.name, isError: false, timestamp: Date.now(),
                    content: [{ type: "text", text: usable ? await useTool(request, row, ownerGuid, deadline, looked) :
                        "Not available now; answer from what you know." }] });
            }
            input = messages;
        }
        // An empty answer after looking things up: ask once more with the tools off.
        if (!result.text.trim() && deadline - clock() >= 1000) {
            const defined = tools.filter((t) => everOffered.has(t.name));
            const again = await call(system, input, 1000, undefined, { ...(defined.length ? { tools: defined, toolChoice: "none" } : {}),
                timeoutMs: Math.min(config.requestTimeoutMs, deadline - clock()) });
            cost += again.usage?.cost?.total ?? 0;
            retried = true;
            if (again.text.trim()) result = again;
        }
        // Cut off at the token cap: keep whole sentences only. Then spare the catchphrases.
        const recent = items.filter((i) => i.type === "line" && i.reply).slice(-4).map((i) => i.reply);
        const reply = P.dropExpressions(P.tidyReply(result.stopReason === "length" ? P.wholeSentences(result.text) : result.text),
            P.expressions(card), recent);
        // The history's size, for compaction: the first call, before any looked-up facts.
        const tokens = promptTokens(first.usage);
        log({ event: "reply", scene: String(row.scene), seq: row.seq, ms: clock() - started, tokens, output: result.usage?.output ?? 0,
            ...(result.stopReason && result.stopReason !== "stop" ? { stop: result.stopReason } : {}),
            cacheRead: first.usage?.cacheRead ?? 0, cost, chars: reply.length, ...(looked.length ? { looked } : {}),
            ...(unused ? { unused } : {}), ...(retried ? { retried } : {}),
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
        const claimedAt = clock();
        for (const row of rows) {
            try {
                const answered = await answer(row, replies, claimedAt);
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

    return { poll, budget, webLimit, idle: () => Promise.allSettled([...running]), running };
}
