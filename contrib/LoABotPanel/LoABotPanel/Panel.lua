local _, panel = ...
local frame, status, scope, groupButton, whisperButton, nameBox, commandBox
local prefix = "Interface\\"

local function SetStatus(text, problem)
    status:SetTextColor(problem and 1 or 0.52, problem and 0.50 or 0.86, problem and 0.38 or 0.72)
    status:SetText(text)
end

local function GroupChannel()
    if IsInGroup(LE_PARTY_CATEGORY_INSTANCE) then return "INSTANCE_CHAT" end
    if IsInRaid() then return "RAID" end
    if IsInGroup() then return "PARTY" end
end

local function Send(command)
    command = panel.Trim(command)
    local channel, target = panel.Route(command, scope, panel.Trim(nameBox:GetText()), GroupChannel())
    if not channel then SetStatus(target, true); return end
    SendChatMessage(command, channel, nil, channel == "WHISPER" and target or nil)
    local destination = channel == "WHISPER" and target or channel == "SAY" and "server" or "group"
    SetStatus("Sent to " .. destination .. ": " .. command .. "  (see chat for replies)")
end

local function SetScope(value)
    scope = value
    groupButton:SetChecked(value == "group")
    whisperButton:SetChecked(value == "whisper")
    SetStatus(value == "group" and "Bot commands go to your party, raid, or instance group."
        or "Bot commands go to the named character by whisper.")
end

local function SendAlt(verb)
    local name = panel.Trim(nameBox:GetText())
    if name == "" or name:find("[%s%c|,*]") then
        SetStatus("Enter one alt or bot name first.", true)
        return
    end
    Send(".playerbots bot " .. verb .. " " .. name)
end

local function Text(parent, x, y, text, font)
    local label = parent:CreateFontString(nil, "OVERLAY", font or "GameFontNormal")
    label:SetPoint("TOPLEFT", x, y)
    label:SetText(text)
    return label
end

local function Button(parent, x, y, width, label, click, tip)
    local button = CreateFrame("Button", nil, parent, "UIPanelButtonTemplate")
    button:SetSize(width, 26)
    button:SetPoint("TOPLEFT", x, y)
    button:SetText(label)
    button:SetScript("OnClick", click)
    if tip then
        button:SetScript("OnEnter", function(self)
            GameTooltip:SetOwner(self, "ANCHOR_TOP")
            GameTooltip:SetText(tip, 1, 1, 1, 1, true)
        end)
        button:SetScript("OnLeave", function() GameTooltip:Hide() end)
    end
    return button
end

local function Box(parent, id, x, y, width, max)
    local box = CreateFrame("EditBox", "LoABotPanel" .. id, parent, "InputBoxTemplate")
    box:SetPoint("TOPLEFT", x, y)
    box:SetSize(width, 26)
    box:SetAutoFocus(false)
    box:SetMaxLetters(max)
    box:SetScript("OnEscapePressed", function(self) self:ClearFocus() end)
    return box
end

local function Section(parent, y, title)
    Text(parent, 18, y, title, "GameFontNormalLarge")
    local rule = parent:CreateTexture(nil, "ARTWORK")
    rule:SetPoint("TOPLEFT", 18, y - 20)
    rule:SetSize(634, 1)
    rule:SetTexture(0.40, 0.58, 0.52, 0.4)
end

local function ScopeButton(x, label, value)
    local button = CreateFrame("CheckButton", nil, frame, "UICheckButtonTemplate")
    button:SetPoint("TOPLEFT", x, -195)
    button:SetSize(24, 24)
    Text(frame, x + 27, -201, label, "GameFontHighlight")
    button:SetScript("OnClick", function() SetScope(value) end)
    return button
end

-- The unit for a name: your target or a group member.
local function FindUnit(name)
    if UnitIsPlayer("target") and UnitName("target") == name then return "target" end
    local prefix, count = IsInRaid() and "raid" or "party", GetNumGroupMembers()
    for i = 1, count do
        local unit = prefix .. i
        if UnitName(unit) == name then return unit end
    end
end

local function MakeTank()
    local name = panel.Trim(nameBox:GetText())
    if name == "" and UnitIsPlayer("target") then name = UnitName("target") or "" end
    if name == "" or name:find("[%s%c|,*]") then
        SetStatus("Target the bot, or enter its name, first.", true)
        return
    end
    local unit = FindUnit(name)
    if not unit then SetStatus(name .. " must be your target or in your group.", true); return end
    if UnitIsUnit(unit, "player") then SetStatus("Make Tank is for bots, not your own character.", true); return end
    local _, classToken = UnitClass(unit)
    local command, problem = panel.TankCommand(classToken, UnitLevel(unit))
    if not command then SetStatus(name .. ": " .. problem, true); return end
    SendChatMessage(command, "WHISPER", nil, name)
    SetStatus("Asked " .. name .. " to switch to its tank spec (" .. command:sub(14) .. "). Check chat for its reply.")
end

