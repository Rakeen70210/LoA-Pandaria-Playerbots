-- Stock data has no such row.
DELETE FROM creature_questender WHERE id = 57777 AND quest = 30118;
DELETE FROM lfg_dungeon_rewards WHERE dungeonId IN (542, 543, 566, 567);
DELETE FROM achievement_reward WHERE entry IN (8049, 8050, 8051);
DELETE FROM gameobject WHERE guid = 4320001;
DELETE FROM creature WHERE guid = 5340001;
