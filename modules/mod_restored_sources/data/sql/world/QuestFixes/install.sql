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
