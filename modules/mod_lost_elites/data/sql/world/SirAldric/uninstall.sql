-- remove 620001 Sir Aldric Mournhelm
DELETE FROM creature WHERE guid = 5330001;
DELETE FROM creature_template_addon WHERE entry = 620001;
DELETE FROM smart_scripts WHERE source_type = 0 AND entryorguid = 620001;
DELETE FROM creature_text WHERE CreatureID = 620001;
DELETE FROM creature_loot_template WHERE entry = 620001;
DELETE FROM creature_equip_template WHERE CreatureID = 620001;
DELETE FROM creature_template_model WHERE CreatureID = 620001;
DELETE FROM creature_template WHERE entry = 620001;
