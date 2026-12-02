#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The analog-imperfection listening test (2 Dec 2026): four files, each A B A C (or A B A B), 4 s a section,
every section at A's loudness so only the sound differs. Needs build/abphrase (make build/abphrase)."""
import numpy as np, subprocess, wave
sr = 48000
def ph(asym, thump, noise, reso, env, dec, c0, c1):
    out = subprocess.run(['build/abphrase', *map(str, (asym, thump, noise, reso, env, dec, c0, c1))], capture_output=True).stdout
    return np.frombuffer(out, dtype=np.float32).astype(float)
gap = np.zeros(int(0.4 * sr))
rms = lambda p: np.sqrt((p ** 2).mean())
def wav(name, parts):
    parts = [p * rms(parts[0]) / rms(p) for p in parts]
    x = np.concatenate(sum([[p, gap] for p in parts], [])[:-1])
    x = x / np.abs(x).max() * 10 ** (-1 / 20)
    w = wave.open('build/' + name, 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
    w.writeframes((x * 32767).astype('<i2').tobytes()); w.close()
s = dict(reso=.75, env=.5, dec=.6, c0=.25, c1=.5); A = ph(0, 0, 0, **s)
wav('acid1_ab_1_mismatch.wav', [A, ph(.015, 0, 0, **s), A, ph(.06, 0, 0, **s)])
s = dict(reso=.6, env=.7, dec=.6, c0=.25, c1=.5); A = ph(0, 0, 0, **s)
wav('acid1_ab_2_thump.wav', [A, ph(0, .5, 0, **s), A, ph(0, 2., 0, **s)])
s = dict(reso=.98, env=.8, dec=.7, c0=.2, c1=.5); A = ph(0, 0, 0, **s)
wav('acid1_ab_3_noise.wav', [A, ph(0, 0, .003, **s), A, ph(0, 0, .03, **s)])
s = dict(reso=.97, env=.52, dec=.75, c0=.477, c1=.477); A = ph(0, 0, 0, **s); B = ph(.015, .5, .003, **s)
wav('acid1_ab_4_all_on_the_approved_sound.wav', [A, B, A, B])
