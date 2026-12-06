-- Low-skill fishing junk: a junk catch yields exactly one junk item. The junk rows rolled independently at
-- ~1-2% each (upstream LoA ships the same data), so most junk catches came up empty; put them in their own
-- equal-chance group (no other fishing row uses group 2).
UPDATE `fishing_loot_template` SET `groupid` = 2, `ChanceOrQuestChance` = 0 WHERE `lootmode` = 'JUNK_FISH';
