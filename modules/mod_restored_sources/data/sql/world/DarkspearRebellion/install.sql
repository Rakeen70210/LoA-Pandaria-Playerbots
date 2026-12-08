-- Ravika <Darkspear Rebellion Quartermaster> (71226): Latent Kor'kron armor (item level 489), Xan'tish's Flute,
-- Darkspear Battle Standard, Rainstick, Sen'jin Spirit Drum, Griftah's Authentic Troll Shoes, Whole-Body Shrinka',
-- Bom'bay's Color-Seein' Sauce, Gahz'rooki's Summoning Stone (pet), Raptorhide Boxing Gloves.
-- She was never spawned, had no vendor flag and no stock. TauriShoot (5.4.8) has her in the Vale of Eternal Blossoms;
-- she stands with the quartermasters of the Shrine of Two Moons here. Stock and prices: Wowhead / ItemExtendedCost.db2.
DELETE FROM creature WHERE guid = 5340004;
INSERT INTO creature (guid, id, map, zoneId, areaId, spawnMask, phaseMask, phaseId, phaseGroup, modelid, equipment_id, position_x, position_y, position_z, orientation, spawntimesecs, spawntimesecs_max, wander_distance, currentwaypoint, curhealth, curmana, MovementType, npcflag, npcflag2, unit_flags, unit_flags2, dynamicflags, ScriptName, walk_mode, VerifiedBuild) VALUES
(5340004, 71226, 870, 5840, 6554, 1, 1, 0, 0, 0, 0, 1579.40, 878.20, 424.06, 2.96, 180, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, '', 0, 0);
UPDATE creature_template SET npcflag = npcflag | 128 WHERE entry = 71226;
DELETE FROM npc_vendor WHERE entry = 71226;
INSERT INTO npc_vendor (entry, slot, item, maxcount, incrtime, ExtendedCost, type) VALUES
(71226, 0, 97826, 0, 0, 4671, 1),   -- Latent Kor'kron Chestpiece: 100 Lumber, 100 Oil
(71226, 0, 97827, 0, 0, 4681, 1),   -- Latent Kor'kron Boots: 100 Lumber, 100 Meat
(71226, 0, 97828, 0, 0, 4671, 1),   -- Latent Kor'kron Gloves: 100 Lumber, 100 Oil
(71226, 0, 97829, 0, 0, 4673, 1),   -- Latent Kor'kron Helm: 100 Oil, 100 Meat
(71226, 0, 97830, 0, 0, 4674, 1),   -- Latent Kor'kron Leggings: 100 Lumber, 100 Stone
(71226, 0, 97831, 0, 0, 4672, 1),   -- Latent Kor'kron Spaulders: 100 Stone, 100 Meat
(71226, 0, 97832, 0, 0, 4682, 1),   -- Latent Kor'kron Belt: 100 Stone, 100 Oil
(71226, 0, 97901, 0, 0, 4680, 1),   -- Griftah's Authentic Troll Shoes: 500 Lumber
(71226, 0, 97919, 0, 0, 4678, 1),   -- Whole-Body Shrinka': 500 Stone
(71226, 0, 97921, 0, 0, 4675, 1),   -- Bom'bay's Color-Seein' Sauce: 500 Oil
(71226, 0, 97942, 0, 0, 4679, 1),   -- Sen'jin Spirit Drum: 500 Meat
(71226, 0, 98552, 0, 0, 4725, 1),   -- Xan'tish's Flute: 150 Lumber, 150 Oil
(71226, 0, 98561, 0, 0, 4719, 1),   -- Darkspear Battle Standard: 10 Stone
(71226, 0, 98563, 0, 0, 4724, 1),   -- Rainstick: 10 Lumber
(71226, 0, 97821, 0, 0, 4677, 1),   -- Gahz'rooki's Summoning Stone: 1 Radical Mojo
(71226, 0, 97990, 0, 0, 4677, 1);   -- Raptorhide Boxing Gloves: 1 Radical Mojo

-- Currencies. Kor'kron Stone / Oil / Meat come from the spawned Barrens supply objects. Kor'kron Lumber and Radical
-- Mojo came from the Darkspear Rebellion / Battlefield: Barrens quests that 5.4 removed (no source in 5.4.8 data).
-- Server choice (not retail): every supply object also gives Lumber, and Radical Mojo drops from them sometimes.
DELETE FROM gameobject_loot_template WHERE entry IN (47771, 47772, 47773) AND item IN (97530, 97849);
INSERT INTO gameobject_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
(47771, 97530, 60, 1, 0, 1, 3), (47772, 97530, 60, 1, 0, 1, 3), (47773, 97530, 60, 1, 0, 1, 3),
(47771, 97849, 5, 1, 0, 1, 1), (47772, 97849, 5, 1, 0, 1, 1), (47773, 97849, 5, 1, 0, 1, 1);
