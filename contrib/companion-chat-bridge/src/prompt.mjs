// Prompt building for companion chat. Pure functions: no database, no model.
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const PROMPTS = fileURLToPath(new URL("../prompts/", import.meta.url));
const templates = {};
export function template(name) {
    templates[name] ??= readFileSync(`${PROMPTS}${name}.md`, "utf8").trim();
    return templates[name];
}

export function fill(text, values) {
    return text.replace(/\{\{(\w+)\}\}/g, (_, key) => String(values[key] ?? ""));
}

// History items enter the cached system prompt in whole blocks of this many, so the
// prompt prefix only changes once per block (doc section 4, "Timeline and summary").
export const BLOCK = 30;

// Curated draws for personalities, so twenty companions are not twenty dry-witted veterans.
export const TRAITS = ["warm", "blunt", "curious", "cautious", "reckless", "proud", "gentle", "sardonic", "earnest", "superstitious",
    "cheerful", "melancholy", "stubborn", "loyal to a fault", "restless", "bookish", "practical", "vain", "generous", "suspicious",
    "dreamy", "competitive", "devout", "irreverent", "shy", "boastful", "patient", "hot-tempered", "thrifty", "romantic"];
export const SPEECH = ["short and plain", "formal and old-fashioned", "chatty, full of asides", "dry understatement",
    "colourful oaths", "soft-spoken and polite", "military shorthand", "folksy sayings from home", "dramatic, like a bard",
    "nervous rambling", "questions answered with questions", "gruff, few words"];
export const QUIRKS = ["counts everything out loud", "names their weapons", "collects odd pebbles", "hums while walking",
    "keeps a journal of meals", "is afraid of a harmless animal", "gives everyone nicknames", "never sits with their back to a door",
    "talks to their mount", "insists on tidying camp", "quotes a grandparent constantly", "bets on everything",
    "cannot resist a mystery", "hoards cooking recipes", "sketches landscapes", "keeps a tally of slain foes"];
export const VALUES = ["honour above gold", "family left behind", "proving themselves", "fear of being forgotten",
    "fear of deep water", "a debt they must repay", "loyalty to friends", "fear of the Sha's corruption", "freedom on the road",
    "knowledge for its own sake", "fear of fire", "peace between the factions"];

export function drawSeed(random = Math.random) {
    const pick = (list) => list[Math.min(list.length - 1, Math.floor(random() * list.length))];
    const left = [...TRAITS];
    const traits = [];
    const count = 2 + Math.min(1, Math.floor(random() * 2));
    while (traits.length < count) traits.push(left.splice(left.indexOf(pick(left)), 1)[0]);
    return { traits, speech: pick(SPEECH), quirk: pick(QUIRKS), value: pick(VALUES) };
}

export function seedText(seed) {
    return `${seed.traits.join(", ")} | ${seed.speech} | ${seed.quirk} | ${seed.value}`.slice(0, 255);
}

export function personaPrompt(companion, seed) {
    return fill(template("persona"), { name: companion.name, race: companion.race, class: companion.class,
        gender: companion.gender, traits: seed.traits.join(", "), speech: seed.speech, quirk: seed.quirk, value: seed.value });
}

// A minimal card when no personality could be generated (no pool row, budget, model error).
export function fallbackPersona(companion) {
    return `You are ${companion.name}, a ${companion.race} ${companion.class}. You are steady, friendly and plain-spoken.`;
}

const MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
// "2026-12-15 14:03:07" -> "15 Dec 14:03"
export function when(stamp) {
    const m = /^(\d{4})-(\d{2})-(\d{2})[ T](\d{2}):(\d{2})/.exec(String(stamp ?? ""));
    return m ? `${Number(m[3])} ${MONTHS[Number(m[2]) - 1]} ${m[4]}:${m[5]}` : String(stamp ?? "");
}

// Journal entries and chat lines of one binding epoch, merged by time, oldest first.
// `speaker` filters private lines: a whisper is only shown again to whoever whispered it.
export function timeline({ journal = [], lines = [] }, speaker) {
    const items = [];
    for (const entry of journal)
        items.push({ type: "journal", id: entry.id, at: String(entry.occurred_at), place: entry.place, text: entry.text, kind: entry.kind });
    for (const line of lines) {
        if (line.private && String(line.speaker_guid) !== String(speaker.guid)) continue;
        items.push({ type: "line", id: line.id, at: String(line.created_at), place: line.place, speaker: line.speaker_name,
            owner: !!line.owner_speaking, channel: line.channel, private: !!line.private, text: line.text, reply: line.reply });
    }
    items.sort((a, b) => (a.at < b.at ? -1 : a.at > b.at ? 1 : a.type === b.type ? Number(a.id) - Number(b.id) : a.type === "journal" ? -1 : 1));
    return items;
}

