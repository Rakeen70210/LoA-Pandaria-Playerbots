-- Lua 5.1: verify package and compare all manifest keys against the coverage TSV.
local pack, report = assert(arg[1]), assert(arg[2])
assert(loadfile(pack .. "/Manifest.lua"))()
local clips = assert(LoAQuestVoiceWorld.clips)
local paths, seen, keys, files = {}, {}, 0, 0
local prefix = "LoAQuestVoice_World\\"
for key, clip in pairs(clips) do
    assert(type(key) == "string" and type(clip) == "table", "invalid manifest entry")
    local path, seconds = clip[1], clip[2]
    assert(type(seconds) == "number" and seconds > 0 and seconds < math.huge, key)
    local shard, hash = path:match("^LoAQuestVoice_World\\audio\\([0-9a-f][0-9a-f])\\([0-9a-f]+)%.ogg$")
    assert(hash and #hash == 64 and hash:sub(1, 2) == shard, tostring(path))
    if not paths[path] then
        local relative = path:sub(#prefix + 1):gsub("\\", "/")
        local stream = assert(io.open(pack .. "/" .. relative, "rb"))
        assert(stream:read(4) == "OggS", path)
        stream:close()
        paths[path] = seconds
        files = files + 1
    end
    assert(paths[path] == seconds, path)
    keys = keys + 1
end
local covered, rows = 0, 0
local stream = assert(io.open(report, "rb"))
assert(stream:read("*l"):match("^quest_id\tstage\ttitle\t"), "wrong TSV header")
-- Read the rows from the ends: titles may contain quoted tabs, but the status fields cannot.
for line in stream:lines() do
    local quest, stage = line:match("^(%d+)\t(%a+)\t")
    local state = line:match("\t[01]\t([a-z_]+)\t[^\t]*\t[^\t]*$")
    assert(quest and (stage == "Desc" or stage == "Prog" or stage == "Comp") and state, line)
    local key = quest .. ":" .. stage
    assert(not seen[key], "duplicate " .. key)
    seen[key] = true
    assert(state == "generated" or state == "existing" or state == "no_text" or state == "no_spoken_text", state)
    assert((clips[key] ~= nil) == (state == "generated"), key .. ": " .. state)
    if state == "generated" then covered = covered + 1 end
    rows = rows + 1
end
stream:close()
assert(covered == keys and files > 0, "world coverage mismatch")
print(string.format("Verified %d quest-pane rows, %d fallback keys, %d unique Ogg files", rows, keys, files))
