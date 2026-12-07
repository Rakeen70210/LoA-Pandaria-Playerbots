#!/usr/bin/env python3
"""Generate the mod_lost_elites database content (data/sql/world/<Elite>/ and RaidGear/): easy-to-farm themed elites
(like Sir Aldric, whose files are hand-written) that drop removed mounts / battle pets and, where a matching removed raid
exists, one piece of that raid's removed gear per kill (RaidGear).

Items are existing stock items only; gear pools are in raid_gear.json. Each elite's files only touch its own creature entry
(620002-620010) and spawn guid (5330002-5330010)."""
import json, os

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
OUT_DIR = os.path.join(HERE, '..', 'data', 'sql', 'world')

# Removed gear pools per elite / loot group, frozen in raid_gear.json: the Armor / Weapon items of the Wowpedia
# "Removed <raid> items" / "Removed Honor rewards" categories that the unobtainable-items report listed as removed
# (contrib/unobtainable-items, before these elites existed - the report now counts them as obtainable).
RAID_GEAR = {int(k): v for k, v in json.load(open(os.path.join(HERE, 'raid_gear.json'))).items()}

# Each elite: entry, name, subname, display, scale, type (1 beast 6 undead 7 humanoid), unit_class, level,
# map/zone/area/x/y/z/o, spells [(spell, min, max repeat ms, target 2=victim 1=self)], equip, mount display,
# drops [items] (every kill drops one of them, see SIG_GROUP), gear pools [[items], ...] (one guaranteed piece from each
# pool, RaidGear), aggro / death lines.
ELITES = [
 dict(entry=620002, key='ShanZul', name="Shan'zul", sub="the Zulian Stalker", display=11031, scale=1.4, type=1, cls=1, level=32,
      pos=(0, 33, 19, -11777.0, -1308.0, 65.0, 2.0), spells=[(24331, 6000, 9000, 2), (3242, 12000, 16000, 2)],
      drops=[19902], gear=RAID_GEAR[620002],
      say=None),
 dict(entry=620003, key='Gornal', name="Gor'nal", sub="Pride of Nalorakk", display=22464, scale=1.3, type=1, cls=1, level=20,
      pos=(530, 3433, 3517, 6950.0, -7442.0, 0.0, 3.1), spells=[(15793, 5000, 8000, 2), (15971, 15000, 20000, 1)],
      drops=[33809, 38576, 33993], gear=RAID_GEAR[620003],
      say=None),
 dict(entry=620004, key='ThaneMorgoth', name="Thane Mor'goth", sub="Deathcharger Captain", display=26546, scale=1.0, type=6, cls=1,
      level=45, pos=(0, 139, 2277, 3176.0, -3559.0, 0.0, 4.0), mount=10718, equip=(41261, 0, 0),
      spells=[(52373, 5000, 8000, 2), (52372, 9000, 12000, 2), (60949, 15000, 20000, 2)],
      drops=[46101], gear=RAID_GEAR[620004],
      say=("The necropolis may be gone, but its riders still answer the call!", "Kel'Thuzad... the frozen throne... awaits...")),
 dict(entry=620005, key='Korrak', name="Korrak the Everliving", sub="Champion of the Old War", display=7873, scale=1.0, type=7,
      cls=1, level=28, pos=(0, 267, 281, 519.0, -321.0, 0.0, 3.5), equip=(1910, 0, 0),
      spells=[(15496, 5000, 8000, 2), (16727, 12000, 16000, 1)],
      drops=[18241, 18242, 18243, 18244, 49044,
             18245, 18246, 18247, 18248, 49046],
      gear=RAID_GEAR[620005],
      say=("The valley is quiet, but Korrak never stops fighting!", "Korrak... will... return...")),
 dict(entry=620006, key='FrostsaberPhantom', name="Phantom of Frostsaber Rock", sub=None, display=21973, scale=1.2, type=1, cls=1, level=52,
      pos=(1, 618, 2253, 7480.0, -3945.0, 0.0, 1.0), spells=[(24332, 6000, 9000, 2), (3149, 15000, 20000, 1)],
      drops=[33224, 33225, 72068], gear=[], say=None),
 dict(entry=620007, key='Ghostwing', name="Ghostwing", sub="Spectral Matriarch", display=20070, scale=1.3, type=1, cls=1, level=35,
      pos=(0, 47, 47, 165.0, -4078.0, 0.0, 2.5), spells=[(32914, 10000, 14000, 2), (31279, 6000, 9000, 2)],
      drops=[76889, 76902, 49662], gear=[], say=None),
 dict(entry=620008, key='ElderMoonfeather', name="Elder Moonfeather", sub=None, display=12236, scale=1.4, type=1, cls=8, level=18,
      pos=(1, 148, 452, 6934.0, 200.0, 0.0, 0.0), spells=[(15798, 6000, 9000, 2), (21668, 4000, 7000, 2)],
      drops=[68618, 68619], gear=[], say=None),
 dict(entry=620009, key='Cinderpaw', name="Cinderpaw", sub="the Smoldering Matriarch", display=46720, scale=3.0, type=1, cls=1, level=50,
      pos=(0, 46, 5653, -7878.0, -1443.0, 0.0, 1.5), spells=[(24331, 6000, 9000, 2), (11970, 12000, 16000, 1)],
      drops=[92707], gear=[], say=None),
 dict(entry=620010, key='OverseerDrakgor', name="Overseer Drak'gor", sub="Kor'kron Taskmaster", display=48636, scale=1.0, type=7, cls=1,
      level=20, pos=(1, 17, 17, 506.0, -2857.0, 0.0, 0.5), equip=(104139, 104147, 0),
      spells=[(15496, 5000, 8000, 2), (8078, 12000, 16000, 1)],
      drops=[97821], gear=[],
      say=("Back to work, or join the dead in the dirt!", "Garrosh... will... avenge...")),
]

