#!/usr/bin/env python3
"""Generate the uninstall.sql (and, for dumped features, install.sql) files of the toggleable module content.

uninstall.sql puts back what the content replaced: for every table scope the feature's install.sql touches it deletes
the scope and re-inserts the rows a reference world database (stock LoA, default `world_vanilla`: the v1.1.1 release
world dump + every core sql/updates/world file, without the modules) has there. Column scopes only restore the listed
columns with UPDATEs, so later core updates to the other columns of those rows are kept.

install.sql of a DUMP feature is dumped the same way from the current world database (default `world`).

    python3 contrib/module-content/gen_module_sql.py [--ref world_vanilla] [--live world] [feature ...]

The scopes below must cover every row the feature's install.sql writes; check with test_module_sql.sh.
"""
import argparse, os, re, subprocess

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
CLIENT = ['--socket=/run/loa-mysql/mysql.sock', '-uroot']

S13_VENDORS = '69965,69966,69967,69968,69981,69982,70101,70108'
PVP_TEMPLATES = ('65164,65165,65166,65167,65514,65515,69965,69966,69967,69968,69981,69982,70101,70108,'
                 '71617,71618,71619,71620,71621,71622,71623,71624,73142,73148')
CACHE_GO = 'BETWEEN 600001 AND 600003 OR {0} BETWEEN 610001 AND 610575'
CACHE_QUEST = 'BETWEEN 50001 AND 50003 OR {0} BETWEEN 51001 AND 51575'


def quest_pairs(feature_dir):
    """(table, id, quest) of every quest relation INSERT in the feature's install.sql."""
    text = open(os.path.join(feature_dir, 'install.sql')).read()
    out = []
    for table, values in re.findall(r'INSERT IGNORE INTO (\w+) \(id, ?quest\) VALUES ([^;]+);', text):
        out += [(table, int(a), int(b)) for a, b in re.findall(r'\((\d+),\s*(\d+)\)', values)]
    return out


# feature -> dict(dump=bool, rows=[(table, where)], cols=[(table, key columns, columns, where)])
FEATURES = {
    'mod_discovery_caches/Caches': dict(dump=True, rows=[
        ('gameobject_template', 'entry ' + CACHE_GO.format('entry')),
        ('gameobject', 'id ' + CACHE_GO.format('id')),
        ('gameobject_loot_template', 'entry ' + CACHE_GO.format('entry')),
        ('gameobject_queststarter', 'quest ' + CACHE_QUEST.format('quest')),
        ('gameobject_questender', 'quest ' + CACHE_QUEST.format('quest')),
        ('quest_template', 'ID ' + CACHE_QUEST.format('ID')),
    ]),
    'mod_restored_sources/PvPVendors': dict(rows=[
        ('creature', 'guid BETWEEN 5330100 AND 5330199'),
        ('npc_vendor', f'entry IN ({S13_VENDORS})'),
    ], cols=[
        ('creature_template', ['entry'], ['subname', 'npcflag', 'faction'], f'entry IN ({PVP_TEMPLATES})'),
    ]),
    'mod_restored_sources/ScenarioCaches': dict(rows=[
        ('reference_loot_template', 'entry IN (93048, 93131)'),
        ('item_loot_template', 'entry = 98133 AND item IN (93048, 93131, 13335)'),
        ('item_template_addon', 'Id IN (98133, 89613, 92813)'),
    ]),
    'mod_restored_sources/BurdenOfEternity': dict(rows=[
        ('spell_script_names', 'spell_id = 147343'),
    ]),
    'mod_restored_sources/MountsAndPets': dict(rows=[
        ('achievement_reward', 'entry IN (6927, 6932, 6582, 8300, 6402, 7521)'),
        ('creature_loot_template', '(entry = 60491 AND item = 87771) OR (entry = 62346 AND item = 89783) OR '
                                   '(entry = 69132 AND item = 94125) OR (entry = 69017 AND item = 97960) OR '
                                   '(entry = 55294 AND item = 78919)'),
        ('personal_loot_item', 'entry = 69135 AND item = 94125'),
        ('item_loot_template', 'entry = 91086 AND item = 91040'),
        ('npc_vendor', '(entry IN (63596, 63626) AND item = 88148) OR (entry = 31910 AND item = 39883)'),
        ('conditions', 'SourceTypeOrReferenceId = 23 AND ((SourceGroup IN (63596, 63626) AND SourceEntry = 88148) OR '
                       '(SourceGroup = 31910 AND SourceEntry = 39883))'),
        ('gameobject_loot_template', 'entry IN (210219, 210220) AND item = 77069'),
    ]),
    'mod_restored_sources/GarroshWeapons': dict(rows=[
        ('reference_loot_template', 'entry IN (103901, 104651)'),
    ]),
    'mod_restored_sources/QuestGivers': dict(quest_relations=True),
    'mod_creature_damage/Damage': dict(cols=[
        ('creature_classlevelstats', ['level', 'class'], ['damage_base', 'damage_exp1', 'damage_exp2', 'damage_exp3'],
         'class IN (1, 2, 4, 8)'),
    ]),
}


