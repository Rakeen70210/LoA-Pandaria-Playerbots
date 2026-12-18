// node --test test/   (no database or network: fake store and fake model)
import assert from "node:assert/strict";
import { test } from "node:test";
import { Budget, createBridge, WebLimit } from "../src/bridge.mjs";
import * as P from "../src/prompt.mjs";
import { webCost } from "../src/web.mjs";

const context = (over = {}) => JSON.stringify({
    companion: { name: "Compabot", race: "Human", class: "Warrior", gender: "male", level: 40, health: 100, combat: false, alive: true, spec: "Protection", role: "tank" },
    owner: { name: "Compaowner", race: "Human", class: "Priest", level: 40, health: 90, combat: false, alive: true },
    speaker: "owner", channel: "whisper", audience: [], scene: { position: 0, names: ["Compabot"] },
    place: { zone: "Westfall", area: "Sentinel Hill" }, time: "Mon 15 Dec 2026 19:42", party: [], ...over,
});

function row(over = {}) {
    return { id: 1, scene: "100", seq: 0, generation: "7", memory_epoch: "1", bot_guid: 2616, speaker_guid: 2613, speaker_name: "Compaowner",
        owner_speaking: 1, channel: "whisper", private: 1, zone_id: 40, place: "Westfall", text: "how are you?", context: context(), state: 0, ...over };
}

function fakeStore({ rows = [], history = {}, personas = {}, owner = 2613 } = {}) {
    const state = { rows: rows.map((r) => ({ ...r })), personas: { ...personas }, replies: [], declined: [], compacted: [], owner, history };
    return {
        state,
        pending: async (limit) => state.rows.filter((r) => r.state === 0).slice(0, limit),
        claim: async (scene) => {
            const claimed = state.rows.filter((r) => String(r.scene) === String(scene) && r.state === 0);
            claimed.forEach((r) => { r.state = 1; });
            return claimed.sort((a, b) => a.seq - b.seq);
        },
        reply: async (id, text, tokens) => {
            const r = state.rows.find((x) => x.id === id && x.state === 1);
            if (!r) return false;
            Object.assign(r, { state: 2, reply: text, tokens });
            state.replies.push({ id, text, tokens });
            return true;
        },
        decline: async (id) => { const r = state.rows.find((x) => x.id === id); if (r) r.state = 3; state.declined.push(id); },
        owner: async () => state.owner,
        persona: async (bot) => state.personas[bot] ?? null,
        savePersona: async (bot, card, seed) => { state.personas[bot] ??= { card, seed, edited: 0 }; },
        history: async () => ({ summary: null, journal: [], lines: [], ...state.history }),
        compact: async (...args) => { state.compacted.push(args); return true; },
        lookups: [],
        async lookup(chatId, kind, query, timeoutMs) {
            this.lookups.push({ chatId, kind, query, timeoutMs });
            const answer = typeof this.facts === "function" ? this.facts(kind, query) : this.facts;
            return answer === null ? null : { state: 1, result: answer ?? `${kind} facts for ${query}` };
        },
    };
}

function fakeModel(replies) {
    const calls = [];
    return {
        calls,
        async complete(system, user, options) {
            calls.push({ system, user, options });
            const next = await (typeof replies === "function" ? replies(system, user, calls.length) : replies.shift());
            if (next instanceof Error) throw next;
            const toolCalls = next?.tools ?? [];
            const message = { role: "assistant", content: [...(next?.text ? [{ type: "text", text: next.text }] : []), ...toolCalls] };
            return { text: next?.text ?? (toolCalls.length ? "" : next), toolCalls, message, stopReason: next?.stopReason ?? (toolCalls.length ? "toolUse" : "stop"),
                usage: { input: 100, output: 20, cacheRead: 0, cacheWrite: 0, cost: { total: 0.0001 }, ...(next?.usage ?? {}) } };
        },
    };
}

const config = { concurrency: 4, requestTimeoutMs: 1000, compactTokens: 80000, keepTokens: 200, budget: { tokens: 0, cost: 0 }, debugText: false };
const persona = { 2616: { card: "You are Compabot, a blunt farmhand from Goldshire.", edited: 0 } };

