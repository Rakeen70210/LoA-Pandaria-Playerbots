local _, addon = ...
local stages = { QUEST_DETAIL = "Desc", QUEST_PROGRESS = "Prog", QUEST_COMPLETE = "Comp" }
local types = { F13 = "npc", F15 = "npc", F11 = "object" }
local zoneEvents = { PLAYER_ENTERING_WORLD = true, ZONE_CHANGED = true,
    ZONE_CHANGED_INDOORS = true, ZONE_CHANGED_NEW_AREA = true }
local frame = CreateFrame("Frame")
local settings, seen, history, previous, handle, busyUntil, soundKind, currentQuest
local nextAreaCheck, areaLocation, areaZone, pendingArea, areaReady, eventReady, previousAreaClip

local function say(text)
    DEFAULT_CHAT_FRAME:AddMessage("|cff70d9a5LoA Quest Voice:|r " .. text)
end

local function debugLine(text)
    if settings and settings.debug then say(text) end
end

local function speakerGUID(guid)
    -- LoA packs high type (12 bits), entry (20), and spawn counter (32).
    if type(guid) ~= "string" or #guid ~= 18 or not guid:match("^0[xX]%x+$") then return end
    local kind = types[guid:sub(3, 5):upper()]
    local entry = tonumber(guid:sub(6, 10), 16)
    if kind and entry > 0 then return kind .. ":" .. entry end
end

local function speaker(unit)
    return speakerGUID(UnitGUID(unit or "questnpc"))
end

local function dialogueKey(text)
    if type(text) ~= "string" then return "" end
    return (text:gsub("[ \t\r\n]+", " "):gsub("^ ", ""):gsub(" $", ""))
end

local function npcClip(who, channel, key)
    local pack = LoAQuestVoiceNPCDialogue
    local cast = pack and pack[channel] and who and pack[channel][who]
    return cast and key ~= "" and cast[key] or nil
end

local function stop()
    if handle and busyUntil and GetTime() < busyUntil and type(StopSound) == "function" then
        local ok, result = pcall(StopSound, handle)
        if ok and result ~= false then busyUntil = nil end
    end
    handle, soundKind = nil, nil
end

local function play(clip, kind)
    if busyUntil and GetTime() < busyUntil then return false, "previous clip still playing" end
    local ok, played, soundHandle = pcall(PlaySoundFile, "Interface\\AddOns\\" .. clip[1], "Master")
    -- Legacy builds may return nothing on success. Only treat explicit false or an error as failure.
    if not ok or played == false then return false, "PlaySoundFile rejected the clip (check sound and path)" end
    handle = type(soundHandle) == "number" and soundHandle > 0 and soundHandle or nil
    soundKind = kind
    busyUntil = GetTime() + clip[2] + 0.10
    return true, handle and "sound handle available" or "duration-only playback guard"
end

local instanceNames = { ["The Deadmines"] = "Deadmines" }
local function playableArea(key)
    local pack = LoAQuestVoiceAreas
    return pack and not (pack.excluded and pack.excluded[key]) and pack.clips[key]
end

local function canonicalArea(key)
    local aliases = LoAQuestVoiceAreas and LoAQuestVoiceAreas.aliases
    local canonical = (aliases and aliases[key]) or key
    if playableArea(canonical) then return canonical end
end

local function areaKey()
    local zone = GetRealZoneText()
    local sub = GetSubZoneText() or ""
    if IsInInstance and IsInInstance() then
        local name = GetInstanceInfo and GetInstanceInfo()
        if not name or name == "" then return end
        local mapName = instanceNames[name] or name
        if sub == "" and zone and zone ~= name and (instanceNames[zone] or zone) ~= mapName then sub = zone end
        zone = "@instance:" .. mapName
    end
    if not zone or zone == "" then return end
    local prefix = zone .. "|"
    local exact = prefix .. sub
    local location = canonicalArea(exact)
    if not location or sub == "" then
        -- Some named interiors supply minimap text but no distinct subzone text.
        local minimap = GetMinimapZoneText and GetMinimapZoneText()
        if minimap and minimap ~= "" then location = canonicalArea(prefix .. minimap) or location end
    end
    return location or exact, canonicalArea(prefix) or prefix
