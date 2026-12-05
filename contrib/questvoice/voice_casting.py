#!/usr/bin/env python3
"""Assign each dialogue NPC a Quest To Speech (StyleTTS2) speaker by race and sex.

Inputs: npc-race.tsv from classify_npc_race.py, the world quest cast.tsv (entry ->
0 male / 1 female / 2 unknown, from creature_model_info), and the QTS voice root.
Speakers are chosen by a stable hash of the NPC's *name* within its race/sex pool,
so recurring characters (every "Thrall" entry) keep one voice. Speakers with a
designed post-effect (fx.txt: cyborg, ghost, suboct, demon, ...) are excluded from
ordinary pools and used only where a rule asks for that effect.
"""
import argparse
import csv
import hashlib
from pathlib import Path
import re

# family -> sex -> list of (group, ordinary speakers only?) ; first entry is the pool.
RACE = {
    "human": ("american_standard_v2", "american_standard_v2"),
    "bloodelf": ("british_v2", "british_v2"),
    "nightelf": ("american_refined_v2", "american_refined_v2"),
    "worgen": ("british_v2", "british_v2"),
    "dwarf": ("scottish_v2", "scottish_v2"),
    "gnome": ("irish_v2", "irish_v2"),
    "goblin": ("american_brash_v2", "american_brash_v2"),
    "orc": ("american_deep_v2", "american_deep_v2"),
    "undead": ("american_character_v2", "american_character_v2"),
    "tauren": ("native_american_v2", "native_american_v2"),
    "troll": ("caribbean_v2", "caribbean_v2"),
    "draenei": ("eastern_european_v2", "eastern_european_v2"),
    "pandaren": ("american_calm_v2", "american_calm_v2"),
    "vrykul": ("scottish_v2", "scottish_v2"),
    "tuskarr": ("american_calm_v2", "american_calm_v2"),
    "naga": ("american_refined_v2", "american_refined_v2"),
}
# Post-effect applied to a whole family (race feel), on top of an ordinary speaker.
RACE_FX = {"undead": "ghostlight 0.15", "naga": "ghostlight 0.15"}
# Alternatives offered in the audition only.
ALTERNATIVES = {
    "pandaren": ("mandarin_v2", "mandarin_v2"),
    "undead": ("british_v2", "british_v2"),
    "gnome": ("american_character_v2", "american_character_v2"),
    "human": ("american_heroic_v2", "american_standard_v2"),
}

