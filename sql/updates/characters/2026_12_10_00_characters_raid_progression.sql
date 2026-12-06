-- Tiered progression: raids completed per character (see src/server/scripts/Custom/tiered_progression.cpp)
CREATE TABLE IF NOT EXISTS `character_raid_progression` (
  `guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid',
  `map_id` SMALLINT UNSIGNED NOT NULL COMMENT 'raid map id',
  `completed_at` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'unix time',
  PRIMARY KEY (`guid`, `map_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='Tiered progression raid completions';
