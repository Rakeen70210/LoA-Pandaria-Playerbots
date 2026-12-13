# Legends bot features for LoA

Depends on `mod_playerbots`. `.legends recruit` fills a normal five-person party toward one tank, one healer, and three DPS. Copy `conf/mod_legends_bots.conf.dist` alongside `worldserver.conf` as `mod_legends_bots.conf`, set `LegendsBots.Enable` and `LegendsBots.Recruit`, and use `.reload config`. With `LegendsBots.ChatAlias` also enabled, exact `$lfg` in say or party uses the same recruitment queue and responds privately. All three switches default off. Legacy `lfg` and addon chat are unchanged; legacy requests do not use this queue.

The pilot requires an outdoor solo player or normal party leader. It deliberately considers only nearby same-team, same-phase, guildless managed random bots with a known spec and no master, group, or queue. Missing roles are reported; it does not move a bot from another group or fill a missing role with DPS. For existing seats, an unambiguous assigned role takes precedence over active spec; offline members still occupy seats. An unassigned seat with no known spec (including a low-level solo player before choosing a spec) stops the request.

`src/Recruitment/PartyRecruitmentPolicy.h` just chooses from snapshots. The world-thread coordinator rechecks party identity and eligibility, then runs the existing invite/accept path one bot at a time. Acceptance or cleanup happens before the next candidate; no module invite spans updates. A bounded queue and per-player cooldown limit intake.

Standalone test, from the repository root:

```sh
c++ -std=c++17 -Wall -Wextra -Werror -pedantic \
  -Imodules/mod_legends_bots/src/Recruitment \
  contrib/playerbots/test_party_recruitment_policy.cpp \
  -o /tmp/test_party_recruitment_policy
/tmp/test_party_recruitment_policy
```

## Deterministic chat orders

Set `LegendsBots.Enable = 1` and `LegendsBots.ChatOrders = 1`, with `AiPlayerbot.Enabled` enabled, then use `.reload config`. `ChatOrders` defaults off and does not require recruitment. No AI provider is involved.

| Exact text | Effect |
|---|---|
| `follow me` | Use the existing follow shortcut. |
| `stay here` | Use the existing stay shortcut. |
| `attack my target` | Use the existing attack behavior on your selected hostile target. If your selection changes or the target becomes invalid before execution, nothing happens. |
| `cancel` | Drop your pending Legends order for the addressed bot(s). Does not undo a move, stay, or attack already issued. |

Whisper a specific bot, or use `/party` as the leader of a normal, non-raid party. Only bots you manage, or managed random bots in your party that currently recognize you as master, are eligible. Bots must be in the same map instance and phase. The feature honors `AiPlayerbot.CommandPrefix` and does not interpret compound commands. Long-form orders are reserved in these two chat routes when enabled: they are not broadcast, and denied orders do not fall through to the legacy command parser. Addon messages still deliver normally but cannot dispatch the reserved phrases, including through the legacy parser. Short bot commands (e.g. `follow`, `stay`, `attack`), other text, other channels, `$lfg`, and legacy `lfg` keep their existing handling and permissions.

Only the newest order per bot is queued; work expires after two seconds and is rechecked on the world update. Disabling `ChatOrders` and using `.reload config` clears pending orders and restores the old parsing. It does not revert orders already executed.

Parser test, from the repository root:

```sh
c++ -std=c++17 -Wall -Wextra -Werror -pedantic \
  -Imodules/mod_legends_bots/src/Orders \
  contrib/playerbots/test_legends_chat_order_policy.cpp \
  -o /tmp/test_legends_chat_order_policy
/tmp/test_legends_chat_order_policy
```

## Sage: nearby realm facts

Set `LegendsBots.Enable = 1` and `LegendsBots.Sage = 1`, then use `.reload config`. Sage is off by default and independent of recruitment, chat orders, and bot login. It replies privately to explicit player commands:

