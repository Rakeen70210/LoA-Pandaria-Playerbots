#!/usr/bin/env python3
"""Classify NPC entries by voice family (race + sex) from 18414 client display data.

Inputs: the client's dbc/ directory, a TSV of creature_template_model rows
(CreatureID, Idx, CreatureDisplayID, Probability) and creature names
(entry, name, type). Output: TSV entry -> family, sex, evidence.
Families come from the model path (Character\\<Race>\\<Sex>) or, for
non-player-race models, the creature model folder. Mixed display sets with
different families are reported as `mixed` rather than guessed.
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
import struct

# Player-race and humanoid character folders -> voice family.
CHARACTER = {
    "human": "human", "orc": "orc", "dwarf": "dwarf", "nightelf": "nightelf",
    "scourge": "undead", "tauren": "tauren", "gnome": "gnome", "troll": "troll",
    "goblin": "goblin", "bloodelf": "bloodelf", "draenei": "draenei", "felorc": "orc",
    "naga_": "naga", "broken": "draenei", "skeleton": "undead", "vrykul": "vrykul",
    "tuskarr": "tuskarr", "foresttroll": "troll", "taunka": "tauren",
    "northrendskeleton": "undead", "icetroll": "troll", "worgen": "worgen",
    "pandaren": "pandaren",
}


def read_dbc(path):
    data = path.read_bytes()
    magic, records, fields, size, _ = struct.unpack("<4s4I", data[:20])
    if magic != b"WDBC" or size != fields * 4:
        raise ValueError(f"unexpected DBC layout: {path}")
    rows = [struct.unpack_from(f"<{fields}I", data, 20 + i * size) for i in range(records)]
    strings = data[20 + records * size:]
    return rows, lambda o: strings[o:strings.index(b"\0", o)].decode("utf-8", "replace")


def model_family(path):
    parts = [p for p in path.replace("/", "\\").lower().split("\\") if p]
    if len(parts) >= 3 and parts[0] == "character":
        race = CHARACTER.get(parts[1])
        if race and parts[2] in ("male", "female"):
            return race, parts[2]
        return None, None
    if len(parts) >= 2 and parts[0] == "creature":
        return "creature:" + parts[1], "unknown"
    return None, None


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("dbc", type=Path)
    p.add_argument("models", type=Path)
    p.add_argument("names", type=Path)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    model_rows, mstr = read_dbc(a.dbc / "CreatureModelData.dbc")
    model_path = {r[0]: mstr(r[2]) for r in model_rows}
    display_rows, _ = read_dbc(a.dbc / "CreatureDisplayInfo.dbc")
    display_model = {r[0]: r[1] for r in display_rows}
    extra_rows, _ = read_dbc(a.dbc / "CreatureDisplayInfoExtra.dbc")
    race_rows, rstr = read_dbc(a.dbc / "ChrRaces.dbc")
    # ChrRaces: field 0 ID, field 14 clientFileString (e.g. BloodElf) per 18414 layout.
    race_file = {}
    for r in race_rows:
        for col in (14, 13, 12, 15):
            try:
                text = rstr(r[col]).lower()
            except (ValueError, IndexError):
                continue
            if text in CHARACTER:
                race_file[r[0]] = CHARACTER[text]
                break
    extra = {r[0]: (race_file.get(r[1]), ("male", "female")[r[2]] if r[2] in (0, 1) else None)
             for r in extra_rows}
    display_extra = {r[0]: r[3] for r in display_rows}
    names = {}
    for line in a.names.read_text(encoding="utf-8").splitlines():
        entry, name, _type = line.split("\t")
        names[int(entry)] = name
    displays = defaultdict(list)
    for line in a.models.read_text(encoding="utf-8").splitlines():
        entry, _idx, display, prob = line.split("\t")
        displays[int(entry)].append((int(display), float(prob)))
    counts = Counter()
    with a.output.open("w", encoding="utf-8") as out:
        out.write("entry\tname\tfamily\tsex\tevidence\n")
        for entry in sorted(names):
            fams = Counter()
            for display, prob in displays.get(entry, []):
                ext = display_extra.get(display)
                fam, sex = extra.get(ext, (None, None)) if ext else (None, None)
                source = "extra"
                if not fam:
                    fam, sex = model_family(model_path.get(display_model.get(display), ""))
                    source = "model"
                if fam:
                    fams[fam, sex, source] += prob or 1
            # Invisible triggers and spell visuals do not speak with their own body.
            body = Counter({k: w for k, w in fams.items()
                            if k[0] not in ("creature:invisiblestalker", "creature:spells")})
            if body:
                fams = body
            families = Counter()
            for (f, _s, _src), w in fams.items():
                families[f] += w
            top, weight = families.most_common(1)[0] if families else (None, 0)
            if len(families) > 1 and weight >= 2 * sum(families.values()) / 3:
                fams = Counter({k: w for k, w in fams.items() if k[0] == top})
            if not fams:
                family, sex, ev = "unknown", "unknown", "no_display"
            else:
                keys = {(f, s) for f, s, _ in fams}
                if len(keys) == 1:
                    (family, sex), ev = next(iter(keys)), "+".join(sorted({src for *_, src in fams}))
                elif len({f for f, _ in keys}) == 1:
                    family, sex, ev = next(iter(keys))[0], "mixed", "mixed_sex"
                else:
                    family, sex, ev = "mixed", "mixed", "mixed_family"
            counts[family] += 1
            out.write(f"{entry}\t{names[entry]}\t{family}\t{sex}\t{ev}\n")
    for family, n in counts.most_common(40):
        print(f"{family}\t{n}")


if __name__ == "__main__":
    main()
