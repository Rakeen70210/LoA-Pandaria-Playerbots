#!/usr/bin/env python3
"""Generate sql/custom/world/lost_mount_elites.sql: easy-to-farm themed elites (like Sir Aldric) that drop removed
mounts / battle pets and, where a matching removed raid exists, one piece of that raid's removed gear per kill.

Items are existing stock items only. Gear pools come from unobtainable_items.csv (Wowpedia "Removed <raid> items" /
"Removed Honor rewards" categories). Re-running regenerates the file; it deletes and recreates its own rows only
(creature entries 620002-620099, spawn guids 5330002-5330099)."""
import csv, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
CSV = os.path.join(HERE, '..', 'unobtainable_items.csv')
OUT = os.path.join(REPO, 'sql', 'custom', 'world', 'lost_mount_elites.sql')

rows = list(csv.DictReader(open(CSV, encoding='utf-8')))
def removed_gear(cat, name_re=None):
    out = []
    for r in rows:
        if not r['status'].startswith('Removed from WoW') or r['category'] not in ('Armor', 'Weapon'):
            continue
        if cat not in r['wowpedia'] or 'dev/test' in r['flags']:
            continue
        if name_re and not re.match(name_re, r['name']):
            continue
        out.append(int(r['item_id']))
    return sorted(set(out))

# Each elite: entry, name, subname, display, scale, type (1 beast 6 undead 7 humanoid), unit_class, level,
# map/zone/area/x/y/z/o, spells [(spell, min, max repeat ms, target 2=victim 1=self)], equip, mount display,
# drops [(item, chance%)], gear pools [[items], ...] (one guaranteed piece from each pool), aggro / death lines.
ELITES = [
 dict(entry=620002, name="Shan'zul", sub="the Zulian Stalker", display=11031, scale=1.4, type=1, cls=1, level=32,
      pos=(0, 33, 19, -11777.0, -1308.0, 65.0, 2.0), spells=[(24331, 6000, 9000, 2), (3242, 12000, 16000, 2)],
      drops=[(19902, 10)], gear=[removed_gear("Removed Zul'Gurub items")],
      say=None),
 dict(entry=620003, name="Gor'nal", sub="Pride of Nalorakk", display=22464, scale=1.3, type=1, cls=1, level=20,
      pos=(530, 3433, 3517, 6950.0, -7442.0, 0.0, 3.1), spells=[(15793, 5000, 8000, 2), (15971, 15000, 20000, 1)],
      drops=[(33809, 10), (38576, 5), (33993, 15)], gear=[removed_gear("Removed Zul'Aman items")],
      say=None),
 dict(entry=620004, name="Thane Mor'goth", sub="Deathcharger Captain", display=26546, scale=1.0, type=6, cls=1,
      level=45, pos=(0, 139, 2277, 3176.0, -3559.0, 0.0, 4.0), mount=10718, equip=(41261, 0, 0),
      spells=[(52373, 5000, 8000, 2), (52372, 9000, 12000, 2), (60949, 15000, 20000, 2)],
      drops=[(46101, 10)], gear=[removed_gear("Removed Naxxramas items")],
      say=("The necropolis may be gone, but its riders still answer the call!", "Kel'Thuzad... the frozen throne... awaits...")),
 dict(entry=620005, name="Korrak the Everliving", sub="Champion of the Old War", display=7873, scale=1.0, type=7,
      cls=1, level=28, pos=(0, 267, 281, 519.0, -321.0, 0.0, 3.5), equip=(1910, 0, 0),
      spells=[(15496, 5000, 8000, 2), (16727, 12000, 16000, 1)],
      drops=[(18241, 5), (18242, 5), (18243, 5), (18244, 5), (49044, 5),
             (18245, 5), (18246, 5), (18247, 5), (18248, 5), (49046, 5)],
      gear=[removed_gear('Removed Honor rewards', r"Grand Marshal's"), removed_gear('Removed Honor rewards', r"High Warlord's")],
      say=("The valley is quiet, but Korrak never stops fighting!", "Korrak... will... return...")),
 dict(entry=620006, name="Phantom of Frostsaber Rock", sub=None, display=21973, scale=1.2, type=1, cls=1, level=52,
      pos=(1, 618, 2253, 7480.0, -3945.0, 0.0, 1.0), spells=[(24332, 6000, 9000, 2), (3149, 15000, 20000, 1)],
      drops=[(33224, 10), (33225, 5), (72068, 15)], gear=[], say=None),
 dict(entry=620007, name="Ghostwing", sub="Spectral Matriarch", display=20070, scale=1.3, type=1, cls=1, level=35,
      pos=(0, 47, 47, 165.0, -4078.0, 0.0, 2.5), spells=[(32914, 10000, 14000, 2), (31279, 6000, 9000, 2)],
      drops=[(76889, 10), (76902, 10), (49662, 15)], gear=[], say=None),
 dict(entry=620008, name="Elder Moonfeather", sub=None, display=12236, scale=1.4, type=1, cls=8, level=18,
      pos=(1, 148, 452, 6934.0, 200.0, 0.0, 0.0), spells=[(15798, 6000, 9000, 2), (21668, 4000, 7000, 2)],
      drops=[(68618, 15), (68619, 15)], gear=[], say=None),
 dict(entry=620009, name="Cinderpaw", sub="the Smoldering Matriarch", display=46720, scale=3.0, type=1, cls=1, level=50,
      pos=(0, 46, 5653, -7878.0, -1443.0, 0.0, 1.5), spells=[(24331, 6000, 9000, 2), (11970, 12000, 16000, 1)],
      drops=[(92707, 15)], gear=[], say=None),
 dict(entry=620010, name="Overseer Drak'gor", sub="Kor'kron Taskmaster", display=48636, scale=1.0, type=7, cls=1,
      level=20, pos=(1, 17, 17, 506.0, -2857.0, 0.0, 0.5), equip=(104139, 104147, 0),
      spells=[(15496, 5000, 8000, 2), (8078, 12000, 16000, 1)],
      drops=[(97821, 15)], gear=[],
      say=("Back to work, or join the dead in the dirt!", "Garrosh... will... avenge...")),
]

