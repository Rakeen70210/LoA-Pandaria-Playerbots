#!/usr/bin/env python3
"""Turn TauriShoot item sources (tauri_items.py output) into candidate loot / vendor rows for this server.

Usage: plan_tauri_sources.py TAURI.json OUT.json
Keeps only sources that are retail MoP IDs (TauriShoot has its own custom NPCs, quests and vendors), exist here and
are reachable (spawned creature / object, or a container item the scanner reaches), and that this server does not
already have. Prints a summary and writes {kind: [row, ...]} for gen_tauri_restore.py.
"""
import collections, csv, json, os, re, sys
import pymysql

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', '..', '..', 'src', 'server')
MAX_RETAIL_NPC = 80000          # MoP 5.4.8 creature entries end around 73-74k; Tauri custom NPCs are 300000+
MAX_RETAIL_GO = 230000
MAX_DROPPERS = 30               # more than that is a world / zone-wide drop, handled separately

db = pymysql.connect(unix_socket='/run/loa-mysql/mysql.sock', user='root', database='world')
cur = db.cursor()
def q(s):
    cur.execute(s); return cur.fetchall()

tauri = json.load(open(sys.argv[1]))
rows = {x['item_id']: x for x in csv.DictReader(open(os.path.join(HERE, '..', 'unobtainable_items.csv')))}
spawned_c = {r[0] for r in q('SELECT DISTINCT id FROM creature')}
spawned_g = {r[0] for r in q('SELECT DISTINCT id FROM gameobject')}
ctempl = {r[0]: r[1:] for r in q('SELECT entry, lootid, npcflag, name FROM creature_template')}
gtempl = {r[0]: r[1:] for r in q('SELECT entry, type, data1, name FROM gameobject_template')}
items = {r[0]: r[1:] for r in q('SELECT entry, name, BuyPrice, Flags FROM item_template')}
unob = {int(i) for i in rows}
refs = collections.defaultdict(list)
for e, i, r in q('SELECT entry, item, mincountOrRef FROM reference_loot_template'):
    refs[e].append((i, r))
def expand(lst, seen=()):
    out = set()
    for i, r in lst:
        if r < 0 and -r not in seen:
            out |= expand(refs.get(-r, []), seen + (-r,))
        elif r >= 0:
            out.add(i)
    return out
loot = collections.defaultdict(set)
for t in ('creature', 'gameobject', 'item'):
    raw = collections.defaultdict(list)
    for e, i, r in q(f'SELECT entry, item, mincountOrRef FROM {t}_loot_template'):
        raw[e].append((i, r))
    for e, lst in raw.items():
        loot[(t, e)] = expand(lst)          # contents including reference tables
vend = collections.defaultdict(set)
for e, i in q('SELECT entry, item FROM npc_vendor'):
    vend[e].add(i)
# items whose loot / effect is handled by C++ (any literal mention in scripts): review by hand, don't add rows
cpp = set()
for root, _, files in os.walk(SRC):
    for f in files:
        if f.endswith(('.cpp', '.h')):
            cpp |= {int(x) for x in re.findall(r'\b(\d{4,6})\b', open(os.path.join(root, f), errors='replace').read())}
# currency extended costs: (currency, count) -> ExtendedCost ID
xcost = {}
for r in q('SELECT ID, RequiredCurrency_1, RequiredCurrencyCount_1, RequiredItem_1, RequiredCurrency_2 FROM itemextendedcost_18414'):
    if r[1] and not r[3] and not r[4]:
        xcost.setdefault((r[1], r[2]), r[0])

out = collections.defaultdict(list)
skipped = collections.Counter()
for it, info in tauri.items():
    it = int(it)
    tabs = {k: v for k, v in info['tabs'].items() if k not in ('can-be-placed-in', 'petspecies')}
    for tab, srcs in tabs.items():
        if tab == 'dropped-by':
            ok = [s for s in srcs if s['id'] < MAX_RETAIL_NPC and s['id'] in spawned_c]
            if len(srcs) > MAX_DROPPERS:
                skipped['world drop (too many droppers)'] += 1; continue
            for s in ok:
                lid = ctempl[s['id']][0] or s['id']
                if it in loot[('creature', lid)]:
                    skipped['already in creature loot'] += 1; continue
                out['creature'].append({'item': it, 'npc': s['id'], 'lootid': lid, 'npc_name': s['name'],
                                        'pct': s.get('percent', 0), 'name': items[it][0]})
            skipped['dropper not spawned / custom'] += len(srcs) - len(ok)
        elif tab == 'contained-in-item':
            for s in srcs:
                c = s['id']
                if c not in items:
                    skipped['container missing'] += 1; continue
                if it in loot[('item', c)]:
                    skipped['already in container'] += 1; continue
                out['item'].append({'item': it, 'container': c, 'container_name': items[c][0], 'pct': s.get('percent', 0),
                                    'stack': s.get('stack'), 'name': items[it][0], 'container_unobtainable': c in unob,
                                    'container_in_cpp': c in cpp})
        elif tab == 'contained-in-object':
            for s in srcs:
                g = s['id']
                if g >= MAX_RETAIL_GO or g not in gtempl:
                    skipped['object missing / custom'] += 1; continue
                lid = gtempl[g][1] if gtempl[g][0] in (3, 25) else 0
                out['gameobject'].append({'item': it, 'go': g, 'lootid': lid, 'go_name': gtempl[g][2], 'spawned': g in spawned_g,
                                          'pct': s.get('percent', 0), 'name': items[it][0],
                                          'already': it in loot[('gameobject', lid)]})
        elif tab == 'sold-by':
            for s in srcs:
                n = s['id']
                if n >= MAX_RETAIL_NPC or n not in ctempl:
                    skipped['vendor missing / custom'] += 1; continue
                if it in vend[n]:
                    skipped['already sold'] += 1; continue
                cost = s.get('cost') or [0]
                xc = 0
                if len(cost) >= 3 and isinstance(cost[1], int):
                    xc = xcost.get((cost[1], cost[2])) or xcost.get((cost[1], cost[2] * 100)) or -1
                out['vendor'].append({'item': it, 'npc': n, 'npc_name': s['name'], 'spawned': n in spawned_c, 'cost': cost,
                                      'extendedcost': xc, 'name': items[it][0], 'stock': s.get('stock', -1)})
        else:
            out['other:' + tab].append({'item': it, 'name': items[it][0], 'src': [(s.get('id'), s.get('name')) for s in srcs[:4]]})

json.dump(out, open(sys.argv[2], 'w'), indent=1)
for k, v in out.items():
    print(f'{k:28} {len(v):4} rows, {len({r["item"] for r in v}):4} items')
for k, n in skipped.most_common():
    print(f'  skipped: {k} x{n}')
