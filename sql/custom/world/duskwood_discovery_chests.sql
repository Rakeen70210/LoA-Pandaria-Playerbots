-- Duskwood pilot only. Run with worldserver stopped, after backing up the affected rows.
-- Requires the discovery-chest core build and stock reward migration. Run without --force.
-- Keep the legacy quest IDs/rewarded rows as the per-character claim ledger. Do not
-- re-import the old discovery SQL; it would reattach quests and recreate custom gear.
USE world;
CREATE TEMPORARY TABLE pilot_discovery (
    entry INT UNSIGNED PRIMARY KEY,
    quest INT UNSIGNED NOT NULL UNIQUE
);
INSERT INTO pilot_discovery VALUES (600001,50001),(600002,50002),(600003,50003);
CREATE TEMPORARY TABLE pilot_assert (sentinel INT PRIMARY KEY);
INSERT INTO pilot_assert VALUES (1);

START TRANSACTION;
-- Abort on a missing, mismatched or already migrated object/reward, instead of partially converting.
INSERT INTO pilot_assert SELECT 1 WHERE (
    SELECT COUNT(*) FROM pilot_discovery p
    JOIN gameobject_template g ON g.entry=p.entry AND g.type=2 AND g.Data1=0
    JOIN gameobject_queststarter s ON s.id=p.entry AND s.quest=p.quest
    JOIN gameobject_questender e ON e.id=p.entry AND e.quest=p.quest
    JOIN quest_template q ON q.ID=p.quest AND q.RewardAmount1=1
    JOIN item_template i ON i.entry=q.RewardItem1 AND i.entry<140000 AND i.class IN (2,4)
) <> 3;
INSERT INTO pilot_assert SELECT 1 FROM pilot_discovery p
JOIN gameobject_loot_template l ON l.entry=p.entry LIMIT 1;
-- The pilot has no active legacy quests. If that changes, handle their removal in a
-- separate reviewed migration. Do not touch character_queststatus_rewarded.
INSERT INTO pilot_assert SELECT 1 FROM pilot_discovery p
JOIN characters.character_queststatus q ON q.quest=p.quest LIMIT 1;

INSERT INTO gameobject_loot_template (entry,item,ChanceOrQuestChance,lootmode,groupid,mincountOrRef,maxcount)
SELECT p.entry,q.RewardItem1,100,'REGULAR',0,1,1
FROM pilot_discovery p JOIN quest_template q ON q.ID=p.quest;
UPDATE gameobject_template g JOIN pilot_discovery p ON g.entry=p.entry
SET g.type=3, g.Data0=0, g.Data1=p.entry, g.Data2=0, g.Data3=0, g.Data6=0, g.Data8=0, g.Data15=0;
DELETE s FROM gameobject_queststarter s JOIN pilot_discovery p ON s.id=p.entry AND s.quest=p.quest;
DELETE e FROM gameobject_questender e JOIN pilot_discovery p ON e.id=p.entry AND e.quest=p.quest;
COMMIT;
DROP TEMPORARY TABLE pilot_assert, pilot_discovery;
