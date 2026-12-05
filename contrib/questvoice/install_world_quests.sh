#!/usr/bin/env bash
# Install only a completed, locally built world pack. Never close the client or touch WTF.
set -euo pipefail
if [[ $# != 4 ]]; then
    echo "Usage: $0 WORK_DIR CLIENT_INTERFACE PLAYER_SOURCE LUA_5_1" >&2
    exit 2
fi
work=$1 interface=$2 player=$3 lua=$4
script_dir=$(cd -- "$(dirname -- "$0")" && pwd)
addons=$interface/AddOns
world=LoAQuestVoice_World
report=WorldQuestCoverage.tsv
exec 9>"$work/install.lock"
flock -n 9
[[ -d "$addons/LoAQuestVoice" && ! -e "$addons/$world" ]]
[[ -d "$work/$world" && -s "$work/$report" ]]
cmp "$work/Pandaria.lua" "$addons/LoAQuestVoice_Pandaria/Manifest.lua"
cmp "$work/Legacy.lua" "$addons/LoAQuestVoice_Legacy/Manifest.lua"
"$lua" "$script_dir/verify_world_quests.lua" "$work/$world" "$work/$report"
for file in "$player"/*.lua; do
    LQV_CHECK_FILE="$file" "$lua" -e 'assert(loadfile(assert(os.getenv("LQV_CHECK_FILE"))))'
done
backup=$(mktemp -d "$interface/LoAQuestVoice_PreQuestWorld_Backup_XXXXXXXX")
cp -r -- "$player" "$backup/LoAQuestVoice"
cp -r -- "$work/$world" "$backup/$world"
cp -- "$work/$report" "$backup/$report"
diff -qr "$player" "$backup/LoAQuestVoice"
diff -qr "$work/$world" "$backup/$world"
cmp "$work/Pandaria.lua" "$addons/LoAQuestVoice_Pandaria/Manifest.lua"
cmp "$work/Legacy.lua" "$addons/LoAQuestVoice_Legacy/Manifest.lua"
mv -- "$backup/$world" "$addons/$world"
if ! mv -- "$addons/LoAQuestVoice" "$backup/player-original"; then
    mv -- "$addons/$world" "$backup/$world"
    exit 1
fi
if ! mv -- "$backup/LoAQuestVoice" "$addons/LoAQuestVoice"; then
    mv -- "$backup/player-original" "$addons/LoAQuestVoice"
    mv -- "$addons/$world" "$backup/$world"
    exit 1
fi
cp -- "$backup/$report" "$interface/LoAQuestVoice_WorldQuestCoverage.tsv"
printf 'World quest pack installed. Original player backup: %s\n' "$backup/player-original"
