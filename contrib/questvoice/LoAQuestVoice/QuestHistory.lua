local _, addon = ...
local panel, refresh
local selected = 1
local stages = { Desc = "Offer", Prog = "Progress", Comp = "Turn-in", Greeting = "Greeting" }

local function build()
    local frame = CreateFrame("Frame", "LoAQuestVoiceQuestHistoryFrame", UIParent)
    frame:SetSize(480, 244)
    frame:SetPoint("BOTTOM", UIParent, "BOTTOM", 0, 178)
    frame:SetClampedToScreen(true)
    frame:SetMovable(true)
    frame:EnableMouse(true)
    frame:RegisterForDrag("LeftButton")
    frame:SetScript("OnDragStart", frame.StartMoving)
    frame:SetScript("OnDragStop", frame.StopMovingOrSizing)
    frame:SetBackdrop({ bgFile = "Interface\\DialogFrame\\UI-DialogBox-Background",
        edgeFile = "Interface\\DialogFrame\\UI-DialogBox-Border", edgeSize = 24,
        insets = {left = 7, right = 7, top = 7, bottom = 7} })
    table.insert(UISpecialFrames, frame:GetName())
    local close = CreateFrame("Button", nil, frame, "UIPanelCloseButton")
    close:SetPoint("TOPRIGHT", -5, -5)
    local title = frame:CreateFontString(nil, "OVERLAY", "GameFontNormal")
    title:SetPoint("TOPLEFT", 16, -14)
    title:SetWidth(420)
    title:SetJustifyH("LEFT")
    local position = frame:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    position:SetPoint("TOPLEFT", 16, -40)
    local status = frame:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall")
    status:SetPoint("BOTTOMLEFT", 16, 16)
    status:SetWidth(445)
    status:SetJustifyH("LEFT")

    local scroll = CreateFrame("ScrollFrame", "LoAQuestVoiceTranscriptScroll", frame, "UIPanelScrollFrameTemplate")
    scroll:SetPoint("TOPLEFT", 16, -61)
    scroll:SetPoint("BOTTOMRIGHT", -36, 74)
    local child = CreateFrame("Frame", nil, scroll)
    child:SetSize(420, 109)
    scroll:SetScrollChild(child)
    local body = child:CreateFontString(nil, "ARTWORK", "GameFontHighlight")
    body:SetPoint("TOPLEFT", 0, 0)
    body:SetWidth(420)
    body:SetJustifyH("LEFT")
    body:SetJustifyV("TOP")

    local function button(label, x, onClick)
        local b = CreateFrame("Button", nil, frame, "UIPanelButtonTemplate")
        b:SetSize(106, 22)
        b:SetPoint("BOTTOMLEFT", x, 43)
        b:SetText(label)
        b:SetScript("OnClick", onClick)
        return b
    end
    local newer = button("Newer", 16, function() refresh(selected - 1) end)
    local older = button("Older", 127, function() refresh(selected + 1) end)
    local replay = button("Replay", 238, function()
        local ok, why = addon.ReplayQuest(selected)
        status:SetText(ok and "Replaying from the beginning." or why)
    end)
    button("Stop", 349, function() status:SetText(addon.StopQuest()) end)

    refresh = function(index)
        local rows = addon.QuestHistory()
        selected = math.max(1, math.min(#rows, index))
        local entry = rows[selected]
        title:SetText(entry and entry.title or "LoA Quest Voice - Dialogue")
        position:SetText(entry and ((stages[entry.stage] or "Quest") .. "   ·   " .. selected .. " / " .. #rows) or "No recorded quests yet.")
        body:SetText(entry and entry.text ~= "" and entry.text or "No quest text was captured for this recording.")
        child:SetHeight(math.max(109, body:GetStringHeight() + 4))
        scroll:SetVerticalScroll(0)
        status:SetText("Quest text as shown in-game; not word-synced.")
        if selected > 1 then newer:Enable() else newer:Disable() end
        if selected < #rows then older:Enable() else older:Disable() end
        if entry then replay:Enable() else replay:Disable() end
    end
    panel = frame
end

function addon.ShowQuestDialogue(index)
    if not panel then build() end
    panel:Show()
    refresh(index or 1)
end

function addon.ToggleQuestHistory()
    if panel and panel:IsShown() then panel:Hide() else addon.ShowQuestDialogue(1) end
end
