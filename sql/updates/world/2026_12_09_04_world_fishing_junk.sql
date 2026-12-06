-- Low-skill fishing catches junk (upstream LoA #512, adapted): junk rows only drop on a failed skill roll,
-- every other fishing row only on a normal catch (bobber loot is filled with the REGULAR mask).
ALTER TABLE `fishing_loot_template` MODIFY `lootmode` SET('REGULAR','DUNGEON_NORMAL','DUNGEON_HEROIC','RAID_10MAN_NORMAL','RAID_25MAN_NORMAL','RAID_10MAN_HEROIC','RAID_25MAN_HEROIC','RAID_25MAN_LFR','DUNGEON_CHALLENGE','RAID_40MAN','UNUSED','SCENARIO_HEROIC','SCENARIO_NORMAL','UNUSED2','RAID_1025MAN_FLEX','JUNK_FISH') CHARACTER SET utf8mb3 COLLATE utf8mb3_general_ci NOT NULL DEFAULT '';
UPDATE `fishing_loot_template` SET `lootmode` = 'JUNK_FISH' WHERE `lootmode` = '' AND `item` IN (45188,45189,45190,45191,45194,45195,45196,45197,45198,45199,45200,45201,45202);
UPDATE `fishing_loot_template` SET `lootmode` = 'REGULAR' WHERE `lootmode` = '';
