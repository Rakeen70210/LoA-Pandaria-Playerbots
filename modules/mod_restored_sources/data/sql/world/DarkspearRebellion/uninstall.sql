DELETE FROM creature WHERE guid = 5340004;
UPDATE creature_template SET npcflag = 0 WHERE entry = 71226;
DELETE FROM npc_vendor WHERE entry = 71226;
DELETE FROM gameobject_loot_template WHERE entry IN (47771, 47772, 47773) AND item IN (97530, 97849);
