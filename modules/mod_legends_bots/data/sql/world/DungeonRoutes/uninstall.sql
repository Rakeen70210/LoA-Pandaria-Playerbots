-- Dungeon Clear routes off: the module's route tables are removed. install.sql holds
-- every accepted route, so nothing is lost that the module does not recreate.
DROP TABLE IF EXISTS `legends_dungeon_unit`;
DROP TABLE IF EXISTS `legends_dungeon_point`;
DROP TABLE IF EXISTS `legends_dungeon_segment`;
DROP TABLE IF EXISTS `legends_dungeon_route`;
