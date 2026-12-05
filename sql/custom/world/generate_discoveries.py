"""Generate stdout SQL from a MoP world DB and its English AreaTable.dbc.
Usage: python3 generate_discoveries.py CLIENT_DEFAULTS_FILE AreaTable.dbc > world_discoveries.sql
Import once in batch mode WITHOUT --force (a collision must abort the transaction).
"""
import collections
import math
import pathlib
import struct
import subprocess
import sys


def query(sql):
    cmd = ['mariadb', '--defaults-extra-file='+sys.argv[1], '-BN', 'world', '-e', sql]
    return [row.split('\t') for row in subprocess.check_output(cmd, text=True).splitlines()]


def quote(value):
    return "'" + str(value).replace("'", "''") + "'"


# MoP, not vanilla brackets. Each row groups zone IDs with the same level band.
bands = '''1 5 6170 6176 6450 6451 6452 6453 6454 6455 6456 6457 4737
1 10 5861 1 12 14 85 141 215 3430 3524 1519 1537 1497 1637 1638 1657 3487 3557
1 12 4714 4755 5736
5 12 4720
10 20 16 17 38 40 130 148 3433 3525 4706
15 20 44
20 25 10 11 267 331
25 30 33 45 406
30 35 47 405 4709 5287
35 40 28 15 357
40 45 139 400
44 48 3
45 50 361 440
47 51 51
49 52 46
50 55 8 490 618
50 60 493 41 25
54 60 4
55 60 1377 5695
55 58 4298
58 63 3483
60 64 3521
62 65 3519 3703
64 67 3518
65 68 3522
67 70 3520 3523
70 70 4080
68 72 3537 495
71 75 65
73 75 394
74 77 66 4395
76 78 3711
77 80 67 210 2817
80 80 4197 4742
80 82 616 4815 5144 5145
82 83 5042
83 84 5034
84 85 4922
85 85 5095 5389 5733
85 86 5785
86 87 5805 6134
87 88 6006 5841
88 89 5842
89 90 6138
90 90 5840 6507 6661 6757'''
zones = {}
for line in bands.splitlines():
    lo, hi, *ids = map(int, line.split())
    for zone in ids:
        assert zone not in zones
        zones[zone] = lo, hi

b = pathlib.Path(sys.argv[2]).read_bytes()
n, fields, size, _ = struct.unpack_from('<4I', b, 4)
strings = b[20+n*size:]
areas = {}
for i in range(n):
    row = struct.unpack_from(f'<{fields}I', b, 20+i*size)
    areas[row[0]] = row[1], strings[row[13]:].split(b'\0', 1)[0].decode()

# Prefer lootable ground objects; supplement with creature positions (never
# use an explicit flight movement template). Keep the anchor's exact elevation.
anchors = collections.defaultdict(list)
zone_list = ','.join(map(str, zones))
for kind, table, join, extra in [
    (0,'gameobject','join gameobject_template t on t.entry=s.id',"t.type=3 and t.name not regexp 'school|wreckage|floating|pool|egg|banner|vein|deposit|seam'"),
    (1,'creature','join creature_template t on t.entry=s.id left join creature_template_movement m on m.CreatureId=t.entry',"coalesce(m.Flight,0)=0 and t.type not in (10,13) and t.name not regexp 'trigger|invisible|bunny|stalker|marker|credit|vehicle|dragonhawk|gryphon|wind rider'"),
]:
    for z, world, area, x, y, h, guid in query(f'''select s.zoneId,s.map,s.areaId,s.position_x,s.position_y,s.position_z,s.guid
        from {table} s {join} where s.zoneId in ({zone_list}) and s.spawnMask & 1 and s.phaseMask & 1
        and s.phaseId=0 and s.phaseGroup=0 and {extra} order by s.guid'''):
        if areas[int(z)][0] == int(world):
            anchors[int(z)].append((float(x),float(y),float(h),int(area),kind,int(guid)))

items = query('''select entry,class,InventoryType,RequiredLevel,ItemLevel,Quality from item_template
 where entry<140000 and quality between 1 and 4 and displayid>0 and bonding in(0,1,2)
 and AllowableClass in(-1,2147483647) and AllowableRace in(-1,2147483647) and RequiredSkill=0
 and requiredspell=0 and RequiredReputationFaction=0 and requiredhonorrank=0 and Flags=0
 and FlagsExtra & 3=0 and duration=0 and holidayid=0 and area=0 and map=0 and itemset=0
 and randomproperty=0 and randomsuffix=0 and ScalingStatDistribution=0 and startquest=0
 and spellid_1=0 and RequiredLevel between 1 and 90 and ItemLevel>=RequiredLevel
 and ((class=2 and InventoryType in(13,15,17,21,22,26)) or (class=4 and subclass between 1 and 6
 and InventoryType in(1,3,5,6,7,8,9,10,14,16,20))) and name not regexp 'monster|unused|deprecated|test|QA |PH ' order by entry''')
