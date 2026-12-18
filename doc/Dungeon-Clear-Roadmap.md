# Dungeon Clear: roadmap for every 5-player dungeon

Status: plan with your decisions of Dec 10 (see "Decisions"). Extends section 6 of `doc/WoW-Legends-Bot-Port-Plan.md`.

## Where we are

- **What the existing bot dungeon strategies already do.** `mod_playerbots` has strategies for 44 dungeons, between 340 and 3,700 lines each. They handle boss mechanics, and some trash mechanics too: dodging, interrupts, kill priority, positioning, vehicles. They switch on automatically when the bot enters the map. They do not move the group through the dungeon, choose or time pulls, or wait for the healer. That is the leader's job, and Dungeon Clear only adds that leader layer, for when the bot tank leads. If you lead yourself, these strategies already work without Dungeon Clear.

- One route exists: Utgarde Keep (Normal), entrance through Prince Keleseth's room. It is 1 of the 3 bosses in 1 of 72 Normal dungeon entries.
- It passed on staging with a level-72 party in tier-6 gear. That is well above the dungeon's level, so it does not show the route works for a normal levelling party.
- The runtime has no Utgarde Keep code. `DungeonClear/Route.h` holds the route data: paths, allowlisted mobs, boss tank spots, and the instance-script state that marks a boss dead. A new dungeon is mostly new data, plus new segment kinds where the dungeon needs them.
- Getting that one wing working took about three days, most of it spent on tools and pull rules. At that pace, 127 dungeon entries (72 Normal, 55 Heroic) is out of reach. So Phase 0 below makes each new dungeon cheaper before we add more.

## Two ways to play, switchable mid-run

- **You lead.** Your bots follow you, and the dungeon's bot fight script handles the fights. This works today in every dungeon, and nothing here changes it.
- **A bot tank leads.** Dungeon Clear routes the party and plans the pulls; the same fight scripts handle the fights.
- **Handing off already works.**
  - `.legends dungeon start` partway through a dungeon picks the route up at the section nearest the tank, and never skips a boss that is still alive.
  - `stop`, or a `follow`/`stay` order, gives the lead back to you.
  - In the bot panel, those are the Dungeon row's Start and Stop buttons.
- **Two tracks of work:**
  - **Fight scripts.** Fight scripts for bosses that kill bot parties help both modes, so they are scheduled on their own: in level order, wherever a run shows a boss wipes the party.
  - **Routes.** Routes only matter when a bot leads.
- **Handoff is tested.** Each dungeon's acceptance includes a handoff in both directions: you lead part of the way, the bot takes over, then you take it back.

## Scope and order

- **In scope:** every 5-player dungeon in the dungeon finder, **127 entries**. Normal: 27 Classic, 16 Burning Crusade, 16 Wrath, 7 Cataclysm, 6 Mists. Heroic: 16 Burning Crusade, 16 Wrath, 14 Cataclysm, 9 Mists.
- **Out of scope:** raids, scenarios, holiday bosses and Proving Grounds.
- **Order:** earliest to latest by dungeon-finder minimum level. Each expansion's Heroics come right after that expansion's Normal set: Classic, then Burning Crusade Normal and Heroic, Wrath Normal and Heroic, Cataclysm Normal and Heroic, and Mists Normal and Heroic.
- **Hard dungeons wait:** within an expansion, linear dungeons ship first. Dungeons built around scripted events or vehicles go to that expansion's "special mechanics" pass, so one hard dungeon does not block the rest. Every dungeon is in scope, vehicle dungeons included.

### Dungeon shapes

The shape decides how much engine work a dungeon needs:

- **A, linear:** paths, pulls and boss fights. The current route model already covers it.
- **B, interactions:** needs at least one of the following:
  - a door, lever, gong or gossip NPC;
  - a required kill order;
  - a choice of wing on a shared map (Maraudon, Dire Maul, Stratholme, Blackrock Depths, Blackrock Spire).
- **C, scripted event:** an escort, defending against waves, or a timed event. Examples: Violet Hold, Opening of the Dark Portal, Culling of Stratholme, Halls of Reflection, Zul'Farrak's stairs, Blackrock Depths' Ring of Law.
- **D, vehicles:** The Oculus (fought on drakes) and Trial of the Champion (jousting). The bot strategies `wotlk-occ` and `wotlk-toc` already mount the vehicles and fight from them. Dungeon Clear needs a `Vehicle` segment that has the group board, fly or joust, and dismount, while those strategies fight. They are supported, in Wrath's special-mechanics pass.

The tables tag each dungeon from its known design. This is a guess until the dungeon is surveyed on staging. The current tally:

| Shape | Normal dungeons |
|---|---|
| A | 30 |
| B | 31 |
| C | 9 |
| D | 2 |

## Phase 0: make each new dungeon cheap (before any second dungeon)

Progress (Dec 10): steps 3 (openers and body pulls; crowd control not yet), 4 (route tables), 6 (respec offer) and 9 (route list) are done and accepted on staging for Utgarde Keep with a warrior tank. Step 5: Dungeon Clear uses the chat-order control rule (a bot the leader added, or a managed random bot in the leader's party whose master is the leader, with full playerbot permission), and a staging run with a `.legends recruit` DPS finished the route with no deaths; the leaderless session is left for the bot-only phase.

Progress (Dec 11): step 1 is done on staging. The Utgarde Keep (Normal) route now runs the whole dungeon in 17 segments (Keleseth, Skarvald and Dalronn, Ingvar) and ends with "dungeon complete" once Ingvar's encounter reads done; `status` keeps that result. Step 7 is partly done: `contrib/playerbots/dungeon_route_tool.py` drafts routes from a JSON spec with a staging GM (legs walked with the bots' navmesh rules, spawns in each corridor as the draft allowlist, SQL rows), and the GM commands `.legends dungeon check` and `.legends dungeon path` are the self-check; boss state IDs from `DungeonEncounter.dbc` are still filled in by hand. Known gaps in Utgarde Keep, each ending in an unplanned fight with no deaths in the runs: the Strategist and worg patrol on the spiral ramp and the guard pairs at its top (no isolated pull while the patrol walks the ramp), and the upper-terrace group around the corner from the walkway (no line of sight from any spot the route offers). A route segment can set `min_pull` for packs reachable only close up; no shipped segment uses it yet. Steps 2, 8 and 10 are next.