def feature_dir(name):
    module, feature = name.split('/')
    return os.path.join(ROOT, 'modules', module, 'data', 'sql', 'world', feature)


def dump_rows(db, table, where):
    out = subprocess.run(['mysqldump'] + CLIENT + ['--no-create-info', '--skip-triggers', '--compact', '--complete-insert',
                         '--skip-tz-utc', '--net-buffer-length=16384', f'--where={where}', db, table],
                         capture_output=True, text=True, check=True).stdout
    # keep the INSERTs only: mysqldump's own COMMIT / autocommit lines would end the transaction the server wraps the
    # file in (and the sandbox marker confuses older mysql clients)
    skip = re.compile(r'^(/\*M!999999|SET @OLD_AUTOCOMMIT|SET AUTOCOMMIT|COMMIT;)')
    return [l for l in out.split('\n') if l.strip() and not skip.match(l)]


def sql_value(v):
    if v == 'NULL':
        return 'NULL'
    if re.fullmatch(r'-?\d+(\.\d+)?(e[-+]?\d+)?', v):
        return v
    return "'" + v.replace('\\', '\\\\').replace("'", "''") + "'"


def column_updates(db, table, keys, cols, where):
    q = f"SELECT {', '.join(keys + cols)} FROM `{table}` WHERE {where} ORDER BY {', '.join(keys)}"
    out = subprocess.run(['mariadb'] + CLIENT + ['-BN', db, '-e', q], capture_output=True, text=True, check=True).stdout
    lines = []
    for row in out.split('\n'):
        if not row:
            continue
        v = [x if x != 'NULL' else 'NULL' for x in row.split('\t')]
        k, c = v[:len(keys)], v[len(keys):]
        lines.append(f"UPDATE `{table}` SET " + ', '.join(f'`{n}` = {sql_value(x)}' for n, x in zip(cols, c))
                     + ' WHERE ' + ' AND '.join(f'`{n}` = {sql_value(x)}' for n, x in zip(keys, k)) + ';')
    return lines


def build(spec, db, d):
    rows = list(spec.get('rows', []))
    if spec.get('quest_relations'):
        pairs = {}
        for table, i, q in quest_pairs(d):
            pairs.setdefault(table, []).append(f'(id = {i} AND quest = {q})')
        rows += [(t, ' OR '.join(p)) for t, p in sorted(pairs.items())]
    lines = []
    for table, where in rows:
        lines.append(f'DELETE FROM `{table}` WHERE {where};')
        lines += dump_rows(db, table, where)
    for table, keys, cols, where in spec.get('cols', []):
        lines += column_updates(db, table, keys, cols, where)
    return lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--ref', default='world_vanilla')
    ap.add_argument('--live', default='world')
    ap.add_argument('features', nargs='*')
    a = ap.parse_args()
    for name in a.features or FEATURES:
        spec, d = FEATURES[name], feature_dir(name)
        os.makedirs(d, exist_ok=True)
        head = f'-- Generated by contrib/module-content/gen_module_sql.py from `{{}}`; regenerate instead of editing.'
        if spec.get('dump'):
            open(os.path.join(d, 'install.sql'), 'w').write('\n'.join([head.format(a.live)] + build(spec, a.live, d)) + '\n')
        un = [head.format(a.ref) + ' Puts back the stock rows.'] + build(spec, a.ref, d)
        open(os.path.join(d, 'uninstall.sql'), 'w').write('\n'.join(un) + '\n')
        print(f'{name}: uninstall {len(un)} lines' + (' + install dumped' if spec.get('dump') else ''))


if __name__ == '__main__':
    main()
