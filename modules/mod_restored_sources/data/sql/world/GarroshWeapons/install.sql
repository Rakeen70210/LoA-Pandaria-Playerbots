-- ---------------------------------------------------------------- Garrosh Hellscream: his 11 "Hellscream's" weapons
-- (Encounter Journal, Normal 104399-104409 / Heroic 105683-105693) were missing from his loot; all pieces now share
-- the drop at equal chance.
UPDATE reference_loot_template SET ChanceOrQuestChance = 0 WHERE entry IN (103901, 104651);
DELETE FROM reference_loot_template WHERE (entry = 103901 AND item BETWEEN 104399 AND 104409)
                                       OR (entry = 104651 AND item BETWEEN 105683 AND 105693);
INSERT INTO reference_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount)
SELECT 103901, entry, 0, '', 1, 1, 1 FROM item_template WHERE entry BETWEEN 104399 AND 104409;
INSERT INTO reference_loot_template (entry, item, ChanceOrQuestChance, lootmode, groupid, mincountOrRef, maxcount)
SELECT 104651, entry, 0, '', 1, 1, 1 FROM item_template WHERE entry BETWEEN 105683 AND 105693;