end

local function areaStatus(key)
    if not key then return "unavailable" end
    local status = not playableArea(key) and "no playable recording" or (seen[key] and "already heard" or "unheard")
    return key .. " (" .. status .. ")"
end

local function dialogueOpen()
    return (QuestFrame and QuestFrame:IsShown()) or (GossipFrame and GossipFrame:IsShown())
end

local function areaSound()
    return soundKind == "area" or soundKind == "areaReplay"
end

function addon.CurrentAreas()
    local location, zone = areaKey()
    return playableArea(zone) and zone or nil, location ~= zone and playableArea(location) and location or nil
end

function addon.ReplayArea(key)
    local clip = playableArea(key)
    if not clip then return false, "No playable recording for that location." end
    if dialogueOpen() or (soundKind == "quest" and busyUntil and GetTime() < busyUntil) then
        return false, "Wait for quest dialogue to finish before replaying narration."
    end
    if areaSound() then stop() end
    return play(clip, "areaReplay")
end

function addon.StopReplay()
    if soundKind ~= "areaReplay" then return "No library recording is playing." end
    stop()
    if busyUntil and GetTime() < busyUntil then
        return "This client cannot stop that recording. Wait for it to finish."
    end
    return "Playback stopped."
end

local function endAreaCheck()
    frame:SetScript("OnUpdate", nil)
    areaLocation, areaZone, pendingArea, eventReady = nil, nil, nil, nil
end

local function checkArea()
    local now = GetTime()
    if now < nextAreaCheck then return end
    nextAreaCheck = now + 0.5
    local location, zone = areaKey()
    if areaLocation ~= location or areaZone ~= zone then
        -- Keep the zone intro playing when only the subzone changes.
        if soundKind == "area" and (areaZone ~= zone or previousAreaClip ~= zone) then stop() end
        areaLocation, areaZone, pendingArea = location, zone, nil
        areaReady, eventReady = eventReady or (now + 1.5), nil
        debugLine("entered: " .. areaStatus(location) .. "; zone: " .. areaStatus(zone))
        if zone and not seen[zone] and playableArea(zone) then
            pendingArea = zone
        elseif location and not seen[location] and playableArea(location) then
            pendingArea = location
        end
    elseif eventReady and now >= eventReady then
        eventReady = nil
    end
    if not pendingArea or now < areaReady then return end
    -- A stale quest-event token must not block playback after the panes close.
    if dialogueOpen() or (busyUntil and now < busyUntil) then return end
    local ok, why = play(playableArea(pendingArea), "area")
    debugLine("area " .. pendingArea .. " (" .. why .. ")")
    if not ok then
        areaReady = now + 5
        return
    end
    seen[pendingArea], previousAreaClip = true, pendingArea
    if pendingArea == zone and location ~= zone and not seen[location] and playableArea(location) then
        pendingArea = location
    else
        pendingArea = nil
    end
end

local function scheduleArea()
    if settings and settings.areas and LoAQuestVoiceAreas then
        local now = GetTime()
        eventReady = now + 1.5
        nextAreaCheck = now
        frame:SetScript("OnUpdate", checkArea)
    end
end

