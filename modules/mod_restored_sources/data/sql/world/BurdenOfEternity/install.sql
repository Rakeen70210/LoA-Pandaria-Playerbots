-- Burden of Eternity (103982): carry it while opening a Timeless armor token / cache for the item level 535 piece.
-- The item swap is C++ (mod_restored_sources, PlayerScript::OnCreateTimelessItem); this binds the item's spell to the
-- module's script, which explains how to use it.
DELETE FROM spell_script_names WHERE spell_id = 147343;
INSERT INTO spell_script_names (spell_id, ScriptName) VALUES (147343, 'spell_burden_of_eternity');
