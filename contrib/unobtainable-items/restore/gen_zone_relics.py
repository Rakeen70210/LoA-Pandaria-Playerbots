#!/usr/bin/env python3
"""Generate mod_lost_elites/ZoneRelics: removed weapons / armor (confirmed removed from WoW, or rewards of quests that
no longer exist) drop again from the rares of the zone they came from.

  item -> zone     the removed quest's QuestSortID (capital cities map to their home zone); items with no quest,
                   or whose zone has no usable rare, go to the rares closest to the item's level
  zone -> sources  open world: every spawned rare (rank 2 / 4) of the zone whose loot template only rares use
                   dungeons / raids: the instance's bosses (ScriptName boss_*), at a lower chance
  drop             one reference per zone pool (equal-chance group, one item per roll)

Excluded: PvP season gear (separate decision), the Darkspear Rebellion epics (sold by Ravika in 5.4.8, see
mod_restored_sources/DarkspearRebellion), items already obtainable (the scanner only lists unobtainable ones).

Usage: gen_zone_relics.py   (reads unobtainable_items.csv + live world DB + client DBC, writes the module SQL)
"""
import collections, csv, json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
OUT = os.path.join(ROOT, 'modules', 'mod_lost_elites', 'data', 'sql', 'world', 'ZoneRelics')
DBC = '/mnt/e/Games/MOP-5.4.8.18414-enUS-Repack/dbc'
REF_BASE = 640001            # reference_loot_template entries (free range)
RARE_CHANCE = 100            # rares respawn slowly: always one relic
RARE_ROLLS = 2               # ... two when the zone pool is large
BIG_POOL = 12
BOSS_CHANCE = 35             # dungeon / raid bosses: per boss kill
PVP = re.compile(r"Gladiator's|High Warlord|Grand Marshal|Vindicator's Pendant")
CITY = {1519: 12, 1537: 1, 1657: 141, 1637: 14, 1638: 215, 1497: 85, 3487: 3430, 3557: 3524, 3703: 3519, 4395: 2817}


def q(sql):
    out = subprocess.run(['mariadb', '--socket=/run/loa-mysql/mysql.sock', '-uroot', '-BN', 'world', '-e', sql],
                         capture_output=True, text=True, check=True).stdout
    return [l.split('\t') for l in out.splitlines()]


def dbc_reader():
    src = open(os.path.join(HERE, '..', 'scan_unobtainable.py')).read()
    i, j = src.index('def read_dbc'), src.index('spell_rows, spell_str')
    ns = {}
    exec('import struct,os\nDATA=%r\n' % DBC + src[i:j], ns)
    return ns['dbc']


