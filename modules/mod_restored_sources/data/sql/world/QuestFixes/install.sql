-- Patricide (30118, rogue legendary daggers Golad / Tiriosh): its turn-in NPC, Wrathion 58038, is never spawned here.
-- On retail both Wrathions stand in Ravenholdt Manor; let the spawned one (57777, who gives the quest) take it back.
DELETE FROM creature_questender WHERE id = 57777 AND quest = 30118;
INSERT INTO creature_questender (id, quest) VALUES (57777, 30118);

-- Theramore's Fall (LFG 542 / 543 level 85, 566 / 567 level 90): its completion reward quest "Theramore" (31987, gives
-- Spoils of Theramore: one item level 384 epic, Everlasting faction firework) was not linked to the scenario.
-- First completion per character (31987 is not repeatable).
DELETE FROM lfg_dungeon_rewards WHERE dungeonId IN (542, 543, 566, 567);
INSERT INTO lfg_dungeon_rewards (dungeonId, maxLevel, firstQuestId, otherQuestId) VALUES
(542, 90, 31987, 0), (543, 90, 31987, 0), (566, 90, 31987, 0), (567, 90, 31987, 0);

-- Isle of Thunder lore achievements (8049 The Zandalari Prophecy, 8050 Rumbles of Thunder, 8051 Gods and Monsters) give
-- the book that starts the matching quest to Lorewalker Cho (32600 / 32601 / 32602, Kirin Tor Offensive / Sunreaver
-- reputation). The reward rows were missing, so the books and quests were unreachable. Sent by mail from Lorewalker Cho.
DELETE FROM achievement_reward WHERE entry IN (8049, 8050, 8051);
INSERT INTO achievement_reward (entry, title_A, title_H, item, spell, sender, subject, text) VALUES
(8049, 0, 0, 94197, 0, 61962, 'The Zandalari Prophecy', '$n,\n\nYou have pieced together the Zandalari prophecy from the stones of the Isle of Thunder. I have bound your notes into this book.\n\nBring it to me, so the Lorewalkers can keep this history alive.\n\n- Lorewalker Cho'),
(8050, 0, 0, 94198, 0, 61962, 'Rumbles of Thunder', '$n,\n\nYou have followed the story of the Thunder King across his island. I have bound your notes into this book.\n\nBring it to me, so the Lorewalkers can keep this history alive.\n\n- Lorewalker Cho'),
(8051, 0, 0, 94199, 0, 61962, 'Gods and Monsters', '$n,\n\nYou have uncovered the tale of the gods and monsters of the Isle of Thunder. I have bound your notes into this book.\n\nBring it to me, so the Lorewalkers can keep this history alive.\n\n- Lorewalker Cho');

-- "It Was Almost Alive" (30797, Kun-Lai Summit, Image of Lorewalker Cho chain): started by the Curious Text object
-- (211754), which was never spawned, so the rest of the chain (30798 - 30802, 30935) was blocked. Placed in the mogu
-- ruin at Kun-Lai 57.2 47.9 (TauriShoot / Wowhead), next to the other Curious Text of that ruin.
DELETE FROM gameobject WHERE guid = 4320001;
INSERT INTO gameobject (guid, id, map, zoneId, areaId, spawnMask, phaseMask, phaseId, phaseGroup, position_x, position_y, position_z, orientation, rotation0, rotation1, rotation2, rotation3, spawntimesecs, animprogress, state, ScriptName, VerifiedBuild) VALUES
(4320001, 211754, 870, 5841, 0, 1, 1, 0, 0, 3619.92, 1259.82, 749.45, 0, 0, 0, 0, 1, 120, 255, 1, '', 0);

-- "The Murksweats" (30268, Krasarang Wilds): its quest giver Anduin Wrynn (58609) was never spawned.
-- Krasarang 40.5 34.6 (TauriShoot).
DELETE FROM creature WHERE guid = 5340001;
INSERT INTO creature (guid, id, map, zoneId, areaId, spawnMask, phaseMask, phaseId, phaseGroup, modelid, equipment_id, position_x, position_y, position_z, orientation, spawntimesecs, spawntimesecs_max, wander_distance, currentwaypoint, curhealth, curmana, MovementType, npcflag, npcflag2, unit_flags, unit_flags2, dynamicflags, ScriptName, walk_mode, VerifiedBuild) VALUES
(5340001, 58609, 870, 6134, 0, 1, 1, 0, 0, 0, 0, -1193.10, 1050.10, 22.60, 2.83, 180, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, '', 0, 0);