-- One row of server-side Legends commands: a label, then buttons left to right.
local function LegendsRow(y, label, items)
    Text(frame, 18, y - 7, label, "GameFontHighlight")
    local x = 104
    for _, item in ipairs(items) do
        local command = item[3]
        Button(frame, x, y, item[2], item[1], function() Send(command) end, item[4])
        x = x + item[2] + 6
    end
end

local function BuildLegends()
    Section(frame, -266, "Companion & Dungeon Clear")
    local guideTip = "Your summoned companion walks you to the Lion's Pride Inn. Start near Goldshire, on foot, " ..
        "leading your party. Needs the server's Guide switch."
    LegendsRow(-296, "Companion", {
        {"Bind", 66, ".legends companion bind", "Claim a random companion for this character (one per character). " ..
            "To choose a class or role, use the Command Browser, e.g. .legends companion bind priest healer."},
        {"Call", 76, ".legends companion summon", "Summon your companion into your party. Be outdoors, out of combat, solo or party leader."},
        {"Dismiss", 76, ".legends companion dismiss", "Log your companion out. It stays bound to you."},
        {"Status", 70, ".legends companion status", "Show your companion. To talk to it, whisper or party-chat " ..
            "a question of 3+ words ending in ?"},
        {"Memory", 76, ".legends companion memory", "Recall milestones you and your companion shared."},
        {"Guide to Inn", 120, ".legends companion guide lions pride inn", guideTip},
    })
    local dungeonTip = "Works in the Normal dungeons listed by .legends dungeon routes. Lead a normal party inside " ..
        "with one bot tank and a healer, all bots under your control. Needs the server's Dungeon Clear switch."
    LegendsRow(-328, "Dungeon", {
        {"Start", 66, ".legends dungeon start", "Your bot tank clears the dungeon, from where the party stands to the last boss. " .. dungeonTip},
        {"Status", 76, ".legends dungeon status", "Current section, pulls, and what it is waiting for."},
        {"Pause", 76, ".legends dungeon pause", "Pause the clear; your bots follow you. A follow or stay order also pauses it."},
        {"Resume", 70, ".legends dungeon resume"},
        {"Stop", 76, ".legends dungeon stop", "End the clear; your bots follow you again."},
    })
    Button(frame, 498, -328, 100, "Make Tank", MakeTank, "Whisper your targeted bot (or the named one) to switch to " ..
        "its tank spec: Protection, Guardian, Brewmaster or Blood. Out of combat, level 10+. A warrior or paladin " ..
        "needs a shield to tank well. To switch back, whisper it e.g. talents spec fury pve.")
end

