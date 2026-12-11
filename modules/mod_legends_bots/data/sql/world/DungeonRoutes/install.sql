-- Dungeon Clear routes (mod_legends_bots, LegendsBots.DungeonRoutes).
-- The module owns these tables: this file drops and recreates them with the routes
-- accepted on staging. Rows edited by hand are lost when this file changes; put
-- tested routes here. The server checks every route when it loads them (startup and
-- .reload config) and refuses a broken route with a log line.
--
-- legends_dungeon_route    one route per map and difficulty; enabled = 0 hides it.
-- legends_dungeon_segment  the route in order (segment 0, 1, 2...). kind 'path': a
--                          navmesh walk through `corridor` yards of pulls along its
--                          points. kind 'boss': `boss` is pulled from the tank spot
--                          (tank_*) within `pull_range`, the party waits at party_*,
--                          and instance data `encounter_data` reads DONE once it dies.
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

-- Utgarde Keep (Normal), entrance to Prince Keleseth's room. Five-player ordinary-party
-- staging runs dc7-dc10 (Dec 2026): 13 pulls, no deaths.
INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES
(1, 574, 1, 'Utgarde Keep (Normal), entrance to Prince Keleseth', 68, 1);

INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, `tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`) VALUES
(1, 0, 'the entrance and first smithing room', 'path', 32, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 1, 'the forge corridor', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 2, 'the proto-drake hall', 'path', 26, 0, 0, 0, 0, 0, 0, 0, 0, 0),
(1, 3, 'Prince Keleseth', 'boss', 0, 23953, 222, 200.5, 41.14, 236, 208.9, 41.68, 29, 2),
(1, 4, 'Prince Keleseth\'s room', 'path', 30, 0, 0, 0, 0, 0, 0, 0, 0, 0);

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
(1, 4, 2, 208, 211.5, 42.3);

INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES
(1, 0, 24137, 'pull'),
(1, 0, 23961, 'pull'),
(1, 0, 24078, 'pull'),
(1, 0, 24079, 'pull'),
(1, 0, 24080, 'pull'),
(1, 1, 24078, 'pull'),
(1, 1, 24079, 'pull'),
(1, 1, 24080, 'pull'),
(1, 2, 24083, 'pull'),
(1, 2, 24082, 'pull'),
(1, 2, 23956, 'pull'),
(1, 2, 23960, 'pull'),
(1, 2, 23961, 'pull'),
(1, 2, 24085, 'pull'),
(1, 2, 24084, 'pull'),
(1, 2, 24849, 'pull'),
(1, 2, 23953, 'avoid'),
(1, 4, 23956, 'pull'),
(1, 4, 23960, 'pull'),
(1, 4, 23961, 'pull'),
(1, 4, 23953, 'avoid');