test("claims a scene and writes the reply", async () => {
    const store = fakeStore({ rows: [row()], personas: persona });
    const model = fakeModel(["Holding up fine, boss."]);
    const bridge = createBridge({ store, model, config });
    assert.equal(await bridge.poll(), 1);
    await bridge.idle();
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Holding up fine, boss."]);
    assert.equal(store.state.rows[0].state, 2);
    assert.equal(store.state.rows[0].tokens, 100);
    assert.match(model.calls[0].system, /You are Compabot, a blunt farmhand/);
    assert.match(model.calls[0].user, /Compaowner, your companion, whispers to you\./);
    assert.match(model.calls[0].user, /Compaowner: how are you\?$/);
});

test("a row the world dropped mid-call is not written", async () => {
    const store = fakeStore({ rows: [row()], personas: persona });
    const model = fakeModel(() => { store.state.rows[0].state = 9; return "Too late."; });
    const bridge = createBridge({ store, model, config });
    await bridge.poll();
    await bridge.idle();
    assert.equal(store.state.replies.length, 0);
});

test("a released or forgotten binding is declined without a model call", async () => {
    const store = fakeStore({ rows: [row()], personas: persona, owner: null });
    const model = fakeModel([]);
    const bridge = createBridge({ store, model, config });
    await bridge.poll();
    await bridge.idle();
    assert.equal(model.calls.length, 0);
    assert.deepEqual(store.state.declined, [1]);
});

test("one binding at a time, strictly in order", async () => {
    const store = fakeStore({ rows: [row({ id: 1, scene: "100" }), row({ id: 2, scene: "101" })], personas: persona });
    let release;
    const gate = new Promise((resolve) => { release = resolve; });
    const model = fakeModel(async () => { await gate; return "ok"; });
    const bridge = createBridge({ store, model, config });
    assert.equal(await bridge.poll(), 1); // scene 101 waits for 100 (same binding)
    release();
    await bridge.idle();
    assert.equal(await bridge.poll(), 1);
    await bridge.idle();
    assert.deepEqual(store.state.replies.map((r) => r.id), [1, 2]);
});

test("a scene answers in order and later companions see earlier answers", async () => {
    const other = context({ companion: { name: "Otherbot", race: "Dwarf", class: "Hunter", level: 40, health: 100 },
        owner: { name: "Otherowner", race: "Dwarf", class: "Hunter", level: 40, health: 100 }, scene: { position: 1, names: ["Compabot", "Otherbot"] } });
    const first = context({ scene: { position: 0, names: ["Compabot", "Otherbot"] }, channel: "party", audience: ["Otherowner"] });
    const store = fakeStore({ rows: [
        row({ id: 1, seq: 0, channel: "party", private: 0, text: "everyone ready?", context: first }),
        row({ id: 2, seq: 1, generation: "8", bot_guid: 2732, owner_speaking: 0, channel: "party", private: 0, text: "everyone ready?", context: other }),
    ], personas: { ...persona, 2732: { card: "You are Otherbot.", edited: 0 } } });
    const model = fakeModel(["Shield's up.", "Arrows nocked."]);
    const bridge = createBridge({ store, model, config });
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Shield's up.", "Arrows nocked."]);
    assert.match(model.calls[0].user, /Otherbot will answer after you\./);
    assert.match(model.calls[0].user, /Others reading: Otherowner\./);
    assert.match(model.calls[1].user, /Answered before you:\nCompabot: Shield's up\./);
    assert.match(model.calls[1].user, /not your companion, says in party chat\./);
});

test("model errors and the daily budget decline quietly", async () => {
    const store = fakeStore({ rows: [row({ id: 1 }), row({ id: 2, scene: "101", generation: "9" })], personas: persona });
    const model = fakeModel([new Error("timeout"), { text: "never", usage: {} }]);
    const bridge = createBridge({ store, model, config: { ...config, concurrency: 1 } });
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.state.declined, [1]);
    const store2 = fakeStore({ rows: [row()], personas: persona });
    const model2 = fakeModel(["x"]);
    const bridge2 = createBridge({ store: store2, model: model2, config: { ...config, budget: { tokens: 50, cost: 0 } } });
    bridge2.budget.add({ input: 60 });
    await bridge2.poll();
    await bridge2.idle();
    assert.equal(model2.calls.length, 0);
    assert.deepEqual(store2.state.declined, [1]);
});

