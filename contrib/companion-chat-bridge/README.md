# Companion chat bridge

Answers Legends of Azeroth companion chat (`LegendsBots.CompanionChat`, see
`doc/Companion-Chat-Design.md`). The world server queues lines in the characters
table `legends_companion_chat`; this process claims them, asks the model for each
companion's answer in scene order, and writes the answers back. The world server
delivers them and keeps them in the companion's history.

It uses only pi's model runtime (`ModelRuntime.completeSimple`): no agent session,
tools, extensions, skills, context files or session files. Model output is used as
plain chat text only.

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
(`claude-haiku-5-5`), `LOA_CHAT_REASONING` (`low`), `LOA_CHAT_CACHE` (`short`),
`LOA_CHAT_POLL_MS` (500), `LOA_CHAT_REQUEST_TIMEOUT_MS` (12000). The world's
`LegendsBots.CompanionChat.TimeoutMs` (20000) must leave room for the first answer of a
new companion, which writes its personality first (about 10 s on staging; later answers
took 0.7 to 2 s).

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
```

## Tests

`npm test` runs the loop, prompts, compaction, personalities, budget and privacy rules
against a fake store and model; no database or network.
