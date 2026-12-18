# Companion chat bridge

Answers Legends of Azeroth companion chat (`LegendsBots.CompanionChat`, see
`doc/Companion-Chat-Design.md`). The world server queues lines in the characters
table `legends_companion_chat`; this process claims them, asks the model for each
companion's answer in scene order, and writes the answers back. The world server
delivers them and keeps them in the companion's history.

It uses pi's model runtime (`ModelRuntime.completeSimple`) only: no agent session,
extensions, skills, context files or session files, and no tools but its own two
fact checks below (a realm lookup answered by the world server, and a web search
made in a call of its own). Model output is used as plain chat text only.

## What it does

- **Personality:** the first time a pool character is asked something, it writes a
  personality card from a random draw of traits, way of speaking, quirk and value
  (`src/prompt.mjs`) plus race, class and gender, and stores it in
  `legends_companion_persona`. A card is never replaced, so an operator may edit it
  (set `edited = 1` to mark it). If no card can be written the answer uses a short
  plain card and the next line tries again.
- **History:** each answer's prompt holds the binding epoch's summary and timeline
  (journal entries and delivered chat lines, oldest first). Whole blocks of 30 items
  go into the cached system prompt; the newest items, the live state (`[Now]`) and the
  line itself go in the message. Whispers are only shown again to whoever whispered
  them; the summary's personal section only when the owner speaks.
- **Compaction:** when the API reports 80,000 prompt tokens or more for an answer
  (`LOA_CHAT_COMPACT_TOKENS`), older history is folded into the summary with
  `prompts/summary.md`, keeping about 20,000 tokens of the newest
  (`LOA_CHAT_KEEP_TOKENS`). Folded rows are deleted in the same transaction, which
  only commits while the binding epoch still exists.
- **Order and limits:** one scene at a time per binding; up to
  `LOA_CHAT_CONCURRENCY` scenes at once. A daily token and cost budget
  (`LOA_CHAT_DAILY_TOKENS`, `LOA_CHAT_DAILY_COST`) stops answering until the next day.
  On any error or over budget a row is declined and the companion stays silent.
- **Erasure:** the bridge reads the binding before each answer and only writes an
  answer to a row still waiting for it, so a release or `forget` during a model call
  drops the answer.
- **Checking facts (owner only):** when the world offers lookups for a line
  (`LegendsBots.CompanionChat.Lookups`, the owner speaking), the model gets a
  `realm_lookup` tool: a spell, item, NPC, quest or zone by name, or the owner's quest
  log, next steps and gear; `me` (the companion itself: spells, weapons, worn gear) and
  `specs` (its gear weighed for each of its specializations). The bridge writes a `legends_companion_lookup` row for the
  chat row it is answering and waits up to `LOA_CHAT_LOOKUP_TIMEOUT_MS` (4000) for the
  world's answer. The prompt (`prompts/lookups.md`) has it check game facts there first,
  answer lore and advice from its own knowledge, and call `web_lookup` only when it is
  unsure and the realm's data cannot settle it. At most `LOA_CHAT_TOOL_ROUNDS` (3)
  rounds of tool calls per answer; after that it must answer.
- **Acting on itself (owner only):** when the world also allows actions (`"actions": true`
  in the row's context, world switch `LegendsBots.CompanionChat.Actions`), the model gets
  `companion_action`: `bags`, `respec`, `equip`, `unequip`, `sell` (junk, spare gear or an
  item, at a merchant within 40 yards, without asking) or `repair` (at a smith within 40 yards) with a
  target, and `confirm` once the owner has said yes. It goes to the world as a
  `legends_companion_lookup` row (`respec_ok`, `equip_ok` when confirmed; `sell_ok` is accepted but selling needs no yes); the
  world checks, acts and says what happened or why not. A walk to a vendor answers "Under
  way"; the companion whispers the outcome itself a few seconds later. `cannot` (what the
  owner asked, in a few words) never reaches the world: the bridge logs a `declined` event
  and tells the model to say no. `prompts/actions.md` keeps it from acting on musings and
  from claiming anything the world did not report as done.
- **Web search:** `web_lookup` (`src/web.mjs`) makes one separate call to Anthropic's
  server-side web search with the same model, limited to `LOA_CHAT_WEB_DOMAINS`
  (wowhead.com, icy-veins.com, warcraft.wiki.gg, wowpedia.fandom.com) and
  `LOA_CHAT_WEB_MAX_USES` (2) searches, and returns a short note; search results never
  enter the companion's prompt or history. It is offered only while
  `LOA_CHAT_WEB_MIN_REMAINING_MS` (9000) of the answer's time remain, at most
  `LOA_CHAT_WEB_HOURLY` (10) times per owner per hour. Its tokens and
  `LOA_CHAT_WEB_SEARCH_COST` ($0.01) per search count toward the daily budget. On
  staging a searched answer took about 12 s and $0.013. `LOA_CHAT_WEB_SEARCH=0` turns
  it off. pi's runtime has no server-side tools, so the bridge makes this request
  itself with pi's credential; with a Claude sign-in it is sent as Claude Code
  (`LOA_CHAT_WEB_USER_AGENT`, the version pi 1.10.0 sends), as pi does for its own
  calls.
