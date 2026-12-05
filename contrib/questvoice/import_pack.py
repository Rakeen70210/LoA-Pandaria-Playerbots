#!/usr/bin/env python3
"""Build separate 5.4.8 data addons from the original ZIP or local override clips."""
import argparse
import hashlib
import json
import math
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path
from zipfile import BadZipFile, ZipFile

UPSTREAM = "https://github.com/mantaskazlauskas/ChattyLittleNPC-Mists-of-Pandaria-english-voiceover-pack"
FOLDER = "ChattyLittleNpc_Mists_of_Pandaria_enUS_voiceovers"
VERSION = "v3.1.7"
DIGEST = "11c9416b1b971bfbfdbe0cf01c2149cd300b4df147d19c955e2b157de46fb015"
BASELINE = "LoAQuestVoice_Pandaria"
OVERRIDES = "LoAQuestVoice_Overrides"
PILOT = {29406, 29408, 29409, 29410, 29414, 29548, 31732, 31733, 30069, 31734, 31735}
QUEST = re.compile(r"([1-9][0-9]*)_(Desc|Prog|Comp)\.ogg")
INDEX_ENTRY = re.compile(r"^\s*'([^'\r\n]+\.ogg)'\s*,?\s*$", re.MULTILINE)
OVERRIDE_KEY = re.compile(r"(?:(?:npc|object):[1-9][0-9]*|\*):[1-9][0-9]*:(?:Desc|Prog|Comp)")


def duration(data):
    """Read a single logical Vorbis stream's sample rate and final granule."""
    cursor = 0
    stream = rate = granule = None
    while cursor < len(data):
        if len(data) - cursor < 27 or data[cursor:cursor + 5] != b"OggS\x00":
            raise ValueError("invalid Ogg page")
        flags = data[cursor + 5]
        samples, serial = struct.unpack_from("<qI", data, cursor + 6)
        header_end = cursor + 27 + data[cursor + 26]
        end = header_end + sum(data[cursor + 27:header_end])
        if header_end > len(data) or end > len(data):
            raise ValueError("truncated Ogg page")
        if stream is None:
            if not flags & 2 or end - header_end < 30 or data[header_end:header_end + 7] != b"\x01vorbis":
                raise ValueError("expected Ogg Vorbis audio")
            stream = serial
            rate = struct.unpack_from("<I", data, header_end + 12)[0]
        elif stream != serial or granule is not None or flags & 2:
            raise ValueError("expected exactly one Vorbis stream")
        if flags & 4:
            granule = samples
        cursor = end
    if not rate or granule is None or granule <= 0:
        raise ValueError("Ogg duration unavailable")
    return math.ceil(granule * 1000 / rate)


def write_clip(audio, filename, data):
    try:
        ms = duration(data)
    except ValueError as exc:
        raise ValueError(f"{filename}: {exc}") from exc
    (audio / filename).write_bytes(data)
    relative = f"{audio.parent.name}/audio/{filename}".replace("/", "\\")
    return "{" + json.dumps(relative) + f", {ms / 1000:.3f}" + "}"


def read_baseline(archive, output, quests):
    with archive.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    if digest != DIGEST:
        raise ValueError(f"SHA-256 mismatch for pinned {VERSION}: {digest}")
    audio = output / "audio"
    audio.mkdir()
    with ZipFile(archive) as source:
        index = source.read(f"{FOLDER}/VoiceoversList.lua").decode("utf-8-sig")
        indexed = INDEX_ENTRY.findall(index)
        members = Counter(source.namelist())
        candidates = Counter(indexed)
        missing = sorted(n for n in candidates if not members[f"{FOLDER}/voiceovers/{n}"])
        duplicates = sorted(n for n, count in candidates.items()
                            if count > 1 or members[f"{FOLDER}/voiceovers/{n}"] > 1)
        if missing or duplicates:
            raise ValueError(f"missing indexed files: {missing[:12]}; ambiguous entries: {duplicates[:12]}")
        clips = {}
        counts = Counter()
        excluded = Counter()
        selected = set()
        converted = 0
        for filename in sorted(candidates):
            match = QUEST.fullmatch(filename)
            if not match:
                excluded[filename.split("_")[1] if "_" in filename else "(other)"] += 1
                continue
            quest, stage = match.groups()
            if quests is not None and int(quest) not in quests:
                continue
            data = source.read(f"{FOLDER}/voiceovers/{filename}")
            if data.startswith(b"\xff\xf3"):
                # This pinned ZIP includes MP3 data mislabeled as .ogg. Normalize it
                # offline rather than making 18414 guess the format at playback.
                data = transcode_mp3(data, filename)
                converted += 1
            clips[f"{quest}:{stage}"] = write_clip(audio, filename, data)
            counts[stage] += 1
            selected.add(int(quest))
        if not clips:
            raise ValueError("no quest clips selected")
        if quests is not None and quests - selected:
            print(f"No recordings for requested IDs: {sorted(quests - selected)}", file=sys.stderr)
    label = f"Pandaria English {VERSION} ({'full' if quests is None else 'subset'}, {len(clips)} clips)"
    test_key = "29406:Desc" if "29406:Desc" in clips else sorted(clips)[0]
    write_manifest(output, "LoAQuestVoiceBaseline = {\n"
                   f"    label = {json.dumps(label)}, test = {json.dumps(test_key)},\n"
                   "    clips = {\n" + lua_entries(clips, "        ") + "    },\n}\n")
    (output / "SOURCE.txt").write_text(
        f"{label}\n{UPSTREAM}/releases/tag/{VERSION}\nSource ZIP SHA-256: {digest}\n"
        "Audio by the upstream Chatty Little NPC Pandaria English pack contributors.\n"
        "Local import only; this is not a grant of redistribution rights.\n", encoding="utf-8")
    print(f"{label}: {len(selected)} quests; offer={counts['Desc']}, progress={counts['Prog']}, completion={counts['Comp']}")
    print(f"Converted mislabeled MP3s to Ogg Vorbis: {converted}")
    print(f"Excluded non-quest/unknown index groups: {dict(sorted(excluded.items()))}")


