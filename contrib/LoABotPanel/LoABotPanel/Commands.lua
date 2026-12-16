local _, panel = ...

-- { category, command, description, example (optional) }
panel.commands = {
    {"Manage", ".playerbots bot self", "Toggle AI for your logged-in character"},
    {"Manage", ".playerbots bot list", "List bots you control"},
    {"Manage", ".playerbots bot add", "Log in an alt by name", ".playerbots bot add AltName"},
    {"Manage", ".playerbots bot remove", "Log out a bot by name", ".playerbots bot remove AltName"},
    {"Manage", ".playerbots bot addclass", "Recruit a bot by class", ".playerbots bot addclass priest"},
    {"Movement", "follow", "Resume following you"},
    {"Movement", "stay", "Hold the current position"},
    {"Movement", "flee", "Retreat and regroup"},
    {"Movement", "runaway", "Move away from danger"},
    {"Movement", "summon", "Bring bots to you, where allowed"},
    {"Movement", "formation", "Inspect or change formation"},
    {"Movement", "rtsc", "Ranged target spell control"},
    {"Combat", "attack", "Attack your current target"},
    {"Combat", "co +dps assist", "Enable DPS assist in combat"},
    {"Combat", "tank attack", "Have a tank engage your target"},
    {"Combat", "pull", "Request a pull of your target"},
    {"Combat", "pull back", "Request a pull back to your position"},
    {"Combat", "pull rti", "Pull the marked target"},
    {"Combat", "max dps", "Switch to maximum damage"},
    {"Combat", "save mana", "Conserve mana"},
    {"Combat", "ready", "Ask bots to report readiness"},
    {"Combat", "rebuff", "Request a fresh buff pass"},
    {"Combat", "target", "Ask what the bot is targeting"},
    {"Combat", "attackers", "Report enemies attacking the bot"},
    {"Combat", "cast", "Cast a spell by name or link", "cast SpellName"},
    {"Combat", "castnc", "Cast a spell out of combat", "castnc SpellName"},
    {"Combat", "release", "Release the bot's spirit"},
    {"Combat", "revive", "Request spirit healer resurrection"},
    {"Group", "invite", "Ask the bot to invite you"},
    {"Group", "leave", "Ask the bot to leave the group"},
    {"Group", "give leader", "Ask the bot to pass group leadership"},
    {"Equipment", "inventory", "Query bot inventory"},
    {"Equipment", "equip", "Equip a linked item", "equip "},
    {"Equipment", "unequip", "Unequip a linked item", "unequip "},
    {"Equipment", "equip upgrade", "Ask the bot to equip upgrades"},
    {"Equipment", "repair", "Repair gear at a suitable vendor"},
    {"Equipment", "add all loot", "Queue nearby loot for collection"},
    {"Equipment", "ll", "Inspect or change loot rules"},
    {"Equipment", "qi", "Ask how the bot would use a linked item", "qi "},
    {"Quests", "quests", "Report the bot's quests"},
    {"Quests", "q", "Query a linked quest", "q "},
    {"Quests", "share", "Share a linked quest from the bot", "share "},
    {"Quests", "talk", "Interact with your selected NPC"},
    {"Quests", "accept", "Accept a quest from the selected NPC"},
    {"Quests", "rpg status", "Report what the RPG AI is doing"},
    {"Info", "help", "Ask the bot for its built-in help"},
    {"Info", "who", "Report basic bot information"},
    {"Info", "stats", "Inspect bot statistics"},
    {"Info", "talents", "Inspect bot talents or specializations"},
    {"Info", "talents spec list", "List the specs a bot can switch to"},
    {"Info", "talents spec", "Switch a bot's spec by name", "talents spec "},
    {"Info", "spells", "Report bot spells"},
    {"Info", "reputation", "Inspect bot reputation"},
    {"Strategies", "co ?", "List combat strategies"},
    {"Strategies", "nc ?", "List noncombat strategies"},
    {"Strategies", "de ?", "List strategies used while dead"},
    {"Strategies", "reset botAI", "Reset the bot's AI"},
    -- Legends features (mod_legends_bots); each needs its server switch.
    {"Party", ".legends recruit", "Invite nearby bots: 1 tank, 1 healer, 3 DPS"},
    {"Companion", ".legends companion bind", "Claim a random companion for this character"},
    {"Companion", ".legends companion bind <class> <role>", "Pick class, role (tank, healer, damage) or both",
        ".legends companion bind priest healer"},
    {"Companion", ".legends companion status", "Show your bound companion"},
    {"Companion", ".legends companion summon", "Bring your companion into your party"},
    {"Companion", ".legends companion dismiss", "Log your companion out"},
    {"Companion", ".legends companion memory", "Recall milestones you shared"},
    {"Companion", ".legends companion forget", "Erase shared memories (asks to confirm)"},
    {"Companion", ".legends companion release", "End the binding (asks to confirm)"},
    {"Companion", ".legends companion role tank", "Switch its role to tank (respecs out of combat)"},
    {"Companion", ".legends companion role healer", "Switch its role to healer"},
    {"Companion", ".legends companion role damage", "Switch its role to damage"},
    {"Companion", ".legends companion role any", "Clear the role; it keeps its current spec"},
    {"Chat", "where is the nearest innkeeper?", "Ask your companion: 3+ words ending in ?"},
    {"Chat", "what gear should I upgrade first?", "It checks your quests, gear and the realm's data"},
    {"Guide", ".legends companion guide lions pride inn", "Companion leads you to Goldshire's inn"},
    {"Guide", ".legends companion guide status", "Show guide progress"},
    {"Guide", ".legends companion guide stop", "Stop the guide"},
    {"Dungeon", ".legends dungeon start", "Bot tank clears the dungeon you are in"},
    {"Dungeon", ".legends dungeon routes", "List the dungeons Dungeon Clear can run"},
    {"Dungeon", ".legends dungeon start respec", "Switch a party bot to its tank spec",
        ".legends dungeon start respec "},
    {"Dungeon", ".legends dungeon status", "Show progress or what it waits for"},
    {"Dungeon", ".legends dungeon pause", "Pause the clear; bots follow you"},
    {"Dungeon", ".legends dungeon resume", "Continue a paused clear"},
    {"Dungeon", ".legends dungeon stop", "End the clear; bots follow you"},
    {"GM", ".legends dungeon check", "GM: check this instance against its route"},
    {"GM", ".legends dungeon path", "GM: ground path from you to x y z", ".legends dungeon path "},
    {"Sage", ".legends sage item", "Nearby vendors that sell an item", ".legends sage item "},
    {"Sage", ".legends sage quest", "Nearby NPCs that offer a quest", ".legends sage quest "},
    {"Sage", ".legends sage npc", "Where a nearby NPC stands", ".legends sage npc "},
    {"Orders", "follow me", "Exact order: follow (whisper or party)"},
    {"Orders", "stay here", "Exact order: hold this position"},
    {"Orders", "attack my target", "Exact order: attack your selection"},
    {"Orders", "cancel", "Drop your pending exact order"},
    {"Talk", "legends talk hello", "Private greeting from your bot (whisper)"},
    {"Talk", "legends talk thanks", "Thank your bot (whisper)"},
    {"Talk", "legends talk help", "Topics your bot knows (whisper)"},
}