test("the budget resets each day", () => {
    let day = new Date("2026-12-15T10:00:00");
    const budget = new Budget({ tokens: 100, cost: 0 }, () => day);
    budget.add({ input: 150 });
    assert.equal(budget.allow(), false);
    day = new Date("2026-12-16T00:01:00");
    assert.equal(budget.allow(), true);
});

test("a personality is generated once from a trait draw and then reused; an existing card is never replaced", async () => {
    const store = fakeStore({ rows: [row({ id: 1 }), row({ id: 2, scene: "101" })] });
    const model = fakeModel(["You are Compabot, a gentle beekeeper from Westfall.", "Fine.", "Still fine."]);
    const bridge = createBridge({ store, model, config, random: () => 0 });
    await bridge.poll();
    await bridge.idle();
    await bridge.poll();
    await bridge.idle();
    assert.equal(model.calls.length, 3);
    assert.match(model.calls[0].user, /Core traits: warm, blunt/);
    assert.equal(store.state.personas[2616].card, "You are Compabot, a gentle beekeeper from Westfall.");
    assert.match(model.calls[2].system, /gentle beekeeper/);
    await store.savePersona(2616, "replacement", "x");
    assert.equal(store.state.personas[2616].card, "You are Compabot, a gentle beekeeper from Westfall.");
});

