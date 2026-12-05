#!/usr/bin/env python3
"""Render one line with the Quest To Speech StyleTTS2 engine (st2say CLI) into Ogg Vorbis.

Applies the speaker's measured gain (gains.txt), an optional post-effect (ST2_FX),
and encodes with FFmpeg/libvorbis. Voices: androosio/quest-to-speech-voices, research
and non-commercial licence; output is for local, personal use and is synthetic speech.
"""
import os
from pathlib import Path
import subprocess
import tempfile

ST2SAY = Path(os.environ.get("ST2SAY", "/var/tmp/loa-qts-review.E2aVAb/build-linux/st2say"))
ESPEAK_DIR = Path(os.environ.get("ST2_ESPEAK", "/var/tmp/qts-espeak"))
VOICES = Path(os.environ.get("QTS_VOICES", "/var/tmp/loa-qts-voices"))
_gains = {}


def gain(group, sex, speaker):
    key = (group, sex)
    if key not in _gains:
        table = {}
        path = VOICES / group / "styles" / f"{group}_{sex}" / "gains.txt"
        for line in path.read_text().splitlines():
            if line and not line.startswith("#"):
                n, db = line.split()[:2]
                table[int(n)] = float(db)
        _gains[key] = table
    return _gains[key].get(speaker, 0.0)


def render(text, group, sex, speaker, espeak, fx, out, threads=2, fmt="ogg"):
    """Render text to `out` (.ogg or .mp3). Raises on failure or silence."""
    style = VOICES / group / "styles" / f"{group}_{sex}" / f"{speaker}_calm.bin"
    model = VOICES / group / f"{group}.onnx"
    env = dict(os.environ, ST2_STREAM="1")
    env.pop("ST2_FX", None)
    if fx:
        env["ST2_FX"] = fx
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        wav = Path(tmp) / "line.wav"
        r = subprocess.run([str(ST2SAY), str(ESPEAK_DIR), str(model), str(style), str(wav), text,
                            str(threads), espeak], env=env, capture_output=True, text=True)
        if r.returncode or not wav.is_file() or wav.stat().st_size < 4096:
            raise RuntimeError(f"st2say failed ({r.returncode}): {r.stderr.strip()[:300]}")
        codec = ["-c:a", "libvorbis", "-q:a", "4"] if fmt == "ogg" else ["-c:a", "libmp3lame", "-q:a", "3"]
        part = out.with_suffix(f".{os.getpid()}.part{out.suffix}")
        subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", str(wav),
                        "-af", f"volume={gain(group, sex, speaker) - 2:.1f}dB,alimiter=limit=0.95",
                        "-ar", "24000", "-ac", "1", *codec, str(part)], check=True)
        part.replace(out)
    return out