-- `.legends` subcommands the panel may send to the server.
local legends = {recruit = true, companion = true, dungeon = true, sage = true}

-- Playerbot premade tank spec per class (AiPlayerbot.PremadeSpecName in playerbots.conf).
panel.tankSpecs = {
    WARRIOR = "prot pve", PALADIN = "prot pve", DRUID = "guardian pve",
    MONK = "brewmaster pve", DEATHKNIGHT = "blood pve",
}

-- The whisper that switches a bot to its tank spec, or an explanation.
function panel.TankCommand(classToken, level)
    local spec = panel.tankSpecs[classToken or ""]
    if not spec then return nil, "Only warriors, paladins, druids, monks and death knights can tank." end
    if (level or 0) < 10 then return nil, "A bot must be level 10 to choose a specialization." end
    return "talents spec " .. spec
end

function panel.Trim(text)
    return (text:match("^%s*(.-)%s*$"))
end

-- Return the chat route and recipient, or an explanation; never send on its own.
function panel.Route(command, scope, name, group)
    if command == "" then return nil, "Enter a command first." end
    if #command > 255 or command:find("%c") then
        return nil, "Use one command of at most 255 bytes."
    end
    if command:sub(1, 1) == "." then
        local botCommand = command:match("^%.playerbots%s+bot%s+(.+)$")
        local feature = command:lower():match("^%.legends%s+(%a+)") or ""
        -- Dot commands can fall back to visible chat on a server without them.
        if not botCommand and not legends[feature] then
            return nil, "Use .playerbots bot <command> or .legends recruit|companion|dungeon|sage."
        end
        return "SAY"
    end
    if command:sub(1, 1) == "/" then
        return nil, "Enter the bot command without /p or /w."
    end
    if command:lower():match("^legends%s+talk") then
        -- The server only recognizes the exact lowercase prefix, and only in whispers.
        if not command:match("^legends talk ") then return nil, "Type it as: legends talk <text>" end
        if scope ~= "whisper" then return nil, "Select Whisper and name one of your bots for legends talk." end
    end
    if scope == "whisper" then
        if name == "" or name:find("[%s%c|,]") then return nil, "Enter one bot name or use your target." end
        return "WHISPER", name
    end
    return group, "Join a group or select Whisper."
end