- `.legends sage item 159` — nearby NPCs whose vendor lists include the item.
- `.legends sage quest 54` — nearby creature quest starters, if this character currently qualifies for the quest.
- `.legends sage npc 197` — location of the nearby live NPC.

Use a numeric ID, an exact base-data name/title (ASCII case-insensitive), or an item/quest link of the corresponding type. Duplicate names return IDs rather than guessing. Known templates and observed sources are reported separately. Sources must be living, visible database-spawned creatures within 60 yards on the player's current map/instance and phase. Sage reports at most three, with map, area, spawn ID, and world coordinates. This pilot does not look across the realm or into unloaded grids, and does not cover loot, stock or purchase eligibility, quest turn-ins, objects, or routes.

Name indexes are built from loaded templates and refreshed after template reloads. Vendor lists, quest starter relations and spawn visibility are read at query time, so they do not require a cached source index or a SQL query. No AI provider or chat storage is used.

## Local private conversation

With `LegendsBots.Enable`, `LegendsBots.Conversation`, and `AiPlayerbot.Enabled` set to `1`, whisper `legends talk hello`, `legends talk thanks`, or `legends talk help` to a same-account bot you manage. Both characters must be alive, on the same map instance and in the same phase, and you must be its current master. This reloadable switch defaults off and is independent of Sage, orders, and recruitment.

When enabled, the explicit, lowercase `legends talk` prefix is reserved in non-addon bot whispers. Other chat, commands, and whispers to players are unchanged. Replies are private system text, not chat from the bot. Invalid, unauthorized, and throttled requests get no reply and do not fall through to the legacy bot parser. The local responder accepts up to 160 printable ASCII bytes after the prefix separator (no `|`), keeps only a topic, and gives a fixed fallback for other text. The module does not store prompts or reply history, call a provider, or use the network beyond normal game chat.

One pending request per bot, a five-second account cooldown, a 16-request queue, and a two-second deadline bound the work. Logout, config reload, and shutdown clear applicable pending replies; ownership, group, chat eligibility, map, and phase are rechecked before replying. Test the parser and queue with `contrib/playerbots/test_legends_local_conversation.cpp`.

## Same-map Guide (opt-in pilot)

- `LegendsBots.Guide` defaults off, reloads with `.reload config`, and requires the companion runtime. It has no database migration.
- Near Goldshire's Lion's Pride Inn, summon your companion, then use `.legends companion guide lions pride inn`. Use `.legends companion guide status` or `.legends companion guide stop` to check or cancel. The pilot resolves only the verified local innkeeper spawn; it does not accept arbitrary destinations or teleport.
- Start on foot, out of combat, and leading the party. Guide pauses for combat or if you fall behind. It stops if the party or map changes, the route is not safe, or movement makes no progress. It temporarily suspends the companion's normal non-combat follow strategy and restores it when the guide ends.

## Tank-led Dungeon Clear (opt-in pilot)

