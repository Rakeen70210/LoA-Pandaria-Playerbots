-- mod_tiered_progression: raids completed per character.
-- The module also creates this table on startup (CREATE TABLE IF NOT EXISTS), so applying it by hand is optional.
CREATE TABLE IF NOT EXISTS `character_raid_progression` (
  `guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid',
  `map_id` SMALLINT UNSIGNED NOT NULL COMMENT 'raid map id',
  `completed_at` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'unix time',
  PRIMARY KEY (`guid`, `map_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='Tiered progression raid completions';