export function formatItem(item) {
    const head = `[${when(item.at)}${item.place ? `, ${item.place}` : ""}`;
    if (item.type === "journal") return `${head}] ${item.text}`;
    const where = item.private ? "whisper" : item.channel;
    return `${head}, ${where}] ${item.speaker}: ${item.text}\nYou: ${item.reply}`;
}

// Rough token estimate for choosing what to keep; the API's own count decides when to compact.
export function estimateTokens(text) {
    return Math.ceil(String(text).length / 2.2);
}

function person(p) {
    if (!p || typeof p !== "object") return "";
    const bits = [`level ${p.level} ${p.race} ${p.class}`];
    if (p.spec) bits.push(p.role && p.role !== "any" ? `${p.spec}, ${p.role}` : p.spec);
    const state = [`${p.health}% health`, p.alive === false ? "dead" : p.combat ? "fighting" : "not fighting"];
    return `${bits.join(", ")}; ${state.join(", ")}`;
}

export function nowBlock(context) {
    const c = context ?? {};
    const place = c.place ?? {};
    const named = [place.area, place.zone].filter((x, i, all) => x && all.indexOf(x) === i).join(", ");
    const where = place.instance ? `inside ${place.instance}${place.heroic ? " (Heroic)" : ""}` : named ? `in ${named}` : "somewhere unknown";
    const lines = [`${c.time ?? ""}. You are ${where}.`.trim()];
    if (c.companion) lines.push(`You: ${person(c.companion)}.`);
    if (c.owner) lines.push(`${c.owner.name}: ${person(c.owner)}.`);
    const party = (c.party ?? []).map((m) => `${m.name} (level ${m.level} ${m.race} ${m.class}${m.bot ? ", bot" : ""})`);
    if (party.length) lines.push(`Also in your party: ${party.join(", ")}.`);
    return lines.join("\n");
}

function channelWords(channel) {
    if (channel === "whisper") return "whispers to you";
    if (channel === "say" || channel === "emote") return "says nearby";
    if (channel === "yell") return "yells";
    if (channel?.startsWith("channel:")) return `says in the ${channel.slice(8)} channel`;
    return `says in ${channel} chat`;
}

// Realm lookups the bridge offers its model while answering the owner (doc: "Realm lookups").
export const LOOKUP_KINDS = ["spell", "item", "npc", "quest", "zone", "my_quests", "next", "my_gear", "me", "specs"];

export function realmTool(owner) {
    return {
        name: "realm_lookup",
        description: `Check facts in this realm's own game data. about: spell, item, npc, quest or zone, with its name; or my_quests ` +
            `(${owner}'s quest log and progress), next (what ${owner} could do next: quests to turn in, nearest quests to take, ` +
            `zones and dungeons for their level), my_gear (${owner}'s gear, weakest slots and upgrades) or me (yourself: your level, ` +
            `specialization, weapons, worn gear and the abilities in your own spellbook) or specs (your gear, worn and carried, ` +
            `weighed for each of your class's specializations, with the weapons each would hold). Fast.`,
        parameters: {
            type: "object",
            properties: {
                about: { type: "string", enum: LOOKUP_KINDS },
                name: { type: "string", description: "The name of the spell, item, NPC, quest or zone, as said" },
            },
            required: ["about"],
        },
    };
}

// Actions on the companion itself (doc: "Actions"). The world checks each one and says why not.
export const ACTIONS = ["bags", "respec", "equip", "unequip", "sell", "repair", "cannot"];

// Things a companion cannot do yet, said back to the model by the bridge (no world call; logged).
export const CANNOT = "Say no, briefly and in your own words, and why if you know; do not pretend or promise it. Say what you can " +
    "do instead if it helps: show your bags, change specialization, put on or take off gear, sell or repair at a merchant close by.";

