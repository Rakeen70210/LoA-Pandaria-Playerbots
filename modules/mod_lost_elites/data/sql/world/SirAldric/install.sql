-- 620001 Sir Aldric Mournhelm <Fallen Argent Champion>, Darrowshire (Eastern Plaguelands): always drops the Argent Avenger (13246).
-- Respawn 60-90 min. Hand-written (not generated).

DELETE FROM creature WHERE guid = 5330001;
DELETE FROM creature_template_addon WHERE entry = 620001;
DELETE FROM smart_scripts WHERE source_type = 0 AND entryorguid = 620001;
DELETE FROM creature_text WHERE CreatureID = 620001;
DELETE FROM creature_loot_template WHERE entry = 620001;
DELETE FROM creature_equip_template WHERE CreatureID = 620001;
DELETE FROM creature_template_model WHERE CreatureID = 620001;
DELETE FROM creature_template WHERE entry = 620001;

-- 620001 Sir Aldric Mournhelm -> Argent Avenger (13246), Darrowshire, Eastern Plaguelands.
CREATE TEMPORARY TABLE lge_ct SELECT * FROM creature_template WHERE entry=10938;   -- Redpath the Corrupted as donor
UPDATE lge_ct SET entry=620001, name='Sir Aldric Mournhelm', femaleName='', subname='Fallen Argent Champion',
    IconName='', gossip_menu_id=0, KillCredit1=0, KillCredit2=0, minlevel=50, maxlevel=50, exp=0, faction=21,
    npcflag=0, npcflag2=0, `rank`=1, unit_class=1, unit_flags=0, unit_flags2=2048, type=6, type_flags=0,
    lootid=620001, pickpocketloot=0, skinloot=0, mingold=2000, maxgold=4000, AIName='SmartAI', ScriptName='',
    MovementType=0, BaseAttackTime=2000, Health_mod=6, DamageModifier=3, Armor_mod=1, mechanic_immune_mask=0, flags_extra=0,
    VignetteID=0, TrackingQuestID=0, VerifiedBuild=0;
INSERT INTO creature_template SELECT * FROM lge_ct;
DROP TEMPORARY TABLE lge_ct;

INSERT INTO creature_template_model (CreatureID,Idx,CreatureDisplayID,DisplayScale,Probability,VerifiedBuild)
VALUES (620001,0,5230,1.1,1,0);                                              -- Fallen Champion (undead knight) model
INSERT INTO creature_equip_template (CreatureID,ID,ItemID1,ItemID2,ItemID3,VerifiedBuild)
VALUES (620001,1,13246,0,0,0);                                               -- wields the Argent Avenger
INSERT INTO creature_loot_template (entry,item,ChanceOrQuestChance,lootmode,groupid,mincountOrRef,maxcount)
VALUES (620001,13246,100,'REGULAR',0,1,1);

INSERT INTO creature_text (CreatureID,GroupID,ID,Text,Type,Language,Probability,Emote,Duration,Sound,SoundType,BroadcastTextId,TextRange,comment) VALUES
(620001,0,0,'The Dawn abandoned Darrowshire. So I abandoned the Dawn!',14,0,100,0,0,0,0,0,0,'Aldric aggro'),
(620001,1,0,'Light... take back... the blade...',12,0,100,0,0,0,0,0,0,'Aldric death');

INSERT INTO smart_scripts (entryorguid,source_type,id,link,event_type,event_phase_mask,event_chance,event_flags,
    event_param1,event_param2,event_param3,event_param4,event_param5,action_type,action_param1,action_param2,action_param3,
    action_param4,action_param5,action_param6,target_type,target_param1,target_param2,target_param3,target_param4,
    target_x,target_y,target_z,target_o,comment) VALUES
(620001,0,0,0,0,0,100,0, 3000,5000,6000,9000,0, 11,13737,0,0,0,0,0, 2,0,0,0,0,0,0,0,0,'Aldric - IC - Mortal Strike'),
(620001,0,1,0,0,0,100,0, 8000,12000,15000,20000,0, 11,6253,0,0,0,0,0, 2,0,0,0,0,0,0,0,0,'Aldric - IC - Backhand'),
(620001,0,2,0,0,0,100,0, 2000,4000,25000,30000,0, 11,16244,0,0,0,0,0, 1,0,0,0,0,0,0,0,0,'Aldric - IC - Demoralizing Shout'),
(620001,0,3,0,4,0,100,0, 0,0,0,0,0, 1,0,0,0,0,0,0, 1,0,0,0,0,0,0,0,0,'Aldric - Aggro - Yell'),
(620001,0,4,0,6,0,100,0, 0,0,0,0,0, 1,1,0,0,0,0,0, 1,0,0,0,0,0,0,0,0,'Aldric - Death - Say');

-- Darrowshire town square (ground height from an existing spawn there). Respawn 60-90 min.
INSERT INTO creature (guid,id,map,zoneId,areaId,spawnMask,phaseMask,equipment_id,position_x,position_y,position_z,
    orientation,spawntimesecs,spawntimesecs_max,wander_distance,curhealth,MovementType)
VALUES (5330001,620001,0,139,2262,1,1,1,1427.2,-3693.2,76.2,3.1,3600,5400,0,1,0);

