-- Restore MoP 5.4.8 sources for mounts, battle pets and boss loot that exist in the item data but had no source here.
-- Sources: Wowpedia / Warcraft Wiki / Wowhead (MoP Classic), and the client Encounter Journal (JournalEncounterItem).
-- Drop chances are raised well above retail (boss mounts / pets 50%, Darkmoon Eye 25%): solo server, no grinding.

-- ---------------------------------------------------------------- achievement rewards (mount / pet learned directly,
-- like the existing rows for Glory of the Thundering Raider, Going to Need More Leashes, ...)
DELETE FROM achievement_reward WHERE entry IN (6927, 6932, 6582, 8300, 6402, 7521);
INSERT INTO achievement_reward (entry, title_A, title_H, item, spell, sender) VALUES
(6927, 0, 0, 0, -127156, 0),  -- Glory of the Pandaria Hero: Crimson Cloud Serpent
(6932, 0, 0, 0, -127161, 0),  -- Glory of the Pandaria Raider: Heavenly Crimson Cloud Serpent
(6582, 0, 0, 0, -127815, 0),  -- Pro Pet Mob: Singing Cricket
(8300, 0, 0, 0, -138287, 0),  -- Brutal Pet Brawler: Stunted Direhorn
(6402, 0, 0, 0, -126247, 0),  -- Ling-Ting's Herbal Journey: Hopling
(7521, 0, 0, 0, -130726, 0);  -- Time to Open a Pet Store: Jade Tentacle

-- ---------------------------------------------------------------- world boss mounts
DELETE FROM creature_loot_template WHERE (entry = 60491 AND item = 87771) OR (entry = 62346 AND item = 89783);
INSERT INTO creature_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
(60491, 87771, 50, 'REGULAR', 0, 1, 1),  -- Sha of Anger: Reins of the Heavenly Onyx Cloud Serpent
(62346, 89783, 50, 'REGULAR', 0, 1, 1);  -- Galleon: Son of Galleon's Saddle

-- ---------------------------------------------------------------- Throne of Thunder pets (Normal / Heroic)
DELETE FROM creature_loot_template WHERE (entry = 69132 AND item = 94125) OR (entry = 69017 AND item = 97960);
INSERT INTO creature_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
-- Living Sandling: Sand Elementals before the Council (not spawned here) and the Council itself (retail ~1 in 25)
(69132, 94125, 50, 'RAID_10MAN_NORMAL', 0, 1, 1), (69132, 94125, 50, 'RAID_25MAN_NORMAL', 0, 1, 1),
(69132, 94125, 50, 'RAID_10MAN_HEROIC', 0, 1, 1), (69132, 94125, 50, 'RAID_25MAN_HEROIC', 0, 1, 1),
-- Dark Quivering Blob: Primordius (retail ~1 in 83)
(69017, 97960, 50, 'RAID_10MAN_NORMAL', 0, 1, 1), (69017, 97960, 50, 'RAID_25MAN_NORMAL', 0, 1, 1),
(69017, 97960, 50, 'RAID_10MAN_HEROIC', 0, 1, 1), (69017, 97960, 50, 'RAID_25MAN_HEROIC', 0, 1, 1);
-- Raid Finder: the Council's personal loot
INSERT IGNORE INTO personal_loot_item (entry, item) VALUES (69135, 94125);

-- ---------------------------------------------------------------- Darkmoon Pet Supplies (Jeremy Feasel's daily)
DELETE FROM item_loot_template WHERE entry = 91086 AND item = 91040;
INSERT INTO item_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
(91086, 91040, 25, 'REGULAR', 0, 1, 1);  -- Darkmoon Eye (retail ~1 in 56)

-- ---------------------------------------------------------------- Jade Crane Chick: battle pet trainers, Pandaren only, 50s
DELETE FROM npc_vendor WHERE entry IN (63596, 63626) AND item = 88148;
INSERT INTO npc_vendor (entry, slot, item, maxcount, incrtime, ExtendedCost, type) VALUES
(63596, 1, 88148, 0, 0, 0, 1), (63626, 1, 88148, 0, 0, 0, 1);
DELETE FROM conditions WHERE SourceTypeOrReferenceId = 23 AND SourceGroup IN (63596, 63626) AND SourceEntry = 88148;
INSERT INTO conditions (SourceTypeOrReferenceId, SourceGroup, SourceEntry, SourceId, ElseGroup, ConditionTypeOrReference,
                        ConditionTarget, ConditionValue1, ConditionValue2, ConditionValue3, Comment) VALUES
(23, 63596, 88148, 0, 0, 16, 0, 50331648, 0, 0, 'Audrey Burnhep - Jade Crane Chick - Pandaren only'),
(23, 63626, 88148, 0, 0, 16, 0, 50331648, 0, 0, 'Varzok - Jade Crane Chick - Pandaren only');

-- ---------------------------------------------------------------- Dragon Soul mounts
-- Experiment 12-B: Ultraxion (all sizes / difficulties); Life-Binder's Handmaiden: Madness of Deathwing heroic
DELETE FROM creature_loot_template WHERE entry = 55294 AND item = 78919;
INSERT INTO creature_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
(55294, 78919, 50, 'RAID_10MAN_NORMAL', 0, 1, 1), (55294, 78919, 50, 'RAID_25MAN_NORMAL', 0, 1, 1),
(55294, 78919, 50, 'RAID_10MAN_HEROIC', 0, 1, 1), (55294, 78919, 50, 'RAID_25MAN_HEROIC', 0, 1, 1);
DELETE FROM gameobject_loot_template WHERE entry IN (210219, 210220) AND item = 77069;
INSERT INTO gameobject_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
(210219, 77069, 50, '', 0, 1, 1), (210220, 77069, 50, '', 0, 1, 1);

-- ---------------------------------------------------------------- Mysterious Egg (Proto-Drake Whelp, Cobra Hatchling,
-- White Tickbird Hatchling): Geen, Oracles quartermaster, Honored
DELETE FROM npc_vendor WHERE entry = 31910 AND item = 39883;
INSERT INTO npc_vendor (entry, slot, item, maxcount, incrtime, ExtendedCost, type) VALUES (31910, 0, 39883, 0, 0, 0, 1);
DELETE FROM conditions WHERE SourceTypeOrReferenceId = 23 AND SourceGroup = 31910 AND SourceEntry = 39883;
INSERT INTO conditions (SourceTypeOrReferenceId, SourceGroup, SourceEntry, SourceId, ElseGroup, ConditionTypeOrReference,
                        ConditionTarget, ConditionValue1, ConditionValue2, ConditionValue3, Comment) VALUES
(23, 31910, 39883, 0, 0, 5, 0, 1105, 224, 0, 'Geen - Mysterious Egg - Oracles Honored+');
