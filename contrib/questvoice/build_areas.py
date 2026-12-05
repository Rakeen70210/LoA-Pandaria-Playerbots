#!/usr/bin/env python3
"""Build the optional local LoA area narration pack with the pinned Piper voice."""
import argparse
import hashlib
import io
import json
import shutil
import subprocess
import tempfile
import wave
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from import_pack import unique_pairs, write_clip, write_manifest

NAME = "LoAQuestVoice_Areas"
MODEL = "en_GB-cori-medium.onnx"
REVISION = "0e65c26a78e9a841beb05f417d0240aca74d38cb"
HASHES = {
    MODEL: "2e0a55e140de672aa19b182602b407607bd2e6c35fc6020c0b1516053c02e995",
    MODEL + ".json": "7204f5ead17759278419129290e51ebb414f09f7ac6cd0e567532592956bbbac",
}


def validated(zones):
    if not isinstance(zones, dict) or not zones:
        raise ValueError("expected a JSON object of zones")
    for zone, entries in sorted(zones.items()):
        if not zone or not valid_name(zone) or not isinstance(entries, dict) or not entries.get(""):
            raise ValueError(f"expected a zone with an intro under the empty-string key: {zone!r}")
        for subzone, script in sorted(entries.items()):
            if not valid_name(subzone) or not isinstance(script, str) or not script.strip():
                raise ValueError(f"invalid area or script: {zone!r} / {subzone!r}")
            yield zone, subzone, script


def valid_name(name):
    return all(c.isprintable() and c != "|" for c in name)


def lua_string(text):
    # Write literal enUS UTF-8: Lua 5.1 does not understand JSON's Unicode escapes.
    return json.dumps(text, ensure_ascii=False)


def render_init(model_dir):
    from onnxruntime import InferenceSession, SessionOptions
    from piper import PiperVoice, SynthesisConfig
    from piper.config import PiperConfig

    global VOICE, SYNTH
    config = PiperConfig.from_dict(json.loads((model_dir / (MODEL + ".json")).read_text(encoding="utf8")))
    options = SessionOptions()
    options.intra_op_num_threads = options.inter_op_num_threads = 1
    VOICE = PiperVoice(InferenceSession(str(model_dir / MODEL), sess_options=options,
                                        providers=["CPUExecutionProvider"]), config)
    SYNTH = SynthesisConfig(length_scale=1.06, noise_scale=0.5, noise_w_scale=0.333)


def render(item):
    key, text = item
    wav = io.BytesIO()
    with wave.open(wav, "wb") as stream:
        VOICE.synthesize_wav(text, stream, SYNTH)
    ogg = subprocess.run([
        "ffmpeg", "-nostdin", "-hide_banner", "-v", "error", "-filter_threads", "1", "-f", "wav", "-i", "pipe:0",
        "-af", "loudnorm=I=-18:TP=-2:LRA=7", "-ar", "22050", "-c:a", "libvorbis", "-q:a", "5",
        "-f", "ogg", "pipe:1",
    ], input=wav.getvalue(), stdout=subprocess.PIPE, check=True).stdout
    return key, ogg


def build(scripts, aliases, excluded, model_dir, output, jobs):
    for filename, sha256 in HASHES.items():
        with (model_dir / filename).open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != sha256:
                raise ValueError(f"unexpected SHA-256 for {filename}")
    if not shutil.which("ffmpeg"):
        raise ValueError("ffmpeg with libvorbis is required")
    audio = output / "audio"
    audio.mkdir()
    clips = {}
    with ProcessPoolExecutor(jobs, initializer=render_init, initargs=(model_dir,)) as pool:
        for key, ogg in pool.map(render, sorted(scripts.items())):
            filename = hashlib.sha256(key.encode()).hexdigest()[:20] + ".ogg"
            clips[key] = write_clip(audio, filename, ogg)
            if len(clips) % 250 == 0:
                print(f"Rendered {len(clips)}/{len(scripts)}", flush=True)
    area_manifest(output, clips, aliases, excluded)


