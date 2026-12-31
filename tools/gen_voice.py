#!/usr/bin/env python3
"""gen_voice.py - the mage's voice, one set of clips per age.

    python tools/gen_voice.py                 # takes -> assets/audio/voice/<age>/*.ogg
    python tools/gen_voice.py --name hurt_0   # just one line
    python tools/gen_voice.py --record MODEL  # speak new takes first (see below)

Two steps. "Recording" speaks every line of LINES with a neural voice and
keeps the driest result as tools/voice_takes/<name>.flac. Neural speech is
random, so the takes are kept in the project and only made again on purpose.
Ageing then takes each recording apart (WORLD vocoder: pitch, formants,
breath) and puts it together again for every age in AGES. All ages come from
the same take, so the mage stays the same person and only the voice ages.

The voice is Piper's de_DE-thorsten_emotional-medium, trained on the
Thorsten-Voice dataset by Thorsten Mueller, which is public domain (CC0).
Piper itself (GPL) is only a tool here; nothing of it ships with the game.

Needs numpy, scipy, soundfile and pyworld; --record also piper-tts, the
model's .onnx + .json, and is the only step that is not reproducible.
"""
import argparse
import os
import warnings
import zlib
from concurrent.futures import ProcessPoolExecutor

import numpy as np
import soundfile as sf
from scipy.signal import butter, resample_poly, sosfilt, sosfiltfilt

warnings.filterwarnings("ignore")

HERE = os.path.dirname(os.path.abspath(__file__))
TAKES = os.path.join(HERE, "voice_takes")
OUT = os.path.join(HERE, "..", "assets", "audio", "voice")
SR = 22050

# The model's moods, by speaker id.
AMUSED, ANGRY, DISGUSTED, DRUNK, NEUTRAL, SLEEPY, SURPRISED, WHISPER = range(8)

# name: (text in German spelling, mood, speaking pace, kind)
# The tongue is the one Meister Aldric dies with in the intro:
#   "Vael'thar ossun, keth varume ... ithra nol saveth."
LINES = {
    "bolt_0":     ("Wael!",                      ANGRY,     0.9, "call"),
    "bolt_1":     ("Noll!",                      ANGRY,     0.9, "call"),
    "bolt_2":     ("Sawet!",                     ANGRY,     0.9, "call"),
    "finisher_0": ("Keht warruhme!",             ANGRY,     0.95, "spell"),
    "finisher_1": ("Wael keht!",                 ANGRY,     0.95, "spell"),
    "lightning_0": ("Iehtra!",                   ANGRY,     1.0, "spell"),
    "lightning_1": ("Iehtra wael!",              ANGRY,     1.0, "spell"),
    "skeleton_0": ("Ossuhn, sawet!",             ANGRY,     1.05, "spell"),
    "skeleton_1": ("Sawet ossuhn!",              DISGUSTED, 1.0, "spell"),
    "corpse_0":   ("Ossuhn keht!",               ANGRY,     0.95, "spell"),
    "rift_0":     ("Noll warruh!",               DISGUSTED, 0.9, "spell"),
    "nova_0":     ("Iehtra noll!",               ANGRY,     0.95, "spell"),
    "maw_0":      ("Wael noll ossuhn!",          DISGUSTED, 1.05, "spell"),
    "siphon_0":   ("Sawet, sawet.",              DRUNK,     1.0, "spell"),
    "mantle_0":   ("Warruhme keht!",             ANGRY,     1.0, "spell"),
    "totem_0":    ("Iehtra ossuhn!",             ANGRY,     1.0, "spell"),
    "forged_0":   ("Waeltar!",                   ANGRY,     1.0, "spell"),
    "slam_0":     ("Hah!",                       ANGRY,     0.8, "effort"),
    "slam_1":     ("Hoh!",                       ANGRY,     0.8, "effort"),
    "slam_2":     ("Hua!",                       ANGRY,     0.8, "effort"),
    "dash_0":     ("Uff!",                       ANGRY, 0.8, "effort"),
    "dash_1":     ("Hach!",                        ANGRY, 0.7, "effort"),
    "dash_2":     ("Hu!",                        ANGRY,     0.7, "effort"),
    "jump_0":     ("Haah!",                      ANGRY,    0.8, "effort"),
    "jump_1":     ("Hö!",                        ANGRY,    0.8, "effort"),
    "hurt_0":     ("Ach!",                        ANGRY,     0.8, "pain"),
    "hurt_1":     ("Uff.",                        ANGRY,     0.8, "pain"),
    "hurt_2":     ("Ugh!",                        ANGRY, 0.8, "pain"),
    "hurt_3":     ("Aua!",                       ANGRY,     0.8, "pain"),
    "wound_0":    ("Urgh!",                     ANGRY,     1.2, "pain"),
    "wound_1":    ("Hrah!",                      ANGRY,     1.2, "pain"),
    "wound_2":    ("Aargh!",                      ANGRY, 1.2, "pain"),
    "death_0":    ("Aaaah! Ossuhn.",             DRUNK,     1.3, "dying"),
    "death_1":    ("Oooh. Sawet.",               SLEEPY,    1.3, "dying"),
    "awe_0":      ("Ooh! Waeltar.",              SURPRISED, 1.1, "bark"),
    "awe_1":      ("Aah. Sawet.",                AMUSED,    1.1, "bark"),
    "triumph_0":  ("Waeltar ossuhn, keht warruhme!", ANGRY, 1.05, "spell"),
    "weary_0":    ("Oh, noll.",                  SLEEPY,    1.1, "bark"),
    "weary_1":    ("Uff. Ohh.",                  ANGRY,     1.2, "bark"),
    "year_0":     ("Hm. Iehtra.",                NEUTRAL,   1.1, "bark"),
}

