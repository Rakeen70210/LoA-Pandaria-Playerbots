# LoA Quest Voice for WoW 5.4.8 (18414)

This client-side addon reuses the Chatty Little NPC Pandaria **en-US** quest recordings without loading the modern addon. Its optional area pack narrates first visits to covered zones and subzones. No worldserver edits, network access while playing, or TTS account are required. See the [quest narration design plan](../../doc/Pandaria-English-Voiceover-Plan.md).

## Try the pilot

1. Fully exit WoW before installing an addon folder. Copy `LoAQuestVoice/` and the generated `LoAQuestVoice_Pandaria/` directly under the client's `Interface/AddOns/` (one `.toc` in each, no nested copy). Enable both at character selection. This is for interface `50400`; do not install the modern Chatty Little NPC addon.
2. Log in and run `/lqv status`, then `/lqv test`. The pilot should report **30 clips** (the full pack reports **5,571**), and the test should request the English offer for **The Lesson of the Sandy Fist**. If it is silent, check the game's audio and master volume first. A requested clip is not proof that audio was audible.
3. Run `/lqv debug`, then open an offer and reach its turn-in pane. Note the event, quest ID, `speaker=npc:<entry>` (if available), selected source, and whether the voice matches the text and speaker. Try closing/reopening, switching rapidly, and `/reload`. Run `/lqv debug` again to turn tracing off.

### Pilot routes

Giver/receiver entries below were checked against this LoA world database; actual quest availability and voices still need an in-game check. The easiest start is a new Pandaren on the Wandering Isle.

| Quest | Giver → receiver | Stages in pilot |
|---|---|---|
| `29406` The Lesson of the Sandy Fist | Master Shang Xi `53566` → same | offer, progress, completion |
| `29408` The Lesson of the Burning Scroll | Shang Xi `53566` → same | offer, progress, completion |
| `29409` The Disciple’s Challenge | Shang Xi `53566` → same | offer, completion |
| `29410` Aysa of the Tushui | Shang Xi `53566` → Merchant Lorvo `54943` | offer, completion |
| `29414` The Way of the Tushui | Aysa Cloudsinger `54567` → Shang Xi `54608` | offer, completion |

The pilot also includes the Alliance Jade Forest intro (`29548`, `31732`–`31735`, `30069`). In `31733` **Touching Ground**, Sky Admiral Rogers `66292` gives the quest and Sully `54616` receives it. `31734` and `30069` share the same giver and receiver, which helps test switching offers. A quest's recording count does not guarantee the server shows every pane for that quest.

Quest audio keeps going when its pane closes by default. `/lqv continue off` restores the old close-to-stop behavior when the client provides a usable sound handle. A different quest or stage can interrupt playback; on a handle-less client the duration guard prevents overlap and does not queue the skipped selection. `/lqv off` disables automatic narration; `/lqv on` enables it. `/lqv test` is manual and works in either mode.

The dialogue window keeps the text from the offer, progress or turn-in pane visible after closing it. It shows the game’s text, not a word-timed transcription of the audio. Open **LoA Voice → Quest History** or `/lqv history` to browse up to 100 recent distinct speaker/quest/stage entries for that character, including after `/reload`. **Replay** starts the selected stage from the beginning using current pack precedence. **Stop** depends on an actual sound handle. This is listening history from v0.5.4 onward, not a reconstruction of every quest completed before installation. True pause/resume and loss-of-focus pause are not provided by this player; turning off WoW’s Sound in Background is global and is not a promise to resume at the same point.

## Import or expand the baseline