- `LegendsBots.DungeonClear` defaults off and reloads with `.reload config`. Turning it off ends any running session and gives the leader back control.
- Routes live in world tables (`legends_dungeon_route`, `_segment`, `_point`, `_unit`) installed by `LegendsBots.DungeonRoutes` (default off, restart required; the module owns the tables, and switching it off drops them). `data/sql/world/DungeonRoutes/install.sql` holds every accepted route.
- Routes are read and checked at startup and on `.reload config`: numbering without gaps, at least two points per path, points at most 400 yards apart, corridors of 5-60 yards, a closest pull distance (`min_pull`) of 0 (default) or 8-19 yards, boss segments with a tank spot, a party spot and a 5-40 yard pull range, no unit both pulled and avoided, no boss pulled as trash, one route per map and difficulty (or one per named wing), and the map, difficulty and every creature and game object entry must exist; an interact segment's object must be a door, button or goober without a lock, spawned within 10 yards of its tank spot. A route that fails is refused as a whole with a log line; the rest still load. Sessions already running keep the route they started with.
- `LegendsBots.DungeonClear.Routes` (reloadable, default `574:1`) lists the map:difficulty pairs that may run, or `*` for every loaded route. `.legends dungeon routes` lists what can run now.
- Segment kinds besides `path` and `boss` (no shipped route uses them yet; each was replayed on staging with a test variant of the Utgarde Keep route):
  - `interact`: the tank walks to the segment's tank spot, the party to its party spot, and the tank uses a game object there (up to three tries, 10 seconds apart). The route goes on once the given door is open and the given instance data reads its value, or, with neither given, once the object leaves the state it was spawned in.
  - `wait`: the party holds (at the segment's spots, or where the last segment ended) until a door is open, instance data reads a value (`wait_value`, default 3 = done) and a creature can be attacked (or is dead), whichever the segment gives.
  - Both pause the run with what they are still waiting for once their `timeout` (default 60 seconds) runs out; `resume` waits again. A route whose last boss is followed only by such segments (an exit door) still ends with "dungeon complete".
  - Wings: on a shared map, each wing is its own route with a `wing` name on the same map and difficulty; `start` takes the wing whose route passes nearest to the party.
- Two routes ship: the whole of Utgarde Keep (Normal), from the entrance through Prince Keleseth, Skarvald and Dalronn, to Ingvar the Plunderer (on by default), and the whole of Ragefire Chasm (Normal), from the entrance through Adarogg, Dark Shaman Koranthal and Slagmaw to Lava Guard Gordoth (off until `389:1` is added to the list). Other dungeons and difficulties are refused. A third route, Blackfathom Deeps (Normal), entrance through Ghamoo-Ra, Gelihast, Twilight Lord Kelris and the Fires of Aku'mai to Aku'mai, also ships off (add `48:1`). It has only been run on staging, and it needs the Blackfathom Deeps instance script that unlocks the fires once Kelris is dead. Lady Sarevess, Old Serra'kis and Lorgus Jett are not on it.
- A route whose last segment is a boss runs the whole dungeon: when that boss's encounter reads done, the run ends with "dungeon complete", and `status` keeps reporting the last run's result after the session ends.
- To start, the leader runs `.legends dungeon start` inside the dungeon. The leader must be a human leading a normal party (not a raid, battleground or dungeon finder group). Everyone must be in the instance, alive, out of combat and at least the route's minimum level (68 for Utgarde Keep, 15 for Ragefire Chasm, 20 for Blackfathom Deeps).
- The party needs exactly one bot tank and a healer. The leader must control the tank and every other bot, by the same rule as chat orders: bots the leader added, or random bots that joined the leader's party (for example with `.legends recruit`) and took the leader as master.
- The tank pulls with the best ranged opener it knows: Heroic Throw (level 22) or Taunt (12) for warriors; Avenger's Shield (10), Reckoning (15) or Judgment (5) for paladins; Dark Command (58), Death Grip or Icy Touch (55) for death knights; Provoke (14) for monks; Faerie Fire (28), Growl (8) or Moonfire (3) for druids. A tank with none of these (a warrior below 12, a monk below 14) walks on from the pull spot and hits the target; for such body pulls nothing outside the pack may be within 24 yards of that last stretch either. Only the warrior opener has been accepted on staging so far.
- With no bot tank, `start` names a bot that could switch (a warrior, paladin, death knight, monk or druid of level 10+, alive, out of combat, and for warriors and paladins with a shield equipped). `.legends dungeon start respec <bot>` says what will change, and `... confirm` switches it: to its second talent group if that is already the tank specialization, otherwise with the bot's own `talents spec <tank spec>` command, which replaces its talents. The reply and the end of the next run tell you the whisper that switches it back. With no such bot, the reply suggests `.legends recruit` before entering, or leading the run yourself.
- The other commands are `status`, `pause`, `resume`, `stop` and `routes`. Game masters also have two survey aids: `check` walks every leg of the loaded route for the current map and difficulty from where the GM stands (switched-off routes included), and `path <x> <y> <z>` prints the ground path the bots would walk to a point. Both plan with the bots' navmesh rules (no lava or slime), so a GM's probe shows the bots' path, not the GM's.
- Route tool (staging only): `contrib/playerbots/dungeon_route_tool.py draft <spec>` turns a route spec (`contrib/playerbots/dungeon-routes/*.json`: anchors, boss spots) into SQL rows, walking every leg with a staging GM and listing the creature spawns in each corridor as the draft allowlist; `check <spec>` runs `.legends dungeon check`. Without a GM: `bosses <spec>` lists the map's encounters from the client's `DungeonEncounter.dbc` with matching creature entries and the instance script's `GetData` cases (or says the script keeps boss states, where `encounter_data` stays 0), `lint <spec>` checks that every boss, object and door is spawned on the map, no pulled unit is a boss and every `encounter_data` is a `GetData` case that the script's `SetData` also stores (Blackfathom Deeps' `TYPE_KELRIS` is read but never stored, so it stays 0 there), and `sql <spec>` writes the rows from a spec whose pull lists are all fixed.
- The tank walks the route, picks the next pack, and pulls it from 19-28 yards (closer where a segment's `min_pull` allows, for packs the route only reaches close up). The tank's walk to that spot keeps 24 yards from every other unit and 36 yards from Prince Keleseth. A unit 3 yards or more under water is planned from the surface above it, with its depth counted in the pull range and the margins; pulled from there, it swims up to the tank. A pull spot needs line of sight to the unit two yards up at both ends, and also along the lower lines the server checks for the tank's spells (from the tank's eye height to the unit's hit sphere, and from there back to the tank), so a ranged opener can land. When no pack has had a clean pull of its own for 30 seconds, a pack whose only spots are blocked by other allowlisted units is pulled together with them (up to 5 units).
- The tank never walks toward a pack. Bots fight with their own strategies. Out-of-range or blocked bots move to within 15 yards of the tank. A unit hitting someone else while the tank has no target (an add that went straight for the healer) gets the tank's opener, or the tank attacks it.
- After each fight, the party regroups at the last pull spot and rests. It continues at 70% health with the healer at 70% mana, or a lower bar after 90 seconds. Before a boss the bar is 90% health and healer mana (60% for other casters), or 80/70/40 after 90 seconds. The run also waits, for up to three minutes, until the tank has one of its damage cooldowns ready (Shield Wall or Last Stand for warriors; Ardent Defender, Guardian of Ancient Kings or Divine Protection for paladins; Icebound Fortitude or Vampiric Blood for death knights; Fortifying Brew for monks; Survival Instincts or Barkskin for druids), because a tank that used them on the last trash pack meets the boss without them. A tank that knows none of them does not wait. Only the warrior's cooldowns have been used on staging. In Utgarde Keep, the playerbots Utgarde Keep strategy has the tank use one of them each time Ingvar the Plunderer starts Dark Smash, which stuns the whole party.
- Bosses are pulled from a fixed tank spot while the party waits at its own spot, out of reach. Keleseth is pulled once his patrol comes within reach. Trash near his patrol is held until he walks away. The encounter must be recorded as done before the route moves on; where the instance script keeps no such data (`encounter_data` 0, as in Ragefire Chasm), the boss's death is enough.
- Units with no clean pull spot for 30 seconds, and units whose pull went off twice without bringing them (out of the server's line of sight, or busy with a scripted action), are left alone and named in the status. They still count as obstacles for later walks. Units in another phase (the other faction's NPCs in Ragefire Chasm) are ignored. A patrol that walks out of reach after the tank took its spot is waited for, up to 30 seconds, before the pull is planned again.
- While a session runs, the bots' non-combat strategies that move them on their own are suspended: `follow` and `stay`, and `loot`, `gather`, `quest`, `rpg`, `new rpg`, `travel`, `grind`, `explore` and `move random` where a bot has them. Bots do not loot corpses during a run; loot them yourself. The strategies are restored on pause, stop, finish, or when a member logs out.
- A `follow` or `stay` order to a bot pauses the session, so manual control wins.
- A death outside a fight waits up to a minute for a resurrection, then pauses. A wipe (tank and healer dead) pauses at once. Whispering `summon` revives bots and brings them back.
- A tank or party that makes no progress for 30 seconds pauses with "(stuck?)". A bot with no path from where it stands (chased a unit onto a ledge or into a pool cut off from the navmesh) walks straight back to the nearest route point it can see within 15 yards.
- `interact` sections: the tank uses the object up to three times, 10 seconds apart, until the door or instance data changes, or the object leaves its spawned state or becomes unselectable (a Fire of Aku'mai is spawned lit and only becomes unselectable once used). A locked object is never used; the section waits until the script unlocks it.
- These changes end the session: the party or its leader changing, a member logging out, a different instance, or 30 minutes paused. A member leaving the dungeon pauses it.
- Policy test: `g++ -std=c++17 -Wall -Wextra -Werror contrib/playerbots/test_legends_dungeon_clear.cpp`.

## Bound companions (opt-in pilot)

- `.legends companion bind` randomly claims one eligible, unbound, offline companion of your faction from the operator-enrolled pool, for the current character only. `status`, `summon`, and `dismiss` inspect, activate, and log out that companion. `release confirm` ends the binding and erases its history. Summon needs a solo player or normal party leader outdoors, out of combat and queues, with space in the party.
- Optional `memory` shows up to eight shared milestones privately. `forget confirm` erases them and advances the binding epoch. Only a nearby owner/companion pair in the same normal party can record typed level-ups, boss kills, and PvE or PvP kills of a member. Storage holds up to 64 milestones per binding epoch and contains no chat text.
- `LegendsBots.CompanionStorage` and `LegendsBots.CompanionMemoryStorage` install the character DB schema at startup; memory needs both. Both default off. MySQL 8.0.29+ and `TRIGGER` privileges on the characters schema are required. With binary logging enabled, MySQL can reject trigger creation even when ModuleContent reports success. Verify `legends_companion_owner_soft_delete` in `information_schema.triggers`. If creation fails with MySQL error 1419, have the database administrator install only the trigger DDL from the migration with the application account as definer, then restart the world; do not enable global trust just for this migration. Disabling the migrations preserves bindings, history, and soft-delete cleanup. `LegendsBots.Companion` and `LegendsBots.CompanionMemory` are separate default-off runtime switches, reloadable once the corresponding storage exists. Disabling the companion runtime dismisses active companions.
- Dedicated accounts are reserved by the exact case-insensitive ASCII pattern `LOASVC` followed by digits. Verify no existing player or random prefix collides before upgrading; the namespace is protected even with the module disabled. Never transfer or enroll a real user's alt or a random/addclass bot. Pool enrollment is an explicit offline operator action; the module does not generate bots or populate the pool.

Run `bash contrib/playerbots/test_legends_companion_storage.sh` against a fresh socket-only MySQL instance and fixture characters. It does not use the realm databases. Override `MYSQL_BIN_DIR` and `MYSQL_CLIENT` to use a different MySQL 8.0.29+ install/client. The standalone namespace regression test is `contrib/playerbots/test_legends_service_bot_account.cpp`.

For interactive staging acceptance, use two ordinary 5.4.8 clients and a disposable enrolled bot. Verify the companion appears and disappears in the owner's party UI, follows the owner and participates in ordinary combat, never takes party leadership, and does not reappear after an owner relog until resummoned. Confirm that only the bound character sees milestone recall and that the next owner starts with no history. Repeat with the runtime disabled and confirm that ordinary recruitment still works.

See [the port plan](../../doc/WoW-Legends-Bot-Port-Plan.md) for the coordinator and staging gates.
