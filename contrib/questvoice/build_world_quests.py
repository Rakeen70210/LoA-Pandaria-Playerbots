#!/usr/bin/env python3
"""Render every missing English quest pane from the LoA JSONL inventory, offline."""
import argparse
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile

from audit_quests import STAGES
from import_pack import duration, lua_entries, write_manifest

PACK = "LoAQuestVoice_World"
MODELS = {"male": "en_US-ryan-medium", "female": "en_US-ljspeech-medium"}
KEY = re.compile(r'^\s*\["([1-9][0-9]*:(?:Desc|Prog|Comp))"\]\s*=\s*\{', re.M)
CHOICES = {"he": "they", "his": "their", "him": "them", "father": "parent",
           "man": "person", "men": "people", "hero": "hero", "priest": "priest",
           "boy": "young one", "lad": "friend", "laddie": "friend", "brother": "friend",
           "brotha": "friend", "sir": "friend", "mister": "friend", "prince": "heir"}
READER = {0: "male", 1: "female"}
CACHE_REV = "piper-v1.5-ogg-v1"


def spoken(text):
    def choice(match):
        a = match[1].strip()
        b = match[2].strip()
        word = CHOICES.get(a.lower(), a if a.lower() == b.lower() else "friend")
        return word.capitalize() if a[:1].isupper() else word

    text = re.sub(r"\$[Bb]", "\n", text)
    text = re.sub(r"\$[Gg]([^:$;\n]+):([^$;\n]+);", choice, text)
    text = re.sub(r"\$[Tt]([^$;\n]+);", r"\1", text)
    text = re.sub(r"<(name|class|race)>", lambda m: {"name": "adventurer", "class": "adventurer", "race": "traveler"}[m[1].lower()], text, flags=re.I)
    text = re.sub(r"<[^<>]*>", " ", text)
    text = re.sub(r"\|c[\da-fA-F]{8}|\|r", "", text)
    text = re.sub(r"\$([ncrp])\b", lambda m: "traveler" if m[1].lower() == "r" else "adventurer", text, flags=re.I)
    text = re.sub(r"\s+([,.;!?])", r"\1", text)
    text = re.sub(r"[ \t]+", " ", text).strip()
    if not any(c.isalpha() for c in text) or re.fullmatch(r"(?:nyi|unused|tbd|placeholder)[. !?]*", text, flags=re.I):
        return ""
    return text


def cast(row, stage, genders):
    ids = row["starters"] if stage == "Desc" else row["enders"]
    if not ids or (stage == "Desc" and row["has_other_source"]):
        return "female", "reader"
    codes = {genders.get(int(i), 2) for i in ids.split(",")}
    if len(codes) == 1 and (gender := next(iter(codes))) in READER:
        return READER[gender], ids
    return "female", "reader"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def worker_init(model_dir):
    import onnxruntime as ort
    from piper import PiperVoice
    from piper.config import PiperConfig

    global voices
    voices = {}
    options = ort.SessionOptions()
    options.intra_op_num_threads = options.inter_op_num_threads = 1
    for voice, model in MODELS.items():
        path = model_dir / (model + ".onnx")
        config = PiperConfig.from_dict(json.loads(Path(str(path) + ".json").read_text(encoding="utf-8")))
        voices[voice] = PiperVoice(ort.InferenceSession(str(path), sess_options=options,
                                                       providers=["CPUExecutionProvider"]), config)


