-- Vendors whose stock exists in this database but who were never spawned.
-- Whizzig <Merchant of Time> (73293): Timeless Isle pet vendor - "Dapper Gentleman" / "Little Princess" / "Dread
--   Pirate" costumes, Big Pink Bow, Magical Pet Biscuit, Technique: Glyph of Shifted Appearances (Timeless Coins).
--   Timeless Isle 35.0 52.4 (Wowhead), next to Slimy.
-- Merchant Tantan <Supplies> (59341): Golden Lotus supplies vendor (Fresh Mangos, Fresh Strawberries, ...).
--   Vale of Eternal Blossoms 20.3 76.5 (TauriShoot), next to Zen Master Lao.
DELETE FROM creature WHERE guid IN (5340002, 5340003);
INSERT INTO creature (guid, id, map, zoneId, areaId, spawnMask, phaseMask, phaseId, phaseGroup, modelid, equipment_id, position_x, position_y, position_z, orientation, spawntimesecs, spawntimesecs_max, wander_distance, currentwaypoint, curhealth, curmana, MovementType, npcflag, npcflag2, unit_flags, unit_flags2, dynamicflags, ScriptName, walk_mode, VerifiedBuild) VALUES
(5340002, 73293, 870, 6757, 0, 1, 1, 0, 0, 0, 0, -605.07, -4923.33, 2.20, 0.47, 180, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, '', 0, 0),
(5340003, 59341, 870, 5840, 0, 1, 1, 0, 0, 0, 0, 654.20, 1963.80, 327.35, 0.79, 180, 180, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, '', 0, 0);
