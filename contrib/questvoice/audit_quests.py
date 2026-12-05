#!/usr/bin/env python3
"""Compare a LoA quest_inventory.sql JSONL export to candidate audio ZIPs."""
import argparse
import csv
import json
from pathlib import Path
import re
from zipfile import ZipFile

STAGES = {"Desc": "offer", "Prog": "progress", "Comp": "turn_in"}
CLIP = re.compile(r"[^/]+/voiceovers/([1-9][0-9]*)_(Desc|Prog|Comp)\.ogg")


def archive_index(archive):
    index = {}
    with ZipFile(archive) as z:
        for name in z.namelist():
            match = CLIP.fullmatch(name)
            if match:
                key = int(match[1]), match[2]
                if key in index:
                    raise ValueError(f"duplicate quest clip {key} in {archive}")
                index[key] = name
    return index


def candidates(inventory):
    with inventory.open(encoding="utf-8") as stream:
        for line in stream:
            row = json.loads(line)
            if row["starters"] or row["has_other_source"]:
                for stage, field in STAGES.items():
                    if (row[field] or "").strip():
                        yield row, stage, row[field]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory", type=Path)
    parser.add_argument("archives", nargs="+", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    archives = [(p.name, archive_index(p)) for p in args.archives]
    counts = dict.fromkeys((name for name, _ in archives), 0)
    ids, total, matched = set(), 0, 0
    with args.output.open("x", encoding="utf-8", newline="") as stream:
        out = csv.writer(stream, delimiter="\t")
        out.writerow(("quest_id", "stage", "title", "quest_sort", "candidate_archives"))
        for row, stage, _ in candidates(args.inventory):
            key = row["id"], stage
            ids.add(key[0]); total += 1
            hits = [name for name, index in archives if key in index]
            for name in hits:
                counts[name] += 1
            matched += bool(hits)
            out.writerow((*key, row["title"], row["sort"], ",".join(hits)))
    print(f"{len(ids)} quests, {total} text-bearing stages with source evidence")
    print(f"{matched} matching ID/stage candidates, {total - matched} without an archive hit")
    print(counts)


if __name__ == "__main__":
    main()
