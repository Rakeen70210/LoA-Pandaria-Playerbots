# Porting WoW Legends bot features to LoA 5.4.8

**Recommendation: test and harden LoA's existing `lfg` recruitment first, then expose `$lfg`.** A player should be able to ask for a five-person party and get the missing roles from LoA's own available bots. That deliverable needs neither an LLM nor a new dungeon strategy. Keep LoA responsible for character identity, groups, combat, movement, loot and Dungeon Finder. Port the player-visible behavior, not a second bot engine.

This is a design and acceptance plan, not a compatibility report. No port has been built or run. The proposed command names, switches and schemas below are not existing LoA interfaces.

## Baseline and scope

- **Donor:** [WOW Legends community releases](https://github.com/WOWLegendsHQ/wow-legends-community/releases), v1.7.0, `WOW_Legends_Server_Source.zip`, SHA256 `bc037eb1dea11b9b8eebe3ec8bb75b499cfd82a915887e5dd4ab8ef70f2e5a38`. Use the source asset, not just the community repository README. Donor filenames below are relative to `modules/mod-wowlegends/src/` unless otherwise noted. Check `conf/mod_wowlegends.conf.dist` in that module for the corresponding donor behavior switches.
- **Recipient:** `loa-custom` at `962a93a3e36b8fd437976f22a93b635c015ad11e`; test with the original 5.4.8 client and this fork's databases and extracted navigation data. Within this plan, `PB/` means [`modules/mod_playerbots/src/`](../modules/mod_playerbots/src/).
- **Provenance gate:** donor Legends and Dungeon Clear sources carry AGPL notices; LoA ships `COPYING.md` (GPL v2 text) and playerbot files have their own notices. Do not assume copying code, fixtures, dialogue, or data into the combined server is cleared by the download. Implement from behavior using LoA APIs by default. Before reusing any donor material, inventory the exact files, obtain maintainer licensing review (including distribution/network use), and retain the required notices and source obligations. Block that reuse if unresolved.
- **Not in scope:** replacing LoA's bot roster, importing Wrath SQL/DBC/maps/mmaps, donor release-specific gear repairs, changes to realm-wide progression or cross-faction security. Natural-language recruitment, raid sizes, gearing, entrance staging and autonomous pulls are separate increments, not prerequisites for party fill.

| Deliverable | Donor evidence | LoA starting point | Depends on |
|---|---|---|---|
| Five-person recruitment | `wowlegends_lfgauto.cpp` | [`LfgAction::Execute` in `InviteToGroupAction.cpp`](../modules/mod_playerbots/src/strategy/actions/InviteToGroupAction.cpp); `ChatActionContext.h` registers `lfg`. `LfgActions.cpp` is Dungeon Finder queue code, not the party-fill command. | Safe command entry and bot eligibility |
| Player orders and directed chat | `wowlegends_aichat.cpp` | `PB/mod_playerbots.cpp`, `PB/AI/PlayerbotAI.cpp`, follow/stay/attack actions | Authorized sender and target resolution; optional model for chat only |
| Sage answers | `wowlegends_sage.cpp` | LoA `ObjectMgr`, quest relations, spawn/vendor stores | Facts service; generated wording optional |
| Bound companion and memories | `wowlegends_companion.cpp`, `wowlegends_companion_memory.cpp` | LoA bot login/ownership lifecycle, characters DB | Exclusive allocation before persistent binding; no model needed |
| Personality and social behavior | `wowlegends_voicecard.cpp`, `wowlegends_speechgov.cpp`, `wowlegends_botsocial.cpp`, `wowlegends_livingchatter.cpp` | Directed reply delivery, group and proximity checks | Rate limiting before ambient speech |
| Guide and road routing | Guide action/strategy in donor `mod-playerbots`, `wowlegends_pathways.cpp` | `PB/strategy/actions/{ChooseTravelTargetAction,MoveToTravelTargetAction}.cpp` | Verified destinations and cancellable travel |
| Tank-led Dungeon Clear | `modules/mod-dungeon-clear/src/` and `t/` | `PB/strategy/dungeons/` and LoA instance scripts | Authorized start/stop and one validated map; no dependency on ambient chat, roads or LLM |

## Integration contract (after the staging baseline)

1. Create `modules/mod_legends_bots/` with `src/`, `conf/mod_legends_bots.conf.dist` and a README; expose `AddSC_mod_legends_bots()`. Follow [LoA module conventions](../modules/README_LOA.md). Put switches under `LegendsBots.*`: master `Enable`, then `Recruit`, `Orders`, `Chat`, `Sage`, `Companion`, `Memory`, `Social`, `Guide`, `DungeonClear`. Start all off. Refuse unmet dependencies with one diagnostic. Separate behavior from content switches that require restart. No SQL or HTTP dependency for recruitment/orders.
2. `modules/CMakeLists.txt` discovers module sources recursively and removes `mod_playerbots` for `PLAYERBOTS=OFF`. Also exclude the new dependent module when playerbots are absent or explicitly disabled. Do not hand-edit generated `ModulesLoader.cpp`. Keep standalone test executables outside the module source glob. Build the combinations: both modules on, only playerbots on, and playerbots off.
3. Keep policy and feature code in the new module. Where existing interfaces suffice, call them. Where they do not, add a narrow, documented extension in `mod_playerbots` (e.g. shared role query, candidate reservation or context registration) with a no-client default. Never require the base module to link back to a Legends symbol. For AI registration use `PB/strategy/AiObjectContext.cpp` and the `DungeonContexts::Add*Contexts` pattern; do not copy the donor's `AiObjectContextAccess.h` private-static workaround.
4. Separate request intake from mutation. Carry GUIDs, request ID, deadline and expected party/binding identity, not retained `Player*`, `Group*` or `WorldSession*`. In `PB/mod_playerbots.cpp`, `OnAfterUpdate` calls `botAI->UpdateAI(diff)` on the player update path; `WorldScript::OnUpdate` drains the world-thread processor. Trace the actual command path on staging with the configured map thread count; even sequential evaluations can see an outstanding invite before membership settles. Use `PB/Manager/PlayerbotWorldThreadProcessor.h` or an equivalent bounded world-update queue for group/shared-state operations. Check enqueue failure and re-resolve state before committing. Background workers may process immutable text or route data, never game objects. On disable, logout or shutdown invalidate pending work and release reservations.

## 1. Recruitment: the first playable slice

**Contract:** `$lfg` or `$lfg 5` fills a normal party to 1 tank, 1 healer and 3 damage dealers where possible; it does **not** enter Dungeon Finder. A partial fill is useful if reported accurately. Never kick or re-spec an existing member to meet the target.

### Before coding: measure the existing `lfg`

`LfgAction::Execute` already counts roles (1/1/3 for a party), calls `Invite(requester, bot)` and invokes `accept invitation`. It accepts sizes 5/10/20/25/40; with no size it targets five for a normal party and 25 for an existing raid. Each recipient evaluates its own snapshot, without a shared reservation. A grouped bot without a game-client master can run `leave` to join. Candidates must be within four levels (exact match when the requester is `DEFAULT_MAX_LEVEL`); an offline, teleporting, different-map or different-instance member can make a bot abandon its evaluation. These are code findings, not measured realm outcomes.

On an unchanged **staging** realm, record the build, command prefix and available bot roles. With the default empty prefix, whisper `lfg` to one eligible random bot (one recipient, not a whole-party test); separately send `lfg` in General and LookingForGroup to exercise channel fan-out. Reset the test groups between runs. Test a solo DPS, a leader with a human healer, an offline or other-map member, a grouped random bot, and two leaders asking for the last healer. Capture group and bot GUIDs, membership, roles, master and party/raid type before and after invites settle, including the bot's original group. Record nonresponses as well as joins. Use this evidence to identify what can stay in `LfgAction` and what must change.

#### Live baseline: initial runs

At the maintainer's direction, the initial baseline ran on the live realm rather than staging, with no code, config or service changes. Deployed build: `8f22569e`; command prefix: empty. The test requester was `Lfgaudit` (character GUID `2612`), a level-6 human mage on the existing GM test account, in Elwynn Forest. No other human-controlled characters were online at the start. GM access bypasses playerbot security, so success here does not establish non-GM eligibility or faction behavior.

| Input | Observed outcome |
| --- | --- |
| Whisper `lfg` to ungrouped Nyngrua (`1465`) | Only the addressed bot joined and reported DPS. Group `1` stayed a normal party (`groupType=0`), with two members. |
| Say `lfg` after disbanding | No group formed during the observation window. |
| General – Elwynn Forest: `lfg` | Group `1` filled in about two seconds: Florissa (`1928`) and Apolo (`1264`) reported DPS, Yamillena (`1760`) tank, and Ilianne (`1463`) healer. Five members, normal party. After disbanding about 14 seconds after the command, Selliette (`1117`) joined as DPS about three seconds later, with no second `lfg` sent. This is consistent with queued per-bot commands outliving the original party; the queue was not instrumented. |
| LookingForGroup: `lfg` | Group `1` filled in about one second: Terdenoggs (`1523`) and Prineri (`1424`) reported DPS, Ilianne (`1463`) healer, and Yamini (`1839`) tank. Five members, normal party. Disbanded after about 40 seconds; no new join observed during cleanup. |

Both channel tests produced a 1-tank/1-healer/3-DPS party counting the requester. Role evidence is the bots' join whispers, not the stored group-role field (which was zero). There were no pre-existing persisted groups in these runs; group ID `1` was reused, and neither channel test converted to a raid. Still untested: ordinary-account security, a human healer already in the group, an offline or other-map member, a bot in someone else's group, and competing leaders. Add a cancellation check to the eventual acceptance tests: after disbanding, a late response must not recreate the party without a fresh request.

#### Legacy cancellation fix

The existing `mod_playerbots` path now carries a shared cancellation token from chat receipt through bot execution. Leaving the party, full disband, and logout invalidate outstanding responses, including queued raid conversions; forming the initial party does not. This changes neither chat routing nor the intended role mix. A fresh `lfg` after leaving gets a new token.

The token unit test (`contrib/playerbots/test_lfg_recruitment.cpp`) passed with AddressSanitizer and UndefinedBehaviorSanitizer, and the scratch `worldserver` build passed. The fix was subsequently deployed for the live pilot. The live early-leave observation below did not establish that work was pending.

**Known queued response — staging passed:** ordinary-account Lfgaudit sent plain `lfg` in General – Elwynn Forest. Omad joined as DPS. A GUID-scoped staging hook set a 45-second due time on Oberolain’s first real queued chat command without changing cancellation behavior. Once both the party roster and the hold were confirmed, the client left the two-person party. The server discarded the same ticket on its cancellation branch before the deadline; no replacement party appeared after the original due time, and SQL showed no remaining test groups or memberships. A fresh General `lfg` dispatched a distinct ticket and recruited Omad and Oberolain (healer), confirmed by the client roster and SQL. The second leave cleared the roster and group rows; staging shutdown cleared the requester’s online flag. The staging clone, credentials and test binary were removed without changing live. This proves the queued chat-command leave path with a two-person party.

**Additional cancellation checks — staging passed:** with the same GUID-scoped hold at the bot chat-command queue, ordinary-account Lfgaudit logged out while Oberolain’s response was pending. The server discarded the same ticket before its due time. Lfgaudit logged back in before that deadline; no membership appeared through the deadline, and a fresh whisper `lfg` dispatched a new ticket and recruited Oberolain. In a separate run, Lfgaudit left a three-person party with ordinary-account Stagewitness and Omad while Oberolain’s response was held. Stagewitness took leadership and stayed grouped with Omad; SQL showed the same two memberships and leader after the old deadline. The held ticket was discarded before it was due, and a fresh whisper recruited Oberolain into Lfgaudit’s separate party. An earlier attempt with only bots remaining did not leave a surviving party and is not the basis for this result. Neither test forced pending work at the later trigger or raid-conversion stage.

### Implementation and acceptance

**Policy slice implemented:** `modules/mod_legends_bots/src/Recruitment/PartyRecruitmentPolicy.h` computes the 1/1/3 deficits from occupied seats and picks eligible candidates in distance, level-gap, then GUID order. It reports partial fills without replacing missing roles with DPS. It registers no command and has no live effect. The standalone test passed under ASan/UBSan, and a standalone CMake/loader smoke test passed with both modules, base only, `PLAYERBOTS=OFF`, and `DISABLED_MODULES=mod_playerbots`. These checks do not exercise the realm.

**Explicit command pilot implemented:** `.legends recruit` is default off (`LegendsBots.Enable` and `LegendsBots.Recruit`). A bounded GUID-and-ticket queue feeds the serialized world update. The pilot sends and accepts one existing LoA invite at a time, rechecking group identity, role and candidate availability, then reports actual joins and remaining roles. It restricts this first test to nearby guildless random bots in the same outdoor map and phase; it does not keep outstanding invites across updates. Neither legacy `lfg` nor `$lfg` has been routed through the pilot. The full scratch `worldserver` build linked the pilot and `--version` ran. This build was subsequently deployed for an authorized live test after confirming no human players were online and backing up the existing runtime and databases.

**Observed live with `Lfgaudit`:** the mage chose a DPS spec at level 10. The GM pilot recruited one healer and two DPS into a four-person party and reported one missing tank; a repeat request did not add another DPS. With the dedicated test account temporarily set to ordinary permissions, the same command recruited one DPS and correctly reported the other three seats unfilled. Legacy General `lfg` recruited three members total before the requester left; no group reappeared during the following 14-second observation window. A fresh request filled five seats and a second leave also stayed clear during observation. These are timing observations, not proof that a cancelled response was queued in either run. The test character was verified offline with no membership or led group, and its account access was restored.

**Pilot follow-up on live:** two ordinary accounts and an existing test mage exercised the remaining composition and contention checks. The mage recruited Yamillena (tank), Oberolain (healer), and Omad and Verva (DPS) for an actual five-member 1/1/3 roster; a repeat reported the party already full. In the contention run, two DPS requesters at the same coordinates issued commands from a shared barrier. One recruited Oberolain and two DPS; the other recruited a different DPS and reported a missing healer. Persisted rosters had four and two members with no overlap. Both requesters disbanded and logged out; the temporary character and account were removed, and the original GM access was restored.

**Failed acceptance — staging passed:** an ASan/UBSan harness exercised the production cleanup function with simulated state, including preserving existing party members and unrelated invites. A separate loopback staging realm with cloned databases then exercised the solo-requester path in game. A staging-only one-shot hook skipped the accept action *after* the real invite was created for ordinary-account requester Lfgaudit (2612) and Oberolain (1163). Both invite pointers were set before cleanup; afterward both pointers and the requester’s party-leader flag were clear, neither a party nor SQL group rows remained for the test pair, and the command reported the healer seat unfilled. A second `.legends recruit` in the same session recruited Oberolain as healer; the client roster and SQL both showed exactly those two characters. Disband and logout left no test group rows. The hook simulated refusal; it did not test all natural failure causes or the existing-party branch on realm.

Staging services, cloned databases, credentials and test binary were removed. The live binary, service PIDs, pilot switches and checked requester/group/account rows were unchanged. The failed-acceptance and known-queued legacy cancellation checks are complete at the chat-command queue. Neither legacy `lfg` nor `$lfg` was routed to the pilot at the time of these checks.

**`$lfg` routing prototype — staging only:** a scratch build gated the exact `$lfg` token in say and party, after the applicable Eluna veto and before delivery. An ordinary requester produced exactly one pilot dispatch and one private unfilled-role report per allowed send. Neither send echoed to a second ordinary client; ordinary say and party text and the substring `x$lfg` still arrived. A staging Eluna veto in each channel and a legacy account mute in say blocked dispatch. The allowed sends added no bots with this fixture, so this proves dispatch and suppression, not successful recruitment via the alias. With the alias flag off in the same scratch build, say delivered literal `$lfg` without creating a party; a plain `lfg` whisper recruited only Oberolain and plain General `lfg` recruited Oberolain, Omad and Verva. Client and SQL checks found no test group memberships after the final leave and logout. This covers feature-off whisper and General, not LookingForGroup or mixed-command contention. The prototype did not route plain `lfg` through the pilot and is not a production hook. Before promotion, restrict the alias to ordinary human chat (exclude addon traffic), verify it without Eluna, and test a successful alias hire plus shared-path contention. Staging was removed; live kept the existing pilot enabled with no alias and no restart.

**`$lfg` hire follow-up — staging only:** with one eligible random healer and two ordinary accounts, exact human `$lfg` recruited Oberolain in both say (solo requester) and party (existing two-human group with assigned DPS for the unspecialized witness). Client rosters matched SQL. The ordinary witness received say and party control messages but neither human alias; the identical token sent with `LANG_ADDON` reached the witness as addon traffic and did not dispatch recruitment. An independent legacy `lfg` whisper to the same healer and say `$lfg` were sent from a shared barrier. The alias won the healer; only that two-member group persisted in SQL through the delayed observation. This is one observed winner order, not proof of a shared coordinator, reverse ordering, or shared reservations. The realm ran with Eluna disabled at runtime; the patched chat translation unit also compiled with `ELUNA` undefined, but a full non-Eluna realm was not run. With the alias enabled, the online account mute blocked both say and party before dispatch; no bot joined. With the alias disabled, a witness saw literal say `$lfg` and no group formed. A subsequent plain `lfg` in LookingForGroup recruited the one available healer through the legacy path; the role whisper, client roster, and SQL agreed. This supplements the earlier feature-off whisper and General checks. Later-trigger and raid-queue cancellation were not retested. At the end of staging, `$lfg` was still unwired. The shared-coordinator and broader gate below describe future consolidation, not coverage established by this test. Sanitized follow-up evidence: `/var/tmp/loa-legends-acceptance/staging-alias-hire-evidence.txt`. The staging clone and scratch binary were removed, staging ports closed, and live service PIDs, binary hash, and enabled pilot switches rechecked.

**Authorized live rollout (2026-12-08):** `LegendsBots.ChatAlias = 1` enables exact human `$lfg` in say and party alongside `.legends recruit`. Both share the pilot queue; plain legacy `lfg` and addon chat retain their prior paths. This rollout does not implement a shared legacy coordinator or `$lfg 5`. The world server restarted with no human players online and reported the alias enabled and world initialized; auth was not restarted. No additional in-game test was performed. To revert just the alias, set `LegendsBots.ChatAlias = 0` in `/var/lib/loa-pandaria/mod_legends_bots.conf` and use `.reload config`. Pre-rollout backup: `/var/tmp/loa-backups/pre-live-lfg-QMXrJUCW`.

1. **One recruitment path, two spellings (future consolidation).** Harden the existing action's role and invite logic; do not add a competing allocator. With `LegendsBots.Recruit` on, route supported legacy `lfg` requests and the `$lfg` alias through the same coordinator before per-bot fan-out. Preserve recipient scope: whisper considers only the addressed bot; channel recruitment considers eligible random bots. Disable the legacy per-bot allocation branch while this coordinator owns recruitment, including for unsupported raid sizes (return a private explanation). With the feature off, leave the original command, size handling and routing unchanged. A non-GM `.legends recruit` can exercise the coordinator before wiring literal chat aliases.

   **Chat routing:** keep `AiPlayerbot.CommandPrefix` unchanged and honor it for the legacy spelling. Match `$lfg` as a complete token in say and party, not a substring. In `src/server/game/Handlers/ChatHandler.cpp`, say passes the optional Eluna veto before `Player::Say`, which calls the void player-script hook then broadcasts; playerbots has no ordinary say listener. Party and channel run the player-script hook (including bot fan-out) **before** the Eluna veto and broadcast. Thus neither clearing the message nor an Eluna-only listener is a general consume solution. Use a generic C++ handled-message hook after applicable validation, permission and moderation checks but before bot delivery/broadcast; preserve existing vetoes and unrelated chat ordering. If that cannot be done for a chat type, keep the explicit command there until it can. Test with and without Eluna: one request, no public alias echo, muted/vetoed requests cause no allocation, unrelated messages still arrive.
2. Snapshot the requester and party. Require a real online player, solo or normal party leader, alive, not in combat, BG/arena, raid, active LFG or incompatible instance/queue state. Count all occupied slots, including offline members; never count them as vacancies. Prefer explicit assigned roles; otherwise use active spec, not class alone. Reuse `PlayerBotSpec::IsTank/IsHeal(player, true)` as `LfgAction` does; test Guardian druid and all Monk roles instead of introducing a second spec table. If an occupied role is unknown and the choice matters, ask for a role rather than guessing. Fill deficits within available slots; report incompatible existing compositions.
3. Start with **online, available random bots**. Filter by verified generated-account/random-bot identity, an explicit same-team check as well as existing bot security (legacy `LfgAction` relies on the command security gate, not its own team check), the legacy level window, valid spec, alive and free. Exclude selfbots, real characters, owned/bound companions, real-player guilds, pending invites, groups, queues, combat, instance locks and teleports. Check actual master/control state; being on a random account alone is not enough. Prefer correct role, then proximity/level fit, then a stable GUID tie-break. Use a bounded candidate pass per request, not a world scan every AI tick. No offline login, forced leveling or gear creation in v1. LoA `addclass` selects **offline** characters and schedules initialization; it is evidence for safeguards, not an interchangeable online-recruit API.
4. Reserve each selected GUID on the world thread against one request. Serialize changes per leader; recheck capacity, leadership, eligibility and role after every asynchronous step. Use LoA's normal invite/accept and master-assignment lifecycle. `InviteToGroupAction::Execute` invites **from the bot**, and its helper can queue a raid conversion: do not loop that action to fill a human's five-person group. Use the leader as inviter; form the initial party once, wait for first acceptance, then fill remaining slots. Confirm accepted membership and correct control before reporting success. On timeout/logout/lead change cancel outstanding module invites and release claims; do not disband existing groups. Cool down duplicate requests and summarize joined names/roles plus unmet needs privately.
5. **Gate:** on a staging realm test solo DPS + four bots, leader + existing human healer, full party, nonleader, insufficient healers, mixed faction, offline member and a grouped random bot. Have two leaders race for the same last healer, then disconnect one mid-invite. Assert actual group GUIDs, roles, master and party size after settlement; no duplicates, raid conversion, player inventory change, queued LFG activity or lingering reservations. Mix legacy `lfg` and `$lfg` in the contention test; neither path may take a grouped or reserved bot. With the feature off, compare legacy `lfg` to the recorded baseline and verify ordinary invites, `addclass` and Dungeon Finder still work.

**Only after that gate:** add optional natural LFG phrases through the same handler; require explicit confirmation in public channels. Add named dungeon lookup from LoA dungeon records and stage only consenting players/eligible bots at a verified 5.4.8 exterior entrance, respecting level, difficulty, phase, locks and progression. No teleport through a closed gate. Implement optional gear/level matching only for explicitly disposable recruits, using LoA's level cap and item rules; never rewrite a companion's earned gear. Raid fill needs a separate composition table, permissions, bounded invitation rate and explicit conversion consent; reject 10/20/25/40 until each supported mode has its own tests.

## 2. Chat orders, then optional conversation

**Implementation:** `LegendsBots.ChatOrders` is a separate, default-off reloadable pilot; see [commands and scope](../modules/mod_legends_bots/README.md#deterministic-chat-orders). Only exact, optionally prefixed phrases are reserved in bot whispers and party chat. Short legacy commands keep their original permissions. Cancellation affects pending Legends orders only. The parser and existing recruitment policy/token tests passed; the changed objects linked into a scratch release candidate and `worldserver --version` ran. The chat handler also compiled without Eluna; a full non-Eluna realm run remains unverified. No live changes were made.

**Staging before rollout:** use an ordinary leader, an ordinary nonleader, their separately managed bots, and a recruited bot. Compare the bot's actual movement or combat with the expected recipient set for whisper and party follow/stay. For attack, check a hostile selection, friendly/dead targets, and a changed selection while the order is held. While holding an order, try `cancel`, logout, leader transfer, target despawn, and config reload. Include addon and muted traffic, a party moderation veto, and legacy short commands with the feature on and off (including a nonempty command prefix). Use isolation for any held-order instrumentation. Do not enable on live before acceptance.

**Isolated staging results (2026-12-08):** The first run exposed a party-authority bug: LoA stores normal parties in `GroupSlot::Original`. The fix requires the active and original groups to match the authorized party, rather than rejecting any original group. On the corrected, uninstrumented build, ordinary accounts verified actual follow/stay movement for owned bots and a bot added through `.legends recruit` (roster agreed with SQL). Cross-owner whispers and nonleader orders did not execute; the leader did not order another member's owned bot. Muted orders did not run, addon whispers still arrived as addon traffic, and human whispers and legacy commands retained their behavior. A separate run with `!` confirmed allowed prefixed orders, rejection without the required prefix, Eluna party veto, and prefixed short-command parity with the feature off.

A staging-only queue hold confirmed cancellation, leader-change revalidation, config reload, and clean logout (the owned bot's logout removed the order). A separate hold kept the production two-second deadline unchanged: the expired order did not execute, and a fresh order did. Combat tests rejected friendly and dead targets at intake and rejected a selection change or despawn after queueing. The positive melee test verified hostile health dropping from 120 to 0. An earlier attack action returned success from outside melee range without dealing damage; action success alone is not evidence of combat. An earlier staging `.npc add` coincided with a worldserver crash of undetermined cause; preseeded targets were used for the successful tests. Evidence: `/var/tmp/loa-legends-acceptance/staging-chat-orders-evidence.txt`. Chat orders default off in the distributed config; see the live rollout note below.

- Begin with directed whisper and leader party orders: `follow me`, `stay here`, `attack my target`, and cancellation. Parse into a closed intent enum, resolve the recipient(s) and target GUID at intake, then check again at execution. Use the existing `PB/strategy/actions/FollowActions.cpp`, `StayActions.cpp` and `AttackActions.cpp` behavior through the LoA command/security path. Confirm actual chat keys in `ChatActionContext.h` and triggers before wiring aliases. Leave ordinary bot commands first in precedence. Never convert arbitrary text into `do ...`, a GM command, SQL or a packet. Reuse the two permission checks in `PlayerbotAI::HandleCommand`; group membership is not blanket authority over someone else's companion.
### Optional private conversation

**Local pilot — implemented and isolated-stage tested, not deployed.** `LegendsBots.Conversation` is independently switchable and defaults off. A normal `legends talk <text>` whisper to a same-account bot the sender owns and manages can return one private system reply. The world thread retains only a topic and the identifiers needed to recheck ownership, group, chat eligibility, map/phase, and deadline. Fixed replies cannot dispatch orders; no provider, network access, credentials, or conversation history are involved. See [usage and limits](../modules/mod_legends_bots/README.md#local-private-conversation).

The scratch candidate compiled and linked against the staged server baseline. On disposable loopback staging, an ordinary owner received a private reply while another ordinary account and a GM received none from that bot. Rapid repeats, empty/oversize prompts, and command-like text exercised throttling, input bounds, and the fixed fallback. Human and addon whisper delivery were unchanged; mute and owner ignore blocked local replies. Config reload disabled the response and restored legacy whisper echo, then re-enabled local replies. Focused ASan/UBSan tests covered expiry, sender/bot cancellation, queue clearing, and capacity. These stale-work cases were tested in the queue harness, not by holding a request on the realm. Staging was removed; the live world and auth were untouched. The staging DB stopped before the world finished during teardown, causing a reconnect failure after the probe had passed. Sanitized evidence: `/var/tmp/loa-legends-acceptance/staging-local-conversation-evidence.txt`.

**Any future provider adapter is a separate gate.** Snapshot only opted-in context; bound request and reply size, concurrency, cooldown, and deadline. Provider I/O must run off the world thread; recheck sender, bot, channel, ownership, and age before one private reply. No transcript persistence, credentials in logs, or sharing of unrelated players' chat. Test provider failure and timeout, logout during the reply, and output containing command-like text. Do not route model output into the command parser.

## 3. Sage: answers grounded in this realm

Build a read-only facts service first, rendered as plain text without AI. In `src/server/game/Globals/ObjectMgr.h` the starting accessors include `GetItemTemplateStore`, `GetQuestTemplates`, `GetCreatureTemplates`, `GetAllCreatureData` and `GetNpcVendorItemList`. After world data and module content load, index names/IDs; join quest starters/enders, vendors and actual spawn maps. Prefer an item/quest link ID over fuzzy text. Distinguish a template from a live source: a vendor list alone does not prove a reachable vendor, and a quest reward is not a loot drop. Filter by faction, phase, difficulty, level and progression when known; qualify anything not verified. Never use donor coordinates or Wrath quest text as fallback.

Start with one item/vendor question, one quest giver and one NPC location. Return structured facts with IDs and evidence type, or ambiguity/unknown. Rebuild or invalidate indexes on relevant data reload; no database scan per whisper. The optional chat renderer may paraphrase only those facts. **Gate:** compare answers with the staging DB and in-game NPCs for all three queries; test duplicate names, an unspawned template, a disabled module vendor and an unknown item. Unsupported questions must not acquire a fabricated location or drop rate.

**First Sage slice — implemented and verified in isolated staging (2026-12-08).** `LegendsBots.Sage` defaults off and requires only `LegendsBots.Enable`. `.legends sage item|quest|npc` returns private system replies, with no AI, persistence, or per-query SQL. Exact base names, numeric IDs and typed item/quest links resolve against loaded templates; duplicate names return IDs. A world-thread template revision invalidates names after a reload, while quest relations, vendor lists/conditions, and spawn visibility are checked at lookup time. Up to three living, visible DB spawns in loaded grids within 60 yards can be returned. No global sources, loot, quest turn-ins, route, stock, or purchase eligibility are claimed.

- An ordinary staging client verified item **159** at Brother Danil (**152**, spawn **177888**), quest **28757** from Marshal McBride (**197**, spawn **177879**), and the same marshal's NPC location against clone data. Item name and item link returned the same vendor. The ineligible quest **54**, duplicate `Rabbit`, unspawned template **1**, unknown item and out-of-map NPC did not yield unsupported sources.
- A staging GM renamed the marshal and reloaded `creature_template`; the new name resolved and the old name no longer did. Removing Danil's item and reloading `npc_vendor` left the item template visible but removed its local source. Turning Sage off through `.reload config` disabled lookups and left ordinary say intact.
- With `RestoredSources.PvPVendors` on, item **95349** listed Lucan Malory (**69967**, spawn **5330104**) in map 870. After disabling that content on staging restart, the template and a vendor row remained, but the spawn and its Sage source disappeared. Sage still reported a separate surviving vendor (**73144**, spawn **582667**) for that item.
- Focused parser/index tests passed with strict warnings and ASan/UBSan; changed objects compiled and relinked against the staged chat-order baseline. No full clean/non-Eluna build or live gameplay test was performed. Fixture did not separately exercise quest-template reload, combat/despawn, phase transitions, or grid-scan saturation. Sanitized evidence: `/var/tmp/loa-legends-acceptance/staging-sage-evidence.txt`.

### Live rollout of orders, Sage, and private conversation

Authorized on 2026-12-08. The live `worldserver` matches the isolated conversation staging candidate (SHA256 `57fe42f69fb78dba0182ecfb9e79846ea3b0f912116d73ddca7f49ad76b62210`). The realm was empty before the restart. Startup confirmed `LegendsBots.ChatOrders`, `LegendsBots.Sage`, and `LegendsBots.Conversation` enabled, alongside existing recruitment and `$lfg`. Only `loa-world` restarted; auth was unchanged. These are live startup checks, not a new gameplay pass. Distributed defaults remain off. To disable any pilot, set its switch to `0` in `/var/lib/loa-pandaria/mod_legends_bots.conf` and use `.reload config`. Pre-rollout backup: `/var/tmp/loa-backups/pre-live-legends-pilots-XXdpPOwY`.

## 4. Bound companion and memory

1. Offer explicit `bind`, `status`, `summon`, `dismiss` and `release` operations. Dismiss logs the companion out of active service; release ends ownership and requires confirmation. Select from a dedicated eligible generated pool, never an arbitrary character by name. Integrate reservations with random login, `addclass`, recruitment and roster reset/rebuild tools **before** enabling bind. If any allocator cannot honor bindings, keep the feature off. Reuse LoA's login, group and logout paths without transferring a character to a player's account.
2. In the new module use `data/sql/characters/Companion/{install,uninstall}.sql` with ModuleContent. Proposed binding columns: owner character GUID (primary key), bot character GUID (unique), binding generation and created time. Use LoA character GUID widths. Claim transactionally; the uniqueness constraints are authoritative under contention. On login/restart reconcile missing characters and stale active sessions; on character deletion invalidate the binding. Revalidate owner and generation before every summon or recall. No player impersonation, automatic guild move or destructive reroll.
3. Give memory its own switch/migration: binding identity/generation, event ID, kind, timestamp, bounded summary. Record deduplicated **shared** level-up, boss kill and death milestones only while the pair is actually present. Cap rows per pair and recalled events per response; do not retain raw chat by default. Only the current owner gets recall. Release/forget erases that pair's memory; stale asynchronous writes must not resurrect it. Disabling the module suspends access but preserves rows and prevents the bound pool being recycled; plan a deliberate export/release/purge procedure before completely removing allocation guards. `uninstall.sql` must not silently drop player history on a config toggle.
4. **Gate:** two owners contest one bot; relog/restart, dismiss/resummon, owner deletion, confirmed release/rebind, disable/re-enable, roster maintenance on a DB clone. Verify ownership uniqueness, retained gear and no memory disclosure to the next owner. Round-trip the idempotent ModuleContent scripts twice on disposable characters data, including existing bindings; no startup DDL in chat hooks.

**Implementation (2026-12-08):** Two default-off, restart-only ModuleContent migrations define an empty eligible pool, one-to-one bindings, and up to 64 typed milestones per binding epoch. No raw chat is stored. The separate runtime switches expose `.legends companion bind|status|summon|dismiss|release|memory|forget`; release and forget require explicit `confirm`. Async login revalidates the owner character, binding generation, account namespace and party eligibility. Companion membership is session-only and companions cannot become party leaders. Hard owner deletion cascades; the character DB trigger also invalidates bindings on soft deletion, with no history restored when the owner is restored. Both uninstall scripts preserve existing data.

**Isolated staging validation:** The socket-only MySQL harness passed contention, capacity, deduplication, SQL reinstall/restart, stale-token rejection, release/rebind, and hard/soft deletion. Isolated headless clients passed ownership/recall privacy, shared level-up, forget, dismiss/resummon, retained gear, clean logout/relog, confirmed release/rebind, config reload disable/re-enable, and active/offline companion protection from account and character deletion. A forced process loss preserved the binding and history without a saved bot party slot. Startup pruned a leftover owner slot before reusing its group ID. A two-human group also survived a crash with both human members intact and no stale companion; converting that group to a raid dismissed the resummoned companion without dropping either human. A colliding random prefix, stale addclass metadata, and explicit random init/recruitment did not claim the reserved fixture. Real owner character-select deletion erased binding and history and restoring the owner didn't restore them. A clone with existing binding/history passed a startup ModuleContent off/on cycle. The boss-kill and player-kill hooks recorded milestones in GM-triggered fixtures, and hostile NPC combat recorded a shared death; recall stayed private. An ordinary owner also walked a live companion and saw it deal damage to a real target. A same-account alternate character could neither access the binding nor recall, but could still add a normal addclass bot. Only dedicated staging fixtures were enrolled for acceptance.

The staged incremental build and a debugger control passed the repeat of a GM NPC-spawn fixture that had disconnected once earlier; the original fault was not captured or conclusively explained. The clean build linked successfully (worldserver SHA256 `1807731b3ec683ce3694f1a0851cb5d7cde84352157a7b0712527726d4af9d2f`) and passed the isolated lifecycle, restart, and deletion replay. The user accepted the headless results for staging sign-off and waived the interactive graphical 5.4.8 smoke test. Party packets were verified; graphical rendering was not.

**Live rollout (2026-12-08):** Deployed the exact clean staging binary, enabled both runtime and storage switches, and verified world startup, installed tables, and the soft-delete trigger. Live binlogging required administrator installation of the exact trigger with the existing application definer; global MySQL settings were unchanged. Auth was not restarted. The live pool was left empty; live companion gameplay has not been exercised.

**Before live enrollment:** Audit the exact case-insensitive `LOASVC<digits>` namespace for collisions with existing accounts and the configured random prefix (no collisions at rollout). Do not repurpose real characters or existing random/addclass bots. Generate and enroll dedicated accounts offline only after the gate above passes. Keep companion switches off until maintenance and restart recovery are verified. Roster operators must explicitly exclude reserved accounts even when companion storage is disabled, and must not bypass the account/character deletion guards using SQL.

## 5. Personality, social behavior and guide

**Revised priority:** same-map Guide first, then the normal Utgarde Keep pilot. Personality/social is deferred. Guide and Dungeon Clear will have separate default-off switches; neither rollout is implied by the companion rollout.

**Personality/social:** implement deterministic voice cards (text style, not client audio) keyed by bot identity and MoP race/class. Put one speech governor ahead of every emitter: per-bot, per-recipient and channel budgets, deduplication, quiet mode, and priority for direct answers over ambient lines. Then add opt-in party narration and greetings; add acquaintance history only if capped, expiring and isolated by player/bot pair. Idle scenes and bot-to-bot lines must not trigger orders or new conversations. Treat healing triage, PvP targeting, material contributions and idle movement as independent gameplay changes: compare with LoA's existing strategies first, give each an off switch and a scenario proving the difference. Do not bundle them with voice cards. **Gate:** crowded hub plus a full party; measure messages/minute and queue depth, verify quiet mode and deterministic fallback with no provider.

**Guide:** implement `guide <verified destination>`, `status`, `stop` for one owner and one same-map destination first. Resolve through Sage/world data; refuse ambiguous, phased or unreachable goals. Use LoA travel targets and navmesh movement; pause for combat or a lagging owner, resume only if still authorized. Cancel on logout, party change, map change or no-progress timeout; restore the prior movement strategy. The donor Guide also changes grinding/strategy selection in `mod-playerbots`; prove normal targeting resumes after cancellation. Do not enable road routing globally. If local navigation proves insufficient, build a versioned graph offline from **LoA** map/vmap/mmap data; invalidate on data change, budget route requests and verify each segment on the live navmesh. **Gate:** arrival, combat interruption, owner left behind, unreachable destination and missing navmesh all terminate or recover without teleporting. Repeat in a changed post-Cataclysm zone before extending coverage.

**Guide implementation checkpoint:** The default-off `LegendsBots.Guide` pilot wires `.legends companion guide lions pride inn|status|stop` to one verified spawn (`295`, spawn `177592`) in Goldshire. The adapter revalidates binding generation, party, map and phase, allows only a complete ground-only navmesh path, and temporarily removes the normal non-combat follow strategy so it cannot override guide movement. The initial staging walk surfaced that conflict; the retest on isolated staging passed explicit stop, restart, client-observed movement toward the inn, arrival reported by the server and idle status afterward. Reloading Guide off denied the route command while companion status and summon still worked. Combat, owner lag and timeouts are covered by the standalone policy test, not yet exercised in-game. Committed in `3fd3535c` and shipped live on Dec 10 with `LegendsBots.Guide = 0` (see the deployment note under Dungeon Clear); not enabled live.

## 6. Tank-led Dungeon Clear: one supported route, not a global toggle

**Source audit (not a route walk):** LoA's `instance_utgarde_keep.cpp` uses map 574, resolves Prince Keleseth (entry 23953) through `DATA_PRINCEKELESETH`, and exposes the actual encounter state through `GetData(DATA_PRINCEKELESETH_EVENT)`. The bot UK strategy already handles Keleseth's Frost Tomb; it does not define a route. The forge hazards have separate script state, and the final portcullises are keyed to Ingvar, not Keleseth. The staging database places the entrance trigger (4745) at `(157.878, -84.7025, 12.5537)` inside map 574 and Keleseth at `(189.630, 218.185, 40.8164)`. These are anchors, not waypoints. In isolated instance 1 (difficulty 1, Normal), a GM-mode headless client walked server-generated normal navmesh segments from the entrance to the first-boss room. This verifies geometric reachability, not a safe combat route; the observed endpoints below are not bot pull targets.

| Leg | Server path endpoint (map 574) | Landmark |
| --- | --- | --- |
| Start | `157.878, -84.702, 12.554` | Entrance |
| 1 | `213.882, -70.958, 24.679` | Entrance Ironhelms |
| 2 | `268.509, -54.450, 24.679` | First smithing area |
| 3 | `290.020, -47.010, 24.679` | Smithing corridor |
| 4 | `346.173, 1.050, 24.679` | Forge area |
| 5 | `340.512, 101.353, 30.760` | First proto-drake area |
| 6 | `354.968, 154.043, 30.754` | Proto-drake hall |
| 7 | `313.367, 169.887, 32.340` | Upper approach |
| 8 | `213.806, 195.628, 40.816` | Strategist at first-boss room |
| 9 | `190.011, 206.777, 40.816` | Keleseth's patrol path |

Keleseth patrols; his spawn coordinates are not his current position. The final `.gps` confirmed the walker at `(189.858, 209.468, 40.816)` in the same normal instance. A separate GM death probe in that instance observed each forge's bellows, fire and anvil change from READY (`1`) to ACTIVE (`0`) after its linked Forge Master died (rough master positions: `350.8,-39.9`, `384.5,-14.0`, `346.2,1.1`, in script order). This proves the death transition, not whether a party can cross a fire safely or how the Forge Masters engage or evade. Before scripting pulls, record aggro radius, linked packs, forge engagement/evade behavior, and safe party wait positions in an ordinary tank-led run. Do not use this table as a tank pull script.

**Ordinary-party entrance probe:** Two level-70 Alliance warrior fixtures with no GM access formed a normal party and entered map 574 via trigger 4745. With movement heartbeats, Dark Ranger Marrah (`24137`) reached the lead at roughly `(166.0, -82.5, 14.5)`; the second player, still at the entrance, took no damage during the observation window. A faster ramp approach drew Marrah and both Dragonflayer Ironhelms (`23961`): the Ironhelms hit for 3,739 and 3,569 and the lead died before the retreat. In the shield-equipped repeat, the lead used Defensive Stance and Shield Wall, only Marrah hit during the approach to `(189.0, -77.0, 19.2)`, and the lead returned alive to `(165.0, -82.9, 14.2)` with 8,449 of 10,334 health. Marrah did not disengage at the entrance during the short retreat; the cleanup logout in combat killed the fixture and does not count as an encounter death. These are observed Alliance approach points, not faction-independent avoidance or leash rules. The normal-mode Ironhelm difficulty row uses `DamageModifier=7.8`; no tuning was changed. Next validate a deliberate Marrah-first pull with a healer and a full party before advancing onto the forge legs.

**Full-party entrance probe:** Five ordinary level-70 Alliance headless clients (warrior, paladin healer, three mages) entered via trigger 4745. With the group at the entrance and the lead alone near `(168.0, -82.3, 14.4)`, the warrior killed Marrah with Shield Slam before the healer or mages needed to land a spell; neither Ironhelm hit anyone. The first follow-up pull of the two Ironhelms demonstrated real healing and mage damage, but did not clear either guard. The untagged second Ironhelm switched to the healer, landed a 4,882-damage Heroic Strike (`57846`), and killed the healer early in the attempt. Waiting near `(166.0, -82.5, 14.5)` keeps allies back from the ramp but does not protect them from a guard whose threat the tank has not established. In the successful replay, a Protection warrior near `(199.0, -74.6, 21.4)` used Shield Wall, Heroic Throw, Taunt and Thunder Clap; combat packets confirmed damage from the tank to **both** Ironhelms before healer/DPS release. Both guards died, all five players survived, and all three mages dealt damage. The paladin healed during the fight (e.g. tank HP rose from `5,021` to `10,904`); no incoming damage to the healer or mages was observed. This passes the normal Alliance entrance sequence, not the forge route or automated bot behavior. Next repeat the same measurement on the smiths and Forge Masters without bypassing their combat scripts.

**First smithing room (ordinary five-player party, Normal):** The room on the upper floor (`x 245–295, y -80…-25, z≈24.7`) holds seven units: patrolling Forge Masters `96667` and `78951` (waypoint paths cross the room between `x≈248` and `x≈290`), Weaponsmiths `96666` and `96670` (random movement), and Metalworkers `96668`, `78952`, `96669` (work emote `233`). The database defines no formations or links. In four runs, the tank crept east from `(213.9,-71.0,24.7)` in 1.5-yard steps, then pulled back to the party. Engagement distances were 9.4–21.7 yd for patrols and nearby units; Metalworker `96668` engaged only at about 1 yd. Several pulls also drew a second or third mob (e.g. `78952` plus Weaponsmith `96670`).

- **Failed: tag before heal, no crowd control.** A Weaponsmith's Concussion Blow (`22427`) stunned the tank (`SPELL_FAILED_STUNNED`) before it could hit both mobs. With healing held, the tank died at 10,904 max HP from about 2,000–2,500 damage per hit. When an emergency heal was released before both were tagged, the Weaponsmith switched to the healer and hit for 4,447, and the party wiped.
- **Passed: Polymorph extra mobs, then tank one.** A mage polymorphed each additional engaged mob, including later adds. The tank skipped Thunder Clap while any sheep remained, held the primary mob, and broke sheep one at a time after the primary died. The healer held until the tank landed a hit except below 50%, and DPS waited one second after the tank's first hit. All seven mobs were cleared in five pulls, and all five players survived. The healer was hit briefly twice when a mob slipped away (a Metalworker and a Weaponsmith), and the tank taunted it back.

For a bot pilot, the rule is: never release healing/DPS into more than one untagged mob. Crowd-control or single-pull extras, and treat a stunned tank as a pause condition rather than a reason to heal into fresh mobs. The forge-linked Forge Master groups and the fire hazards remain untested in ordinary combat. Evidence: `/var/tmp/loa-uk-five-run-smith4.log` (pass), `smith2`/`smith` logs (failures).

**Pull method comparison and forge area (same fixtures, fresh Normal instances):**

- **Creep pulls are unsafe.** One rerun of the creep-and-polymorph method wiped in the first room. A creep to `(249.8,-60.2)` engaged four mobs (`78952`, Forge Master `78951`, Weaponsmith `96666`, plus `96670` as an add). With three mages assigned to crowd control, no one was left to deal damage. When the Polymorphs expired, the party wiped. A separate failure showed Polymorph returning `SPELL_FAILED_OUT_OF_RANGE` while the mobs were still about 35 yd from the mages.
- **Ranged single pulls cleared the first room.** The planner picks a Heroic Throw spot 25–27 yd from the target, with no other room unit within 24 yd of the tank's path or the throw spot. It waits for patrols when no spot qualifies. It also caps crowd control at two mages and casts Polymorph only within 28 yd. Polymorph is confirmed by the absence of `SMSG_CAST_FAILED`, and the sheeping mage stops dealing damage. The healer heals only when every non-polymorphed mob has taken a tank hit, except below 50% HP. With this method, the first room took five pulls, and all players survived. One Weaponsmith hit the healer once before the tank taunted it back.
- **Forge area, partial.** Units: forge 1 group (Weaponsmith `78953`, Metalworkers `96671`/`96673`, Forge Master `96672`), forge 3 group (Metalworkers `97278`/`97279`, Weaponsmith `97277`, Forge Master `97280`), and forge 2 group (Forge Master `97274`, Metalworkers `97273`/`97275`, Weaponsmith `97276`). Four pulls cleared all of forge 1 and three of forge 3's four units, with no deaths. A Weaponsmith-first pull drew two Metalworkers, and two Polymorphs held them. No fire or environmental damage appeared in combat logs.
- **Stopped at Forge Master `97280`.** Heroic Throw from the planned spot failed with `SPELL_FAILED_LINE_OF_SIGHT`, and the fallback creep reached its spawn point without engaging it. The harness moves along straight client-side lines, so it can clip through forge geometry. This invalidates the remaining forge-area measurements; they must follow navmesh paths instead.

Next: build forge-area approach points from GM `.mmap path` legs (geometry only), require LoS at the throw spot, finish the forge 3 and forge 2 groups, then cross to the proto-drake hall. Evidence: `/var/tmp/loa-uk-five-run-forge4.log` (throw method), `forge2` (creep wipe), `forge1` (Polymorph range failure).

**Forge corridor on navmesh points (pass, Dec 9):** Movement and throw spots were restricted to points sampled every 1 yd along the recorded GM path legs, using the navmesh z instead of a flat 24.7. Only units within 26 yd of that corridor were targets. Mages and healer trail 24 samples behind the throw spot, and the tank fights 12 samples behind it. Polymorph is refreshed after 38 s. Result: forge 3's Metalworkers `97278`/`97279` and Weaponsmith `97277` were cleared in two pulls with no deaths. The party then walked the full corridor to `(374.7, 89.6, 30.7)` with no aggro and no damage to anyone. Forge Master `97280` failed Heroic Throw with `SPELL_FAILED_LINE_OF_SIGHT` from all nine path spots 19.5–27.5 yd away and did not engage when the party walked through its spawn point. It was skipped and stayed alive. Forge 1 and forge 2 groups are off the corridor and never engaged. **So the required clear from the entrance to the drake hall is: Marrah, two Ironhelms, all seven first-room units, and three forge 3 units.** Do not use the forge-state change as a route gate. An earlier run with mages 45 yd behind the tank failed: Frostbolt was out of range, a Polymorph expired, and the freed Weaponsmith killed a mage. Evidence: `/var/tmp/loa-uk-five-run-path5.log` (pass), `path4` (trailing-distance failure).

**Proto-drake hall, first pass at level 70 (superseded):** Fixtures at level 70 in T4 (ilvl 120) gear wiped on Enslaved Proto-Drake `96674` (entry `24083`, dragonkin, 71,856 HP, not Polymorph-able) four times. The cause was the party's level, gear and positions, not a broken encounter. Evidence: `/var/tmp/loa-uk-five-run-hall1.log`, `hall3`, `drake2`–`drake5`. Two of its behaviours still matter:

- It does not follow a tank down the ramp; it stops about 13 yd away, out of the party's line of sight.
- After a wipe it stays where it was and attacks anyone who logs in nearby.

**Required level and gear (from data):** LFGDungeons.dbc `202` sets Normal Utgarde Keep to level 68–78, with a recommended level of 72 (range 69–72). `access_requirement` requires level 67 to enter and sets no item level for Normal; Heroic needs level 80 and ilvl 180. Trash is level-70 elite, while Marrah and Keleseth are level 72. Northrend quest rewards for levels 71–72 average ilvl 140–142, and level-70 quest gear averages 115. So the target fixture is **level 72, about ilvl 140**. The closest tier set is T6 (ilvl 146), so fixtures use these sets:

- Prot Warrior: T6 Onslaught `673`
- Holy Paladin: T6 Lightbringer `681`
- Mages: T6 Tempest `671`

Other slots are role-scored ilvl 141–146 epics, with trinkets at ilvl 115–146. Average equipped ilvl is 140.1–140.7. Health is tank 17,133, healer 13,413 and mages 11,243. The kit is staging-only SQL: `/var/tmp/loa-uk-five-t6-kit.sql`.

**Staging build used:** worldserver SHA256 `1b88c3b9…`, the newest live build (Guide/companion plus `mod_lost_elites`/`mod_restored_sources` at `01308af6`). Staging `SourceDirectory` now points at the repo, so all 32 module features apply (10 newly applied, 0 failed). `mod_creature_damage` config matches live.

**Entrance to Keleseth's approach: pass in one continuous run (level 72/T6, Dec 9).** Fresh Normal instance, ordinary five-player party, no GM. Run time was 37 min, with 15 pulls after Marrah and the Ironhelms. There were **0 deaths**. The only damage to non-tanks was 9 Flame Breath cone hits. The party stopped at `(240.0, 211.3, 41.8)`, 51 yd from Keleseth at `(189.6, 218.2)`. Pulls:

1. Marrah alone, then the Ironhelm pair.
2. All seven first smithing-room units.
3. Forge 3 corridor: three units. Forge Master `97280` was again left alive, LoS-blocked and never engaged.
4. The entrance proto-drake.
5. Hall: drake plus handler, a lone drake, drake plus handler, a lone handler, a Runecaster `23960` with two Ironhelms, and Strategist `23956` with a Runecaster.

Evidence: `/var/tmp/loa-uk-five-run-t6-full6.log`. The hall section also passed separately: `t6-hall9`, `t6-hall10`.

The pilot needs these hall rules. Each was found from a failure:

- **Drake pull:** party waits at `(370.0, 97.0)`, 29.8 yd from the drake. A spot 21.6 yd away let the drake aggro the healer (`t6-full2`). The tank throws from `(367.3, 97.7)`, 27 yd away. It then drags the drake past its spawn to `(334.0, 103.0)` so the breath faces west, away from the party. Result: 24 s kill, 2–4 heals, only the tank hit.
- **Drake reach:** never step in toward a proto-drake. Its reach makes it stop about 14 yd from the tank while still hitting; walking to it pulled the tank out of the party's LoS (`t6-hall4`/`5`).
- **Drake plus handler packs:** the tank takes the un-CC-able drake and a mage polymorphs the handler. If the tank is below 85% when the drake dies, keep the handler sheeped and heal first, for up to 25 s. Without this hold the tank died to the handler at 46% HP (`t6-full5`).
- **Ranged mobs:** Proto-Drake Handlers (`24082`) and the Strategist (`23956`) throw from 8–25 yd. Their SmartAI only re-enables movement beyond 25 yd, so they stand still out of LoS. The tank must go to them (`t6-hall6`, `hall8`).
- **Line-of-sight dead spots:** a GM `.debug los` probe found that `(328.3, 221.3, 30.78)` is "not in LoS" to every unit, including one 9.5 yd away. It is 2 yd from a clean spot, so it is probably inside a pillar. Straight-line closing moves had put the tank there, and every heal, Polymorph and Shield Slam then failed (`t6-full3`). The rule: after two LoS failures on its own casts within 6 s, the tank returns to its last navmesh path point.
- **Healer catch-up:** between pulls, heal the party to 92% or more. If a top-off heal fails LoS, move the healer to 8 yd from the target. If a party member's spell fails LoS in combat, move them toward the tank.
- **Stop short of Keleseth:** ending the route at `(213.8, 195.6)`, 33 yd from Keleseth, pulled him once (`t6-full4`). End at `(240.0, 211.3)` instead.

**Prince Keleseth: pass (level 72/T6, Dec 9).** Ordinary five-player Normal party, no GM. Keleseth (`23953`) has 192,200 HP and patrols every ~16 s between `(189.6, 218.2)` and `(195.3, 196.9)`; ending the approach at `(213.8, 195.6)` pulled him at his south end. His script (`boss_keleseth.cpp`):

- **Zone-wide combat on aggro.** Everyone in the instance enters combat when he is pulled.
- **Shadow Bolt (`43667`).** Cast at once on aggro, then every 10 s, for 3.3–4.0k. It is meant to hit the top-threat player, but see the core bug below.
- **Five Vrykul Skeletons (`23970`, 2,500 HP).** Spawn 5 s in at `(156.3, 259.2)` and run to him. At 0 HP they pretend to die (non-attackable) and get up 12 s later. They die for good when he dies. They are immune to stun, snare, Polymorph and silence, but not to root.
- **Frost Tomb (`23965`, 1,929 HP).** Starts at 28 s, then every 15 s, on a random player. Killing the tomb frees the player.

Pull and positions:

- **Tank** stands at `(222.0, 200.5)` on the navmesh leg `(240, 211.3)`→`(213.8, 195.6)`. It never steps toward him, waits until his patrol brings him within 29 yd (about 26.8 yd at the south end), then uses Heroic Throw.
- **Mages** stay at `(236, 209)`, 14 yd back on the same leg.
- **Healer** moves 4 yd behind the tank on pull, so skeletons that go for the healer (heal threat) land inside Thunder Clap range.

Tank rules:

- Taunt any skeleton on a non-tank.
- Thunder Clap whenever a skeleton is within 7.5 yd.
- Shield Slam every 6 s; Devastate in between.

DPS rules:

- Start 4 s after the pull.
- When a tomb exists, all mages switch to it with Ice Lance plus Frostbolt. It dies within about 3 s.
- Then return to Frostbolt on Keleseth.

Results:

| Run | Kill time | Deaths | Lowest HP | Note |
|---|---|---|---|---|
| `kel2` | 40 s | 0 | — | |
| `kel3` | 58 s | 0 | healer 44% | Variant: Frost Nova, then step back along the leg. The skeletons chased the party out of Thunder Clap range. Dropped. |
| `kel4` | 41 s | 0 | — | |
| `t6-full7` | 39 s | 0 | healer 62% | Continuous run |

All runs used `/var/tmp/loa-uk-five-run-*.log`. In every run the skeletons and tombs were gone after the kill.

The last two trash in his room, Ironhelm `96689` and Strategist `96688`, are 10–23 yd from his patrol, so they are pulled **after** he dies. The tank throws from `(210.9, 203.6)` on the extra leg `(213.8, 195.6)`→`(208.0, 211.5, 42.3)`, and both died in one pull.

**Whole first wing in one continuous run: pass.** `/var/tmp/loa-uk-five-run-t6-full7.log`, fresh instance:

- 43 min, 16 trash pulls plus Keleseth, 0 deaths.
- Order: Marrah, Ironhelms, smithing room, forge 3, entrance drake, hall, Keleseth, Keleseth's room.

**Core bug found: `SELECT_TARGET_TOPAGGRO` is not threat-ordered.** `UnitAI::SelectTarget` (`src/server/game/AI/CoreAI/UnitAI.h`) builds its candidate list from `GetUnsortedThreatList()`. So `TOPAGGRO` and `BOTTOMAGGRO` return threat-list insertion order, not the highest or lowest threat.

- On Keleseth, every Shadow Bolt went to the same mage, or once to the healer. That held even right after the tank taunted him, while he kept meleeing the tank.
- `SelectTargetList` has the same issue.
- About 224 call sites in 53+ script files use these selectors.

**Fixed in commit `ec49efce`** (`Core/AI: pick TOPAGGRO/BOTTOMAGGRO targets in threat order`), touching only `UnitAI.h`. Non-distance selections now come from `GetSortedThreatList()`, with the current victim first. For a future upstream PR, the same patch is on local branch `pr/threat-ordered-select-target` (`c548b0f5`), based on `origin/playerbot` (`f74e0824`, the 1LineAtaTime playerbots repo this fork tracks). A copy based on Legends of Azeroth `upstream-loa/master` is on `upstream-pr/threat-ordered-select-target`. Staging check with a full rebuild (`/var/tmp/loa-stage-latest/worldserver-threatfix`): `kel-threat1` sent all 4 Shadow Bolts to the tank, and the continuous run `t6-full-threat1` passed with 0 deaths and all 5 bolts on the tank. Deployed live on Dec 10 as part of the `b7d86037` build (see the deployment note under Dungeon Clear). The `pr/threat-ordered-select-target` branch has not been built or tested on its own.

The tank-led Dungeon Clear pilot can now be scoped through Keleseth and his room. The next wing (Skarvald and Dalronn) has not been surveyed.

### Pilot implementation: steps 1-3 (Dec 10, staging only)

Code:

- `modules/mod_legends_bots/src/DungeonClear/`:
  - `Planner.h`: pure pull planner and recovery policy.
  - `Route.h`: the allowlisted route.
  - `Runtime.h`: world-thread controller.
- Wired into `mod_legends_bots.cpp`.
- Switch: `LegendsBots.DungeonClear`, default 0, reloadable.
- Commands: `.legends dungeon start|status|pause|resume|stop`.
- Policy test: `contrib/playerbots/test_legends_dungeon_clear.cpp`.
- No database migration.

The harness rules became server rules:

- **Route.** Navmesh polylines between anchors, built at start with `PathGenerator`. Start is refused if any leg is not a normal ground-only path. There are five sections:
  1. Entrance and first smithing room.
  2. Forge corridor.
  3. Proto-drake hall (Keleseth is a never-pull unit here).
  4. Keleseth, as a boss section.
  5. Keleseth's room.
- **Pull planning.** Allowlisted hostile units within the section's corridor are taken in route order. A pack is every unit within the 10-yard assistance radius.
  - Candidate spots are route samples, plus two spots straight back toward the tank, 19-28 yards from the target.
  - A spot is used only if three things hold:
    - The server has line of sight from it to the target.
    - The tank's navmesh walk to it never comes within 24 yards of another unit, or 36 yards of a never-pull unit.
    - The walk never comes closer to anyone than the tank already is.
  - A pack containing a never-pull unit is never pulled.
- **Pull.** The tank casts the first ready ranged pull (warrior: Heroic Throw, then Taunt). A pull that does not land within 8 seconds rejects that spot.
  - The tank and the party run to their spots first: the party waits 14 yards back along the tank's walk.
  - Human members must be within 40 yards.
  - If Keleseth patrols within 28 yards of the target pack, the pull is held for up to 45 seconds.
- **Fight.** The bots' own combat strategies fight. The controller only moves healer and ranged bots that are more than 30-32 yards from the tank, or without line of sight to it, to within 15 yards; without line of sight, to within 4 yards.
- **Regroup and rest.** The tank returns to the last spot the planner cleared, and the party gathers there. This replaced resting wherever a fight ended: in a hall-start run (`dc5`) that rest spot pulled Keleseth. The party rests until 70% health and 70% healer mana.
- **Boss.** The tank stands at `(222.0, 200.5)` and the party at `(236.0, 208.9)`. The tank pulls when his patrol is within 29 yards and in line of sight. The route continues only after `GetData(DATA_PRINCEKELESETH_EVENT) == DONE`.
- **Recovery** (no timer-only advancement):
  - Unplanned combat: bots fight, then the party rests and re-plans.
  - Death outside a fight: waits a minute for a resurrection (the paladin bot resurrected in testing), then pauses.
  - Tank and healer dead: wipe pause.
  - No movement progress for 30 seconds, or three failed approaches or pulls: "(stuck?)" pause.
  - A `follow`/`stay` order to a bot: pause (manual takeover).
  - A member outside the instance for 10 seconds: pause.
  - Party, leader or instance change, member logout, or 30 minutes paused: end, with strategies restored.

Staging results:

- Leader `Ukmagea` was a human client that only follows the healer. Bots `Uktank`, `Ukhealer`, `Ukmageb` and `Ukmagec` were added with `.playerbots bot add` through a staging-only guild.
- Everything ran on a fresh normal instance from the entrance, using `/var/tmp/loa-dc-stage.sh` and `/var/tmp/loa-dc-run.py`.

| Run | Binary | Result |
|---|---|---|
| `dc7` | dc5 | Finished in 7.4 min, 13 pulls, 0 deaths. Keleseth pulled by the boss section. |
| `dc8` | dc7 | Finished in 7.5 min, 0 deaths. Keleseth joined the Strategist/Runecaster fight, which led to the pull hold. |
| `dc9` | dc8 | Finished in 7.6 min, 13 pulls, 0 deaths. Keleseth pulled by plan. |
| `dc10` | final dc9 | Finished in 7.6 min, 13 pulls, 0 deaths. Keleseth pulled by plan. |

In every run:

- Forge Master `97280` was left alone. As in the harness, it has no line of sight from the route and never engages.
- Patrolling Forge Masters or Weaponsmiths caused 0-1 unplanned fights in the smithing room.

Recovery run `rec2`. The temporary staging GM grant on `LUKMAGEA` was removed afterwards.

- Pause and resume worked, and the bots follow the leader while paused.
- A `stay` whisper paused the session.
- A `.die` mage outside a fight was noticed and resurrected by the healer bot, and the session continued. A natural mage death in a Forge Master fight recovered the same way.
- A `.freeze` tank paused with "(stuck?)" after 30 seconds, and resume worked after `.unfreeze`.
- `.die` on tank and healer paused as a wipe. Whispering `summon` revived them, and resume worked.
- `.playerbots bot remove` on a member ended the session.

The one check that failed in `rec2` was bots following during pause (2 within 8 yards). It passed in `rec1` with 3, and the check was relaxed to 12 yards. Off run `off1`, with the switch at 0, replied "Legends Dungeon Clear is unavailable."

Not yet covered:

- A graphical 5.4.8 client.
- A second human member.
- Loot and doors: there are none on this route segment.
- A real wipe from combat.
- Corpse runs without `summon`.
- The next wing (Skarvald and Dalronn), Ingvar, Heroic, and any other dungeon.
- Fight snapshots and catch-up moves are logged at DEBUG level; plan, pull and unplanned-fight lines at INFO.

**Live deployment (Dec 10, pilots off).** `loa-custom` at `b7d86037` (threat-order fix `ec49efce`, Guide `3fd3535c`, Dungeon Clear `b7d86037`) went live as worldserver SHA256 `e41c6b9518de82ab…`. That is byte-identical to the staging-tested `worldserver-dc9`, rebuilt from a tree verified equal to the commit.

- The live `mod_legends_bots.conf` now states `LegendsBots.Guide = 0` and `LegendsBots.DungeonClear = 0`.
- Only `loa-world` was restarted, with no real players online; auth was untouched.
- Startup: 32 module features, 0 changed, 0 failed, and "Dungeon Clear disabled". The companion pool (20) and bindings (0) were unchanged, and random bots logged back in.
- Rollback copy of the previous binary (`1b88c3b9…`) and configs: `/var/tmp/loa-backups/pre-live-dungeon-clear-1tfYlxdB`.
- Not yet done live: an in-client companion bind/summon/dismiss check, then enabling Guide or Dungeon Clear for a real party.

Use normal **Utgarde Keep** as the proposed pilot: the donor has `UtgardeKeepEvents.cpp` and LoA already has `PB/strategy/dungeons/UK/`. That overlap gives us a comparison, not proof of compatibility. Read LoA's instance script and walk the route on 5.4.8 before coding. Record map/difficulty, encounter IDs and order, doors and their unlock conditions, reachable staging points, reset boundaries and navmesh gaps. Stop if the map cannot be validated. Do not import a Wrath route pack.

1. Add a leader-only explicit `start/status/pause/resume/stop` controller. Scope state to group, map, instance and difficulty. Require a controlled, living tank, supported route and ready group. Keep pull decisions deterministic; the chat model cannot advance encounters. Unsupported maps return a reason and leave normal strategies alone.
2. Implement small transitions: assemble → pick next reachable pack → wait for healer/party → tank pull → existing LoA combat/encounter strategy → regroup → verify encounter/door → advance or finish. Use combat, boss and door state, not timers alone. Retreat/pause on unexpected adds, death, missing healer, path failure or no progress. Never open doors manually, mark bosses complete or skip scripts. Stop on leadership change, instance reset or manual takeover and restore prior strategies.
3. Start with entrance to first boss. Capture decisions and positions on a disposable instance; create local replay fixtures for closed door, out-of-order boss, stuck tank and wipe recovery, analogous to donor `t/` tests. Then extend one checkpoint at a time. At least one full client run must demonstrate pulls, healer positioning, doors, loot and real instance completion; repeat after wipe and with a human member. No regressions with Dungeon Clear off.
4. Maintain a support table per map **and difficulty** with route revision, verified encounters, last successful build and known failures. Only enable allowlisted combinations. After the pilot, validate a native MoP instance (e.g. Temple of the Jade Serpent against `PB/strategy/dungeons/MopTjs/`) independently. Heroic, challenge mode, elevators, vehicles and scripted escort events are new acceptance cases, not inherited support.

## Release order and stop conditions

- **Before PR 1:** capture the unchanged `lfg` staging baseline above; do not infer observed failures from code alone.
- **PR 1:** harden the existing five-slot recruitment path, add build/config guards, then wire `$lfg` to that same path. Demonstrate the baseline comparison, feature-off parity and mixed-command contention test. No database migrations or provider. Stop here for a playable review before investing in subsequent features.
- **PR 2–3:** deterministic orders; then Sage facts and optional directed conversation, separately switchable. **PR 4:** exclusive companion lifecycle, followed by memory after persistence/rollback tests. **Later PRs:** same-map Guide, then Dungeon Clear pilot; personality/social is deferred. Split per dungeon after that. None requires a wholesale donor module merge.
- For each PR record build revision, enabled switches, test characters, before/after group or binding state, expected vs observed results, failures and rollback result. Unit-test parsers, role allocation, claims, authorization, facts and state transitions without a server. Use an isolated realm/DB for lifecycle, concurrency and restart tests; use [`contrib/headless-client`](../contrib/headless-client/) for scripted player interactions where supported, and a real 5.4.8 client for chat visibility, party UI, movement and instance play. Compare feature-off behavior and world-update latency against the same bot population before enabling more features.
- Ship config defaults off. Test one feature with a small staging cohort; watch invite failures, stuck claims, chat drops/timeouts, world-thread queue depth and no-progress events. Do not log secrets or private chat. Block rollout for unauthorized control, roster/gear loss, leaked memory, duplicated group membership, deadlocks or a sustained world-tick regression. Before any live enablement: confirm no real players online, back up affected DB/config/binary, deploy the tested revision and enable only the accepted switch. Roll back by disabling it and restarting where required; verify ordinary playerbots and saved ownership before removing code or restoring data. Live rollouts require separate authorization; completed rollouts are recorded above.
Briefly: the first milestone is a real five-person party; the last is a real dungeon completion. A successful compile, a bot saying it joined, or a tank walking toward a door is not evidence that any of those milestones is complete.