Progress (Dec 11, later): step 2 measured, a first Classic A dungeon cleared, part of step 10 built.
- **In-bracket standard.** The staging party now gets the dungeon-finder target level (`LFGDungeons.dbc`) and quest-reward gear a human of that level could have earned, no dungeon or raid drops (a staging-only fixture script picks it per role; level changes also drop stored spells, talents and glyphs above the new level).
- **Utgarde Keep at that standard: not passed yet.** At level 72 (the target) in quest gear (item level about 130 to 136), the whole trash route and Keleseth, Skarvald and Dalronn cleared with no deaths (37 pulls). Ingvar wiped the party twice, with or without the leader fighting: Staggering Roar hits everyone within 60 yards every few seconds and the healer could not keep up. That is the fight layer (the playerbots Utgarde Keep strategy), not the route. At level 70 in Outland quest gear (item level about 107) the party wiped earlier, on the second proto-drake pack. The earlier passes used level-72 Tier 6 gear (item level 141 to 146).
- **Ragefire Chasm (Normal): dungeon complete on staging** at level 16 in quest gear, using only the new tools and openers (Taunt at that level): 12 planned pulls, 13 unplanned fights, no deaths. The route (9 segments, all four bosses) ships in the route table but switched off in `LegendsBots.DungeonClear.Routes`. Its bosses have no instance data, so a boss segment with `encounter_data` 0 counts the boss's death. Most unplanned fights come from a patrol on the climb to Koranthal that leaves no isolated pull for the packs behind it.
- **Fixes from these runs:** units left alone still count as obstacles for later walks; units in another phase are ignored (Alliance parties no longer see RFC's Horde NPCs as blockers); a patrol that walks out of reach after the tank took its spot is waited for, not failed; boss pulls wait for 90% health and healer mana; the survey commands plan paths with the bots' navmesh rules (bots avoid lava, a GM's default path does not); route-check failures and unplannable pulls say why in the log.
- **Navmesh gap.** 18 dungeon maps in the plan (20 Normal dungeon-finder entries, plus their Heroics) have no navmesh tiles in the server data, so Dungeon Clear cannot run there and bots move poorly: Blackfathom Deeps, Stormwind Stockade, Gnomeregan, Uldaman, Dire Maul, Sunken Temple, the Blood Furnace and Shattered Halls, the Slave Pens and Underbog, all four Auchindoun dungeons, all three Tempest Keep dungeons, and the Nexus. Generating tiles for them (mmaps_generator) is a prerequisite for those dungeons and a data change on live.

Progress (Dec 11, evening): step 8's first kinds and most of steps 7 and 10 are done on staging; Utgarde Keep at the in-bracket standard is the one Phase 0 gate still open.
- **New segment kinds (step 8).** `interact` (the tank uses a door, button or goober from a tank spot while the party waits at its spot, then waits for the result), `wait` (hold until a door opens, instance data reads a value, or a unit becomes attackable) and wings (several named routes on one shared map; `start` takes the wing nearest to the party). Each has unit tests and a staging replay on test variants of the Utgarde Keep route: the tank used a Glowing Anvil and the run went on once it changed; a wait on three conditions that already held passed at once; a wait on Ingvar's exit portcullis passed the moment his death opened it, and the run still ended "dungeon complete"; the same wait placed early paused after its 10-second timeout and said what it was waiting for; a split route picked the upper wing when started in the proto-drake hall (five pulls, then the test stopped it on its time limit; the upper wing has not been run to its end) and ran the lower one from the entrance to its end (five pulls). Gossip interaction, `Vehicle`, `Escort` and `Defend` are still to come, with the dungeons that need them.
- **Route tool (step 7).** Besides `draft` and `check` (both with a staging GM), it now has offline modes: `bosses` lists a map's encounters from `DungeonEncounter.dbc` with matching creature entries and the instance script's `GetData` cases (or says the script uses boss states, where the boss's death counts), `lint` checks a spec against the world database and the script source, and `sql` writes rows from a spec whose pull lists are fixed. Still open: reading boss states, and generating the rows of a drafted route without a GM.
- **Acceptance kit (step 10).** The staging scripts take a dungeon profile (map, entrance, outside spot, level, quest bracket, named start places), set the party's level and quest gear per dungeon, restore snapshots, re-install the shipped routes before every run and can apply a staging-only route variant. Still open: Horde fixtures (the party is Alliance; Ragefire Chasm runs from inside the instance).
- **Fixes from these runs.** Bots' own out-of-combat movement (looting, gathering, quests, random travel) is suspended during a run: looting walked the party back to Prince Keleseth's corpse and stalled the ghoul tunnel. A pull that goes off but does not bring its target twice leaves that target alone instead of pausing the run (Ragefire Chasm's eating hounds). After an interact or wait spot beside the route, the party walks back onto the next section's path before planning pulls. The tank now picks up a unit hitting someone else while it has no target: an add that went for the healer killed a mage and the healer in one Utgarde Keep run, with the tank standing idle out of combat.
- **Regression runs.** Utgarde Keep (Normal), Tier 6 party: dungeon complete with no deaths in three runs (31, 32 and 32 pulls; the second with the test segments, the third with the final code); one run in between lost two bots to the add described above. Ragefire Chasm (Normal), level-16 party in quest gear, from the shipped rows: dungeon complete with no deaths in the last two runs (12 pulls and 7 unplanned fights each, the second with the final code), after one that paused in the hound tunnel. With the first clear (p0r20) that is three clean runs, but not three in a row.
- **Phase 0 status.** Done on staging: steps 1, 3 (openers; crowd control not yet), 4, 5, 6, 9; step 2's standard and measurement; steps 7, 8 and 10 except the parts listed as open above; one Classic A dungeon (Ragefire Chasm). Open: Utgarde Keep at the in-bracket standard (Ingvar wipes a quest-geared party), three Ragefire Chasm clears in a row, and any in-client check. Nothing from Phase 0 is live yet.

Progress (Dec 11, night): Phase 0 is live, and the 18 maps in the navmesh gap have tiles.
- **Navmesh.** Each of the 18 maps had a navmesh header but no tiles. They are built from a single world model with no terrain files, and the original extraction wrote no tiles for them. Running `mmaps_generator` once per map on just that map's vmap data produced 90 tiles (3 to 10 per map) and new headers. On staging, a GM checked three spots per map, between 30 and 160 yards in from the entrance, with the bots' navmesh rules (`.legends dungeon path`). A ground path was found on 50 of the 54 legs, including the first leg in every map. Four legs found no full path; each ends 14 to 50 yards above or below where it starts: Blackfathom Deeps (a Murkshallow Snapclaw), Dire Maul (a Whip Lasher on the lower Warpwood level), the Underbog (a Fen Ray on the upper level) and the Arcatraz (Dalliah). It is not yet checked whether those are mesh gaps or spots off the mesh. This is geometry evidence only: no party has run these maps.
- **Live.** The build of `9163659d` (byte for byte the staging-tested binary) is live with `LegendsBots.DungeonRoutes = 1`. The route tables were installed at startup and both routes load. The allowlist default runs Utgarde Keep (Normal) only; Ragefire Chasm stays off. The new navmesh files went in at the same restart. No in-client check yet.

Progress (Dec 11, later that night): Ragefire Chasm is on live, and the four navmesh misses have been explained.
- **Ragefire Chasm on live.** The live `LegendsBots.DungeonClear.Routes` is now `"574:1, 389:1"`, applied by restarting the world; the startup log shows both routes running. The three-clears-in-a-row gate was not met first (switched on by request), and there has been no in-client run.
- **The four misses.** Each was checked on the tiles' polygon graph (offline, using the server's own path limits) and then on staging with `.legends dungeon path`.
  - **Dire Maul and the Arcatraz: not mesh faults.** Both targets are connected; the walks are 1,512 and 822 yards, far longer than the straight-line distance. One server path query gives up beyond 200 smoothed points (about 800 yards) and reports "no path" (type 10). Split into legs of about 250 yards, all 6 Dire Maul legs and all 3 Arcatraz legs walk on staging. Route legs between anchors are short, so this does not affect routes.
  - **Blackfathom Deeps: the creature is under water.** The Murkshallow Snapclaw stands on a pool floor 9 yards below the water surface. That floor is a separate island in the mesh (floors of the dungeon model under deep water are kept, unlike terrain under liquid). The water surface right above it walks (52 yards on staging), which is where a tank can reach it.
  - **Underbog: a real break.** The upper walkway (the Fen Ray, Swamplord Musel'ek, The Black Stalker) is not connected to the lower levels (entrance, Hungarfen, Ghaz'an). The nearest ground contact is a 9.9-yard drop, with walls between the two areas. Things ruled out: sub-tile seams (building whole tiles changed nothing), erosion and the span filters, and doodads (loading all 684 doodad models in an experiment grew both areas but did not join them). The real way up needs a look in the game client; a hand-placed off-mesh link could then join it, but Dungeon Clear refuses paths with off-mesh links today.
- **Bosses on the 18 maps.** Entrance to every boss spawn, on the polygon graph: connected except Blackfathom Deeps (Lady Sarevess, Old Serra'kis), the Underbog (Swamplord Musel'ek, The Black Stalker), the Slave Pens (Rokmar, Quagmirran) and the Mechanar (Nethermancer Sepethrea, Pathaleon). Dire Maul is fine when each wing starts from its own entrance (East for Warpwood Quarter; West or North for Capital Gardens and Gordok Commons). For comparison, maps that kept their original tiles: 4 of 64 bosses cut off (Wailing Caverns' Serpentis and Verdan, Vazruden on his drake, Anub'arak below the drop).

Progress (Dec 12): underwater pull test in Blackfathom Deeps, on staging.
- **Setup.** The five fixtures at level 24 in quest gear (average item level about 24), with a headless leader. A staging-only test route runs the entrance path, then the pool surface above the Snapclaw. Map 48 was tested with two tile sets: the live tiles, and tiles built without the dungeon-model floors under deep water (a generator option kept as an uncommitted patch). That made three runs: two on the live tiles, one on the other set.
- **Results, the same on both tile sets.**
  - Dungeon Clear finished the test route every time with no deaths, 0 planned pulls and 2 unplanned fights. Four creatures were left alone as "no clean pull from the route".
  - The Snapclaw 9 yards down was pulled as the party passed over it (an unplanned fight). It swam up 5 to 7 yards to the tank and died 6 to 10 seconds after combat started.
  - The leader's Frostbolt from the surface hit a second Snapclaw 14 yards down. It swam up about 11 yards to the tank and died 13 to 16 seconds after the hit (one run on each tile set).
  - No creature dropped combat, reset its health or evaded. The staging server log has no evade or no-path lines.
  - Frostbolt from the surface at a murloc 3 yards down failed on line of sight 7 to 14 times per run (pillars in the pool); the bots pulled it instead.
- **What it means.** Leaving out the floors under deep water changes the offline reachability check, not the fights, so the generator option stays a patch and is not shipped. Of the two Blackfathom Deeps bosses listed as cut off, Old Serra'kis only swims, so he is the same case. Lady Sarevess stands on an 88-polygon island that is identical in both tile sets, so her break is something else and still needs a look. Today underwater creatures only ever get fought as unplanned fights; planned pulls on them need a planner rule that puts the pull spot on the surface above them. This is staging evidence for a level-24 party, not an in-client run.

Progress (Dec 12, later): a Blackfathom Deeps (Normal) route, on staging.
- **Route.** `contrib/playerbots/dungeon-routes/48-1-blackfathom-deeps.json`, 13 sections: the entrance cavern, Ghamoo-Ra, the lake shore, Gelihast, the moonshrine ruins, Twilight Lord Kelris, the four Fires of Aku'mai (one `interact` section each), the Portal of Aku'mai (`wait` on the door, up to 180 seconds), the way to Aku'mai, and Aku'mai. Lady Sarevess, Old Serra'kis and Lorgus Jett are not on it. `check` walked all 13 sections on staging. The route is a spec only: it is not in the shipped route rows and not on live.
- **Result.** One full run, entrance to Aku'mai, on staging: "dungeon complete", no deaths, 24 planned pulls, 15 unplanned fights, about 26 minutes. Five fixtures at level 24 in quest gear (average item level about 24); the headless leader assisted in fights (261 casts). A second run from the moonshrine ruins (a staging-only shortened route) also completed with no deaths. One full run is not the three-in-a-row gate.
  - Gelihast came along with a murloc pull in his cave, and Kelris with the cultists in his room (an unplanned fight). Both died before their own sections, which then read "defeated".
  - The four fires were lit one at a time; each wave entered combat at once and was fought before the next fire. The door opened after the fourth wave.
  - Left alone: 2 Blindlight Murlocs and a Murkshallow Snapclaw at the entrance (one murloc and the Snapclaw later attacked as the party passed), Kelris's 5 cultists (fought in the unplanned fights that also brought Kelris), and 4 Aku'mai Snapjaws on the way to Aku'mai (3 attacked as the party passed). Of the 15 unplanned fights, 4 were the fire waves and 1 was Aku'mai, who engaged while the party took positions.
- **What it took.**
  - Planner: a unit 3 yards or more under water is planned from the surface above it, with its depth counted in the pull range and the margins. The first Snapclaw at the entrance (9 yards down) is now a planned pull. When no pack can be pulled alone, packs whose spots block each other are pulled together (up to 5 units, allowlisted only).
  - Runtime: when path smoothing gives up with a fine polygon path ("no navmesh path (type 10)" at the entrance pool), the walk retries with the straight path. A bot with no path from where it stands walks straight back to the nearest route point in sight within 15 yards. Neither fallback appears in the passing run's log, so neither is shown to be needed yet. An `interact` section also counts an object that becomes unselectable as used.
  - Instance script (`instance_blackfathom_deeps.cpp`, separate commit): the Fires of Aku'mai spawn locked (`gameobject_template_addon` flags) and nothing unlocked them. Now they unlock when Kelris dies, as on retail. The script also stores Kelris's state (it was read but never stored), marks the shrine event done when the door opens, and saves its encounter states so a restart keeps them. Without it, the run stopped at the first fire. That a real client could not light a locked fire is an assumption; no client was used.
  - Route tool: `lint` flags an `encounter_data` that the script's `GetData` reads but `SetData` never stores. Kelris's segment had one; it is now 0, so his death counts.
- **Still open.** Aku'mai's death is not recorded by the instance script (his `BossAI` sets a boss state the script does not keep), so the Altar of the Deeps and Morridune never appear. Dungeon Clear does not need it, but it is a gameplay gap. Lady Sarevess's island is joined to the lake only under water; reaching her needs a swim leg the route kind does not have. Before live: three clean runs in a row, the script fix reviewed for live, and an in-client look at the fires.

Progress (Dec 12, night): Blackfathom Deeps route shipped switched off; two planner fixes; live updated.
- **Route rows.** Route 3 (48:1, 13 sections) is in the shipped `DungeonRoutes` rows (`62740a59`) but not in live's `LegendsBots.DungeonClear.Routes` (`"574:1, 389:1"`), so it loads and does not run. Turning it on is a config change and a `loa-world` restart.
- **Ragefire Chasm regression and two fixes.** The first Ragefire Chasm run on the new planner completed with no deaths, but it left 4 hounds alone in the first hound room after 8 pulls that did not land. A same-day run of the old binary under the same conditions had none of those failures. There were two causes:
  - Joined pulls ran as soon as no single pack could be pulled, which skipped the planner's 30-second wait for a clean single pull. They now run only after that wait (`4a8ef1eb`, `Rules::joinPacks`).
  - The planner checked line of sight two yards up at both ends. The server checks lower lines for the tank's spells: casting runs from the tank's collision height to the unit's hit sphere, and hitting runs from that point back to the tank's feet plus the unit's collision height. A hump in the first hound room cleared the planner's line but not the server's. Taunt was refused at some spots; at others it was cast but never applied. Pull spots now need all three lines (`1d42c7a7`, `DungeonClear::Sight`). The old binary got past this room only because its tank got stuck and the first fight drew the second pack in.
- **Staging on the final binary** (`1d42c7a7`, sha256 `5addfc73…`). Every run below completed with no deaths.
  - Blackfathom Deeps three in a row (bfd13–15): 27, 27 and 25 planned pulls, 26–27 minutes, no pulls that did not land (the earlier binary had 2 per run). Each run left alone Kelris's cultists and 4 Aku'mai Snapjaws, as before.
  - Ragefire Chasm twice: 7 and 10 pulls, no pulls that did not land. In both runs the tank again got stuck on its way to the first spot and the second pack died in that fight, so the hound-room case behind the line-of-sight fix did not come up again.
  - Utgarde Keep (tier-6 party): 34 pulls, 21 minutes. The left-alone units were the Forge Master and the upper-terrace group, which the baseline runs also left. This time the ramp group in the high hall was pulled instead of left alone.
  - The earlier three-in-a-row (bfd10–12) ran on a binary from before both fixes, so it was run again on the final binary.
- **Live.** `loa-world` now runs the build of `1d42c7a7`, which includes the Blackfathom Deeps instance script fix. Startup reported: "Module content: 33 features, 1 changed, 0 failed"; "Dungeon Clear routes: 3 loaded, 0 switched off, 0 refused; running: Utgarde Keep (Normal); Ragefire Chasm (Normal)"; no error lines. Live had no saved Blackfathom Deeps instances, so the script's new save format affects nothing on disk. No client has been used on live: the fires unlocking for real players and Dungeon Clear in Ragefire Chasm and Utgarde Keep are untested in the client.

Progress (Dec 12, evening): Ingvar fixed; Utgarde Keep completes at the in-bracket standard on staging.
- **Why Ingvar wiped.** Boss fights now write a fight snapshot to the debug log every second. Each snapshot has every member's health, rage, distance to the boss, whether they are in front of it and what they are casting, plus the boss's cast and target. In the two wipes recorded this way, the tank died first, a few seconds after Dark Smash (42723), and everyone else died within six seconds after that.
  - Dark Smash is more than the frontal cone the playerbots Utgarde Keep strategy already dodges: it also stuns everyone within 200 yards (client `SpellEffect.dbc`). While stunned, the tank cannot block, parry or be healed. The level-72 warrior in quest gear (about 15,000 health) went from 89% to 36% health in one second.
  - The tank had also often used Shield Wall and Last Stand on the bridge trash just before Ingvar.
  - The Dec 11 note above, which blamed Staggering Roar, was wrong.
  - Before the fix, 4 of 5 Ingvar attempts at this level and gear wiped.
- **The fix, in two parts.**
  - In the playerbots Utgarde Keep strategy (`3948fbeb`): when Ingvar starts Dark Smash, the tank uses one damage cooldown that still works while stunned. It skips this if one is already up with more than 7 seconds left. Warriors use Shield Wall or Last Stand; the paladin, druid, death knight and monk cooldowns are on the list too.
  - In Dungeon Clear (`4e87b3d5`): before a boss that is still alive, the party also waits, for up to three minutes, until the tank has one of those cooldowns ready, and the leader is told. A tank that knows none of them does not wait.
- **Staging results.**
  - Ingvar at level 72 in quest gear: 9 kills in 9 attempts with no deaths. 3 attempts started at Ingvar, 3 started on the terraces, and 3 were the full runs below.
  - In 8 of those 9 the tank cast Shield Wall and then Last Stand during the fight. The exception came before the wait for cooldowns was added: the tank had already used both and survived at low health.
  - Utgarde Keep, level 72 in quest gear (average item level about 131), on the final binary: dungeon complete in all three full runs, with 35, 36 and 30 pulls in 21 to 23 minutes. Two of the runs had no deaths. In the other, a mage died in the first smithing room; the healer resurrected him and the run carried on. Before Prince Keleseth, the first run waited 66 seconds for the tank's cooldowns.
  - Also on the final binary, both with no deaths: Utgarde Keep with the Tier 6 party completed with 35 pulls, and Ragefire Chasm at level 16 in quest gear completed with 9 pulls (no pulls that failed to land).
  - Only a warrior tank was used. The other classes' cooldowns are untested.
- **The smithing-room death.** After every Heroic Throw, the warrior tank casts Charge (about 30 times per run). So it fights where the pack was standing, about 30 yards past the pull spot and often out of the healer's line of sight.
  - The first smithing room's pack has four units. In the run with the death, the tank fell to 14% health before Last Stand, and the mage died when the party moved in.
  - The tank charges like this in every run, so it is not caused by this change.
  - Keeping the tank at the pull spot (no gap closers until the pack arrives) would change fight behavior, so it has not been done.
- **Phase 0 status.** The Utgarde Keep gate (the whole dungeon, end to end, at the in-bracket level and gear) is met on staging with three completed runs, one of them with a death. Open: the smithing-room charge, and any check in the game client.
- **Live: deployed Dec 13, about 10:20 MST.** The staging-tested binary (`3948fbeb` and `4e87b3d5` on top of the `1d42c7a7` live build; SHA256 prefix `8a4b09a0994d62cd`) replaced `1d42c7a7` with nobody online. Only `loa-world` was restarted; there was no config or SQL change. On startup: module content 33 features, 0 changed, 0 failed; Dungeon Clear routes 3 loaded, running Utgarde Keep and Ragefire Chasm (Blackfathom Deeps stays switched off); route tables and the companion pool were unchanged. Not yet tried in the client.

Progress (Dec 13): Phase 1 started, earliest dungeons first (staging only; nothing new on live).
- **Order.** Dungeon-finder target levels: Wailing Caverns 19, Deadmines 16, Shadowfang Keep 20, Blackfathom Deeps 24, Stockade 24, Gnomeregan 28, Scarlet Halls 30, Scarlet Monastery 32, Razorfen Kraul 34.
- **Wailing Caverns (Normal), route 4, entrance to Verdan.** The way onto Lord Serpentis's ramp is a 6-yard step down that the navmesh does not join, so routes got a `drop` segment (the party gathers at the top, the bots step off to the landing, humans drop by themselves). Mutanus needs the Disciple of Naralex escort, which Dungeon Clear cannot run yet, so the route is `partial`: it ends "finished", not "dungeon complete". At level 19 in quest gear, two full runs finished with no deaths: 21 planned pulls and 27 unplanned fights, then on a later build 29 and 14 (32 minutes). Verdan joins the Serpentis fight; both die. The second run is on a build from before the last planner changes.
- **Deadmines (Normal), route 5, entrance to "Captain" Cookie.** At the target level (16) the bot party wiped every time, on Helix Gearbreaker or on the second elite trash pack. At level 18 (the dungeon-finder range is 15-21) four runs: one completed (16 planned pulls, 21 unplanned fights, 24 minutes; the tank died once to two elites and was resurrected), one wiped on Helix before the boss spots moved out of aggro range, one paused at Foe Reaper 5000 because the planner left his Defias Watchers alone, and one lost the tank to the ambush behind the Ironclad door and then stayed in combat. What the dungeon needed: the instance script fix (`540cb84b`: the other team's invisible entrance crew attacked Alliance parties); a section that must be cleared (Foe Reaper 5000 stays off line until his four Watchers die); "Captain" Cookie engages only from 5 yards; the tank uses the Defias Cannon to blow the Ironclad door.
- **Shadowfang Keep (Normal), route 6, entrance to Lord Godfrey.** At the target level (20) Baron Silverlaine's summoned worgen spirits killed the party. At level 23 (range 16-26) it completed with no deaths: 7 planned pulls, 23 unplanned fights, 21 minutes. Two earlier level-23 runs stopped on the spiral stairs (a bot off the navmesh, and the run's nearest route point picked the floor below); both are fixed.
- **Stormwind Stockade (Normal), route 7.** Three runs at level 24 all wiped in the entrance hall, where prisoners riot against the guards: first the planner ignored them (they were in combat with the guards), then it pulled ten at once, then the route walked into them. Ten more runs (stocks4-13) with crowd control (`1eb0824e`, `4ad6303c`, below): the riot pack (three elite Rowdy Troublemakers and four Petty Criminals, all called by any pull) was survived in 8 of the last 9; the one loss was on a build where the tank's Thunder Clap still broke the Polymorphs. The rest of the hall is not solved: two cell rooms face each other across the corridor, each inside the other's aggro radius from every doorway spot, so they are pulled together, and a second pack waits in the south room. After Heroic Throw the warrior tank Charges into the south room, the party follows, and that second pack joins. The hall was cleared with no deaths in 3 of the 9 runs; two of those then wiped in the next section (the north cells to Hogger), and the third was not followed to its end. Next: keep the tank at the pull spot (no gap closers) until the pack arrives.
- **Crowd control (`4ad6303c`, staging only).** In a pack with two or more elites, the tank marks elites next to the pull target with raid icons and each marked unit gets one caster (only mage Polymorph so far). The bots' own crowd-control strategies cast on the icon, and Dungeon Clear also orders the cast once the unit is in the fight. Held units are fought one at a time after the rest: the tank breaks the hold with an opener that hits or walks up and hits it. A pull is sized by weight (an elite 1, any other unit half, held units nothing, at most 4) instead of five units, and each planning pass pulls a fight through whichever of its units leaves the least fighting at once. Bots no longer cast area spells that would reach an enemy someone else holds (`1eb0824e`, under `AiPlayerbot.RespectCrowdControl`): the warrior tank's Thunder Clap broke both Polymorphs and the freed elites killed it. Switch: `LegendsBots.DungeonClear.CrowdControl` (default on). Ragefire Chasm on a build from midway through this work: dungeon complete, 13 pulls, no deaths, 19.5 minutes (13.4 before, since each hold is waited out or broken).
- **Engine (`fed22675`, `6217cef4`).** Drop segments, partial routes, sections that must be cleared. In tight tunnels most packs had no clean pull and were left alone, then met several at a time. After the existing wait and joined pulls, "loose" pulls now get a turn before anything is left alone: the tank may walk past the pulled pack's own units, keeps from everyone else their real aggro radius plus 4 yards, and a pack is the target and its own neighbours (a pulled creature's call for help does not chain); a chained pack of more than five is never pulled whole. Also: stuck combat with nobody fighting ends after 45 seconds; a boss pull that never lands pauses instead of looping; a scripted-stunned boss is waited for; a bot off the navmesh moves to where it was going; the nearest route point counts height; units fighting other creatures are planned. Ragefire Chasm on the final build: dungeon complete, 10 planned pulls, no deaths, no pulls that failed to land. Utgarde Keep and Blackfathom Deeps have not been re-run on it.
- **Live: deployed Dec 13, about 23:30 MST** (live was down after a WSL reboot at about 20:05). The binary for `d302654e` (SHA256 prefix `896b43555015`): the Phase 1 engine, crowd control, the Deadmines instance script fix, the area-spell guard and a fix to the patrol check of `4ad6303c`. That check measured edge to edge and planned the same pull again for minutes in Utgarde Keep's ghoul tunnel (staging, found by the regression run before the deploy). On this binary, on staging: Utgarde Keep level-72 quest gear, dungeon complete, 33 pulls, no deaths; Ragefire Chasm level 16, dungeon complete, 10 pulls, no deaths. On startup the route tables gained the `partial` and `clear` columns (module content 33 features, 1 changed, 0 failed); the same three routes loaded, Utgarde Keep and Ragefire Chasm running. Crowd control is on (the default). The Phase 1 routes are not in the shipped rows. Not yet tried in the client.
- **Stockade, next round (Dec 13-14, staging only, not committed).** Eight more runs (stocks14-21) with three changes in the working tree. First, the tank holds its ground (playerbots' combat `stay`) while the way to its target passes an idle unit, or while it has nothing to close in on. Second, the tank leaves every party crowd-control icon alone, not only moon (it had attacked the square-marked Vicious Thug and broken every Polymorph on it). Third, casters and the hold break no longer walk past idle units. The entrance hall was cleared in 3 of 5 runs after these changes, but three of those five ran with a stale combat `stay` on the tank, which playerbots had saved when a run was stopped mid-pull. Dungeon Clear now drops such a leftover at the start of a run. The next section, the north cells (Riverpaw gnolls in cells facing each other), was never cleared: every gnoll left alone, then stalls and a wipe. Utgarde Keep with the hold (`uk72-hold10`) lost both mages in the proto-drake hall: the tank held its ground for 33 seconds while Proto-Drake Handlers fought from range. So the hold is not ready and is not on live. Next: limit the hold to a few seconds per fight, then rerun Utgarde Keep, Ragefire Chasm and the Stockade.
- **Stockade finished (Dec 14, staging only).** Three full clears in a row at level 27 in quest gear, with no deaths: 15, 11 and 9 planned pulls, 19, 18 and 14 minutes. The dungeon-finder range is 20-30 and the target 24. Deadmines and Shadowfang Keep were likewise tested two to three levels above their targets. At 24 the entrance hall cleared about half the time, and the north cells failed. That corridor is about 12 yards wide, between elite gnoll cells 35 yards apart, and a level-24 gnoll's aggro reach is about 23 yards. So any drift by a bot mage woke the next pack. What it took:
  - Route: the north cells must be cleared (`clear`), and a new section clears Hogger's room before the boss. The room's gnolls had been left alone, then came with Hogger.
  - On this route only (`LegendsBots.DungeonClear.HoldPullSpot`, default `34:1`): the tank holds its ground, as in the round above, for at most 12 seconds of waiting per fight. Casters, the hold break and Rescue do not walk past idle units. When units fight the party from out of the tank's sight for 8 seconds (gnolls standing in their cell), the tank walks just until it sees the nearest.
  - Fight layer, all routes: the tank leaves every party crowd-control icon alone, not only moon.
  - All routes, leftovers only: a combat `stay` left on the tank by a cut-off run is dropped at the start of a run, and a chase left over from a fight is cleared.
  - The route ships switched off (add `34:1` to the Routes list). On the same binary: Ragefire Chasm (level 16) dungeon complete, 14 pulls, no deaths, with six two-Polymorph pulls; Utgarde Keep (level 72 quest gear) dungeon complete, 35 pulls, no deaths; Blackfathom Deeps (level 24) dungeon complete, 27 pulls, 14 unplanned fights, no deaths, 28 minutes (bfd13-15 on an older build: 25-27 pulls, 12-14 unplanned fights, about 26 minutes). The tank hold did not run on any of these. Not on live.
- **What this shows.** The routes and the leader layer reach the last boss in Wailing Caverns, the Deadmines and Shadowfang Keep. The fight layer is the weak part at the dungeon-finder target level: the Cataclysm remakes (Deadmines, Shadowfang Keep) wiped a quest-geared bot party at the target level and passed two to three levels higher. That is a fight-script and bot-play question, not a route one, and it affects "you lead" as much as Dungeon Clear. No new route meets the three-clean-runs gate yet, so none is in the shipped route rows.

Progress (Dec 14, afternoon): Blackfathom Deeps and the Stockade are on live; more Phase 1 runs on the live binary (staging).
- **Live: deployed Dec 14, about 13:19 MST**, with no human player online. The build of `aa4cea80` (SHA256 prefix `1dd5b07d74922b58`) replaced `d302654e`, and the live `LegendsBots.DungeonClear.Routes` is now `"574:1, 389:1, 48:1, 34:1"`. On startup the route rows gained the Stockade (module content 33 features, 1 changed, 0 failed), and the log read "Dungeon Clear routes: 4 loaded, 0 switched off, 0 refused", all four running. The Stockade needs level 27. Blackfathom Deeps and the Stockade are live but not yet tried in the client. Wailing Caverns, the Deadmines and Shadowfang Keep are still not in the shipped rows.
- **Wailing Caverns, level 19:** finished (the route ends at Verdan) with no deaths: 31 planned pulls, 12 unplanned fights, 32 minutes, 8 Polymorphs. That makes three full runs with no deaths at the target level, but the first two were on older builds.
- **Shadowfang Keep, level 23:** three runs. One was dungeon complete with no deaths: 7 planned pulls, 25 unplanned fights, 22 minutes. One wiped at Baron Silverlaine. One stalled at Silverlaine because of the test harness. Dungeon Clear waits until every human is within 40 yards of the tank. There the party spot is 33 yards from the tank spot, and the headless leader follows the healer, so it stood 40.3 yards away for ten minutes. The harness now walks toward the tank while Dungeon Clear says it is waiting, as a player reading the status would. In all six level-23 runs (with the three from Dec 13), the tank woke the trash next to the boss while walking to its spot for Silverlaine. That was a Shadowy Attendant every time, and a Haunted Servitor as well in four runs. In four runs the boss joined that fight about 30 seconds later without being pulled. Three of those runs killed him, and the fourth wiped with Wolf Master Nandos as the summoned spirit. In one run he was pulled on his own, and in the stalled run he never came. Next: pull that trash before the boss section.
- **Deadmines, level 18:** three runs, none complete. The level-18 tally is now one complete run out of seven.
  - The first run reached Ironclad Cove (section 13 of 15, 16 planned pulls, 19 unplanned fights) with no deaths, then paused "(stuck?)". After a fight on the dock, a mage stood where the navmesh gave no path ("type 4"). Dungeon Clear moved it to its spot, but from that spot there was again no path, and a bot is moved this way at most once a minute.
  - The second wiped at Helix Gearbreaker. The tank pulled him on his Lumbering Oaf, and an Oaf Lackey joined and went for the casters. The tank's target switched between the Oaf and the Lackey every second. When Helix left the Oaf, the 1,217-health tank went from full health to dead in about five seconds.
  - In the third, the tank died alone in the goblin foundry. After the planned pull of one Goblin Overseer, the party stood about 40 yards past the pull spot, and the tank was 8 yards from a second Overseer at its spawn point. About 45 seconds later that Overseer attacked the tank. The second run met it at the same spot and lived. The tank lasted 15 seconds. The two bot mages stayed out of combat the whole time, and the healer lost sight of the tank.
- **What this shows.** At the target level, the routes keep reaching the far end. The losses come from three things: fights the route lets join (the pair next to Silverlaine, the Oaf Lackey at Helix, the second foundry Overseer), bots that do not help when only the tank is in combat, and one movement case on the Ironclad Cove dock. Wailing Caverns is the only Phase 1 route with three runs and no deaths.

Progress (Dec 14 evening to Dec 15): Deadmines fixes at level 18 (staging only, not on live).
- **Engine (`Runtime.h`), all routes:**
  - Civilians out of combat (the goblin foundry's Mine Bunny, a hostile elite among the Overseers) are no longer planned around. The Bunny had turned down every pull in the foundry.
  - Damage dealers still out of combat while the tank fights walk until they see the tank's target, because a bot picks targets only among units it sees. In the foundry both mages had stood out of the fight while an Overseer killed the tank. They never walk past idle units for this, nor to reach a unit they must Polymorph. On the Ironclad Cove dock, a mage stepping into sight had woken two Defias Pirates on the beach.
  - A healer moves until it sees the tank however close it stands. At the Ironclad Cove door the healer stood 7 yards away behind the door frame and never healed while four Defias elites killed the tank.
  - Unplanned fights get crowd control: with two or more elites, each mage holds one, chosen in the first 6 seconds; elites that join later, up to 15 seconds in, get the mages still free. A civilian hit into the fight is held first.
  - When the tank's target is a civilian or a held unit, it takes what hits the party (Rescue). When a unit fights from out of the tank's sight while the tank has no target, the tank walks until it sees it on every route, not only the Stockade. In the mast room a hidden Defias Envoker kept a fight going for five minutes.
  - Units more than 50 yards ahead with no clean pull are tried again from closer instead of being left alone, and the walk stops 35 yards short of them. In the Ironclad Cove one patrolling Monstrous Parrot had turned down every pull of the 24 units on the dock, so they all came as unplanned fights.
  - A section that must be cleared, and whose next boss is asleep when it begins (the Defias Watchers and Foe Reaper 5000), pulls its last unit from at least 28 yards from that boss if any spot allows, and walks no further once the boss is awake.
  - An object's state change right after use counts: the Defias Cannon is back in its spawned state a moment after it fires, and one run paused waiting for it.
  - Formation spots must be reachable both ways (the dock's "no path" stall), and the server log names every unit as it joins a fight (debug).
- **Route `36-1-deadmines.json`:** new sections for Glubtok's two Ogre Bodyguards (every run had woken them while taking the boss spot, and in about half of all runs Glubtok joined that fight) and for the Oaf Lackey beside Helix (it joined the Helix fight in two runs). The Defias Watchers are walked the other way round, and the party waits 9 yards behind the tank at the Defias Cannon instead of 32, so it is close when the tank meets the elites behind the cove door.
- **Runs (level 18, quest gear, 16 runs on builds dm16 to dm26 while these were added):** 8 reached the end of the dungeon, 3 of them with no deaths (dm18-dm18-1, dm18-dm24-1, dm18-dm25-1: 15, 22 and 25 planned pulls, 24 to 27 minutes). Of the other 8, two stopped on problems fixed since (the hidden Envoker, the Defias Cannon), one was cut short on a bad anchor, and one is not counted because the WSL host slept for 40 minutes in the middle of it. Deaths in the counted runs, by place: the Defias Squallshaper and Pirate packs on the dock three times; the Defias elites behind the cove door twice; Helix Gearbreaker twice (once with the Oaf Lackey, fixed by the route; once on his own: about two hits a second for 150 to 450 damage after the Oaf dies, and the 1,217-health tank lasted 7 seconds); Foe Reaper 5000 once (it enrages at 30%, on Normal too); Admiral Ripsnarl once; the foundry Overseer with the Mine Bunny once (fixed); Glubtok with his bodyguards once (route section added after that run).
- **What this shows.** The route and leader problems found at level 18 are fixed. What still kills the party is fight damage against a level-18 party with no talents: two of the three bosses that still kill are damage races (Helix's second phase, the Foe Reaper below 30%), and the dock packs come four or five elites at once. The route is not three clean runs in a row yet.

Progress (Dec 15, afternoon and evening): the Deadmines cleared three times in a row at level 18, twice over (staging only, not on live).
- **Runs after `5b37d966` (level 18, quest gear, same party and snapshot), by build:**
  - `dm27` (the code of `5b37d966`), three runs, all reached "Captain" Cookie. dm27-1: a mage died at Admiral Ripsnarl (Go for the Throat after a vanish). dm27-2: no deaths. dm27-3: the tank died on the Ironclad Cove dock, at a Defias Squallshaper and Pirate pack.
  - `dm27` with the tank holding its ground on the whole route (staging config only, `HoldPullSpot = "34:1, 36:1"`), one run: complete, but the tank died in Ironclad Cove and a mage at Ripsnarl.
  - `dm28` (the tank no longer walks into sight of a hidden unit past idle units for the first 30 seconds), with the same whole-route hold, one run: paused in the goblin foundry. A Goblin Overseer went for a mage while the tank held its ground with no target, and the mage died. The whole-route hold was dropped after this run.
  - `dm29` (units that join a planned pull within 15 seconds get the mages still free, as in unplanned fights), one run: complete, but a mage died on the dock. A second Squallshaper joined the planned pull, the tank went after it, and the mage walked 36 yards to see the tank and woke two Pirates by the ramp.
  - `dm30` (the Ironclad Cove section alone holds its ground: a new `hold` flag on route sections), three runs in a row: all complete with no deaths and no pause. 30, 29 and 26 pulls, 14, 13 and 13 unplanned fights, 27.8, 27.8 and 26.5 minutes. The lowest health of any member in a fight was 33%, 24% and 26%.
  - `dm31` (`dm30` plus the stuck-combat fix below), three more runs in a row, with the route read from the shipped `install.sql`: all complete with no deaths and no pause. 29, 24 and 30 pulls, 14, 16 and 15 unplanned fights, 26.6, 26.6 and 28.6 minutes, lowest health 36%, 31% and 33%.
  - Every run left the same 12 to 14 units alone as earlier runs (four Goblin Overseers, the Defias Enforcer, Shadowguard and two Blood Wizards, and Parrots, Pirates and a Squallshaper in the cove).
- **Regression runs.** On `dm30`: Utgarde Keep 72 complete (36 pulls, no deaths), Ragefire Chasm 16 complete (14 pulls, no deaths), the Stockade 27 complete (11 pulls, no deaths). Blackfathom Deeps 24: the first run stalled in the moonshrine ruins, where a Barbed Crustacean in the water stopped 5 yards below the tank, out of its sight, and kept the party in combat; the run was stopped after 17 minutes of that. The second run was complete (32 pulls, no deaths). That gave the stuck-combat fix in `dm31`: an attacker that can neither hit its victim in melee nor see it counts as fighting nobody, so its combat ends after 45 seconds. On `dm31`: Blackfathom Deeps complete (29 pulls, no deaths; the crustacean joined but came up and was fought, so the new path did not run), Utgarde Keep complete (34 pulls, no deaths), Ragefire Chasm complete (12 pulls, no deaths).
- **The Stockade at 27 is not clean on any build now.** On `dm31`, one run lost a mage and two stalled in the north cells. All three went wrong at the same pull: "the north cells to Hogger must be cleared; pulling Riverpaw Shaman regardless of the units nearby". Walking into position for it wakes two cells at once. In the stalled runs, a Riverpaw Shaman went on hitting the healer or a mage from 35 yards. The tank would not walk to it past an idle Riverpaw Looter (the hold's rule for units that hit the party), it was out of Taunt range, and the mages did not attack it. That refusal has no time limit, so the fight never ended. None of these runs used the code changed since the live build: no stuck-combat ending, no seek refusal, and no held section. The live binary (`hold13`), run twice the same evening as an A/B, stalled the same way at the same pull once; the other run was complete with no deaths (16 pulls). So the live Stockade route can stall there too. The 5 earlier runs at 27 (the three acceptance runs and the `dm27` and `dm30` regressions) got through this pull.
- **Route shipped switched off.** The Deadmines is now route 5 in the DungeonRoutes `install.sql`, with minimum level 18, the level it was proven at (target 16, where the party wiped every time). It runs only where `36:1` is added to `LegendsBots.DungeonClear.Routes`. Live does not list it and runs an older build without these fixes.
- **Still open.** Ripsnarl's Go for the Throat killed a mage in 2 of the 8 runs from `dm27` on that reached him (dm27-1 and the whole-route hold run). A mage that steps into sight of the tank (not of its target) can still walk past idle units; the cove hold made that walk unneeded in the six `dm30` and `dm31` runs, but the walk itself is unchanged. The stuck-combat ending has not run on staging yet. The Stockade's refusal to walk past idle units to a unit hitting the party needs a time limit, like the hold's 12 seconds (proposal, not built).

Progress (Dec 16, morning): the Deadmines is on live (not yet run in a client).
- **Build.** `loa-custom` at `1219f314` was pushed. The live binary before this (the companion chat build of `cf2e7e1e`) differed from `1219f314` only in `DungeonClear/Route.h` and `Runtime.h`, which match the `dm31` staging build. The candidate was built from the companion chat build tree with those two files (SHA256 prefix `8d305ab37ca88878`).
- **Staging runs on that exact binary.** Startup: 35 features, 0 failed; "Dungeon Clear routes: 5 loaded, 0 switched off, 0 refused". Utgarde Keep at 72: dungeon complete, 35 pulls, 6 unplanned fights, no deaths. The Deadmines at 18: dungeon complete, 26 pulls, 13 unplanned fights, no deaths, about 27.5 minutes. No Stockade run on this binary; its north-cell stall (above) is unchanged.
- **Live: deployed Dec 16, 09:51 MST**, with no human player online. The live `LegendsBots.DungeonClear.Routes` is now `"574:1, 389:1, 48:1, 34:1, 36:1"`, and the route tables gained route 5 and the `hold` column (Ironclad Cove, the only held section). The log read "Module content: 35 features, 3 changed, 0 failed" and "Dungeon Clear routes: 5 loaded, 0 switched off, 0 refused". The companion tables were unchanged. The first attempt rolled back automatically and the previous binary came back up. The deploy script expected one changed feature, but when DungeonRoutes changes, ModuleContent also re-applies the module's later features (CompanionRole and CompanionChat, which only create missing tables). The script was corrected and the second attempt passed.

Progress (Dec 16-17): Gnomeregan clears three times in a row at level 28 (staging only, not on live).
- **Route 8, Gnomeregan (Normal), front entrance to Mekgineer Thermaplugg.** It runs through the Hall of Gears (the upper ring, the ramp past the Clean Zone, the floor), Viscous Fallout, the west tunnel and the Engineering Labs ring, Electrocutioner 6000 on the central platform, the workshop and the Launch Bay, Crowd Pummeler 9-60, then back across the Engineering Labs floor and down the Dark Iron tunnel to the Final Chamber door and Thermaplugg. It has 14 sections and about 2,900 yards of walking.
  - The Final Chamber door is closed until someone clicks it. Its lock needs no key and no skill, so the tank opens it (an `interact` section, as with the Deadmines' Defias Cannon).
  - Grubbis is not on the route. He is summoned only by Blastmaster Emi Shortfuse's escort, which Dungeon Clear does not run, and he is optional. The route still ends with "dungeon complete", because Thermaplugg is the last boss.
  - The instance script keeps no boss data, so each boss's death counts.
  - Thermaplugg's buttons are not used.
- **Survey.** The navmesh tiles generated on Dec 11 join every boss to the entrance. The pull lists were drafted offline, from the creature spawns within 26 yards of each leg's navmesh path (the same path build the server uses). The friendly Mecha-Marines, Holdouts and gnome vendors are excluded. `dungeon_route_tool.py check` on staging: all legs walk.
- **Runs.** Level 28 (the dungeon-finder target; range 24-34), quest gear with an average item level of about 28. All runs were on `worldserver-dmlive1`, the Dec 16 live build, with no engine change. The route rows came from the lane's `install.sql`.
  - gn28-1: dungeon complete, 39 planned pulls, 11 unplanned fights, no deaths, 35.4 minutes. The lowest health of any member in a fight was 61%.
  - gn28-2: dungeon complete with no deaths (41 pulls), but the host was suspended for almost two hours in the middle of it, so it is not counted.
  - gn28-3: dungeon complete, 39 pulls, 13 unplanned fights, no deaths, 35.1 minutes, lowest health 56%.
  - gn28-4 (after a host reboot): dungeon complete, 42 pulls, 8 unplanned fights, no deaths, 36.3 minutes, lowest health 50%.
  - So the gate is met at the target level: three clean runs in a row, with no pauses.
- **Left alone.** Every run left the same units alone: one Leprous Defender on the way to the Launch Bay, and in the Dark Iron tunnel two Arcane Nullifier X-21, four Dark Iron Agents, a Mobile Alert System and a Dark Iron Land Mine. In two of the four runs the Dark Iron Ambassador (a rare) was left alone too.
- **Closest call.** In gn28-2, right after the host woke up, a mage fell to 13% health in a fight with an Arcane Nullifier X-21 (which casts Reflection Field and Mass Nullify). The cause was not looked into.
- **Shipped switched off.** Route 8 is in the DungeonRoutes `install.sql` with minimum level 28. It runs only where `90:1` is added to `LegendsBots.DungeonClear.Routes`. Nothing changed on live.

Progress (Dec 16-17): Shadowfang Keep clears three times in a row at level 23 (staging only, not on live).
- **Route `33-1-shadowfang-keep.json` (route 6, now in the shipped rows, switched off, minimum level 23).** A new section, Baron Silverlaine's dining hall, comes before Silverlaine and must be cleared (`clear`), with the tank holding its ground (`hold`). In all six earlier level-23 runs the tank had woken the hall's Haunted Servitors and Shadowy Attendants while walking to its spot for the boss, because the courtyard section's corridor ended at the hall door. The courtyard section now ends 4 yards earlier, in the kitchen, so no hall unit is in its corridor and none can be left alone there. Silverlaine's party spot is now inside the cleared hall, 16 yards behind the tank spot instead of 33. The four Ghostly Cooks in the kitchen are no longer pulled: in the first run the planner pulled all four together (a joined, loose pull of four elites) and they killed the 1,731-health tank in six seconds, while in every earlier run the party walked past three of them without a fight.
- **Fight layer, playerbots `cata-sfk` (Shadowfang Keep only).** Every run in which Silverlaine's random worgen spirit was Wolf Master Nandos had wiped (level 20 on Dec 13, level 23 on Dec 14, and run r4 below). Nandos summons three Lupine Spectres at once. Each has about 450 health, and on Normal each hits the tank for about 450 (Silverlaine himself hits for about 50). The cause is world data: the Normal-mode damage modifier of the Lupine Spectre in `creature_template_difficulty` is 32.5 (Nandos 4.1, Silverlaine 5). The mages had been shooting Nandos. Damage dealers now kill the spectres before every other spirit, and a paladin casts Lay on Hands on a party member below 60% health that spectres are hitting. With this, Nandos came in two later runs and both survived, once with the tank at 3% health. The data itself is not changed (a question for the user).
- **Server script (Shadowfang Keep only).** Commander Springvale's Desecration Stalker (a level-87 bunny that carries the Desecration aura) meleed whoever stood on it, for 9,523 and 15,552 on the tank in run g3 (and 10,966 in a Dec 13 run). It is now passive and never attacks.
- **Engine (`Runtime.h`, all routes, only where a run used to pause).** A unit is left alone after ten planning rounds without a clean pull, counted during a 30-second wait. A fight during the wait used up the 30 seconds without rounds, and the run then paused with "No safe pull spot was found" (run r3: an unplanned fight took 25 of the 30 seconds on the long climb). It now waits again instead. This ran once in each of g1 and g2 and never in the regression runs.
- **Runs at level 23 (quest gear, snapshot `sfk-level23`, route rows from the lane's `install.sql`).**
  - On the live binary (`dmlive1`): r1 wiped on the four Ghostly Cooks (fixed in the route). r2 was stopped early (same data). r3 paused with "No safe pull spot" after Silverlaine and Springvale, with no deaths. r4 wiped at Silverlaine on Nandos's spectres. r5 was dungeon complete with no deaths: 15 planned pulls, 21 unplanned fights, 26 minutes.
  - On `sfk2` (engine fix and spectre fight layer): g1 and g2 were dungeon complete with no deaths (15 and 16 planned pulls, 16 and 19 unplanned fights, 26 and 29 minutes). g3 was dungeon complete, but the tank died at Springvale to the Desecration Stalker; the healer resurrected it.
  - On `sfk3` (`sfk2` plus the stalker fix): g4 was cut off 24 minutes in when the host froze (an environment failure, not counted). **g5, g6 and g7 were dungeon complete with no deaths and no pause: 14, 15 and 16 planned pulls, 19, 18 and 20 unplanned fights, 27, 27 and 26 minutes, lowest health of any member 55%, 42% and 30%.** The spirits were Odo in all three, plus Rethilgore in g6.
  - The hall section's planned pulls worked in every run that reached it. But in four of the eight runs that cleared the hall (r5, g2, g5, g6), Silverlaine joined the hall's last fight without being pulled. The last Shadowy Attendant stays at its spawn, 20 yards from the boss and out of the mages' sight behind the table. The tank holds its ground for the 12 seconds the hold allows, then walks to it and comes within the boss's reach. Every one of those runs killed him with no deaths.
- **Regression runs on `sfk3`.** Utgarde Keep at level 72 (`t6-level72-full`): dungeon complete, 34 pulls, 6 unplanned fights, no deaths. Ragefire Chasm at level 16: dungeon complete, 11 pulls, no deaths, no pull that failed to land, 1 joined pull. The Deadmines at level 18: dungeon complete, 23 pulls, but a mage died at Helix Gearbreaker eight minutes in (a 902 critical hit from Helix), one of the spots where earlier Deadmines runs lost people. The engine's new wait never ran in the Utgarde Keep, Ragefire Chasm or Deadmines runs, and the other changes only act in Shadowfang Keep. On `sfk2`, Utgarde Keep was dungeon complete but a mage died in the first smithing room 91 seconds in, the known spot.
- **Still open.** Silverlaine joining the hall's last fight (above): the tank's 12-second hold runs out before anyone kills the attendant. The Lupine Spectre's damage data (and the Ghostly Cook's 21.9, the Shadowy Attendant's 20.4 and the Mindless Horror's 15) would hit a real level 15-21 party as hard. The level-20 target is untested on these fixes.

Progress (Dec 16-17): the Stockade's north-cell stall is fixed, and the Stockade clears three times in a row at level 27 again (staging only; nothing on live).
- **What went wrong.** In every Stockade run at level 27 before this (14 full runs), the north cells came down to a last-resort pull: no clean pull exists, so the section, which must be cleared, pulled "regardless of the units nearby" the first unit along the route, a Riverpaw Shaman in the west cell. Its spot is in the corridor right in front of the east cell, and the walk there (and the party waiting 5 yards behind the tank) woke the east cell and a Riverpaw Looter beside it as well: about eight elites at once, two of them held by Polymorph. Five of the 14 runs went wrong in that fight. In three (two on `dm31`, one on the live binary) a Riverpaw Shaman and a Poacher stayed in their cell, out of the mages' sight, and hit the healer and a mage for over eight minutes, while the tank refused every 5 seconds to walk past an idle Looter to them; that refusal had no time limit. In two, a mage died: once after the tank's 12-second hold ran out and it walked north toward Hogger's room (`dm31`), once within three seconds of the pull, when five gnolls went for the same mage (`st4`, below). Bots pick targets only among the attackers they can see, so the mages never take on a ranged gnoll behind its cell bars.
- **Engine, routes that hold their ground only** (the Stockade, and the Deadmines' Ironclad Cove section; other routes are unchanged):
  - `6611a911`: Rescue's refusal to walk past idle units to a unit hitting the party lasts 30 seconds per fight, then the tank goes for it. Neither that refusal nor the hold's 12 seconds count the seconds in which the unit loses health (looked at every 3 seconds). With only the 30-second limit (`st1`), the 12 seconds ran out while the mages had a Riverpaw Poacher in Hogger's room down to 40%; the tank's Charge and walk toward it woke Hogger and five gnolls, and the party wiped.
  - `b939cae2`: a section's last-resort pull weighs every unit and spot by the idle units its walk would wake as the server decides it (inside the unit's aggro radius plus a yard and in its line of sight, checked every 2 yards of the walk and a yard and a half to either side), and takes the fewest, the first along the route among equals. Units that no spot sees at all (the east cell, behind bars from every spot in pull range) are then woken once each by walking to the point of the path from which they see the party. In the north cells the first last-resort pull is now the lone Riverpaw Looter at the corridor's far end, from the corridor's south end, which no cell sees ("the walk wakes 0" in all three gate runs).
- **Runs, level 27, quest gear (snapshot `stocks-level27`), route rows from the branch's `install.sql` (unchanged):**
  - `worldserver-st1` (the 30-second limit alone), one full run: wiped in Hogger's room as above (10 pulls). A second run was stopped in the entrance hall to switch binaries.
  - `worldserver-st4` (`6611a911`), three full runs: all dungeon complete. 12, 13 and 13 pulls, 7, 6 and 8 unplanned fights, 16.0, 16.2 and 17.2 minutes. The first and third had no deaths (lowest health of any member in a fight 64% and 61%). In the second, a mage died at the north cells' first pull and was resurrected. No stall.
  - `worldserver-st5` (`b939cae2`, SHA256 prefix `3996ab673a60af52`), three full runs in a row: all dungeon complete with no deaths and no pause. 17, 13 and 17 pulls, 7, 5 and 6 unplanned fights, 19.7, 17.0 and 17.3 minutes; lowest health of any member in a fight 74%, 7% and 53%. The 7% was a mage in the north cells of the second run: the healer walked toward a Riverpaw Shaman fighting from its cell and woke both cells. That is the gate, met again at level 27, so the minimum level stays 27. No log gap over 20 seconds in any counted run.
- **Regression runs on `worldserver-st5`, all dungeon complete with no deaths:** Ragefire Chasm 16, 12 pulls, 6 unplanned fights, no pull that failed to land, 12.2 minutes (`dm31`: 6 unplanned too); Utgarde Keep 72 (`t6-level72-full`), 38 pulls, 6 unplanned fights, 21.5 minutes; the Deadmines 18, 27 pulls, 17 unplanned fights, 26.6 minutes, lowest health 38% (the hold's new wear-down rule ran once in Ironclad Cove).
- **Level 24 (the target), one try on `worldserver-st5`** (snapshot `stocks-level24`, a staging-only copy of the route rows with minimum level 24): dungeon complete, 14 pulls, 6 unplanned fights, 20.5 minutes, the furthest a level-24 party has got, but a mage died in the north cells and was resurrected. The pull of the lone Looter also called the Riverpaw Shaman near the next cells, which then fought from out of sight; the mage walked into the corridor to reach it and woke both cell rooms. The same happened at level 27 in the second gate run, which survived it. So the minimum level stays 27. Next: keep casters from walking into sight of a unit past idle units when it fights from cover (as the tank already does), or pull that Shaman first.

Progress (Dec 17, evening): the three lanes merged and run together (staging only, not on live).
- **Branch `integrate/dc-lanes`**: `loa-custom` at `0556eb34` with `lane/gnomeregan`, `lane/shadowfang` and `lane/stockade` merged (conflicts only in the shipped rows, the policy test, the README, the roadmap and `conf.dist`). The policy test passes with seven shipped routes.
- **One binary, `worldserver-integ1`** (SHA256 prefix `5b1524a7a5a7bb4b`), route rows from the merged `install.sql`, all seven routes listed. One run each, all dungeon complete with no deaths and no pause: Utgarde Keep 72 (38 pulls), Ragefire Chasm 16 (12), the Deadmines 18 (27), the Stockade 27 (18), Shadowfang Keep 23 (16) and Gnomeregan 28 (42).
- Shadowfang Keep and Gnomeregan ship switched off (add `33:1` and `90:1`). Nothing changed on live.

Progress (Dec 17, late): live updated (not yet tried in a client).
- `loa-custom` `77d15027` (the three lanes merged) pushed. Live runs `worldserver-integ1` (SHA256 prefix `5b1524a7a5a7bb4b`), the binary of the run above: the Dec 17 live build (`0556eb34`) plus the three lanes. The companion commits after `0556eb34` on `loa-custom` are not in it.
- `LegendsBots.DungeonClear.Routes` on live gains `33:1` and `90:1`: seven routes running (Utgarde Keep, Ragefire Chasm, Blackfathom Deeps, the Deadmines, Shadowfang Keep, the Stockade, Gnomeregan). ModuleContent re-applied DungeonRoutes (35 features, 3 changed, 0 failed); companion tables unchanged. Backup and rollback: `/var/tmp/loa-backups/pre-live-lanes-pjcAlpJE`, SQL snapshot `/var/tmp/loa-live-sql-0556eb34`.

1. **Finish Utgarde Keep (Normal).** Add Skarvald and Dalronn, then Ingvar and the final doors. This proves a route can run a whole dungeon to completion: the session ends when the last boss's instance state reads done, and status reports "dungeon complete".
2. **A fair bar for level and gear.** Re-run Utgarde Keep with a party at the dungeon's recommended level in quest-level gear (green and blue items), not tier 6. Every later dungeon is accepted at its own level, in level-appropriate gear. Without this, a passing run says nothing about real players.
3. **Pulls that work at any level.** The tank currently opens with Heroic Throw, which a level-15 warrior does not have. Pick the opener by what the tank's class and level actually has:
   - a throw or shoot;
   - Avenger's Shield;
   - Death Grip;
   - Moonfire or Faerie Fire;
   - a hunter-style pull;
   - otherwise, walk into body pull and back up.

   Crowd control gets the same treatment: Polymorph, Hex, Repentance, Freezing Trap, Sap, or none. Without crowd control, the planner sizes pulls to one mob. Tests cover each class's tank kit.
4. **Routes in a database table.** Move routes out of `Route.h` into a ModuleContent table in the world database, with Utgarde Keep as the first seed rows. The plan for those tables:
   - **Tables:** `legends_dungeon_route`, `legends_dungeon_segment`, `legends_dungeon_point`, `legends_dungeon_unit`.
   - **Loading:** read at startup and on `.reload config`.
   - **Validation:** each route is checked on load, against the self-check in step 7. A route that fails is disabled with a log line, without stopping the server.
   - **Running sessions:** a reload does not affect sessions already running; they keep the route they started with.
   - **Later:** once every dungeon passes, the tested rows are compiled into the server, and the table stays as an override only if still useful.
5. **Recruited and leaderless parties.** Today every bot must be one you control. Also accept managed random bots in your party that treat you as their master, the same rule chat orders already use. Low-level characters can then run dungeons with bots from `.legends recruit`. The session's leader also becomes an abstraction rather than "a real player", which the bot-only runs below need.
6. **When no bot is a tank.** Today `start` refuses with "needs a bot tank that you control". It should work out the best fix and offer it:
   - **A bot could tank in another spec.** That means a warrior, paladin, druid, monk or death knight. The reply names the bot. `.legends dungeon start respec <name>` then asks for confirmation and makes the switch:
     - it uses the bot's second spec if the bot has dual spec, otherwise the existing `talents spec <tank spec>` command;
     - it refuses for bots below level 10, in combat, or without the tank's required gear (a shield for a Protection warrior or paladin);
     - it offers to switch the bot back when the run ends.
   - **No bot can tank.** The reply suggests `.legends recruit` before entering, since it only fills roles outdoors, or leading the run yourself.
   - **Unverified tanks.** Paladin, druid, monk and death knight tanks are not yet verified for leading; only a warrior has been. Each class needs one staging run before it is allowed.
7. **Route tools.** One staging script turns a GM walk into a draft route:
   - records navmesh legs between the anchors we give it;
   - lists creature spawns from the database within the corridor (the draft allowlist, which we prune by hand);
   - fills in boss entries and their instance-script state IDs from the instance script and the boss list in `DungeonEncounter.dbc`;
   - writes the route as SQL rows for the route tables.

   A route self-check then confirms:
   - every anchor is on the navmesh;
   - consecutive anchors have a ground path between them;
   - every boss state ID exists;
   - no allowlisted mob is also a boss.
8. **New segment kinds**, each with unit tests and a staging replay before any dungeon uses it:
   - `Interact`: use a game object or gossip, then wait for the door or object state to change.
   - `WaitFor`: hold until an instance state or an NPC flag changes, with a timeout that pauses the run.
   - `Wing`: on shared maps, choose the wing from where the leader entered or from the dungeon-finder entry.
   - `Vehicle` (shape D): board, travel or joust, and dismount, with the existing `wotlk-occ` and `wotlk-toc` strategies doing the fighting. Built in Wrath's special-mechanics pass.
   - `Escort` and `Defend` (shape C), later: follow or hold near an NPC and fight whatever attacks it. Build only once the A and B dungeons of an expansion are done.
9. **Turn routes on and off live.** Add `LegendsBots.DungeonClear.Routes`, a list of map:difficulty pairs. A route can then be disabled with a config reload instead of a rebuild, as can each route row's own enabled flag. On an unsupported map, `start` says which dungeons are supported.
10. **A reusable acceptance kit:**
   - **Fixtures:** a factory that makes staging-only parties for any level bracket and faction (generalizing `/var/tmp/loa-uk-five-create.py`).
   - **Test runner:** the `/var/tmp/loa-dc-run.py` runner takes the map, difficulty and level as parameters.
   - **Skill:** the `accept-loa-dungeon-clear-staging` skill is updated to match.

Phase 0 is done when Utgarde Keep (Normal) passes end to end at an in-bracket level and gear, and when one Classic A dungeon passes using only the new tools and openers. The best candidate for that is Ragefire Chasm or the Stockade.

## The per-dungeon recipe

1. **Survey:** walk the route in GM mode on a disposable instance. This gives the draft route (geometry only, not combat evidence).
2. **Look up the boss script:** check the boss's script and the bot strategy, if one exists, for its mechanics.
3. **Run with an ordinary party:** a staging-only, level-appropriate party with no GM powers, using the bot strategies the dungeon has.
4. **Acceptance bar, all on staging:**
   - three consecutive clear runs with 0 deaths;
   - one recovery run covering pause and resume, a manual follow or stay order, a death, and a wipe;
   - one handoff run: the player leads to a midpoint, `start` resumes from there, then `stop` hands the lead back;
   - one run with the switch off.
5. **Commit:** one commit per dungeon (route data, tests, README table row). Bigger engine pieces go in their own commits.
6. **Ship and enable:** the route ships live disabled in `DungeonClear.Routes`. It is enabled after an in-client run by you, or batched, with your OK.

Dungeons without a bot strategy (most Classic dungeons, half of Burning Crusade, and Halls of Reflection) rely on generic bot combat. For low-level Classic bosses that is probably fine. If a boss's mechanic kills the party, writing that boss's bot strategy becomes part of the dungeon's work.

## Phases after Phase 0

| Phase | Content | Levels | Entries | Notes |
|---|---|---|---|---|
| 1 | Classic | 15–65 | 27 | A first: Ragefire Chasm, Stockade, Shadowfang Keep, Scarlet Halls, Scarlet Monastery, Razorfen Kraul. Then the B dungeons in level order. The shape C dungeons (Zul'Farrak, Blackrock Depths) come last. Classic has no Heroics. |
| 2 | Burning Crusade Normal | 58–75 | 16 | 12 A dungeons. Special mechanics: Blood Furnace, Arcatraz, Magisters' Terrace; then Durnholde and Dark Portal (shape C). |
| 3 | Burning Crusade Heroic | 70 | 16 | Same routes with Heroic unit lists and tank spots. Needs the level-70 Heroic gear factory first. |
| 4 | Wrath Normal | 68–80 | 15 + UK | Linear: Nexus, Old Kingdom, Drak'Tharon Keep, Halls of Lightning, Forge of Souls. Then Azjol-Nerub, Gundrak, Utgarde Pinnacle, Pit of Saron; then Violet Hold, Halls of Stone, Culling, Halls of Reflection (shape C); then Oculus and Trial of the Champion (shape D, `Vehicle` segment). |
| 5 | Wrath Heroic | 80 | 16 | Includes Utgarde Keep Heroic (the level 80 / item level 180 bar). Needs the level-80 gear factory. |
| 6 | Cataclysm Normal | 80–85 | 7 | Linear: Blackrock Caverns, Stonecore, Grim Batol, Lost City. Then Throne of the Tides, Vortex Pinnacle, Halls of Origination. |
| 7 | Cataclysm Heroic | 85 | 14 | The 7 above, plus Heroic Deadmines and Shadowfang Keep, and the Heroic-only Zul'Gurub, Zul'Aman, End Time, Well of Eternity and Hour of Twilight. Needs the level-85 gear factory. |
| 8 | Mists Normal | 85–90 | 6 | Linear: Jade Serpent, Shado-Pan, Niuzao. Then Stormstout, Mogu'shan Palace, Setting Sun. Every Mists dungeon already has a bot strategy. |
| 9 | Mists Heroic | 90 | 9 | The 6 above, plus Heroic Scholomance, Scarlet Halls and Scarlet Monastery. Needs the level-90 gear factory. |
| 10 | Bot-only runs | all | all | Parties of bots alone, with no real player. See the next section. Starts once Phase 1 has shipped a few routes, and then follows the same route list. |

### Effort (rough guess, not measured)

- **Phase 0:** about one to two weeks of sessions.
- **After Phase 0, per dungeon:**

| Shape | Time per dungeon |
|---|---|
| A, has a bot strategy | about one session |
| B | about two sessions |
| C | three to five sessions, after the escort and defend segments exist |
| No bot strategy | add time to write fight scripts for any boss that wipes the party |

- **Normal set:** about 30 A, 31 B and 9 C dungeons, very roughly 120–150 sessions in total.
- **Revisit:** once Phase 1 shows the real pace, update these numbers.

## Bot-only runs (no real player)

Bots should be able to run a dungeon entirely on their own. What exists today:

- Random bots already join the dungeon finder (`AiPlayerbot.RandomBotJoinLfg = 1` live). They only queue for dungeons real players are queued for, to fill those groups. They never form a group of bots alone.
- Once inside, nothing leads them. Dungeon Clear can lead, but only for a real leader.
- Playerbots logs every random bot out when no real player is online (`RandomPlayerbotMgr.cpp` ~line 240). So "bots on their own" means while someone is on the realm, unless we change that separately.

Steps:

1. **Leaderless sessions.** Phase 0 step 5 makes the session leader an abstraction. A bot-only session belongs to the server, not a player:
   - its status goes to the server log and to `.legends dungeon runs` for GMs;
   - every safety rule still applies (route, pull rules, pause on stuck or wipe).
2. **Operator command first:** `.legends dungeon bots <dungeon> [heroic]`, GM-only.
   - **Forming the party:** it uses the recruit policy to form a party from free random bots: one tank, one healer, three DPS, all at the dungeon's level. It may respec a capable bot to tank, as in Phase 0 step 6.
   - **Getting there:** the party teleports to the entrance (walking across the world comes later, if ever). The bot tank becomes leader, and Dungeon Clear runs.
   - **After the run:** the party returns, the group disbands, and the bots go back to normal life.
   - **A GM can watch:** with `.legends dungeon watch <run>`.
3. **Failure handling:**
   - **Wipes:** two wipes, or a stuck pause lasting more than 5 minutes, abandons the run. The bots leave the instance and the group disbands.
   - **Loot:** bots keep group loot under the normal rules.
   - **Heroic lockouts:** Heroic runs respect the daily lockout.
4. **Automatic runs, last:** a scheduler (`LegendsBots.DungeonClear.BotRuns`, default off) starts runs on its own.
   - **Limits:** a cap on concurrent instances (start at 1–2) and on map-update CPU, a cooldown per bot, and only routes that passed acceptance.
   - **Two-step start:** it runs on staging for a soak test before it goes live.
5. **Acceptance:** the same three clean runs per dungeon, plus five bot-only runs per dungeon with no human present. Then a soak test: hours of scheduled runs on staging with no stuck instances, no orphaned groups, and no leaked bots.

## Decisions (Dec 10)

1. **Heroic timing:** each expansion's Heroics right after its Normal set.
2. **Vehicle dungeons:** supported (Oculus, Trial of the Champion), via a `Vehicle` segment kind.
3. **Route format:** a database table for now. Compile into the server once everything is tested.
4. **Who plays:** your own character, a low-level character with bots from `.legends recruit`, or bots completely on their own (bot-only runs).

## Dungeon list (from the 5.4.8 client's `LfgDungeons.dbc` and `DungeonEncounter.dbc`)

- **Data sources:** levels are the dungeon-finder range. "Bosses" counts the bosses listed for the whole map, so wings on a shared map show the map total. "Bot strategy" is the playerbot instance strategy chosen in `PlayerbotAI.cpp` ("none" means generic combat only).
- **Instance scripts:** every map listed has one.
- **Uncounted maps:** Classic Heroic entries in the same files are holiday bosses and are excluded.

### Classic (Normal)

| # | Dungeon | Levels | Map | Bosses | Bot strategy | Shape | Notes |
|---|---|---|---|---|---|---|---|
| 1 | Wailing Caverns | 15–25 | 43 | 8 | none | B | Mutanus needs the Disciple of Naralex escort; route can end at Verdan |
| 2 | Ragefire Chasm | 15–21 | 389 | 4 | none | A | **Route on live since Dec 11 (no in-client run yet); three staging clears at level 16** |
| 3 | Deadmines | 15–21 | 36 | 6 | cata-dm | B | Cata revamp. **Route 5 on live since Dec 16, minimum level 18 (no in-client run yet); two sets of three staging clears in a row at level 18** |
| 4 | Shadowfang Keep | 16–26 | 33 | 5 | cata-sfk | A | Cata revamp. **Route 6 on live since Dec 17, minimum level 23 (no in-client run yet); three staging clears in a row at 23** |
| 5 | Blackfathom Deeps | 20–30 | 48 | 7 | none | B | Aku'mai gate opens after lighting the braziers; navmesh: Lady Sarevess and Old Serra'kis not connected, pool floors are islands. **Route on live since Dec 14 (no in-client run yet); three staging clears in a row at level 24**, with the instance script fix that unlocks the fires |
| 6 | Stormwind Stockade | 20–30 | 34 | 3 | none | A | **Route on live since Dec 14, minimum level 27 (no in-client run yet); three staging clears at 27**; the north-cell stall (Dec 15) is fixed on live since Dec 17 (three staging clears in a row at 27 again) |
| 7 | Gnomeregan | 24–34 | 90 | 5 | none | B | Grubbis escort is optional (not on the route); Thermaplugg buttons not needed. **Route 8 on live since Dec 17, minimum level 28 (no in-client run yet); three staging clears in a row at 28** |
| 8 | Scarlet Halls | 26–36 | 1001 | 3 | mop-sh | A | MoP revamp of Scarlet Monastery |
| 9 | Scarlet Monastery | 28–38 | 1004 | 3 | mop-sm | A | MoP revamp |
| 10 | Razorfen Kraul | 30–40 | 47 | 6 | none | A |  |
| 11 | Maraudon - The Wicked Grotto | 30–40 | 349 | 8 | none | B | Three wings on one map: pick the wing from the LFG entry |
| 12 | Maraudon - Foulspore Cavern | 32–42 | 349 | 8 | none | B | Three wings on one map: pick the wing from the LFG entry |
| 13 | Maraudon - Earth Song Falls | 34–44 | 349 | 8 | none | B | Three wings on one map: pick the wing from the LFG entry |
| 14 | Uldaman | 35–45 | 70 | 7 | none | B | Ironaya door and Archaedas need interactions |
| 15 | Dire Maul - Warpwood Quarter | 36–46 | 429 | 16 | none | B | Three wings; pylons (West), tribute run (North) |
| 16 | Scholomance | 38–48 | 1007 | 5 | mop-scholo | B | MoP revamp; Rattlegore bone piles |
| 17 | Dire Maul - Capital Gardens | 39–49 | 429 | 16 | none | B | Three wings; pylons (West), tribute run (North) |
| 18 | Razorfen Downs | 40–50 | 129 | 4 | none | B | Tuten'kash gong |
| 19 | Dire Maul - Gordok Commons | 42–52 | 429 | 16 | none | B | Three wings; pylons (West), tribute run (North) |
| 20 | Stratholme - Main Gate | 42–52 | 329 | 13 | none | B | Two wings; ziggurats before the Baron |
| 21 | Zul'Farrak | 44–54 | 209 | 8 | none | C | Sergeant Bly stairs event, Gahz'rilla gong |
| 22 | Stratholme - Service Entrance | 46–56 | 329 | 13 | none | B | Two wings; ziggurats before the Baron |
| 23 | Blackrock Depths - Detention Block | 47–57 | 230 | 19 | none | C | Two parts; Ring of Law, Lyceum braziers, bar event |
| 24 | Sunken Temple | 50–60 | 109 | 7 | none | B | Statue order to summon Avatar of Hakkar |
| 25 | Blackrock Depths - Upper City | 51–61 | 230 | 19 | none | C | Two parts; Ring of Law, Lyceum braziers, bar event |
| 26 | Lower Blackrock Spire | 55–65 | 229 | 14 | none | B | LBRS and UBRS on one map; Emberseer and Rend events |
| 27 | Upper Blackrock Spire | 55–65 | 229 | 14 | none | B | LBRS and UBRS on one map; Emberseer and Rend events |

### Burning Crusade (Normal)

| # | Dungeon | Levels | Map | Bosses | Bot strategy | Shape | Notes |
|---|---|---|---|---|---|---|---|
| 1 | Hellfire Ramparts | 58–67 | 543 | 3 | tbc-ramp | A |  |
| 2 | Blood Furnace | 59–68 | 542 | 3 | none | B | Broggok cell event |
| 3 | Slave Pens | 60–69 | 547 | 3 | none | A | Navmesh: Rokmar and Quagmirran not connected to the entrance |
| 4 | Underbog | 61–70 | 546 | 4 | tbc-ub | A | Navmesh: upper walkway (Musel'ek, Black Stalker) not connected; way up unknown |
| 5 | Mana-Tombs | 62–71 | 557 | 4 | none | A |  |
| 6 | Auchenai Crypts | 63–72 | 558 | 2 | tbc-ac | A |  |
| 7 | The Escape From Durnholde | 64–73 | 560 | 3 | none | C | Thrall escort, barrels |
| 8 | Sethekk Halls | 65–73 | 556 | 3 | tbc-seth | A |  |
| 9 | Shattered Halls | 67–75 | 540 | 4 | none | A |  |
| 10 | The Steamvault | 67–75 | 545 | 3 | none | A |  |
| 11 | Shadow Labyrinth | 67–75 | 555 | 4 | none | A |  |
| 12 | The Mechanar | 67–75 | 554 | 3 | tbc-mech | A | Navmesh: Sepethrea and Pathaleon not connected to the entrance |
| 13 | The Botanica | 67–75 | 553 | 5 | none | A |  |
| 14 | Opening of the Dark Portal | 68–75 | 269 | 3 | none | C | Defend Medivh against waves |
| 15 | The Arcatraz | 68–75 | 552 | 4 | none | B | Skyriss prison-cell event |
| 16 | Magisters' Terrace | 68–75 | 585 | 4 | tbc-mgt | B | Delrissa party fight; Kael'thas |

### Wrath of the Lich King (Normal)

| # | Dungeon | Levels | Map | Bosses | Bot strategy | Shape | Notes |
|---|---|---|---|---|---|---|---|
| 1 | Utgarde Keep | 68–78 | 574 | 3 | wotlk-uk | A | **Pilot: whole dungeon (Normal), at level 72 in quest gear and in Tier 6 gear (staging)** |
| 2 | The Nexus | 69–79 | 576 | 5 | wotlk-nex | A |  |
| 3 | Azjol-Nerub | 70–80 | 601 | 3 | wotlk-an | B | Krik'thir watchers; Hadronox gauntlet |
| 4 | Ahn'kahet: The Old Kingdom | 71–80 | 619 | 5 | wotlk-ok | A |  |
| 5 | Drak'Tharon Keep | 72–80 | 600 | 4 | wotlk-dtk | A |  |
| 6 | Violet Hold | 73–80 | 608 | 3 | wotlk-vh | C | Wave defense |
| 7 | Gundrak | 74–80 | 604 | 5 | wotlk-gd | B | Altar activations for the Colossus room |
| 8 | Halls of Stone | 75–80 | 599 | 4 | wotlk-hos | C | Tribunal: escort and defend Brann |
| 9 | Utgarde Pinnacle | 77–80 | 575 | 4 | wotlk-up | B | Gortok orb start; Skadi harpoon phase |
| 10 | The Oculus | 77–80 | 578 | 4 | wotlk-occ | D | Fought on drakes (vehicles) |
| 11 | Halls of Lightning | 77–80 | 602 | 4 | wotlk-hol | A |  |
| 12 | The Culling of Stratholme | 78–80 | 595 | 4 | wotlk-cos | C | Arthas escort; crates; timed |
| 13 | Trial of the Champion | 78–80 | 650 | 3 | wotlk-toc | D | Jousting on mounts (vehicles) |
| 14 | The Forge of Souls | 80–80 | 632 | 3 | wotlk-fos | A |  |
| 15 | Pit of Saron | 80–80 | 658 | 3 | wotlk-pos | B | Tyrannus gauntlet with icicles |
| 16 | Halls of Reflection | 80–80 | 668 | 3 | none | C | Waves, then the escape from the Lich King |

### Cataclysm (Normal)

| # | Dungeon | Levels | Map | Bosses | Bot strategy | Shape | Notes |
|---|---|---|---|---|---|---|---|
| 1 | Throne of the Tides | 80–85 | 643 | 4 | cata-tott | B | Ozumat event |
| 2 | Blackrock Caverns | 80–85 | 645 | 5 | cata-bc | A |  |
| 3 | The Stonecore | 81–85 | 725 | 4 | cata-sc | A |  |
| 4 | The Vortex Pinnacle | 81–85 | 657 | 3 | cata-vp | B | Wind-stream jumps between platforms |
| 5 | Grim Batol | 84–85 | 670 | 4 | cata-gb | A |  |
| 6 | Halls of Origination | 84–85 | 644 | 7 | cata-hoo | B | Lift and four-elemental wing order |
| 7 | Lost City of the Tol'vir | 84–85 | 755 | 4 | cata-lct | A |  |

### Mists of Pandaria (Normal)

| # | Dungeon | Levels | Map | Bosses | Bot strategy | Shape | Notes |
|---|---|---|---|---|---|---|---|
| 1 | Temple of the Jade Serpent | 85–90 | 960 | 4 | mop-tjs | A |  |
| 2 | Stormstout Brewery | 85–90 | 961 | 3 | mop-ssb | B | Ook-Ook needs barrel kills |
| 3 | Shado-Pan Monastery | 87–90 | 959 | 4 | mop-spm | A |  |
| 4 | Mogu'shan Palace | 87–90 | 994 | 3 | mop-msp | B | Trial of the King event |
| 5 | Siege of Niuzao Temple | 88–90 | 1011 | 4 | mop-snt | A |  |
| 6 | Gate of the Setting Sun | 88–90 | 962 | 4 | mop-gss | B | Kip'tilak bombs; Ga'dok strafing |

### Heroic

| Expansion | Dungeon | Level | Map | Notes |
|---|---|---|---|---|
| TBC | Auchenai Crypts | 70 | 558 |  |
| TBC | Mana-Tombs | 70 | 557 |  |
| TBC | Sethekk Halls | 70 | 556 |  |
| TBC | Shadow Labyrinth | 70 | 555 |  |
| TBC | Opening of the Dark Portal | 70 | 269 |  |
| TBC | The Escape From Durnholde | 70 | 560 |  |
| TBC | Slave Pens | 70 | 547 |  |
| TBC | The Steamvault | 70 | 545 |  |
| TBC | Underbog | 70 | 546 |  |
| TBC | Blood Furnace | 70 | 542 |  |
| TBC | Hellfire Ramparts | 70 | 543 |  |
| TBC | Shattered Halls | 70 | 540 |  |
| TBC | The Arcatraz | 70 | 552 |  |
| TBC | The Botanica | 70 | 553 |  |
| TBC | The Mechanar | 70 | 554 |  |
| TBC | Magisters' Terrace | 70 | 585 |  |
| Wrath | Utgarde Pinnacle | 80 | 575 |  |
| Wrath | The Culling of Stratholme | 80 | 595 |  |
| Wrath | The Oculus | 80 | 578 |  |
| Wrath | Halls of Lightning | 80 | 602 |  |
| Wrath | Halls of Stone | 80 | 599 |  |
| Wrath | Drak'Tharon Keep | 80 | 600 |  |
| Wrath | Gundrak | 80 | 604 |  |
| Wrath | Ahn'kahet: The Old Kingdom | 80 | 619 |  |
| Wrath | Violet Hold | 80 | 608 |  |
| Wrath | The Nexus | 80 | 576 |  |
| Wrath | Azjol-Nerub | 80 | 601 |  |
| Wrath | Utgarde Keep | 80 | 574 |  |
| Wrath | Trial of the Champion | 80 | 650 |  |
| Wrath | The Forge of Souls | 80 | 632 |  |
| Wrath | Pit of Saron | 80 | 658 |  |
| Wrath | Halls of Reflection | 80 | 668 |  |
| Cata | The Vortex Pinnacle | 85 | 657 |  |
| Cata | The Stonecore | 85 | 725 |  |
| Cata | Halls of Origination | 85 | 644 |  |
| Cata | Grim Batol | 85 | 670 |  |
| Cata | Blackrock Caverns | 85 | 645 |  |
| Cata | Throne of the Tides | 85 | 643 |  |
| Cata | Lost City of the Tol'vir | 85 | 755 |  |
| Cata | Deadmines | 85 | 36 | Heroic of a leveling dungeon |
| Cata | Shadowfang Keep | 85 | 33 | Heroic of a leveling dungeon |
| Cata | Zul'Gurub | 85 | 859 | Heroic only |
| Cata | Zul'Aman | 85 | 568 | Heroic only |
| Cata | End Time | 85 | 938 | Heroic only |
| Cata | Well of Eternity | 85 | 939 | Heroic only |
| Cata | Hour of Twilight | 85 | 940 | Heroic only |
| MoP | Temple of the Jade Serpent | 90 | 960 |  |
| MoP | Stormstout Brewery | 90 | 961 |  |
| MoP | Shado-Pan Monastery | 90 | 959 |  |
| MoP | Gate of the Setting Sun | 90 | 962 |  |
| MoP | Scholomance | 90 | 1007 | Heroic of a leveling dungeon |
| MoP | Scarlet Halls | 90 | 1001 | Heroic of a leveling dungeon |
| MoP | Scarlet Monastery | 90 | 1004 | Heroic of a leveling dungeon |
| MoP | Mogu'shan Palace | 90 | 994 |  |
| MoP | Siege of Niuzao Temple | 90 | 1011 |  |
