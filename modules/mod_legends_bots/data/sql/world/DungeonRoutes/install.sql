-- Dungeon Clear routes (mod_legends_bots, LegendsBots.DungeonRoutes).
-- The module owns these tables: this file drops and recreates them with the routes
-- accepted on staging. Rows edited by hand are lost when this file changes; put
-- tested routes here. The server checks every route when it loads them (startup and
-- .reload config) and refuses a broken route with a log line.
--
-- legends_dungeon_route    one route per map and difficulty; enabled = 0 hides it. On a
--                          shared map each wing is its own route with a `wing` name; a
--                          run takes the wing nearest to where the party stands.
--                          partial = 1: the route stops before the dungeon's last boss
--                          (an event it cannot run yet), so it ends "finished", never
--                          "dungeon complete".
-- legends_dungeon_segment  the route in order (segment 0, 1, 2...). kind 'path': a
--                          navmesh walk through `corridor` yards of pulls along its
--                          points. kind 'boss': `boss` is pulled from the tank spot
--                          (tank_*) within `pull_range`, the party waits at party_*,
--                          and instance data `encounter_data` reads DONE once it dies
--                          (0 where the instance script keeps no such data: the boss's
--                          death is enough).
--                          `min_pull` (path): the closest the tank may stand to a pack
--                          before pulling it, where the route only reaches it close up;
--                          0 keeps the planner's 19 yards. `clear` (path) = 1: every
--                          listed unit must die before the route goes on (an event needs
--                          them, like the Deadmines' Defias Watchers); nothing is left
--                          alone. `hold` (path) = 1: the tank holds its ground in this
--                          section, as on the routes in LegendsBots.DungeonClear.HoldPullSpot
--                          (crowded ground such as the Deadmines' Ironclad Cove dock).
--                          A route whose last segment is
--                          a boss runs the whole dungeon ("dungeon complete"); interact
--                          and wait segments may follow that boss (an exit door).
--                          kind 'interact': the tank uses game object `object` (a door,
--                          button or goober without a lock, spawned within 10 yards of
--                          tank_*) while the party waits at party_*, then waits until
--                          `door` is open and instance data `encounter_data` reads
--                          `wait_value` (where given), else until the object leaves its
--                          spawned state. kind 'wait': holds (at tank_*/party_* where
--                          given, else where the last segment ended) until door `door`
--                          is open, instance data `encounter_data` reads `wait_value`
--                          (3 = DONE) and creature `boss` can be attacked (or is dead),
--                          whichever are given. Both pause after `timeout` seconds
--                          (0 = 60). kind 'drop': a step down the navmesh does not join;
--                          the party gathers at tank_* (the top) and the bots step off
--                          straight to party_* (the landing, 1-12 yards lower and at most
--                          15 yards away).
-- legends_dungeon_point    the points of a path segment, in order (point 0, 1, 2...).
-- legends_dungeon_unit     creature entries a segment pulls (role 'pull') or must
--                          never pull and keeps well clear of (role 'avoid').
DROP TABLE IF EXISTS `legends_dungeon_unit`;
DROP TABLE IF EXISTS `legends_dungeon_point`;
DROP TABLE IF EXISTS `legends_dungeon_segment`;
DROP TABLE IF EXISTS `legends_dungeon_route`;

CREATE TABLE `legends_dungeon_route` (
    `id` INT UNSIGNED NOT NULL,
    `map` INT UNSIGNED NOT NULL,
    `difficulty` INT UNSIGNED NOT NULL,
    `name` VARCHAR(120) NOT NULL,
    `min_level` INT UNSIGNED NOT NULL,
    `enabled` INT UNSIGNED NOT NULL DEFAULT 1,
    `wing` VARCHAR(60) NOT NULL DEFAULT '',
    `partial` INT UNSIGNED NOT NULL DEFAULT 0,
    `comment` VARCHAR(255) NOT NULL DEFAULT '',
    PRIMARY KEY (`id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE `legends_dungeon_segment` (
    `route` INT UNSIGNED NOT NULL,
    `segment` INT UNSIGNED NOT NULL,
    `name` VARCHAR(120) NOT NULL,
    `kind` VARCHAR(16) NOT NULL,
    `corridor` FLOAT NOT NULL DEFAULT 0,
    `boss` INT UNSIGNED NOT NULL DEFAULT 0,
    `tank_x` FLOAT NOT NULL DEFAULT 0,
    `tank_y` FLOAT NOT NULL DEFAULT 0,
    `tank_z` FLOAT NOT NULL DEFAULT 0,
    `party_x` FLOAT NOT NULL DEFAULT 0,
    `party_y` FLOAT NOT NULL DEFAULT 0,
    `party_z` FLOAT NOT NULL DEFAULT 0,
    `pull_range` FLOAT NOT NULL DEFAULT 0,
    `encounter_data` INT UNSIGNED NOT NULL DEFAULT 0,
    `min_pull` FLOAT NOT NULL DEFAULT 0,
    `object` INT UNSIGNED NOT NULL DEFAULT 0,
    `door` INT UNSIGNED NOT NULL DEFAULT 0,
    `wait_value` INT UNSIGNED NOT NULL DEFAULT 3,
    `timeout` INT UNSIGNED NOT NULL DEFAULT 0,
    `clear` INT UNSIGNED NOT NULL DEFAULT 0,
    `hold` INT UNSIGNED NOT NULL DEFAULT 0,
    PRIMARY KEY (`route`, `segment`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE `legends_dungeon_point` (
    `route` INT UNSIGNED NOT NULL,
    `segment` INT UNSIGNED NOT NULL,
    `point` INT UNSIGNED NOT NULL,
    `x` FLOAT NOT NULL,
    `y` FLOAT NOT NULL,
    `z` FLOAT NOT NULL,
    PRIMARY KEY (`route`, `segment`, `point`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE `legends_dungeon_unit` (
    `route` INT UNSIGNED NOT NULL,
    `segment` INT UNSIGNED NOT NULL,
    `entry` INT UNSIGNED NOT NULL,
    `role` VARCHAR(8) NOT NULL,
    PRIMARY KEY (`route`, `segment`, `entry`, `role`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Utgarde Keep (Normal), the whole dungeon: entrance to Ingvar the Plunderer.
-- Source: contrib/playerbots/dungeon-routes/574-1-utgarde-keep.json, drafted with
-- contrib/playerbots/dungeon_route_tool.py. Whole route from the entrance: staging runs
-- p0r8 and p0r10 (dungeon complete, 34 and 37 pulls, no deaths).
INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES
(1, 574, 1, 'Utgarde Keep (Normal)', 68, 1);
INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`) VALUES
(1, 0, 'the entrance and first smithing room', 'path', 32, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 1, 'the forge corridor', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 2, 'the proto-drake hall', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 3, 'Prince Keleseth', 'boss', 0, 23953, 222, 200.5, 41.14, 236, 208.9, 41.68, 29, 2, 0),
(1, 4, 'Prince Keleseth\'s room', 'path', 30, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 5, 'the ghoul tunnel', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 6, 'the ghoul den', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 7, 'the guard hall', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 8, 'the ramp to the high hall', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 9, 'the high walk', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 10, 'Skarvald the Constructor and Dalronn the Controller', 'boss', 0, 24200, 84, -27.5, 118.8, 66, -23.7, 118.8, 29, 5, 0),
(1, 11, 'the stairs to the terraces', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 12, 'the terrace ramp', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 13, 'the upper terrace', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 14, 'the drake roost', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 15, 'the bridge', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 16, 'Ingvar the Plunderer', 'boss', 0, 23954, 230.6, -310.3, 180.5, 222.6, -295, 180.5, 29, 7, 0);
INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES
(1, 0, 0, 157.878, -84.7025, 12.5537),
(1, 0, 1, 213.882, -70.958, 24.679),
(1, 0, 2, 268.509, -54.45, 24.679),
(1, 1, 0, 268.51, -54.45, 24.68),
(1, 1, 1, 290.02, -47.01, 24.68),
(1, 1, 2, 298.67, -42.67, 24.68),
(1, 1, 3, 320, -21.33, 22.75),
(1, 1, 4, 341.33, 0, 24.52),
(1, 1, 5, 346.17, 1.05, 24.68),
(1, 1, 6, 369.6, 53.6, 24.68),
(1, 1, 7, 370.13, 54.93, 24.68),
(1, 1, 8, 371.2, 61.6, 24.9),
(1, 1, 9, 374.67, 89.6, 30.74),
(1, 2, 0, 374.67, 89.6, 30.74),
(1, 2, 1, 372.8, 96.27, 30.74),
(1, 2, 2, 372.27, 97.07, 30.75),
(1, 2, 3, 340.51, 101.35, 30.76),
(1, 2, 4, 353.07, 121.87, 30.72),
(1, 2, 5, 353.87, 126.13, 30.74),
(1, 2, 6, 354.97, 154.04, 30.75),
(1, 2, 7, 340, 161.6, 30.78),
(1, 2, 8, 313.37, 169.89, 32.34),
(1, 2, 9, 306.13, 183.2, 30.78),
(1, 2, 10, 305.87, 184.53, 30.78),
(1, 2, 11, 308.53, 192, 30.81),
(1, 2, 12, 320, 213.33, 30.8),
(1, 2, 13, 322.93, 214.93, 30.8),
(1, 2, 14, 329.87, 221.07, 30.78),
(1, 2, 15, 329.87, 223.73, 30.78),
(1, 2, 16, 326.93, 233.07, 30.74),
(1, 2, 17, 320, 234.67, 30.75),
(1, 2, 18, 317.33, 235.47, 30.75),
(1, 2, 19, 312, 236.8, 30.75),
(1, 2, 20, 310.4, 237.07, 30.74),
(1, 2, 21, 274.93, 230.13, 42.66),
(1, 2, 22, 267.2, 227.47, 42.87),
(1, 2, 23, 240, 211.26, 41.83),
(1, 4, 0, 240, 211.26, 41.83),
(1, 4, 1, 213.81, 195.63, 40.82),
(1, 4, 2, 208, 211.5, 42.3),
(1, 5, 0, 208, 211.5, 42.3),
(1, 5, 1, 180.6, 240.6, 42.3),
(1, 5, 2, 157, 273, 42.9),
(1, 5, 3, 74, 252, 42.9),
(1, 6, 0, 74, 252, 42.9),
(1, 6, 1, 93.3, 221.6, 49.4),
(1, 6, 2, 84.5, 172.7, 49.5),
(1, 6, 3, 96.4, 134.6, 65.5),
(1, 7, 0, 96.4, 134.6, 65.5),
(1, 7, 1, 117, 76, 65.7),
(1, 7, 2, 102.9, 60.5, 65.7),
(1, 8, 0, 102.9, 60.5, 65.7),
(1, 8, 1, 91.6, 98.7, 87.3),
(1, 8, 2, 107, 111.2, 87.3),
(1, 8, 3, 125.7, 75.9, 109),
(1, 8, 4, 132.2, 63.5, 109),
(1, 8, 5, 102, 47, 109),
(1, 9, 0, 102, 47, 109),
(1, 9, 1, 60, 35, 115),
(1, 9, 2, 41.2, 20.4, 115),
(1, 9, 3, 48, -20, 118.8),
(1, 9, 4, 70, -24.5, 118.8),
(1, 11, 0, 70, -24.5, 118.8),
(1, 11, 1, 110, -33, 119),
(1, 11, 2, 152.2, -20.5, 135),
(1, 11, 3, 220.9, 1, 135.2),
(1, 12, 0, 220.9, 1, 135.2),
(1, 12, 1, 180.5, -17.3, 156.8),
(1, 12, 2, 183.8, -7.6, 157.9),
(1, 13, 0, 183.8, -7.6, 157.9),
(1, 13, 1, 206.3, 0.4, 174.2),
(1, 13, 2, 214.1, 1.5, 178.4),
(1, 13, 3, 226, 3.1, 178.5),
(1, 13, 4, 229, -14, 178.5),
(1, 13, 5, 238.5, -26.5, 178.5),
(1, 14, 0, 238.5, -26.5, 178.5),
(1, 14, 1, 263, -100, 190.4),
(1, 14, 2, 238, -165, 190.4),
(1, 15, 0, 238, -165, 190.4),
(1, 15, 1, 171.1, -177.7, 180.5),
(1, 15, 2, 168.4, -189.4, 180.5),
(1, 15, 3, 204.8, -260.6, 180.5);
INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES
(1, 0, 23961, 'pull'),
(1, 0, 24078, 'pull'),
(1, 0, 24079, 'pull'),
(1, 0, 24080, 'pull'),
(1, 0, 24137, 'pull'),
(1, 1, 24078, 'pull'),
(1, 1, 24079, 'pull'),
(1, 1, 24080, 'pull'),
(1, 2, 23956, 'pull'),
(1, 2, 23960, 'pull'),
(1, 2, 23961, 'pull'),
(1, 2, 24082, 'pull'),
(1, 2, 24083, 'pull'),
(1, 2, 24084, 'pull'),
(1, 2, 24085, 'pull'),
(1, 2, 24849, 'pull'),
(1, 2, 23953, 'avoid'),
(1, 4, 23956, 'pull'),
(1, 4, 23960, 'pull'),
(1, 4, 23961, 'pull'),
(1, 4, 23953, 'avoid'),
(1, 5, 23956, 'pull'),
(1, 5, 23960, 'pull'),
(1, 5, 23961, 'pull'),
(1, 5, 24084, 'pull'),
(1, 5, 24085, 'pull'),
(1, 5, 23953, 'avoid'),
(1, 6, 24084, 'pull'),
(1, 6, 24085, 'pull'),
(1, 6, 28419, 'pull'),
(1, 7, 23956, 'pull'),
(1, 7, 23960, 'pull'),
(1, 7, 23961, 'pull'),
(1, 7, 24085, 'pull'),
(1, 7, 29735, 'pull'),
(1, 8, 23956, 'pull'),
(1, 8, 23960, 'pull'),
(1, 8, 23961, 'pull'),
(1, 8, 29735, 'pull'),
(1, 9, 23956, 'pull'),
(1, 9, 23960, 'pull'),
(1, 9, 23961, 'pull'),
(1, 9, 24084, 'pull'),
(1, 9, 28419, 'pull'),
(1, 9, 29735, 'pull'),
(1, 11, 23960, 'pull'),
(1, 11, 24069, 'pull'),
(1, 11, 24071, 'pull'),
(1, 11, 24084, 'pull'),
(1, 11, 28419, 'pull'),
(1, 11, 24200, 'avoid'),
(1, 12, 23960, 'pull'),
(1, 12, 24069, 'pull'),
(1, 12, 24071, 'pull'),
(1, 13, 24069, 'pull'),
(1, 13, 24071, 'pull'),
(1, 13, 28410, 'pull'),
(1, 13, 29735, 'pull'),
(1, 14, 24069, 'pull'),
(1, 14, 24071, 'pull'),
(1, 14, 24083, 'pull'),
(1, 14, 28410, 'pull'),
(1, 14, 29735, 'pull'),
(1, 15, 24069, 'pull'),
(1, 15, 24071, 'pull'),
(1, 15, 24083, 'pull'),
(1, 15, 29735, 'pull');

-- Ragefire Chasm (Normal), the whole dungeon: entrance to Lava Guard Gordoth. Shipped
-- switched off: add 389:1 to LegendsBots.DungeonClear.Routes to run it.
-- Source: contrib/playerbots/dungeon-routes/389-1-ragefire-chasm.json, drafted with
-- contrib/playerbots/dungeon_route_tool.py. Staging runs p0r20 and p0r33: level-16 party
-- in quest gear, dungeon complete, 12 pulls, 13 and 7 unplanned fights, no deaths.
INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES
(2, 389, 1, 'Ragefire Chasm (Normal)', 15, 1);
INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`) VALUES
(2, 0, 'the hound tunnel', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(2, 1, 'Adarogg', 'boss', 0, 61408, -258, -47.8, -61, -232, -42, -56, 29, 0, 0),
(2, 2, 'the climb to the shaman', 'path', 24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(2, 3, 'Dark Shaman Koranthal', 'boss', 0, 61412, -117, 50, -18.6, -118, 32, -18, 29, 0, 0),
(2, 4, 'the lava cavern', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(2, 5, 'the north shore', 'path', 24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(2, 6, 'Slagmaw', 'boss', 0, 61463, -235, 190, -24.4, -245, 202, -25, 29, 0, 0),
(2, 7, 'the way to the lava guard', 'path', 24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(2, 8, 'Lava Guard Gordoth', 'boss', 0, 61528, -334, 204, -20, -314, 216, -22, 29, 0, 0);
INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES
(2, 0, 0, 0.8, -8.2, -15.5),
(2, 0, 1, -8.1, -30.3, -20.2),
(2, 0, 2, -40.4, -25.1, -21.6),
(2, 0, 3, -88.1, -30.2, -23.1),
(2, 0, 4, -136, -33.3, -33),
(2, 0, 5, -172, -35, -42),
(2, 0, 6, -208, -39, -51),
(2, 0, 7, -232, -42, -56),
(2, 2, 0, -258, -47.8, -61),
(2, 2, 1, -297, -34, -61),
(2, 2, 2, -300, -10, -52),
(2, 2, 3, -285, 6, -46),
(2, 2, 4, -250, 11, -50),
(2, 2, 5, -214, 17, -38),
(2, 2, 6, -190, 22, -31),
(2, 2, 7, -168, 16, -29),
(2, 2, 8, -144, 14, -21),
(2, 2, 9, -121, 20, -19),
(2, 2, 10, -118, 32, -18),
(2, 4, 0, -117, 50, -18.6),
(2, 4, 1, -117, 68, -21),
(2, 4, 2, -139, 81, -21),
(2, 4, 3, -150, 85, -21),
(2, 4, 4, -158, 79, -21),
(2, 4, 5, -182, 84, -22),
(2, 4, 6, -201, 98, -26),
(2, 4, 7, -241, 95, -22),
(2, 4, 8, -281, 99, -25),
(2, 4, 9, -304, 128, -25),
(2, 4, 10, -296, 150, -25),
(2, 4, 11, -297, 184, -23),
(2, 5, 0, -297, 184, -23),
(2, 5, 1, -291, 189, -24),
(2, 5, 2, -272, 204, -25),
(2, 5, 3, -256, 204, -20),
(2, 5, 4, -241, 200, -25),
(2, 7, 0, -245, 202, -25),
(2, 7, 1, -263, 206, -21),
(2, 7, 2, -286, 210, -25),
(2, 7, 3, -310, 214, -25),
(2, 7, 4, -317, 214, -21),
(2, 7, 5, -326, 212, -20);
INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES
(2, 0, 61657, 'pull'),
(2, 0, 61658, 'pull'),
(2, 0, 61666, 'pull'),
(2, 2, 61658, 'pull'),
(2, 2, 61666, 'pull'),
(2, 2, 61672, 'pull'),
(2, 2, 61678, 'pull'),
(2, 2, 61408, 'avoid'),
(2, 4, 61672, 'pull'),
(2, 4, 61678, 'pull'),
(2, 4, 61705, 'pull'),
(2, 4, 61412, 'avoid'),
(2, 5, 61672, 'pull'),
(2, 5, 61678, 'pull'),
(2, 5, 61705, 'pull'),
(2, 7, 61672, 'pull'),
(2, 7, 61678, 'pull'),
(2, 7, 61705, 'pull');

-- Blackfathom Deeps (Normal), entrance to Aku'mai: Ghamoo-Ra, Gelihast, Twilight Lord
-- Kelris, the four Fires of Aku'mai and the Portal of Aku'mai. Lady Sarevess, Old
-- Serra'kis and Lorgus Jett are not on the route. Shipped switched off: add 48:1 to
-- LegendsBots.DungeonClear.Routes to run it. Needs the Blackfathom Deeps instance script
-- that unlocks the fires once Kelris is dead (commit 1ef748f8); Kelris's segment uses
-- encounter_data 0 because the script did not store his state before that commit.
-- Source: contrib/playerbots/dungeon-routes/48-1-blackfathom-deeps.json, drafted with
-- contrib/playerbots/dungeon_route_tool.py. Staging run bfd10: level-24 party in quest
-- gear, dungeon complete, 24 pulls, no deaths.
INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES
(3, 48, 1, 'Blackfathom Deeps (Normal)', 20, 1);
INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`, `object`, `door`, `wait_value`, `timeout`) VALUES
(3, 0, 'the entrance cavern', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, 0, 0, 3, 0),
(3, 1, 'Ghamoo-Ra', 'boss', 0, 4887, -431.2, 199.9, -52.9, -412.2, 193.5, -53.8, 29, 0, 0, 0, 0, 3, 0),
(3, 2, 'the lake shore to the murloc caves', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0),
(3, 3, 'Gelihast', 'boss', 0, 6243, -434.5, 28.8, -47.6, -452, 19.1, -47.2, 29, 0, 0, 0, 0, 3, 0),
(3, 4, 'the moonshrine ruins', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0),
(3, 5, 'Twilight Lord Kelris', 'boss', 0, 4832, -811.8, -131.6, -25.6, -804.8, -114.7, -25.6, 29, 0, 0, 0, 0, 3, 0),
(3, 6, 'the first Fire of Aku\'mai', 'interact', 0, 0, -821.5, -161, -24.5, -811.8, -131.6, -25.6, 0, 0, 0, 21118, 0, 3, 0),
(3, 7, 'the second Fire of Aku\'mai', 'interact', 0, 0, -821.5, -168, -24.5, -811.8, -131.6, -25.6, 0, 0, 0, 21119, 0, 3, 0),
(3, 8, 'the third Fire of Aku\'mai', 'interact', 0, 0, -815.8, -161, -24.5, -811.8, -131.6, -25.6, 0, 0, 0, 21120, 0, 3, 0),
(3, 9, 'the fourth Fire of Aku\'mai', 'interact', 0, 0, -815.8, -168, -24.5, -811.8, -131.6, -25.6, 0, 0, 0, 21121, 0, 3, 0),
(3, 10, 'the Portal of Aku\'mai', 'wait', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 21117, 3, 180),
(3, 11, 'the way to Aku\'mai', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0),
(3, 12, 'Aku\'mai', 'boss', 0, 4829, -855.2, -421.6, -32.5, -855.7, -401.1, -32.5, 35, 0, 0, 0, 0, 3, 0);
INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES
(3, 0, 0, -150.2, 106.6, -39.8),
(3, 0, 1, -192, 54.9, -51.7),
(3, 0, 2, -243.2, 45.3, -52.8),
(3, 0, 3, -317.1, 65.9, -58.1),
(3, 0, 4, -341.3, 85.9, -54.4),
(3, 0, 5, -350.9, 100.3, -45.1),
(3, 0, 6, -362.7, 128, -52.8),
(3, 0, 7, -370.9, 165.1, -51.7),
(3, 0, 8, -405.3, 191.2, -54.9),
(3, 0, 9, -431.2, 199.9, -52.9),
(3, 2, 0, -454.9, 207.8, -52.9),
(3, 2, 1, -485.3, 221.6, -54.9),
(3, 2, 2, -558.7, 220.3, -56),
(3, 2, 3, -613.1, 216.3, -50.1),
(3, 2, 4, -611.2, 172.8, -54.9),
(3, 2, 5, -624.8, 128, -56.5),
(3, 2, 6, -617.6, 76, -55.4),
(3, 2, 7, -597.3, 42.7, -52.8),
(3, 2, 8, -584.8, 5.9, -46.9),
(3, 2, 9, -554.7, 0, -44.2),
(3, 2, 10, -490.7, 0, -45.8),
(3, 2, 11, -452, 19.1, -47.2),
(3, 4, 0, -452, 19.1, -47.2),
(3, 4, 1, -479.7, 7.2, -46.4),
(3, 4, 2, -519.7, -30.7, -40.5),
(3, 4, 3, -554.7, -42.7, -37.8),
(3, 4, 4, -597.3, -42.7, -28.2),
(3, 4, 5, -640, -21.3, -18.1),
(3, 4, 6, -682.7, 21.3, -29.3),
(3, 4, 7, -722.1, 22.9, -29.8),
(3, 4, 8, -723.5, -54.7, -37.3),
(3, 4, 9, -741.9, -54.1, -29.8),
(3, 4, 10, -812.8, -65.3, -29.3),
(3, 4, 11, -813.6, -97.6, -25.6),
(3, 4, 12, -804.8, -114.7, -25.6),
(3, 11, 0, -820.5, -162.7, -22.4),
(3, 11, 1, -821.9, -202.1, -25.6),
(3, 11, 2, -848.5, -334.9, -32.5),
(3, 11, 3, -852.5, -377.1, -33.6),
(3, 11, 4, -855.7, -401.1, -32.5);
INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES
(3, 0, 4815, 'pull'),
(3, 0, 4818, 'pull'),
(3, 0, 4821, 'pull'),
(3, 0, 4822, 'pull'),
(3, 0, 4824, 'pull'),
(3, 0, 4887, 'avoid'),
(3, 2, 4798, 'pull'),
(3, 2, 4799, 'pull'),
(3, 2, 4805, 'pull'),
(3, 2, 4807, 'pull'),
(3, 2, 4819, 'pull'),
(3, 2, 4820, 'pull'),
(3, 2, 4822, 'pull'),
(3, 2, 4824, 'pull'),
(3, 2, 4887, 'avoid'),
(3, 4, 4798, 'pull'),
(3, 4, 4799, 'pull'),
(3, 4, 4805, 'pull'),
(3, 4, 4807, 'pull'),
(3, 4, 4809, 'pull'),
(3, 4, 4810, 'pull'),
(3, 4, 4811, 'pull'),
(3, 4, 4812, 'pull'),
(3, 4, 4813, 'pull'),
(3, 4, 4814, 'pull'),
(3, 4, 4819, 'pull'),
(3, 4, 4820, 'pull'),
(3, 4, 6047, 'pull'),
(3, 4, 12902, 'pull'),
(3, 11, 4813, 'pull'),
(3, 11, 4814, 'pull'),
(3, 11, 4825, 'pull'),
(3, 11, 4832, 'avoid');

-- Stormwind Stockade (Normal), the whole dungeon: the entrance hall's riot, the north cells,
-- Hogger's room, Hogger, the south cells, Lord Overheat, the east hall and Randolph Moloch.
-- Shipped switched off: add 34:1 to LegendsBots.DungeonClear.Routes to run it. Needs a
-- worldserver with crowd control (Polymorph holds) and the tank holding its ground on this
-- route (LegendsBots.DungeonClear.HoldPullSpot, default 34:1). Staging: three clears in a
-- row with no deaths at level 27 in quest gear (the dungeon-finder range is 20-30, target
-- 24); at 24 the entrance hall cleared about half the time and the north cells did not,
-- so the route's minimum level is 27, the level it was proven at.
-- Source: contrib/playerbots/dungeon-routes/34-1-stormwind-stockade.json (fixed pull lists).
INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES
(7, 34, 1, 'Stormwind Stockade (Normal)', 27, 1);
INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`, `clear`) VALUES
(7, 0, 'the entrance hall', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(7, 1, 'the north cells to Hogger', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1),
(7, 2, 'Hogger\'s room', 'path', 30, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1),
(7, 3, 'Hogger', 'boss', 0, 46254, 144.4, 92.7, -33.8, 136.8, 60.5, -33.5, 29, 0, 0, 0),
(7, 4, 'the south cells to Lord Overheat', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(7, 5, 'Lord Overheat', 'boss', 0, 46264, 113.2, -93, -33.6, 120, -68, -33.8, 29, 0, 0, 0),
(7, 6, 'the east hall to Randolph Moloch', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(7, 7, 'Randolph Moloch', 'boss', 0, 46383, 146.7, 1.2, -25.5, 128, 3, -24.8, 29, 0, 0, 0);
INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES
(7, 0, 0, 49, 0.5, -16.4),
(7, 0, 1, 90, 2.9, -24.9),
(7, 0, 2, 122.7, 4.8, -24.5),
(7, 0, 3, 125.1, 5.3, -24.5),
(7, 1, 0, 125.1, 5.3, -24.5),
(7, 1, 1, 131, 33, -33),
(7, 1, 2, 136.8, 60.5, -33.5),
(7, 1, 3, 140.5, 76, -33.6),
(7, 2, 0, 140.5, 76, -33.6),
(7, 2, 1, 144.4, 92.7, -33.8),
(7, 4, 0, 144.4, 92.7, -33.8),
(7, 4, 1, 136.8, 60.5, -33.5),
(7, 4, 2, 133.1, 39.7, -33.8),
(7, 4, 3, 128, -42.7, -33.8),
(7, 4, 4, 120, -68, -33.8),
(7, 4, 5, 116, -80, -33.8),
(7, 6, 0, 113.2, -93, -33.6),
(7, 6, 1, 128, -64, -33.8),
(7, 6, 2, 130.5, -34, -33.1),
(7, 6, 3, 133.1, -4, -25),
(7, 6, 4, 133.9, -3.2, -25),
(7, 6, 5, 140, -1.5, -25.3);
INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES
(7, 0, 46375, 'pull'),
(7, 0, 46379, 'pull'),
(7, 0, 46381, 'pull'),
(7, 0, 46382, 'pull'),
(7, 1, 46248, 'pull'),
(7, 1, 46249, 'pull'),
(7, 1, 46250, 'pull'),
(7, 1, 46251, 'pull'),
(7, 1, 46252, 'pull'),
(7, 1, 46375, 'pull'),
(7, 1, 46379, 'pull'),
(7, 1, 46381, 'pull'),
(7, 1, 46382, 'pull'),
(7, 1, 46254, 'avoid'),
(7, 2, 46248, 'pull'),
(7, 2, 46249, 'pull'),
(7, 2, 46250, 'pull'),
(7, 2, 46251, 'pull'),
(7, 2, 46252, 'pull'),
(7, 4, 46248, 'pull'),
(7, 4, 46249, 'pull'),
(7, 4, 46250, 'pull'),
(7, 4, 46251, 'pull'),
(7, 4, 46252, 'pull'),
(7, 4, 46260, 'pull'),
(7, 4, 46261, 'pull'),
(7, 4, 46262, 'pull'),
(7, 4, 46263, 'pull'),
(7, 4, 46375, 'pull'),
(7, 4, 46379, 'pull'),
(7, 4, 46381, 'pull'),
(7, 4, 46382, 'pull'),
(7, 4, 46264, 'avoid'),
(7, 6, 46260, 'pull'),
(7, 6, 46261, 'pull'),
(7, 6, 46262, 'pull'),
(7, 6, 46263, 'pull'),
(7, 6, 46375, 'pull'),
(7, 6, 46379, 'pull'),
(7, 6, 46381, 'pull'),
(7, 6, 46382, 'pull'),
(7, 6, 46264, 'avoid'),
(7, 6, 46383, 'avoid');

-- Deadmines (Normal), the whole dungeon: the mine tunnels, Glubtok and his Ogre Bodyguards,
-- the goblin foundry, Helix Gearbreaker, the Defias Watchers and Foe Reaper 5000, the Defias
-- Cannon, Ironclad Cove, Admiral Ripsnarl and "Captain" Cookie. Shipped switched off: add
-- 36:1 to LegendsBots.DungeonClear.Routes to run it. Needs a worldserver with the Deadmines
-- instance script fix (540cb84b), crowd control, and the Dungeon Clear fixes from the
-- Deadmines at level 18 (5b37d966 and the section hold that came with this route). The tank
-- holds its ground in the Ironclad Cove section (`hold`), not on the whole route. Staging:
-- three clears in a row with no deaths at level 18 in quest gear (the dungeon-finder range
-- is 15-21, target 16, where the party wiped every time), so the route's minimum level is
-- 18, the level it was proven at.
-- Source: contrib/playerbots/dungeon-routes/36-1-deadmines.json (fixed pull lists).
INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES
(5, 36, 1, 'Deadmines (Normal)', 18, 1);
INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`, `object`, `door`, `wait_value`, `timeout`, `clear`, `hold`) VALUES
(5, 0, 'the mine tunnels to Glubtok', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 1, 'Glubtok\'s Ogre Bodyguards', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 2, 'Glubtok', 'boss', 0, 47162, -179.6, -418, 55.5, -166.4, -405.3, 58, 29, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 3, 'the factory door', 'wait', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 13965, 3, 30, 0, 0),
(5, 4, 'the goblin foundry to the mast room', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 5, 'the Oaf Lackey beside Helix', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 6, 'Helix Gearbreaker', 'boss', 0, 47297, -283.6, -497.1, 49.7, -269.1, -485.9, 49.4, 29, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 7, 'the mast room door', 'wait', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16400, 3, 30, 0, 0),
(5, 8, 'the mast room to the Foe Reaper\'s foundry', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 9, 'the Defias Watchers on the foundry floor', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 1, 0),
(5, 10, 'Foe Reaper 5000', 'boss', 0, 43778, -216.1, -593.3, 22.3, -198.7, -597.3, 34.6, 29, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 11, 'the foundry door', 'wait', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16399, 3, 30, 0, 0),
(5, 12, 'the foundry to the Defias Cannon', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 13, 'the Defias Cannon', 'interact', 0, 0, -109, -656, 7.8, -113, -648, 9, 0, 0, 0, 16398, 0, 3, 0, 0, 0),
(5, 14, 'Ironclad Cove to the Admiral\'s deck', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 1),
(5, 15, 'Admiral Ripsnarl', 'boss', 0, 47626, -45.6, -802.9, 41.8, -53.1, -794.1, 38.6, 29, 0, 0, 0, 0, 3, 0, 0, 0),
(5, 16, '"Captain" Cookie', 'boss', 0, 47739, -84.5, -819, 39.6, -62.3, -822.8, 42.8, 6, 0, 0, 0, 0, 3, 0, 0, 0);
INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES
(5, 0, 0, -14.6, -385.5, 62.5),
(5, 0, 1, -21.3, -381.9, 61.4),
(5, 0, 2, -30.4, -378.4, 59.3),
(5, 0, 3, -67.7, -379.2, 55),
(5, 0, 4, -88.3, -378.7, 58.5),
(5, 0, 5, -106.7, -384, 57.1),
(5, 0, 6, -112.5, -386.4, 57.4),
(5, 0, 7, -137.9, -397.6, 60.6),
(5, 0, 8, -163.5, -404.5, 59.5),
(5, 0, 9, -166.4, -405.3, 58),
(5, 1, 0, -166.4, -405.3, 58),
(5, 1, 1, -173, -411, 56.5),
(5, 4, 0, -179.6, -418, 55.5),
(5, 4, 1, -191.5, -471.5, 54.2),
(5, 4, 2, -194.4, -492.8, 53.7),
(5, 4, 3, -198.9, -501.6, 53.9),
(5, 4, 4, -204.5, -501.1, 52.6),
(5, 4, 5, -234.7, -490.7, 50.7),
(5, 4, 6, -259.5, -485.9, 49.7),
(5, 4, 7, -272, -489, 49.6),
(5, 5, 0, -272, -489, 49.6),
(5, 5, 1, -285, -499, 49.6),
(5, 8, 0, -283.6, -497.1, 49.7),
(5, 8, 1, -293.1, -524.5, 49.9),
(5, 8, 2, -293.9, -543.5, 49.5),
(5, 8, 3, -298.4, -588.8, 48.5),
(5, 8, 4, -290.9, -593.9, 49.8),
(5, 8, 5, -256, -576, 51.4),
(5, 8, 6, -237.1, -575.2, 51.4),
(5, 8, 7, -213.3, -561.1, 52.5),
(5, 8, 8, -200.3, -560, 52.5),
(5, 8, 9, -192, -565.1, 52.5),
(5, 8, 10, -186.4, -574.4, 50.1),
(5, 8, 11, -186.7, -584.5, 44.5),
(5, 8, 12, -192, -593.1, 39.1),
(5, 8, 13, -198.7, -597.3, 34.6),
(5, 8, 14, -206.1, -598.7, 30.6),
(5, 8, 15, -212.3, -597.3, 27.1),
(5, 9, 0, -216.1, -593.3, 22.3),
(5, 9, 1, -195, -580, 21),
(5, 9, 2, -188, -566, 20.3),
(5, 9, 3, -200, -548, 19.4),
(5, 9, 4, -215, -550, 19.5),
(5, 9, 5, -226, -565, 19.7),
(5, 9, 6, -228, -580, 20.5),
(5, 12, 0, -216.1, -593.3, 22.3),
(5, 12, 1, -213.3, -576, 21),
(5, 12, 2, -140.8, -584.5, 18.6),
(5, 12, 3, -136, -589.3, 18.9),
(5, 12, 4, -128, -618.7, 13.3),
(5, 12, 5, -125, -628, 13.4),
(5, 14, 0, -109, -656, 7.8),
(5, 14, 1, -104.3, -667.2, 7.7),
(5, 14, 2, -102.9, -670.7, 7.7),
(5, 14, 3, -88.3, -721.3, 8.7),
(5, 14, 4, -85.3, -725.3, 9),
(5, 14, 5, -71.7, -727.2, 8.5),
(5, 14, 6, -37.3, -731.2, 9),
(5, 14, 7, -28.8, -733.1, 8.5),
(5, 14, 8, -8.8, -756.5, 9.3),
(5, 14, 9, -4.5, -780.3, 10.1),
(5, 14, 10, -24.5, -796.3, 19.9),
(5, 14, 11, -42.7, -789.3, 18.6),
(5, 14, 12, -49.6, -786.1, 18.3),
(5, 14, 13, -80.8, -786.9, 17.5),
(5, 14, 14, -106.7, -788, 17.3),
(5, 14, 15, -102.4, -783.2, 22.1),
(5, 14, 16, -90.7, -779.7, 25.3),
(5, 14, 17, -88.8, -781.9, 26.9),
(5, 14, 18, -100.5, -794.4, 28.2),
(5, 14, 19, -97.9, -799.2, 30.6),
(5, 14, 20, -95.7, -800.3, 32.7),
(5, 14, 21, -59.7, -793.1, 39.1),
(5, 14, 22, -45.1, -797.9, 39.4);
INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES
(5, 0, 48229, 'pull'),
(5, 0, 48230, 'pull'),
(5, 0, 47162, 'avoid'),
(5, 1, 48262, 'pull'),
(5, 4, 48229, 'pull'),
(5, 4, 48230, 'pull'),
(5, 4, 48262, 'pull'),
(5, 4, 48278, 'pull'),
(5, 4, 48279, 'pull'),
(5, 4, 48441, 'pull'),
(5, 4, 48442, 'pull'),
(5, 4, 48445, 'pull'),
(5, 4, 47162, 'avoid'),
(5, 4, 47297, 'avoid'),
(5, 5, 48445, 'pull'),
(5, 5, 47162, 'avoid'),
(5, 8, 48418, 'pull'),
(5, 8, 48419, 'pull'),
(5, 8, 48420, 'pull'),
(5, 8, 48421, 'pull'),
(5, 8, 48445, 'pull'),
(5, 8, 43778, 'avoid'),
(5, 9, 47403, 'pull'),
(5, 9, 47404, 'pull'),
(5, 12, 48417, 'pull'),
(5, 12, 48502, 'pull'),
(5, 12, 48505, 'pull'),
(5, 12, 43778, 'avoid'),
(5, 14, 48417, 'pull'),
(5, 14, 48447, 'pull'),
(5, 14, 48450, 'pull'),
(5, 14, 48502, 'pull'),
(5, 14, 48505, 'pull'),
(5, 14, 48521, 'pull'),
(5, 14, 48522, 'pull'),
(5, 14, 47626, 'avoid'),
(5, 14, 47739, 'avoid');
