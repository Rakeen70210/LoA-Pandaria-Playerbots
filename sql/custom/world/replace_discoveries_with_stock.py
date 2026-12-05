#!/usr/bin/env python3
"""Create one-time migration mapping discovery gear to unmodified stock templates.
Run only with worldserver stopped and after backing up world and characters.
Usage: python3 replace_discoveries_with_stock.py CLIENT_CNF > replace_discoveries_with_stock.sql
"""
import re, subprocess, sys
from pathlib import Path

def query(sql):
    return [r.split('\t') for r in subprocess.check_output(['mariadb','--defaults-extra-file='+sys.argv[1],'-BN','world','-e',sql],text=True).splitlines()]

bands = Path('sql/custom/world/generate_discoveries.py').read_text().split("bands = '''",1)[1].split("'''",1)[0]
zones = {}
for line in bands.splitlines():
    lo,hi,*ids=map(int,line.split())
    for z in ids: zones[z]=(lo,hi)
originals=[]
for line in Path('sql/custom/world/world_discoveries.sql').read_text().splitlines():
    m=re.match(r'\((\d+),(\d+),(\d+),(\d+),(\d+),',line)
    if m:
        n,donor,quality,level,zone=map(int,m.groups())
        originals.append((150000+n,donor,quality,level,zone))
assert len(originals)==575
originals += [(140001,2035,2,20,10),(140002,10413,3,20,10),(140003,12997,4,20,10)]
raw=query('''SELECT entry,class,subclass,InventoryType,RequiredLevel,ItemLevel,Quality,name FROM item_template
 WHERE entry<140000 AND Quality BETWEEN 1 AND 4 AND class IN(2,4) AND displayid>0
 AND bonding IN(0,1,2) AND AllowableClass IN(-1,2147483647) AND AllowableRace IN(-1,2147483647)
 AND RequiredSkill=0 AND requiredspell=0 AND RequiredReputationFaction=0 AND requiredhonorrank=0
 AND Flags=0 AND FlagsExtra & 3=0 AND duration=0 AND holidayid=0 AND area=0 AND map=0
 AND itemset=0 AND randomproperty=0 AND randomsuffix=0 AND ScalingStatDistribution=0
 AND startquest=0 AND spellid_1=0 AND maxcount=0 AND RequiredLevel BETWEEN 1 AND 90
 AND ItemLevel>=RequiredLevel AND name NOT REGEXP 'monster|unused|deprecated|test|QA |PH |template|brewfest|creature|gladiator|cosmetic|replica|heirloom'
 AND ((class=2 AND subclass IN(0,1,2,3,4,5,6,7,8,10,13,15,18,19) AND InventoryType IN(13,15,17,21,22,26))
 OR (class=4 AND subclass BETWEEN 1 AND 6 AND InventoryType IN(1,3,5,6,7,8,9,10,14,16,20)))''')
pool=[tuple(map(int,r[:7]))+(r[7],) for r in raw]
donors={int(r[0]):tuple(map(int,r[:7])) for r in query('SELECT entry,class,subclass,InventoryType,RequiredLevel,ItemLevel,Quality FROM item_template WHERE entry IN ('+','.join(str(r[1]) for r in originals)+')')}
used={}
mapping=[]
for custom,donor,quality,level,zone in originals:
    src=donors[donor]; lo,hi=zones[zone]
    # A stock item must fit its zone without changing either item level or required level.
    eligible=[i for i in pool if i[1]==src[1] and i[2]==src[2] and i[3]==src[3] and max(1,lo-5)<=i[4]<=hi and abs(i[5]-src[5])<=max(8,src[5]*.2)]
    if not eligible:
        eligible=[i for i in pool if i[1]==src[1] and i[3]==src[3] and max(1,lo-5)<=i[4]<=hi and abs(i[5]-src[5])<=max(8,src[5]*.2)]
    if eligible and all(i[6]==1 for i in eligible) and src[1]==2:
        green=[i for i in pool if i[1]==2 and i[6]>=2 and max(1,lo-5)<=i[4]<=hi and abs(i[5]-src[5])<=max(15,src[5]*.2)]
        if green:
            eligible=green
    if not eligible:
        raise RuntimeError(f'No appropriate item for {custom} donor {src}, zone {zone} range {lo}-{hi}')
    seen=used.setdefault(zone,set())
    item=min(eligible,key=lambda i:(i[6]==1, i[0] in seen, abs(i[2]-src[2])*3+abs(i[4]-level)*2+abs(i[5]-src[5])+abs(i[6]-quality)*3, i[0]))
    seen.add(item[0]); held_id = item[0] if item[1:4] == src[1:4] else donor
    mapping.append((custom,item[0],held_id))
print('-- Generated once against the installation baseline; run offline only. Back up both databases first.')
print('CREATE TEMPORARY TABLE discovery_replacement (old_id INT PRIMARY KEY, stock_id INT NOT NULL, held_id INT NOT NULL);')
print('INSERT INTO discovery_replacement VALUES '+','.join(f'({a},{b},{c})' for a,b,c in mapping)+';')
print('''CREATE TEMPORARY TABLE replacement_check (v INT PRIMARY KEY);
INSERT INTO replacement_check VALUES (1);
-- Duplicate key aborts if any expected original/custom definition is missing.
INSERT INTO replacement_check SELECT 1 FROM discovery_replacement r LEFT JOIN world.item_template a ON a.entry=r.old_id LEFT JOIN world.item_template b ON b.entry=r.stock_id WHERE a.entry IS NULL OR b.entry IS NULL LIMIT 1;
START TRANSACTION;
UPDATE world.quest_template q JOIN discovery_replacement r ON q.RewardItem1=r.old_id AND (q.ID BETWEEN 51001 AND 51575 OR q.ID BETWEEN 50001 AND 50003) SET q.RewardItem1=r.stock_id;
UPDATE characters.item_instance i JOIN discovery_replacement r ON i.itemEntry=r.old_id SET i.itemEntry=r.held_id;
-- Three starter-zone caches use the level-four stock mace rather than a white cudgel.
UPDATE world.quest_template SET RewardItem1=68012 WHERE ID IN (51394,51549,51554) AND RewardItem1=2492;
DELETE i FROM world.item_template i JOIN discovery_replacement r ON i.entry=r.old_id;
COMMIT;
DROP TEMPORARY TABLE discovery_replacement,replacement_check;''')