# The same ages as assets/character/mage_<age>.glb. pitch: Hz of calm speech;
# size: formants, > 1 is a shorter throat; span: how far a shout still climbs;
# pace: > 1 is slower; breath, rough, tremor: 0..1; dark: dB/octave above
# 1 kHz; force: overall gain. Men's voices sink until fifty or so, then
# thin out and rise again as the cords stiffen.
AGES = {
    #     pitch  size   span  pace  breath rough tremor dark  force
    16: (152.0, 1.120, 0.95, 0.94, 0.08, 0.00, 0.00,  0.6, 1.00),
    22: (130.0, 1.050, 0.92, 0.97, 0.03, 0.02, 0.00,  0.3, 1.00),
    30: (115.0, 1.000, 0.90, 1.00, 0.00, 0.04, 0.00,  0.0, 1.00),
    40: (106.0, 0.970, 0.86, 1.02, 0.02, 0.10, 0.00, -0.3, 1.00),
    50: (102.0, 0.950, 0.82, 1.05, 0.08, 0.22, 0.06, -0.6, 0.98),
    60: (106.0, 0.945, 0.76, 1.10, 0.18, 0.38, 0.20, -1.0, 0.94),
    72: (117.0, 0.950, 0.68, 1.17, 0.34, 0.55, 0.50, -1.4, 0.88),
    90: (134.0, 0.965, 0.58, 1.27, 0.55, 0.75, 1.00, -1.8, 0.80),
}
CALM_HZ = 125.0   # the recorded speaker's own calm pitch


def rng_for(name):
    return np.random.default_rng(zlib.crc32(name.encode()))


def wander(r, n, rate_hz, frame_s):
    """Smooth random curve, about -1..1, `rate_hz` new values per second."""
    k = max(2, int(n * frame_s * rate_hz) + 2)
    return np.interp(np.linspace(0, k - 1, n), np.arange(k), r.uniform(-1, 1, k))


