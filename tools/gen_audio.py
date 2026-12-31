#!/usr/bin/env python3
"""gen_audio.py - procedural music and sound effects for Polygame.

    python tools/gen_audio.py            # writes assets/audio/...
    python tools/gen_audio.py --only sfx # or: music, midi
    python tools/gen_audio.py --list     # names of everything it makes

Everything is synthesised from scratch with numpy: no samples, no licences.
The output is the same on every run (each sound has its own seeded RNG), so
changing one sound never reshuffles another.

Music is written as notes first (a Song), then rendered by small synths. The
same notes go out as .mid files in assets/audio/midi, so a track can be
re-orchestrated in LMMS or Reaper later and dropped back in as .ogg.

The three in-game tracks (forest, crypt, combat) share one tempo, length and
chord grid. The game crossfades forest <-> crypt at the same position and
lays the combat drums over either, so every combination stays in time.

Ambience beds (assets/audio/ambience) are long seamless loops of a place;
the amb_* critters (crows, owls, branches, creaks) are scattered around the
player by the game.

Music is written as .ogg when ffmpeg is on the PATH, otherwise as .wav; the
game loads whichever exists. Effects are short mono .wav files.
"""
import argparse
import os
import shutil
import struct
import subprocess
import wave
import zlib

import numpy as np

SR = 44100
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "audio")

# ---------------------------------------------------------------- basics


def rng_for(name):
    return np.random.default_rng(zlib.crc32(name.encode()))


def secs(n):
    return np.arange(n) / SR


def midi_hz(m):
    return 440.0 * 2.0 ** ((m - 69) / 12.0)


def lfnoise(r, n, rate):
    """Smooth random wobble in -1..1, `rate` new values per second."""
    k = max(2, int(n / SR * rate) + 2)
    pts = r.uniform(-1, 1, k)
    x = np.linspace(0, k - 1, n, endpoint=False)
    i = x.astype(int)
    f = x - i
    f = f * f * (3 - 2 * f)
    return pts[i] * (1 - f) + pts[i + 1] * f


def env_ar(n, attack, release, curve=1.0):
    """Linear attack, then a decay to zero over the rest (power `curve`)."""
    e = np.ones(n)
    a = min(n, int(attack * SR))
    if a > 0:
        e[:a] = np.linspace(0, 1, a, endpoint=False)
    rl = min(n - a, int(release * SR))
    if rl > 0:
        e[n - rl:] *= np.linspace(1, 0, rl) ** curve
    return e


def env_exp(n, decay, attack=0.002):
    """Instant-ish attack, exponential decay (`decay` = seconds to -60 dB)."""
    t = secs(n)
    e = np.exp(-6.9 * t / decay)
    a = max(1, int(attack * SR))
    e[:a] *= np.linspace(0, 1, a)
    return e


def spectral(x, gain):
    """Static filter: multiply the spectrum by gain(freq_hz). Circular, so pad
    one-shots first (fx() does)."""
    X = np.fft.rfft(x, axis=0)
    f = np.fft.rfftfreq(x.shape[0], 1 / SR)
    g = gain(f)
    if X.ndim == 2:
        g = g[:, None]
    return np.fft.irfft(X * g, n=x.shape[0], axis=0)


def lp(fc, order=2):
    return lambda f: 1 / np.sqrt(1 + (f / fc) ** (2 * order))


def hp(fc, order=2):
    return lambda f: 1 / np.sqrt(1 + (fc / np.maximum(f, 1e-3)) ** (2 * order))


def bp(fc, q=2.0):
    return lambda f: 1 / np.sqrt(1 + (q * (f / fc - fc / np.maximum(f, 1e-3))) ** 2)


def peaks(formants, base=0.03):
    """Gain curve made of gaussian bumps: [(hz, width_hz, gain), ...]."""
    def g(f):
        out = np.full_like(f, base)
        for hz, w, a in formants:
            out += a * np.exp(-((f - hz) / w) ** 2)
        return out
    return g


def stft_filter(x, gain):
    """Time-varying filter: gain(t_seconds, freq_hz) -> array. Overlap-add."""
    N, H = 1024, 256
    win = np.hanning(N)
    pad = np.concatenate([np.zeros(N), x, np.zeros(N)])
    out = np.zeros_like(pad)
    norm = np.zeros_like(pad)
    f = np.fft.rfftfreq(N, 1 / SR)
    for s in range(0, len(pad) - N, H):
        t = (s - N + N / 2) / SR
        spec = np.fft.rfft(pad[s:s + N] * win) * gain(max(t, 0.0), f)
        out[s:s + N] += np.fft.irfft(spec, n=N) * win
        norm[s:s + N] += win * win
    out /= np.maximum(norm, 1e-6)
    return out[N:N + len(x)]


def wavetable(amps, phases=None, size=4096):
    """One cycle of a waveform from harmonic amplitudes (amps[0] = fundamental)."""
    k = np.arange(1, len(amps) + 1)
    ph = np.zeros(len(amps)) if phases is None else phases
    x = np.arange(size) / size
    tab = (amps[None, :] * np.sin(2 * np.pi * (x[:, None] * k[None, :]) + ph[None, :])).sum(axis=1)
    return tab / (np.max(np.abs(tab)) + 1e-9)


def read_table(tab, phase):
    """phase in cycles (any real), linear interpolation."""
    size = len(tab)
    p = (phase % 1.0) * size
    i = p.astype(int)
    f = p - i
    return tab[i] * (1 - f) + tab[(i + 1) % size] * f


def saw_table(f0, bright=1.0):
    nh = max(1, min(300, int(SR / 2 / (f0 * 1.06))))
    k = np.arange(1, nh + 1)
    a = (1.0 / k) * lp(2500 * bright, 1)(k * f0)
    return wavetable(a)


def vowel_table(f0, formants, r, tilt=1.0):
    nh = max(1, min(300, int(SR / 2 / (f0 * 1.06))))
    k = np.arange(1, nh + 1)
    a = k ** -tilt * peaks(formants, 0.02)(k * f0)
    return wavetable(a, r.uniform(0, 2 * np.pi, nh))


VOWELS = {
    "a": [(750, 120, 1.0), (1180, 150, 0.55), (2600, 250, 0.2)],
    "o": [(480, 90, 1.0), (820, 120, 0.5), (2700, 250, 0.12)],
    "u": [(330, 70, 1.0), (720, 120, 0.3), (2500, 250, 0.06)],
    "e": [(500, 90, 1.0), (1900, 180, 0.4), (2650, 250, 0.2)],
}


def normalize(x, peak=0.9):
    m = np.max(np.abs(x))
    return x * (peak / m) if m > 0 else x


def trim_tail(x, thresh=0.003, fade=0.03):
    """Cut trailing silence and fade the last bit so nothing clicks."""
    idx = np.nonzero(np.abs(x) > thresh * np.max(np.abs(x)))[0]
    end = min(len(x), (idx[-1] + int(0.02 * SR)) if len(idx) else len(x))
    y = x[:end].copy()
    fl = min(len(y), int(fade * SR))
    y[len(y) - fl:] *= np.linspace(1, 0, fl)
    return y


# ---------------------------------------------------------------- instruments
# Each returns a mono note of `dur` seconds (plus its own tail).


def inst_pluck(r, f, dur, vel=1.0, bright=0.5, decay=0.9965):
    """Karplus-Strong: a dry, woody lute/harp string."""
    n = int((dur + 2.5) * SR)
    N = max(2, int(round(SR / f)))
    y = np.zeros(n + N + 1)
    burst = r.uniform(-1, 1, N)
    burst = spectral(burst, lp(800 + 6000 * bright, 1)) if N > 8 else burst
    y[1:N + 1] = burst
    s = N + 1
    while s < len(y):
        e = min(s + N, len(y))
        y[s:e] = decay * 0.5 * (y[s - N:e - N] + y[s - N - 1:e - N - 1])
        s = e
    y = y[1:n + 1]
    y = spectral(np.concatenate([y, np.zeros(1024)]), hp(70, 1))[:n]
    stop = int((dur + 0.15) * SR)
    if stop < n:
        y[stop:] *= np.exp(-np.arange(n - stop) / (0.12 * SR))
    return y * vel


def inst_bell(r, f, dur, vel=1.0, ring=4.0):
    """Inharmonic struck bell / celesta: cold and a bit off."""
    n = int((ring + 0.2) * SR)
    t = secs(n)
    out = np.zeros(n)
    for ratio, amp, dec in [(1.0, 1.0, 1.0), (2.0, 0.5, 0.6), (2.76, 0.4, 0.45),
                            (5.4, 0.25, 0.25), (8.93, 0.12, 0.15), (0.5, 0.3, 1.2)]:
        fr = f * ratio * (1 + r.uniform(-0.002, 0.002))
        if fr > SR / 2.2:
            continue
        out += amp * np.sin(2 * np.pi * fr * t + r.uniform(0, 6.28)) * np.exp(-6.9 * t / (ring * dec))
    out[:64] *= np.linspace(0, 1, 64)
    return out * vel


def inst_voice(r, f, dur, vel=1.0, vowel="o", voices=4, attack=1.2, release=1.8, tilt=1.1):
    """A small ghostly choir: detuned formant voices with slow vibrato."""
    n = int((dur + release) * SR)
    out = np.zeros(n)
    t = secs(n)
    for v in range(voices):
        det = 1 + r.uniform(-0.006, 0.006)
        tab = vowel_table(f * det, VOWELS[vowel], r, tilt)
        vib = 1 + 0.004 * np.sin(2 * np.pi * r.uniform(4.2, 5.6) * t + r.uniform(0, 6)) + 0.003 * lfnoise(r, n, 3)
        out += read_table(tab, np.cumsum(f * det * vib) / SR)
    e = env_ar(n, attack, release, 1.5)
    return out / voices * e * vel


def inst_strings(r, f, dur, vel=1.0, attack=0.6, release=1.2, bright=0.6, voices=3):
    """Saw ensemble, lowpassed: dark bowed strings / pad."""
    n = int((dur + release) * SR)
    out = np.zeros(n)
    t = secs(n)
    for v in range(voices):
        det = 1 + r.uniform(-0.004, 0.004)
        tab = saw_table(f * det, bright)
        vib = 1 + 0.002 * np.sin(2 * np.pi * r.uniform(4.5, 5.5) * t)
        out += read_table(tab, np.cumsum(f * det * vib) / SR + r.uniform())
    return out / voices * env_ar(n, attack, release, 1.3) * vel


def inst_bow_short(r, f, dur, vel=1.0):
    """Short, accented low string note for ostinatos."""
    n = int((dur + 0.25) * SR)
    tab = saw_table(f, 0.5)
    x = read_table(tab, np.cumsum(np.full(n, f)) / SR) + 0.6 * read_table(tab, np.cumsum(np.full(n, f * 1.003)) / SR)
    e = env_ar(n, 0.012, 0.22, 2.0) * (0.6 + 0.4 * np.exp(-secs(n) * 8))
    return x * e * vel * 0.6


def inst_flute(r, f, dur, vel=1.0):
    """Wooden flute: soft sine-ish tone with breath and late vibrato."""
    n = int((dur + 0.35) * SR)
    t = secs(n)
    vib_depth = 0.006 * np.clip(t / 0.6, 0, 1)
    ph = np.cumsum(f * (1 + vib_depth * np.sin(2 * np.pi * 5.0 * t))) / SR
    tone = np.sin(2 * np.pi * ph) + 0.25 * np.sin(4 * np.pi * ph) + 0.08 * np.sin(6 * np.pi * ph)
    breath = spectral(r.uniform(-1, 1, n), bp(f * 2, 1.5)) * 0.18
    e = env_ar(n, 0.08, 0.3, 1.5)
    return (tone + breath) * e * vel * 0.5


def inst_drone(r, f, dur, vel=1.0):
    """Long beating bass tone, like a hurdy-gurdy heard through a wall."""
    n = int((dur + 2.0) * SR)   # the last 2 s overlap the next start: a crossfade, not a click
    t = secs(n)
    out = np.zeros(n)
    for det in (1.0, 1.0025, 0.9978, 2.001):
        tab = saw_table(f * det, 0.25)
        out += read_table(tab, np.cumsum(f * det * (1 + 0.0015 * lfnoise(r, n, 0.5))) / SR + r.uniform())
    out *= 0.25 * (0.75 + 0.25 * np.sin(2 * np.pi * t / max(dur, 1) * 2))   # two slow swells per loop
    return out * env_ar(n, 2.0, 2.0) * vel


def inst_drum(r, f, dur, vel=1.0, kind="taiko"):
    """taiko: deep skin; frame: higher hand drum; heart: soft low thump."""
    if kind == "taiko":
        f0, f1, dec, nz = 95, 48, 0.9, 0.35
    elif kind == "frame":
        f0, f1, dec, nz = 220, 150, 0.35, 0.5
    else:
        f0, f1, dec, nz = 70, 42, 0.45, 0.1
    n = int((dec + 0.1) * SR)
    t = secs(n)
    fr = f1 + (f0 - f1) * np.exp(-t * 25)
    body = np.sin(2 * np.pi * np.cumsum(fr) / SR) * env_exp(n, dec)
    noise = spectral(r.uniform(-1, 1, n), bp(f0 * 4, 1.0)) * env_exp(n, 0.08) * nz
    return (body + noise) * vel


def inst_rattle(r, f, dur, vel=1.0):
    """Bone rattle hit: a cluster of tiny dry clicks."""
    n = int(0.12 * SR)
    out = np.zeros(n)
    for _ in range(r.integers(4, 9)):
        s = int(r.uniform(0, 0.045) * SR)
        m = n - s
        fr = r.uniform(1800, 4200)
        out[s:] += np.sin(2 * np.pi * fr * secs(m)) * env_exp(m, r.uniform(0.008, 0.02)) * r.uniform(0.3, 1)
    return out * vel * 0.5


INSTRUMENTS = {
    "pluck": inst_pluck, "bell": inst_bell, "voice": inst_voice, "strings": inst_strings,
    "bow": inst_bow_short, "flute": inst_flute, "drone": inst_drone, "drum": inst_drum,
    "rattle": inst_rattle,
}
# General MIDI program (or drum key) per part, for the .mid export.
GM = {"pluck": 24, "bell": 14, "voice": 52, "strings": 48, "bow": 44, "flute": 73, "drone": 49}
GM_DRUM = {"taiko": 41, "frame": 45, "heart": 35, "rattle": 69}

# ---------------------------------------------------------------- songs

BPM = 70
BEATS = 64                      # 16 bars of 4/4: every track is one cycle
BEAT = 60.0 / BPM

# One chord per two bars. A major and E-flat (the Neapolitan) do the haunting.
PROG = [(50, "m"), (46, "M"), (43, "m"), (45, "M"), (50, "m"), (41, "M"), (39, "M"), (45, "M")]


