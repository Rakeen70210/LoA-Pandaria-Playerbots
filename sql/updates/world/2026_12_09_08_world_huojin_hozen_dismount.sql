-- Force Despawn acts on the SmartAI owner, even when the row targets the carrier.
-- Remove Ride Vehicle on aggro instead, then let the empty carrier despawn and respawn with a new passenger.
UPDATE `smart_scripts`
SET `action_type` = 28, `action_param1` = 46598, `action_param2` = 0,
    `target_type` = 23, `target_param1` = 0, `target_param2` = 0,
    `comment` = 'Fe-Feng Hozen - On Aggro - Dismount from Carrier'
WHERE `entryorguid` = 54131 AND `source_type` = 0 AND `id` = 1
  AND `event_type` = 4 AND `action_type` = 41 AND `target_type` = 11 AND `target_param1` = 56739;

UPDATE `creature_template` SET `AIName` = 'SmartAI' WHERE `entry` = 56739;

DELETE FROM `smart_scripts` WHERE `entryorguid` = 56739 AND `source_type` = 0 AND `id` = 0;
INSERT INTO `smart_scripts`
    (`entryorguid`, `source_type`, `id`, `link`, `event_type`, `event_phase_mask`, `event_chance`, `event_flags`,
     `event_param1`, `event_param2`, `event_param3`, `event_param4`,
     `action_type`, `action_param1`, `action_param2`, `action_param3`, `action_param4`, `action_param5`, `action_param6`,
     `target_type`, `target_param1`, `target_param2`, `target_param3`, `target_x`, `target_y`, `target_z`, `target_o`, `comment`)
VALUES
    (56739, 0, 0, 0, 28, 0, 100, 0, 0, 0, 0, 0, 41, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
     'Hozen Hanging Bunny - On Passenger Removed - Despawn');
