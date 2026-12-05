#!/usr/bin/env python3
"""Stage the seven local Solanian audition recordings from the pinned upstream ZIP."""
import argparse
import hashlib
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import zipfile

PACK = "LoAQuestVoice_Solanian"
SHA256 = "fe75560ea75cee79b9c56db05f5434fd139d469c67ee6b8784692ab8d466c304"
PREFIX = "ChattyLittleNpc_The_Burning_Crusade_enUS_voiceovers/voiceovers/"
GREETING = "15295_Gossip_eaf3d276dd788d3e7f6eadb4140ff583_Male.ogg"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zip", type=Path)
    parser.add_argument("output", type=Path, help="new staging directory (outside AddOns)")
    args = parser.parse_args()
    with args.zip.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != SHA256:
            parser.error("not the pinned Chatty Little NPC Burning Crusade v3.2.9 ZIP")
    args.output.mkdir()
    with zipfile.ZipFile(args.zip) as archive, TemporaryDirectory(dir=args.output) as scratch:
        def render(member, name):
            original = Path(scratch) / "source.audio"
            original.write_bytes(archive.read(PREFIX + member))
            path = args.output / name
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-xerror", "-i", str(original),
                            "-map", "0:a:0", "-c:a", "libvorbis", "-q:a", "4", str(path)], check=True)
            seconds = float(subprocess.check_output(["ffprobe", "-v", "error", "-show_entries",
                                       "format=duration", "-of", "csv=p=0", str(path)]))
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-xerror", "-i", str(path),
                            "-f", "null", "-"], check=True)
            if not 0 < seconds < 180:
                raise ValueError(f"Invalid clip duration: {name}: {seconds}")
            return '{"%s\\\\%s", %.3f}' % (PACK, name, seconds)

        rows = ["LoAQuestVoiceCast = LoAQuestVoiceCast or {}"]
        for quest in (8330, 8345):
            for stage in ("Desc", "Prog", "Comp"):
                name = f"{quest}_{stage}.ogg"
                rows.append(f'LoAQuestVoiceCast["npc:15295:{quest}:{stage}"] = {render(name, name)}')
        greeting = render(GREETING, "Greeting.ogg")
        rows += ["LoAQuestVoiceGreetings = LoAQuestVoiceGreetings or {}", 'LoAQuestVoiceGreetings["npc:15295"] = {',
                 '    title = "Well Watcher Solanian",',
                 '    opens = "the sunspire held a beautiful vantage of the sunwell",',
                 '    ends = "hungering for magic before it masters you",', f"    clip = {greeting},", "}"]
    (args.output / "Manifest.lua").write_text("\n".join(rows) + "\n", encoding="utf-8")
    (args.output / f"{PACK}.toc").write_text(
        "## Interface: 50400\n## Title: LoA Quest Voice - Solanian Pilot\n"
        "## Notes: Local clips from Chatty Little NPC Burning Crusade enUS v3.2.9\n"
        "## Version: 1.0\n\nManifest.lua\n", encoding="utf-8")
    print("Staged and decoded seven Solanian recordings in", args.output)


if __name__ == "__main__":
    main()
