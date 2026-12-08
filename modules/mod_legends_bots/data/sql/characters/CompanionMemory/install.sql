-- Store typed milestones only; there is no raw-text or chat column.
CREATE TABLE IF NOT EXISTS `legends_companion_milestone` (
    `generation` BIGINT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL,
    `slot` TINYINT UNSIGNED NOT NULL,
    `kind` TINYINT UNSIGNED NOT NULL COMMENT '1 level-up, 2 boss kill, 3 death',
    `event_id` VARBINARY(32) NOT NULL COMMENT 'Stable deduplication key within kind and binding epoch',
    `subject_id` INT UNSIGNED NOT NULL COMMENT 'Server-generated level or NPC entry; zero if not applicable',
    `occurred_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`generation`, `memory_epoch`, `slot`),
    UNIQUE KEY `uq_legends_milestone_event` (`generation`, `memory_epoch`, `kind`, `event_id`),
    CONSTRAINT `ck_legends_milestone_slot` CHECK (`slot` < 64),
    CONSTRAINT `ck_legends_milestone_kind` CHECK (`kind` BETWEEN 1 AND 3),
    CONSTRAINT `ck_legends_milestone_event` CHECK (OCTET_LENGTH(`event_id`) > 0),
    CONSTRAINT `fk_legends_milestone_binding` FOREIGN KEY (`generation`, `memory_epoch`)
        REFERENCES `legends_companion_binding` (`generation`, `memory_epoch`) ON DELETE CASCADE
) ENGINE=InnoDB;
