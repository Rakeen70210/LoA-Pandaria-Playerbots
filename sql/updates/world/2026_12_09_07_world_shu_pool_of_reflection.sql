-- A New Friend (29679): enable Shu at the Pool of Reflection so his water-spout script can run.
UPDATE `creature`
SET `spawnMask` = `spawnMask` | 1
WHERE `guid` = 563567 AND `id` = 55212 AND `map` = 860;
