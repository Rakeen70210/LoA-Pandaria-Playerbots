-- Convert the 575 world discoveries (610001-610575, legacy quests 51001-51575) to personal chests.
-- Requires the discovery-chest core build (Player::GetDiscoveryClaimId covers 610001-610575).
-- Run with worldserver STOPPED and without --force. Rewarded quest rows are kept as the claim ledger.
-- Unfinished legacy quest rows are removed: those characters never claimed, so they can loot the chest.
USE world;
CREATE TEMPORARY TABLE world.wd_map (
    entry INT UNSIGNED PRIMARY KEY,
    quest INT UNSIGNED NOT NULL UNIQUE
);
INSERT INTO world.wd_map SELECT entry, entry - 559000 FROM world.gameobject_template
WHERE entry BETWEEN 610001 AND 610575;
CREATE TEMPORARY TABLE world.wd_assert (sentinel INT PRIMARY KEY);
INSERT INTO world.wd_assert VALUES (1);

START TRANSACTION;
-- Abort (duplicate key) unless all 575 are intact, unmigrated quest caches with one stock gear reward.
INSERT INTO world.wd_assert SELECT 1 WHERE (
    SELECT COUNT(*) FROM world.wd_map p
    JOIN world.gameobject_template g ON g.entry=p.entry AND g.type=2 AND g.Data1=0
    JOIN world.gameobject_queststarter s ON s.id=p.entry AND s.quest=p.quest
    JOIN world.gameobject_questender e ON e.id=p.entry AND e.quest=p.quest
    JOIN world.quest_template q ON q.ID=p.quest AND q.RewardAmount1=1
    JOIN world.item_template i ON i.entry=q.RewardItem1 AND i.entry<140000 AND i.class IN (2,4)
) <> 575;
INSERT INTO world.wd_assert SELECT 1 FROM world.wd_map p
JOIN world.gameobject_loot_template l ON l.entry=p.entry LIMIT 1;

INSERT INTO world.gameobject_loot_template (entry,item,ChanceOrQuestChance,lootmode,groupid,mincountOrRef,maxcount)
SELECT p.entry,q.RewardItem1,100,'REGULAR',0,1,1
FROM world.wd_map p JOIN world.quest_template q ON q.ID=p.quest;
UPDATE world.gameobject_template g JOIN world.wd_map p ON g.entry=p.entry
SET g.type=3, g.Data0=0, g.Data1=p.entry, g.Data2=0, g.Data3=0, g.Data6=0, g.Data8=0, g.Data15=0;
DELETE s FROM world.gameobject_queststarter s JOIN world.wd_map p ON s.id=p.entry AND s.quest=p.quest;
DELETE e FROM world.gameobject_questender e JOIN world.wd_map p ON e.id=p.entry AND e.quest=p.quest;
DELETE c FROM characters.character_queststatus c JOIN world.wd_map p ON c.quest=p.quest;
COMMIT;
DROP TEMPORARY TABLE world.wd_assert, world.wd_map;
