-- The Way of the Huojin (29417): the Fe-Feng Hozen must cast Ride Vehicle on the hanging carrier.
UPDATE `npc_spellclick_spells`
SET `cast_flags` = `cast_flags` | 1
WHERE `npc_entry` = 56739 AND `spell_id` = 46598;
