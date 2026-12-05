#!/usr/bin/env python3
"""Render matched, offline browser auditions without touching any WoW addon."""
import argparse
import hashlib
from html import escape
from importlib.metadata import version
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import wave

from onnxruntime import InferenceSession, SessionOptions
from piper import PiperVoice, SynthesisConfig
from piper.config import PiperConfig

REVISION = '0e65c26a78e9a841beb05f417d0240aca74d38cb'
VOICES = {
    'cori': ('Cori — current voice control',
             '2e0a55e140de672aa19b182602b407607bd2e6c35fc6020c0b1516053c02e995',
             '7204f5ead17759278419129290e51ebb414f09f7ac6cd0e567532592956bbbac'),
    'alba': ('Alba — Scottish English',
             '1f9da809b6da1ef4190bb5dd6cce4f4af803274539e9cf9e0693085150bac3d7',
             'ed4b1f015a8aae5eb26d4bdeed7b712c660f5698a0dd954aa6df9c8be60b900b'),
    'northern_english_male': ('Northern English — male narrator',
             '41199d55776c142c151e018cf77bea80ca5f01b7b834f81cd781df5b751bf2fb',
             '0159d481609238e47e31114496d004b86d7b49d1f95a81adfb6e5ff758d99013'),
}


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def render(pilot, models, out):
    tracks = {}
    credits = out / 'credits'
    credits.mkdir()
    manifest = {'revision': pilot['revision'], 'model_revision': REVISION,
                'piper': version('piper-tts'), 'paragraph_pause_seconds': 0.55,
                'loudness_target': '-18 LUFS', 'voices': VOICES, 'tracks': []}
    options = SessionOptions()
    options.intra_op_num_threads = options.inter_op_num_threads = 1
    for key, (label, model_hash, config_hash) in VOICES.items():
        model = models / key / f'en_GB-{key}-medium.onnx'
        config_file = model.with_suffix('.onnx.json')
        if (sha(model), sha(config_file)) != (model_hash, config_hash):
            raise ValueError(f'{key}: model or config hash differs from pinned revision')
        shutil.copyfile(model.parent / 'MODEL_CARD', credits / f'{key}.md')
        config = PiperConfig.from_dict(json.loads(config_file.read_text(encoding='utf8')))
        voice = PiperVoice(InferenceSession(str(model), sess_options=options,
                                            providers=['CPUExecutionProvider']), config)
        settings = SynthesisConfig(length_scale=1.06, noise_scale=0.5, noise_w_scale=0.333)
        for p in pilot['places']:
            with tempfile.TemporaryDirectory() as temp:
                wav_file = Path(temp) / 'take.wav'
                with wave.open(str(wav_file), 'wb') as wav:
                    wav.setparams((1, 2, config.sample_rate, 0, 'NONE', 'not compressed'))
                    for i, text in enumerate(p['paragraphs']):
                        if i:
                            wav.writeframes(b'\0' * (2 * round(config.sample_rate * 0.55)))
                        for name, hint in pilot['pronunciation'].items():
                            text = text.replace(name, hint)
                        # Match text and paragraph timing across the three voices.
                        for chunk in voice.synthesize(text, settings):
                            wav.writeframes(chunk.audio_int16_bytes)
                name = f"{p['id']}--{key}.mp3"
                subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-i', str(wav_file),
                                '-af', 'loudnorm=I=-18:TP=-2:LRA=7', '-ar', '44100', '-b:a', '128k',
                                str(out / name)], check=True)
            subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-xerror', '-i', str(out / name),
                            '-f', 'null', '-'], check=True)
            seconds = float(subprocess.check_output(['ffprobe', '-v', 'error', '-show_entries',
                              'format=duration', '-of', 'csv=p=0', str(out / name)], text=True))
            if not 25 < seconds < 120:
                raise ValueError(f'{name}: unexpectedly {seconds:.2f}s')
            tracks[p['id'], key] = (name, seconds)
            manifest['tracks'].append({'path': name, 'seconds': round(seconds, 2), 'sha256': sha(out / name)})
            print(f"{p['name']} / {label}: {seconds:.1f}s", flush=True)
    (out / 'Manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf8')
    html = ['<!doctype html><html lang="en"><meta charset="utf-8"><title>LoA storyteller audition</title>',
            '<style>body{max-width:55rem;margin:2rem auto;padding:0 1rem;font:1rem/1.6 system-ui}'
            'section{border-top:1px solid gray;margin:2rem 0}audio{width:min(100%,28rem);display:block}</style>',
            '<h1>LoA storyteller audition</h1><p>Listen to the <strong>same new script</strong> in each voice. '
            'Cori is the voice used by the installed area pack, not its old script. '
            'Nothing here plays automatically or changes WoW.</p>',
            '<p>Which voice would you listen to for a minute? What words sound unnatural? '
            'Does each piece explain the place without repeating the others?</p>']
    for p in pilot['places']:
        html.append(f"<section><h2>{escape(p['name'])}</h2>")
        for key, (label, _, _) in VOICES.items():
            name, seconds = tracks[p['id'], key]
            html.append(f'<p>{escape(label)} · {seconds:.0f}s <audio controls preload="none" '
                        f'aria-label="{escape(label)}" src="{name}"></audio></p>')
        html += ['<details><summary>Read the script</summary>',
                 *(f'<p>{escape(t)}</p>' for t in p['paragraphs']), '</details></section>']
    html.append('<p>Locally generated with Piper. Model cards: ' + ', '.join(
        f'<a href="credits/{key}.md">{escape(label)}</a>' for key, (label, _, _) in VOICES.items()) + '</p>')
    html.append("<script>document.addEventListener('play',e=>{if(e.target.tagName==='AUDIO')"
                "document.querySelectorAll('audio').forEach(a=>{if(a!==e.target)a.pause()})},true)</script></html>")
    (out / 'Listen.html').write_text('\n'.join(html) + '\n', encoding='utf8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pilot', type=Path)
    parser.add_argument('--models', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists() or args.output.is_symlink():
        parser.error('use a fresh output directory')
    pilot = json.loads(args.pilot.read_text(encoding='utf8'))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as temp:
        staging = Path(temp) / 'audition'
        staging.mkdir()
        render(pilot, args.models, staging)
        shutil.copyfile(args.pilot, staging / 'Pilot.json')
        staging.rename(args.output)


if __name__ == '__main__':
    main()
