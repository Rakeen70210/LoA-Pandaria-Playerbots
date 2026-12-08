-- This migration does not enroll any existing characters.
CREATE TABLE IF NOT EXISTS `legends_companion_pool` (
    `bot_guid` INT UNSIGNED NOT NULL,
    PRIMARY KEY (`bot_guid`),
    CONSTRAINT `fk_legends_pool_character` FOREIGN KEY (`bot_guid`) REFERENCES `characters` (`guid`) ON DELETE CASCADE
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS `legends_companion_binding` (
    `generation` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `owner_guid` INT UNSIGNED NOT NULL,
    `bot_guid` INT UNSIGNED NOT NULL,
    `memory_epoch` BIGINT UNSIGNED NOT NULL DEFAULT 1,
    `created_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`generation`),
    UNIQUE KEY `uq_legends_binding_owner` (`owner_guid`),
    UNIQUE KEY `uq_legends_binding_bot` (`bot_guid`),
    UNIQUE KEY `uq_legends_binding_epoch` (`generation`, `memory_epoch`),
    CONSTRAINT `ck_legends_binding_distinct` CHECK (`owner_guid` <> `bot_guid`),
    CONSTRAINT `fk_legends_binding_owner` FOREIGN KEY (`owner_guid`) REFERENCES `characters` (`guid`) ON DELETE CASCADE,
    CONSTRAINT `fk_legends_binding_pool` FOREIGN KEY (`bot_guid`) REFERENCES `legends_companion_pool` (`bot_guid`) ON DELETE RESTRICT
) ENGINE=InnoDB;

-- Deleting an owner physically cascades through the binding. Direct deletion of a
-- bound bot is restricted; the server must explicitly refuse the operation before
-- it queues any cleanup, not rely on this FK to protect a multi-step delete.
-- Invalidate on soft delete in the same transaction, including while disabled.
-- MySQL 8.0.29+ supports idempotent trigger creation (LoA uses 8.0.46).
CREATE TRIGGER IF NOT EXISTS `legends_companion_owner_soft_delete`
AFTER UPDATE ON `characters` FOR EACH ROW
DELETE FROM `legends_companion_binding`
WHERE `owner_guid` = OLD.`guid` AND OLD.`deleteDate` IS NULL AND NEW.`deleteDate` IS NOT NULL;
