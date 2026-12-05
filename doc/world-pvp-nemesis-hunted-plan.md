# MoP world PvP: gear drops, Nemesis, and Hunted

Status: proposed implementation plan for 5.4.8. No runtime changes. Ship four independent, default-off switches: forced world PvP, gear drops, Nemesis, and Hunted. Gear loss should also work on an ordinary flagged PvP realm without forcing everyone to flag.

## Proposed gameplay contract

- **World PvP:** opposing factions can fight without opting in while in eligible outdoor zones. Preserve sanctuaries, starter areas, and instance rules. Do not enable same-faction free-for-all. Re-evaluate flags on login, resurrection, and zone transitions, not just when the player toggles PvP.
- **Gear drops:** on a qualifying kill, only the defeated character loses gear. Count eligible equippable pieces in the backpack and carried bags, not the bags themselves, bank, or mail. Pick uniformly without replacement. If two or more are eligible, drop one or two (configurable chance for two); if exactly one, drop it alone. Only when the eligible bag pool is empty, drop **one** eligible equipped item. If both pools are empty, drop nothing. Carrying spare gear to protect an equipped item is an intended consequence.
- **Eligibility:** allow ordinary soulbound gear to rebind to the looter as an explicit realm rule; exclude heirlooms, quest and account-bound items, conjured items, and items locked in another transaction. Start with an equippable-slot allowlist. Enforce unique-item and inventory limits on pickup. Exclude duels, arenas, battlegrounds, instances, self-kills, same-account kills, and recently resurrected victims from loss. Apply a repeat killer/victim cooldown.
- **Nemesis:** an identifiable enemy bot can form a personal rivalry after a qualifying encounter, seek rematches, and retire after a configurable number of defeats (initial target: five). A rivalry belongs to the bot/player pair, not to the zone.
- **Hunted:** qualifying hostile kills raise the killer’s bounty. Wanted tiers drive hunter strength and encounter frequency. Escaping ends the current chase, not the bounty. Start with bounty decay outside combat and a reduction on capture; tune rates separately. Neither system requires gear loss. Scripted ambushes should not take equipped gear by default.

## Implementation sequence and gates

### 1. Trace the core and define a shared encounter policy

`src/server/game/Entities/Unit/Unit.cpp` dispatches `OnPVPKill` when **both units are players**. A creature killing a player takes another branch: do not assume this hook credits a pet owner or recognizes creature-based hunters. Trace pet/guardian attribution, duel completion, and bot death handling. Specify exactly one credited kill per death before attaching consequences.

Inspect `Player::UpdatePvPState` in `src/server/game/Entities/Player/Player.cpp` alongside `GameType` in `src/server/worldserver/worldserver.conf.dist`. Reuse existing realm flagging where it meets the contract. Return separate eligibility results for combat, gear loss, rivalry, and bounty; record reason codes for GM diagnostics. Test the zone/actor matrix with logging only before mutating inventory.

For upstream comparison, use the [WoW Legends features](https://wow-legends.eu/features), [Most Wanted guide](https://wow-legends.eu/most-wanted), and [release archive](https://github.com/WOWLegendsHQ/wow-legends-community/releases). The guides describe behavior, not compatible code. Record the release, relevant files, and license before copying anything. If suitable code is unavailable, implement the behavior locally.

### 2. Prove item custody before enabling real drops

Trace `Player::MoveItemFromInventory` and `MoveItemToInventory` in `Player.cpp`, character database saves, and existing mail attachment transfers. These methods are starting points, not proof of an atomic transfer. Prototype with disposable characters first.

Use a persistent claim tied to the original item GUID, victim, killer, death event, and expiry. A world loot marker should expose that claim, not generate another item from its template. Reserve the item against other operations; commit inventory removal and escrow ownership together. Make pickup a conditional one-time transition. Preserve enchantments, gems, upgrades, durability, and binding. If bags are full, leave the claim open. Proposed expiry policy: return unclaimed gear to the victim through recoverable mail. A restart must reconstruct or settle pending claims even if the corpse has despawned.

**Release gate:** test bag counts 0/1/2+, equipment fallback, protected-only inventories, duplicate pickup, full bags, logout, and crash/restart before and after each commit. Verify each GUID has exactly one custody record and agrees with live inventory after relog. If atomicity with character saves cannot be demonstrated, keep real drops disabled.

### 3. Add Nemesis without creating a spawn camper

Use `modules/mod_playerbots/src/Manager/RandomPlayerbotMgr.cpp` to investigate bot identity and lifecycle, and `modules/mod_playerbots/src/strategy/` for target selection. Persist rival GUIDs, state, victories, and earliest rematch time. Suspend pursuit while either side is offline, in a protected area, or ineligible; cancel stale pairs if a random bot is deleted or recycled. Prefer normal world movement to spawning on top of the target.

**Release gate:** the same rival resumes after restart, honors resurrection protection, and permanently stops pursuing on retirement. Test pursuit with loot disabled first.

### 4. Add Hunted independently of rivalries

Track wanted score per character, qualifying recent victims, tier, and next encounter time. Cap credit from repeated kills and reject trivial level mismatches. Bound concurrent hunters per target and realm; stagger scheduling rather than scanning every player each AI tick. End chases on escape, timeout, logout, or entry into a protected area. Tag hunter encounters explicitly so a hunter kill cannot recursively start a bounty or bypass the equipped-item exemption.

**Release gate:** verify escalation across distinct opponents, escape without clearing the bounty, decay, and encounter cleanup. Exercise Nemesis and Hunted together: defer the second encounter rather than stacking ambushes.

### 5. Stage deployment and rollback

Expose tuning alongside `modules/mod_playerbots/config/playerbots.conf.dist` for bot features; document core PvP settings separately. Apply additive character-database migrations and test backup/restore on a copy. Start with staff characters and audit-only kill events, enable rivalries and bounties next, and enable item loss last. Verify random-bot equipment regeneration cannot turn bot deaths into an item farm; exclude bot victims from drops until proven safe.

Log eligibility decisions, encounter IDs, and item GUID transitions. The kill switch must stop **new** drops immediately while keeping pickup, expiry returns, and recovery available. Do not remove escrow tables with outstanding claims. Advertise realm rules, especially soulbound transfer and equipped-item fallback, before enabling them for players.

## Decisions before live rollout

Confirm faction-only PvP versus free-for-all and the soulbound-transfer rule. Choose protected zones/items and whether hunter victories can take bag gear. Drop odds, rematch delays, escape conditions, wanted thresholds, and level bands are tuning values, not prerequisites for the first prototype.
