#!/usr/bin/env python3
"""Import reviewed Sunstrider Isle dialogue from the pinned TBC English release."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
from zipfile import ZipFile

from audit_quests import archive_index
from import_pack import lua_entries, transcode_mp3, write_clip, write_manifest

PACK = "LoAQuestVoice_Legacy"
RELEASE = "https://github.com/mantaskazlauskas/ChattyLittleNPC-The-Burning-Crusade-english-voiceover-pack/releases/tag/v3.2.9"
DIGEST = "fe75560ea75cee79b9c56db05f5434fd139d469c67ee6b8784692ab8d466c304"
LABEL = "Sunstrider Isle English pilot (5 quests, 14 clips)"
# Reviewed against LoA's enUS stage text using offline transcripts. Upstream
# substitutes generic forms of address for player name/race tokens.
REVIEWED = {8325: ("Desc", "Prog", "Comp"), 8326: ("Desc", "Prog", "Comp"),
            8327: ("Desc", "Comp"), 8334: ("Desc", "Prog", "Comp"),
            8335: ("Desc", "Prog", "Comp")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    dest = args.output / PACK
    try:
        with args.archive.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != DIGEST:
                raise ValueError("not the pinned TBC v3.2.9 archive (SHA-256 mismatch)")
        if dest.exists() or dest.is_symlink():
            raise ValueError(f"refusing to overwrite {dest}")
        index = archive_index(args.archive)
        args.output.mkdir(parents=True, exist_ok=True)
        with ZipFile(args.archive) as source, tempfile.TemporaryDirectory(dir=args.output) as tmp:
            pack = Path(tmp) / PACK
            audio = pack / "audio"
            audio.mkdir(parents=True)
            clips = {}
            for quest, stages in REVIEWED.items():
                for stage in stages:
                    name = f"{quest}_{stage}.ogg"
                    data = source.read(index[quest, stage])
                    if data.startswith(b"ID3") or (len(data) >= 2 and data[0] == 255 and data[1] & 224 == 224):
                        data = transcode_mp3(data, name)
                    clips[f"{quest}:{stage}"] = write_clip(audio, name, data)
            write_manifest(pack, "LoAQuestVoiceLegacy = {\n"
                           f"    label = {json.dumps(LABEL)},\n"
                           "    clips = {\n" + lua_entries(clips, "        ") + "    },\n}\n")
            (pack / "SOURCE.txt").write_text(
                f"{LABEL}\n{RELEASE}\nSource ZIP SHA-256: {DIGEST}\n"
                "Audio by the upstream Chatty Little NPC TBC English pack contributors.\n"
                "Local import only; this is not a grant of redistribution rights.\n", encoding="utf-8")
            pack.rename(dest)
    except (OSError, ValueError, KeyError) as exc:
        parser.exit(1, f"Import failed: {exc}\n")
    print(f"Built {dest}: {LABEL}")


if __name__ == "__main__":
    main()