def area_manifest(output, clips, aliases, excluded):
    available = clips.keys() - set(excluded)
    test_key = "The Wandering Isle|" if "The Wandering Isle|" in available else sorted(available)[0]
    bindings = "".join(f"        [{lua_string(k)}] = {clips[k]},\n" for k in sorted(clips))
    aliases_lua = "".join(f"        [{lua_string(k)}] = {lua_string(v)},\n" for k, v in sorted(aliases.items()))
    write_manifest(output, "LoAQuestVoiceAreas = {\n"
                   f"    count = {len(clips)}, test = {lua_string(test_key)},\n"
                   "    clips = {\n" + bindings + "    },\n"
                   "    aliases = {\n" + aliases_lua + "    },\n"
                   "    excluded = {\n" + "".join(f"        [{lua_string(k)}] = true,\n" for k in sorted(excluded))
                   + "    },\n}\n")
    (output / "SOURCE.txt").write_text(
        "Area introductions generated locally with Piper 1.5.0.\n"
        "Includes original LoA scripts and, in catalog builds, data-derived location notes and excerpts\n"
        "from the locally extracted Blizzard World of Warcraft 5.4.8 English client data.\n"
        "Local use; do not redistribute client-derived recordings without permission.\n"
        f"Voice: {MODEL} (Cori Samuel; British English phonemes).\n"
        f"https://huggingface.co/rhasspy/piper-voices/tree/{REVISION}/en/en_GB/cori/medium\n"
        "Training data: NVIDIA Hi-Fi Multi-Speaker English TTS, reader 92, CC BY 4.0.\n"
        "https://www.openslr.org/109/ | https://creativecommons.org/licenses/by/4.0/\n"
        f"Model SHA-256: {HASHES[MODEL]}\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scripts", type=Path, nargs="*")
    parser.add_argument("--catalog", type=Path, help="build from generate_world_areas.py output")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--model-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.jobs < 1 or bool(args.catalog) == bool(args.scripts):
            raise ValueError("give either --catalog or script files, and a positive --jobs")
        if args.catalog:
            catalog = json.loads(args.catalog.read_text(encoding="utf8"), object_pairs_hook=unique_pairs)
            scripts, aliases = catalog["scripts"], catalog["aliases"]
            excluded = set(catalog.get("excluded", ()))
            if not excluded < scripts.keys():
                raise ValueError("invalid catalog exclusions")
            if not scripts or not all(k.count("|") == 1 and k.split("|", 1)[0] and
                                      all(map(valid_name, k.split("|"))) for k in scripts.keys() | aliases.keys()):
                raise ValueError("invalid catalog key")
            if scripts.keys() & aliases.keys() or not set(aliases.values()) <= scripts.keys():
                raise ValueError("invalid catalog alias")
            if not all(isinstance(text, str) and text.strip() for text in scripts.values()):
                raise ValueError("empty catalog script")
        else:
            zones = {}
            for path in args.scripts:
                source = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_pairs)
                if not isinstance(source, dict) or zones.keys() & source.keys():
                    raise ValueError(f"expected distinct zone keys in {path}")
                zones.update(source)
            scripts = {f"{z}|{s}": t for z, s, t in validated(zones)}
            aliases, excluded = {}, set()
        args.output.mkdir(parents=True, exist_ok=True)
        destination = args.output / NAME
        if destination.exists() or destination.is_symlink():
            raise ValueError(f"already exists: {destination}; build elsewhere before replacing")
        with tempfile.TemporaryDirectory(prefix=".questvoice-areas-", dir=args.output) as tmp:
            staging = Path(tmp) / NAME
            staging.mkdir()
            build(scripts, aliases, excluded, args.model_dir, staging, args.jobs)
            shutil.move(staging, destination)
        print(f"Built {len(scripts)} area intros at {destination}")
    except (OSError, ValueError, ImportError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Build failed: {exc}\n")


if __name__ == "__main__":
    main()