test("compacts at the threshold, folding older history and keeping the newest", async () => {
    const journal = Array.from({ length: 40 }, (_, i) => ({ id: i + 1, occurred_at: `2026-12-1${i < 20 ? 0 : 1} 10:${String(i).padStart(2, "0")}:00`,
        place: "Westfall", kind: 1, text: `Westfall, 30 minutes: entry ${i}.` }));
    const lines = [{ id: 5, created_at: "2026-12-10 10:05:30", place: "Westfall", speaker_guid: 2613, speaker_name: "Compaowner", owner_speaking: 1,
        channel: "whisper", private: 1, text: "my real name is Sam", reply: "Sam it is." }];
    const store = fakeStore({ rows: [row()], personas: persona, history: { journal, lines, summary: { journey: "Old.", personal: "- Likes cabbages." } } });
    const model = fakeModel([{ text: "Sure.", usage: { input: 81000 } }, "## Journey\nYou crossed Westfall.\n\n## Personal\n- Likes cabbages.\n- Real name Sam."]);
    const bridge = createBridge({ store, model, config });
    await bridge.poll();
    await bridge.idle();
    assert.equal(model.calls.length, 2);
    assert.match(model.calls[1].user, /\[Current summary\]\n## Journey\nOld\./);
    assert.match(model.calls[1].user, /Compaowner: my real name is Sam/);
    assert.equal(store.state.compacted.length, 1);
    const [generation, epoch, summary, journalId, lineId] = store.state.compacted[0];
    assert.deepEqual([generation, epoch], ["7", "1"]);
    assert.deepEqual(summary, { journey: "You crossed Westfall.", personal: "- Likes cabbages.\n- Real name Sam." });
    assert.ok(journalId > 0 && journalId < 40);
    assert.equal(lineId, 5);
});

test("strangers never see the owner's whispers or the personal summary", () => {
    const history = { summary: { journey: "We walked.", personal: "- Owner is Sam." },
        journal: [{ id: 1, occurred_at: "2026-12-15 10:00:00", place: "Westfall", kind: 4, text: "You and Compaowner defeated Hogger." }],
        lines: [
            { id: 1, created_at: "2026-12-15 10:01:00", place: "Westfall", speaker_guid: 2613, speaker_name: "Compaowner", owner_speaking: 1, channel: "whisper", private: 1, text: "secret", reply: "kept" },
            { id: 2, created_at: "2026-12-15 10:02:00", place: "Westfall", speaker_guid: 3000, speaker_name: "Bob", owner_speaking: 0, channel: "say", private: 0, text: "hi there", reply: "hello" },
            { id: 3, created_at: "2026-12-15 10:03:00", place: "Westfall", speaker_guid: 3000, speaker_name: "Bob", owner_speaking: 0, channel: "whisper", private: 1, text: "psst", reply: "yes?" },
        ] };
    const stranger = P.timeline(history, { guid: 3000 });
    assert.deepEqual(stranger.map((i) => i.text), ["You and Compaowner defeated Hogger.", "hi there", "psst"]);
    const owner = P.timeline(history, { guid: 2613 });
    assert.deepEqual(owner.map((i) => i.text), ["You and Compaowner defeated Hogger.", "secret", "hi there"]);
    const companion = { name: "Compabot", race: "Human", class: "Warrior" };
    const toStranger = P.systemPrompt({ companion, owner: "Compaowner", persona: "card", summary: history.summary, items: stranger, ownerSpeaking: false });
    assert.match(toStranger, /We walked\./);
    assert.doesNotMatch(toStranger, /Owner is Sam/);
    const toOwner = P.systemPrompt({ companion, owner: "Compaowner", persona: "card", summary: history.summary, items: owner, ownerSpeaking: true });
    assert.match(toOwner, /Owner is Sam/);
});

test("history enters the cached prompt in whole blocks; the rest stays in the tail", () => {
    const items = Array.from({ length: 65 }, (_, i) => ({ type: "journal", id: i + 1, at: `2026-12-15 10:${String(i % 60).padStart(2, "0")}:00`, place: "Westfall", text: `entry-${i}.` }));
    const companion = { name: "Compabot", race: "Human", class: "Warrior" };
    const system = P.systemPrompt({ companion, owner: "Compaowner", persona: "card", summary: null, items, ownerSpeaking: true });
    assert.match(system, /entry-59\./);
    assert.doesNotMatch(system, /entry-60\./);
    const user = P.userPrompt({ row: row(), context: JSON.parse(context()), items, sceneReplies: [], ownerName: "Compaowner" });
    assert.match(user, /\[Recent\][\s\S]*entry-60\.[\s\S]*entry-64\./);
    assert.doesNotMatch(user, /entry-59\./);
    assert.match(user, /\[Now\]\nMon 15 Dec 2026 19:42\. You are in Sentinel Hill, Westfall\./);
});

test("summary parsing and the persona draw", () => {
    assert.deepEqual(P.parseSummary("## Journey\nA.\n## Personal\nB."), { journey: "A.", personal: "B." });
    assert.equal(P.parseSummary("nothing useful"), null);
    const seed = P.drawSeed(() => 0.99);
    assert.equal(seed.traits.length, 3);
    assert.equal(new Set(seed.traits).size, 3);
    assert.ok(P.seedText(seed).length <= 255);
    assert.equal(P.when("2026-12-05 09:07:00"), "5 Dec 09:07");
});

test("a reply cut off at the token cap keeps whole sentences; a cut-off personality is not saved", async () => {
    const store = fakeStore({ rows: [row()] });
    const model = fakeModel([{ text: "You are Compabot, a farmhand from", stopReason: "length" }, { text: "Fine, thanks. I was just thinking about the", stopReason: "length" }]);
    const logs = [];
    const bridge = createBridge({ store, model, config, log: (e) => logs.push(e) });
    await bridge.poll();
    await bridge.idle();
    assert.equal(store.state.personas[2616], undefined);
    assert.match(model.calls[1].system, /You are Compabot, a Human Warrior\. You are steady/);
    assert.equal(model.calls[0].options.maxTokens, 4000);
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Fine, thanks."]);
    assert.ok(logs.some((e) => e.event === "persona-failed" && /cut off/.test(e.error)));
    assert.equal(P.wholeSentences("No sentence end"), "");
});

// ---- Realm lookups and web search ----------------------------------------------------------------

const ask = (about, name, id = "t1") => ({ type: "toolCall", id, name: "realm_lookup", arguments: { about, ...(name ? { name } : {}) } });
const search = (query, id = "w1") => ({ type: "toolCall", id, name: "web_lookup", arguments: { query } });
const lookupConfig = { ...config, answerMs: 17000, lookups: { enabled: true, timeoutMs: 4000, rounds: 2 },
    web: { enabled: true, hourly: 1, minRemainingMs: 9000, timeoutMs: 12000 } };
const offered = (call) => (call.options.tools ?? []).map((t) => t.name);

function fakeWeb(note = "Ice Block lasts 10 sec.", fail = false) {
    const queries = [];
    return { queries, async lookup(query) {
        queries.push(query);
        if (fail) throw new Error("HTTP 529");
        return { note, searches: 1, usage: { input: 15000, output: 300, cacheRead: 0, cacheWrite: 0, cost: { total: 0.0125 } } };
    } };
}

test("the owner's companion checks realm facts first, and the fact goes back to the model", async () => {
    const store = fakeStore({ rows: [row({ text: "what is the cooldown on Ice Block?", context: context({ lookups: true }) })], personas: persona });
    store.facts = "Ice Block, a Mage spell: instant, 5 min cooldown, lasts 10 sec.";
    const model = fakeModel([{ tools: [ask("spell", "Ice Block")] }, "Five minutes, and it holds you for ten seconds."]);
    const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb() });
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.lookups.map((l) => [l.chatId, l.kind, l.query]), [[1, "spell", "Ice Block"]]);
    assert.deepEqual(offered(model.calls[0]), ["realm_lookup", "web_lookup"]);
    assert.equal(model.calls[0].options.toolChoice, "auto");
    assert.match(model.calls[0].system, /call realm_lookup first, even when you think you know/);
    assert.match(model.calls[0].system, /call web_lookup instead of guessing/);
    const turn = model.calls[1].user;
    assert.ok(Array.isArray(turn));
    assert.equal(turn.at(-1).role, "toolResult");
    assert.match(turn.at(-1).content[0].text, /5 min cooldown/);
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Five minutes, and it holds you for ten seconds."]);
    // Compaction counts the history, not the looked-up facts: the first call's prompt.
    assert.equal(store.state.replies[0].tokens, 100);
});