# Named characters and hero model folders: (family-like group, sex, fixed speaker or None, fx or None).
HEROES = {
    "jaina": ("american_refined_v2", "female", None, None),
    "tyrande": ("american_refined_v2", "female", None, None),
    "ladysylvanaswindrunner": ("british_v2", "female", None, "ghostlight 0.15"),
    "velen": ("eastern_european_v2", "male", None, None),
    "kingvarianwrynn": ("american_heroic_v2", "male", None, None),
    "shaman_thrall": ("american_deep_v2", "male", None, None),
    "garrosh": ("american_deep_v2", "male", None, None),
    "garrosh2": ("american_deep_v2", "male", None, None),
    "arthaslichking": ("american_heroic_v2", "male", 4, None),
    "voljin": ("caribbean_v2", "male", None, None),
    "chenstormstout": ("american_calm_v2", "male", None, None),
    "anduin": ("american_standard_v2", "male", None, None),
    "malfurionstormrage": ("american_refined_v2", "male", None, None),
    "illidan": ("american_deep_v2", "male", 23, None),
    "deathwing": ("american_heroic_v2", "male", 5, None),
    "alexstrasza": ("american_refined_v2", "female", None, "dragon 0.25"),
    "ysera": ("american_calm_v2", "female", None, "dragon 0.25"),
    "kalecgos": ("british_v2", "male", None, None),
    "medivh": ("british_v2", "male", None, None),
    "rexxar": ("american_deep_v2", "male", None, None),
    "kaelthas": ("british_v2", "male", None, None),
    "akama": ("eastern_european_v2", "male", None, None),
    "ladyvashj": ("american_refined_v2", "female", None, "ghostlight 0.15"),
    "azshara": ("american_refined_v2", "female", None, None),
    "ladynazjar": ("american_refined_v2", "female", None, "ghostlight 0.15"),
    "terenasmenethil": ("american_heroic_v2", "male", 2, None),
    "kelthuzad": ("american_heroic_v2", "male", 4, None),
    "chogall": ("american_deep_v2", "male", None, None),
}
# Creature folder keywords -> (group, default sex or None, fx tag, effect speakers only?)
# Checked in order; first match wins.
CREATURE_RULES = [
    (r"kid", ("american_character_v2", None, None, False)),
    (r"earthen|irondwarf|golemdwarven|stonekeeper|thorum", ("american_deep_v2", None, "suboct", True)),
    (r"etherial|ethereal|shade|ghost|spirit|wisp|banshee|valkier|wraith|vapor|revenant", ("american_character_v2", None, "ghost", True)),
    (r"clockwork|spidertank|robot|mechan|gyrocopter|golem|bombbot|shredder|siege|vehicle", ("american_character_v2", None, "cyborg", True)),
    (r"abom|fleshgolem|fleshgiant|fleshtitan|superzombie", ("american_deep_v2", "male", "abom", True)),
    (r"demon|dreadlord|eredar|pitlord|doomguard|felguard|infernal|moarg|wrathguard|kiljaeden|malganis|succubus|imp|satyr|shivan|felreaver|felbeast|voidlord|voidcaller|voidwalker|abyssal|overfiend", ("american_deep_v2", "male", "demon", True)),
    (r"dragon|drake|wyrm|protodrake|whelp|serpent|hydra", ("american_heroic_v2", None, None, False)),
    (r"giant|elemental|titan|gronn|ettin|magnataur|ancient|keeper|treant|ent$|forceofnature|therazane|ragnaros|neptulon|alakir", ("american_deep_v2", None, None, False)),
    (r"ogre|troglodyte|gnoll|quillboar|furbolg|wolvar|centaur|yeti|hozu|hobgoblin|ettin|vrykul|tauren|taunka|yak|mogu|mantid|tolvir|sherpa|yaungol|yaunka", ("american_deep_v2", None, None, False)),
    (r"kobold|murloc|snobold|gremlin|sporeling|frog|pygmy|grell|verming|jinyu|arakkoa|harpy|sprite|cupid", ("american_character_v2", None, None, False)),
    (r"naga|siren|dryad|nymph|oracle|lasher", ("american_refined_v2", None, None, False)),
    (r"necromancer|lich|cryptlord|cryptfiend|nerubian|geist|ghoul|zombie|skeleton|bone|wight|undead|vampyr|bloodprince|bloodqueen", ("american_character_v2", None, "ghostlight 0.15", False)),
    (r"troll", ("caribbean_v2", None, None, False)),
    (r"pandaren", ("american_calm_v2", None, None, False)),
    (r"human|pirate|peasant|farmer|citizen|blacksmith|madscientist|merchant", ("american_standard_v2", None, None, False)),
    (r"gnome", ("irish_v2", None, None, False)),
    (r"goblin", ("american_brash_v2", None, None, False)),
    (r"bloodelf|highelf|crackelf|felelf", ("british_v2", None, None, False)),
    (r"draenei|broken", ("eastern_european_v2", None, None, False)),
    (r"orc", ("american_deep_v2", None, None, False)),
]
FEMALE_HINT = re.compile(r"female|queen|lady|matron|nymph|dryad|banshee|siren|valkier|freia|ysera|alexstrasza|harpy|succubus|naga.*female")
ESPEAK = {}


def speakers(voices, group, sex, effect=None):
    """Ordinary (no designed effect) speakers, or the speakers with that effect."""
    d = voices / group / "styles" / f"{group}_{sex}"
    if not d.is_dir():
        return d, []
    fx = {}
    if (d / "fx.txt").is_file():
        for line in (d / "fx.txt").read_text().splitlines():
            if line and not line.startswith("#"):
                n, kind = line.split()[:2]
                fx[int(n)] = (kind, line.split(None, 1)[1])
    ids = sorted(int(p.name.split("_")[0]) for p in d.glob("*_calm.bin"))
    if effect is None:
        return d, [(i, None) for i in ids if i not in fx]
    return d, [(i, fx[i][1]) for i in ids if i in fx and fx[i][0] == effect.split()[0]]


