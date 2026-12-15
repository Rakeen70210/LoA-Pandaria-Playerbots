-- Companion chat (doc/Companion-Chat-Design.md): the request queue between the
-- world server and the chat bridge, each companion's personality, and the
-- shared history of a binding (journal of experiences, chat lines, summary).
-- History rows hang off the binding epoch: releasing a companion or deleting
-- its owner removes them by cascade, and `forget` deletes them before it
-- raises the epoch. A personality stays with the pool character.

CREATE TABLE IF NOT EXISTS `legends_companion_chat` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `scene` BIGINT UNSIGNED NOT NULL COMMENT 'One chat line; several companions may answer it',
    `seq` TINYINT UNSIGNED NOT NULL COMMENT 'Answer order within the scene',
    `generation` BIGINT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL,
    `bot_guid` INT UNSIGNED NOT NULL,
    `speaker_guid` INT UNSIGNED NOT NULL,
    `speaker_name` VARCHAR(24) NOT NULL,
    `owner_speaking` TINYINT UNSIGNED NOT NULL,
    `channel` VARCHAR(64) NOT NULL COMMENT 'whisper, party, raid, instance, say, yell, guild or channel:<name>',
    `private` TINYINT UNSIGNED NOT NULL COMMENT 'A whisper: only shown again to the same speaker',
    `zone_id` INT UNSIGNED NOT NULL DEFAULT 0,
    `place` VARCHAR(96) NOT NULL DEFAULT '',
    `text` VARCHAR(255) NOT NULL,
    `context` TEXT NOT NULL COMMENT 'Live state as JSON, never stored in the history',
    `state` TINYINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '0 pending, 1 claimed, 2 replied, 3 declined',
    `reply` VARCHAR(255) NULL,
    `tokens` INT UNSIGNED NOT NULL DEFAULT 0,
    `created_at` TIMESTAMP(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    `claimed_at` TIMESTAMP(3) NULL,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uq_legends_chat_scene` (`scene`, `seq`),
    KEY `ix_legends_chat_state` (`state`, `id`),
    KEY `ix_legends_chat_binding` (`generation`, `memory_epoch`),
    CONSTRAINT `ck_legends_chat_state` CHECK (`state` <= 3),
    CONSTRAINT `fk_legends_chat_binding` FOREIGN KEY (`generation`, `memory_epoch`)
        REFERENCES `legends_companion_binding` (`generation`, `memory_epoch`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE IF NOT EXISTS `legends_companion_persona` (
    `bot_guid` INT UNSIGNED NOT NULL,
    `card` TEXT NOT NULL,
    `seed` VARCHAR(255) NOT NULL COMMENT 'The random trait draw the card was written around',
    `edited` TINYINT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'Set by an operator; the bridge never overwrites an edited card',
    `created_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`bot_guid`),
    CONSTRAINT `fk_legends_persona_pool` FOREIGN KEY (`bot_guid`)
        REFERENCES `legends_companion_pool` (`bot_guid`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Server-written facts only; players never write journal text.
CREATE TABLE IF NOT EXISTS `legends_companion_journal` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `generation` BIGINT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL,
    `occurred_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `zone_id` INT UNSIGNED NOT NULL DEFAULT 0,
    `place` VARCHAR(96) NOT NULL DEFAULT '',
    `kind` TINYINT UNSIGNED NOT NULL COMMENT 'Companion/Journal.h Kind',
    `subject_id` INT UNSIGNED NOT NULL DEFAULT 0,
    `weight` TINYINT UNSIGNED NOT NULL DEFAULT 1,
    `text` VARCHAR(255) NOT NULL,
    PRIMARY KEY (`id`),
    KEY `ix_legends_journal_binding` (`generation`, `memory_epoch`, `id`),
    CONSTRAINT `ck_legends_journal_kind` CHECK (`kind` BETWEEN 1 AND 11),
    CONSTRAINT `fk_legends_journal_binding` FOREIGN KEY (`generation`, `memory_epoch`)
        REFERENCES `legends_companion_binding` (`generation`, `memory_epoch`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Firsts already recorded (zones, sightings), kept when old journal rows are compacted.
CREATE TABLE IF NOT EXISTS `legends_companion_seen` (
    `generation` BIGINT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL,
    `kind` TINYINT UNSIGNED NOT NULL,
    `subject_id` INT UNSIGNED NOT NULL,
    PRIMARY KEY (`generation`, `memory_epoch`, `kind`, `subject_id`),
    CONSTRAINT `fk_legends_seen_binding` FOREIGN KEY (`generation`, `memory_epoch`)
        REFERENCES `legends_companion_binding` (`generation`, `memory_epoch`) ON DELETE CASCADE
) ENGINE=InnoDB;

-- One row per delivered answer, written by the world server on delivery.
CREATE TABLE IF NOT EXISTS `legends_companion_chat_line` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `generation` BIGINT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL,
    `created_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `zone_id` INT UNSIGNED NOT NULL DEFAULT 0,
    `place` VARCHAR(96) NOT NULL DEFAULT '',
    `speaker_guid` INT UNSIGNED NOT NULL,
    `speaker_name` VARCHAR(24) NOT NULL,
    `owner_speaking` TINYINT UNSIGNED NOT NULL,
    `channel` VARCHAR(64) NOT NULL,
    `private` TINYINT UNSIGNED NOT NULL,
    `text` VARCHAR(255) NOT NULL,
    `reply` VARCHAR(255) NOT NULL,
    `tokens` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'Prompt tokens the API reported for this answer',
    PRIMARY KEY (`id`),
    KEY `ix_legends_line_binding` (`generation`, `memory_epoch`, `id`),
    CONSTRAINT `fk_legends_line_binding` FOREIGN KEY (`generation`, `memory_epoch`)
        REFERENCES `legends_companion_binding` (`generation`, `memory_epoch`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- The running summary of older history, written by the bridge when it compacts.
-- `journey` may be used whoever speaks; `personal` only when the owner speaks.
CREATE TABLE IF NOT EXISTS `legends_companion_chat_summary` (
    `generation` BIGINT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL,
    `journey` TEXT NOT NULL,
    `personal` TEXT NOT NULL,
    `journal_id` BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'Last journal row folded in',
    `line_id` BIGINT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'Last chat line folded in',
    `compactions` INT UNSIGNED NOT NULL DEFAULT 0,
    `updated_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`generation`, `memory_epoch`),
    CONSTRAINT `fk_legends_summary_binding` FOREIGN KEY (`generation`, `memory_epoch`)
        REFERENCES `legends_companion_binding` (`generation`, `memory_epoch`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Realm lookups: facts the bridge asks the world for while writing an answer to the
-- owner (a spell, item, NPC, quest or zone by name, or the owner's quests, next steps
-- and gear). Tied to the chat row being answered; gone when that row is.
CREATE TABLE IF NOT EXISTS `legends_companion_lookup` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `chat_id` BIGINT UNSIGNED NOT NULL,
    `kind` VARCHAR(16) NOT NULL COMMENT 'spell, item, npc, quest, zone, my_quests, next or my_gear',
    `query` VARCHAR(100) NOT NULL DEFAULT '',
    `state` TINYINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '0 pending, 1 answered, 2 refused',
    `result` TEXT NULL,
    `created_at` TIMESTAMP(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
    PRIMARY KEY (`id`),
    KEY `ix_legends_lookup_state` (`state`, `id`),
    CONSTRAINT `ck_legends_lookup_state` CHECK (`state` <= 2),
    CONSTRAINT `fk_legends_lookup_chat` FOREIGN KEY (`chat_id`)
        REFERENCES `legends_companion_chat` (`id`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