local function lookup(who, key)
    if key:sub(1, 7) == "Gossip:" then
        local clip = npcClip(who, "gossip", key:sub(8))
        return clip, clip and "NPC dialogue" or "no NPC recording"
    end
    if key == "Greeting" then
        local greetings = LoAQuestVoiceGreetings
        local entry = who and greetings and greetings[who]
        return entry and entry.clip, entry and "greeting" or "no greeting recording"
    end
    local overrides = LoAQuestVoiceOverrides
    local exact = who and overrides and overrides[who .. ":" .. key]
    if type(exact) == "table" then return exact, "custom" end
    if exact == false or (overrides and overrides["*:" .. key] == false) then return nil, "baseline blocked" end
    local cast = LoAQuestVoiceCast
    local clip = who and cast and cast[who .. ":" .. key]
    if clip then return clip, "cast" end
    local baseline = LoAQuestVoiceBaseline
    clip = baseline and baseline.clips[key]
    if clip then return clip, "baseline" end
    local legacy = LoAQuestVoiceLegacy
    clip = legacy and legacy.clips[key]
    if clip then return clip, "legacy" end
    local world = LoAQuestVoiceWorld
    clip = world and world.clips[key]
    return clip, clip and "world" or "no recording"
end

local function close()
    if settings and not settings.continueQuests and previous and soundKind == "quest" then stop() end
    previous = nil
end

local stageText = { Desc = "GetQuestText", Prog = "GetProgressText", Comp = "GetRewardText" }
local function capture(api)
    local fn = _G[api]
    if type(fn) ~= "function" then return "" end
    local ok, value = pcall(fn)
    return ok and type(value) == "string" and value or ""
end

function addon.QuestHistory()
    return history or {}
end

function addon.StopQuest()
    if soundKind ~= "quest" or not busyUntil or GetTime() >= busyUntil then return "No quest recording is playing." end
    stop()
    return busyUntil and "This client did not stop the recording; wait for it to finish." or "Playback stopped."
end

function addon.ReplayQuest(index)
    local entry = history and history[index]
    if type(entry) ~= "table" then return false, "No history entry." end
    -- Re-resolve the original speaker/stage with current pack precedence; never save file paths.
    local clip, source = lookup(entry.speaker, entry.key)
    if not clip then return false, "Recording unavailable: " .. source end
    stop()
    local ok, why = play(clip, "quest")
    if ok then currentQuest = entry end
    return ok, why
end

function addon.CurrentQuest()
    return currentQuest
end

local function rememberQuest(context, id, stage, who, key, title, text)
    for i = #history, 1, -1 do
        if type(history[i]) ~= "table" or history[i].context == context then table.remove(history, i) end
    end
    title = title or capture("GetTitleText")
    local entry = { context = context, key = key, speaker = who, stage = stage,
        title = title ~= "" and title:sub(1, 256) or (id and ("Quest " .. id) or "Greeting"),
        text = (text or capture(stageText[stage])):sub(1, 12000) }
    table.insert(history, 1, entry)
    while #history > 100 do table.remove(history) end
    currentQuest = entry
    if addon.ShowQuestDialogue then addon.ShowQuestDialogue(1) end
end

local function greet(event)
    if areaSound() then stop() end
    if not settings or not settings.enabled then return end
    local who
    if event == "GOSSIP_SHOW" then who = speaker("npc") or speaker() else who = speaker() or speaker("npc") end
    local entry = LoAQuestVoiceGreetings and who and LoAQuestVoiceGreetings[who]
    local text = capture(event == "GOSSIP_SHOW" and "GetGossipText" or "GetGreetingText")
    local normalized = dialogueKey(text)
    local lower = normalized:lower()
    local key, clip, title
    -- Prefer a curated greeting only when its text matches the current page.
    if entry and lower:find(entry.opens, 1, true) and lower:find(entry.ends, 1, true) then
        key, clip, title = "Greeting", entry.clip, entry.title
    else
        key, clip = "Gossip:" .. normalized, npcClip(who, "gossip", normalized)
        title = UnitName and (UnitName("npc") or UnitName("questnpc")) or "NPC dialogue"
    end
    if not clip then close(); debugLine(event .. ": no text match for " .. (who or "unknown")); return end
    local context = who .. ":" .. key
    if previous == context then return end
    stop()
    local ok, why = play(clip, "quest")
    if ok then
        previous = context
        rememberQuest(context, nil, "Greeting", who, key, title, text)
    end
    debugLine(event .. " " .. context .. " (" .. why .. ")")
