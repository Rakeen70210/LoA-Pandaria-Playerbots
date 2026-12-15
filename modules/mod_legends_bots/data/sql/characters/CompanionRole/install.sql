-- The role an owner chose for their bound companion. One row per binding;
-- no row means any role. Releasing the companion or deleting the owner removes
-- the binding and, with it, the role.
CREATE TABLE IF NOT EXISTS `legends_companion_role` (
    `generation` BIGINT UNSIGNED NOT NULL,
    `role` TINYINT UNSIGNED NOT NULL COMMENT '1 healer, 2 damage, 3 tank (SharedDefines Roles)',
    PRIMARY KEY (`generation`),
    CONSTRAINT `ck_legends_role_value` CHECK (`role` BETWEEN 1 AND 3),
    CONSTRAINT `fk_legends_role_binding` FOREIGN KEY (`generation`)
        REFERENCES `legends_companion_binding` (`generation`) ON DELETE CASCADE
) ENGINE=InnoDB;
