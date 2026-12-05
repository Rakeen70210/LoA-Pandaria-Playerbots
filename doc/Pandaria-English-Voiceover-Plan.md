# English quest narration for LoA Pandaria 5.4.8

**Area narration quality upgrade:** See the [world area narration production plan](World-Area-Narration-Plan.md) for the full zone/subzone rewrite, narrator auditions and live acceptance criteria.

**Status:** The [player and importer](../contrib/questvoice/README.md) are implemented, and the full English quest pack is installed locally at the user's request. The local UK-English area catalog contains 3,958 recordings across 4,163 original client area and instance records, with 81 technical keys excluded from automatic playback. It retains 110 authored intros and uses 5.4.8 journal or map evidence elsewhere. Catalog coverage is not verified playable coverage or an original lore script at every location. Offline checks passed; audible playback, dialogue matches, area triggers, and voice casting still need in-game verification.

**Decision:** Build a small client addon for original WoW 5.4.8. Use the existing Pandaria English recordings first. Audition one quest chain before generating any replacement voices. Do not port the modern Chatty Little NPC UI or change the worldserver.

## What the player gets

Opening a quest offer, progress reminder, or turn-in plays the English line for the text on screen, if one exists. A returning character should sound recognizable; a different NPC who receives the quest should not inherit the giver’s custom voice. Missing audio must never interrupt questing. Players need neither an AI account nor an internet connection during play.

**First release:** Pandaria quest dialogue present in the selected pack, plus any approved pilot overrides. Not promised: every quest on a MoP client, older leveling zones, gossip menus, ambient chatter, cinematics, live synthesis, or character-specific readings of the player’s name. Inspired by Spoken’s casting approach; no dependency on Spoken or its recordings.

## Components and lookup rules

| Component | Responsibility |
|---|---|
| `LoAQuestVoice` | Small Lua addon with a `50400` TOC. Receives quest events, resolves the active speaker and quest, chooses one clip, and controls playback. No modern addon libraries required. |
| Pack importer | Offline tool that reads a user-supplied, pinned English pack and builds a client-ready baseline manifest and audio folder. The modern addon and its TOC do not load. |
| Cast and overrides | Reviewed NPC-to-voice assignments, plus an optional manifest of custom recordings. Generated outside the game; no credentials or synthesis code in the addon. |

**Runtime lookup**, in order:

1. Exact custom clip: `(speaker kind, speaker entry ID, quest ID, dialogue stage)`.
2. Baseline English pack clip: `(quest ID, dialogue stage)`, unless specifically marked incorrect for that interaction.
3. Silence. In debug mode only, report the missing key and reason.

Use a creature’s **entry ID**, not its individual spawn GUID or localized name. Resolve the speaker at each interaction, not once per quest: shared offers and alternate turn-ins exist. If the client cannot identify the speaker, skip NPC-specific overrides. Never guess the speaker from the quest title or play a previous NPC’s clip. Keep baseline and custom files separate so removing overrides restores baseline behavior.

## Implementation milestones

### 1. Pin the source and choose a pilot