def pick(pool, name, salt):
    digest = hashlib.sha256(f"{salt}\0{name.strip().lower()}".encode()).digest()
    return pool[int.from_bytes(digest[:8], "big") % len(pool)]


def cast_npc(voices, name, family, sex, model_sex, alt=False):
    """Return (group, sex, speaker, fx, rule) or None."""
    fallback_sex = {0: "male", 1: "female"}.get(model_sex)
    if family.startswith("creature:"):
        folder = family[9:]
        if folder in HEROES:
            group, hsex, fixed, fx = HEROES[folder]
            d, pool = speakers(voices, group, hsex)
            if fixed is not None:
                d, pool = speakers(voices, group, hsex, None)
                allfx = speakers(voices, group, hsex, fx_kind(voices, group, hsex, fixed))[1] if fx is None else []
                pool = [p for p in (pool + allfx) if p[0] == fixed] or pool
            spk, sfx = pick(pool, name, group)
            return group, hsex, spk, fx or sfx, "hero:" + folder
        for pattern, (group, rsex, effect, only_fx) in CREATURE_RULES:
            if re.search(pattern, folder):
                s = rsex or fallback_sex or ("female" if FEMALE_HINT.search(folder) else "male")
                if only_fx and effect:
                    d, pool = speakers(voices, group, s, effect)
                    if not pool:
                        d, pool = speakers(voices, group, "male", effect)
                        s = "male" if pool else s
                    if pool:
                        spk, sfx = pick(pool, name, group + effect)
                        return group, s, spk, sfx, "creature:" + pattern
                d, pool = speakers(voices, group, s)
                if not pool:
                    s = "male"
                    d, pool = speakers(voices, group, s)
                spk, _ = pick(pool, name, group)
                return group, s, spk, (effect if effect and not only_fx else None), "creature:" + pattern
        s = fallback_sex or ("female" if FEMALE_HINT.search(folder) else "male")
        d, pool = speakers(voices, "american_deep_v2", s)
        spk, _ = pick(pool, name, "default")
        return "american_deep_v2", s, spk, None, "creature:default"
    if family in RACE:
        groups = ALTERNATIVES.get(family, RACE[family]) if alt else RACE[family]
        if sex not in ("male", "female"):
            sex = fallback_sex  # mixed: rendered per runtime UnitSex instead
        if sex is None:
            return None
        group = groups[0] if sex == "male" else groups[1]
        d, pool = speakers(voices, group, sex)
        spk, _ = pick(pool, name, group)
        return group, sex, spk, RACE_FX.get(family), "race:" + family
    return None


def fx_kind(voices, group, sex, speaker):
    d = voices / group / "styles" / f"{group}_{sex}" / "fx.txt"
    if d.is_file():
        for line in d.read_text().splitlines():
            if line and not line.startswith("#") and int(line.split()[0]) == speaker:
                return line.split()[1]
    return "none"


def espeak(voices, group):
    if group not in ESPEAK:
        ESPEAK[group] = next((voices / group / "styles").glob("*/espeak.txt")).read_text().strip()
    return ESPEAK[group]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("race", type=Path)
    p.add_argument("gender", type=Path, help="cast.tsv: entry<TAB>0|1|2")
    p.add_argument("voices", type=Path)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    gender = {int(x): int(y) for x, y in (l.split() for l in a.gender.read_text().splitlines())}
    done = skipped = 0
    with a.race.open(encoding="utf-8") as src, a.output.open("w", encoding="utf-8") as out:
        out.write("entry\tname\tfamily\tsex\tgroup\tvoice_sex\tspeaker\tespeak\tfx\trule\n")
        for row in csv.DictReader(src, delimiter="\t"):
            entry = int(row["entry"])
            sexes = ("male", "female") if row["sex"] == "mixed" else (row["sex"],)
            for sex in sexes:
                r = cast_npc(a.voices, row["name"], row["family"], sex, gender.get(entry))
                if not r:
                    skipped += 1
                    continue
                group, vsex, spk, fx, rule = r
                out.write(f"{entry}\t{row['name']}\t{row['family']}\t{sex}\t{group}\t{vsex}\t{spk}\t"
                          f"{espeak(a.voices, group)}\t{fx or ''}\t{rule}\n")
                done += 1
    print(f"cast {done} rows; {skipped} without a voice class")


if __name__ == "__main__":
    main()