Use Python 3.11+ and the original upstream [v3.1.7 release ZIP](https://github.com/mantaskazlauskas/ChattyLittleNPC-Mists-of-Pandaria-english-voiceover-pack/releases/tag/v3.1.7), not the auto-generated source ZIP. The importer checks the release SHA-256 (`11c9416b1b971bfbfdbe0cf01c2149cd300b4df147d19c955e2b157de46fb015`). Install `ffmpeg` with `libvorbis` for the full import: some upstream files with an `.ogg` extension are actually MP3 and need conversion for a consistent client format.

From the repository root:

```sh
python3 contrib/questvoice/import_pack.py baseline /path/to/pack.zip --pilot --output /path/to/staging
python3 contrib/questvoice/import_pack.py baseline /path/to/pack.zip --all --output /path/to/another-staging
```

Or use `--quest ID` repeatedly instead of `--pilot` / `--all`. Exit the client and move the existing `LoAQuestVoice_Pandaria` outside `AddOns` before replacing it with the newly generated folder. Do not merge old and new pack folders. The importer never deliberately overwrites an existing pack. The generated `SOURCE.txt` records provenance. Upstream audio is not committed here; confirm rights and notices independently before redistributing it.

## Older quests: Sunstrider Isle pilot

The separate `LoAQuestVoice_Legacy` addon supplies the five-quest starter chain
8325 → 8326 → 8327 → 8334 → 8335 (14 dialogue stages). The clips are from Chatty
Little NPC TBC enUS v3.2.9, checked against LoA's English stage text using offline
transcripts. The upstream clips use generic forms of address rather than the
player's actual name or race. This pilot does not cover all Sunstrider side or
class quests. Lookup still prefers exact local overrides and respects blocks;
Pandaria takes precedence over the older pack for overlapping keys.

```sh
python3 contrib/questvoice/build_starter_quests.py /path/to/tbc-v3.2.9.zip --output /path/to/staging
```

For a broader coverage audit, export `quest_inventory.sql` with the local
MariaDB client using `--batch --raw --skip-column-names world`, then pass the
JSONL export and the source ZIPs to `audit_quests.py` with `--output QuestCoverage.tsv`.
Source evidence is not proof of playability; an ID/stage match is not proof that
a recording matches LoA dialogue. The report is for review, not bulk import.

## Full LoA quest fallback

`LoAQuestVoice_World` fills the remaining quest panes from the active LoA world
DB's enUS text. It inventories all templates, even those without known starters:
that avoids leaving out script-started quests, but does **not** prove that every
template is playable. Counts describe offer, progress, and turn-in separately.
Empty and stage-direction-only panes stay silent. Dynamic player names, classes,
and races use generic forms of address. Quest greetings, gossip, objectives,
and scripted speech outside the three quest panes are not part of this pack.
Generated NPC voices use a small, stable model-based cast; sources with no
unambiguous speaker use a default reader. Overrides, blocks, and Pandaria and
Sunstrider audio keep precedence. Unverified ID matches from other archives
are not used. The generated pack is for local use.

Export `quest_inventory.sql` and `quest_cast.sql` read-only with the local
MariaDB client using `--batch --raw --skip-column-names world`. Use a Python
environment with `piper-tts==1.5.0` and `soundfile` and put the `en_US-ryan-medium`
and `en_US-ljspeech-medium` models and `.onnx.json` files in the model directory.
Use a persistent work directory on the Linux filesystem, not WSL `/tmp`.

```sh
python contrib/questvoice/build_world_quests.py "$work/quest-inventory.jsonl" \
  --cast "$work/cast.tsv" --model-dir "$work/models" --work "$work" --jobs 8 \
  --existing "$work/Pandaria.lua" --existing "$work/Legacy.lua"
```

`Pandaria.lua` and `Legacy.lua` are copies of those installed addons' manifests.
Rerun the same command to resume after interruption; completed renders are
cached by spoken text, voice, and model hashes. Once the pack and
`WorldQuestCoverage.tsv` exist, `install_world_quests.sh` validates the keys and
copies the pack and updated player; run it with the work directory, client
`Interface` directory, player source directory, and Lua 5.1 executable. It
backs up the old player outside `AddOns`. Fully restart WoW after installation
and check **LoA Voice → Status** for the world pack.

## Optional cast and overrides

Audition the pilot first. If a character needs a new voice, use a consistent original/licensed voice across all their covered lines. Record race, presentation, delivery, voice/model, pronunciation, and the hash of the reviewed LoA text in your cast notes. If a character has several NPC entries (e.g. Shang Xi), map each entry for playback but use the same voice. No voices are recast by default.

Prepare approved `.ogg` files (true Ogg Vorbis, single stream) locally and a JSON map with relative file paths. A `false` entry blocks a known bad baseline pairing; use `*` only to block a baseline quest stage for **all** speakers, including unknown speakers. Exact custom audio takes precedence over both kinds of blocks. Example only, not corrections to the pilot:

```json
{
  "npc:53566:29406:Desc": "audio/shang-xi-sandy-fist-offer.ogg",
  "npc:54943:29410:Comp": false,
  "*:29414:Prog": false
}
```

```sh
python3 contrib/questvoice/import_pack.py overrides /path/to/overrides.json --output /path/to/staging
```

Copy `LoAQuestVoice_Overrides/` alongside the player. Remove or disable it to revert casting without reinstalling the baseline. If `questnpc` is missing or unrecognized, the addon will not guess an NPC; it will try the quest/stage baseline unless globally blocked. General gossip, unrecorded quest stages, and live TTS are out of scope.

## Expanding the Solanian pilot

`build_solanian.py` stages the local, user-tested Solanian pack from the pinned Chatty TBC ZIP. To queue further local recordings for review, export `quest_inventory.sql` as JSONL and run:

```sh
python3 contrib/questvoice/review_archive_quests.py quest-inventory.jsonl /path/to/packs/*.zip \
  --addons /path/to/WoW/Interface/AddOns --output /path/to/new-review-directory
```

`QuestReview.tsv` lists candidates per archive and stage, with LoA text and speaker IDs. Existing curated stages are marked to keep. A single speaker ID is a review hint, not proof of the recorded voice or exclusivity; listen for changed, truncated, or incorrect dialogue and check recurring NPCs together. Bind approved replacements to the actual NPC/quest/stage, not the quest alone. Retain the installed fallback for unmatched or unresolved cases. `GreetingReview.tsv` is a source index, not a playback manifest: confirm the NPC and the displayed 5.4.8 greeting before enabling it. The tool does not install audio or modify the game.

To triage dialogue differences without listening to every clip, use `transcribe_quest_review.py` with FFmpeg, faster-whisper, and a locally cached Whisper model. For example:

```sh
python3 contrib/questvoice/transcribe_quest_review.py Review/QuestReview.tsv /path/to/packs/*.zip \
  --npc 15296 --npc 15297 --limit 100 --output Sunstrider-Scored.tsv
```

The output includes transcripts and separate scores for expected text coverage, the end of the expected line, and extraneous spoken words. Use `--skip` with the same archives and filters to continue a batch. The scores are triage, not install decisions: recognition errors, optional dialogue, speaker handoffs, and voice fit still need review. Compare voices on representative lines per recurring NPC or voice family rather than asking the player to audition every stage.

## Full NPC dialogue inventory

The quest-stage pack is not a complete NPC voice pack. Run `npc_dialogue_inventory.sql` against the active LoA `world` database with `mariadb --batch --raw --skip-column-names` to export JSONL for NPC root gossip menus, alternate and follow-up pages, creature chat lines, and shared broadcast text. The export keeps native sound IDs as evidence to check, not proof a line is voiced. Speakerless text, templates without verified spawns, and script-only or client-only lines must not be counted as covered. This is a read-only export; it does not add any triggers or recordings.

Run `plan_npc_dialogue.py NPCDialogue.jsonl NPCDialogueBindings.jsonl` to resolve static menu chains and make a ledger of speaker/text keys. The ledger holds possible native audio, dynamic text, speakerless text and unsupported chat types rather than guessing. Then run `build_npc_dialogue.py NPCDialogueBindings.jsonl --cast cast.tsv --model-dir MODELS --cache CACHE --output STAGING` in the same Python environment as the world quest renderer. It stages `LoAQuestVoice_NPCDialogue` with the existing Piper voice pools for known speaker classes. Use `--limit` for a smoke test. It does not install the pack. Its `Coverage.jsonl` records staged bindings and skipped voice classes; the input ledger records earlier exclusions.

Player 0.5.6 matches a dialogue page by NPC GUID entry and displayed text, including follow-up gossip pages. `/lqv npc chat on` opts into matching supported NPC chat events; playback requires a sender GUID and does not interrupt active dialogue. Database candidates and Lua stub tests do not establish original-client event coverage. Before installation, decode the staged clips, validate all manifest paths, and test real 5.4.8 gossip and chat triggers with native sound enabled to catch duplication. Script-only dialogue and unsupported client events require separate inventory and playback verification.

## Area narration

Click **LoA Voice** next to the minimap to open the Narration Library (`/lqv library` is an optional shortcut). The window also has quest narration and area autoplay toggles, audio tests, status and debug controls. Choose **Play Current Zone**, **Play Current Subzone**, or search by name and click a result to replay a recording from anywhere. Search matches both the location and its parent zone (e.g. `Elwynn Goldshire`). Replay also works with automatic area narration off, does not change per-character heard history, and waits for open quest or gossip dialogue to close before you retry. **Stop Replay** depends on whether the legacy client can stop the sound; otherwise wait for the clip to finish. Escape closes the window.

Enable `LoAQuestVoice_Areas` alongside `LoAQuestVoice` at character selection. After a full client restart, use `/lqv area test` to preview the Wandering Isle introduction without marking it heard, or `/lqv area off` and `/lqv area on` to control automatic area narration independently from quest narration. The first stable visit since installation counts, including your current location when logging in; the heard history is saved per character. Area narration uses the original client's English zone and subzone names. With `/lqv debug` enabled, `/lqv status` shows the detected zone and subzone keys and whether each is unheard, already heard, or lacks a playable recording. The player also checks the location twice a second in case the client misses a zone-change event.

The world catalog uses the same **UK-English narrator** and retains the 110 hand-written introductions. It records every distinct candidate key from the original client's AreaTable and non-world Map records, including outdoor areas, cities, dungeon and raid interiors, battlegrounds, arenas, scenarios, and catalog-only records. A recording is not proof that a location is playable or that the legacy client reports a distinct key there. Only some entries have lore scripts or Encounter Journal text; many minor areas have short geographic notes, not a lore history.

When a zone and subzone are both new, the zone plays first and the subzone follows if you stay there. Quest and gossip panes keep pending area intros silent. Leaving an area drops its pending intro; starting quest dialogue stops area audio if the client can stop it. If the client cannot stop it, overlapping narration is suppressed.

Edit or extend [area_scripts.json](area_scripts.json) and [world_area_scripts.json](world_area_scripts.json) with short, MoP-era scripts. Use the exact English names from `/lqv debug` → `/lqv status` or from the 18414 AreaTable, with `""` as the zone-level introduction. Instance map keys use the `@instance:` prefix and the map/instance name. Use local Piper 1.5.0 and FFmpeg with `libvorbis` to generate the recordings. The builder pins the [Cori UK-English medium voice model and config](https://huggingface.co/rhasspy/piper-voices/tree/0e65c26a78e9a841beb05f417d0240aca74d38cb/en/en_GB/cori/medium); save both `en_GB-cori-medium.onnx` and `en_GB-cori-medium.onnx.json` in the same model directory. The voice model's card credits Cori Samuel and NVIDIA's Hi-Fi TTS training data; its attribution is also in the generated pack. The scripts and recordings are independent of Spoken. Audition proper-name pronunciation before distributing a pack.

```sh
python3 -m venv /path/to/tts-venv
/path/to/tts-venv/bin/pip install piper-tts==1.5.0
/path/to/tts-venv/bin/python contrib/questvoice/build_areas.py \
  contrib/questvoice/area_scripts.json contrib/questvoice/world_area_scripts.json \
  --model-dir /path/to/model --output /path/to/staging
```

Install the generated `LoAQuestVoice_Areas/` directory alongside the player. No voice model or TTS dependencies are needed inside WoW. Remove or disable the area addon to roll back area playback without touching quest narration. Replacing the pack does not clear previously heard locations; `/lqv area test` previews the current voice without touching that history.

To reproduce the complete catalog build, use the original 18414 extract (both `dbc/` and `maps/`):

```sh
python3 contrib/questvoice/generate_world_areas.py /path/to/18414 \
  contrib/questvoice/area_scripts.json contrib/questvoice/world_area_scripts.json \
  --output /path/to/catalog
/path/to/tts-venv/bin/python contrib/questvoice/build_areas.py \
  --catalog /path/to/catalog/catalog.json --jobs 4 \
  --model-dir /path/to/model --output /path/to/staging
lua5.1 contrib/questvoice/verify_area_pack.lua /path/to/staging/LoAQuestVoice_Areas
```

`AreaCoverage.tsv` accounts for the client's 3,991 AreaTable records and 172 non-world map records, by ID, parent, candidate binding, terrain/WMO evidence, and script source. `catalog_context` is a bare location and parent/map note, not lore; `technical_catalog` marks explicitly unused or test entries, which are excluded from automatic playback. Duplicate names can share a clip when they have the same candidate key. Unambiguous aliases for alternate parent and instance names preserve the same heard history. Confirm actual names with `/lqv debug` and `/lqv status` in-game; keys the client never reports will not play. Keep the catalog-derived recordings for local use; some clips quote the original game’s English text.

## Development checks

```sh
lua5.1 contrib/questvoice/test_player.lua
```

The Lua test stubs client events and audio APIs; it does not replace the in-game acceptance checks.

| Pack | Quests | Offer | Progress | Completion | Total |
|---|---:|---:|---:|---:|---:|
| Quest pilot (retained as a local backup) | 11 | 11 | 8 | 11 | 30 |
| Full quest pack installed on the LoA client | 2,301 | 2,250 | 1,168 | 2,153 | 5,571 |

Offline checks: every manifest path resolves to an Ogg file, all pilot clips decode with FFmpeg, repeated pilot imports produce identical output, and the full build converts 263 mislabeled MP3s. The override importer was checked with a custom clip, blocks, and rejection of duplicate keys. The ZIP has no bundled license notice, and the upstream repository reports no license in its metadata; no redistribution permission has been verified.

The Lua tests cover debounce, instance lookups, quest priority, an independent toggle, and per-character heard state on reload. The area inventory checks draft names against the client’s 18414 data, but the actual values exposed by `GetRealZoneText`, `GetSubZoneText`, and `GetInstanceInfo` still need to be checked in-game.

**In-game verification is still pending.** Start with `/lqv test` and `/lqv area test`, then try `29406` and the `29410` handoff. Note whether speech stops on close and whether IDs, spoken text, and voices match. For area narration, cross a covered subzone boundary after the zone introduction, then re-enter it on the same character to verify it does not repeat.
