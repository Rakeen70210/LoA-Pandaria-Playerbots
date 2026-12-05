#!/usr/bin/env python3
"""Offline dialogue comparison. Scores prioritize review; they never approve casting."""
import argparse
from contextlib import ExitStack
import csv
from difflib import SequenceMatcher
from pathlib import Path
import re
import subprocess
from zipfile import ZipFile


def words(text, game=False):
    if game:
        text = re.sub(r"\$[gG]([^:;]*):([^;]*);", r" \1 \2 ", text)
        text = re.sub(r"\$[nrc]", " PLAYERPLACEHOLDER ", text, flags=re.I)
        text = re.sub(r"\$[bB]", " ", text)
    text = text.lower().replace("’", "'")
    for a, b in (("it's", "it is"), ("you've", "you have"), ("we've", "we have"),
                 ("you're", "you are"), ("we're", "we are"), ("don't", "do not")):
        text = re.sub(rf"\b{a}\b", b, text)
    tokens = re.findall(r"[a-z0-9]+(?:'[a-z]+)?", text)
    # Preserve real forms of address outside a player substitution; scores
    # are allowed to penalize differences rather than hide changed words.
    return tokens


def score(expected, spoken):
    target, actual = words(expected, game=True), words(spoken)
    matcher = SequenceMatcher(None, target, actual, autojunk=False)
    core = [(i, token) for i, token in enumerate(target) if token != "playerplaceholder"]
    matched = {i + j for i, _, size in matcher.get_matching_blocks() for j in range(size)}
    if not core:
        return 0, 0, 0
    endings = core[-min(6, len(core)):]
    coverage = sum(i in matched for i, _ in core) / len(core)
    ending = sum(i in matched for i, _ in endings) / len(endings)
    precision = len(matched) / len(actual) if actual else 0
    return coverage, ending, precision


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("review", type=Path)
    p.add_argument("archives", type=Path, nargs="+")
    p.add_argument("--output", type=Path, required=True)
    p.add_argument("--model", default="base.en", help="locally cached model name or directory")
    p.add_argument("--npc", type=int, action="append", help="select one or more speaker IDs")
    p.add_argument("--limit", type=int, default=100)
    p.add_argument("--skip", type=int, default=0, help="skip this many filtered candidates")
    p.add_argument("--threads", type=int, default=4)
    args = p.parse_args()
    paths = {path.name: path for path in args.archives}
    if len(paths) != len(args.archives) or min(args.limit, args.threads) < 1 or args.skip < 0:
        p.error("need distinct basenames, positive limit/threads and nonnegative skip")
    from faster_whisper import WhisperModel
    import numpy as np

    model = WhisperModel(args.model, device="cpu", compute_type="int8", cpu_threads=args.threads,
                         local_files_only=True)
    with ExitStack() as stack:
        archives = {name: stack.enter_context(ZipFile(path)) for name, path in paths.items()}
        source = stack.enter_context(args.review.open(encoding="utf-8", newline=""))
        dest = stack.enter_context(args.output.open("x", encoding="utf-8", newline=""))
        reader = csv.DictReader(source, delimiter="\t")
        writer = csv.DictWriter(dest, delimiter="\t", fieldnames=[*reader.fieldnames,
                                "text_coverage", "ending_coverage", "spoken_precision", "transcript"])
        writer.writeheader()
        selected = done = 0
        npcs = {str(n) for n in args.npc or []}
        for row in reader:
            if row["state"] == "keep-curated" or row["archive"] not in archives:
                continue
            if npcs and npcs.isdisjoint(row["speaker_candidates"].split(",")):
                continue
            selected += 1
            if selected <= args.skip:
                continue
            audio = archives[row["archive"]].read(row["member"])
            pcm = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-xerror", "-i", "pipe:0",
                                  "-map", "0:a:0", "-ac", "1", "-ar", "16000", "-f", "f32le", "pipe:1"],
                                 input=audio, capture_output=True)
            if pcm.returncode or not pcm.stdout:
                raise ValueError(f'{row["member"]}: failed to decode: {pcm.stderr.decode(errors="replace")}')
            samples = np.frombuffer(pcm.stdout, dtype="<f4")
            segments, _ = model.transcribe(samples, language="en", beam_size=5,
                                           condition_on_previous_text=False)
            spoken = " ".join(s.text.strip() for s in segments)
            coverage, ending, precision = score(row["mop_text"], spoken)
            writer.writerow(dict(row, text_coverage=f"{coverage:.3f}", ending_coverage=f"{ending:.3f}",
                                 spoken_precision=f"{precision:.3f}", transcript=spoken))
            dest.flush()
            done += 1
            if done == args.limit:
                break
    print(f"Compared {done} clips; no audio has been approved or installed.")


if __name__ == "__main__":
    main()
