# Unobtainable item finder

| File | What it is |
|---|---|
| `UNOBTAINABLE_ITEMS.md` | Readable report: totals, every mount, pet, legendary, toy/fun item, tabard and shirt, removed epic gear by era, and server data gaps. |
| `unobtainable_items.csv` | Every unobtainable `item_template` row with category, slot, quality, item level, era, status, flags, why its known sources are dead on this server, Wowpedia match and battle-pet journal source text. |
| `scan_stats.txt` | Counts from the last scan. |
| `scan_unobtainable.py` | The scanner: reachability closure over the world DB + client DBC/DB2 files. |
| `make_summary.py` | Builds the Markdown report from the CSV. |
| `wowhead_sources.json` | Wowhead MoP Classic source summary (type, NPC/object/quest, zone) for the same items, from `restore/wowhead_lists.py`. Items with a source here but not on TauriShoot are "Server data gap (Wowhead MoP Classic only, unconfirmed)". |
| `tauri_sources.json` | Sources TauriShoot (mop-shoot.tauri.hu, a MoP 5.4.8 database) lists for every earlier "server data gap" item. Gap items with none there get status "No 5.4.8 source". |
| `wowpedia_fetch_categories.py`, `wowpedia_fetch_pages.py`, `wp_pages.json`, `wp_info.json` | Wowpedia cross-check (category membership, item IDs, removal patch, "never released" flag). Wowpedia content is CC BY-SA. |

Re-run after changing loot, vendor, quest or spawn data (worldserver can stay up; it only reads):

```
python3 scan_unobtainable.py > scan_stats.txt && python3 make_summary.py
```

Refresh the Wowpedia data only occasionally (≈70 API requests):
`python3 wowpedia_fetch_categories.py && python3 wowpedia_fetch_pages.py`.

Debug helpers: `WHY=itemId,... python3 scan_unobtainable.py` prints how an item was reached;
`QDEBUG=1` / `QDEBUG2=1` break down unreachable quests.

Limits: items handed out only by C++ scripts are invisible to the scan (IDs found in the C++ source are flagged
`referenced-in-C++`); quests are assumed completable when their giver, prerequisite quest and required items
are reachable; era is estimated from item ID / item level.

## Restored sources (`restore/`, SQL in `sql/custom/world/`)

Group 1 - original MoP 5.4.8 sources that were missing here:

- `restore_pvp_vendors.sql` (`restore/gen_pvp_vendors.py`): season 12-15 PvP quartermasters next to the existing ones
  on the Serpent's Spine; season 13 prices filled in from equivalent gear. Spots checked in game with `.gps`.
- `restore_scenario_caches.sql`: scenario cache armor, spec-filtered. Burden of Eternity (Timeless Isle) is C++.
- `restore_mop_mounts_pets_loot.sql`: achievement mount / pet rewards, Sha of Anger and Galleon mounts, Throne of
  Thunder pets, Darkmoon Eye, Jade Crane Chick, Garrosh's 22 weapons, Dragon Soul mounts, Mysterious Egg (Geen).
- `restore_quest_givers.sql`: givers / turn-ins for quests that were live in 5.4.8 (TauriShoot start/end NPCs,
  filtered by Wowpedia's removed-quest templates; `restore/tauri_quests.py`).

Group 2 - new sources for removed items, `lost_mount_elites.sql` (`restore/gen_lost_mount_elites.py`): nine
easy-to-farm rare elites (10-15 min respawn) with themed mount / pet drops (5-15 % each) and, for removed raids,
one guaranteed piece of that raid's removed gear per kill. Sir Aldric (`lost_gear_elites.sql`) is the original pilot.

Group 1b - `mod_restored_sources` features MissingLoot / MissingVendors (generated): sources TauriShoot has that this
server lacked, limited to retail NPCs / objects / containers that exist here.

```
python3 restore/tauri_items.py GAP_IDS.txt tauri.json        # fetch (cached in restore/cache/item/)
python3 restore/plan_tauri_sources.py tauri.json plan.json    # match against this DB
python3 restore/gen_tauri_restore.py plan.json                # write the module SQL (skip lists inside)
```

Wowhead blocks scripts (403), so it is read through a real browser: start Edge with
`--remote-debugging-port=9222 --user-data-dir=C:\\Temp\\edge-wowhead` (from WSL: `cmd.exe /c start "" "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe" ...`,
WSL needs mirrored networking) and open any www.wowhead.com page in it. Then

```
python3 restore/wowhead_lists.py GAP_IDS.txt wowhead_sources.json   # ~30 list pages, source summary for all items
node restore/wowhead_fetch.mjs IDS.txt item mop-classic 7000 nav     # full item pages (drop %, costs), slow
python3 restore/wowhead_items.py IDS.txt wowhead_items.json          # parse full pages (same shape as tauri_items.py)
```

Wowhead's firewall shows "confirm you are human" after ~30 pages in a few minutes; the scripts wait 5 minutes and
retry (solving it in the browser ends the wait). Keep to ~1 page per 12 s. MoP Classic is not 5.4.8: it added
vendors (NPC IDs >= 200000) and lists every item as "Added in patch 5.5.0".

Scan a scratch copy with the module SQL applied: `WORLD_DB=world_new python3 scan_unobtainable.py`.
Quest-giver / turn-in / scenario-reward fixes are hand-written in the QuestFixes feature.

Not restored on purpose: arena season reward mounts, TCG / promotion / Blizzard Store items, unused (never released)
items. The Primal Egg raptors come from a C++ item-expiry script, so the scan still lists them.