def render(job):
    import numpy as np
    import soundfile as sf
    from piper import SynthesisConfig

    path, voice, text = job
    path.parent.mkdir(parents=True, exist_ok=True)
    chunks = [part.audio_float_array for part in voices[voice].synthesize(
        text, syn_config=SynthesisConfig(noise_scale=0.5, noise_w_scale=0.333))]
    if not chunks:
        raise ValueError(f"Piper returned no audio: {text[:100]!r}")
    pcm = np.concatenate(chunks)
    if not np.any(pcm):
        raise ValueError(f"Piper returned silence: {text[:100]!r}")
    with tempfile.NamedTemporaryFile(dir=path.parent) as tmp:
        sf.write(tmp, pcm * 0.85, voices[voice].config.sample_rate, format="OGG", subtype="VORBIS")
        tmp.flush()
        data = Path(tmp.name).read_bytes()
        duration(data)
        ready = path.with_suffix(f".{os.getpid()}.ready")
        ready.write_bytes(data)
        ready.replace(path)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory", type=Path)
    parser.add_argument("--cast", type=Path, required=True)
    parser.add_argument("--model-dir", type=Path, required=True)
    parser.add_argument("--existing", type=Path, action="append", required=True, help="installed baseline/legacy manifest")
    parser.add_argument("--work", type=Path, required=True, help="persistent native filesystem work directory")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--limit", type=int, help="smoke-test only: render this many missing stages without packaging")
    args = parser.parse_args()
    args.work.mkdir(parents=True, exist_ok=True)
    dest = args.work / PACK
    if dest.exists() and not args.limit:
        parser.error(f"already exists: {dest}")
    model_hashes = {voice: [digest(args.model_dir / (name + ext)) for ext in (".onnx", ".onnx.json")]
                    for voice, name in MODELS.items()}
    existing = {key for path in args.existing for key in KEY.findall(path.read_text(encoding="utf-8"))}
    if not existing:
        parser.error("no existing clip keys found in baseline/legacy manifests")
    genders = {}
    for line in args.cast.read_text().splitlines():
        entry, gender = map(int, line.split("\t"))
        genders[entry] = gender
    rows, jobs, outputs, states = [], {}, {}, Counter()
    for line in args.inventory.open(encoding="utf-8"):
        row = json.loads(line)
        source = bool(row["starters"] or row["has_other_source"])
        for stage, field in STAGES.items():
            key = f"{row['id']}:{stage}"
            raw = row[field] or ""
            text = spoken(raw)
            artist, speakers = "", ""
            if key in existing:
                state = "existing"
            elif not raw.strip():
                state = "no_text"
            elif not text:
                state = "no_spoken_text"
            else:
                state = "generated"
                artist, speakers = cast(row, stage, genders)
                token = hashlib.sha256(json.dumps([CACHE_REV, artist, model_hashes[artist], text], ensure_ascii=False).encode()).hexdigest()
                path = args.work / "cache" / token[:2] / (token + ".ogg")
                jobs.setdefault(path, (0 if source else 1, artist, text))
                outputs[key] = path
            rows.append((row["id"], stage, row["title"], int(source), state, artist, speakers))
            states[state] += 1
    todo = [(path, artist, text) for path, (_, artist, text) in sorted(jobs.items(), key=lambda item: item[1][0]) if not path.is_file()]
    print(f"Inventory: {len(rows) // 3} quests, {dict(states)}; {len(jobs)} unique renders, {len(todo)} pending", flush=True)
    print(f"Stages with quest-source evidence: {dict(Counter(r[4] for r in rows if r[3]))}", flush=True)
    if args.limit is not None:
        todo = todo[:args.limit]
    if todo:
        with ProcessPoolExecutor(args.jobs, initializer=worker_init, initargs=(args.model_dir,)) as pool:
            for n, _ in enumerate(pool.map(render, todo, chunksize=1), 1):
                if n % 100 == 0 or n == len(todo):
                    print(f"Rendered {n}/{len(todo)} pending clips", flush=True)
    if args.limit is not None:
        return
    with tempfile.TemporaryDirectory(dir=args.work) as temp:
        stage = Path(temp) / PACK
        audio = stage / "audio"
        audio.mkdir(parents=True)
        clips, paths = {}, {}
        for key, path in outputs.items():
            if path not in paths:
                name = path.stem + ".ogg"
                shard = audio / name[:2]
                shard.mkdir(exist_ok=True)
                os.link(path, shard / name)
                ms = duration(path.read_bytes())
                relative = f"{PACK}/audio/{name[:2]}/{name}".replace("/", "\\")
                paths[path] = "{" + json.dumps(relative) + f", {ms / 1000:.3f}" + "}"
            clips[key] = paths[path]
        label = f"LoA world quest fallback ({len(clips):,} stages)"
        write_manifest(stage, "LoAQuestVoiceWorld = {\n" + f"    label = {json.dumps(label)},\n" +
                       "    clips = {\n" + lua_entries(clips, "        ") + "    },\n}\n")
        (stage / "SOURCE.txt").write_text(
            "Generated locally from LoA's English quest-pane text. Personalization is generic.\n"
            "Piper English voice models: https://huggingface.co/rhasspy/piper-voices\n"
            "LJ Speech dataset (public domain); Ryan trained on RyanSpeech (CC BY-NC-SA 4.0). Local use only.\n"
            f"SHA-256 (model, config): {json.dumps(model_hashes)}\n"
            f"LoA inventory SHA-256: {digest(args.inventory)}\n", encoding="utf-8")
        report = Path(temp) / "WorldQuestCoverage.tsv"
        with report.open("w", encoding="utf-8", newline="") as stream:
            out = csv.writer(stream, delimiter="\t")
            out.writerow(("quest_id", "stage", "title", "has_source_evidence", "coverage", "voice", "speaker_entries"))
            out.writerows(rows)
        stage.rename(dest)
        shutil.move(report, args.work / report.name)
    print(f"Built {dest}; {len(paths)} validated Oggs for {len(outputs)} keys", flush=True)


if __name__ == "__main__":
    main()
