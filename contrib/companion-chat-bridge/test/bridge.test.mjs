// node --test test/   (no database or network: fake store and fake model)
import assert from "node:assert/strict";
import { test } from "node:test";
import { Budget, createBridge } from "../src/bridge.mjs";
import * as P from "../src/prompt.mjs";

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
            return { text: next?.text ?? next, stopReason: next?.stopReason ?? "stop", usage: { input: 100, output: 20, cacheRead: 0, cacheWrite: 0, cost: { total: 0.0001 }, ...(next?.usage ?? {}) } };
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