def trim(x, floor=0.02):
    """Cut the silence at both ends, leaving a hair so nothing clicks."""
    env = np.abs(x)
    loud = np.nonzero(env > floor * env.max())[0]
    if len(loud) == 0:
        return x
    x = x[max(0, loud[0] - int(0.008 * SR)):loud[-1] + int(0.03 * SR)].copy()
    a, b = int(0.004 * SR), min(len(x) // 4, int(0.035 * SR))
    x[:a] *= np.linspace(0, 1, a)
    x[-b:] *= np.linspace(1, 0, b) ** 2
    return x


# ---------------------------------------------------------------- recording


def record(model, names, tries=8):
    """Speaks each line a few times and keeps the most typical take: neural
    voices sometimes mumble or drag, and those takes are the odd ones out.
    (The shipped grunts and one-word calls were picked more strictly: of 24
    takes each, the one an audio tagger was surest is a human groan or shout.)"""
    from piper_tts import PiperVoice, SynthesisConfig
    voice = PiperVoice.load(model)
    os.makedirs(TAKES, exist_ok=True)

    def speak(text, mood, pace):
        cfg = SynthesisConfig(speaker_id=mood, length_scale=pace, normalize_audio=False)
        return trim(np.concatenate([c.audio_float_array for c in voice.synthesize(text, cfg)]).astype(float))

    def typical(takes):
        feats = np.array([[np.log(len(x)), np.log(np.sqrt(np.mean(x ** 2)) + 1e-6),
                           np.log(np.mean(np.abs(np.diff(x))) / np.mean(np.abs(x)))] for x in takes])
        off = np.abs(feats - np.median(feats, axis=0)) / (np.std(feats, axis=0) + 1e-6)
        return takes[int(np.argmin(off.sum(axis=1)))]

    for name in names:
        text, mood, pace, kind = LINES[name]
        moods = [("", mood)] + ([("_whisper", WHISPER)] if kind == "spell" else [])
        for suffix, m in moods:
            x = typical([speak(text, m, pace) for _ in range(tries)])
            sf.write(os.path.join(TAKES, name + suffix + ".flac"), x / np.abs(x).max() * 0.9, SR)
        print("take ", name)


# ---------------------------------------------------------------- ageing


def age_take(x, age, r, kind):
    """The take as spoken by a mage of `age`."""
    import pyworld as pw
    pitch, size, span, pace, breath, rough, tremor, dark, _ = AGES[age]
    frame_s = 0.005
    f0, t = pw.harvest(x, SR, f0_floor=60.0, f0_ceil=520.0, frame_period=frame_s * 1000)
    f0 = pw.stonemask(x, f0, t, SR)
    spec = pw.cheaptrick(x, f0, t, SR)
    ap = pw.d4c(x, f0, t, SR)
    n, bins = spec.shape
    hz = np.linspace(0, SR / 2, bins)

    # pace: read the frames slower or faster
    if kind in ("effort", "pain"):
        pace = 1.0 + (pace - 1.0) * 0.5
    m = max(4, int(n * pace))
    at = np.linspace(0, n - 1, m)
    lo = at.astype(int)
    hi, fr = np.minimum(lo + 1, n - 1), (at - lo)[:, None]
    spec = np.exp(np.log(spec[lo] + 1e-16) * (1 - fr) + np.log(spec[hi] + 1e-16) * fr)
    ap = ap[lo] * (1 - fr) + ap[hi] * fr
    f0 = f0[np.round(at).astype(int)]
    voiced = f0 > 0
    if kind in ("effort", "pain"):   # breath knocked out of a body always falls
        f0 = f0 * np.exp(np.interp(np.linspace(0, 1, m), [0, 0.15, 1], [-0.10, 0.08, -0.43]))

    # pitch: its own calm height, shouts climbing less far, an old man's tremor
    clock = np.arange(m) * frame_s
    shake = 0.035 * tremor * np.sin(2 * np.pi * 5.2 * clock + r.uniform(0, 6.28) + 0.8 * wander(r, m, 2, frame_s))
    drift = (0.006 + 0.022 * rough) * wander(r, m, 25, frame_s)
    out_f0 = np.where(voiced, pitch * (np.maximum(f0, 1) / CALM_HZ) ** span * (1 + shake + drift), 0.0)

    # throat: stretch the formants, darken or brighten what lies above 1 kHz
    src = np.clip(hz / size, 0, SR / 2)
    tilt = 10 ** (dark * np.log2(np.maximum(hz, 1000.0) / 1000.0) / 10)
    for i in range(m):
        spec[i] = np.exp(np.interp(src, hz, np.log(spec[i] + 1e-16))) * tilt
        ap[i] = np.interp(src, hz, ap[i])
    spec *= (1 + (0.35 * tremor * np.sin(2 * np.pi * 5.2 * clock + 1.0) + 0.35 * rough * wander(r, m, 30, frame_s)))[:, None].clip(0.1)

    # breath: air leaks through the cords, most of all high up
    leak = breath * np.clip(hz / 3500.0, 0.12, 1.0)
    ap = np.clip(ap + (1 - ap) * leak[None, :] * 0.85, 1e-3, 1.0)

    y = pw.synthesize(out_f0, np.ascontiguousarray(spec), np.ascontiguousarray(ap), SR, frame_s * 1000)

    # gravel: every other pulse of the cords weaker, coming and going
    if rough > 0:
        per_sample = np.interp(np.arange(len(y)) / SR, clock, np.where(voiced, out_f0, pitch))
        phase = 2 * np.pi * np.cumsum(per_sample) / SR
        creak = np.clip(0.4 + 0.6 * wander(r, len(y), 5, 1 / SR), 0, 1)
        y *= 1 - 0.42 * rough * creak * (0.5 + 0.5 * np.sin(phase / 2))
    return y


def fit_length(x, n):
    """Stretch a whisper to n samples without changing its pitch colour much."""
    win = 512
    hop = win // 4
    w = np.hanning(win)
    out, norm = np.zeros(n + win), np.zeros(n + win)
    x = np.concatenate([x, np.zeros(win)])
    for s in range(0, n, hop):
        a = min(int(s / n * (len(x) - win)), len(x) - win - 1)
        out[s:s + win] += x[a:a + win] * w
        norm[s:s + win] += w
    return (out / np.maximum(norm, 1e-3))[:n]


def hollow(x, r, seconds, wet):
    """A short dark tail, as if the wood answers."""
    n = int(seconds * SR)
    tail = r.standard_normal(n) * np.exp(-5.5 * np.arange(n) / n)
    tail = sosfilt(butter(2, [250, 2800], "band", fs=SR, output="sos"), tail)
    tail /= np.sqrt(np.sum(tail ** 2))
    size = len(x) + n
    echo = np.fft.irfft(np.fft.rfft(x, size) * np.fft.rfft(tail, size), size)
    return np.concatenate([x, np.zeros(n)]) + wet * echo


def render(name, age):
    _, _, _, kind = LINES[name]
    r = rng_for(name)   # the same wobble at every age: stages differ only by age
    x, _ = sf.read(os.path.join(TAKES, name + ".flac"))
    y = age_take(x, age, r, kind)
    y = sosfiltfilt(butter(2, 70, "high", fs=SR, output="sos"), y)
    y /= np.sqrt(np.mean(y ** 2)) + 1e-9
    if kind == "spell":   # something whispers the words along with him
        w, _ = sf.read(os.path.join(TAKES, name + "_whisper.flac"))
        w = fit_length(w, len(y))
        w = sosfiltfilt(butter(2, 900, "high", fs=SR, output="sos"), w)
        y += 0.22 * w / (np.sqrt(np.mean(w ** 2)) + 1e-9)
    y = trim(y)
    tail = {"spell": (0.55, 0.30), "dying": (0.8, 0.25), "bark": (0.35, 0.12)}.get(kind, (0.18, 0.08))
    y = hollow(y, r, *tail)
    y = np.tanh(y * 0.20 * AGES[age][8] * 1.3) / 1.3   # even loudness, peaks rounded off
    y = resample_poly(y, 2, 1)
    path = os.path.join(OUT, str(age), name + ".ogg")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    sf.write(path, y, SR * 2, format="OGG", subtype="VORBIS")
    return path


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--record", metavar="MODEL", help="Piper .onnx to speak new takes with")
    ap.add_argument("--name", help="just this line")
    a = ap.parse_args()
    names = [a.name] if a.name else list(LINES)
    if a.record:
        record(a.record, names)
    with ProcessPoolExecutor() as pool:
        jobs = [pool.submit(render, n, age) for n in names for age in AGES]
        for j in jobs:
            j.result()
    print("voice", len(jobs), "clips")


if __name__ == "__main__":
    main()
