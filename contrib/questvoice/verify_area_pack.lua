-- Run with Lua 5.1: lua verify_area_pack.lua path/to/LoAQuestVoice_Areas
local folder = assert(arg[1], "missing area pack folder")
dofile(folder .. "/Manifest.lua")
local pack = assert(LoAQuestVoiceAreas)
local clips, names, count = pack.clips, {}, 0
assert(clips[pack.test], "preview missing")
for key, clip in pairs(clips) do
    assert(key:match("^[^|]+|[^|]*$"), key)
    local file = assert(clip[1]:match("^LoAQuestVoice_Areas\\audio\\([a-f0-9]+%.ogg)$"), key)
    assert(type(clip[2]) == "number" and clip[2] > 0, key)
    assert(not names[file], "duplicate file: " .. file)
    names[file] = true
    local stream = assert(io.open(folder .. "/audio/" .. file, "rb"))
    assert(stream:read(4) == "OggS", key)
    stream:close()
    count = count + 1
end
assert(count == pack.count, "wrong manifest count")
local aliasCount = 0
for alias, key in pairs(pack.aliases or {}) do
    assert(alias:match("^[^|]+|[^|]*$") and not clips[alias] and clips[key], alias)
    aliasCount = aliasCount + 1
end
print(string.format("Verified %d area clips and %d aliases in Lua 5.1", count, aliasCount))
-- Emit keys when requested so the catalog can be compared byte-for-byte.
if arg[2] == "--keys" then for key in pairs(clips) do print(key) end end
if arg[2] == "--aliases" then for alias, key in pairs(pack.aliases or {}) do print(alias .. "\t" .. key) end end