test("strangers, and a world with lookups off, get no tools", async () => {
    for (const over of [{ owner_speaking: 0, speaker_guid: 2615, speaker_name: "Compawitness", private: 0, channel: "say",
        context: context({ lookups: false, speaker: { name: "Compawitness" }, channel: "say" }) }, { context: context({ lookups: false }) },
    { context: context() }]) {
        const store = fakeStore({ rows: [row(over)], personas: persona });
        const model = fakeModel(["Hard to say."]);
        const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb() });
        await bridge.poll();
        await bridge.idle();
        assert.equal(model.calls[0].options.tools, undefined);
        assert.doesNotMatch(model.calls[0].system, /realm_lookup/);
        assert.equal(store.state.replies.length, 1);
    }
    // A stranger whose context claims lookups still gets none: only owner lines are offered tools.
    const store = fakeStore({ rows: [row({ owner_speaking: 0, context: context({ lookups: true }) })], personas: persona });
    const model = fakeModel(["Hard to say."]);
    const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb() });
    await bridge.poll();
    await bridge.idle();
    assert.equal(model.calls.length, 1);
    assert.equal(model.calls[0].options.tools, undefined);
});

test("web search only after the realm, capped per owner per hour, and its cost counts", async () => {
    let now = 1_000_000;
    const rows = [row({ id: 1, scene: "1", context: context({ lookups: true }) }), row({ id: 2, scene: "2", context: context({ lookups: true }) })];
    const store = fakeStore({ rows, personas: persona });
    store.facts = "Nothing found.";
    const web = fakeWeb("The Shado-Pan dailies start at the Shado-Pan Garrison in Townlong Steppes.");
    const model = fakeModel([{ tools: [ask("quest", "Shado-Pan dailies")] }, { tools: [search("Shado-Pan dailies unlock")] }, "Head to the Garrison in Townlong Steppes.",
        "Not sure, boss."]);
    const bridge = createBridge({ store, model, config: lookupConfig, web, clock: () => now });
    for (let i = 0; i < 2; i++) { // one scene per binding at a time
        await bridge.poll();
        await bridge.idle();
    }
    assert.deepEqual(web.queries, ["Shado-Pan dailies unlock"]);
    assert.match(model.calls[2].user.at(-1).content[0].text, /Shado-Pan Garrison/);
    assert.ok(bridge.budget.used.cost >= 0.0125);
    // Second answer within the hour: the web is not offered any more.
    assert.deepEqual(offered(model.calls[3]), ["realm_lookup"]);
    assert.doesNotMatch(model.calls[3].system, /web_lookup/);
    now += 3600001;
    assert.ok(bridge.webLimit.allow(2613));
});

