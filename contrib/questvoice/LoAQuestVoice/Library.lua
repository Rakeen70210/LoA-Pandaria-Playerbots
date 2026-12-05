local _, addon = ...
local panel, source, entries
local pageSize = 10

local function label(key)
    local zone, subzone = key:match("^(.-)|(.*)$")
    if not zone then return key end
    zone = zone:gsub("^@instance:", "")
    if subzone == "" then return zone .. " (zone / instance)" end
    return subzone .. " - " .. zone
end

function addon.SearchAreas(query)
    local pack = LoAQuestVoiceAreas
    if source ~= pack then
        source, entries = pack, {}
        for key in pairs(pack and pack.clips or {}) do
            if not (pack.excluded and pack.excluded[key]) then
                local text = label(key)
                entries[#entries + 1] = { key = key, text = text, search = text:lower() }
            end
        end
        table.sort(entries, function(a, b)
            if a.search == b.search then return a.key < b.key end
            return a.search < b.search
        end)
    end
    local words = {}
    for word in query:lower():gmatch("%S+") do words[#words + 1] = word end
    if #words == 0 then return entries or {} end
    local results = {}
    for _, entry in ipairs(entries or {}) do
        local matches = true
        for _, word in ipairs(words) do
            if not entry.search:find(word, 1, true) then matches = false; break end
        end
        if matches then results[#results + 1] = entry end
    end
    return results
end

local function build()
    local frame = CreateFrame("Frame", "LoAQuestVoiceLibrary", UIParent)
    frame:SetSize(620, 502)
    frame:SetPoint("CENTER")
    frame:SetFrameStrata("DIALOG")
    frame:SetClampedToScreen(true)
    frame:SetMovable(true)
    frame:EnableMouse(true)
    frame:RegisterForDrag("LeftButton")
    frame:SetScript("OnDragStart", frame.StartMoving)
    frame:SetScript("OnDragStop", frame.StopMovingOrSizing)
    frame:SetBackdrop({
        bgFile = "Interface\\DialogFrame\\UI-DialogBox-Background",
        edgeFile = "Interface\\DialogFrame\\UI-DialogBox-Border",
        edgeSize = 24,
        insets = { left = 7, right = 7, top = 7, bottom = 7 },
    })
    table.insert(UISpecialFrames, frame:GetName())

    local function button(text, width, x, y, click)
        local b = CreateFrame("Button", nil, frame, "UIPanelButtonTemplate")
        b:SetSize(width, 23)
        b:SetPoint("TOPLEFT", x, y)
        b:SetText(text)
        if click then b:SetScript("OnClick", click) end
        return b
    end
    local function caption(text, x, y, font)
        local fs = frame:CreateFontString(nil, "ARTWORK", font or "GameFontHighlightSmall")
        fs:SetPoint("TOPLEFT", x, y)
        fs:SetText(text)
        return fs
    end

    local close = CreateFrame("Button", nil, frame, "UIPanelCloseButton")
    close:SetPoint("TOPRIGHT", -6, -6)
    close:SetScript("OnClick", function() frame:Hide() end)
    caption("LoA Quest Voice - Narration Library", 18, -15, "GameFontNormalLarge")
    local status = caption("Replay does not change first-visit history.", 18, -475)
    status:SetWidth(584)
    status:SetJustifyH("LEFT")

    local function replay(key)
        if not key then status:SetText("No recording for your current location."); return end
        local ok, message = addon.ReplayArea(key)
        status:SetText(ok and ("Playback requested: " .. label(key)) or message)
    end

    local zone = button("Play Current Zone", 150, 18, -44, function()
        local key = addon.CurrentAreas()
        replay(key)
    end)
    local subzone = button("Play Current Subzone", 168, 174, -44, function()
        local _, key = addon.CurrentAreas()
        replay(key)
    end)
    button("Stop Replay", 110, 350, -44, function() status:SetText(addon.StopReplay()) end)

    caption("Search by location or zone:", 18, -82)
    local input = CreateFrame("EditBox", nil, frame, "InputBoxTemplate")
    input:SetSize(392, 22)
    input:SetPoint("TOPLEFT", 192, -76)
    input:SetAutoFocus(false)
    input:SetMaxLetters(100)
    input:SetScript("OnEscapePressed", function(self) self:ClearFocus() end)
    input:SetScript("OnEnterPressed", function(self) self:ClearFocus() end)

    local rows, results, page = {}, {}, 1
    for i = 1, pageSize do
        local row = button("", 584, 18, -106 - (i - 1) * 26,
            function(self) replay(self.areaKey) end)
        local text = row:GetFontString()
        text:SetWidth(560)
        text:SetJustifyH("LEFT")
        rows[i] = row
    end
    local previous = button("Previous", 90, 18, -374)
    local nextPage = button("Next", 90, 512, -374)
    local counter = frame:CreateFontString(nil, "ARTWORK", "GameFontHighlightSmall")
    counter:SetPoint("TOP", 0, -379)

    local function refreshRows()
        local pages = math.max(1, math.ceil(#results / pageSize))
        for i, row in ipairs(rows) do
            local entry = results[(page - 1) * pageSize + i]
            row.areaKey = entry and entry.key
            if entry then row:SetText(entry.text); row:Show() else row:Hide() end
        end
        if page > 1 then previous:Enable() else previous:Disable() end
        if page < pages then nextPage:Enable() else nextPage:Disable() end
        if #results == 0 then
            counter:SetText(LoAQuestVoiceAreas and "No matching recordings" or "Enable LoAQuestVoice_Areas to load recordings")
        else
            counter:SetText(("Page %d of %d (%d recordings)"):format(page, pages, #results))
        end
    end
    previous:SetScript("OnClick", function() page = page - 1; refreshRows() end)
    nextPage:SetScript("OnClick", function() page = page + 1; refreshRows() end)
    local function refreshSearch()
        results, page = addon.SearchAreas(input:GetText()), 1
        refreshRows()
    end
    input:SetScript("OnTextChanged", refreshSearch)

    local questToggle = button("", 125, 18, -408)
    local areaToggle = button("", 165, 149, -408)
    local debugToggle = button("", 100, 320, -408)
    local function refreshOptions()
        local quests, areas, debug = addon.NarrationOptions()
        questToggle:SetText(quests and "Quest Voice: On" or "Quest Voice: Off")
        areaToggle:SetText(areas and "Area Autoplay: On" or "Area Autoplay: Off")
        debugToggle:SetText(debug and "Debug: On" or "Debug: Off")
    end
    questToggle:SetScript("OnClick", function()
        local quests = addon.NarrationOptions()
        addon.Command(quests and "off" or "on")
        refreshOptions()
    end)
    areaToggle:SetScript("OnClick", function()
        local _, areas = addon.NarrationOptions()
        addon.Command(areas and "area off" or "area on")
        refreshOptions()
    end)
    debugToggle:SetScript("OnClick", function() addon.Command("debug"); refreshOptions() end)
    button("Status", 110, 492, -408, function() addon.Command("status"); status:SetText("Status printed in chat.") end)
    button("Test Quest Audio", 125, 18, -437, function() addon.Command("test") end)
    button("Test Area Audio", 165, 149, -437, function() addon.Command("area test") end)
    if addon.ToggleQuestHistory then
        button("Quest History", 150, 320, -437, addon.ToggleQuestHistory)
    end

    local function refreshCurrent()
        local zoneKey, subKey = addon.CurrentAreas()
        if zoneKey then zone:Enable() else zone:Disable() end
        if subKey then subzone:Enable() else subzone:Disable() end
    end
    local elapsed = 0
    frame:SetScript("OnUpdate", function(_, dt)
        elapsed = elapsed + dt
        if elapsed >= 0.5 then elapsed = 0; refreshCurrent() end
    end)
    frame:SetScript("OnShow", function() refreshCurrent(); refreshSearch(); refreshOptions() end)
    frame:SetScript("OnHide", function() input:ClearFocus() end)
    frame:Hide()
    return frame
end

function addon.ToggleLibrary()
    if not panel then panel = build() end
    if panel:IsShown() then panel:Hide() else panel:Show() end
end

local launcher
function addon.CreateLauncher()
    if launcher then return end
    launcher = CreateFrame("Button", "LoAQuestVoiceLauncher", Minimap or UIParent, "UIPanelButtonTemplate")
    launcher:SetSize(72, 22)
    if Minimap then
        launcher:SetPoint("TOPRIGHT", Minimap, "BOTTOMLEFT", 4, 8)
    else
        launcher:SetPoint("TOPRIGHT", UIParent, "TOPRIGHT", -180, -145)
    end
    launcher:SetFrameStrata("MEDIUM")
    launcher:SetClampedToScreen(true)
    launcher:SetText("LoA Voice")
    launcher:SetScript("OnClick", addon.ToggleLibrary)
end