- Start with the [Pandaria en-US voice pack](https://github.com/mantaskazlauskas/ChattyLittleNPC-Mists-of-Pandaria-english-voiceover-pack). Record the exact release/commit, download source, checksum, and applicable notices. Check audio redistribution terms separately before shipping recordings; default to distributing the player and importer only.
- Inspect that release’s actual index, filenames, layout, and audio format. Expected stage suffixes are `Desc`, `Prog`, and `Comp`; do not assume every quest has all three. Exclude greetings and gossip from the quest manifest.
- Select a short chain playable on this LoA server with a recurring character and at least one handoff between NPCs. Record quest IDs, giver/receiver entry IDs, stages, matching files, and expected dialogue. If one chain cannot exercise all cases, add a second fixture. Compare clips with LoA text rather than assuming a shared ID guarantees a match.

**Exit:** A pinned source and a reproducible in-game route with at least one known offer and one known completion recording.

### 2. Prove audio and event handling on the original client

- Create `Interface/AddOns/LoAQuestVoice/` in a test client. Start with one known `.ogg`, a minimal TOC, and `/lqv test`. Validate `PlaySoundFile`, path casing, and an audible channel. Test with game sound both enabled and muted.
- With temporary tracing, record `QUEST_DETAIL` (offer), `QUEST_PROGRESS` (reminder), `QUEST_COMPLETE` (turn-in), and `QUEST_FINISHED` (dialogue closed). Verify when the quest ID and `UnitGUID("questnpc")` (the unit token used by the stock 18414 quest frame) are available; check legacy GUID parsing against a known creature entry. Do not depend on retail `C_QuestLog` or modern GUID layouts.
- Open a second quest before the first clip ends. Check whether 5.4.8 actually returns a usable sound handle and supports stopping this playback. If not, do not promise click-to-stop: test a non-overlap fallback, such as suppressing new clips until the current clip’s indexed duration elapses. Never queue stale dialogue to play after the player leaves.

**Exit:** English audio works, the displayed quest stage is identifiable, and the playback policy is documented from a real 5.4.8 client test. Stop here to diagnose failures before enabling the full pack in the client; an offline full import can check source coverage without affecting the pilot.

### 3. Import the pack and play real quests

- Build a repeatable importer that emits relative addon paths, a compact Lua lookup, and counts by stage. Report missing indexed files, unknown filename patterns, and duplicate keys; do not resolve ambiguous keys by directory order. Run twice and compare manifests.
- Implement the lookup rules above. Deduplicate repeated events during the same open interaction; reset on a genuine close/reopen. A second quest from the same NPC is a new selection. Do not alter, delay, accept, or turn in quests on the player’s behalf.
- Add `/lqv on`, `/lqv off`, `/lqv test`, and opt-in `/lqv debug`. Persist the enable setting. Debug output should identify quest, speaker, stage, selected source, and failure reason without needing a server log.

**Exit:** The unmodified English pack narrates the pilot chain wherever matching audio exists. An absent clip produces silence, not an error or unrelated line.

### 4. Audition the chain and decide what to regenerate

Listen in-game before choosing a TTS provider or paying for bulk generation. Use one row per interaction:

| Quest / stage | Speaker entry | Text matches LoA? | Same voice as earlier lines? | Distinguishable from nearby speakers? | Keep / replace / missing |
|---|---|---|---|---|---|
| _Fill during pilot_ | | | | | |

- **Keep** clips that fit. If the pack sounds good throughout, ship the baseline without custom generation.
- **Replace** a mismatched or inconsistent recurring character as a set. Cover all their voiced lines in the pilot chain, across offers and turn-ins, before enabling the override set. Flag uncovered appearances elsewhere rather than claiming a complete recast.
- **Fill** missing recordings selectively. Prioritize frequently encountered characters and important handoffs, not raw clip count. If most pilot clips need replacing, review scope and cost before expanding.

**Exit:** A keep/replace decision per pilot line and an approved list of speakers, if any, to recast.

### 5. Generate and integrate selected English voices

- Maintain a cast sheet keyed by speaker entry: character name, race, gender/presentation where known, role, delivery notes, and stable voice preset. For example, a warm Pandaren innkeeper and a reserved Shado-Pan veteran should differ in rhythm and tone, not just pitch. Manually cast recurring characters; use a neutral narrator or silence for objects and unidentified speakers.
- Use original or licensed English voices with suitable usage rights. Pin voice ID, model/version where available, pronunciation notes, and generation settings. Start with two audition lines per proposed voice; approve them before rendering the rest. Estimate cost from the approved script length.
- Source the correct stage text from LoA, using read-only data or verified in-game text. Review player-name, class, gender, and formatting tokens before synthesis so the voice never reads raw placeholders. Record the source text hash to flag outdated clips later.
- Generate offline, normalize levels against the baseline, encode to the format proven in milestone 2, and listen for pronunciation, clipping, and truncated endings. Keep API credentials outside version control. Install approved clips as overrides, never by overwriting the baseline.

**Exit:** At least one recast speaker, if needed, remains consistent across the pilot. A different receiving NPC gets its own correct line; removing the override restores the baseline.

### 6. Verify, package, and roll out

| Test | Pass condition |
|---|---|
| Offer, progress, completion | Correct English text and stage play while that dialogue is visible. |
| Recurring NPC; different turn-in NPC; multi-quest NPC | Correct speaker/quest selected at every handoff; no stale ID reuse. |
| Missing file, unknown speaker, object/item quest, deliberately blocked mismatch | Documented fallback or silence; no Lua error or incorrect custom voice. |
| Fast clicks, close/reopen, duplicate events | No duplicate or overlapping narration; unsupported playback controls are documented. |
| `/reload`, addon disabled, other quest UI addons | Settings survive reload; disabling leaves quest interactions unchanged. Test stock UI first, then the player’s usual UI. |
| Fresh installation | Following the README on a clean 5.4.8 client reproduces the pilot without the modern addon, network access during play, or server changes. |

Ship installation/import instructions, pinned pack details, notices, known gaps, the tested client build, and a short pilot checklist. Report **coverage** (available recordings by stage) separately from **verification** (quests actually tested in-game). For rollback, disable `LoAQuestVoice` at character select; to revert only the casting changes, remove the override pack and reload.

**Release gate:** Ship the baseline player once milestones 1–4 and the applicable release tests pass. Custom voices are an optional second release, not a blocker. Expand zone by zone only after the pilot shows where new casting is worth the effort.
