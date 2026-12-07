-- Restore the MoP scenario reward caches (Cache of Treasures 89613, Greater Cache of Treasures 92813 / 98133).
-- The gear references only held cloaks, necks and rings, so the item level 476 epic sets (Mogubreaker, Stormshaper,
-- Yak Wool, Hozen-Stitched, Swashbuckling, Yaungolian, Brewfather, Lightning Rod, Firebinder, Brewcarrier) and the
-- item level 450/463 rare sets (Mogu-Wrought, Stormbrew, Scarshell, Forgotten, Hozen-Crafted, Danio-Scale,
-- Jinyu-Forged, Jinyu-Polished, ...) had no source. All pieces now roll at equal chance, and the caches select only
-- pieces that fit the looter's class and loot specialization (ITEM_FLAGS_CU_CHECK_PLAYER_SPEC = 0x20), as on retail:
-- "a randomly enchanted piece of level 90 equipment tailored to their class".

-- epic reference (476)
DELETE FROM reference_loot_template WHERE entry = 93048;
INSERT INTO reference_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount)
SELECT 93048, entry, 0, 'REGULAR', 1, 1, 1 FROM item_template
WHERE (entry BETWEEN 93048 AND 93123 AND class IN (2, 4) AND ItemLevel = 476) OR entry = 95050;

-- rare reference (450 / 463)
DELETE FROM reference_loot_template WHERE entry = 93131;
INSERT INTO reference_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount)
SELECT 93131, entry, 0, 'REGULAR', 1, 1, 1 FROM item_template
WHERE class IN (2, 4) AND Quality = 3 AND ItemLevel IN (450, 463)
  AND (entry BETWEEN 89435 AND 89511 OR entry BETWEEN 92814 AND 92889 OR entry BETWEEN 93125 AND 93145);

-- the 5.3 Greater Cache (98133) only gave Justice Points; give it the same gear chances as 92813
DELETE FROM item_loot_template WHERE entry = 98133 AND item IN (93048, 93131, 13335);
INSERT INTO item_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount) VALUES
(98133, 93048, 7.5, 'REGULAR', 1, -93048, 1),
(98133, 93131, 15, 'REGULAR', 0, -93131, 1);

INSERT INTO item_template_addon (Id, FlagsCu, MinMoneyLoot, MaxMoneyLoot) VALUES (98133, 32, 250000, 350000)
    ON DUPLICATE KEY UPDATE FlagsCu = FlagsCu | 32;
UPDATE item_template_addon SET FlagsCu = FlagsCu | 32 WHERE Id IN (89613, 92813);

-- Burden of Eternity: see spell_burden_of_eternity in zone_timeless_isle.cpp
DELETE FROM spell_script_names WHERE spell_id = 147343;
INSERT INTO spell_script_names (spell_id, ScriptName) VALUES (147343, 'spell_burden_of_eternity');