def chord_at(beat):
    root, q = PROG[int(beat // 8) % len(PROG)]
    return root, [0, 3, 7] if q == "m" else [0, 4, 7]


class Song:
    def __init__(self, name, beats=BEATS):
        self.name, self.beats = name, beats
        self.notes = []         # (part, inst, beat, dur_beats, midi, vel, opts)
        self.parts = {}         # part -> dict(pan, gain, reverb)

    def part(self, name, pan=0.0, gain=1.0, send=0.4):
        self.parts[name] = dict(pan=pan, gain=gain, send=send)

    def add(self, part, inst, beat, dur, midi, vel=0.8, **opts):
        self.notes.append((part, inst, beat, dur, midi, vel, opts))


def song_menu():
    """'Ashen Hearth': a lute by the fire, a flute later, the woods behind."""
    s = Song("menu")
    s.part("lute", pan=-0.25, gain=0.55, send=0.3)
    s.part("flute", pan=0.2, gain=0.5, send=0.45)
    s.part("drone", gain=0.22, send=0.3)
    s.part("choir", pan=0.1, gain=0.16, send=0.7)
    s.part("bell", pan=0.35, gain=0.18, send=0.6)
    r = rng_for("menu-notes")
    pattern = [0, 7, 12, 15, 19, 12, 15, 7]          # degrees over the root, eighths
    for beat in range(0, BEATS, 4):
        root, tri = chord_at(beat)
        third = tri[1]
        for i, deg in enumerate(pattern):
            d = {15: 12 + third, 19: 19}.get(deg, deg)
            if deg == 15 and third == 4:
                d = 16
            if r.random() < 0.08 and i > 0:
                continue
            s.add("lute", "pluck", beat + i * 0.5, 0.9, root + d, 0.55 + 0.25 * (i % 4 == 0) + r.uniform(-0.08, 0.08),
                  bright=0.35)
    s.add("drone", "drone", 0, BEATS, 38, 0.8)
    s.add("drone", "drone", 0, BEATS, 45, 0.45)
    for c in range(8):
        root, tri = chord_at(c * 8)
        for d in tri:
            s.add("choir", "voice", c * 8, 7.5, root + 12 + d, 0.6, vowel="o")
    melody = [  # (beat, dur, midi) from bar 9: one phrase per chord
        (32, 2, 69), (34, 1, 74), (35, 1, 72), (36, 3, 69), (39, 1, 65),
        (40, 1, 67), (41, 1, 69), (42, 2, 72), (44, 2, 69), (46, 1, 67), (47, 1, 65),
        (48, 2, 67), (50, 2, 70), (52, 2, 67), (54, 1, 65), (55, 1, 63),
        (56, 2, 62), (58, 2, 64), (60, 3, 61),
    ]
    for b, d, m in melody:
        s.add("flute", "flute", b, d * 0.95, m, 0.75)
    for b, m in [(4, 86), (14, 81), (22, 82), (28, 85)]:
        s.add("bell", "bell", b, 2, m, 0.5, ring=3.0)
    return s


def song_forest():
    """'Hollow Woods': drone, wind and far bells; leaves room for the fight."""
    s = Song("forest")
    s.part("drone", gain=0.3, send=0.35)
    s.part("choir", pan=-0.15, gain=0.2, send=0.8)
    s.part("bell", pan=0.3, gain=0.22, send=0.75)
    s.part("lute", pan=-0.35, gain=0.35, send=0.5)
    s.add("drone", "drone", 0, BEATS, 38, 0.8)
    s.add("drone", "drone", 0, BEATS, 45, 0.4)
    for c in range(8):
        root, tri = chord_at(c * 8)
        for d in tri:
            s.add("choir", "voice", c * 8 + 0.5, 7.0, root + d, 0.55, vowel="u", attack=2.5)
        s.add("lute", "pluck", c * 8, 2, root - 12 + 12, 0.6, bright=0.2)
        s.add("lute", "pluck", c * 8 + 3, 2, root + tri[2], 0.4, bright=0.2)
    motifs = [(2, [81, 77, 76, 74]), (18, [82, 81, 79]), (34, [81, 77, 76, 74]), (50, [79, 75, 74, 73])]
    for b, notes in motifs:
        for i, m in enumerate(notes):
            s.add("bell", "bell", b + i * 1.5, 1.5, m, 0.6 - 0.08 * i, ring=4.0)
    return s


def song_crypt():
    """'Under the Barrow': stone, dripping water, a slow heartbeat."""
    s = Song("crypt")
    s.part("drone", gain=0.34, send=0.4)
    s.part("choir", pan=0.1, gain=0.22, send=0.9)
    s.part("heart", gain=0.4, send=0.35)
    s.part("bell", pan=-0.2, gain=0.28, send=0.85)
    s.add("drone", "drone", 0, BEATS, 26, 0.9)
    s.add("drone", "drone", 0, BEATS, 38, 0.5)
    s.add("drone", "drone", 0, BEATS, 39, 0.16)      # the minor second that never resolves
    for c in range(8):
        root, tri = chord_at(c * 8)
        for d in tri[:2]:
            s.add("choir", "voice", c * 8, 7.8, root - 12 + 12 + d, 0.6, vowel="a", attack=3.0, release=2.5, tilt=1.4)
    for b in range(0, BEATS, 4):
        s.add("heart", "drum", b, 0.5, 36, 0.8, kind="heart")
        s.add("heart", "drum", b + 0.4, 0.5, 36, 0.5, kind="heart")
    for b in (0, 32):
        s.add("bell", "bell", b, 4, 50, 0.9, ring=7.0)
    s.add("bell", "bell", 20, 4, 57, 0.5, ring=6.0)
    s.add("bell", "bell", 52, 4, 51, 0.5, ring=6.0)
    return s


def song_combat():
    """Drums and a driving low ostinato, laid over forest or crypt."""
    s = Song("combat")
    s.part("taiko", gain=0.75, send=0.25)
    s.part("frame", pan=0.3, gain=0.4, send=0.25)
    s.part("rattle", pan=-0.4, gain=0.3, send=0.2)
    s.part("bow", pan=-0.1, gain=0.42, send=0.25)
    s.part("strings", pan=0.15, gain=0.22, send=0.45)
    r = rng_for("combat-notes")
    taiko = [(0, 1.0), (1.5, 0.6), (2, 0.85), (3, 0.7), (3.5, 0.55)]
    for bar in range(16):
        b0 = bar * 4
        for o, v in taiko:
            s.add("taiko", "drum", b0 + o, 0.5, 41, v * (1.1 if o == 0 and bar % 2 == 0 else 1.0), kind="taiko")
        for o in (0.5, 1.0, 2.5, 3.75):
            s.add("frame", "drum", b0 + o, 0.25, 45, 0.55 + r.uniform(-0.1, 0.1), kind="frame")
        for i in range(16):
            if i % 4 == 2 or r.random() < 0.3:
                s.add("rattle", "rattle", b0 + i * 0.25, 0.25, 69, 0.35 + 0.4 * (i % 4 == 2))
        root, tri = chord_at(b0)
        for i in range(8):
            m = root - 12 + (7 if i in (3, 7) else 0)
            s.add("bow", "bow", b0 + i * 0.5, 0.42, m, 0.9 if i % 2 == 0 else 0.6)
    for c in range(8):
        root, tri = chord_at(c * 8)
        for d in tri:
            s.add("strings", "strings", c * 8, 7.6, root + d, 0.6, attack=0.3, release=0.8, bright=0.8)
    return s


def render_ambience(song, n, r):
    """Non-musical beds that make the place: fire, wind, drips."""
    out = np.zeros((n, 2))
    t = secs(n)
    loop = n / SR
    if song.name in ("menu", "forest"):
        w = r.uniform(-1, 1, (n, 2))
        swell = 0.55 + 0.45 * np.sin(2 * np.pi * 3 * t / loop)[:, None]  # whole cycles: loops cleanly
        gust = (0.7 + 0.3 * np.sin(2 * np.pi * 11 * t / loop + 1.3))[:, None]
        wind = spectral(w, bp(420, 1.3)) * swell * gust
        out += wind * (0.05 if song.name == "menu" else 0.09)
    if song.name == "menu":
        crackle = np.zeros(n)
        for _ in range(int(loop * 9)):
            s = r.integers(0, n - 2000)
            m = int(r.uniform(0.002, 0.02) * SR)
            crackle[s:s + m] += r.uniform(-1, 1, m) * env_exp(m, m / SR) * r.uniform(0.2, 1.0)
        crackle = spectral(crackle, hp(1500, 1))
        rumble = spectral(r.uniform(-1, 1, n), lp(200, 2)) * 0.6
        fire = crackle * 0.5 + rumble * 0.25
        out[:, 0] += fire * 0.12
        out[:, 1] += fire * 0.08
    if song.name == "crypt":
        for _ in range(int(loop * 0.9)):
            s = r.integers(0, n)
            m = int(0.25 * SR)
            f = r.uniform(1200, 2600)
            fr = f * (1 + 0.8 * np.exp(-secs(m) * 40))
            drip = np.sin(2 * np.pi * np.cumsum(fr) / SR) * env_exp(m, 0.12)
            pan = r.uniform(-0.8, 0.8)
            idx = (s + np.arange(m)) % n
            out[idx, 0] += drip * 0.05 * (1 - pan)
            out[idx, 1] += drip * 0.05 * (1 + pan)
        air = spectral(r.uniform(-1, 1, (n, 2)), bp(160, 1.0)) * 0.05
        out += air
    return out


def make_ir(r, seconds, dark=0.5):
    """Stereo reverb tail: band-split noise, low bands ring longer."""
    n = int(seconds * SR)
    t = secs(n)
    ir = np.zeros((n, 2))
    noise = r.uniform(-1, 1, (n, 2))
    for lo, hi, scale in [(0, 400, 1.0), (400, 2500, 0.7), (2500, 20000, 0.35 * (1 - dark))]:
        band = spectral(noise, lambda f, lo=lo, hi=hi: ((f >= lo) & (f < hi)).astype(float))
        ir += band * np.exp(-6.9 * t / (seconds * scale + 0.05))[:, None]
    pre = int(0.02 * SR)
    ir = np.concatenate([np.zeros((pre, 2)), ir])
    return ir / np.sqrt((ir ** 2).sum(axis=0))


def render_song(song):
    r = rng_for("render-" + song.name)
    n = int(round(song.beats * BEAT * SR))
    dry = {p: np.zeros(n) for p in song.parts}
    for part, inst, beat, dur, midi, vel, opts in song.notes:
        nr = np.random.default_rng(zlib.crc32(f"{song.name}{part}{beat}{midi}".encode()))
        x = INSTRUMENTS[inst](nr, midi_hz(midi), dur * BEAT, vel, **opts)
        start = int(round(beat * BEAT * SR)) % n
        x = x[: n + int(4 * SR)]          # tails may overlap the note's own start, a little
        idx = (start + np.arange(len(x))) % n   # tails wrap round: the loop is seamless
        np.add.at(dry[part], idx, x)
    mix = np.zeros((n, 2))
    send = np.zeros((n, 2))
    for p, cfg in song.parts.items():
        pan = cfg["pan"]
        sig = dry[p] * cfg["gain"]
        st = np.stack([sig * np.sqrt((1 - pan) / 2), sig * np.sqrt((1 + pan) / 2)], axis=1) * np.sqrt(2)
        mix += st
        send += st * cfg["send"]
    seconds = {"crypt": 5.5, "combat": 2.2}.get(song.name, 3.8)
    ir = make_ir(r, seconds, dark=0.6 if song.name == "crypt" else 0.4)
    # circular convolution over the loop length: the tail of the end lands on the start
    wet = np.fft.irfft(np.fft.rfft(send, axis=0) * np.fft.rfft(ir, n=n, axis=0), n=n, axis=0)
    mix = mix + wet * 0.9 + render_ambience(song, n, r)
    mix = spectral(mix, hp(30, 2))
    mix = np.tanh(mix * 1.1) / np.tanh(1.1)   # gentle glue, never clips hard
    level = {"menu": 0.7, "forest": 0.6, "crypt": 0.62, "combat": 0.75}[song.name]
    return normalize(mix, level)


SONGS = {"menu": song_menu, "forest": song_forest, "crypt": song_crypt, "combat": song_combat}

# ---------------------------------------------------------------- sound effects
# Each returns mono float audio; fx() pads, normalises and trims it.


def noise(r, n):
    return r.uniform(-1, 1, n)


def sweep_tone(f0, f1, n, shape=np.sin, curve=1.0):
    k = np.linspace(0, 1, n) ** curve
    f = f0 * (f1 / f0) ** k
    return shape(2 * np.pi * np.cumsum(f) / SR)


def thump(r, f0, f1, dur, drop=20.0):
    n = int(dur * SR)
    t = secs(n)
    f = f1 + (f0 - f1) * np.exp(-t * drop)
    return np.sin(2 * np.pi * np.cumsum(f) / SR) * env_exp(n, dur)


def burst(r, dur, gain, decay=None):
    n = int(dur * SR)
    return spectral(noise(r, n + 2048), gain)[:n] * env_exp(n, decay or dur)


def whoosh(r, dur, f0, f1, f2=None, q=2.0):
    n = int(dur * SR)
    f2 = f2 if f2 is not None else f1

    def g(t, f):
        u = t / dur
        fc = f0 * (f1 / f0) ** (u * 2) if u < 0.5 else f1 * (f2 / f1) ** ((u - 0.5) * 2)
        return bp(fc, q)(f)
    e = np.sin(np.pi * np.clip(np.linspace(0, 1, n), 0, 1)) ** 1.5
    return stft_filter(noise(r, n), g) * e


def creature(r, f0, dur, vowel, glide=(1.0, 0.8), rough=0.6, jitter=0.12, breath=0.25, attack=0.03, tilt=0.9):
    """Monster voice: a rough, jittery buzz through a vowel."""
    n = int(dur * SR)
    t = np.linspace(0, 1, n)
    f = f0 * np.interp(t, np.linspace(0, 1, len(glide)), glide) * (1 + jitter * lfnoise(r, n, 14))
    tab = saw_table(max(f.max(), 30), 1.5)
    src = read_table(tab, np.cumsum(f) / SR)
    src *= 1 + rough * lfnoise(r, n, 55)                   # creak and gravel
    src += breath * noise(r, n)
    form = VOWELS[vowel] if isinstance(vowel, str) else vowel
    voice = spectral(np.concatenate([src, np.zeros(2048)]), peaks(form, 0.05))[:n]
    e = env_ar(n, attack, dur * 0.55, 1.4)
    return voice * e


def clicks(r, dur, count, lo=1500, hi=4500, dec=(0.006, 0.02), accel=1.0):
    n = int(dur * SR)
    out = np.zeros(n)
    for _ in range(count):
        u = r.random() ** accel
        s = int(u * (n - 0.03 * SR))
        m = n - s
        out[s:] += np.sin(2 * np.pi * r.uniform(lo, hi) * secs(m)) * env_exp(m, r.uniform(*dec)) * r.uniform(0.3, 1)
    return out


def metal(r, f, dur, n_part=7):
    n = int(dur * SR)
    t = secs(n)
    out = np.zeros(n)
    for i in range(n_part):
        fr = f * r.uniform(1, 6.5)
        out += np.sin(2 * np.pi * fr * t) * np.exp(-6.9 * t / (dur * r.uniform(0.3, 1))) * r.uniform(0.3, 1)
    return out


def mix_at(base, x, at, gain=1.0):
    s = int(at * SR)
    need = s + len(x)
    if need > len(base):
        base = np.concatenate([base, np.zeros(need - len(base))])
    base[s:s + len(x)] += x * gain
    return base


def verb(r, x, seconds=1.2, mix=0.3):
    ir = make_ir(r, seconds)[:, 0]
    y = np.concatenate([x, np.zeros(len(ir))])
    wet = np.fft.irfft(np.fft.rfft(y) * np.fft.rfft(ir, n=len(y)), n=len(y))
    return y + wet * mix


SFX = {}


def sfx(name):
    def deco(fn):
        SFX[name] = fn
        return fn
    return deco


# --- spells


@sfx("cast_grave_bolt")
def _(r):
    w = whoosh(r, 0.45, 600, 1800, 500, q=1.5) * 0.6
    ghost = sweep_tone(520, 330, int(0.5 * SR)) * env_ar(int(0.5 * SR), 0.03, 0.4) * 0.35
    ghost += creature(r, 260, 0.5, "o", glide=(1.1, 0.8), rough=0.1, jitter=0.02, breath=0.05) * 0.4
    return verb(r, mix_at(w, ghost, 0.02), 0.9, 0.35)


@sfx("cast_hex_slam")
def _(r):
    x = thump(r, 110, 38, 0.6) * 1.0
    x = mix_at(x, burst(r, 0.25, lp(1400, 2), 0.18), 0, 0.6)
    n = int(0.9 * SR)
    hexr = (np.sin(2 * np.pi * 146.8 * secs(n)) + np.sin(2 * np.pi * 155.6 * secs(n))) * env_exp(n, 0.9) * 0.25
    return verb(r, mix_at(x, hexr, 0.01), 1.0, 0.3)


@sfx("cast_lightning")
def _(r):
    n = int(0.5 * SR)
    buzz = read_table(saw_table(110), np.cumsum(np.full(n, 110.0)) / SR) * (0.5 + 0.5 * lfnoise(r, n, 40)) * 0.25
    crack = clicks(r, 0.5, 40, 2500, 7000, (0.002, 0.006), accel=0.6)
    crack = spectral(np.concatenate([crack, np.zeros(1024)]), hp(1800, 1))[:n]
    return (buzz + crack * 0.7) * env_ar(n, 0.25, 0.15)


@sfx("lightning_strike")
def _(r):
    crack = burst(r, 0.08, hp(800, 1), 0.06) * 1.0
    snap = clicks(r, 0.12, 25, 3000, 9000, (0.002, 0.008)) * 0.6
    n = int(2.6 * SR)
    rumble = spectral(noise(r, n), lp(180, 2)) * env_exp(n, 2.6, 0.02) * (0.6 + 0.4 * lfnoise(r, n, 9)) * 2.2
    x = mix_at(crack + snap[:len(crack)], snap, 0)
    x = mix_at(x, rumble, 0.03)
    x = mix_at(x, thump(r, 80, 35, 0.7), 0, 0.8)
    return verb(r, x, 1.8, 0.25)


@sfx("raise_skeleton")
def _(r):
    n = int(1.3 * SR)
    rumble = spectral(noise(r, n), lp(150, 2)) * env_ar(n, 0.3, 0.8) * 1.5
    bones = clicks(r, 1.2, 70, 1500, 4200, accel=0.5) * 0.7
    rise = creature(r, 73, 1.2, "a", glide=(0.75, 1.0, 1.0), rough=0.3, jitter=0.03, breath=0.1, attack=0.4) * 0.6
    x = mix_at(rumble, bones, 0.1)
    return verb(r, mix_at(x, rise, 0.05), 1.6, 0.4)


@sfx("corpse_explosion")
def _(r):
    x = thump(r, 75, 28, 0.9) * 1.2
    x = mix_at(x, burst(r, 0.4, lp(900, 2), 0.25), 0, 0.9)
    for i in range(6):
        g = sweep_tone(r.uniform(90, 220), r.uniform(40, 80), int(0.12 * SR)) * env_exp(int(0.12 * SR), 0.12)
        x = mix_at(x, g, 0.05 + r.uniform(0, 0.35), 0.25)
    x = mix_at(x, clicks(r, 0.8, 30, 600, 2500), 0.08, 0.35)
    return verb(r, x, 1.2, 0.3)


@sfx("bolt_pop")
def _(r):
    x = thump(r, 160, 70, 0.25) * 0.6
    x = mix_at(x, burst(r, 0.15, bp(900, 1.2), 0.12), 0, 0.5)
    x = mix_at(x, inst_bell(r, 880, 0.4, 0.25, ring=0.6), 0)
    return x


@sfx("orb_pop")
def _(r):
    x = np.zeros(int(0.6 * SR))
    for i in range(6):
        x = mix_at(x, inst_bell(r, r.uniform(1200, 2600), 0.4, 0.2, ring=0.5), r.uniform(0, 0.05))
    return mix_at(x, burst(r, 0.2, hp(3000, 1), 0.15), 0, 0.3)


@sfx("bounce")
def _(r):
    x = inst_bell(r, 1250, 0.2, 0.4, ring=0.35)
    return mix_at(x, clicks(r, 0.05, 3, 3000, 5000), 0, 0.5)


# --- hits


for i in range(3):
    @sfx(f"hit_{i}")
    def _(r):
        # a snap on top (the contact), a body thump under it, grit after
        x = thump(r, r.uniform(130, 170), 55, 0.18) * 0.9
        x = mix_at(x, burst(r, 0.09, lp(r.uniform(1800, 2600), 2), 0.07), 0, 0.8)
        x = mix_at(x, clicks(r, 0.06, 2, 2500, 5000, (0.002, 0.004), accel=4.0), 0, 0.45)
        return x


@sfx("hit_crit")
def _(r):
    x = thump(r, 180, 60, 0.22)
    x = mix_at(x, burst(r, 0.08, hp(2500, 1), 0.06), 0, 0.7)
    return mix_at(x, metal(r, 1900, 0.4, 5) * 0.25, 0)


# --- game feel layers: laid under and over hits so the big ones land


@sfx("impact_sub")
def _(r):
    # the weight of a heavy hit: a short sub drop with a soft knock on top
    x = thump(r, 95, 34, 0.42, drop=14.0) * 1.0
    return mix_at(x, burst(r, 0.05, lp(700, 2), 0.04), 0, 0.5)


@sfx("crit_shing")
def _(r):
    # a crit: a cracking snap and a bright, quickly dying ring (D minor: D6, A6)
    x = burst(r, 0.05, hp(2200, 1), 0.035) * 0.9
    n = int(0.55 * SR)
    t = secs(n)
    ring = (np.sin(2 * np.pi * 1174.7 * t) * 0.6 + np.sin(2 * np.pi * 1760.0 * t) * 0.35
            + np.sin(2 * np.pi * 2349.3 * t * 1.003) * 0.2) * env_exp(n, 0.45)
    x = mix_at(x, ring, 0.004, 0.5)
    x = mix_at(x, metal(r, 2400, 0.3, 6), 0, 0.18)
    return verb(r, x, 0.6, 0.2)


@sfx("kill_pop")
def _(r):
    # a kill: a wet crunch, a burst of grit and the soul hissing up and away
    x = thump(r, 140, 45, 0.25) * 0.8
    x = mix_at(x, burst(r, 0.16, bp(700, 0.9), 0.1), 0, 0.9)
    x = mix_at(x, clicks(r, 0.18, 14, 900, 3200, (0.003, 0.012), accel=0.6), 0.005, 0.5)
    soul = whoosh(r, 0.5, 900, 2600, 4200, q=2.5) * 0.35
    soul += sweep_tone(440, 880, int(0.5 * SR)) * env_ar(int(0.5 * SR), 0.05, 0.4) * 0.08
    x = mix_at(x, soul, 0.04)
    return verb(r, x, 1.0, 0.25)


@sfx("finisher_boom")
def _(r):
    # the third slam: the ground answers with a low boom and a rolling tail
    x = thump(r, 120, 30, 0.9, drop=10.0) * 1.1
    x = mix_at(x, burst(r, 0.3, lp(500, 2), 0.25), 0, 0.8)
    n = int(1.2 * SR)
    x = mix_at(x, spectral(noise(r, n), lp(120, 2)) * env_exp(n, 1.0, 0.01) * 1.4, 0.02)
    return verb(r, x, 1.4, 0.3)


@sfx("hit_player")
def _(r):
    x = thump(r, 120, 45, 0.3) * 1.0
    x = mix_at(x, burst(r, 0.15, lp(900, 2), 0.12), 0, 0.8)
    return mix_at(x, creature(r, 170, 0.22, "u", glide=(1.0, 0.8), rough=0.3, breath=0.2) * 0.4, 0.01)


@sfx("body_fall")
def _(r):
    x = thump(r, 90, 40, 0.35)
    return mix_at(x, burst(r, 0.25, lp(700, 2), 0.2), 0, 0.6)


# --- player


@sfx("dash")
def _(r):
    return whoosh(r, 0.32, 350, 2000, 700, q=1.2)


for i in range(4):
    @sfx(f"step_forest_{i}")
    def _(r):
        x = thump(r, 85, 50, 0.08) * 0.5
        crunch = np.zeros(int(0.1 * SR))
        for k in range(r.integers(5, 10)):
            m = int(r.uniform(0.003, 0.012) * SR)
            s = int(r.uniform(0, 0.06) * SR)
            crunch[s:s + m] += noise(r, m) * env_exp(m, m / SR) * r.uniform(0.3, 1)
        crunch = spectral(np.concatenate([crunch, np.zeros(1024)]), bp(r.uniform(2500, 4000), 0.8))[:len(crunch)]
        return mix_at(x, crunch, 0.005, 1.2)

for i in range(4):
    @sfx(f"step_stone_{i}")
    def _(r):
        x = thump(r, 110, 70, 0.07) * 0.6
        x = mix_at(x, burst(r, 0.03, bp(r.uniform(1800, 2600), 1.5), 0.025), 0, 0.7)
        return verb(r, x, 0.5, 0.35)


@sfx("age_up")
def _(r):
    x = inst_bell(r, midi_hz(50), 3, 0.7, ring=3.5)
    for k, m in enumerate([62, 65, 69]):
        x = mix_at(x, inst_voice(r, midi_hz(m), 1.8, 0.35, vowel="a", attack=0.4, release=1.0), 0.1)
        x = mix_at(x, inst_bell(r, midi_hz(m + 12), 1, 0.2, ring=1.6), 0.15 + 0.12 * k)
    return verb(r, x, 2.5, 0.4)


@sfx("player_death")
def _(r):
    x = np.zeros(int(4 * SR))
    for k, m in enumerate([62, 58, 57]):
        x = mix_at(x, inst_voice(r, midi_hz(m), 1.4, 0.4, vowel="a", attack=0.2, release=1.0), k * 0.8)
        x = mix_at(x, inst_voice(r, midi_hz(m - 12), 1.4, 0.3, vowel="o", attack=0.2, release=1.0), k * 0.8)
    x = mix_at(x, inst_bell(r, midi_hz(38), 3, 0.8, ring=4.0), 0)
    x = mix_at(x, thump(r, 70, 30, 1.0), 0, 0.8)
    return verb(r, x, 3.0, 0.45)


# --- loot


@sfx("loot_green")
def _(r):
    x = inst_pluck(r, midi_hz(69), 0.3, 0.6, bright=0.5)[: int(1.2 * SR)]
    return mix_at(x, inst_bell(r, midi_hz(81), 0.5, 0.2, ring=0.8), 0.05)


@sfx("loot_blue")
def _(r):
    x = np.zeros(int(1.5 * SR))
    for k, m in enumerate([74, 81]):
        x = mix_at(x, inst_bell(r, midi_hz(m), 0.6, 0.4, ring=1.2), k * 0.12)
    return verb(r, x, 1.2, 0.3)


@sfx("loot_violet")
def _(r):
    x = np.zeros(int(2.2 * SR))
    for k, m in enumerate([74, 77, 81, 86]):
        x = mix_at(x, inst_bell(r, midi_hz(m), 0.8, 0.4, ring=1.6), k * 0.09)
    x = mix_at(x, inst_voice(r, midi_hz(62), 1.0, 0.3, vowel="a", attack=0.15, release=0.8), 0)
    x = mix_at(x, inst_voice(r, midi_hz(69), 1.0, 0.25, vowel="a", attack=0.15, release=0.8), 0)
    return verb(r, x, 2.0, 0.4)


@sfx("loot_pickup")
def _(r):
    x = inst_pluck(r, midi_hz(74), 0.1, 0.5, bright=0.7)[: int(0.6 * SR)]
    return mix_at(x, inst_pluck(r, midi_hz(81), 0.2, 0.5, bright=0.7)[: int(0.6 * SR)], 0.07)


@sfx("gold")
def _(r):
    x = np.zeros(int(0.5 * SR))
    for k in range(3):
        x = mix_at(x, metal(r, 2200, 0.25, 4), 0.04 * k + r.uniform(0, 0.02), 0.6 - 0.15 * k)
    return x


@sfx("rune_pickup")
def _(r):
    x = burst(r, 0.05, bp(1200, 1.5), 0.04) * 0.6
    for k, m in enumerate([69, 76]):
        x = mix_at(x, inst_bell(r, midi_hz(m), 0.5, 0.35, ring=1.0), 0.03 + k * 0.08)
    return verb(r, x, 1.0, 0.3)


# --- spell crafting: runes, altars and what crafted spells do


@sfx("inscribe")
def _(r):
    n = int(0.9 * SR)
    scratch = spectral(noise(r, n), bp(3000, 1.2)) * (0.5 + 0.5 * lfnoise(r, n, 18)) * env_ar(n, 0.05, 0.3) * 0.6
    x = scratch
    for k, m in enumerate([62, 69, 74]):
        x = mix_at(x, inst_bell(r, midi_hz(m + 12), 0.8, 0.3, ring=1.8), 0.7 + 0.1 * k)
    x = mix_at(x, inst_voice(r, midi_hz(62), 1.0, 0.25, vowel="a", attack=0.3, release=0.8), 0.6)
    return verb(r, x, 1.8, 0.35)


@sfx("arc")
def _(r):
    n = int(0.16 * SR)
    buzz = read_table(saw_table(180), np.cumsum(np.full(n, 180.0)) / SR) * (0.5 + 0.5 * lfnoise(r, n, 60)) * 0.3
    zap = clicks(r, 0.16, 20, 3000, 8000, (0.002, 0.005))
    return (buzz + zap) * env_ar(n, 0.005, 0.1)


@sfx("detonate")
def _(r):
    x = thump(r, 120, 40, 0.5)
    x = mix_at(x, burst(r, 0.3, lp(1800, 2), 0.2), 0, 0.7)
    return verb(r, x, 0.9, 0.25)


@sfx("freeze")
def _(r):
    x = clicks(r, 0.25, 30, 3500, 9000, (0.002, 0.008), accel=0.7)
    for i in range(5):
        x = mix_at(x, inst_bell(r, r.uniform(2500, 5000), 0.3, 0.15, ring=0.7), r.uniform(0, 0.1))
    n = int(0.6 * SR)
    hiss = spectral(noise(r, n), hp(5000, 1)) * env_exp(n, 0.6) * 0.15
    return verb(r, mix_at(x, hiss, 0), 0.8, 0.3)


# the six newer spells (sim/spells.c, SIM_VERSION 37)


@sfx("umbral_rift")
def _(r):
    """The dark folds shut behind the mage and tears open in front of them."""
    n = int(0.35 * SR)
    suck = whoosh(r, 0.35, 300, 2400, 4000, q=1.2)[::-1] * 0.7          # air drawn in, reversed
    tear = thump(r, 95, 32, 0.7) * 0.9
    tear = mix_at(tear, burst(r, 0.25, bp(900, 1.2), 0.15), 0, 0.5)
    ghost = creature(r, 98, 0.8, "u", glide=(1.2, 0.7), rough=0.2, jitter=0.03, breath=0.15, attack=0.01) * 0.45
    x = mix_at(suck, tear, 0.3)
    x = mix_at(x, ghost, 0.3)
    x = mix_at(x, sparkle(r, 0.4, 12, 1800, 4200, (0.05, 0.2)), 0.32, 0.25)
    return verb(r, x, 1.4, 0.4)


@sfx("rime_nova")
def _(r):
    """A crack of frost, glass shards skittering outwards, a long cold hiss."""
    crack = burst(r, 0.06, hp(1200, 1), 0.04) * 0.9
    x = mix_at(crack, thump(r, 160, 60, 0.4) * 0.7, 0)
    shards = clicks(r, 0.6, 70, 2500, 9000, (0.002, 0.01), accel=1.8)
    x = mix_at(x, shards, 0.01, 0.55)
    for _i in range(6):
        x = mix_at(x, inst_bell(r, r.uniform(1800, 4200), 0.6, 0.12, ring=1.2), r.uniform(0.0, 0.25))
    n = int(1.2 * SR)
    hiss = stft_filter(noise(r, n), lambda t, f: bp(6000 - 3500 * min(t / 1.2, 1.0), 1.5)(f)) * env_exp(n, 1.2, 0.01) * 0.35
    x = mix_at(x, hiss, 0.02)
    x = mix_at(x, glass(r, midi_hz(88), 0.5, 0.18, attack=0.01), 0.05)
    return verb(r, x, 1.6, 0.35)


@sfx("maw_open")
def _(r):
    """A hole in the world: a deep inward rush and a growl under the ground."""
    n = int(1.1 * SR)
    rush = spectral(noise(r, n), lp(500, 2)) * env_ar(n, 0.6, 0.5)[::-1] * 1.6
    growl = creature(r, 55, 1.1, "u", glide=(0.8, 1.0, 0.7), rough=0.9, jitter=0.05, breath=0.3, attack=0.2) * 0.7
    x = mix_at(rush, growl, 0)
    x = mix_at(x, clicks(r, 0.9, 30, 400, 1400, (0.01, 0.04)) * 0.35, 0.1)   # pebbles dragged in
    return verb(r, x, 1.8, 0.4)


@sfx("maw_pulse")
def _(r):
    x = thump(r, 70, 40, 0.35) * 0.8
    n = int(0.35 * SR)
    gnash = spectral(noise(r, n), bp(300, 1.5)) * env_exp(n, 0.3) * 0.5
    return verb(r, mix_at(x, gnash, 0), 0.8, 0.3)


@sfx("maw_collapse")
def _(r):
    """It swallows, then slams shut: a reversed suck into a heavy boom."""
    pre = whoosh(r, 0.4, 200, 1800, 3000, q=1.0)[::-1] * 0.6
    boom = thump(r, 85, 28, 1.2) * 1.1
    boom = mix_at(boom, burst(r, 0.4, lp(1100, 2), 0.3), 0, 0.8)
    choir = np.zeros(1)
    for m in (38, 45, 50):
        choir = mix_at(choir, inst_voice(r, midi_hz(m), 0.8, 0.22, vowel="u", attack=0.02, release=0.9), 0)
    x = mix_at(pre, boom, 0.38)
    x = mix_at(x, choir, 0.38)
    return verb(r, x, 2.2, 0.35)


@sfx("siphon_pulse")
def _(r):
    """One breath of the soul beam: a thin choir hum with a shimmer on top."""
    n = int(0.22 * SR)
    hum = (np.sin(2 * np.pi * midi_hz(69) * secs(n)) + 0.5 * np.sin(2 * np.pi * midi_hz(76) * secs(n) + 0.7)) * 0.25
    hum *= env_ar(n, 0.04, 0.16)
    air = spectral(noise(r, n + 1024), bp(2600, 2.5))[:n] * env_ar(n, 0.03, 0.18) * 0.25
    return hum + air + sparkle(r, 0.15, 3, 3000, 6000, (0.04, 0.08))[:n] * 0.15


@sfx("mantle_ignite")
def _(r):
    """Whoomph: a cloak of fire catching all at once."""
    n = int(0.9 * SR)
    roar = stft_filter(noise(r, n), lambda t, f: lp(300 + 2600 * min(t / 0.25, 1.0) * np.exp(-t * 2.0), 2)(f))
    roar *= env_ar(n, 0.05, 0.85) * 1.4
    x = mix_at(roar, thump(r, 90, 45, 0.5) * 0.8, 0)
    x = mix_at(x, clicks(r, 0.9, 50, 900, 3500, (0.003, 0.012), accel=0.8) * 0.4, 0.05)
    for k, m in enumerate((53, 60, 64)):
        x = mix_at(x, inst_bell(r, midi_hz(m + 12), 0.8, 0.12, ring=1.5), 0.08 + 0.04 * k)
    return verb(r, x, 1.3, 0.3)


@sfx("mantle_burn")
def _(r):
    n = int(0.3 * SR)
    lick = spectral(noise(r, n + 1024), bp(700, 1.2))[:n] * env_ar(n, 0.04, 0.25) * 0.5
    return lick + clicks(r, 0.3, 10, 900, 3000, (0.003, 0.01)) * 0.35


@sfx("totem_raise")
def _(r):
    """Stone shouldering out of the earth, then the storm finds it."""
    n = int(0.8 * SR)
    grind = spectral(noise(r, n), bp(220, 1.0)) * (0.6 + 0.4 * lfnoise(r, n, 25)) * env_ar(n, 0.15, 0.6) * 1.4
    x = mix_at(grind, clicks(r, 0.7, 25, 300, 1200, (0.01, 0.03)) * 0.4, 0)
    crack = burst(r, 0.07, hp(900, 1), 0.05)
    x = mix_at(x, crack, 0.45, 0.9)
    m = int(1.6 * SR)
    rumble = spectral(noise(r, m), lp(170, 2)) * env_exp(m, 1.6, 0.02) * 1.6
    x = mix_at(x, rumble, 0.46)
    x = mix_at(x, clicks(r, 0.2, 25, 3000, 9000, (0.002, 0.006)) * 0.5, 0.46)
    return verb(r, x, 1.6, 0.3)


@sfx("totem_zap")
def _(r):
    n = int(0.22 * SR)
    buzz = read_table(saw_table(240), np.cumsum(np.full(n, 240.0)) / SR) * (0.5 + 0.5 * lfnoise(r, n, 70)) * 0.28
    zap = clicks(r, 0.22, 26, 3500, 9000, (0.002, 0.005))
    crack = burst(r, 0.05, hp(1500, 1), 0.04) * 0.6
    return mix_at((buzz + zap[:n]) * env_ar(n, 0.003, 0.18), crack, 0)


@sfx("spell_learned")
def _(r):
    """A page of the grimoire takes: parchment, a rising choir, bells."""
    n = int(0.25 * SR)
    page = spectral(noise(r, n), bp(3500, 1.2)) * env_ar(n, 0.02, 0.2) * 0.5
    x = page
    for k, m in enumerate((50, 57, 62, 66, 69)):
        x = mix_at(x, inst_voice(r, midi_hz(m), 1.6, 0.22, vowel="a", attack=0.25, release=1.2), 0.1 + 0.12 * k)
        x = mix_at(x, inst_bell(r, midi_hz(m + 24), 1.0, 0.16, ring=2.0), 0.1 + 0.12 * k)
    x = mix_at(x, sparkle(r, 1.4, 30, 2500, 7500, (0.1, 0.5)), 0.2, 0.3)
    return verb(r, x, 2.4, 0.4)


# --- monsters. Attack and death per MobKind (sim/mobs.h).


@sfx("ghoul_attack")
def _(r):
    return creature(r, 115, 0.5, [(650, 120, 1), (1150, 150, 0.6), (2500, 300, 0.3)], glide=(1.3, 1.0, 0.75), rough=0.8)


@sfx("ghoul_death")
def _(r):
    x = creature(r, 95, 1.0, "a", glide=(1.1, 0.8, 0.45), rough=0.9, jitter=0.2, breath=0.3)
    return mix_at(x, thump(r, 90, 40, 0.3) * 0.5, 0.7)


@sfx("wolf_attack")
def _(r):
    snap = clicks(r, 0.06, 4, 1500, 3000, (0.004, 0.01))
    x = creature(r, 230, 0.35, [(900, 150, 1), (1600, 200, 0.6), (3000, 300, 0.3)], glide=(1.0, 1.2, 0.9), rough=0.7)
    return mix_at(x * 0.8, snap, 0.22, 1.0)


@sfx("wolf_death")
def _(r):
    return creature(r, 620, 0.6, [(1200, 250, 1), (2400, 300, 0.4)], glide=(1.0, 0.85, 0.55), rough=0.25, jitter=0.05,
                    breath=0.1, tilt=1.2)


@sfx("wisp_attack")
def _(r):
    n = int(0.5 * SR)
    t = secs(n)
    f = 900 * (1.6 ** np.linspace(0, 1, n)) * (1 + 0.03 * np.sin(2 * np.pi * 12 * t))
    x = np.sin(2 * np.pi * np.cumsum(f) / SR) * env_ar(n, 0.05, 0.3)
    return verb(r, x * 0.6 + burst(r, 0.5, bp(4000, 1.0), 0.4) * 0.1, 0.8, 0.4)


@sfx("wisp_death")
def _(r):
    x = np.zeros(int(1.4 * SR))
    for i in range(10):
        x = mix_at(x, inst_bell(r, r.uniform(1500, 4000), 0.3, 0.2, ring=0.8), r.uniform(0, 0.2))
    n = int(0.9 * SR)
    sigh = spectral(noise(r, n), bp(1200, 1.2)) * env_ar(n, 0.05, 0.8) * 0.3
    return verb(r, mix_at(x, sigh, 0), 1.2, 0.4)


@sfx("boar_attack")
def _(r):
    form = [(500, 100, 1), (1500, 200, 0.6), (2500, 300, 0.2)]
    x = creature(r, 140, 0.18, form, glide=(1.0, 0.8), rough=0.8)
    return mix_at(x, creature(r, 150, 0.22, form, glide=(1.1, 0.85), rough=0.8), 0.2)


@sfx("boar_death")
def _(r):
    return creature(r, 480, 0.8, [(900, 200, 1), (2200, 300, 0.6)], glide=(1.0, 1.15, 0.6), rough=0.6, jitter=0.15)


@sfx("troll_attack")
def _(r):
    x = creature(r, 55, 0.9, "o", glide=(0.9, 1.1, 0.8), rough=0.9, jitter=0.1, breath=0.35, attack=0.08)
    return mix_at(x, thump(r, 70, 32, 0.5) * 0.9, 0.55)


@sfx("troll_death")
def _(r):
    x = creature(r, 52, 1.6, "o", glide=(1.0, 0.8, 0.55), rough=1.0, jitter=0.12, breath=0.3)
    x = mix_at(x, thump(r, 60, 25, 0.9) * 1.2, 1.2)
    return verb(r, x, 1.0, 0.2)


@sfx("skeleton_attack")
def _(r):
    x = clicks(r, 0.2, 10, 1200, 3500, (0.005, 0.015))
    return mix_at(x, whoosh(r, 0.2, 500, 1500, 800, q=1.5) * 0.6, 0)


@sfx("skeleton_death")
def _(r):
    x = clicks(r, 0.8, 60, 900, 3800, (0.006, 0.025), accel=1.8)
    return mix_at(x, body_fall_soft(r), 0.1, 0.4)


def body_fall_soft(r):
    return burst(r, 0.2, lp(500, 2), 0.15)


@sfx("guard_attack")
def _(r):
    x = whoosh(r, 0.25, 400, 2500, 1200, q=1.8) * 0.7
    x = mix_at(x, metal(r, 700, 0.6), 0.18, 0.35)
    return mix_at(x, clicks(r, 0.1, 5), 0, 0.4)


@sfx("guard_death")
def _(r):
    x = clicks(r, 0.8, 60, 900, 3800, (0.006, 0.025), accel=1.8)
    x = mix_at(x, metal(r, 500, 0.7), 0.15, 0.3)
    return mix_at(x, metal(r, 650, 0.5), 0.35, 0.2)


@sfx("wight_attack")
def _(r):
    x = creature(r, 78, 0.8, "u", glide=(0.9, 1.05, 0.8), rough=0.5, jitter=0.06, breath=0.4, attack=0.1)
    return verb(r, x, 1.2, 0.35)


@sfx("wight_death")
def _(r):
    x = creature(r, 220, 1.6, "o", glide=(1.0, 0.7, 0.35), rough=0.3, jitter=0.04, breath=0.2, attack=0.05)
    return verb(r, x, 2.2, 0.5)


@sfx("lord_attack")
def _(r):
    x = creature(r, 40, 1.3, "a", glide=(0.85, 1.1, 0.8), rough=1.0, breath=0.4, attack=0.1)
    x += creature(r, 80, 1.3, "o", glide=(0.85, 1.1, 0.8), rough=0.7, breath=0.2, attack=0.1) * 0.5
    n = int(1.3 * SR)
    x += spectral(noise(r, n), lp(120, 2)) * env_ar(n, 0.2, 0.9) * 1.2
    return verb(r, x, 1.8, 0.3)


@sfx("lord_death")
def _(r):
    x = creature(r, 42, 2.6, "a", glide=(1.0, 0.85, 0.5), rough=1.0, jitter=0.15, breath=0.35, attack=0.1)
    x = mix_at(x, clicks(r, 2.0, 120, 500, 3000, (0.01, 0.04), accel=1.5) * 0.6, 0.8)
    n = int(3.0 * SR)
    x = mix_at(x, spectral(noise(r, n), lp(110, 2)) * env_exp(n, 3.0, 0.3) * 1.5, 0.4)
    return verb(r, x, 3.0, 0.35)


# --- the Drowned Wyrm: wet, rotten, too big to breathe properly


def bubbles(r, dur, rate, lo=120, hi=700, dec=(0.015, 0.05), rise=2.5):
    """A drowning throat: a stream of small bubbles, each a sine that climbs as it pops."""
    n = int(dur * SR)
    out = np.zeros(n)
    for _ in range(int(dur * rate)):
        d = r.uniform(*dec)
        m = int(min(d * 1.6, 0.09) * SR)
        s = int(r.random() * max(1, n - m))
        f = r.uniform(lo, hi) * (1 + rise * secs(m) / d)
        out[s:s + m] += np.sin(2 * np.pi * np.cumsum(f) / SR) * env_exp(m, d) * r.uniform(0.3, 1)
    return out


def squelch(r, dur, f0=900, f1=220):
    """Meat dragged through mud: noise through a narrow falling resonance, over a soft thump."""
    n = int(dur * SR)
    x = stft_filter(noise(r, n), lambda t, f: bp(f0 * (f1 / f0) ** min(t / dur, 1.0), 4.0)(f) + 0.2 * lp(260)(f))
    x *= env_ar(n, 0.008, dur * 0.85, 1.6)
    x = mix_at(x, thump(r, 95, 42, dur * 0.7, 14) * 0.6, 0.0)[:n]
    return np.tanh(x * 2.5)


def cracks(r, dur, count, accel=1.0):
    """Bone giving way: broadband snaps, each with a short dry ring."""
    n = int(dur * SR)
    out = np.zeros(n)
    m = int(0.05 * SR)
    for _ in range(count):
        s = int(r.random() ** accel * (n - m))
        snap = noise(r, m) * env_exp(m, r.uniform(0.004, 0.012))
        ring = np.sin(2 * np.pi * r.uniform(500, 2200) * secs(m)) * env_exp(m, r.uniform(0.01, 0.03)) * 0.6
        out[s:s + m] += (snap + ring) * r.uniform(0.4, 1)
    return out


def hiss(r, dur, rattle=38.0, attack=0.06):
    """A snake's hiss through a ruined throat: sibilance that rattles, over a wet rasp."""
    n = int(dur * SR)
    sib = spectral(noise(r, n + 2048), lambda f: hp(2400, 2)(f) * peaks([(4300, 900, 1.0), (7200, 1500, 0.6)], 0.15)(f))[:n]
    flutter = 0.45 + 0.55 * np.abs(np.sin(np.pi * np.cumsum(rattle * (1 + 0.15 * lfnoise(r, n, 5))) / SR)) ** 3
    rasp = spectral(noise(r, n + 2048), bp(420, 2.5))[:n] * (0.6 + 0.4 * lfnoise(r, n, 40))
    return (sib * flutter + rasp * 0.55) * env_ar(n, attack, dur * 0.6, 1.3)


def wheeze(r, dur, f0=700, f1=1300, attack=0.4):
    """Air sucked through rotten lungs: a whistling band that rises with the breath."""
    n = int(dur * SR)
    x = stft_filter(noise(r, n), lambda t, f: bp(f0 * (f1 / f0) ** min(t / dur, 1.0), 6.0)(f) + 0.25 * bp(300, 1.5)(f))
    return x * (0.7 + 0.3 * lfnoise(r, n, 18)) * env_ar(n, attack, dur * 0.35, 1.2)


def growl(r, f0, dur, vowel="o", glide=(1.0, 0.9), rough=1.0, jitter=0.18, attack=0.08, voices=3, drive=2.2):
    """Several ragged voices a little apart, driven into the mud."""
    x = sum(creature(r, f0 * (1 + 0.035 * i), dur, vowel, glide=glide, rough=rough, jitter=jitter,
                     breath=0.3, attack=attack) * (1.0 / (1 + i)) for i in range(voices))
    return np.tanh(x * drive)


@sfx("snake_hiss")
def _(r):
    n = int(2.2 * SR)
    x = hiss(r, 2.2, rattle=34)
    x += spectral(bubbles(r, 2.2, 55, 90, 420), lp(1400, 2)) * env_ar(n, 0.3, 1.2) * 0.5
    x += growl(r, 46, 2.2, "u", glide=(0.9, 1.0, 0.85), voices=2, drive=1.6) * 0.35
    return verb(r, x, 1.6, 0.25)


@sfx("snake_gurgle")
def _(r):
    n = int(2.0 * SR)
    x = spectral(bubbles(r, 2.0, 140, 70, 380, (0.02, 0.07), 3.0), lp(1200, 2)) * (0.6 + 0.4 * lfnoise(r, n, 7))
    x += growl(r, 52, 2.0, "o", glide=(1.0, 0.8, 0.95), voices=2, jitter=0.25) * 0.45
    x = mix_at(x, squelch(r, 0.45, 700, 180) * 0.6, 1.1)
    return verb(r, x * env_ar(len(x), 0.15, 0.7), 1.4, 0.25)


for _i in range(2):
    @sfx(f"snake_slither_{_i}")
    def _(r):
        n = int(1.3 * SR)
        drag = spectral(noise(r, n + 2048), lp(700, 2))[:n] * (0.5 + 0.5 * lfnoise(r, n, 9)) * env_ar(n, 0.25, 0.6)
        scales = clicks(r, 1.3, 90, 2200, 6000, (0.002, 0.006)) * 0.25   # scales rasping over roots
        x = drag + scales
        x = mix_at(x, squelch(r, 0.5, 1100, 260) * 0.8, r.uniform(0.1, 0.5))
        x = mix_at(x, spectral(bubbles(r, 0.6, 60, 150, 500), lp(1500)) * 0.4, 0.6)
        return x


@sfx("snake_click")
def _(r):
    # studying you: slow, hollow knocks deep in the skull, like a tongue against bone
    n = int(2.4 * SR)
    x = np.zeros(n)
    t = 0.12
    for i in range(9):
        m = int(0.12 * SR)
        f = r.uniform(180, 260) * (1.0 - 0.03 * i)
        knock = np.sin(2 * np.pi * f * secs(m)) * env_exp(m, 0.025) + noise(r, m) * env_exp(m, 0.004) * 0.6
        x = mix_at(x, knock * r.uniform(0.6, 1.0), t)
        t += 0.11 + 0.05 * i * r.uniform(0.6, 1.0)   # slowing down, as if losing interest
    x = spectral(x[:n], lp(1800, 2))
    x += spectral(bubbles(r, 2.4, 40, 60, 260, (0.03, 0.08)), lp(700)) * 0.35
    return verb(r, x, 1.4, 0.3)


@sfx("snake_windup")
def _(r):
    # no warning cry: the jaw unhinges joint by joint while it slowly draws breath
    n = int(1.5 * SR)
    x = spectral(cracks(r, 1.1, 12, accel=0.6), lp(2200, 2)) * 0.9
    x = mix_at(x, wheeze(r, 1.3, 260, 620, 0.6) * 0.55, 0.05)
    x = mix_at(x, spectral(hiss(r, 1.1, rattle=22, attack=0.5), lp(2600, 2)) * 0.35, 0.35)
    x = mix_at(x, growl(r, 36, 1.3, "u", glide=(0.9, 1.0), voices=2, drive=1.3, attack=0.4) * 0.35, 0.1)
    return verb(r, x[:n], 1.2, 0.25)


@sfx("snake_strike")
def _(r):
    # casual and heavy: the wet clap of the jaws, bone, then a bored breath out of the nostrils
    x = squelch(r, 0.4, 900, 160) * 1.0
    x = mix_at(x, cracks(r, 0.25, 6) * 0.7, 0.0)
    x = mix_at(x, thump(r, 70, 32, 0.6, 10) * 0.9, 0.0)
    huff = spectral(noise(r, int(1.1 * SR) + 2048), lambda f: lp(700, 2)(f) * (1 + bp(140, 1.2)(f)))[:int(1.1 * SR)]
    huff *= env_ar(len(huff), 0.05, 0.7, 1.4)
    x = mix_at(x, huff * 0.7, 0.2)
    x = mix_at(x, growl(r, 34, 0.9, "o", glide=(1.0, 0.8), voices=2, drive=1.4, attack=0.1) * 0.4, 0.2)
    return verb(r, x, 1.6, 0.3)


@sfx("snake_hurt")
def _(r):
    # not pain, annoyance: a low wet grumble deep in the throat
    x = growl(r, 44, 1.2, "u", glide=(1.0, 1.08, 0.85), jitter=0.2, attack=0.15, voices=2, drive=1.5) * 0.8
    x = mix_at(x, spectral(bubbles(r, 1.1, 90, 60, 300, (0.02, 0.07)), lp(900)) * 0.6, 0.1)
    x = mix_at(x, squelch(r, 0.4, 600, 150) * 0.4, 0.35)
    return verb(r, spectral(x, lp(1400, 2)), 1.4, 0.3)


@sfx("snake_exhale")
def _(r):
    # it has noticed you, and is not impressed: one long, slow breath out under the water
    n = int(4.2 * SR)
    breath = spectral(noise(r, n + 2048), lambda f: lp(520, 2)(f) * (1 + 2.0 * bp(110, 1.0)(f)))[:n]
    breath *= env_ar(n, 0.9, 2.6, 1.6) * (0.8 + 0.2 * lfnoise(r, n, 3))
    x = breath * 1.1
    x += spectral(bubbles(r, 4.2, 70, 40, 220, (0.03, 0.1), 2.0), lp(600)) * env_ar(n, 0.8, 2.8) * 0.7
    x += growl(r, 27, 4.2, "u", glide=(0.95, 1.0, 0.9), jitter=0.1, attack=1.0, voices=2, drive=1.2) * 0.45
    x = mix_at(x, cracks(r, 0.8, 6, accel=0.8) * 0.25, 3.0)          # the neck settles
    return verb(r, x, 3.4, 0.45)


@sfx("snake_scream")
def _(r):
    # the one time it stops being bored: no build-up, a shrill, tearing shriek
    # straight from the first millisecond, a wet roar under it, then it rattles out
    crack = spectral(noise(r, int(0.25 * SR) + 2048), lp(5000))[:int(0.25 * SR)] * env_exp(int(0.25 * SR), 0.04)
    hit = mix_at(thump(r, 90, 30, 0.9, 8) * 1.3, crack * 1.2, 0.0)
    dur = 2.6
    shriek = growl(r, 620, dur, "e", glide=(1.15, 1.45, 1.3, 0.85), jitter=0.35, attack=0.003, voices=4, drive=4.5)
    whistle = growl(r, 1250, dur, "e", glide=(1.1, 1.5, 1.25, 0.8), jitter=0.3, attack=0.003, voices=2, drive=3.5)
    body = growl(r, 150, dur, "a", glide=(1.25, 1.05, 0.8), jitter=0.3, attack=0.005, voices=3, drive=3.0)
    sub_ = growl(r, 42, dur, "o", glide=(1.1, 0.9, 0.7), jitter=0.2, attack=0.01, voices=2, drive=2.0)
    n = len(shriek)
    tear = stft_filter(noise(r, n), lambda t, f: bp(4200 - 1200 * min(t / dur, 1.0), 2.5)(f)) * env_ar(n, 0.003, 1.8, 1.2)
    x = shriek * 1.0 + whistle * 0.55 + body * 0.55 + sub_ * 0.45 + tear * 0.6
    x *= env_ar(n, 0.003, dur * 0.75, 1.1)
    x += spectral(bubbles(r, dur, 220, 200, 900, (0.01, 0.04)), lp(2500)) * env_ar(n, 0.05, 1.5) * 0.35
    x = mix_at(hit, x, 0.0)
    x = mix_at(x, clicks(r, 1.4, 50, 300, 1500, (0.01, 0.03), accel=1.4) * 0.3, dur * 0.8)   # it rattles out
    return verb(r, np.tanh(x * 2.6), 2.4, 0.25)


@sfx("tree_fall")
def _(r):
    # the trunk splits, groans as it tips, and the crown comes down through the canopy
    x = cracks(r, 0.35, 24, accel=0.7) * 1.0
    x = mix_at(x, thump(r, 110, 50, 0.4, 16) * 0.7, 0.0)
    n = int(1.4 * SR)
    groan = stft_filter(noise(r, n), lambda t, f: bp(260 * (0.55 ** min(t / 1.4, 1.0)), 9.0)(f))
    groan *= env_ar(n, 0.25, 0.9, 1.2) * (0.6 + 0.4 * np.abs(np.sin(2 * np.pi * np.cumsum(np.full(n, 7.0)) / SR)))
    x = mix_at(x, groan * 0.8, 0.15)
    x = mix_at(x, cracks(r, 1.2, 18, accel=1.6) * 0.45, 0.4)          # roots and branches
    x = mix_at(x, whoosh(r, 0.9, 400, 1400, 700, q=1.0) * 0.4, 0.8)   # the crown through the air
    m = int(1.6 * SR)
    crash = spectral(noise(r, m + 2048), lp(1600, 2))[:m] * env_exp(m, 0.35)
    x = mix_at(x, crash * 0.9, 1.65)
    x = mix_at(x, thump(r, 60, 28, 1.0, 6) * 1.2, 1.65)
    x = mix_at(x, cracks(r, 0.8, 20, accel=1.8) * 0.6, 1.65)
    return verb(r, x, 2.2, 0.35)


@sfx("snake_death")
def _(r):
    # it chokes on its own throat, the spine gives way, and the last breath leaks out wet
    choke = growl(r, 60, 2.2, "o", glide=(1.2, 0.9, 0.45), jitter=0.35, attack=0.05, voices=3, drive=3.0)
    x = choke
    x = mix_at(x, spectral(bubbles(r, 3.5, 200, 50, 320, (0.02, 0.09), 3.5), lp(800)) * 0.8, 0.3)
    x = mix_at(x, cracks(r, 1.6, 40, accel=1.6) * 0.8, 1.0)
    x = mix_at(x, squelch(r, 0.8, 600, 90) * 1.0, 1.9)                 # the head hits the mud
    x = mix_at(x, thump(r, 70, 30, 1.2, 6) * 0.9, 1.9)
    exhale = wheeze(r, 2.4, 1300, 350, 0.2) * 0.5
    exhale = mix_at(exhale, clicks(r, 2.0, 70, 300, 1500, (0.01, 0.03), accel=1.4) * 0.3, 0.2)  # death rattle
    x = mix_at(x, exhale, 2.6)
    return verb(r, x, 3.2, 0.4)


# --- world


@sfx("guards_rise")
def _(r):
    n = int(1.6 * SR)
    grind = spectral(noise(r, n), lp(350, 2)) * (0.5 + 0.5 * lfnoise(r, n, 25)) * env_ar(n, 0.3, 0.6) * 1.6
    groan = creature(r, 70, 1.4, "u", glide=(0.8, 1.0, 0.9), rough=0.5, breath=0.3, attack=0.4) * 0.6
    return verb(r, mix_at(grind, groan, 0.2), 1.5, 0.35)


@sfx("descend")
def _(r):
    x = whoosh(r, 1.0, 1500, 500, 150, q=1.2)
    x = mix_at(x, thump(r, 70, 35, 0.8), 0.9, 1.0)
    return verb(r, x, 2.5, 0.45)


@sfx("ascend")
def _(r):
    x = whoosh(r, 0.9, 200, 900, 2200, q=1.2)
    return mix_at(x, inst_bell(r, midi_hz(74), 1, 0.25, ring=1.5), 0.6)


@sfx("portal_open")
def _(r):
    n = int(2.2 * SR)
    x = whoosh(r, 2.2, 300, 1200, 3000, q=1.5) * 0.5
    for k, m in enumerate([50, 57, 62, 66]):
        x = mix_at(x, inst_voice(r, midi_hz(m), 1.4, 0.3, vowel="a", attack=0.8, release=0.8), 0.1)
        x = mix_at(x, inst_bell(r, midi_hz(m + 24), 0.5, 0.2, ring=1.4), 0.6 + 0.15 * k)
    return verb(r, x[: n + int(2.5 * SR)], 2.5, 0.4)


# --- interface: dry wood, quiet


@sfx("ui_move")
def _(r):
    n = int(0.04 * SR)
    return np.sin(2 * np.pi * 1700 * secs(n)) * env_exp(n, 0.025) * 0.5


@sfx("ui_click")
def _(r):
    n = int(0.12 * SR)
    t = secs(n)
    x = (np.sin(2 * np.pi * 420 * t) * env_exp(n, 0.09) + 0.6 * np.sin(2 * np.pi * 980 * t) * env_exp(n, 0.05))
    return mix_at(x, burst(r, 0.008, bp(2500, 1)), 0, 0.5)


@sfx("ui_back")
def _(r):
    n = int(0.14 * SR)
    t = secs(n)
    return np.sin(2 * np.pi * 300 * t) * env_exp(n, 0.1) + 0.5 * np.sin(2 * np.pi * 690 * t) * env_exp(n, 0.06)


# --- magic: the shimmer, choirs and glass that make spells, runes and altars
# feel enchanted. Everything sits in D minor (the music's key), so a chime
# from an altar never fights the track behind it.


def glass(r, f, dur, vel=1.0, attack=0.25, trem=5.5):
    """Glass harmonica: a rubbed rim, pure and hovering, with a slow shiver."""
    n = int((dur + 0.6) * SR)
    t = secs(n)
    ph = np.cumsum(f * (1 + 0.0025 * np.sin(2 * np.pi * 4.8 * t + r.uniform(0, 6)))) / SR
    x = np.sin(2 * np.pi * ph) + 0.18 * np.sin(4 * np.pi * ph) + 0.06 * np.sin(6 * np.pi * ph + 1.0)
    x *= 1 + 0.18 * np.sin(2 * np.pi * trem * t + r.uniform(0, 6))
    return x * env_ar(n, attack, dur * 0.7 + 0.6, 1.6) * vel


def sparkle(r, dur, count, lo=2500, hi=7500, ring=(0.08, 0.3), accel=1.0):
    """Fairy dust: tiny high pings scattered over `dur`, each a short bell."""
    n = int((dur + ring[1]) * SR)
    out = np.zeros(n)
    t_all = secs(n)
    for _ in range(count):
        s = int((r.random() ** accel) * dur * SR)
        m = n - s
        f = r.uniform(lo, hi)
        d = r.uniform(*ring)
        tt = t_all[:m]
        out[s:] += (np.sin(2 * np.pi * f * tt) + 0.3 * np.sin(2 * np.pi * f * 2.76 * tt)) * np.exp(-6.9 * tt / d) * r.uniform(0.25, 1)
    return out


def arpeggio(r, notes, step, vel=0.4, ring=1.4):
    x = np.zeros(int((step * len(notes) + ring + 0.3) * SR))
    for k, m in enumerate(notes):
        x = mix_at(x, inst_bell(r, midi_hz(m), ring, vel * (1 - 0.06 * k), ring=ring), k * step)
    return x


def stone_click(r, f=900, vel=1.0):
    """A carved piece settling into stone: a dry knock with a short grit tail."""
    x = thump(r, f * 0.25, f * 0.12, 0.07) * 0.6
    x = mix_at(x, burst(r, 0.04, bp(f * 2.5, 1.6), 0.03), 0, 0.8)
    return x * vel


def reverse(x):
    return x[::-1].copy()


# element layers: laid over a spell's own cast sound, after its sigil
@sfx("elem_storm")
def _(r):
    x = sparkle(r, 0.25, 26, 3500, 9000, (0.02, 0.08), accel=0.6) * 0.6
    x = mix_at(x, arpeggio(r, [81, 86, 88, 93], 0.035, 0.35, 0.7), 0.01)
    n = int(0.35 * SR)
    buzz = read_table(saw_table(220), np.cumsum(np.full(n, 220.0)) / SR) * (0.5 + 0.5 * lfnoise(r, n, 70)) * env_ar(n, 0.01, 0.3) * 0.12
    return verb(r, mix_at(x, buzz, 0), 0.9, 0.35)


@sfx("elem_grave")
def _(r):
    x = inst_voice(r, midi_hz(50), 0.5, 0.55, vowel="u", voices=5, attack=0.08, release=0.6)
    x = mix_at(x, inst_voice(r, midi_hz(53), 0.5, 0.35, vowel="u", voices=4, attack=0.1, release=0.6), 0.02)
    n = int(0.7 * SR)
    whisper = spectral(noise(r, n), bp(2600, 2.5)) * (0.4 + 0.6 * np.abs(lfnoise(r, n, 22))) * env_ar(n, 0.05, 0.5) * 0.35
    x = mix_at(x, whisper, 0)
    x = mix_at(x, inst_bell(r, midi_hz(74), 0.8, 0.25, ring=1.2), 0.03)
    return verb(r, x, 1.6, 0.45)


@sfx("elem_ember")
def _(r):
    x = whoosh(r, 0.45, 300, 1400, 600, q=1.0) * 0.7
    crackle = clicks(r, 0.5, 30, 1200, 4000, (0.003, 0.012), accel=0.8) * 0.4
    x = mix_at(x, crackle, 0.03)
    x = mix_at(x, inst_bell(r, midi_hz(77), 0.8, 0.35, ring=1.0), 0.02)
    x = mix_at(x, inst_bell(r, midi_hz(84), 0.8, 0.22, ring=0.8), 0.06)
    return verb(r, x, 1.0, 0.3)


@sfx("elem_rime")
def _(r):
    x = np.zeros(int(1.2 * SR))
    for k, m in enumerate([86, 93, 98]):
        x = mix_at(x, glass(r, midi_hz(m), 0.35, 0.35 - 0.06 * k, attack=0.02), 0.03 * k)
    x = mix_at(x, sparkle(r, 0.3, 18, 4500, 9500, (0.05, 0.2)), 0, 0.4)
    n = int(0.5 * SR)
    x = mix_at(x, spectral(noise(r, n), hp(6000, 1)) * env_exp(n, 0.4) * 0.12, 0)
    return verb(r, x, 1.4, 0.4)


@sfx("elem_physical")
def _(r):
    x = inst_bell(r, midi_hz(62), 0.6, 0.3, ring=0.9)
    x = mix_at(x, sparkle(r, 0.15, 8, 2000, 5000, (0.04, 0.15)), 0, 0.3)
    return verb(r, x, 0.9, 0.3)


# element tails on a hit: short, so a burst of them stays a sparkle
@sfx("hit_storm")
def _(r):
    x = clicks(r, 0.08, 12, 4000, 9000, (0.002, 0.006)) * 0.8
    return mix_at(x, inst_bell(r, midi_hz(93), 0.2, 0.25, ring=0.3), 0)


@sfx("hit_grave")
def _(r):
    n = int(0.3 * SR)
    puff = spectral(noise(r, n), bp(1800, 2.0)) * env_ar(n, 0.02, 0.25, 2) * 0.6
    return mix_at(puff, inst_voice(r, midi_hz(62), 0.12, 0.3, vowel="u", voices=3, attack=0.02, release=0.2), 0)


@sfx("hit_ember")
def _(r):
    x = clicks(r, 0.2, 14, 1000, 3500, (0.004, 0.015)) * 0.7
    n = int(0.25 * SR)
    return mix_at(x, spectral(noise(r, n), bp(900, 1.0)) * env_exp(n, 0.2) * 0.4, 0)


@sfx("hit_rime")
def _(r):
    x = inst_bell(r, r.uniform(3000, 3600), 0.2, 0.5, ring=0.35)
    return mix_at(x, sparkle(r, 0.06, 6, 5000, 9000, (0.03, 0.1)), 0, 0.5)


# the altar and its circle puzzle
@sfx("altar_open")
def _(r):
    n = int(0.9 * SR)
    grind = spectral(noise(r, n), lp(500, 2)) * (0.5 + 0.5 * lfnoise(r, n, 14)) * env_ar(n, 0.15, 0.6) * 0.6
    x = grind
    for k, m in enumerate([62, 69, 74, 77]):
        x = mix_at(x, glass(r, midi_hz(m), 1.2, 0.22, attack=0.5), 0.15 + 0.05 * k)
    x = mix_at(x, inst_voice(r, midi_hz(50), 1.4, 0.35, vowel="a", attack=0.6, release=1.0), 0.1)
    x = mix_at(x, sparkle(r, 1.0, 22, 3000, 8000, (0.1, 0.4), accel=1.3), 0.4, 0.35)
    return verb(r, x, 2.4, 0.45)


@sfx("altar_close")
def _(r):
    x = arpeggio(r, [86, 81, 77, 74], 0.07, 0.3, 1.0)
    x = mix_at(x, reverse(sparkle(r, 0.4, 14, 3000, 7000, (0.05, 0.2))), 0, 0.3)
    return verb(r, x, 1.6, 0.4)


@sfx("rune_lift")
def _(r):
    x = stone_click(r, 1400, 0.5)
    x = mix_at(x, glass(r, midi_hz(81), 0.15, 0.4, attack=0.03), 0.01)
    return mix_at(x, sparkle(r, 0.15, 7, 4000, 8000, (0.04, 0.12)), 0.02, 0.4)


@sfx("rune_turn")
def _(r):
    x = stone_click(r, 1100, 0.7)
    x = mix_at(x, whoosh(r, 0.14, 1500, 3500, 2000, q=2.0) * 0.4, 0)
    return mix_at(x, inst_bell(r, midi_hz(86), 0.2, 0.25, ring=0.4), 0.05)


@sfx("rune_return")
def _(r):
    x = stone_click(r, 800, 0.6)
    return mix_at(x, inst_bell(r, midi_hz(74), 0.2, 0.2, ring=0.4), 0.02)


# A piece settles in: the knock, a short carve, then its group's chord.
SET_CHORDS = {
    "storm": ([81, 86, 88], "bell"),
    "necromancy": ([50, 53, 57], "choir"),
    "ember": ([77, 81, 84], "bell"),
    "frost": ([86, 89, 93], "glass"),
    "shadow": ([51, 58, 63], "shadow"),   # E-flat: the Neapolitan, never quite home
    "bridge": ([62, 69], "bell"),
}
for _group, (_notes, _voice) in SET_CHORDS.items():
    @sfx(f"rune_set_{_group}")
    def _(r, notes=_notes, voice=_voice):
        x = stone_click(r, 1000, 1.0)
        n = int(0.18 * SR)
        x = mix_at(x, spectral(noise(r, n), bp(3200, 1.4)) * env_ar(n, 0.01, 0.15) * 0.25, 0.02)
        for k, m in enumerate(notes):
            at = 0.06 + 0.04 * k
            if voice == "bell":
                x = mix_at(x, inst_bell(r, midi_hz(m), 1.0, 0.32, ring=1.4), at)
            elif voice == "glass":
                x = mix_at(x, glass(r, midi_hz(m), 0.5, 0.25, attack=0.02), at)
            elif voice == "choir":
                x = mix_at(x, inst_voice(r, midi_hz(m), 0.6, 0.35, vowel="o", attack=0.1, release=0.8), at)
                x = mix_at(x, inst_bell(r, midi_hz(m + 24), 0.6, 0.15, ring=1.0), at)
            else:
                x = mix_at(x, reverse(whoosh(r, 0.4, 600, 1800, 900, q=1.5)) * 0.25, 0)
                x = mix_at(x, inst_bell(r, midi_hz(m + 12), 1.0, 0.3, ring=1.6), at + 0.25)
        if voice != "choir":
            x = mix_at(x, sparkle(r, 0.4, 10, 3000, 8000, (0.05, 0.25)), 0.08, 0.3)
        return verb(r, x, 1.6, 0.4)


@sfx("rune_remove")
def _(r):
    x = reverse(inst_bell(r, midi_hz(74), 0.6, 0.3, ring=0.6))
    x = mix_at(x, stone_click(r, 700, 0.8), len(x) / SR - 0.02)
    return mix_at(x, burst(r, 0.3, bp(1200, 1.0), 0.25) * 0.3, len(x) / SR - 0.02)


@sfx("rune_refuse")
def _(r):
    x = thump(r, 140, 70, 0.15) * 0.7
    n = int(0.3 * SR)
    t = secs(n)
    sour = (np.sin(2 * np.pi * midi_hz(63) * t) + np.sin(2 * np.pi * midi_hz(64) * t)) * env_exp(n, 0.25) * 0.3
    x = mix_at(x, sour, 0.005)
    return mix_at(x, burst(r, 0.2, bp(500, 1.0), 0.15) * 0.4, 0)


@sfx("rune_discard")
def _(r):
    x = burst(r, 0.5, bp(900, 0.8), 0.4) * 0.6
    x = mix_at(x, clicks(r, 0.5, 30, 800, 3000, (0.003, 0.01)), 0.02, 0.5)
    return mix_at(x, reverse(sparkle(r, 0.3, 8, 2500, 6000, (0.05, 0.15))), 0, 0.3)


@sfx("fit_hint")
def _(r):
    return mix_at(glass(r, midi_hz(81), 0.12, 0.5, attack=0.03), glass(r, midi_hz(86), 0.12, 0.3, attack=0.03), 0.04)


@sfx("fit_hint_turned")
def _(r):
    return mix_at(glass(r, midi_hz(76), 0.12, 0.5, attack=0.03), glass(r, midi_hz(74), 0.12, 0.3, attack=0.03), 0.05)


@sfx("spell_select")
def _(r):
    x = stone_click(r, 600, 0.5)
    x = mix_at(x, glass(r, midi_hz(69), 0.3, 0.35, attack=0.05), 0.02)
    return verb(r, x, 1.0, 0.35)


for _ring, (_notes, _choir) in enumerate([([62, 69, 74], [50]), ([65, 69, 72, 77], [53, 57]),
                                          ([62, 66, 69, 74, 78, 81], [50, 57, 62])], start=1):
    @sfx(f"ring_close_{_ring}")
    def _(r, notes=_notes, choir=_choir, ring=_ring):
        x = arpeggio(r, [m + 12 for m in notes], 0.06, 0.38, 2.0)
        for m in choir:
            x = mix_at(x, inst_voice(r, midi_hz(m + 12), 1.2 + 0.4 * ring, 0.35, vowel="a", attack=0.2, release=1.2), 0.05)
        x = mix_at(x, sparkle(r, 0.8 + 0.3 * ring, 18 + 10 * ring, 3000, 9000, (0.08, 0.4)), 0.1, 0.4)
        x = mix_at(x, thump(r, 80, 40, 0.6) * 0.4, 0)
        return verb(r, x, 2.2 + 0.4 * ring, 0.45)


# a few events that used to borrow other sounds
@sfx("heal")
def _(r):
    x = np.zeros(int(1.6 * SR))
    for k, m in enumerate([69, 74, 78, 81]):
        x = mix_at(x, glass(r, midi_hz(m), 0.4, 0.3, attack=0.08), 0.06 * k)
    x = mix_at(x, sparkle(r, 0.6, 16, 3000, 8000, (0.05, 0.3), accel=1.4), 0.1, 0.35)
    return verb(r, x, 1.4, 0.4)


@sfx("forge")
def _(r):
    x = metal(r, 520, 1.2, 9) * 0.6
    x = mix_at(x, thump(r, 140, 60, 0.3), 0, 0.8)
    for k, m in enumerate([50, 57, 62]):
        x = mix_at(x, inst_voice(r, midi_hz(m), 1.4, 0.3, vowel="a", attack=0.3, release=1.0), 0.1)
    x = mix_at(x, sparkle(r, 1.2, 30, 2500, 8000, (0.08, 0.4)), 0.15, 0.35)
    return verb(r, x, 2.2, 0.4)


@sfx("fury")
def _(r):
    x = thump(r, 110, 50, 0.3) * 0.6
    x = mix_at(x, inst_voice(r, midi_hz(45), 0.25, 0.5, vowel="a", attack=0.02, release=0.3), 0)
    return mix_at(x, metal(r, 700, 0.4, 5) * 0.2, 0)


# ambience one-shots: the game scatters these round the listener now and then
for _i, _notes in enumerate([[86, 81], [88, 84, 81], [93, 89]]):
    @sfx(f"amb_chime_{_i}")
    def _(r, notes=_notes):
        x = np.zeros(int(3.0 * SR))
        for k, m in enumerate(notes):
            x = mix_at(x, glass(r, midi_hz(m), 0.8, 0.3, attack=0.4), 0.5 * k + r.uniform(0, 0.1))
        return verb(r, x, 3.5, 0.6)


@sfx("amb_wisp")
def _(r):
    x = sparkle(r, 1.4, 24, 3500, 8000, (0.1, 0.5), accel=0.8)
    n = int(1.6 * SR)
    t = secs(n)
    f = midi_hz(81) * (1 + 0.03 * np.sin(2 * np.pi * 1.4 * t))
    sing = np.sin(2 * np.pi * np.cumsum(f) / SR) * env_ar(n, 0.6, 0.9, 1.5) * 0.25
    return verb(r, mix_at(x, sing, 0), 3.0, 0.6)


@sfx("amb_whisper")
def _(r):
    n = int(2.2 * SR)
    w = spectral(noise(r, n), peaks([(800, 200, 1.0), (2400, 500, 0.6)], 0.02)) * np.abs(lfnoise(r, n, 9)) * env_ar(n, 0.6, 1.0, 1.5)
    x = mix_at(w * 0.6, inst_voice(r, midi_hz(62), 1.2, 0.2, vowel="u", attack=0.8, release=1.0), 0.2)
    return verb(r, x, 4.0, 0.65)


@sfx("amb_resonance")
def _(r):
    x = inst_bell(r, midi_hz(38), 4, 0.6, ring=5.0)
    x = mix_at(x, glass(r, midi_hz(74), 2.0, 0.15, attack=1.0), 0.3)
    return verb(r, x, 5.0, 0.6)


# puzzles: the four singing stones (D F A C, told apart by ear and by vowel),
# then what the others do when they are struck
for _i, (_note, _vowel) in enumerate([(50, "o"), (53, "u"), (57, "a"), (60, "e")]):
    @sfx(f"stone_sing_{_i}")
    def _(r, note=_note, vowel=_vowel):
        x = inst_voice(r, midi_hz(note), 0.45, 0.7, vowel=vowel, attack=0.03, release=0.5)
        x = mix_at(x, inst_bell(r, midi_hz(note + 12), 1, 0.7, ring=1.8), 0)
        x = mix_at(x, thump(r, 120, 60, 0.15) * 0.35, 0)
        return verb(r, x, 1.8, 0.3)


@sfx("bowl_light")
def _(r):
    x = whoosh(r, 0.55, 300, 1600, 700) * 0.8
    x = mix_at(x, clicks(r, 0.7, 26, 1200, 4200) * 0.3, 0.08)
    return verb(r, mix_at(x, thump(r, 90, 50, 0.25) * 0.5, 0), 1.2, 0.25)


@sfx("bowl_out")
def _(r):
    n = int(0.6 * SR)
    x = spectral(noise(r, n), bp(2600, 1.2)) * env_exp(n, 0.16) * 0.6
    return verb(r, mix_at(x, thump(r, 80, 45, 0.2) * 0.4, 0), 1.0, 0.25)


@sfx("mirror_turn")
def _(r):
    n = int(0.38 * SR)
    grind = spectral(noise(r, n), bp(420, 1.5)) * np.abs(lfnoise(r, n, 40)) * env_ar(n, 0.05, 0.1)
    x = mix_at(grind * 1.4, thump(r, 150, 70, 0.12) * 0.8, 0.33)
    return verb(r, mix_at(x, glass(r, midi_hz(81), 0.3, 0.16, attack=0.02), 0.34), 1.4, 0.3)


@sfx("puzzle_wrong")
def _(r):
    x = inst_voice(r, midi_hz(38), 0.9, 0.6, vowel="u", attack=0.05, release=1.0)
    x = mix_at(x, inst_voice(r, midi_hz(39), 0.9, 0.6, vowel="o", attack=0.05, release=1.0), 0.02)
    return verb(r, mix_at(x, thump(r, 70, 32, 0.5), 0), 2.2, 0.4)


@sfx("puzzle_solved")
def _(r):
    x = thump(r, 80, 40, 0.5) * 0.6
    for k, m in enumerate([50, 57, 62, 65, 69]):
        x = mix_at(x, inst_bell(r, midi_hz(m + 12), 1, 0.4, ring=2.4), 0.09 * k)
    for m in (50, 57, 65):
        x = mix_at(x, inst_voice(r, midi_hz(m), 1.4, 0.3, vowel="a", attack=0.25, release=1.2), 0.2)
    return verb(r, mix_at(x, sparkle(r, 1.4, 34, 2500, 8000, (0.08, 0.4)), 0.35, 0.3), 2.6, 0.4)


# --- loops: seamless, not trimmed. An altar's hum, faded in by distance.
LOOPS = {}


def loop(name):
    def deco(fn):
        LOOPS[name] = fn
        return fn
    return deco


@loop("loop_altar")
def _(r):
    seconds = 8.0
    n = int(seconds * SR)
    t = secs(n)
    out = np.zeros(n)
    # whole cycles per loop on every wobble, so the seam is invisible
    for m, a in [(50, 0.5), (57, 0.35), (62, 0.25), (69, 0.12), (74, 0.08)]:
        f = midi_hz(m)
        f = round(f * seconds) / seconds
        beat = 1 + 0.5 * np.sin(2 * np.pi * (r.integers(1, 4) / seconds) * t + r.uniform(0, 6))
        out += a * np.sin(2 * np.pi * f * t + r.uniform(0, 6)) * beat
        f2 = round(f * 1.004 * seconds) / seconds
        out += a * 0.5 * np.sin(2 * np.pi * f2 * t)
    air = spectral(noise(r, n), bp(3000, 3.0))
    air *= 0.5 + 0.5 * np.sin(2 * np.pi * 2 / seconds * t)
    out += air * 0.08
    for _ in range(14):   # glints, wrapped round the loop end
        s = r.integers(0, n)
        g = glass(r, midi_hz(r.choice([81, 86, 88, 93])), 0.4, 0.06, attack=0.2)
        idx = (s + np.arange(len(g))) % n
        np.add.at(out, idx, g)
    return normalize(spectral(out, hp(40, 2)), 0.85)


# --- the bosses' own moves (sim/boss_moves.h, sim/hazards.h): one timbre each.
# Crypt Lord: dry bone. Hollow King: bells, old iron, an empty choir.
# Drowned Wyrm: black water. Rot Mother: wet flesh and flies.
# Storm Crone: wind and spite. Elder Troll: stone, earth, splitting wood.


def swell_noise(r, dur, gain, peak=0.5):
    """Noise that rises to `peak` (0..1 of its length) and falls away again."""
    n = int(dur * SR)
    u = np.linspace(0, 1, n)
    e = np.where(u < peak, u / peak, (1 - u) / (1 - peak)) ** 1.6
    return spectral(noise(r, n + 2048), gain)[:n] * e


@sfx("lord_chant")
def _(r):
    x = growl(r, 58, 0.9, "u", glide=(0.9, 1.0, 0.8), voices=3, drive=1.6) * 0.7
    x = mix_at(x, clicks(r, 0.8, 26, 700, 2300, (0.004, 0.014)), 0.05, 0.8)
    return verb(r, x, 1.8, 0.35)


@sfx("lord_scythe")
def _(r):
    x = whoosh(r, 0.55, 260, 1500, 300, 1.6)
    x = mix_at(x, metal(r, 900, 0.6, 6) * 0.25, 0.22)
    return mix_at(x, thump(r, 90, 40, 0.3) * 0.7, 0.26)


@sfx("bone_burst")
def _(r):
    x = cracks(r, 0.35, 12, 1.8)
    x = mix_at(x, thump(r, 130, 48, 0.28), 0, 0.9)
    return mix_at(x, burst(r, 0.4, lp(700), 0.25), 0, 0.6)


@sfx("bone_break")
def _(r):
    x = cracks(r, 0.5, 26, 1.4)
    return mix_at(x, clicks(r, 0.7, 22, 900, 3200, (0.004, 0.02), 0.8), 0.08, 0.6)


@sfx("marrow_drink")
def _(r):
    n = int(0.9 * SR)
    x = reverse(burst(r, 0.9, bp(620, 2.0), 0.6))[:n]
    x = mix_at(x, growl(r, 74, 0.7, "o", glide=(1.2, 0.8), voices=2, drive=1.4) * 0.5, 0.15)
    x = mix_at(x, inst_voice(r, midi_hz(62), 0.5, 0.3, vowel="u", attack=0.2, release=0.5), 0.2)
    return verb(r, x, 1.4, 0.35)


@sfx("king_command")
def _(r):
    # one word nobody remembers, from a mouth that is not there
    x = np.zeros(int(1.4 * SR))
    for k, (vowel, f) in enumerate([("o", 82), ("a", 74), ("u", 62)]):
        x = mix_at(x, creature(r, f, 0.42, vowel, glide=(1.0, 0.94), rough=0.35, jitter=0.03, breath=0.5, attack=0.04), 0.27 * k, 0.8)
    x = mix_at(x, inst_voice(r, midi_hz(38), 0.9, 0.5, vowel="o", attack=0.1, release=0.6), 0.05)
    return verb(r, x, 3.0, 0.5)


@sfx("king_toll")
def _(r):
    x = inst_bell(r, midi_hz(38), 2.2, 1.0, ring=3.0)
    x = mix_at(x, inst_bell(r, midi_hz(45), 1.6, 0.4, ring=2.0), 0.01)
    x = mix_at(x, thump(r, 80, 36, 0.5) * 0.8, 0)
    return verb(r, x, 2.6, 0.4)


@sfx("blade_hang")
def _(r):
    x = np.zeros(int(1.2 * SR))
    for k in range(5):
        x = mix_at(x, metal(r, 1100 + 170 * k, 0.8, 6) * 0.35, 0.11 * k)
    return verb(r, mix_at(x, reverse(sparkle(r, 0.5, 12, 3000, 8000, (0.05, 0.2))), 0, 0.3), 1.6, 0.4)


@sfx("blade_loose")
def _(r):
    x = whoosh(r, 0.4, 700, 3600, 1300, 2.5)
    return mix_at(x, metal(r, 1700, 0.35, 5) * 0.4, 0.0)


@sfx("court_charge")
def _(r):
    x = whoosh(r, 0.7, 180, 900, 240, 1.4)
    x = mix_at(x, inst_voice(r, midi_hz(57), 0.35, 0.5, vowel="a", attack=0.1, release=0.4), 0.05)
    for k in range(5):
        x = mix_at(x, thump(r, 120, 60, 0.1) * 0.5, 0.05 + 0.09 * k)      # hooves of nothing
    return verb(r, x, 1.8, 0.45)


@sfx("unseen_step")
def _(r):
    x = reverse(burst(r, 0.45, bp(500, 1.2), 0.4))
    x = mix_at(x, thump(r, 70, 34, 0.4), 0.42, 0.8)
    return verb(r, mix_at(x, metal(r, 800, 0.5, 5) * 0.25, 0.42), 1.4, 0.35)


@sfx("wyrm_tide")
def _(r):
    x = swell_noise(r, 1.9, lambda f: lp(900, 2)(f) + 0.25 * bp(2600, 1.0)(f), 0.35)
    x = mix_at(x, spectral(bubbles(r, 1.4, 90, 90, 420), lp(1300)) * 0.5, 0.2)
    return mix_at(x, thump(r, 60, 30, 0.9) * 0.6, 0.1)


@sfx("wyrm_jet")
def _(r):
    n = int(1.35 * SR)
    spray = spectral(noise(r, n + 2048), lambda f: bp(1500, 0.9)(f) + 0.5 * bp(4200, 1.2)(f))[:n] * (0.8 + 0.2 * lfnoise(r, n, 30))
    x = spray * env_ar(n, 0.05, 0.25, 1.2)
    x = mix_at(x, growl(r, 44, 1.2, "o", glide=(1.0, 1.1, 0.9), voices=2, drive=1.8) * 0.5, 0.02)
    return verb(r, x, 1.2, 0.2)


@sfx("wyrm_coil")
def _(r):
    n = int(1.5 * SR)
    drag = spectral(noise(r, n + 2048), lp(620, 2))[:n] * (0.4 + 0.6 * np.linspace(0, 1, n)) * (0.6 + 0.4 * lfnoise(r, n, 11))
    x = drag + clicks(r, 1.5, 150, 1800, 5200, (0.002, 0.007), 0.6) * 0.35
    x = mix_at(x, thump(r, 110, 38, 0.4), 1.38, 1.2)
    return mix_at(x, cracks(r, 0.2, 5), 1.38, 0.5)


@sfx("wyrm_maelstrom")
def _(r):
    n = int(2.0 * SR)
    x = swell_noise(r, 2.0, lp(480, 2), 0.7) * (0.6 + 0.4 * np.sin(2 * np.pi * 3.1 * secs(n)))
    return mix_at(x, spectral(bubbles(r, 1.9, 120, 60, 300, (0.02, 0.08)), lp(900)) * 0.6, 0.05)


@sfx("wyrm_geyser")
def _(r):
    x = thump(r, 95, 32, 0.6)
    x = mix_at(x, swell_noise(r, 1.0, lambda f: lp(1600)(f) + 0.3 * hp(3000)(f), 0.15), 0, 1.0)
    return mix_at(x, clicks(r, 0.9, 40, 700, 2400, (0.004, 0.02), 0.6), 0.25, 0.3)      # it rains back down


@sfx("mother_heave")
def _(r):
    x = growl(r, 66, 0.9, "o", glide=(0.8, 1.2, 0.7), voices=3, jitter=0.3, drive=2.4) * 0.8
    x = mix_at(x, squelch(r, 0.5, 700, 160), 0.1, 0.7)
    return mix_at(x, spectral(bubbles(r, 0.8, 110, 120, 600), lp(1500)), 0.05, 0.4)


@sfx("mother_spew")
def _(r):
    x = squelch(r, 0.8, 1300, 240)
    x = mix_at(x, growl(r, 88, 0.7, "a", glide=(1.1, 0.7), voices=3, drive=2.6) * 0.6, 0)
    return mix_at(x, burst(r, 0.9, bp(1100, 0.8), 0.6), 0.05, 0.5)


@sfx("mother_sac")
def _(r):
    x = squelch(r, 0.4, 600, 170)
    return mix_at(x, squelch(r, 0.35, 900, 260), 0.16, 0.7)


@sfx("mother_hatch")
def _(r):
    x = squelch(r, 0.5, 1800, 300)
    x = mix_at(x, clicks(r, 0.3, 18, 1200, 4200, (0.002, 0.008)), 0, 0.5)
    return mix_at(x, creature(r, 210, 0.5, "a", glide=(1.3, 0.8), rough=0.9, breath=0.4), 0.12, 0.6)


@sfx("mother_spores")
def _(r):
    x = burst(r, 0.7, bp(700, 0.8), 0.5)
    return mix_at(x, clicks(r, 0.7, 60, 3000, 8000, (0.001, 0.004), 1.3), 0.02, 0.3)


@sfx("mother_flies")
def _(r):
    n = int(1.6 * SR)
    x = np.zeros(n)
    for _ in range(9):
        f = r.uniform(150, 260) * (1 + 0.12 * lfnoise(r, n, 6))
        x += read_table(saw_table(320, 1.2), np.cumsum(f) / SR) * np.abs(lfnoise(r, n, 3))
    return spectral(x, bp(900, 0.7)) * env_ar(n, 0.3, 0.6)


@sfx("mother_cord")
def _(r):
    x = whoosh(r, 0.3, 300, 1200, 500, 2.0)
    x = mix_at(x, squelch(r, 0.35, 1100, 200), 0.22, 1.0)
    return mix_at(x, thump(r, 100, 60, 0.15), 0.24, 0.6)


@sfx("cord_tear")
def _(r):
    x = clicks(r, 0.25, 30, 900, 3500, (0.002, 0.008), 1.6)
    x = mix_at(x, squelch(r, 0.4, 1500, 300), 0.05, 0.9)
    return mix_at(x, thump(r, 180, 70, 0.12), 0, 0.7)


@sfx("crone_cackle")
def _(r):
    x = np.zeros(int(1.2 * SR))
    for k in range(6):
        x = mix_at(x, creature(r, 330 - 26 * k, 0.16, "a", glide=(1.25, 0.85), rough=0.7, jitter=0.08, breath=0.5, attack=0.01), 0.125 * k + r.uniform(0, 0.02), 0.9 - 0.09 * k)
    return verb(r, x, 1.8, 0.4)


@sfx("crone_curse")
def _(r):
    n = int(1.1 * SR)
    w = spectral(noise(r, n), peaks([(900, 250, 1.0), (2600, 500, 0.7)], 0.02)) * np.abs(lfnoise(r, n, 13)) * env_ar(n, 0.2, 0.5, 1.4)
    x = mix_at(w, creature(r, 190, 0.8, "u", glide=(0.9, 1.1, 0.8), rough=0.6, breath=0.6) * 0.5, 0.05)
    return verb(r, x, 2.0, 0.45)


@sfx("hex_stone")
def _(r):
    x = burst(r, 0.6, lp(500), 0.45)
    x = mix_at(x, clicks(r, 0.5, 14, 300, 1200, (0.008, 0.03)), 0, 0.6)
    n = int(1.4 * SR)
    t = secs(n)
    hum = (np.sin(2 * np.pi * 61 * t) + 0.6 * np.sin(2 * np.pi * 91.5 * t)) * (0.7 + 0.3 * np.sin(2 * np.pi * 9 * t)) * env_ar(n, 0.3, 0.7)
    return verb(r, mix_at(x, hum * 0.5, 0.1), 1.6, 0.3)


@sfx("crone_gale")
def _(r):
    x = whoosh(r, 0.9, 220, 1300, 260, 1.1)
    return mix_at(x, whoosh(r, 0.7, 700, 2400, 600, 4.0), 0.05, 0.4)


@sfx("crone_whirl")
def _(r):
    n = int(1.6 * SR)
    t = secs(n)
    x = stft_filter(noise(r, n), lambda u, f: bp(520 * (1 + 0.45 * np.sin(2 * np.pi * 1.9 * u)), 3.0)(f)) * env_ar(n, 0.4, 0.7)
    return x * (0.8 + 0.2 * np.sin(2 * np.pi * 7 * t))


@sfx("troll_heave")
def _(r):
    x = growl(r, 48, 0.9, "o", glide=(0.85, 1.1, 0.9), voices=3, drive=2.6)
    return mix_at(x, burst(r, 0.7, lp(300), 0.6), 0.1, 0.4)


@sfx("troll_charge")
def _(r):
    x = growl(r, 56, 1.4, "a", glide=(0.8, 1.25, 1.0), voices=4, rough=1.1, drive=3.0)
    for k in range(5):
        x = mix_at(x, thump(r, 85, 36, 0.22), 0.1 + 0.25 * k, 0.8)
    return verb(r, x, 1.2, 0.2)


@sfx("troll_quake")
def _(r):
    x = thump(r, 75, 26, 1.0, 9)
    x = mix_at(x, burst(r, 1.1, lp(260), 0.8), 0, 1.0)
    return mix_at(x, clicks(r, 1.1, 40, 180, 900, (0.01, 0.04), 1.3), 0.03, 0.5)


@sfx("rock_crash")
def _(r):
    x = thump(r, 105, 34, 0.5)
    x = mix_at(x, burst(r, 0.7, lp(1400), 0.35), 0, 0.9)
    x = mix_at(x, clicks(r, 0.9, 34, 250, 1500, (0.008, 0.035), 1.4), 0.03, 0.7)
    return mix_at(x, cracks(r, 0.2, 6), 0, 0.4)


@sfx("root_burst")
def _(r):
    x = burst(r, 0.6, lp(800), 0.35)
    x = mix_at(x, cracks(r, 0.5, 14, 1.2), 0, 0.6)
    for k in range(4):
        x = mix_at(x, thump(r, 120, 55, 0.14), 0.05 * k, 0.6)
    return x


@sfx("bark_grow")
def _(r):
    n = int(1.4 * SR)
    f = 95 * (1 + 0.5 * np.abs(lfnoise(r, n, 8)))
    creak = read_table(saw_table(160, 1.0), np.cumsum(f) / SR) * (np.abs(lfnoise(r, n, 24)) ** 1.5)
    x = spectral(creak, lambda q: bp(480, 1.5)(q) + 0.5 * bp(1500, 2.0)(q)) * env_ar(n, 0.2, 0.5)
    return mix_at(x, cracks(r, 1.2, 12, 0.7), 0.1, 0.35)


@sfx("bark_break")
def _(r):
    x = cracks(r, 0.5, 30, 1.7)
    x = mix_at(x, thump(r, 120, 40, 0.45), 0, 1.0)
    return mix_at(x, clicks(r, 1.0, 44, 260, 1300, (0.008, 0.03), 1.2), 0.08, 0.7)


# ---------------------------------------------------------------- ambience
# Beds: long stereo loops of a place (assets/audio/ambience/<name>.ogg), seamless
# because everything in them is circular over the loop. The game blends them by
# where the mage is and the time of day.
# Critters: short mono one-shots (in SFX, amb_*: crows, owls, branches, creaks) that the game drops at
# random spots around the listener, so the woods never repeat the same way.

AMB_SECONDS = 64.0
AMB = {}


def amb(name):
    def deco(fn):
        AMB[name] = fn
        return fn
    return deco


def circ_lfo(n, cycles, phase=0.0):
    """Slow sine that fits a whole number of times into the loop."""
    return np.sin(2 * np.pi * cycles * np.arange(n) / n + phase)


def circ_noise_env(r, n, rate):
    """Smooth random envelope 0..1 that loops: lowpassed circular noise."""
    x = spectral(r.uniform(-1, 1, n), lp(rate, 2))
    x -= x.min()
    return x / (x.max() + 1e-9)


def place(out, x, at, pan=0.0):
    """Adds a mono event into a stereo loop, wrapping round the end."""
    n = out.shape[0]
    idx = (int(at * SR) + np.arange(len(x))) % n
    np.add.at(out[:, 0], idx, x * np.sqrt((1 - pan) / 2) * np.sqrt(2))
    np.add.at(out[:, 1], idx, x * np.sqrt((1 + pan) / 2) * np.sqrt(2))


def wind_layer(r, n, centre, q, gust_rate, depth):
    """Wind: band noise whose centre and level breathe with the gusts."""
    g = circ_noise_env(r, n, gust_rate)
    base = spectral(r.uniform(-1, 1, (n, 2)), bp(centre, q))
    bright = spectral(r.uniform(-1, 1, (n, 2)), bp(centre * 2.2, q))
    lvl = (1 - depth) + depth * g
    return base * lvl[:, None] + bright * (g ** 2)[:, None] * 0.6


def leaves_layer(r, n, density):
    """Leaf hiss: high grainy noise that swells with the wind."""
    g = circ_noise_env(r, n, 0.12) ** 1.5
    grains = r.uniform(-1, 1, (n, 2)) * (r.random((n, 2)) < density)
    hiss = spectral(grains, bp(4200, 0.9)) + spectral(r.uniform(-1, 1, (n, 2)), bp(6500, 1.2)) * 0.3
    return hiss * g[:, None]


def cricket(r, dur):
    n = int(dur * SR)
    f = r.uniform(4200, 5200)
    t = secs(n)
    rate = r.uniform(22, 32)            # pulses per second within a chirp
    pulses = (np.sin(2 * np.pi * rate * t) > 0.3).astype(float)
    chirp_len, gap = r.integers(3, 6) / rate, r.uniform(0.25, 0.6)
    gate = ((t % (chirp_len + gap)) < chirp_len).astype(float)
    tone = np.sin(2 * np.pi * f * t) + 0.3 * np.sin(4 * np.pi * f * t)
    return spectral(tone * pulses * gate, lp(9000, 1)) * env_ar(n, 0.5, 0.5)


@amb("forest_deep")
def _(r, n):
    """The old black woods where nothing sings: wind high up, the dark below."""
    out = wind_layer(r, n, 260, 1.2, 0.05, 0.85) * 0.45
    out += leaves_layer(r, n, 0.03) * 0.15
    hum = spectral(r.uniform(-1, 1, (n, 2)), bp(70, 1.5)) * (0.7 + 0.3 * circ_lfo(n, 5))[:, None] * 0.12
    return out + hum


@amb("forest_night")
def _(r, n):
    out = wind_layer(r, n, 300, 1.3, 0.06, 0.8) * 0.35
    out += leaves_layer(r, n, 0.05) * 0.2
    for _ in range(9):                             # a few crickets, each its own rhythm and spot
        x = cricket(r, r.uniform(6, 14)) * r.uniform(0.008, 0.02)
        place(out, x, r.uniform(0, AMB_SECONDS), r.uniform(-0.8, 0.8))
    hum = spectral(r.uniform(-1, 1, (n, 2)), bp(90, 1.5)) * 0.08      # the dark itself
    return out + hum


@amb("mountain")
def _(r, n):
    out = wind_layer(r, n, 520, 1.6, 0.1, 0.85) * 0.55
    # the wind whistles over ridges: narrow, wandering resonances
    for k in range(3):
        g = circ_noise_env(r, n, 0.07)
        f0 = r.uniform(600, 1100)
        tone = spectral(r.uniform(-1, 1, n), bp(f0, 14))
        place(out, tone * g ** 3 * 0.5, 0, r.uniform(-0.6, 0.6))
    rumble = spectral(r.uniform(-1, 1, (n, 2)), lp(120, 2)) * 0.25
    return out + rumble


@amb("cave")
def _(r, n):
    air = spectral(r.uniform(-1, 1, (n, 2)), bp(140, 1.0)) * 0.3
    moan = spectral(r.uniform(-1, 1, n), bp(220, 6)) * circ_noise_env(r, n, 0.05) ** 2 * 0.25
    out = air.copy()
    place(out, moan, 0, 0.0)
    ir = make_ir(r, 4.0, dark=0.7)
    dry = np.zeros((n, 2))
    for _ in range(int(AMB_SECONDS * 0.7)):
        m = int(0.25 * SR)
        f = r.uniform(900, 2400)
        fr = f * (1 + 0.8 * np.exp(-secs(m) * 40))
        drip = np.sin(2 * np.pi * np.cumsum(fr) / SR) * env_exp(m, 0.1)
        place(dry, drip * r.uniform(0.04, 0.12), r.uniform(0, AMB_SECONDS), r.uniform(-0.9, 0.9))
    for _ in range(4):                             # stones settling somewhere far off
        place(dry, clicks(r, 0.6, 12, 300, 1500, (0.01, 0.04), accel=1.5) * 0.05, r.uniform(0, AMB_SECONDS), r.uniform(-1, 1))
    wet = np.fft.irfft(np.fft.rfft(dry, axis=0) * np.fft.rfft(ir, n=n, axis=0), n=n, axis=0)
    return out + dry * 0.5 + wet * 1.2


@amb("corrupted")
def _(r, n):
    """Blighted and hexed land: a low throb and something breathing."""
    throb = spectral(r.uniform(-1, 1, (n, 2)), bp(70, 3)) * (0.6 + 0.4 * circ_lfo(n, 40))[:, None] * 0.35
    out = throb + wind_layer(r, n, 250, 1.5, 0.05, 0.7) * 0.2
    breath = spectral(r.uniform(-1, 1, n), peaks(VOWELS["o"], 0.0)) * (circ_lfo(n, 12) * 0.5 + 0.5) ** 3 * 0.12
    place(out, breath, 0, 0.3)
    return out


def render_ambience_bed(name):
    r = rng_for("amb-" + name)
    n = int(AMB_SECONDS * SR)
    x = AMB[name](r, n)
    x = spectral(x, hp(25, 2))
    return normalize(x, 0.5)


# --- critters: one-shots placed around the listener


for i in range(2):
    @sfx(f"amb_crow_{i}")
    def _(r):
        x = np.zeros(int(1.8 * SR))
        t0 = 0.0
        for k in range(r.integers(2, 4)):
            caw = creature(r, r.uniform(480, 620), r.uniform(0.28, 0.4), [(1300, 250, 1), (2300, 300, 0.7), (3400, 400, 0.3)],
                           glide=(0.95, 1.1, 0.8), rough=0.9, jitter=0.1, breath=0.35, attack=0.01, tilt=0.7)
            x = mix_at(x, caw, t0)
            t0 += r.uniform(0.45, 0.65)
        return verb(r, x, 2.0, 0.35)

for i in range(2):
    @sfx(f"amb_owl_{i}")
    def _(r):
        def hoot(f, dur, trem=0.0):
            n = int(dur * SR)
            t = secs(n)
            fr = f * (1 + 0.06 * np.sin(np.pi * np.linspace(0, 1, n))) * (1 + trem * np.sin(2 * np.pi * 18 * t))
            tone = np.sin(2 * np.pi * np.cumsum(fr) / SR)
            breath = spectral(noise(r, n), bp(f, 3)) * 0.15
            return (tone + breath) * env_ar(n, 0.06, dur * 0.5, 1.5)
        f = r.uniform(380, 440)
        x = hoot(f, 0.55)
        x = mix_at(x, hoot(f * 0.95, 0.14), 1.4, 0.6)
        x = mix_at(x, hoot(f * 0.95, 0.14), 1.65, 0.6)
        x = mix_at(x, hoot(f * 1.02, 1.1, 0.02), 1.95)
        return verb(r, x, 2.5, 0.45)

for i in range(3):
    @sfx(f"amb_branch_{i}")
    def _(r):
        snap = clicks(r, 0.08, r.integers(6, 14), 1500, 5000, (0.003, 0.012), accel=0.7)
        x = mix_at(snap, thump(r, 220, 120, 0.1) * 0.4, 0)
        x = mix_at(x, clicks(r, 0.4, 8, 800, 3000, (0.004, 0.015)) * 0.3, 0.06)
        return verb(r, x, 1.2, 0.3)

for i in range(2):
    @sfx(f"amb_creak_{i}")
    def _(r):
        dur = r.uniform(1.2, 2.2)
        n = int(dur * SR)
        rate = 45 + 30 * lfnoise(r, n, 2.5)          # stick-slip: a slow, uneven train of ticks
        ph = np.cumsum(rate) / SR
        ticks = np.diff(np.floor(ph), prepend=0.0) * r.uniform(0.6, 1.0, n)
        wood = spectral(np.concatenate([ticks, np.zeros(2048)]), peaks([(310, 60, 1.0), (870, 120, 0.6), (1900, 250, 0.2)], 0.0))[:n]
        return verb(r, wood * env_ar(n, 0.3, 0.5), 1.0, 0.3)

for i in range(2):
    @sfx(f"amb_rustle_{i}")
    def _(r):
        dur = r.uniform(0.8, 1.6)
        n = int(dur * SR)
        dens = 0.02 + 0.2 * np.clip(lfnoise(r, n, 6), 0, 1)
        grains = noise(r, n) * (r.random(n) < dens)
        return spectral(np.concatenate([grains, np.zeros(1024)]), bp(3800, 0.8))[:n] * env_ar(n, 0.1, 0.4)

@sfx("amb_wolf_howl")
def _(r):
    x = creature(r, 380, 3.2, "u", glide=(0.85, 1.25, 1.3, 1.1, 0.85), rough=0.08, jitter=0.015, breath=0.05,
                 attack=0.4, tilt=1.6)
    x = spectral(np.concatenate([x, np.zeros(2048)]), lp(1800, 2))       # far away: the top is gone
    return verb(r, x, 3.5, 0.7)


# --- the forest's malice (sim/dread.h): wood that moves, and what comes for you


def groan(r, dur, f0, f1, q=9.0, shake=6.5):
    """Old wood under load: a narrow falling band that sticks and slips."""
    n = int(dur * SR)
    x = stft_filter(noise(r, n), lambda t, f: bp(f0 * (f1 / f0) ** min(t / dur, 1.0), q)(f) + 0.35 * bp(2.4 * f0, q)(f))
    slip = np.abs(np.sin(np.pi * np.cumsum(shake * (1 + 0.6 * lfnoise(r, n, 3))) / SR)) ** 2
    return x * (0.25 + 0.75 * slip) * env_ar(n, 0.12 * dur, 0.5 * dur, 1.2)


@sfx("dread_notice")
def _(r):
    # the wood draws a breath, and holds it
    x = reverse(whoosh(r, 1.8, 240, 700, 300, q=1.2)) * 0.8
    x = mix_at(x, thump(r, 52, 34, 1.2, 5) * 0.8, 1.6)
    x = mix_at(x, groan(r, 1.6, 190, 120) * 0.7, 1.5)
    return verb(r, x, 2.8, 0.45)


@sfx("dread_heart")
def _(r):
    x = thump(r, 62, 36, 0.32, 10)
    return mix_at(x, thump(r, 54, 32, 0.36, 9) * 0.7, 0.24)


@sfx("dread_howl")
def _(r):
    # the same throat as the far wolf, but three of them, and near
    x = np.zeros(1)
    for k, (at, f) in enumerate([(0.0, 300), (0.7, 355), (1.3, 255)]):
        voice = creature(r, f, 2.6, "u", glide=(0.8, 1.2, 1.28, 1.1, 0.75), rough=0.35, jitter=0.03, breath=0.12, attack=0.25, tilt=1.2)
        x = mix_at(x, voice * (1.0 - 0.15 * k), at)
    return verb(r, spectral(np.concatenate([x, np.zeros(2048)]), lp(3200, 2)), 2.6, 0.45)


for _i in range(2):
    @sfx(f"still_step_{_i}")
    def _(r):
        # one stride of a tree: the joint creaks, then the root foot comes down in the leaves
        x = groan(r, 0.55, r.uniform(330, 420), r.uniform(210, 260), 11.0, 11.0) * 0.9
        x = mix_at(x, thump(r, 88, 44, 0.3, 12) * 0.8, 0.42)
        x = mix_at(x, cracks(r, 0.25, 5) * 0.35, 0.40)
        return mix_at(x, burst(r, 0.3, lp(2600), 0.2) * 0.3, 0.44)


@sfx("still_wake")
def _(r):
    x = groan(r, 1.3, 150, 330, 8.0, 9.0)
    x = mix_at(x, cracks(r, 1.1, 20, 0.7) * 0.7, 0.1)
    return verb(r, x, 1.6, 0.25)


@sfx("still_attack")
def _(r):
    # bark tearing into something like a voice, then the arm through the air
    x = growl(r, 96, 0.9, "a", glide=(0.7, 1.35, 1.0), voices=3, rough=1.3, jitter=0.25, drive=3.0) * 0.8
    x = mix_at(x, groan(r, 0.8, 260, 520, 7.0, 15.0) * 0.9, 0.0)
    x = mix_at(x, whoosh(r, 0.4, 300, 1500, 500, q=1.0) * 0.8, 0.62)
    return verb(r, x, 1.4, 0.22)


@sfx("still_death")
def _(r):
    x = growl(r, 74, 1.3, "o", glide=(1.2, 0.9, 0.45), voices=3, rough=1.2, jitter=0.2, drive=2.6) * 0.7
    x = mix_at(x, cracks(r, 1.2, 34, 1.4), 0.1, 0.8)
    x = mix_at(x, thump(r, 70, 30, 0.9, 7), 1.15, 1.1)
    x = mix_at(x, clicks(r, 0.9, 50, 260, 1500, (0.008, 0.03), 1.2) * 0.6, 1.2)
    return verb(r, x, 1.8, 0.25)


def render_sfx(name):
    x = SFX[name](rng_for("sfx-" + name))
    x = np.concatenate([x, np.zeros(int(0.05 * SR))])
    x = spectral(x, hp(35, 2))
    return trim_tail(normalize(x, 0.9))

# ---------------------------------------------------------------- output


def write_wav(path, x, channels):
    x = np.clip(x, -1, 1)
    pcm = (x * 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def write_music(path_noext, x):
    wav = path_noext + ".wav"
    write_wav(wav, x, 2)
    ff = shutil.which("ffmpeg")
    if not ff:
        return wav
    ogg = path_noext + ".ogg"
    subprocess.run([ff, "-y", "-loglevel", "error", "-i", wav, "-c:a", "libvorbis", "-q:a", "5", ogg], check=True)
    os.remove(wav)
    return ogg


def write_midi(path, song):
    """Type-1 .mid: one track per part, drums on channel 10."""
    tpq = 480

    def vlq(v):
        out = [v & 0x7F]
        v >>= 7
        while v:
            out.append((v & 0x7F) | 0x80)
            v >>= 7
        return bytes(reversed(out))

    def track(events):
        events.sort(key=lambda e: (e[0], e[1]))
        data, now = b"", 0
        for tick, _, msg in events:
            data += vlq(tick - now) + msg
            now = tick
        data += vlq(0) + b"\xff\x2f\x00"
        return b"MTrk" + struct.pack(">I", len(data)) + data

    tempo = int(60_000_000 / BPM)
    tracks = [track([(0, 0, b"\xff\x51\x03" + tempo.to_bytes(3, "big")),
                     (0, 0, b"\xff\x58\x04\x04\x02\x18\x08")])]
    chan = 0
    for part in song.parts:
        notes = [nt for nt in song.notes if nt[0] == part]
        drum = notes and notes[0][1] in ("drum", "rattle")
        ch = 9 if drum else chan
        if not drum:
            chan = chan + 1 if chan + 1 != 9 else 10
        ev = [(0, 0, b"\xff\x03" + vlq(len(part)) + part.encode())]
        if not drum:
            ev.append((0, 0, bytes([0xC0 | ch, GM.get(notes[0][1], 0)])))
        for _, inst, beat, dur, m, vel, opts in notes:
            key = GM_DRUM.get(opts.get("kind", inst), 38) if drum else m
            v = max(1, min(127, int(vel * 110)))
            on, off = int(beat * tpq), int((beat + dur) * tpq)
            ev.append((on, 1, bytes([0x90 | ch, key, v])))
            ev.append((off, 0, bytes([0x80 | ch, key, 0])))
        tracks.append(track(ev))
    with open(path, "wb") as f:
        f.write(b"MThd" + struct.pack(">IHHH", 6, 1, len(tracks), tpq) + b"".join(tracks))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--only", choices=["music", "sfx", "midi", "ambience"])
    ap.add_argument("--name", help="make just this one (song or effect name)")
    ap.add_argument("--out", default=ROOT)
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if a.list:
        print("music:", " ".join(SONGS))
        print("sfx:  ", " ".join(SFX))
        print("ambience:", " ".join(AMB))
        print("loops:", " ".join(LOOPS))
        return
    for sub in ("music", "sfx", "midi", "ambience"):
        os.makedirs(os.path.join(a.out, sub), exist_ok=True)
    if a.only in (None, "midi"):
        for name, make in SONGS.items():
            if not a.name or a.name == name:
                write_midi(os.path.join(a.out, "midi", name + ".mid"), make())
    if a.only in (None, "sfx"):
        for name in SFX:
            if not a.name or a.name == name:
                write_wav(os.path.join(a.out, "sfx", name + ".wav"), render_sfx(name), 1)
                print("sfx  ", name)
        for name, make in LOOPS.items():
            if not a.name or a.name == name:
                write_wav(os.path.join(a.out, "sfx", name + ".wav"), make(rng_for("loop-" + name)), 1)
                print("loop ", name)
    if a.only in (None, "ambience"):
        for name in AMB:
            if not a.name or a.name == name:
                path = write_music(os.path.join(a.out, "ambience", name), render_ambience_bed(name))
                print("amb  ", os.path.basename(path))
    if a.only in (None, "music"):
        for name, make in SONGS.items():
            if not a.name or a.name == name:
                path = write_music(os.path.join(a.out, "music", name), render_song(make()))
                print("music", os.path.basename(path))


if __name__ == "__main__":
    main()
