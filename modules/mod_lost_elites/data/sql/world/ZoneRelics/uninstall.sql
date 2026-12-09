DELETE FROM reference_loot_template WHERE entry BETWEEN 640001 AND 641000;
DELETE FROM creature_loot_template WHERE item BETWEEN 640001 AND 641000 AND mincountOrRef < 0;