test("after the last round the model must answer, and unknown or unoffered requests are refused", async () => {
    const store = fakeStore({ rows: [row({ context: context({ lookups: true }) })], personas: persona });
    const model = fakeModel([{ tools: [ask("weather")] }, { tools: [ask("next", "", "t2"), search("x", "w2")] }, "Let's head out."]);
    const bridge = createBridge({ store, model, config: lookupConfig, web: null });
    await bridge.poll();
    await bridge.idle();
    assert.equal(store.lookups.length, 1); // "weather" never reached the world; the unoffered web call was refused
    assert.equal(store.lookups[0].kind, "next");
    assert.match(model.calls[1].user.at(-1).content[0].text, /Unknown kind of lookup/);
    assert.match(model.calls[2].user.at(-1).content[0].text, /Not available now/);
    assert.equal(model.calls[1].options.toolChoice, "auto");
    assert.equal(model.calls[2].options.toolChoice, "none");
    assert.deepEqual(offered(model.calls[2]), ["realm_lookup"]);
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Let's head out."]);
});

test("a failed web search or a silent realm still gets an answer", async () => {
    const store = fakeStore({ rows: [row({ context: context({ lookups: true }) })], personas: persona });
    store.facts = null;
    const model = fakeModel([{ tools: [ask("npc", "Gina Mudclaw"), search("Gina Mudclaw location")] }, "Somewhere in Halfhill, I reckon."]);
    const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb("", true) });
    await bridge.poll();
    await bridge.idle();
    const results = model.calls[1].user.filter((m) => m.role === "toolResult").map((m) => m.content[0].text);
    assert.deepEqual(results, ["The realm's data did not answer in time.", "Could not find out; answer from what you know."]);
    assert.equal(store.state.replies.length, 1);
});

test("the world's time limit for the answer bounds lookups", async () => {
    let now = 5_000_000;
    const store = fakeStore({ rows: [row({ context: context({ lookups: true, within: 4000 }) })], personas: persona });
    const model = fakeModel(() => { now += 1000; return "Quick answer."; });
    const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb(), clock: () => now });
    await bridge.poll();
    await bridge.idle();
    // 4 s from the claim, less a margin: too little for the web.
    assert.deepEqual(offered(model.calls[0]), ["realm_lookup"]);
    assert.ok(model.calls[0].options.timeoutMs <= 2500);
});

test("web cost uses the catalogue rates, the higher tier above its threshold, and the search fee", () => {
    const rates = { input: 0.1, output: 0.5, cacheRead: 0.01, cacheWrite: 0.125, tiers: [{ inputTokensAbove: 100000, input: 0.5, output: 2.5, cacheRead: 0.05, cacheWrite: 0.625 }] };
    assert.equal(webCost(rates, { input: 10000, output: 1000, cacheRead: 0, cacheWrite: 0 }, 2, 0.01).toFixed(6), (0.001 + 0.0005 + 0.02).toFixed(6));
    assert.equal(webCost(rates, { input: 200000, output: 0, cacheRead: 0, cacheWrite: 0 }, 0, 0.01).toFixed(6), (0.1).toFixed(6));
    const limit = new WebLimit(2, () => 0);
    limit.note(7); limit.note(7);
    assert.equal(limit.allow(7), false);
    assert.equal(limit.allow(8), true);
});

test("a reply fits one chat line: whole sentences, else whole words", () => {
    const long = "Varian Wrynn is the King of Stormwind. ".repeat(10);
    const fitted = P.tidyReply(long);
    assert.ok(Buffer.byteLength(fitted) <= 255);
    assert.match(fitted, /Stormwind\.$/);
    const words = "word ".repeat(100);
    const cut = P.tidyReply(words);
    assert.ok(Buffer.byteLength(cut) <= 255 && cut.endsWith("..."));
    assert.equal(P.tidyReply("  short   and sweet. "), "short and sweet.");
    const accented = "Café ".repeat(80);
    assert.ok(Buffer.byteLength(P.tidyReply(accented)) <= 255);
});

test("asking for a tool not offered now gets one more call with tools off", async () => {
    const store = fakeStore({ rows: [row({ context: context({ lookups: true }) })], personas: persona });
    const model = fakeModel([{ tools: [ask("npc", "Hogger")] }, { tools: [search("Hogger drops")] }, "Huge Gnoll Claws, mostly."]);
    const bridge = createBridge({ store, model, config: lookupConfig, web: null });
    await bridge.poll();
    await bridge.idle();
    assert.equal(model.calls.length, 3);
    assert.equal(model.calls[2].options.toolChoice, "none");
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Huge Gnoll Claws, mostly."]);
});

