# Unobtainable item finder

| File | What it is |
|---|---|
| `UNOBTAINABLE_ITEMS.md` | Readable report: totals, every mount, pet, legendary, toy/fun item, tabard and shirt, removed epic gear by era, and server data gaps. |
| `unobtainable_items.csv` | Every unobtainable `item_template` row with category, slot, quality, item level, era, status, flags, why its known sources are dead on this server, Wowpedia match and battle-pet journal source text. |
| `scan_stats.txt` | Counts from the last scan. |
| `scan_unobtainable.py` | The scanner: reachability closure over the world DB + client DBC/DB2 files. |
| `make_summary.py` | Builds the Markdown report from the CSV. |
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