items = [tuple(map(int,row)) for row in items]
slots = {1:'Helm',3:'Shoulderguards',5:'Hauberk',6:'Belt',7:'Legguards',8:'Treads',9:'Bracers',10:'Grips',14:'Bulwark',16:'Mantle',20:'Vestments'}
weapons = dict((int(k),int(v)) for k,v in query('select entry,subclass from item_template where class=2 and entry<140000'))
weapon_names = {0:'Hatchet',1:'Greataxe',2:'Bow',3:'Rifle',4:'Mace',5:'Maul',6:'Glaive',7:'Blade',8:'Greatsword',10:'Staff',13:'Knuckles',15:'Knife',18:'Crossbow',19:'Wand'}
rows = []
for z,(lo,hi) in sorted(zones.items()):
    world, name = areas[z]
    selected, used = [], set()
    for k, (quality, cls) in enumerate([(2,2),(2,4),(3,4),(3,2),(4,4)]):
        candidates = anchors[z]
        def distance(p):
            return min((math.hypot(p[0]-q[0],p[1]-q[1]) for q in selected), default=1000)
        eligible = [p for p in candidates if distance(p)>=15]
        if not eligible:
            raise ValueError(f'Insufficient distinct ground anchors: {z} {name}')
        p = max(eligible,key=lambda p:(min(distance(p),700) - p[4]*250, -p[5]))
        selected.append(p)
        target = round(lo+(hi-lo)*k/4)
        # Select native gear from the correct expansion's power curve, not just
        # an endgame item with its RequiredLevel edited down. Cap raid inflation.
        if z in (3483,3521,3519,3703,3518,3522,3520,3523,4080): ilvl = 80+(target-58)*3
        elif world==571: ilvl = 130+(target-68)*5
        elif lo>=85 and world in (870,1064): ilvl = 372+(target-85)*16
        elif lo>=80: ilvl = 272+(target-80)*12
        else: ilvl = target+5
        pool = [i for i in items if i[1]==cls and i[0] not in used and abs(i[4]-ilvl)<=max(8,ilvl*.15) and abs(i[3]-target)<=5]
        if not pool: raise ValueError(f'No appropriate item: {name} {target} {cls}')
        donor = min(pool,key=lambda i:(abs(i[3]-target)*4+abs(i[4]-ilvl)+abs(i[5]-quality)*2,(i[0]*7919+z*4271)%65521))
        entry,_,slot,req,ilevel,_ = donor
        used.add(entry)
        noun = slots[slot] if cls==4 else weapon_names.get(weapons[entry],'Weapon')
        prefix = ['Wayfarer','Pathfinder','Warden','Sentinel','Oathkeeper'][k]
        title = f'{name} {prefix} {noun}'
        x,y,h,a,*_ = p
        rows.append((len(rows)+1,entry,quality,max(lo,min(req,hi)),z,a,world,x+1.0,y,h,title,prefix+"'s Field Cache"))

print('''-- Generated with generate_discoveries.py. Standalone, additive, one-time import.
CREATE TEMPORARY TABLE discovery(n INT PRIMARY KEY, donor INT, rarity INT, lvl INT, zone INT, area_id INT, world_id INT, x FLOAT, y FLOAT, z FLOAT, title VARCHAR(100), cache VARCHAR(100));
INSERT INTO discovery VALUES''')
print(',\n'.join('('+','.join(quote(v) if isinstance(v,str) else str(v) for v in row)+')' for row in rows)+';')
cols = [r[0] for r in query('show columns from item_template')]
replace = dict(entry='150000+d.n',name='d.title',quality='d.rarity',requiredlevel='d.lvl',bonding='1',maxcount='1',description="'Recovered from a forgotten field cache.'",verifiedbuild='0',sellprice='0')
print('START TRANSACTION;\nINSERT INTO item_template ('+','.join('`'+c+'`' for c in cols)+') SELECT '+','.join(replace.get(c.lower(),'i.`'+c+'`') for c in cols)+' FROM discovery d JOIN item_template i ON i.entry=d.donor;')
print('''-- Abort (duplicate PK) rather than installing dangling rewards on a different DB baseline.
CREATE TEMPORARY TABLE discovery_check (ok INT PRIMARY KEY);
INSERT INTO discovery_check VALUES (1);
INSERT INTO discovery_check SELECT 1 FROM discovery d LEFT JOIN item_template i ON i.entry=150000+d.n WHERE i.entry IS NULL LIMIT 1;
INSERT INTO quest_template (ID,QuestLevel,MinLevel,QuestSortID,LogTitle,LogDescription,QuestDescription,QuestCompletionLog,RewardItem1,RewardAmount1)
 SELECT 51000+n,lvl,lvl,zone,title,'Examine the field cache.',CONCAT('Beneath the weathered lid lies the ',title,'.'),'Claim your discovery.',150000+n,1 FROM discovery;
INSERT INTO gameobject_template (entry,type,displayId,name,data0,data1,data6) SELECT 610000+n,2,8,cache,0,0,0 FROM discovery;
INSERT INTO gameobject (id,map,zoneId,areaId,spawnMask,phaseMask,position_x,position_y,position_z,rotation3,spawntimesecs,animprogress,state)
 SELECT 610000+n,world_id,zone,area_id,1,1,x,y,z,1,300,255,1 FROM discovery;
INSERT INTO gameobject_queststarter (id,quest) SELECT 610000+n,51000+n FROM discovery;
INSERT INTO gameobject_questender (id,quest) SELECT 610000+n,51000+n FROM discovery;
COMMIT;
DROP TEMPORARY TABLE discovery,discovery_check;''')