def main():
    dbc = dbc_reader()
    areas, astr = dbc('AreaTable.dbc')
    maps, _ = dbc('Map.dbc')
    area_map = {r[0]: r[1] for r in areas}
    area_name = {r[0]: astr(r[13]) for r in areas}
    instance_map = {r[0] for r in maps if r[2] in (1, 2)}          # party / raid

    rows = {int(r['item_id']): r for r in csv.DictReader(open(os.path.join(HERE, '..', 'unobtainable_items.csv')))}
    items = {}
    for i, r in rows.items():
        if r['category'] not in ('Armor', 'Weapon') or r['quality'] not in ('Uncommon', 'Rare', 'Epic', 'Legendary'):
            continue
        if not (r['status'].startswith('Removed from WoW') or r['status'] == 'Removed quest reward (likely)'):
            continue
        if PVP.search(r['name']) or 97600 <= i <= 97800 and r['item_level'] == '489':
            continue
        items[i] = r
    meta = {int(a[0]): (int(a[1]), int(a[2]), int(a[3])) for a in
            q('SELECT entry,RequiredLevel,ItemLevel,displayid FROM item_template WHERE entry IN (%s)' % ','.join(map(str, items)))}
    items = {i: r for i, r in items.items() if i in meta and meta[i][2] > 0}

    def level(i):
        req, ilvl, _ = meta[i]
        return req if req > 0 else max(1, min(90, ilvl - 5 if ilvl < 65 else ilvl // 2))

    # item -> zone via removed quests
    cols = ['RewardItem%d' % k for k in range(1, 5)] + ['RewardChoiceItemID%d' % k for k in range(1, 7)]
    zone_votes = collections.defaultdict(collections.Counter)
    for r in q('SELECT QuestSortID,' + ','.join(cols) + ' FROM quest_template WHERE QuestSortID > 0'):
        z = CITY.get(int(r[0]), int(r[0]))
        for it in r[1:]:
            if int(it) in items:
                zone_votes[int(it)][z] += 1

    # sources: rares per open-world zone (loot template used only by rares), bosses per instance map
    lootusers = collections.defaultdict(set)
    for lootid, rank in q('SELECT lootid, `rank` FROM creature_template WHERE lootid > 0'):
        lootusers[int(lootid)].add(int(rank))
    rares = collections.defaultdict(dict)
    for m, z, entry, name, lmin, lmax, lootid, resp in q(
            "SELECT c.map, c.zoneId, t.entry, t.name, t.minlevel, t.maxlevel, t.lootid, MIN(c.spawntimesecs) FROM creature c "
            "JOIN creature_template t ON t.entry = c.id WHERE t.`rank` IN (2, 4) AND t.type <> 8 AND t.lootid > 0 "
            "AND c.spawnMask > 0 AND c.zoneId > 0 AND t.npcflag = 0 AND t.entry < 600000 GROUP BY c.map, c.zoneId, t.entry"):
        if lootusers[int(lootid)] <= {2, 4} and int(m) not in instance_map and area_map.get(int(z)) not in instance_map:
            rares[int(z)][int(lootid)] = (int(entry), name, int(lmin), int(lmax), int(resp))
    bosses = collections.defaultdict(dict)
    for m, entry, name, lmin, lootid in q(
            "SELECT c.map, t.entry, t.name, t.minlevel, t.lootid FROM creature c JOIN creature_template t ON t.entry = c.id "
            "WHERE t.ScriptName LIKE 'boss\\_%' AND t.lootid > 0 AND c.spawnMask > 0 GROUP BY c.map, t.entry"):
        if int(m) in instance_map:
            bosses[int(m)][int(lootid)] = (int(entry), name, int(lmin), 0, 0)

    def sources(zone):
        m = area_map.get(zone)
        if m in instance_map:
            return 'boss', bosses.get(m, {})
        return 'rare', rares.get(zone, {})

    pools = collections.defaultdict(list)          # (kind, key) -> items
    fallback = []
    for i in sorted(items):
        placed = False
        for z, _ in zone_votes[i].most_common():
            kind, src = sources(z)
            if src:
                pools[(kind, z)].append(i)
                placed = True
                break
        if not placed:
            fallback.append(i)

    # level fallback: open-world rare zones by average rare level, least loaded first
    zone_level = {z: sum((v[2] + v[3]) / 2 for v in src.values()) / len(src) for z, src in rares.items() if src}
    extra = collections.Counter()
    for i in sorted(fallback, key=level):
        lv = level(i)
        near = sorted(zone_level, key=lambda z: abs(zone_level[z] - lv))[:6]
        near = [z for z in near if abs(zone_level[z] - lv) <= 6] or near[:1]
        z = min(near, key=lambda z: (len(pools[('rare', z)]) + extra[z], abs(zone_level[z] - lv)))
        pools[('rare', z)].append(i)
        extra[z] += 1

    # SQL
    ins, unins, report = [], [], []
    ref = REF_BASE
    loot_rows, ref_rows, lootids = [], [], set()
    for (kind, z), its in sorted(pools.items(), key=lambda kv: (kv[0][0], area_name.get(kv[0][1], ''))):
        src = sources(z)[1]
        rolls = RARE_ROLLS if kind == 'rare' and len(its) >= BIG_POOL else 1
        chance = RARE_CHANCE if kind == 'rare' else BOSS_CHANCE
        for i in its:
            ref_rows.append(f"({ref}, {i}, 0, '', 1, 1, 1)")
        for lootid in sorted(src):
            loot_rows.append(f"({lootid}, {ref}, {chance}, '', 0, -{ref}, {rolls})")
            lootids.add(lootid)
        report.append(f"{ref}  {kind:4}  {area_name.get(z, z)[:28]:28}  {len(its):3} items  x{rolls} @{chance}%  "
                      + ', '.join(f"{v[1]} ({v[2]})" for v in list(src.values())[:4]) + (' ...' if len(src) > 4 else ''))
        ref += 1
    last = ref - 1

    def chunks(rows, n=400):
        for k in range(0, len(rows), n):
            yield rows[k:k + n]

    ins.append('-- Generated by contrib/unobtainable-items/restore/gen_zone_relics.py - do not edit by hand.')
    ins.append(f'-- {len(items)} removed weapons / armor in {len(pools)} pools (reference_loot_template {REF_BASE}-{last}).')
    ins.append('-- Rares of the zone the item came from drop one (two for big pools) per kill; dungeon bosses at '
               f'{BOSS_CHANCE}%.')
    ins.append(f'DELETE FROM reference_loot_template WHERE entry BETWEEN {REF_BASE} AND {REF_BASE + 999};')
    ins.append(f'DELETE FROM creature_loot_template WHERE item BETWEEN {REF_BASE} AND {REF_BASE + 999} AND mincountOrRef < 0;')
    for c in chunks(ref_rows):
        ins.append('INSERT INTO reference_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES\n'
                   + ',\n'.join(c) + ';')
    for c in chunks(loot_rows):
        ins.append('INSERT INTO creature_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES\n'
                   + ',\n'.join(c) + ';')
    unins.append(f'DELETE FROM reference_loot_template WHERE entry BETWEEN {REF_BASE} AND {REF_BASE + 999};')
    unins.append(f'DELETE FROM creature_loot_template WHERE item BETWEEN {REF_BASE} AND {REF_BASE + 999} AND mincountOrRef < 0;')

    os.makedirs(OUT, exist_ok=True)
    open(os.path.join(OUT, 'install.sql'), 'w').write('\n'.join(ins) + '\n')
    open(os.path.join(OUT, 'uninstall.sql'), 'w').write('\n'.join(unins) + '\n')
    open(os.path.join(HERE, 'zone_relics_report.txt'), 'w').write('\n'.join(report) + '\n')
    by = collections.Counter(k for k, _ in pools)
    print(f'{len(items)} items, {len(pools)} pools ({dict(by)}), {len(lootids)} loot templates, '
          f'{len(fallback)} placed by level')


if __name__ == '__main__':
    main()
