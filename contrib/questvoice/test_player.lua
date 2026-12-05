-- Run from the repository root with Lua 5.1.
local hooks, registered, log, sounds, stopped = {}, {}, {}, {}, {}
local now, id, guid, canStop = 1, 7, "0xF130E123DEADBEEF", true
local rejectSound, paneVisible, inInstance = false, false, false
local zone, subzone, instanceName = "Jade Forest", "Landing", "The Deadmines"
local minimap
SlashCmdList = {}
DEFAULT_CHAT_FRAME = { AddMessage = function(_, text) log[#log + 1] = text end }
QuestFrame = {
    HookScript = function(_, event, fn) hooks[event] = fn end,
    IsShown = function() return paneVisible end,
}
function CreateFrame()
    return {
        RegisterEvent = function(_, name) registered[name] = true end,
        UnregisterEvent = function(_, name) registered[name] = nil end,
        SetScript = function(_, name, fn) hooks[name] = fn end,
    }
end
local eventFrameFactory = CreateFrame
local gossipGuid
function UnitGUID(token)
    assert(token == "questnpc" or token == "npc")
    if token == "npc" then return gossipGuid end
    return guid
end
function GetQuestID() return id end
function GetTime() return now end
function GetRealZoneText() return zone end
function GetSubZoneText() return subzone end
function GetMinimapZoneText() return minimap end
function IsInInstance() return inInstance end
function GetInstanceInfo() return instanceName end
function PlaySoundFile(path, channel)
    assert(channel == "Master")
    if rejectSound then return false end
    sounds[#sounds + 1] = path:match("[^\\]+$")
    if canStop then return true, #sounds end
end
function StopSound(handle) stopped[#stopped + 1] = handle end

LoAQuestVoiceBaseline = { label = "tests", test = "7:Desc", clips = {
    ["7:Desc"] = {"offer.ogg", 1}, ["7:Prog"] = {"progress.ogg", 1}, ["7:Comp"] = {"complete.ogg", 1},
    ["8:Desc"] = {"next.ogg", 1}, ["9:Desc"] = {"blocked.ogg", 1},
} }
LoAQuestVoiceOverrides = {
    ["npc:57635:7:Desc"] = {"custom.ogg", 1}, -- F13 entry 0E123 regardless of counter
    ["npc:2:7:Comp"] = {"receiver.ogg", 1},
    ["object:3:7:Prog"] = {"object.ogg", 1},
    ["npc:2:8:Desc"] = false,
    ["*:9:Desc"] = false,
}
local addon = {}
local function reload()
    assert(loadfile("contrib/questvoice/LoAQuestVoice/Player.lua"))("LoAQuestVoice", addon)
    hooks.OnEvent(nil, "ADDON_LOADED", "LoAQuestVoice")
end
local function fire(event)
    assert(registered[event], event)
    hooks.OnEvent(nil, event)
end
local function expect(n, filename)
    assert(#sounds == n, "expected " .. n .. " plays, got " .. #sounds)
    assert(sounds[n] == filename, tostring(sounds[n]))
end

reload()
assert(LoAQuestVoiceSettings.continueQuests == true)
SlashCmdList.LOAQUESTVOICE("continue off") -- exercise legacy close behavior first
assert(SLASH_LOAQUESTVOICE1 == "/lqv")
SlashCmdList.LOAQUESTVOICE("debug")
fire("QUEST_DETAIL"); expect(1, "custom.ogg")
fire("QUEST_DETAIL"); expect(1, "custom.ogg")
guid = "0xF1300002FFFFFFFF"
fire("QUEST_COMPLETE"); expect(2, "receiver.ogg")
assert(stopped[1] == 1)
id = 8
fire("QUEST_DETAIL"); expect(2, "receiver.ogg")
assert(log[#log]:match("baseline blocked"))
guid = nil
fire("QUEST_DETAIL"); expect(3, "next.ogg")
id = 9
fire("QUEST_DETAIL"); expect(3, "next.ogg")
assert(log[#log]:match("baseline blocked"))
id, guid = 7, "0xF1100003DEADBEEF"
fire("QUEST_PROGRESS"); expect(4, "object.ogg")
hooks.OnHide()
fire("QUEST_PROGRESS"); expect(5, "object.ogg")
fire("QUEST_FINISHED")
assert(#stopped == 5)
guid = nil
fire("QUEST_COMPLETE"); expect(6, "complete.ogg")
fire("QUEST_FINISHED")
canStop = false
fire("QUEST_DETAIL"); expect(7, "offer.ogg")
fire("QUEST_PROGRESS"); expect(7, "offer.ogg")
assert(log[#log]:match("previous clip still playing"))
fire("QUEST_FINISHED")
now = now + 2
fire("QUEST_PROGRESS"); expect(8, "progress.ogg")
SlashCmdList.LOAQUESTVOICE("off")
reload()
now = now + 2
fire("QUEST_DETAIL"); expect(8, "progress.ogg")
SlashCmdList.LOAQUESTVOICE("on")
id = 0
fire("QUEST_DETAIL"); expect(8, "progress.ogg")
assert(log[#log]:match("no quest ID"))
id = 123
fire("QUEST_DETAIL"); expect(8, "progress.ogg")
assert(log[#log]:match("no recording"))
rejectSound = true
SlashCmdList.LOAQUESTVOICE("test"); expect(8, "progress.ogg")
assert(log[#log]:match("rejected"))
rejectSound = false
SlashCmdList.LOAQUESTVOICE("test"); expect(9, "offer.ogg")
local function tick(seconds)
    now = now + seconds
    if hooks.OnUpdate then hooks.OnUpdate() end
end

LoAQuestVoiceAreas = { count = 8, test = "Jade Forest|", clips = {
    ["Jade Forest|"] = {"forest.ogg", 2},
    ["Jade Forest|Village"] = {"village.ogg", 2},
    ["Valley|"] = {"valley.ogg", 2},
    ["Valley|Harbour"] = {"harbour.ogg", 2},
    ["Valley|Hills"] = {"hills.ogg", 2},
    ["@instance:Deadmines|"] = {"mine.ogg", 2},
    ["@instance:Deadmines|Docks"] = {"mine-docks.ogg", 2},
    ["@instance:Deadmines|Old Dock"] = {"technical.ogg", 2},
}, aliases = { ["Lower Valley|Harbour"] = "Valley|Harbour" },
   excluded = { ["@instance:Deadmines|Old Dock"] = true } }
canStop = true
reload()
fire("PLAYER_ENTERING_WORLD")
tick(1); expect(9, "offer.ogg")
tick(1); expect(10, "forest.ogg")
assert(LoAQuestVoiceSeenAreas["Jade Forest|"])
id = 7
paneVisible = true
fire("QUEST_DETAIL"); expect(11, "offer.ogg")
assert(stopped[#stopped] == 10)
subzone = "Village"
fire("ZONE_CHANGED")
tick(2); expect(11, "offer.ogg")
paneVisible = false
fire("QUEST_FINISHED")
tick(0.5); expect(12, "village.ogg")
assert(LoAQuestVoiceSeenAreas["Jade Forest|Village"])
reload()
fire("PLAYER_ENTERING_WORLD")
tick(2); expect(12, "village.ogg")
zone, subzone, inInstance = "Valley", "", true
instanceName = "Some Other Dungeon"
fire("ZONE_CHANGED_NEW_AREA")
tick(2); expect(12, "village.ogg")
inInstance, minimap = false, "Harbour"
SlashCmdList.LOAQUESTVOICE("area off")
fire("ZONE_CHANGED_NEW_AREA")
tick(2); expect(12, "village.ogg")
SlashCmdList.LOAQUESTVOICE("area test"); expect(13, "forest.ogg")
assert(not LoAQuestVoiceSeenAreas["Valley|"])
SlashCmdList.LOAQUESTVOICE("area on")
tick(3); expect(14, "valley.ogg")
assert(LoAQuestVoiceSeenAreas["Valley|"])
tick(1); expect(14, "valley.ogg")
tick(2); expect(15, "harbour.ogg")
assert(LoAQuestVoiceSeenAreas["Valley|Harbour"])
zone, subzone, minimap = "Lower Valley", "Harbour", nil
fire("ZONE_CHANGED_NEW_AREA")
tick(2); expect(15, "harbour.ogg")
assert(not LoAQuestVoiceSeenAreas["Lower Valley|Harbour"])
inInstance, instanceName, zone, subzone = true, "The Deadmines", "The Deadmines", ""
fire("PLAYER_ENTERING_WORLD")
tick(3); expect(16, "mine.ogg")
assert(LoAQuestVoiceSeenAreas["@instance:Deadmines|"])
subzone = "Docks"
fire("ZONE_CHANGED_INDOORS")
tick(2); expect(16, "mine.ogg") -- the zone intro should not be interrupted
tick(0.5); expect(17, "mine-docks.ogg")
assert(LoAQuestVoiceSeenAreas["@instance:Deadmines|Docks"])
subzone = "Old Dock"
fire("ZONE_CHANGED_INDOORS")
tick(3); expect(17, "mine-docks.ogg")
assert(not LoAQuestVoiceSeenAreas["@instance:Deadmines|Old Dock"])
-- Simulate missing quest-close and zone-change events, then a rejected sound request.
paneVisible = true
fire("QUEST_DETAIL"); expect(18, "offer.ogg")
inInstance, zone, subzone = false, "Valley", "Hills"
tick(1); expect(18, "offer.ogg")
tick(2); expect(18, "offer.ogg")
paneVisible, rejectSound = false, true
tick(0.5); expect(18, "offer.ogg")
assert(not LoAQuestVoiceSeenAreas["Valley|Hills"])
assert(log[#log]:match("rejected"))
rejectSound = false
tick(5); expect(19, "hills.ogg")
assert(LoAQuestVoiceSeenAreas["Valley|Hills"])
SlashCmdList.LOAQUESTVOICE("status")
assert(log[#log]:find("Valley|Hills (already heard)", 1, true))

assert(loadfile("contrib/questvoice/LoAQuestVoice/Library.lua"))("LoAQuestVoice", addon)
local zoneKey, subKey = addon.CurrentAreas()
assert(zoneKey == "Valley|" and subKey == "Valley|Hills")
assert(#addon.SearchAreas(" valley HILLS ") == 1)
assert(addon.SearchAreas("valley hills")[1].key == subKey)
assert(addon.SearchAreas("deadmines docks")[1].key == "@instance:Deadmines|Docks")
assert(#addon.SearchAreas("old dock") == 0 and #addon.SearchAreas("[%") == 0)
local toggleCalls = 0
local realToggle = addon.ToggleLibrary
addon.ToggleLibrary = function() toggleCalls = toggleCalls + 1 end
SlashCmdList.LOAQUESTVOICE("library")
assert(toggleCalls == 1)
addon.ToggleLibrary = realToggle

SlashCmdList.LOAQUESTVOICE("area off")
assert(addon.ReplayArea(subKey)); expect(20, "hills.ogg") -- replay a heard location
assert(addon.StopReplay() == "Playback stopped.")
LoAQuestVoiceSeenAreas["Jade Forest|Village"] = nil
assert(addon.ReplayArea("Jade Forest|Village")); expect(21, "village.ogg") -- replay remotely
assert(not LoAQuestVoiceSeenAreas["Jade Forest|Village"])
paneVisible = true
assert(not addon.ReplayArea(zoneKey)); expect(21, "village.ogg")
id = 8
fire("QUEST_DETAIL"); expect(22, "next.ogg")
assert(stopped[#stopped] == 21)
assert(not addon.ReplayArea("@instance:Deadmines|Old Dock"))

-- Exercise the window wiring without depending on the modern client UI API.
local widgets = {}
local widget = {}
function widget:SetScript(event, handler) self.scripts[event] = handler end
function widget:Show() self.visible = true; if self.scripts.OnShow then self.scripts.OnShow(self) end end
function widget:Hide() self.visible = false; if self.scripts.OnHide then self.scripts.OnHide(self) end end
function widget:IsShown() return self.visible end
function widget:SetText(text) self.text = text end
function widget:GetText() return self.text or "" end
function widget:GetName() return self.name end
function widget:Enable() self.enabled = true end
function widget:Disable() self.enabled = false end
for _, name in ipairs({"SetSize", "SetPoint", "SetFrameStrata", "SetClampedToScreen", "SetMovable", "EnableMouse",
    "RegisterForDrag", "StartMoving", "StopMovingOrSizing", "SetBackdrop", "SetWidth", "SetJustifyH",
    "SetAutoFocus", "SetMaxLetters", "ClearFocus", "SetJustifyV", "SetScrollChild", "SetHeight",
    "SetVerticalScroll"}) do widget[name] = function() end end
function widget:GetStringHeight() return 16 end
function CreateFrame(kind, name)
    local w = setmetatable({ scripts = {}, name = name, kind = kind }, { __index = widget })
    widgets[#widgets + 1] = w
    return w
end
function widget:CreateFontString() return CreateFrame("FontString") end
function widget:GetFontString() return CreateFrame("FontString") end
local uiFrameFactory = CreateFrame
local function findWidget(kind, text)
    for _, w in ipairs(widgets) do
        if w.kind == kind and (not text or w.text == text) then return w end
    end
    error("widget not found: " .. kind .. " " .. tostring(text))
end
UIParent, UISpecialFrames = {}, {}
paneVisible = false
fire("QUEST_FINISHED")
addon.CreateLauncher()
addon.CreateLauncher()
assert(#widgets == 1)
local launcher = findWidget("Button", "LoA Voice")
launcher.scripts.OnClick(launcher)
assert(UISpecialFrames[1] == "LoAQuestVoiceLibrary")
assert(findWidget("Frame"):IsShown())
assert(findWidget("Button", "Play Current Zone").enabled)
local search = findWidget("EditBox")
search:SetText("jade village")
search.scripts.OnTextChanged(search)
local row = findWidget("Button", "Village - Jade Forest")
assert(row:IsShown()); row.scripts.OnClick(row); expect(23, "village.ogg")
assert(not LoAQuestVoiceSeenAreas["Jade Forest|Village"])
local auto = findWidget("Button", "Area Autoplay: Off")
auto.scripts.OnClick(auto)
assert(LoAQuestVoiceSettings.areas and auto.text == "Area Autoplay: On")
auto.scripts.OnClick(auto)
assert(not LoAQuestVoiceSettings.areas)
local quests = findWidget("Button", "Quest Voice: On")
quests.scripts.OnClick(quests)
assert(not LoAQuestVoiceSettings.enabled and quests.text == "Quest Voice: Off")
launcher.scripts.OnClick(launcher)
assert(not findWidget("Frame"):IsShown())
LoAQuestVoiceLegacy = { label = "legacy tests", clips = {
    ["8325:Desc"] = {"sunstrider.ogg", 1}, ["7:Desc"] = {"not-preferred.ogg", 1},
    ["9:Desc"] = {"still-blocked.ogg", 1},
} }
SlashCmdList.LOAQUESTVOICE("on")
local legacyStatusLine = #log + 3
SlashCmdList.LOAQUESTVOICE("status")
assert(log[legacyStatusLine]:match("legacy tests"))
canStop, guid, id = true, nil, 8325
fire("QUEST_DETAIL"); expect(24, "sunstrider.ogg")
id = 7
fire("QUEST_DETAIL"); expect(25, "offer.ogg")
id = 9
fire("QUEST_DETAIL"); expect(25, "offer.ogg")
LoAQuestVoiceWorld = { label = "world tests", clips = {
    ["42:Desc"] = {"world-offer.ogg", 1}, ["42:Prog"] = {"world-progress.ogg", 1},
    ["42:Comp"] = {"world-complete.ogg", 1}, ["8325:Desc"] = {"not-preferred.ogg", 1},
    ["7:Desc"] = {"not-preferred.ogg", 1}, ["9:Desc"] = {"still-blocked.ogg", 1},
} }
id = 42
fire("QUEST_DETAIL"); expect(26, "world-offer.ogg")
fire("QUEST_PROGRESS"); expect(27, "world-progress.ogg")
fire("QUEST_COMPLETE"); expect(28, "world-complete.ogg")
id = 8325
fire("QUEST_DETAIL"); expect(29, "sunstrider.ogg")
id = 7
fire("QUEST_DETAIL"); expect(30, "offer.ogg")
id = 9
fire("QUEST_DETAIL"); expect(30, "offer.ogg")
SlashCmdList.LOAQUESTVOICE("continue on")
local shown = 0
addon.ShowQuestDialogue = function(index) assert(index == 1); shown = shown + 1 end
function GetTitleText() return "Quest in progress" end
function GetQuestText() return "Offer text remains after the pane closes." end
function GetProgressText() return "Progress text." end
function GetRewardText() return "Turn-in text." end
id, guid = 7, "0xF130E123DEADBEEF"
fire("QUEST_DETAIL"); expect(31, "custom.ogg")
local stopCount = #stopped
hooks.OnHide()
fire("QUEST_FINISHED")
assert(#stopped == stopCount and shown == 1)
assert(addon.QuestHistory()[1].text == GetQuestText())
id, guid = 42, nil
fire("QUEST_COMPLETE"); expect(32, "world-complete.ogg")
assert(addon.QuestHistory()[1].text == GetRewardText() and #stopped == stopCount + 1)
assert(addon.ReplayQuest(2)); expect(33, "custom.ogg")
assert(addon.QuestHistory()[1].stage == "Comp")
assert(addon.StopQuest() == "Playback stopped.")
CreateFrame = eventFrameFactory
reload()
assert(addon.QuestHistory()[2].title == "Quest in progress")
canStop = false
assert(addon.ReplayQuest(2)); expect(34, "custom.ogg")
assert(addon.StopQuest():match("did not stop"))
assert(not addon.ReplayQuest(1)); expect(34, "custom.ogg")
CreateFrame = uiFrameFactory
canStop = true
now = now + 2
assert(loadfile("contrib/questvoice/LoAQuestVoice/QuestHistory.lua"))("LoAQuestVoice", addon)
SlashCmdList.LOAQUESTVOICE("history")
assert(UISpecialFrames[#UISpecialFrames] == "LoAQuestVoiceQuestHistoryFrame")
assert(findWidget("FontString", "Turn-in text.").text == GetRewardText())
findWidget("Button", "Older").scripts.OnClick()
assert(findWidget("FontString", GetQuestText()))
findWidget("Button", "Replay").scripts.OnClick(); expect(35, "custom.ogg")
findWidget("Button", "Stop").scripts.OnClick()
assert(#stopped > stopCount)
local solanian = "0xF1303BB7DEADBEEF" -- entry 15287, a nonmatching speaker
LoAQuestVoiceGreetings = { ["npc:15295"] = {
    title = "Well Watcher Solanian", opens = "the sunspire held", ends = "before it masters you",
    clip = {"greeting.ogg", 8},
} }
LoAQuestVoiceCast = { ["npc:15295:8330:Desc"] = {"solanian.ogg", 8} }
local greetingText = "The Sunspire held a beautiful vantage. Master magic before it masters you."
function GetGossipText() return greetingText end
function GetGreetingText() return greetingText end
guid, gossipGuid = nil, solanian
fire("GOSSIP_SHOW"); expect(35, "custom.ogg")
solanian = "0xF1303BBFDEADBEEF"
gossipGuid = solanian
fire("GOSSIP_SHOW"); expect(36, "greeting.ogg")
fire("GOSSIP_SHOW"); expect(36, "greeting.ogg")
assert(addon.QuestHistory()[1].stage == "Greeting" and addon.QuestHistory()[1].text == greetingText)
local greetingStopCount = #stopped
fire("GOSSIP_CLOSED")
assert(#stopped == greetingStopCount)
id, guid = 8330, solanian
fire("QUEST_DETAIL"); expect(37, "solanian.ogg")
assert(stopped[#stopped] == 36)
assert(addon.ReplayQuest(2)); expect(38, "greeting.ogg")
fire("QUEST_GREETING"); expect(39, "greeting.ogg")
fire("QUEST_GREETING"); expect(39, "greeting.ogg")
fire("QUEST_FINISHED")
greetingText = "This is a different greeting."
fire("QUEST_GREETING"); expect(39, "greeting.ogg")
LoAQuestVoiceNPCDialogue = {
    gossip = { ["npc:15295"] = {
        ["This is a different greeting."] = {"alternative.ogg", 1},
        ["Follow-up page."] = {"followup.ogg", 1},
    } },
    chat = { ["npc:15295"] = { ["Stand back!"] = {"warning.ogg", 1} } },
}
greetingText = "  This is a different\n greeting.  "
fire("GOSSIP_SHOW"); expect(40, "alternative.ogg")
fire("GOSSIP_SHOW"); expect(40, "alternative.ogg")
greetingText = "Follow-up page."
fire("GOSSIP_SHOW"); expect(41, "followup.ogg")
assert(addon.ReplayQuest(2)); expect(42, "alternative.ogg")
fire("GOSSIP_CLOSED")
local function chat(g)
    hooks.OnEvent(nil, "CHAT_MSG_MONSTER_YELL", "Stand back!", "Well Watcher Solanian",
        nil, nil, nil, nil, nil, nil, nil, nil, 123, g)
end
now = now + 2
chat(solanian); expect(42, "alternative.ogg") -- chat requires opt-in
SlashCmdList.LOAQUESTVOICE("npc chat on")
chat(nil); chat("0xF1303BB7DEADBEEF"); expect(42, "alternative.ogg")
chat(solanian); expect(43, "warning.ogg")
chat(solanian); expect(43, "warning.ogg") -- no overlap
SlashCmdList.LOAQUESTVOICE("npc chat off")
assert(stopped[#stopped] == 43)
print("Quest, NPC dialogue, continuation/history/replay, area player, and library tests passed")
