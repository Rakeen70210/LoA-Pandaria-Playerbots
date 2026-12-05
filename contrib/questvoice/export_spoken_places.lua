-- Lua 5.1: read the installed English data and audio manifest without loading any addon logic.
local addons = assert(arg[1], 'usage: lua export_spoken_places.lua ADDONS')
local env, lore = {GetAddOnMetadata = function() return nil end, tonumber = tonumber}, {}
local reader = {
    ShouldLoadLanguage = function(_, lang) return lang == 'enUS' end,
    RegisterLoreData = function(_, lang, key, value)
        assert(lang == 'enUS' and not lore[key]); lore[key] = value
    end,
}
local function run(path, ...)
    local chunk = assert(loadfile(addons .. '/' .. path))
    setfenv(chunk, env)
    chunk(...)
end
run('Spoken_Places/Data/enUS/Zones.lua', 'Spoken_Places', reader)
run('Spoken_Places/Data/enUS/Subzones.lua', 'Spoken_Places', reader)
run('SpokenPlacesAudio/Data/Sounds.lua', 'SpokenPlacesAudio')
local audio = assert(env.SpokenPlacesAudioPacks.SpokenPlacesAudio)
local entries = {}
local function add(id, key, zone, entry, clip)
    local path, seconds, transcript = '', '', ''
    if clip then
        path, seconds, transcript = clip.file:gsub('\\', '/') .. '.mp3', clip.len, clip.text or ''
        assert(path:match('^%d+/') and not path:find('..', 1, true))
    end
    entries[#entries + 1] = {id, key, zone, entry.name or key, entry.source or '',
                            path, seconds, transcript, entry.full or ''}
end
local ids = {}
for _, source in ipairs({lore.zones, lore.subzones, audio.zones, audio.subzones}) do
    for id in pairs(source) do ids[id] = true end
end
for id in pairs(ids) do
    local z = lore.zones[id] or {}
    local name = z.name or ''
    if lore.zones[id] or audio.zones[id] then add(id, '', name, z, audio.zones[id]) end
    local defs, clips, keys = lore.subzones[id] or {}, audio.subzones[id] or {}, {}
    for k in pairs(defs) do keys[k] = true end
    for k in pairs(clips) do keys[k] = true end
    for key in pairs(keys) do add(id, key, name, defs[key] or {}, clips[key]) end
end
table.sort(entries, function(a, b) return a[1] == b[1] and a[2] < b[2] or a[1] < b[1] end)
print('spoken_map\tsub_key\tzone\tplace\tsource\taudio\tseconds\taudio_text\tlore_text')
for _, row in ipairs(entries) do
    for i, x in ipairs(row) do row[i] = tostring(x):gsub('%s+', ' ') end
    print(table.concat(row, '\t'))
end
