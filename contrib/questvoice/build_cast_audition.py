#!/usr/bin/env python3
"""Short race/sex casting audition: one real quest line per voice family (+ alternatives).

Writes MP3s and listen.html to the output directory. Nothing is installed.
"""
import argparse
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import csv
import html
import json
from pathlib import Path
import re

from build_world_quests import spoken
from qts_render import render
from voice_casting import ALTERNATIVES, RACE, RACE_FX, espeak, pick, speakers

ORDER = ["human", "dwarf", "nightelf", "gnome", "draenei", "worgen", "pandaren", "orc", "undead",
         "tauren", "troll", "bloodelf", "goblin"]
HEROES = ["Thrall", "Lady Jaina Proudmoore", "Lady Sylvanas Windrunner", "Prophet Velen", "Chen Stormstout"]


def excerpt(text, limit=260):
    text = spoken(text)
    parts = re.split(r"(?<=[.!?])\s+", text)
    out = ""
    for part in parts:
        if out and len(out) + len(part) > limit:
            break
        out = (out + " " + part).strip()
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cast", type=Path, help="npc-cast.tsv")
    p.add_argument("inventory", type=Path, help="quest-inventory.jsonl")
    p.add_argument("voices", type=Path)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    cast = defaultdict(list)
    by_name = {}
    rows = {}
    with a.cast.open(encoding="utf-8") as f:
        for r in csv.DictReader(f, delimiter="\t"):
            rows[int(r["entry"]), r["sex"]] = r
            by_name.setdefault(r["name"], r)
    offers = defaultdict(list)
    with a.inventory.open(encoding="utf-8") as f:
        for line in f:
            q = json.loads(line)
            if q["starters"] and q["offer"] and not q["has_other_source"]:
                for s in q["starters"].split(","):
                    offers[int(s)].append(q["offer"])
    # Representative NPC per family/sex: most quest offers.
    best = {}
    for (entry, sex), r in rows.items():
        fam = r["family"]
        if fam in RACE and sex in ("male", "female") and offers.get(entry):
            k = (fam, sex)
            score = len(offers[entry])
            if k not in best or score > best[k][0]:
                best[k] = (score, r, offers[entry][0])
    jobs = []
    for fam in ORDER:
        for sex in ("male", "female"):
            if (fam, sex) not in best:
                continue
            _, r, offer = best[fam, sex]
            text = excerpt(offer)
            label = f"{fam} {sex}"
            jobs.append((label, r["name"], text, r["group"], sex, int(r["speaker"]), r["espeak"], r["fx"], "primary"))
            if fam in ALTERNATIVES:
                groups = ALTERNATIVES[fam]
                group = groups[0] if sex == "male" else groups[1]
                if group != r["group"]:
                    _, pool = speakers(a.voices, group, sex)
                    spk, _ = pick(pool, r["name"], group)
                    jobs.append((label, r["name"], text, group, sex, spk, espeak(a.voices, group),
                                 RACE_FX.get(fam, ""), "alternative"))
    for name in HEROES:
        r = by_name.get(name)
        if r:
            entry = int(r["entry"])
            offer = next((o for e, s in rows if rows[e, s]["name"] == name for o in offers.get(e, [])), None)
            text = excerpt(offer) if offer else "Stand fast. What lies ahead will test every one of us."
            jobs.append(("character", name, text, r["group"], r["voice_sex"], int(r["speaker"]), r["espeak"],
                         r["fx"], "primary"))
    a.output.mkdir(parents=True, exist_ok=True)

    def run(i_job):
        i, (label, name, text, group, sex, spk, esp, fx, kind) = i_job
        out = a.output / f"{i:02d}-{re.sub(r'[^a-z0-9]+', '-', (label + ' ' + kind).lower()).strip('-')}.mp3"
        render(text, group, sex, spk, esp, fx or None, out, threads=2, fmt="mp3")
        return out

    with ThreadPoolExecutor(6) as pool:
        files = list(pool.map(run, enumerate(jobs, 1)))
    body = ["<!doctype html><meta charset=utf-8><title>LoA NPC casting audition</title>",
            "<style>body{font:15px system-ui;max-width:900px;margin:2em auto}td{padding:6px;vertical-align:top}"
            "tr:nth-child(even){background:#f3f3f3}.alt{color:#a50}</style>",
            "<h1>NPC casting by race and sex</h1><p>One real quest line per voice family. "
            "Rows marked <b class=alt>alternative</b> are a second option for the same race. "
            "Synthetic voices (Quest To Speech / StyleTTS2, non-commercial licence). Each NPC gets one "
            "speaker from its race pool, kept the same for every NPC with that name.</p><table>"]
    for f, (label, name, text, group, sex, spk, esp, fx, kind) in zip(files, jobs):
        body.append(f"<tr><td><b>{html.escape(label)}</b><br><span class={'alt' if kind == 'alternative' else ''}>"
                    f"{kind}</span><br><small>{group} #{spk}{' + ' + fx if fx else ''}</small></td>"
                    f"<td><i>{html.escape(name)}</i><br><audio controls preload=none src='{f.name}'></audio>"
                    f"<br><small>{html.escape(text)}</small></td></tr>")
    body.append("</table>")
    (a.output / "listen.html").write_text("\n".join(body), encoding="utf-8")
    print(f"{len(files)} samples -> {a.output / 'listen.html'}")


if __name__ == "__main__":
    main()