export function actionTool(owner) {
    return {
        name: "companion_action",
        description: `Act on yourself when ${owner} clearly asks you to: bags (see what you carry and could wear), respec (take another ` +
            `specialization; target is its name or a role), equip (put on an item from your bags; target is its name), unequip (take ` +
            `off an item; target is its name or the slot), sell (at a merchant close by; target: junk, spare for gear you do not need, ` +
            `or an item's name; no need to ask anyone), repair (your gear, at a smith close by, with your own money), or cannot (${owner} asks for something ` +
            `none of these does; target: what they asked, in a few words). The result says what happened or why not. Set confirm ` +
            `only when ${owner} has said yes, in a later message, to a change you asked them about.`,
        parameters: {
            type: "object",
            properties: {
                action: { type: "string", enum: ACTIONS },
                target: { type: "string", description: "The specialization, role, item, slot, what to sell, or what was asked" },
                confirm: { type: "boolean", description: `true only when ${owner} has just agreed to a change you asked about` },
            },
            required: ["action"],
        },
    };
}

// The world's lookup kind for an action; null for unknown ones and for "cannot" (answered by the bridge).
export function actionKind(action, confirm) {
    if (!ACTIONS.includes(action) || action === "cannot") return null;
    return confirm && (action === "respec" || action === "equip" || action === "sell") ? `${action}_ok` : action;
}

// Actions that need a target; sell without one means junk.
export function actionNeedsTarget(action) {
    return action === "respec" || action === "equip" || action === "unequip";
}

export function actionRules({ owner }) {
    return fill(template("actions"), { owner });
}

export const WEB_TOOL = {
    name: "web_lookup",
    description: "Search the web for Mists of Pandaria knowledge. Slow and costly: only after realm_lookup found nothing useful, " +
        "or for what the realm's data cannot hold (lore you are unsure of, tactics, best gear lists), and only when you are unsure.",
    parameters: {
        type: "object",
        properties: { query: { type: "string", description: "What to find out, in a few words" } },
        required: ["query"],
    },
};

export function lookupRules({ owner, web }) {
    return fill(template("lookups"), { owner, web: web ? "- If you are unsure of an answer and realm_lookup cannot settle it " +
        "(lore, tactics, talent or gear advice), call web_lookup instead of guessing or sending them to look elsewhere. Lore details " +
        "(who is whose parent, who did what, when) are facts too: check them unless you are certain. Never use web_lookup when you " +
        `already know, or for ${owner}'s own quests, gear or plans.\n` : "" });
}

// The cached part: rules, personality, summary and whole blocks of history.
export function systemPrompt({ companion, owner, persona, summary, items, ownerSpeaking, lookups = "", actions = "" }) {
    const parts = [fill(template("system"), { name: companion.name, race: companion.race, class: companion.class, owner })];
    if (lookups)
        parts.push(lookups);
    if (actions)
        parts.push(actions);
    parts.push(`[Who you are]\n${persona}`);
    const journey = summary?.journey?.trim();
    const personal = ownerSpeaking ? summary?.personal?.trim() : "";
    if (journey || personal)
        parts.push(`[Your history, summarised]\n${[journey, personal].filter(Boolean).join("\n\n")}`);
    const cached = items.slice(0, Math.floor(items.length / BLOCK) * BLOCK);
    if (cached.length) parts.push(`[Your history, oldest first]\n${cached.map(formatItem).join("\n")}`);
    return parts.join("\n\n");
}

// The changing tail: the newest history, the live state, the scene and the line itself.
export function userPrompt({ row, context, items, sceneReplies, ownerName }) {
    const recent = items.slice(Math.floor(items.length / BLOCK) * BLOCK);
    const parts = [];
    if (recent.length) parts.push(`[Recent]\n${recent.map(formatItem).join("\n")}`);
    parts.push(`[Now]\n${nowBlock(context)}`);
    const owned = !!row.owner_speaking;
    const speaker = owned ? ownerName : row.speaker_name;
    const audience = (context?.audience ?? []).filter((n) => n !== speaker);
    const who = owned ? `${speaker}, your companion,` : context?.speaker && typeof context.speaker === "object" ?
        `${speaker} (${person(context.speaker).split(";")[0]}), not your companion,` : `${speaker}, not your companion,`;
    let scene = `${who} ${channelWords(row.channel)}.`;
    if (row.channel !== "whisper")
        scene += audience.length ? ` Others reading: ${audience.join(", ")}.` : " No one else is reading.";
    const names = context?.scene?.names ?? [];
    const others = names.filter((n) => n !== context?.companion?.name);
    if (others.length) {
        const before = sceneReplies.map((r) => `${r.name}: ${r.reply}`);
        scene += before.length ? `\nAnswered before you:\n${before.join("\n")}` : "";
        const after = names.slice(sceneReplies.length + 1);
        if (after.length) scene += `\n${after.join(" and ")} will answer after you.`;
    }
    parts.push(`[Speaking now]\n${scene}`);
    parts.push(`${speaker}: ${row.text}`);
    return parts.join("\n\n");
}

