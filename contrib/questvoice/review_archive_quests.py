#!/usr/bin/env python3
"""Queue offline English quest recording reviews; never installs or approves audio."""
import argparse
import csv
import json
from pathlib import Path
import re
from zipfile import ZipFile

from audit_quests import STAGES, archive_index, candidates

GREET = re.compile(r"[^/]+/voiceovers/([1-9][0-9]*)_Gossip_([0-9a-fA-F]{32})_(Male|Female)\.ogg")


def curated_keys(addons):
    # These manifests contain no raw text. A speaker-specific override is
    # deliberately treated as already curated for the entire stage here.
    paths = (addons / name / "Manifest.lua" for name in (
        "LoAQuestVoice_Pandaria", "LoAQuestVoice_Legacy", "LoAQuestVoice_Solanian",
        "LoAQuestVoice_Overrides", "LoAQuestVoice_Reviewed"))
    return {(int(q), s) for path in paths if path.is_file()
            for q, s in re.findall(r'\["(?:[^"\n]+:)?([1-9][0-9]*):(Desc|Prog|Comp)"\]',
                                   path.read_text(encoding="utf-8"))}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("inventory", type=Path)
    p.add_argument("archives", type=Path, nargs="+")
    p.add_argument("--addons", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    args = p.parse_args()
    if len({a.name for a in args.archives}) != len(args.archives):
        p.error("archive basenames must be distinct")
    protected = curated_keys(args.addons)
    indexes = [(a, archive_index(a)) for a in args.archives]
    args.output.mkdir(parents=True, exist_ok=False)
    count = eligible = 0
    with (args.output / "QuestReview.tsv").open("w", encoding="utf-8", newline="") as stream:
        w = csv.writer(stream, delimiter="\t")
        w.writerow(("quest", "stage", "speaker_candidates", "state", "title", "archive", "member", "mop_text"))
        for row, stage, text in candidates(args.inventory):
            key = row["id"], stage
            speakers = row["starters" if stage == "Desc" else "enders"] or ""
            # Missing non-NPC turn-ins aren't represented here; eventual playback
            # must be bound to the actual NPC GUID, never a quest-wide override.
            state = ("keep-curated" if key in protected else "needs-speaker-review"
                     if not speakers.isdecimal() or (stage == "Desc" and row["has_other_source"])
                     else "needs-text-and-cast-review")
            for archive, index in indexes:
                if key in index:
                    w.writerow((*key, speakers, state, row["title"], archive.name, index[key], text))
                    count += 1
                    eligible += state == "needs-text-and-cast-review"
    with (args.output / "GreetingReview.tsv").open("w", encoding="utf-8", newline="") as stream:
        w = csv.writer(stream, delimiter="\t")
        w.writerow(("npc", "upstream_hash", "recording_sex", "archive", "member"))
        for archive, _ in indexes:
            with ZipFile(archive) as z:
                for member in z.namelist():
                    if m := GREET.fullmatch(member):
                        w.writerow((*m.groups(), archive.name, member))
    print(f"{count} quest recording candidates; {eligible} single-speaker candidates need text/cast review")


if __name__ == "__main__":
    main()