end

local npcChatEvents = { CHAT_MSG_MONSTER_SAY = true, CHAT_MSG_MONSTER_YELL = true,
    CHAT_MSG_MONSTER_WHISPER = true, CHAT_MSG_RAID_BOSS_WHISPER = true }

local function npcChat(event, text, guid)
    if not settings or not settings.enabled or not settings.npcChat then return end
    -- Never guess from a display name or target; many NPCs share names.
    local who = speakerGUID(guid)
    if not who or dialogueOpen() then return end
    local clip = npcClip(who, "chat", dialogueKey(text))
    if not clip then debugLine(event .. ": no text match for " .. who); return end
    if busyUntil and GetTime() < busyUntil then return end
    local ok, why = play(clip, "npcChat")
    debugLine(event .. " " .. who .. " (" .. why .. ")")
end

local function quest(event, stage)
    if areaSound() then stop() end
    if not settings or not settings.enabled then return end
    if stage == "Desc" and QuestGetAutoAccept and QuestIsFromAreaTrigger
       and QuestGetAutoAccept() and QuestIsFromAreaTrigger() then
        close()
        return
    end
    local id = GetQuestID and GetQuestID()
    if type(id) ~= "number" or id <= 0 then
        close()
        debugLine(event .. ": no quest ID")
        return
    end
    local who = speaker()
    local key = id .. ":" .. stage
    local context = (who or "unknown") .. ":" .. key
    local label = event .. " quest=" .. id .. " speaker=" .. (who or "unknown") .. " stage=" .. stage
    if previous == context then return end
    stop()
    previous = context
    local clip, source = lookup(who, key)
    if not clip then debugLine(label .. " " .. source); return end
    local ok, why = play(clip, "quest")
    if ok then rememberQuest(context, id, stage, who, key) end
    debugLine(label .. " " .. source .. " " .. (ok and clip[1] .. " (" .. why .. ")" or why))
end

local function command(message)
    local cmd = message:match("^%s*(.-)%s*$"):lower()
    if cmd == "on" or cmd == "off" then
        settings.enabled = cmd == "on"
        if not settings.enabled then
            previous = nil
            if soundKind == "quest" or soundKind == "npcChat" then stop() end
        end
        say(settings.enabled and "quest narration enabled" or "quest narration disabled")
    elseif cmd == "npc chat on" or cmd == "npc chat off" then
        settings.npcChat = cmd == "npc chat on"
        if not settings.npcChat and soundKind == "npcChat" then stop() end
        say(settings.npcChat and "NPC chat narration enabled" or "NPC chat narration disabled")
    elseif cmd == "area on" or cmd == "area off" then
        settings.areas = cmd == "area on"
        if settings.areas then
            endAreaCheck()
            scheduleArea()
        else
            endAreaCheck()
            if soundKind == "area" then stop() end
        end
        say(settings.areas and "area narration enabled" or "area narration disabled")
    elseif cmd == "history" and addon.ToggleQuestHistory then
        addon.ToggleQuestHistory()
    elseif cmd == "quest stop" then
        say(addon.StopQuest())
    elseif cmd == "continue on" or cmd == "continue off" then
        settings.continueQuests = cmd == "continue on"
        say(settings.continueQuests and "quests continue after closing dialogue" or "quests stop when dialogue closes")
    elseif cmd == "library" or cmd == "area library" then
        addon.ToggleLibrary()
    elseif cmd == "area test" then
        local areas = LoAQuestVoiceAreas
        local clip = areas and areas.clips[areas.test]
        if not clip then say("no area recordings loaded"); return end
        stop()
        local ok, why = play(clip, "area")
        say(ok and "area test clip requested (" .. why .. ")" or why)
    elseif cmd == "debug" then
        settings.debug = not settings.debug
        say(settings.debug and "debug on" or "debug off")
    elseif cmd == "test" then
        local baseline = LoAQuestVoiceBaseline
        local clip = baseline and baseline.clips[baseline.test]
        if not clip then say("no English baseline pack loaded"); return end
        stop()
        local ok, why = play(clip, "quest")
        say(ok and "test clip requested (" .. why .. ")" or why)
    elseif cmd == "status" then
        say((settings.npcChat and "NPC chat on" or "NPC chat off") .. "; " ..
            (LoAQuestVoiceNPCDialogue and "NPC dialogue pack loaded" or "no NPC dialogue pack loaded"))
        local baseline = LoAQuestVoiceBaseline
        say((settings.enabled and "quests on" or "quests off") .. "; " .. (baseline and baseline.label or "no baseline loaded"))
        local legacy = LoAQuestVoiceLegacy
        if legacy then say(legacy.label) end
        local world = LoAQuestVoiceWorld
        if world then say(world.label) end
        local areas = LoAQuestVoiceAreas
        say((settings.areas and "areas on" or "areas off") .. "; " .. (areas and areas.count .. " area intros" or "no area pack loaded"))
        if settings.debug then
            local location, zone = areaKey()
            debugLine("current area: " .. areaStatus(location) .. "; zone: " .. areaStatus(zone))
        end
    else
        say("/lqv history | quest stop | continue on/off | library | test | status | on | off | debug | npc chat on/off | area on/off | area test")
    end