# measured floor heights (.gps FloorZ at the spawn point); filled in after the in-game check
FLOOR_Z = {620002: 62.55, 620003: 47.99, 620004: 154.60, 620005: 153.67, 620006: 709.87, 620007: 121.99,
           620008: 9.99, 620009: 144.52, 620010: 91.84}

def esc(s):
    return s.replace("'", "''")

L = ['-- Lost mount / pet elites (generated by contrib/unobtainable-items/restore/gen_lost_mount_elites.py).',
     '-- Easy-to-farm themed rare elites: 10-15 min respawn, modest health / damage. Mounts and pets drop independently',
     '-- (5-15 %); elites tied to a removed raid also drop one removed piece of that raid\'s gear on every kill.',
     '-- Faction-restricted items are only shown to the matching faction. Shared creature loot (bots may take kills).',
     'START TRANSACTION;', '',
     'DELETE FROM creature WHERE guid BETWEEN 5330002 AND 5330099;',
     'DELETE FROM creature_template_addon WHERE entry BETWEEN 620002 AND 620099;',
     'DELETE FROM smart_scripts WHERE source_type = 0 AND entryorguid BETWEEN 620002 AND 620099;',
     'DELETE FROM creature_text WHERE CreatureID BETWEEN 620002 AND 620099;',
     'DELETE FROM creature_loot_template WHERE entry BETWEEN 620002 AND 620099;',
     'DELETE FROM creature_equip_template WHERE CreatureID BETWEEN 620002 AND 620099;',
     'DELETE FROM creature_template_model WHERE CreatureID BETWEEN 620002 AND 620099;',
     'DELETE FROM creature_template WHERE entry BETWEEN 620002 AND 620099;', '']
