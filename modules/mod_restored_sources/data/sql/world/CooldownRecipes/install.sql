-- The 5.4 profession daily-cooldown recipes were "found on creatures in Pandaria" (patch 5.4 notes), but nothing dropped
-- them here, so the 145 Crafted Malevolent Gladiator's pieces and 18 item level 553 crafted belts / legs they discover
-- (skill_discovery_template, reqSpell 143011 / 142976 / 143255) were unobtainable.
-- World drop from any non-boss creature level 85-92 on a Pandaria map, 25% (+20% for elites). Rolled per looter and only
-- shown to someone with the profession at 600 who does not know the cooldown yet (Loot::FillQuestLoot), so the high
-- chance never floods anyone else's loot.
DELETE FROM world_drop_loot_template WHERE item IN (100863, 100864, 100865);
INSERT INTO world_drop_loot_template (item, chance, expansion, level_min, level_max, `group`, info) VALUES
(100863, 25, 4, 85, 92, 0, 'mod_restored_sources: Pattern: Celestial Cloth and Its Uses'),
(100864, 25, 4, 85, 92, 0, 'mod_restored_sources: Pattern: Hardened Magnificent Hide and Its Uses'),
(100865, 25, 4, 85, 92, 0, 'mod_restored_sources: Plans: Balanced Trillium Ingot and Its Uses');