local function BuildCatalog()
    Section(frame, -366, "Command Browser")
    Text(frame, 18, -400, "Search", "GameFontHighlight")
    local search = Box(frame, "Search", 75, -393, 240, 90)
    local count = Text(frame, 336, -400, "", "GameFontDisable")
    local scroll = CreateFrame("ScrollFrame", "LoABotPanelScroll", frame, "UIPanelScrollFrameTemplate")
    scroll:SetPoint("TOPLEFT", 18, -425)
    scroll:SetSize(608, 138)
    local list = CreateFrame("Frame", nil, scroll)
    list:SetSize(608, 138)
    scroll:SetScrollChild(list)
    local rows = {}
    for i, record in ipairs(panel.commands) do
        local category, command, description, example = unpack(record)
        local row = CreateFrame("Button", nil, list)
        row:SetSize(608, 23)
        row:SetHighlightTexture(prefix .. "QuestFrame\\UI-QuestTitleHighlight", "ADD")
        -- Fixed one-line cells: overlong text is truncated instead of wrapping into the next row.
        local left = Text(row, 6, -5, command, "GameFontHighlightSmall")
        left:SetSize(236, 14)
        left:SetJustifyH("LEFT")
        local right = Text(row, 248, -5, description, "GameFontHighlightSmall")
        right:SetSize(268, 14)
        right:SetJustifyH("LEFT")
        local tag = Text(row, 522, -5, category, "GameFontDisableSmall")
        tag:SetSize(82, 14)
        tag:SetJustifyH("LEFT")
        row:SetScript("OnClick", function()
            commandBox:SetText(example or command)
            commandBox:SetFocus()
            if example and example:match("%S$") then
                commandBox:HighlightText()
            else
                commandBox:SetCursorPosition(#commandBox:GetText())
            end
            SetStatus("Command loaded. Review or edit it, then click Send.")
        end)
        rows[i] = {row, (category .. " " .. command .. " " .. description):lower()}
    end

    local function Filter()
        local term = panel.Trim(search:GetText()):lower()
        local shown = 0
        for _, item in ipairs(rows) do
            local row = item[1]
            if term == "" or item[2]:find(term, 1, true) then
                row:ClearAllPoints()
                row:SetPoint("TOPLEFT", 0, -23 * shown)
                row:Show()
                shown = shown + 1
            else
                row:Hide()
            end
        end
        list:SetHeight(math.max(138, 23 * shown))
        scroll:UpdateScrollChildRect()
        scroll:SetVerticalScroll(0)
        count:SetText(shown == 0 and "No matching commands" or shown .. " commands  |  Click a row to load it")
    end
    search:SetScript("OnTextChanged", Filter)
    Filter()
end

local function BuildPanel()
    frame = CreateFrame("Frame", "LoABotPanelFrame", UIParent)
    frame:SetSize(670, 674)
    frame:SetPoint("CENTER")
    frame:SetFrameStrata("DIALOG")
    frame:SetClampedToScreen(true)
    frame:SetMovable(true)
    frame:EnableMouse(true)
    frame:SetBackdrop({
        bgFile = prefix .. "Buttons\\WHITE8X8", edgeFile = prefix .. "Tooltips\\UI-Tooltip-Border",
        edgeSize = 15, insets = {left = 4, right = 4, top = 4, bottom = 4},
    })
    frame:SetBackdropColor(0.045, 0.080, 0.085, 0.98)
    frame:SetBackdropBorderColor(0.38, 0.67, 0.58, 1)
    tinsert(UISpecialFrames, frame:GetName())

    local header = CreateFrame("Frame", nil, frame)
    header:SetPoint("TOPLEFT", 8, -5)
    header:SetSize(617, 51)
    header:EnableMouse(true)
    header:RegisterForDrag("LeftButton")
    header:SetScript("OnDragStart", function() frame:StartMoving() end)
    header:SetScript("OnDragStop", function() frame:StopMovingOrSizing() end)
    Text(header, 10, -7, "LoA Bot Panel", "GameFontNormalHuge"):SetTextColor(0.61, 0.92, 0.79)
    Text(header, 10, -33, "PANDARIA  /  PLAYERBOT CONTROLS", "GameFontDisableSmall")
    local close = CreateFrame("Button", nil, frame, "UIPanelCloseButton")
    close:SetPoint("TOPRIGHT", -3, -3)
    close:SetScript("OnClick", function() frame:Hide() end)
    frame:SetScript("OnHide", function() frame:StopMovingOrSizing() end)

    Section(frame, -63, "Character & Alt Management")
    Button(frame, 18, -91, 135, "Toggle Self-Bot", function() Send(".playerbots bot self") end,
        "Hand this character to the AI. Click again to take control back. Server permissions still apply.")
    Button(frame, 160, -91, 100, "List My Bots", function() Send(".playerbots bot list") end)
    Button(frame, 267, -91, 100, "Fill Party", function() Send(".legends recruit") end,
        "Invite nearby free bots toward 1 tank, 1 healer and 3 DPS. Be outdoors, solo or leading a normal party.")
    Text(frame, 18, -131, "Name", "GameFontHighlight")
    nameBox = Box(frame, "Name", 72, -124, 167, 64)
    nameBox:SetScript("OnEnterPressed", function(self) self:ClearFocus() end)
    Button(frame, 247, -124, 96, "Use Target", function()
        if not UnitIsPlayer("target") then SetStatus("Target a player character first.", true); return end
        nameBox:SetText(UnitName("target") or "")
        nameBox:ClearFocus()
        SetScope("whisper")
    end, "Use your targeted character's name and switch to Whisper. This does not send a command.")
    Button(frame, 350, -124, 103, "Add Alt", function() SendAlt("add") end)
    Button(frame, 460, -124, 105, "Remove Bot", function() SendAlt("remove") end)

    Section(frame, -164, "Quick Orders")
    groupButton = ScopeButton(18, "Group", "group")
    whisperButton = ScopeButton(120, "Whisper to Name", "whisper")
    local quick = {
        {"Follow", "follow"}, {"Stay", "stay"}, {"Attack", "attack"},
        {"Assist", "co +dps assist", "Enable DPS assist; Attack orders an immediate attack."},
        {"Summon", "summon"}, {"Ready?", "ready"},
    }
    for i, item in ipairs(quick) do
        local command = item[2]
        Button(frame, 18 + 106 * (i - 1), -228, 98, item[1], function() Send(command) end, item[3] or command)
    end

    Text(frame, 18, -579, "Command", "GameFontHighlight")
    commandBox = Box(frame, "Command", 91, -572, 474, 255)
    commandBox:SetScript("OnEnterPressed", function(self) self:ClearFocus(); Send(self:GetText()) end)
    Button(frame, 573, -572, 79, "Send", function() commandBox:ClearFocus(); Send(commandBox:GetText()) end)
    Text(frame, 18, -607, "Orders use the selected scope. .playerbots bot and .legends commands go to the server.", "GameFontDisableSmall")
    status = Text(frame, 18, -630, "", "GameFontHighlightSmall")
    status:SetWidth(632)
    status:SetJustifyH("LEFT")
    BuildLegends()
    BuildCatalog()
    SetScope("group")
end

function LoABotPanel_Toggle()
    if not frame then BuildPanel()
    elseif frame:IsShown() then frame:Hide()
    else frame:Show() end
end

BINDING_HEADER_LOABOTPANEL = "LoA Bot Panel"
BINDING_NAME_LOABOTPANEL_TOGGLE = "Open / close LoA Bot Panel"
SLASH_LOABOTPANEL1 = "/loabot"
SLASH_LOABOTPANEL2 = "/botpanel"
SlashCmdList.LOABOTPANEL = LoABotPanel_Toggle