# Signature drops: every kill drops one of the elite's mounts / pets (equal chance). Faction-only items are hidden from
# the other faction, so they get their own guaranteed groups: neutral items in one group, Alliance-only items in another,
# Horde-only items in a third (an elite with both kinds, Ghostwing, drops a neutral pet plus a faction mount). Each looter
# always sees at least one item they can use. Groups start at SIG_GROUP; RaidGear owns groups 1..SIG_GROUP-1.
SIG_GROUP = 20
ALLIANCE_ONLY = {18241, 18242, 18243, 18244, 49044, 68618, 76889}
HORDE_ONLY = {18245, 18246, 18247, 18248, 49046, 68619, 76902}

def signature_groups(drops):
    pools = [[i for i in drops if i not in ALLIANCE_ONLY | HORDE_ONLY],
             [i for i in drops if i in ALLIANCE_ONLY], [i for i in drops if i in HORDE_ONLY]]
    return [p for p in pools if p]

# measured floor heights (.gps FloorZ at the spawn point); filled in after the in-game check
FLOOR_Z = {620002: 62.55, 620003: 47.99, 620004: 154.60, 620005: 153.67, 620006: 709.87, 620007: 121.99,
           620008: 9.99, 620009: 144.52, 620010: 91.84}

def esc(s):
    return s.replace("'", "''")

def write(feature, install, uninstall):
    d = os.path.join(OUT_DIR, feature)
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, 'install.sql'), 'w').write('\n'.join(install) + '\n')
    open(os.path.join(d, 'uninstall.sql'), 'w').write('\n'.join(uninstall) + '\n')

HEADER = '-- Generated by modules/mod_lost_elites/tools/gen_content.py; edit the generator, not this file.'

def deletes(en, guid):
    return [f'DELETE FROM creature WHERE guid = {guid};',
            f'DELETE FROM creature_template_addon WHERE entry = {en};',
            f'DELETE FROM smart_scripts WHERE source_type = 0 AND entryorguid = {en};',
            f'DELETE FROM creature_text WHERE CreatureID = {en};',
            f'DELETE FROM creature_loot_template WHERE entry = {en};',
            f'DELETE FROM creature_equip_template WHERE CreatureID = {en};',
            f'DELETE FROM creature_template_model WHERE CreatureID = {en};',
            f'DELETE FROM creature_template WHERE entry = {en};']

gear_entries, gear_rows = [], []
for i, e in enumerate(ELITES):
    en, lvl = e['entry'], e['level']
    guid = 5330002 + i
    gold = lvl * 40
    L = [HEADER, f"-- {en} {e['name']}: one of " + ', '.join(map(str, e['drops'])) + ' per kill'
         + (' (+ removed raid gear: RaidGear)' if e['gear'] else ''), ''] + deletes(en, guid) + ['']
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
    loot = [f"({en},{it},0,'REGULAR',{SIG_GROUP + g},1,1)" for g, pool in enumerate(signature_groups(e['drops'])) for it in pool]
    L.append('INSERT INTO creature_loot_template (entry,item,ChanceOrQuestChance,lootmode,groupid,mincountOrRef,maxcount) VALUES\n'
             + ',\n'.join(loot) + ';')
    if e['gear']:
        gear_entries.append(en)
        for g, pool in enumerate(e['gear'], 1):
            gear_rows += [f"({en},{it},0,'REGULAR',{g},1,1)" for it in pool]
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
             f"({guid},{en},{m},{zone},{area},1,1,{1 if equip else 0},{x},{y},{z},{o},600,900,5,1,1);")
    write(e['key'], L, [HEADER, f"-- remove {en} {e['name']}"] + deletes(en, guid))

ents = ', '.join(map(str, gear_entries))
write('RaidGear',
      [HEADER, '-- One guaranteed piece of removed raid / honor gear per kill (one per loot group) for the elites tied to a',
       '-- removed raid. Rows of elites that are switched off are dropped again.',
       f'DELETE FROM creature_loot_template WHERE entry IN ({ents}) AND groupid BETWEEN 1 AND {SIG_GROUP - 1};',
       'INSERT INTO creature_loot_template (entry,item,ChanceOrQuestChance,lootmode,groupid,mincountOrRef,maxcount) VALUES\n'
       + ',\n'.join(gear_rows) + ';',
       f'DELETE FROM creature_loot_template WHERE entry IN ({ents}) AND groupid BETWEEN 1 AND {SIG_GROUP - 1}',
       '    AND entry NOT IN (SELECT entry FROM creature_template);'],
      [HEADER, f'DELETE FROM creature_loot_template WHERE entry IN ({ents}) AND groupid BETWEEN 1 AND {SIG_GROUP - 1};'])
for e in ELITES:
    print(e['entry'], e['key'], e['name'], 'drops', len(e['drops']), 'gear', [len(g) for g in e['gear']])