for i, e in enumerate(ELITES):
    en, lvl = e['entry'], e['level']
    gold = lvl * 40
    L.append(f"-- {en} {e['name']}: " + ', '.join(str(d[0]) for d in e['drops'])
             + (f" + 1 of {'/'.join(str(len(g)) for g in e['gear'])} removed gear" if e['gear'] else ''))
    L += ['CREATE TEMPORARY TABLE lme_ct SELECT * FROM creature_template WHERE entry = 10938;',
          f"UPDATE lme_ct SET entry={en}, name='{esc(e['name'])}', femaleName='', subname={repr(esc(e['sub'])) if e['sub'] else 'NULL'}, "
          f"IconName='', gossip_menu_id=0, KillCredit1=0, KillCredit2=0, minlevel={lvl}, maxlevel={lvl}, exp=0, faction=14, "
          f"npcflag=0, npcflag2=0, `rank`=2, unit_class={e['cls']}, unit_flags=0, unit_flags2=2048, type={e['type']}, type_flags=0, "
          f"lootid={en}, pickpocketloot=0, skinloot=0, mingold={gold}, maxgold={gold * 2}, AIName='SmartAI', ScriptName='', "
          f"MovementType=0, BaseAttackTime=2000, Health_mod=4, Mana_mod=4, DamageModifier=1.5, Armor_mod=1, mechanic_immune_mask=0, "
          f"flags_extra=0, VignetteID=0, TrackingQuestID=0, VerifiedBuild=0;",
          'INSERT INTO creature_template SELECT * FROM lme_ct;', 'DROP TEMPORARY TABLE lme_ct;',
          f"INSERT INTO creature_template_model (CreatureID,Idx,CreatureDisplayID,DisplayScale,Probability,VerifiedBuild) "
          f"VALUES ({en},0,{e['display']},{e['scale']},1,0);"]
    if e.get('mount'):
        L.append(f"INSERT INTO creature_template_addon (entry,mount) VALUES ({en},{e['mount']});")
    equip = e.get('equip')
    if equip:
        L.append(f"INSERT INTO creature_equip_template (CreatureID,ID,ItemID1,ItemID2,ItemID3,VerifiedBuild) VALUES ({en},1,{equip[0]},{equip[1]},{equip[2]},0);")
    loot = [f"({en},{it},{ch},'REGULAR',0,1,1)" for it, ch in e['drops']]
    for g, pool in enumerate(e['gear'], 1):
        loot += [f"({en},{it},0,'REGULAR',{g},1,1)" for it in pool]
    L.append('INSERT INTO creature_loot_template (entry,item,ChanceOrQuestChance,lootmode,groupid,mincountOrRef,maxcount) VALUES\n'
             + ',\n'.join(loot) + ';')
    sm = []
    for n, (sp, a, b, tgt) in enumerate(e['spells']):
        sm.append(f"({en},0,{n},0,0,0,100,0, {a // 2},{a},{a},{b},0, 11,{sp},0,0,0,0,0, {tgt},0,0,0,0,0,0,0,0,'{esc(e['name'])} - IC - cast {sp}')")
    if e['say']:
        n = len(sm)
        sm.append(f"({en},0,{n},0,4,0,100,0, 0,0,0,0,0, 1,0,0,0,0,0,0, 1,0,0,0,0,0,0,0,0,'{esc(e['name'])} - Aggro - Yell')")
        sm.append(f"({en},0,{n + 1},0,6,0,100,0, 0,0,0,0,0, 1,1,0,0,0,0,0, 1,0,0,0,0,0,0,0,0,'{esc(e['name'])} - Death - Say')")
        L.append('INSERT INTO creature_text (CreatureID,GroupID,ID,Text,Type,Language,Probability,Emote,Duration,Sound,SoundType,BroadcastTextId,TextRange,comment) VALUES\n'
                 f"({en},0,0,'{esc(e['say'][0])}',14,0,100,0,0,0,0,0,0,'aggro'),\n({en},1,0,'{esc(e['say'][1])}',12,0,100,0,0,0,0,0,0,'death');")
    L.append('INSERT INTO smart_scripts (entryorguid,source_type,id,link,event_type,event_phase_mask,event_chance,event_flags,'
             'event_param1,event_param2,event_param3,event_param4,event_param5,action_type,action_param1,action_param2,action_param3,'
             'action_param4,action_param5,action_param6,target_type,target_param1,target_param2,target_param3,target_param4,'
             'target_x,target_y,target_z,target_o,comment) VALUES\n' + ',\n'.join(sm) + ';')
    m, zone, area, x, y, z, o = e['pos']
    z = FLOOR_Z.get(en, z)
    L.append('INSERT INTO creature (guid,id,map,zoneId,areaId,spawnMask,phaseMask,equipment_id,position_x,position_y,position_z,'
             'orientation,spawntimesecs,spawntimesecs_max,wander_distance,curhealth,MovementType) VALUES '
             f"({5330002 + i},{en},{m},{zone},{area},1,1,{1 if equip else 0},{x},{y},{z},{o},600,900,5,1,1);")
    L.append('')
L.append('COMMIT;')
open(OUT, 'w').write('\n'.join(L) + '\n')
for e in ELITES:
    print(e['entry'], e['name'], 'drops', len(e['drops']), 'gear', [len(g) for g in e['gear']])