test("a first answer with no personality yet uses the world's longer time", async () => {
    let now = 9_000_000;
    const store = fakeStore({ rows: [row({ context: context({ lookups: true, within: 40000 }) })] });
    const model = fakeModel((system) => { now += system.startsWith("You write characters") ? 15000 : 1000;
        return system.startsWith("You write characters") ? "You are Compabot, a farmhand. ".repeat(5) : "Ready."; });
    const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb(), clock: () => now });
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Ready."]);
    assert.deepEqual(offered(model.calls[1]), ["realm_lookup", "web_lookup"]);
});

test("map coordinates do not split a sentence when a long reply is cut", () => {
    const text = "Hm. No boss here that I know of. The nearest one is past the ridge, at the old tower by the water's edge, at (52.3, 41.0). " +
        "Ask the harbour master if you want more, he has been around longer than me and he knows the coast well. Spirits willing, we will find it.";
    const fitted = P.tidyReply(text);
    assert.ok(Buffer.byteLength(fitted) <= 255);
    assert.ok(!/^0\)|\s0\)\./.test(fitted), fitted);
    assert.ok(fitted.includes("at (52.3, 41.0). Ask") && fitted.endsWith("coast well."), fitted);
});

test("favourite expressions never close an answer and do not come back while recent", () => {
    const card = 'You speak gruffly. Your favourite expressions are "Hm. Show me." and "Spirits willing." You like ale.';
    const phrases = P.expressions(card);
    assert.deepEqual(phrases, ["hm", "show me", "spirits willing"]);
    assert.equal(P.dropExpressions("Hunters, I think. Spirits willing, we'll test it ourselves.", phrases), "Hunters, I think.");
    assert.equal(P.dropExpressions("Spirits willing, the road is clear. Let's go.", phrases), "Spirits willing, the road is clear. Let's go.");
    assert.equal(P.dropExpressions("Spirits willing, the road is clear. Let's go.", phrases, ["Spirits willing, yes."]), "Let's go.");
    assert.equal(P.dropExpressions("Spirits willing.", phrases, ["Spirits willing."]), "Spirits willing.");
    assert.equal(P.dropExpressions("Hm. Arms, I think.", phrases, ["Hm. Fine."]), "Arms, I think.");
    assert.equal(P.dropExpressions("A spirited willingness. Fine.", phrases), "A spirited willingness. Fine.");
});

test("an empty answer after lookups is asked for once more with tools off", async () => {
    const store = fakeStore({ rows: [row({ context: context({ lookups: true }) })], personas: persona });
    const model = fakeModel([{ tools: [ask("my_quests")] }, { text: "" }, "Turn in the boar tusks first."]);
    const logs = [];
    const bridge = createBridge({ store, model, config: lookupConfig, web: null, log: (e) => logs.push(e) });
    await bridge.poll();
    await bridge.idle();
    assert.equal(model.calls.length, 3);
    assert.equal(model.calls[2].options.toolChoice, "none");
    assert.deepEqual(store.state.replies.map((r) => r.text), ["Turn in the boar tusks first."]);
    assert.equal(logs.find((e) => e.event === "reply").retried, true);
});

