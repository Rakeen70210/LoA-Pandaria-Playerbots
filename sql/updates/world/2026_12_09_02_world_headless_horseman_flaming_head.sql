-- Headless Horseman (patch 5.4): the Flaming Heads he summons (136387) run their own script
-- (ported from quietpatcher's fork together with boss_headless_horseman.cpp).
UPDATE `creature_template` SET `ScriptName`='npc_horseman_flaming_head' WHERE `entry`=69086;
