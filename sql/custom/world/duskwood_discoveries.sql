-- Optional content for the LoA MoP world DB. Import once with a batch client
-- (without --force). Plain INSERTs intentionally fail on reserved-ID collisions.
-- Each quest starts and ends at the same permanent footlocker; no repeat flag.
CREATE TEMPORARY TABLE finds (
    n INT PRIMARY KEY, source_item INT, title VARCHAR(100), cache_name VARCHAR(100),
    clue VARCHAR(255), quality INT, area INT, x FLOAT, y FLOAT, z FLOAT
);
INSERT INTO finds VALUES
(1,2035,'Watchman''s Notched Blade','Abandoned Watch Locker','A whetstone rests beside a notched blade. Someone kept the edge sharp long after the watch stopped coming.',2,42,-10733.5,-1118.72,27.6836),
(2,10413,'Gravekeeper''s Grips','Gravekeeper''s Tool Chest','Under a coil of muddy rope lies a pair of thick leather gloves. The fingertips are stained with grave soil.',3,94,-10720.1,254.33,43.2765),
(3,12997,'The Last Watch','Dust-Caked Shield Case','Inside the case, a shield still bears the crescent of the Night Watch. Scratched into the rim: Until the last light.',4,241,-10929.8,-943.108,76.8906);
CREATE TEMPORARY TABLE gear LIKE item_template;
START TRANSACTION;
INSERT INTO gear SELECT i.* FROM item_template i JOIN finds f ON f.source_item=i.entry;
UPDATE gear i JOIN finds f ON i.entry=f.source_item
SET i.entry=140000+f.n, i.name=f.title, i.Quality=f.quality, i.Bonding=1, i.ItemSet=0,
    i.MaxCount=1, i.description=f.clue, i.VerifiedBuild=0;
INSERT INTO item_template SELECT * FROM gear;
INSERT INTO quest_template (ID,QuestLevel,MinLevel,QuestSortID,LogTitle,LogDescription,QuestDescription,
    QuestCompletionLog,RewardItem1,RewardAmount1)
SELECT 50000+n,20,1,10,title,'Examine the contents of the case.',clue,'Claim your discovery.',140000+n,1 FROM finds;
INSERT INTO gameobject_template (entry,type,displayId,name,data0,data1,data6)
SELECT 600000+n,2,8,cache_name,0,0,0 FROM finds;
-- Positions are two yards beside existing ground-level crate/chest spawns
-- 4831 (Darkshire), 8639 (Raven Hill), 1606 (Rotting Orchard), respectively.
INSERT INTO gameobject (id,map,zoneId,areaId,spawnMask,phaseMask,position_x,position_y,position_z,
    orientation,rotation3,spawntimesecs,animprogress,state)
SELECT 600000+n,0,10,area,1,1,x,y,z,0,1,300,255,1 FROM finds;
INSERT INTO gameobject_queststarter (id,quest) SELECT 600000+n,50000+n FROM finds;
INSERT INTO gameobject_questender (id,quest) SELECT 600000+n,50000+n FROM finds;
COMMIT;
DROP TEMPORARY TABLE gear, finds;
