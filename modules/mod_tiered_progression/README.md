# mod_tiered_progression

Classic-style progression for LoA Pandaria 5.4.8:

- **Raid locks:** a raid can only be entered after every raid of the previous tier is completed.
  Tiers are chained across expansions:

  | Tier | Raids |
  |---|---|
  | 1 | Molten Core |
  | 2 | Blackwing Lair |
  | 2.5 | Ruins of Ahn'Qiraj, Temple of Ahn'Qiraj |
  | 4 | Karazhan, Gruul's Lair, Magtheridon's Lair |
  | 5 | Serpentshrine Cavern, Tempest Keep |
  | 6 | Battle for Mount Hyjal, Black Temple |
  | 6.5 | Sunwell Plateau |
  | 7 | Naxxramas, Obsidian Sanctum, Eye of Eternity |
  | 8 | Ulduar |
  | 9 | Trial of the Crusader, Onyxia's Lair |
  | 10 | Icecrown Citadel, Ruby Sanctum |
  | 11 | Blackwing Descent, Bastion of Twilight, Throne of the Four Winds |
  | 12 | Firelands |
  | 13 | Dragon Soul |
  | 14 | Mogu'shan Vaults, Heart of Fear, Terrace of Endless Spring |
  | 15 | Throne of Thunder |
  | 16 | Siege of Orgrimmar |

- **Level caps:** experience stops at 60 / 70 / 80 / 85 until every Classic / TBC / Wrath /
  Cataclysm raid is completed. Characters already above a cap keep leveling.

A raid counts as completed for everyone inside the instance when its final boss dies (or the
encounter's completion credit fires for Firelands and Dragon Soul), or if the character already
has the raid's completion achievement. Completions are kept in `characters.character_raid_progression`.

GMs with `.gm on` and playerbots (configurable) are exempt.

## Commands

| Command | Who | |
|---|---|---|
| `.progression` | everyone | raid progress and current level cap (GMs: of the selected player) |
| `.progression grant <raid map id\|all>` | GM | mark raids complete for the selected player (or self) |
| `.progression revoke <raid map id\|all>` | GM | remove recorded completions |
| `.progression on` / `.progression off` | admin, console | switch the module at runtime (until `.reload config` / restart) |

## Turning it on or off

- **At runtime:** set `TieredProgression.Enable` (or only `RaidLocks` / `LevelCaps`) in
  `mod_tiered_progression.conf` and run `.reload config`, or use `.progression on|off`.
  While disabled, completions are still recorded.
- **At build time:** leave the module out of the binary entirely:

  ```
  cmake -DDISABLED_MODULES="mod_tiered_progression" <build dir>
  ```

  (or delete/move the `modules/mod_tiered_progression` folder). Re-run cmake after adding or
  removing a module, because modules are discovered when cmake configures.

## Installation

1. Build the core with `USE_MODULES=1` (the default). The module is picked up automatically.
2. Copy `conf/mod_tiered_progression.conf.dist` next to `worldserver.conf` as
   `mod_tiered_progression.conf` (`make install` copies the `.dist`; it is used if no `.conf` exists).
3. The `character_raid_progression` table is created on startup. `data/sql/characters/` has the
   same statement if you prefer to apply it yourself.

## Core hooks

The module uses three `PlayerScript` hooks added to the core for it (they do nothing without a module):

- `CanEnterMap(Player*, uint32 mapId)` from `MapManager::CanPlayerEnter`
- `OnInstanceCreatureDeath(Creature*)` from `Unit::Kill`
- `OnInstanceEncounterCredit(Map*, uint32 type, uint32 entry)` from `InstanceScript::UpdateEncounterState`