end

addon.Command = command

function addon.NarrationOptions()
    return settings.enabled, settings.areas, settings.debug
end

frame:RegisterEvent("ADDON_LOADED")
frame:RegisterEvent("QUEST_FINISHED")
frame:RegisterEvent("QUEST_GREETING")
frame:RegisterEvent("GOSSIP_SHOW")
frame:RegisterEvent("GOSSIP_CLOSED")
for event in pairs(stages) do frame:RegisterEvent(event) end
for event in pairs(zoneEvents) do frame:RegisterEvent(event) end
for event in pairs(npcChatEvents) do frame:RegisterEvent(event) end
frame:SetScript("OnEvent", function(_, event, first, ...)
    if event == "ADDON_LOADED" then
        if first ~= "LoAQuestVoice" then return end
        LoAQuestVoiceSettings = type(LoAQuestVoiceSettings) == "table" and LoAQuestVoiceSettings or {}
        settings = LoAQuestVoiceSettings
        if settings.enabled == nil then settings.enabled = true end
        if settings.areas == nil then settings.areas = true end
        if settings.continueQuests == nil then settings.continueQuests = true end
        LoAQuestVoiceQuestHistory = type(LoAQuestVoiceQuestHistory) == "table" and LoAQuestVoiceQuestHistory or {}
        history = LoAQuestVoiceQuestHistory
        LoAQuestVoiceSeenAreas = type(LoAQuestVoiceSeenAreas) == "table" and LoAQuestVoiceSeenAreas or {}
        seen = LoAQuestVoiceSeenAreas
        SLASH_LOAQUESTVOICE1 = "/lqv"
        SlashCmdList.LOAQUESTVOICE = command
        if QuestFrame then QuestFrame:HookScript("OnHide", close) end
        if addon.CreateLauncher then addon.CreateLauncher() end
        frame:UnregisterEvent("ADDON_LOADED")
    elseif zoneEvents[event] then
        scheduleArea()
    elseif npcChatEvents[event] then
        npcChat(event, first, select(11, ...)) -- sender GUID is chat argument 12.
    elseif stages[event] then
        quest(event, stages[event])
    elseif event == "GOSSIP_SHOW" or event == "QUEST_GREETING" then
        greet(event)
    elseif event == "QUEST_FINISHED" then
        debugLine(event)
        close()
    elseif event == "GOSSIP_CLOSED" then
        close()
    end
end)