def transcode_mp3(data, filename):
    if not shutil.which("ffmpeg"):
        raise ValueError(f"{filename} contains MP3 data; install ffmpeg to enable conversion")
    result = subprocess.run([
        "ffmpeg", "-hide_banner", "-v", "error", "-f", "mp3", "-i", "pipe:0", "-map_metadata", "-1",
        "-c:a", "libvorbis", "-q:a", "5", "-fflags", "+bitexact", "-flags:a", "+bitexact",
        "-f", "ogg", "pipe:1",
    ], input=data, capture_output=True, check=False)
    if result.returncode:
        raise ValueError(f"{filename}: ffmpeg failed: {result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def unique_pairs(pairs):
    mapping = {}
    for key, value in pairs:
        if key in mapping:
            raise ValueError(f"duplicate override key: {key}")
        mapping[key] = value
    return mapping


def read_overrides(config, output):
    mapping = json.loads(config.read_text(encoding="utf-8"), object_pairs_hook=unique_pairs)
    if not isinstance(mapping, dict):
        raise ValueError("overrides must be a JSON object")
    audio = output / "audio"
    audio.mkdir()
    clips = {}
    for key, value in sorted(mapping.items()):
        if not OVERRIDE_KEY.fullmatch(key):
            raise ValueError(f"invalid override key: {key}")
        if value is False:
            clips[key] = "false"
            continue
        if key.startswith("*:") or not isinstance(value, str) or not value.lower().endswith(".ogg"):
            raise ValueError(f"expected a local .ogg path or false: {key}")
        source = (config.parent / value).resolve()
        if not source.is_relative_to(config.parent.resolve()):
            raise ValueError(f"audio must be under the config directory: {key}")
        clips[key] = write_clip(audio, key.replace(":", "_") + ".ogg", source.read_bytes())
    write_manifest(output, "LoAQuestVoiceOverrides = {\n" + lua_entries(clips, "    ") + "}\n")
    print(f"{len(clips)} custom entries ({sum(v == 'false' for v in clips.values())} blocks)")


def lua_entries(clips, indent):
    return "".join(f"{indent}[{json.dumps(key)}] = {clips[key]},\n" for key in sorted(clips))


def write_manifest(output, text):
    (output / "Manifest.lua").write_text("-- Generated by import_pack.py; do not edit.\n" + text, encoding="utf-8", newline="\n")
    (output / f"{output.name}.toc").write_text(
        f"## Interface: 50400\n## Title: {output.name}\n\nManifest.lua\n", encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest="mode", required=True)
    base = subs.add_parser("baseline", help="import the pinned English ZIP")
    base.add_argument("archive", type=Path)
    selection = base.add_mutually_exclusive_group(required=True)
    selection.add_argument("--pilot", action="store_true")
    selection.add_argument("--all", action="store_true")
    selection.add_argument("--quest", action="append", type=int, metavar="ID")
    custom = subs.add_parser("overrides", help="import locally prepared custom recordings or blocks")
    custom.add_argument("config", type=Path)
    for sub in (base, custom):
        sub.add_argument("--output", type=Path, required=True, help="parent folder for the new data addon")
    args = parser.parse_args()
    name = BASELINE if args.mode == "baseline" else OVERRIDES
    try:
        args.output.mkdir(parents=True, exist_ok=True)
        destination = args.output / name
        if destination.exists() or destination.is_symlink():
            raise ValueError(f"already exists: {destination}; build elsewhere and move the old pack aside")
        with tempfile.TemporaryDirectory(prefix=".questvoice-", dir=args.output) as tmp:
            output = Path(tmp) / name
            output.mkdir()
            if args.mode == "baseline":
                quests = None if args.all else PILOT if args.pilot else set(args.quest)
                read_baseline(args.archive, output, quests)
            else:
                read_overrides(args.config, output)
            shutil.move(output, destination)
        print(f"Built {destination}")
    except (OSError, KeyError, ValueError, BadZipFile) as exc:
        parser.exit(1, f"Import failed: {exc}\n")


if __name__ == "__main__":
    main()