- **Answer time:** each chat row's context says how long the world waits for it
  (`within`); lookups and the web are fitted inside that. Answers are cut to one
  255-byte chat line at a sentence end.

## Running

Node 22 or later. Install with `npm ci --omit=dev`.

Run it as its own Unix user (for example `loa-chat`) that cannot read the game or
other users' files, with its own pi agent directory:

```
PI_CODING_AGENT_DIR=/var/lib/loa-companion-chat/agent
LOA_CHAT_DB_SOCKET=/run/loa-mysql/mysql.sock
LOA_CHAT_DB_USER=loa_chat
LOA_CHAT_DB_PASSWORD_FILE=/var/lib/loa-companion-chat/db-pass   # mode 600, owned by loa-chat
LOA_CHAT_DB_NAME=characters
node bin/loa-companion-chat.mjs
```

Connect through the Unix socket (MySQL 8's default `caching_sha2_password` needs a
secure channel). Other settings: `LOA_CHAT_PROVIDER` (`anthropic`), `LOA_CHAT_MODEL`
(`claude-sonnet-5-5`), `LOA_CHAT_REASONING` (`low`), `LOA_CHAT_CACHE` (`short`),
`LOA_CHAT_POLL_MS` (500), `LOA_CHAT_REQUEST_TIMEOUT_MS` (12000). The world's
The world gives a companion without a personality card twice
`LegendsBots.CompanionChat.TimeoutMs` (20000) for its first answer, as the card is written
first (11 to 14 s on staging); later answers took 1.7 to 4 s, or about 12 s with a web
search.

Sonnet replaced Haiku as the default on Dec 16. With the same personality and history (live
questions, no tools), Haiku 5.5 stated wrong lore with confidence (Anasterian ruling Silvermoon in
5.4.8) and closed most answers with a catchphrase; Sonnet 5.5 at `low` was right or said it was
unsure, answered in about 1.2 s instead of 5 to 11 s, and cost about $0.003 an answer instead of
$0.0003. `LOA_CHAT_MODEL=claude-haiku-5-5` switches back.

Answers are cleaned before they are sent: cut to one chat line at a sentence end (a decimal point,
as in map coordinates, does not end a sentence), and a sentence with one of the personality card's
quoted favourite expressions is dropped when it would close the answer or when one of the last four
answers used it. An answer that comes back empty after lookups is asked for once more with the tools
off (logged as `retried`).

`LOA_CHAT_DEBUG_TEXT=1` logs each line and answer; use it on staging only.

### Credentials

The bridge uses whatever its own agent directory's `auth.json` holds for the
provider. For now that is a Claude sign-in made once for the bridge: run `pi` as the
bridge user with `PI_CODING_AGENT_DIR` set to the bridge's agent directory, then
`/login`, **Sign in with an account**, and the Claude plan. pi renews the sign-in in
that directory, so the directory must stay writable by the bridge user, and it is
kept apart from any interactive pi so renewals do not log each other out. Requests made
with a sign-in count against that plan's limits, and pi sends them as Claude Code
requests. A Console API key can replace it later without code changes.

For staging, `--token-stdin` reads a token from standard input and keeps it in
memory only; nothing is written to disk.

### Database user

The bridge needs only these grants on the characters schema:

```sql
GRANT SELECT, UPDATE ON characters.legends_companion_chat TO 'loa_chat'@'localhost';
GRANT SELECT ON characters.legends_companion_binding TO 'loa_chat'@'localhost';
GRANT SELECT ON characters.legends_companion_pool TO 'loa_chat'@'localhost';
GRANT SELECT, INSERT ON characters.legends_companion_persona TO 'loa_chat'@'localhost';
GRANT SELECT, DELETE ON characters.legends_companion_journal TO 'loa_chat'@'localhost';
GRANT SELECT, DELETE ON characters.legends_companion_chat_line TO 'loa_chat'@'localhost';
GRANT SELECT, INSERT, UPDATE ON characters.legends_companion_chat_summary TO 'loa_chat'@'localhost';
GRANT SELECT, INSERT, DELETE ON characters.legends_companion_lookup TO 'loa_chat'@'localhost';
```

## Tests

`npm test` runs the loop, prompts, compaction, personalities, budget, privacy rules,
lookups and web search rules against a fake store, model and search; no database or
network.
