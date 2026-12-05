#!/usr/bin/env python3
"""Stage offline speech for the static, speaker-bound NPC dialogue ledger."""
import argparse
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
import hashlib
import json
from pathlib import Path
import tempfile

from build_world_quests import CACHE_REV, MODELS, READER, digest, render, spoken, worker_init
from import_pack import duration

PACK = "LoAQuestVoice_NPCDialogue"


def quote(value):
    # Lua 5.1 accepts decimal byte escapes, not JSON's Unicode escapes.
    return '"' + ''.join(f'\\{ord(c):03d}' if ord(c) < 32 or ord(c) == 127
                         else '\\' + c if c in '\\"' else c for c in value) + '"'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ledger", type=Path)
    parser.add_argument("--cast", type=Path, required=True)
    parser.add_argument("--model-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True, help="staging parent directory, not AddOns")
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--limit", type=int, help="build a small smoke-test pack")
    args = parser.parse_args()
    if args.workers <= 0 or (args.limit is not None and args.limit <= 0):
        parser.error("workers and limit must be positive")
    args.output.mkdir(parents=True, exist_ok=True)
    final = args.output / PACK
    if final.exists():
        parser.error(f"output already exists: {final}")
    casts = {int(npc): int(gender) for npc, gender in
             (line.split('\t') for line in args.cast.read_text().splitlines())}
    model_ids = {voice: ':'.join(digest(args.model_dir / (model + ext)) for ext in ('.onnx', '.onnx.json'))
                 for voice, model in MODELS.items()}
    jobs, bindings, report = {}, [], []
    with args.ledger.open(encoding="utf-8") as stream:
        for line in stream:
            row = json.loads(line)
            if row['holds'] or row['channel'] not in ('chat', 'gossip'):
                continue
            text = spoken(row['text'])
            voice = READER.get(casts.get(row['npc']))
            if not voice or not text:
                report.append((row, 'no_confirmed_voice_class' if not voice else 'no_spoken_text'))
                continue
            token = hashlib.sha256('\0'.join((CACHE_REV, model_ids[voice], text)).encode()).hexdigest()
            path = args.cache / token[:2] / (token + '.ogg')
            if not path.is_file():
                jobs[token] = (path, voice, text)
            bindings.append((row, path))
            if len(bindings) == args.limit:
                break
    print(f'{len(bindings)} dialogue bindings; {len(jobs)} unique cache misses', flush=True)
    if jobs:
        with ProcessPoolExecutor(max_workers=args.workers, initializer=worker_init,
                                 initargs=(args.model_dir,)) as pool:
            for done, _ in enumerate(pool.map(render, jobs.values()), 1):
                if done % 500 == 0:
                    print(f'Rendered {done}/{len(jobs)}', flush=True)
    with tempfile.TemporaryDirectory(dir=args.output) as tmp:
        pack = Path(tmp) / PACK
        audio = pack / 'audio'
        audio.mkdir(parents=True)
        clips = {}
        sections = defaultdict(lambda: defaultdict(dict))
        with (pack / 'Coverage.jsonl').open('w', encoding='utf-8') as ledger:
            for row, reason in report:
                ledger.write(json.dumps(dict(row, build_status=reason), ensure_ascii=False) + '\n')
            for row, path in bindings:
                if path not in clips:
                    data = path.read_bytes()
                    seconds = duration(data)
                    rel = f'audio\\{path.name}'
                    (audio / path.name).write_bytes(data)
                    clips[path] = '{' + quote(PACK + '\\' + rel) + f', {seconds:.3f}' + '}'
                sections[row['channel']][row['npc']][row['text']] = clips[path]
                ledger.write(json.dumps(dict(row, build_status='staged', clip=path.name), ensure_ascii=False) + '\n')
        with (pack / 'Manifest.lua').open('w', encoding='utf-8', newline='\n') as stream:
            stream.write('LoAQuestVoiceNPCDialogue = {\n')
            for channel, npcs in sorted(sections.items()):
                stream.write(f'  {channel} = {{\n')
                for npc, lines in sorted(npcs.items()):
                    stream.write('    [' + quote(f'npc:{npc}') + '] = {\n')
                    for text, clip in sorted(lines.items()):
                        stream.write(f'      [{quote(text)}] = {clip},\n')
                    stream.write('    },\n')
                stream.write('  },\n')
            stream.write('}\n')
        (pack / (PACK + '.toc')).write_text(f'## Interface: 50400\n## Title: {PACK}\n\nManifest.lua\n')
        pack.rename(final)
    print(f'Staged {len(bindings)} entries in {len(clips)} clips at {final}; not installed.')


if __name__ == '__main__':
    main()