export function summaryPrompt({ companion, owner, summary, items }) {
    const current = [summary?.journey ? `## Journey\n${summary.journey}` : "", summary?.personal ? `## Personal\n${summary.personal}` : ""]
        .filter(Boolean).join("\n\n") || "(none yet)";
    return fill(template("summary"), { name: companion.name, race: companion.race, class: companion.class, owner,
        summary: current, memories: items.map(formatItem).join("\n") });
}

export function parseSummary(text) {
    const journey = /##\s*Journey\s*\n([\s\S]*?)(?=\n##\s*Personal|$)/i.exec(text)?.[1]?.trim() ?? "";
    const personal = /##\s*Personal\s*\n([\s\S]*)$/i.exec(text)?.[1]?.trim() ?? "";
    return journey || personal ? { journey, personal } : null;
}

// Keep roughly `keep` tokens of the newest items; everything older is folded.
export function splitForCompaction(items, keep) {
    let tokens = 0;
    let cut = items.length;
    while (cut > 0) {
        const cost = estimateTokens(formatItem(items[cut - 1]));
        if (tokens + cost > keep) break;
        tokens += cost;
        cut--;
    }
    return { fold: items.slice(0, cut), keep: items.slice(cut) };
}

// The text up to the last sentence end, or nothing.
export function wholeSentences(text) {
    const m = /^[\s\S]*[.!?](?=\s|$)/.exec(String(text ?? ""));
    return m ? m[0] : "";
}

// A reply as plain chat text that fits one chat line (255 bytes in the 5.4.8 client): whole sentences
// when possible, else whole words. The world sanitises again before sending.
export const MAX_REPLY_BYTES = 255;

export function tidyReply(text, limit = MAX_REPLY_BYTES) {
    const plain = String(text ?? "").replace(/\s+/g, " ").trim();
    const bytes = (s) => Buffer.byteLength(s, "utf8");
    if (bytes(plain) <= limit) return plain;
    // Sentences end at . ! or ? before a space, so "52.3" or "(52.3, 41.0)." stay inside their sentence.
    let kept = "";
    for (const sentence of sentences(plain)) {
        if (!/[.!?]$/.test(sentence) || bytes(kept ? `${kept} ${sentence}` : sentence) > limit) break;
        kept = kept ? `${kept} ${sentence}` : sentence;
    }
    if (kept) return kept;
    let cut = "";
    for (const word of plain.split(" ")) {
        if (bytes(`${cut} ${word}`.trim()) > limit - 3) break;
        cut = `${cut} ${word}`.trim();
    }
    return `${cut}...`;
}

export function sentences(text) {
    return String(text ?? "").trim().split(/(?<=[.!?])\s+/).filter(Boolean);
}

// The personality card's favourite expressions: short quoted phrases, each split into its sentences
// ("Hm. Show me." gives "hm" and "show me").
const plainWords = (text) => String(text ?? "").toLowerCase().replace(/[\u2018\u2019]/g, "'").replace(/[^a-z0-9' ]+/g, " ").replace(/\s+/g, " ").trim();

export function expressions(card) {
    const found = new Set();
    for (const [, quoted] of String(card ?? "").matchAll(/["\u201c]([^"\u201d]{2,60})["\u201d]/g)) {
        if (quoted.trim().split(/\s+/).length > 6) continue;
        for (const part of sentences(quoted)) {
            const words = plainWords(part);
            if (words) found.add(words);
        }
    }
    return [...found];
}

// Catchphrases wear thin: drop a sentence with a favourite expression when it would close the answer,
// or when one of the last few answers already used it. Never leaves the answer empty.
export function dropExpressions(reply, phrases, recent = []) {
    if (!phrases.length) return reply;
    const has = (text, phrase) => ` ${plainWords(text)} `.includes(` ${phrase} `);
    const parts = sentences(reply);
    const kept = parts.filter((part, i) => !phrases.some((phrase) => has(part, phrase) &&
        ((i === parts.length - 1 && parts.length > 1) || recent.some((earlier) => has(earlier, phrase)))));
    return kept.length ? kept.join(" ") : reply;
}
