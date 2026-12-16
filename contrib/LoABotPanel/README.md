# LoA Bot Panel

A client-only control panel for LoA Pandaria Playerbots on WoW 5.4.8 (interface 50400).

## Install and open

Copy the inner `LoABotPanel` folder to `Interface/AddOns/LoABotPanel` in the WoW client. If WoW was open during the first install, restart it so it discovers the new addon. Enable **LoA Bot Panel** on the character selection AddOns screen if needed. In game, type `/loabot` (or `/botpanel`). You can also bind **LoA Bot Panel → Open / close LoA Bot Panel** under Key Bindings.

## Use the panel

- **Toggle Self-Bot** toggles AI control of your current character; click it again to take control back. It still requires the server's self-bot permission (GM by default).
- **Add Alt / Remove Bot** uses the Name field. Adding an alt logs it in as a bot; if it isn't already grouped with you, invite it before using Group orders.
- **Group** sends quick orders through party, raid, or instance chat. Other players in that channel can see the orders. **Whisper to Name** sends to one character. **Use Target** fills the name and selects Whisper without sending anything.
- **Attack** orders an immediate attack on your current target. **Assist** enables the bot's combat DPS assist strategy.
- **Fill Party** sends `.legends recruit`. It invites nearby free bots toward one tank, one healer and three DPS. Be outdoors, solo or leading a normal party.
- **Companion** row sends `.legends companion ...` for the bound companion of the current character:
  - **Bind** claims a random companion.
  - **Call** summons it into your party.
  - **Dismiss** logs it out; it stays bound.
  - **Status** shows the binding.
  - **Memory** recalls shared milestones.
  - **Guide to Inn** has the summoned companion walk you to the Lion's Pride Inn in Goldshire.
  - Releasing the companion or erasing its memories is only in the Command Browser, and the server asks you to confirm.
  - The Command Browser also has `.legends companion bind <class> <role>` (for example `bind priest healer`; class, role or both; roles are tank, healer and damage) and `.legends companion role tank|healer|damage|any`. A role change respecs the companion once you are both out of combat; `any` clears the role and keeps its current spec.
  - To talk to your companion, whisper it or speak in party chat. Use a question of three or more words ending in `?`, for example `where is the nearest innkeeper?`. It answers from its own memory and checks the realm's data for NPCs, items, quests, your quest log and your gear. The Chat rows in the Command Browser are examples.
- **Dungeon** row sends `.legends dungeon start|status|pause|resume|stop`. Your bot tank clears the dungeon from where the party stands to the last boss, and the other bots fight. `.legends dungeon routes` (Command Browser) lists the Normal dungeons the server runs. Start inside the dungeon, leading a normal party with one bot tank and a healer, with all bots under your control. A follow or stay order to a bot pauses the clear.
- The Command Browser also has `.legends dungeon start respec <bot>`: the server switches a party bot to its tank spec and asks you to confirm with `... confirm`. Game masters get `.legends dungeon check` (this instance against its route) and `.legends dungeon path <x> <y> <z>` (ground path from you).
- **Make Tank** (Dungeon row) whispers your targeted bot, or the bot named in the Name box, to switch to its class's tank spec with `talents spec prot pve`, `guardian pve`, `brewmaster pve` or `blood pve`. The bot must be in your group or targeted, be level 10 or higher, and be out of combat. Warriors and paladins need a shield to tank well. To switch back, whisper the bot its old spec, for example `talents spec fury pve`. Other classes get an explanation and nothing is sent.
- The Command Browser also lists:
  - Sage lookups: `.legends sage item|quest|npc <id, name or link>`.
  - Exact chat orders: `follow me`, `stay here`, `attack my target` and `cancel`, by whisper or party.
  - Private `legends talk hello|thanks|help`. This must be whispered to one of your bots; the panel refuses to send it to the group.
- **Command Browser** filters by name, category, or description. Clicking a row puts the command or example in the editor without running it. Review and edit it, then click **Send** (or press Enter in the editor). For commands that need a linked item or quest, you can also send the command using normal WoW chat and shift-click the link there.
- The editor also accepts bot commands not in the catalog, and server commands in the `.playerbots bot ...` and `.legends recruit|companion|dungeon|sage ...` families (all `.legends` commands as of v1.3.0). It does not accept arbitrary slash or GM commands. The panel uses the server's current empty bot-command prefix; if you configure a prefix on the server, include it in commands typed into the editor.

The panel confirms that it *sent* an order, not that the server accepted it. Check normal chat for bot replies, permission errors, and usage.

The panel itself needs no server change. Each Legends feature needs its own server switch in `mod_legends_bots.conf`, or the server replies that it is unavailable:

- `LegendsBots.Recruit`
- `LegendsBots.Companion` and `LegendsBots.CompanionMemory`
- `LegendsBots.CompanionRoles` (class and role choice; also needs `LegendsBots.CompanionRoleStorage`)
- `LegendsBots.CompanionChat` (talking; also needs `LegendsBots.CompanionChatStorage` and the companion chat bridge service)
- `LegendsBots.Guide`
- `LegendsBots.DungeonClear`
- `LegendsBots.Sage`
- `LegendsBots.ChatOrders`
- `LegendsBots.Conversation`

## Development check

From this directory, run `lua5.1 test_panel.lua` to exercise the GUI wiring and command routing using mocked WoW APIs. This does not replace an in-client smoke test.