test("the companion can look itself up", () => {
    const tool = P.realmTool("Compaowner");
    assert.ok(tool.parameters.properties.about.enum.includes("me"));
    assert.ok(tool.parameters.properties.about.enum.includes("specs"));
    assert.match(tool.description, /me \(yourself/);
});

// ---- Actions ---------------------------------------------------------------------------------------

const act = (action, target, confirm, id = "a1") => ({ type: "toolCall", id, name: "companion_action",
    arguments: { action, ...(target ? { target } : {}), ...(confirm ? { confirm } : {}) } });

test("actions are offered only when the world allows them, and map to the world's kinds", async () => {
    assert.equal(P.actionKind("respec", true), "respec_ok");
    assert.equal(P.actionKind("equip", true), "equip_ok");
    assert.equal(P.actionKind("unequip", true), "unequip");
    assert.equal(P.actionKind("bags", false), "bags");
    assert.equal(P.actionKind("sell", false), "sell");
    assert.equal(P.actionKind("sell", true), "sell_ok");
    assert.equal(P.actionKind("repair", true), "repair");
    assert.equal(P.actionKind("cannot", false), null);
    assert.equal(P.actionKind("trade", false), null);
    assert.ok(!P.actionNeedsTarget("sell") && P.actionNeedsTarget("equip"));
    for (const [ctx, tools] of [[{ lookups: true }, ["realm_lookup", "web_lookup"]],
        [{ lookups: true, actions: true }, ["realm_lookup", "companion_action", "web_lookup"]]]) {
        const store = fakeStore({ rows: [row({ context: context(ctx) })], personas: persona });
        const model = fakeModel(["Fine."]);
        const bridge = createBridge({ store, model, config: lookupConfig, web: fakeWeb() });
        await bridge.poll();
        await bridge.idle();
        assert.deepEqual(offered(model.calls[0]), tools);
        assert.equal(/Acting on yourself/.test(model.calls[0].system), tools.includes("companion_action"));
    }
});

test("a respec asks first; the confirmed call goes to the world as respec_ok, and the result reaches the model", async () => {
    const rows = [row({ id: 1, text: "respec into fury", context: context({ lookups: true, actions: true }) }),
        row({ id: 2, scene: "101", text: "yes do it", context: context({ lookups: true, actions: true }) })];
    const store = fakeStore({ rows, personas: persona });
    store.facts = (kind) => kind === "respec" ? "Not done yet: switching to Fury resets your talents. Ask Compaowner whether to go ahead." :
        "Done: you now play Fury (damage).";
    const model = fakeModel([{ tools: [act("respec", "Fury")] }, "That resets my talents. Sure?",
        { tools: [act("respec", "Fury", true)] }, "Done, Fury it is."]);
    const bridge = createBridge({ store, model, config: lookupConfig });
    await bridge.poll();
    await bridge.idle();
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.lookups.map((l) => [l.chatId, l.kind, l.query]), [[1, "respec", "Fury"], [2, "respec_ok", "Fury"]]);
    assert.match(model.calls[1].user.at(-1).content[0].text, /Ask Compaowner/);
    assert.deepEqual(store.state.replies.map((r) => r.text), ["That resets my talents. Sure?", "Done, Fury it is."]);
});

test("an action without a target is refused in the bridge; bags need none", async () => {
    const store = fakeStore({ rows: [row({ text: "what do you carry? put it on", context: context({ lookups: true, actions: true }) })],
        personas: persona });
    store.facts = "Your bags: 3 of 16 slots used.";
    const model = fakeModel([{ tools: [act("equip", ""), act("bags", "", false, "a2")] }, "Not much."]);
    const bridge = createBridge({ store, model, config: lookupConfig });
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.lookups.map((l) => l.kind), ["bags"]);
    const results = model.calls[1].user.filter((m) => m.role === "toolResult").map((m) => m.content[0].text);
    assert.deepEqual(results, ["Say what: the specialization, item or slot.", "Your bags: 3 of 16 slots used."]);
});

test("cannot is answered in the bridge and logged; selling junk needs no target", async () => {
    const rows = [row({ id: 1, text: "go buy me some bread", context: context({ lookups: true, actions: true }) }),
        row({ id: 2, scene: "101", text: "sell your junk", context: context({ lookups: true, actions: true }) })];
    const store = fakeStore({ rows, personas: persona });
    store.facts = "Under way: you are walking to Joshua Maclure (12 yards) to sell \"Torn Bear Pelt\".";
    const logs = [];
    const model = fakeModel([{ tools: [act("cannot", "buy bread")] }, "I can't shop for you.", { tools: [act("sell", "")] }, "Off I go."]);
    const bridge = createBridge({ store, model, config: lookupConfig, log: (e) => logs.push(e) });
    await bridge.poll();
    await bridge.idle();
    await bridge.poll();
    await bridge.idle();
    assert.deepEqual(store.lookups.map((l) => [l.chatId, l.kind, l.query]), [[2, "sell", ""]]);
    assert.equal(model.calls[1].user.at(-1).content[0].text, P.CANNOT);
    assert.deepEqual(logs.filter((e) => e.event === "declined").map((e) => e.asked), ["buy bread"]);
});
