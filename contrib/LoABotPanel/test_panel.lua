-- Lua 5.1 mock test. The game client must still be used to verify rendering.
local frames, sent = {}, {}
local methods = {}
for _, name in ipairs({"SetSize", "SetPoint", "ClearAllPoints", "SetWidth", "SetHeight",
    "SetBackdrop", "SetBackdropColor", "SetBackdropBorderColor", "SetTextColor", "SetTexture",
    "SetFrameStrata", "SetClampedToScreen", "SetMovable", "EnableMouse", "RegisterForDrag",
    "StartMoving", "StopMovingOrSizing", "SetAutoFocus", "SetMaxLetters", "SetJustifyH", "SetScrollChild",
    "UpdateScrollChildRect", "SetVerticalScroll", "SetHighlightTexture", "SetCursorPosition",
    "ClearFocus", "SetFocus", "HighlightText"}) do
    methods[name] = function() end
end
local function Widget(kind, name, parent)
    local frame = setmetatable({kind = kind, name = name, parent = parent, scripts = {}, shown = true, text = ""}, {__index = methods})
    table.insert(frames, frame)
    if name then _G[name] = frame end
    return frame
end
function methods:CreateFontString() return Widget("FontString", nil, self) end
function methods:CreateTexture() return Widget("Texture", nil, self) end
function methods:GetName() return self.name end
function methods:GetText() return self.text end
function methods:SetText(text)
    self.text = text
    if self.scripts.OnTextChanged then self.scripts.OnTextChanged(self) end
end
function methods:SetChecked(value) self.checked = value end
function methods:SetScript(event, callback) self.scripts[event] = callback end
function methods:Show() self.shown = true end
function methods:Hide() self.shown = false; if self.scripts.OnHide then self.scripts.OnHide(self) end end
function methods:IsShown() return self.shown end
function methods:Click() self.scripts.OnClick(self) end
CreateFrame = Widget
UIParent = Widget("Frame", "UIParent")
UISpecialFrames, SlashCmdList, tinsert = {}, {}, table.insert
LE_PARTY_CATEGORY_INSTANCE = 2
local channel, targetName
function IsInGroup(category) return category and channel == "INSTANCE_CHAT" or not category and channel ~= nil end
function IsInRaid() return channel == "RAID" end
function UnitIsPlayer(unit) return unit == "target" and targetName ~= nil end
local units = {} -- unit id -> {name, classToken, level}
function UnitName(unit)
    if unit == "target" then return targetName end
    return units[unit] and units[unit][1]
end
function UnitClass(unit)
    local info = unit == "target" and units.target or units[unit]
    return info and info[2], info and info[2]
end
function UnitLevel(unit) local info = units[unit]; return info and info[3] or 0 end
function UnitIsUnit(a, b) return a == b end
function GetNumGroupMembers() local n = 0; for k in pairs(units) do if k:match("^party") then n = n + 1 end end; return n + 1 end
function SendChatMessage(command, route, _, name) table.insert(sent, {command, route, name}) end

local panel = {}
assert(loadfile("LoABotPanel/Commands.lua"))("LoABotPanel", panel)
assert(loadfile("LoABotPanel/Panel.lua"))("LoABotPanel", panel)

local function Button(label, nth)
    local seen = 0
    for _, widget in ipairs(frames) do
        if widget.kind == "Button" and widget.text == label then
            seen = seen + 1
            if seen == (nth or 1) then return widget end
        end
    end
    error("Missing button: " .. label)
