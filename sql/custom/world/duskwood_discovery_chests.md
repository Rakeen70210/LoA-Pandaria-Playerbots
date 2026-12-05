# Duskwood personal discovery chests

This pilot covers gameobject entries 600001–600003 only. It preserves the original spawns and stock gear. A chest's loot is generated in the opening player's loot view, not on the chest. The old quest ID remains a private claim key in `characters.character_queststatus_rewarded` with no attached questgiver; old and new claims share the same key. A successful inventory transfer adds the key and queues the inventory and claim in one character DB transaction. No schema change or character-data backfill is required.

## Deployment

1. Build `worldserver` with the personal loot changes and the playerbots module. Stop the server and back up the three affected template rows and their quest/loot relations. Keep the previous binary. The pilot migration refuses to run if a legacy Duskwood quest is currently active.
2. Apply `duskwood_discovery_chests.sql` once with a batch SQL client **without** `--force`. Deploy and start the new worldserver. Do not import the original Duskwood SQL over the migration.
3. Verify server initialization and the three chest loot rows (entries 600001–600003). Each should have one stock item at 100% chance and no quest starter/ender rows. The other 575 discovery objects must remain unchanged. If the client renders the pre-conversion template, close the client and clear its gameobject cache before retesting.
4. To roll back: stop worldserver, restore the pre-migration template and quest relations, remove the three pilot loot rows, and restore the previous binary. **Do not delete rewarded quest rows or revert inventory**: those keys also prevent duplicate claims through the restored quest interaction.

## In-game acceptance checks

| Chest | Map 0 coordinates | Stock reward |
|---|---|---|
| Abandoned Watch Locker | `-10733.5 -1118.72 27.6836` | Sword of the Night Sky (2035) |
| Gravekeeper's Tool Chest | `-10720.1 254.33 43.2765` | Naga Battle Gloves (888) |
| Dust-Caked Shield Case | `-10929.8 -943.108 76.8906` | Redbeard Crest (12997) |

- With two fresh test characters, open the same chest at the same time. Both see the normal loot window, not a quest. Take the first character's item, then take the second's. Neither chest should disappear, and no group roll should occur.
- Open and close without taking the item, then reopen; it should still be there. Repeat with full bags; free a slot before trying again. A failed pickup does not create a claim.
- Verify the successful pickup adds one `character_queststatus_rewarded` row for that character with `quest` 50001, 50002, or 50003, and the expected item is in its inventory. Relog and restart to confirm repeat attempts are denied and the item persists. On a staging character with a seeded legacy rewarded row, verify no item is available before any pickup.
- Bring an unclaimed playerbot with the loot strategy enabled near a chest. Set its loot policy to `all` for a deterministic test (the default `normal` policy can skip gear the bot doesn't want). Confirm the bot finds and collects it without a player opening it first, then compare the bot's claim and item with the player's independent reward.
- Leave the remaining 575 caches unchanged until the pilot passes these checks.

## Rollout to all caches

`world_discovery_chests.sql` converts the remaining 575 world discoveries (610001–610575 ↔ quests 51001–51575) the same way and removes unfinished legacy quest rows for them (those characters never claimed). Applied 2026-12-05 with the extended core range; all 578 caches are now personal chests.