end
local function ExpectLast(command, route, name)
    local msg = assert(table.remove(sent), "No chat message sent")
    assert(msg[1] == command and msg[2] == route and msg[3] == name, "Incorrect chat dispatch for " .. command)
    assert(#sent == 0, "Unexpected extra chat dispatch")
end
local function CatalogRow(command)
    for _, widget in ipairs(frames) do
        if widget.kind == "FontString" and widget.text == command and widget.parent.kind == "Button" then
            return widget.parent
        end
    end
    error("Missing catalog row: " .. command)
end

SlashCmdList.LOABOTPANEL()
assert(LoABotPanelFrame:IsShown() and UISpecialFrames[1] == "LoABotPanelFrame")
assert(SLASH_LOABOTPANEL1 == "/loabot" and SLASH_LOABOTPANEL2 == "/botpanel")
assert(#sent == 0)
SlashCmdList.LOABOTPANEL()
assert(not LoABotPanelFrame:IsShown())
LoABotPanel_Toggle()
assert(LoABotPanelFrame:IsShown())
Button("Toggle Self-Bot"):Click()
ExpectLast(".playerbots bot self", "SAY")
Button("List My Bots"):Click()
ExpectLast(".playerbots bot list", "SAY")
Button("Add Alt"):Click()
assert(#sent == 0)
LoABotPanelName:SetText("  Testalt  ")
Button("Add Alt"):Click()
ExpectLast(".playerbots bot add Testalt", "SAY")
Button("Remove Bot"):Click()
ExpectLast(".playerbots bot remove Testalt", "SAY")
LoABotPanelName:SetText("*")
Button("Add Alt"):Click()
Button("Follow"):Click()
assert(#sent == 0)
for _, route in ipairs({"PARTY", "RAID", "INSTANCE_CHAT"}) do
    channel = route
    Button("Follow"):Click()
    ExpectLast("follow", route)
end
Button("Assist"):Click()
ExpectLast("co +dps assist", "INSTANCE_CHAT")
channel, targetName = nil, "Targetbot"
Button("Use Target"):Click()
assert(#sent == 0 and LoABotPanelName:GetText() == "Targetbot")
Button("Stay"):Click()
ExpectLast("stay", "WHISPER", "Targetbot")

local follow, pull = CatalogRow("follow"), CatalogRow("pull")
assert(follow:IsShown() and pull:IsShown())
LoABotPanelSearch:SetText("FOLLOW")
assert(follow:IsShown() and not pull:IsShown())
LoABotPanelSearch:SetText("%[")
assert(not follow:IsShown() and not pull:IsShown())
LoABotPanelSearch:SetText("")
follow:Click()
assert(#sent == 0 and LoABotPanelCommand:GetText() == "follow")
Button("Send"):Click()
ExpectLast("follow", "WHISPER", "Targetbot")
LoABotPanelCommand:SetText("nc ?")
LoABotPanelCommand.scripts.OnEnterPressed(LoABotPanelCommand)
ExpectLast("nc ?", "WHISPER", "Targetbot")

for _, invalid in ipairs({"", ".server shutdown", "/say foo", "follow\nattack", string.rep("x", 256)}) do
    LoABotPanelCommand:SetText(invalid)
    Button("Send"):Click()
    assert(#sent == 0)
end
LoABotPanelName:SetText("Two Names")
Button("Stay"):Click()
assert(#sent == 0)

-- Legends server commands go to the server regardless of scope.
for label, command in pairs({["Fill Party"] = ".legends recruit", Bind = ".legends companion bind",
    Call = ".legends companion summon", Dismiss = ".legends companion dismiss",
    Memory = ".legends companion memory", ["Guide to Inn"] = ".legends companion guide lions pride inn",
    Start = ".legends dungeon start", Pause = ".legends dungeon pause", Resume = ".legends dungeon resume",
    Stop = ".legends dungeon stop"}) do
    Button(label):Click()
    ExpectLast(command, "SAY")
end
Button("Status", 1):Click()
ExpectLast(".legends companion status", "SAY")
Button("Status", 2):Click()
ExpectLast(".legends dungeon status", "SAY")
for _, command in ipairs({".legends sage item 159", ".legends companion release confirm", ".LEGENDS Dungeon status",
    ".legends companion bind priest healer", ".legends companion role any", ".legends dungeon routes",
    ".legends dungeon start respec Brakk confirm", ".legends dungeon path 1 2 3"}) do
    LoABotPanelCommand:SetText(command)
    Button("Send"):Click()
    ExpectLast(command, "SAY")
end
for _, invalid in ipairs({".legends", ".legends talk hello", ".legendsrecruit", ".legends gm on"}) do
    LoABotPanelCommand:SetText(invalid)
    Button("Send"):Click()
    assert(#sent == 0, "sent " .. invalid)
end

-- legends talk is a whisper to one bot, with the exact lowercase prefix.
LoABotPanelName:SetText("Targetbot")
channel = "PARTY"
local function Scope(index) -- 1 = Group, 2 = Whisper to Name
    local n = 0
    for _, widget in ipairs(frames) do
        if widget.kind == "CheckButton" then
            n = n + 1
            if n == index then widget.scripts.OnClick(widget); return end
        end
    end
end
Scope(1)
LoABotPanelCommand:SetText("legends talk hello")
Button("Send"):Click()
assert(#sent == 0)
LoABotPanelCommand:SetText("follow me")
Button("Send"):Click()
ExpectLast("follow me", "PARTY")
Scope(2)
LoABotPanelCommand:SetText("legends talk hello")
Button("Send"):Click()
ExpectLast("legends talk hello", "WHISPER", "Targetbot")
LoABotPanelCommand:SetText("Legends talk hello")
Button("Send"):Click()
assert(#sent == 0)

local guide, dungeon = CatalogRow(".legends companion guide lions pride inn"), CatalogRow(".legends dungeon start")
LoABotPanelSearch:SetText("dungeon")
assert(dungeon:IsShown() and not guide:IsShown())
LoABotPanelSearch:SetText("")
CatalogRow(".legends sage item"):Click()
assert(#sent == 0 and LoABotPanelCommand:GetText() == ".legends sage item ")
assert(#panel.commands >= 70)

-- Every .legends command the server offers has a catalog row.
for _, command in ipairs({".legends companion bind <class> <role>", ".legends companion role tank",
    ".legends companion role healer", ".legends companion role damage", ".legends companion role any",
    ".legends dungeon routes", ".legends dungeon start respec", ".legends dungeon check", ".legends dungeon path"}) do
    CatalogRow(command)
end
CatalogRow(".legends companion bind <class> <role>"):Click()
assert(#sent == 0 and LoABotPanelCommand:GetText() == ".legends companion bind priest healer")
CatalogRow(".legends companion role any"):Click()
Button("Send"):Click()
ExpectLast(".legends companion role any", "SAY")

-- Companion chat is plain chat: whisper to the named companion, or the group.
CatalogRow("where is the nearest innkeeper?"):Click()
Button("Send"):Click()
ExpectLast("where is the nearest innkeeper?", "WHISPER", "Targetbot")
Scope(1)
Button("Send"):Click()
ExpectLast("where is the nearest innkeeper?", "PARTY")
Scope(2)

-- Make Tank whispers the class's tank spec to the target or a named group member.
assert(panel.TankCommand("WARRIOR", 20) == "talents spec prot pve")
assert(panel.TankCommand("DRUID", 85) == "talents spec guardian pve")
assert(panel.TankCommand("MONK", 90) == "talents spec brewmaster pve")
assert(panel.TankCommand("DEATHKNIGHT", 58) == "talents spec blood pve")
assert(panel.TankCommand("PALADIN", 10) == "talents spec prot pve")
assert(not panel.TankCommand("MAGE", 90) and not panel.TankCommand("WARRIOR", 9))
LoABotPanelName:SetText("")
targetName = nil
Button("Make Tank"):Click()
assert(#sent == 0)
units.party1, units.party2 = {"Brakk", "WARRIOR", 72}, {"Fizzle", "MAGE", 72}
LoABotPanelName:SetText("Brakk")
Button("Make Tank"):Click()
ExpectLast("talents spec prot pve", "WHISPER", "Brakk")
LoABotPanelName:SetText("Fizzle")
Button("Make Tank"):Click()
assert(#sent == 0)
LoABotPanelName:SetText("Stranger")
Button("Make Tank"):Click()
assert(#sent == 0)
LoABotPanelName:SetText("")
targetName, units.target = "Oakpaw", {"Oakpaw", "DRUID", 40}
Button("Make Tank"):Click()
ExpectLast("talents spec guardian pve", "WHISPER", "Oakpaw")
units.party1[3] = 8
LoABotPanelName:SetText("Brakk")
Button("Make Tank"):Click()
assert(#sent == 0)
print("LoA Bot Panel: mocked GUI, filtering, and command routing checks passed")
