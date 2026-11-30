#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 S. Rae
# SPDX-License-Identifier: Apache-2.0
"""Writes main/demos.c: the built-in demo pieces (step 12), as timed MIDI events.
Run from the project folder:  python tools/make_demos.py
The pieces: three from before 1929 (free to use) and three originals written for this synth (step 12);
from step 18, four more that use two parts at once (step 17) and LFO 2 and the mod matrix (step 18)."""
import os

NOTES = {'C': 0, 'D': 2, 'E': 4, 'F': 5, 'G': 7, 'A': 9, 'B': 11}
def n(name):
    """'C4' -> 60, 'F#2', 'Bb3'"""
    base = NOTES[name[0]]
    i = 1
    while i < len(name) and name[i] in '#b':
        base += 1 if name[i] == '#' else -1
        i += 1
    return base + 12 * (int(name[i:]) + 1)

MODES = {'single': 0, 'split': 1, 'layer': 2}

class Piece:
    def __init__(self, title, by, slot, sets=(), bpm=120, mode='single', split='C4', b=-1, b_sets=(),
                 oct_a=0, oct_b=0, balance=0):
        self.title, self.by, self.slot, self.sets = title, by, slot, list(sets)
        # two parts (step 17): Part A plays from the split point up (or everything in Single and Layer),
        # Part B below it (or everything in Layer), with the arpeggiator if its settings turn it on
        self.mode, self.split, self.b, self.b_sets = MODES[mode], n(split), b, list(b_sets)
        self.oct_a, self.oct_b, self.balance = oct_a, oct_b, balance
        self.tempo = [(0.0, bpm)]       # (beat, bpm)
        self.ev = []                    # (beat, order, status, d1, d2)
        self.k = 0
    def bpm(self, beat, bpm): self.tempo.append((beat, bpm))
    def _add(self, beat, s, a, b):
        self.ev.append((beat, self.k, s, a, b)); self.k += 1
    def note(self, beat, name, length, vel=90, gate=0.92):
        m = n(name) if isinstance(name, str) else name
        self._add(beat, 0x90, m, vel)
        self._add(beat + length * gate, 0x80, m, 0)
    def chord(self, beat, names, length, vel=85, gate=0.95):
        for x in names: self.note(beat, x, length, vel, gate)
    def cc(self, beat, c, v): self._add(beat, 0xB0, c, v)
    def pedal(self, beat, down): self._add(beat, 0xB0, 64, 127 if down else 0)
    def ms(self, beat):
        t, last_b, last_bpm = 0.0, 0.0, self.tempo[0][1]
        for b, bpm in sorted(self.tempo)[1:]:
            if b >= beat: break
            t += (b - last_b) * 60000.0 / last_bpm
            last_b, last_bpm = b, bpm
        return t + (beat - last_b) * 60000.0 / last_bpm
    def events(self):
        out = []
        for beat, k, s, a, b in self.ev:
            off = s == 0x80
            out.append((round(self.ms(beat)), 0 if off else 1, k, s, a, b))
        out.sort()                                  # at the same moment: offs first
        return [(t, s, a, b) for t, _, _, s, a, b in out]

pieces = []

# ---------------------------------------------------------------- Bach: Prelude in C major, BWV 846 (1722)
p = Piece("Prelude in C", "J. S. Bach, 1722", 18, [], bpm=66)        # 19 Glass Bells
bars = ["C4 E4 G4 C5 E5", "C4 D4 A4 D5 F5", "B3 D4 G4 D5 F5", "C4 E4 G4 C5 E5",
        "C4 E4 A4 E5 A5", "C4 D4 F#4 A4 D5", "B3 D4 G4 D5 G5", "B3 C4 E4 G4 C5",
        "A3 C4 E4 G4 C5", "D3 A3 D4 F#4 C5", "G3 B3 D4 G4 B4", "G3 Bb3 E4 G4 C#5",
        "F3 A3 D4 A4 D5", "F3 Ab3 D4 F4 B4", "E3 G3 C4 G4 C5", "E3 F3 A3 C4 F4",
        "D3 F3 A3 C4 F4", "G2 D3 G3 B3 F4", "C3 E3 G3 C4 E4", "C3 G3 Bb3 C4 E4",
        "F2 F3 A3 C4 E4", "F#2 C3 A3 C4 Eb4", "Ab2 F3 B3 C4 D4", "G2 F3 G3 B3 D4",
        "G2 E3 G3 C4 E4", "G2 D3 G3 C4 F4", "G2 D3 G3 B3 F4", "G2 Eb3 A3 C4 F#4",
        "G2 E3 G3 C4 G4", "G2 D3 G3 C4 F4", "G2 D3 G3 B3 F4", "C2 C3 G3 Bb3 E4"]
beat = 0.0
for bar in bars:
    c = bar.split()
    for half in range(2):
        b0 = beat + 2 * half
        p.pedal(b0 + 0.01, True)
        for i, idx in enumerate([0, 1, 2, 3, 4, 2, 3, 4]):
            p.note(b0 + i * 0.25, c[idx], 0.25, 78 if i == 0 else (70 if i == 4 else 62))
        p.pedal(b0 + 1.97, False)
    beat += 4
for seq16 in ["C2 C3 F3 A3 C4 F4 C4 A3 C4 A3 F3 A3 F3 D3 F3 D3",
              "C2 B2 G4 B4 D5 F5 D5 B4 D5 B4 G4 B4 D4 F4 E4 D4"]:
    p.pedal(beat + 0.01, True)
    for i, x in enumerate(seq16.split()):
        p.note(beat + i * 0.25, x, 0.25, 72 if i % 8 == 0 else 62)
    p.pedal(beat + 3.97, False)
    beat += 4
p.bpm(beat - 4, 60); p.bpm(beat - 1, 50)                  # a little broadening at the end
p.chord(beat, ["C2", "C3", "E4", "G4", "C5"], 4, 70)
pieces.append(p)

# ---------------------------------------------------------------- Pachelbel: Canon in D (c. 1680), on the arpeggiator
p = Piece("Canon in D", "J. Pachelbel, c. 1680", 13,
          [("P_ARP", 64), ("P_ARP_TEMPO", 22), ("P_ARP_DIV", 64), ("P_ARP_OCT", 0), ("P_ARP_GATE", 56),
           ("P_ARP_LATCH", 0), ("P_ARP_SYNC", 0), ("P_REV_LEVEL", 70), ("P_DLY_LEVEL", 30), ("P_LEVEL", 127)], bpm=75)
prog = [["D3", "A3", "D4", "F#4"], ["A2", "E3", "A3", "C#4"], ["B2", "F#3", "B3", "D4"], ["F#2", "C#3", "F#3", "A3"],
        ["G2", "D3", "G3", "B3"], ["D3", "A3", "D4", "F#4"], ["G2", "D3", "G3", "B3"], ["A2", "E3", "A3", "C#4"]]
beat = 0.0
for rep in range(4):
    for ch in prog:
        up = list(ch) if rep < 2 else ch + [ch[3][:-1] + str(int(ch[3][-1]) + 1)]   # later passes: the top note an octave up too
        p.chord(beat, up, 2, 80 + 8 * rep, gate=0.999)
        beat += 2
p.chord(beat, ["D3", "A3", "D4", "F#4", "A4"], 4, 100, gate=0.999)
pieces.append(p)

# ---------------------------------------------------------------- Grieg: In the Hall of the Mountain King (1875)
p = Piece("Hall of the Mountain King", "E. Grieg, 1875", 16, [("P_GLIDE", 0)], bpm=72)   # 17 Acid Bass
theme = [("B1", .5), ("C#2", .5), ("D2", .5), ("E2", .5), ("F#2", .5), ("D2", .5), ("F#2", 1),
         ("F2", .5), ("C#2", .5), ("F2", 1), ("E2", .5), ("C2", .5), ("E2", 1),
         ("B1", .5), ("C#2", .5), ("D2", .5), ("E2", .5), ("F#2", .5), ("D2", .5), ("F#2", .5), ("B2", .5),
         ("A2", .5), ("F#2", .5), ("D2", .5), ("F#2", .5), ("A2", 2)]
beat = 0.0
speeds = [72, 88, 108, 132, 160]
for rep, bpm in enumerate(speeds):
    p.bpm(beat, bpm)
    shift = 12 if rep >= 3 else 0
    p.cc(beat, 74, 30 + rep * 14)                            # the filter opens as it speeds up
    for i, (x, d) in enumerate(theme):
        p.note(beat, n(x) + shift, d, 120 if i % 2 == 0 else 85, gate=0.6 if d < 1 else 0.85)
        beat += d
p.chord(beat, ["B1", "F#2", "B2"], 2, 127, gate=0.9)
pieces.append(p)

# ---------------------------------------------------------------- original: Acid Run
p = Piece("Acid Run", "original, 2026", 16, [("P_GLIDE", 25), ("P_LEVEL", 127)], bpm=124)       # 17 Acid Bass
pat = ["A1", "A1", "A2", "-", "G1", "A1", "C2", "A1", "A1", "E2", "-", "D2", "A1", "G1", "A2", "C2"]
acc = [1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0]
beat = 0.0
for bar in range(16):
    v = [30, 40, 52, 64, 76, 88, 100, 110, 104, 92, 80, 68, 60, 70, 84, 100][bar]
    p.cc(beat, 74, v)                                        # knob 1, the cutoff: up, down and up again
    p.cc(beat, 71, 90 if bar >= 8 else 75)                   # knob 2, resonance
    tr = 5 if bar in (6, 7, 14) else 0                       # a lift to D
    for i, x in enumerate(pat):
        if x != "-":
            p.note(beat + i * .25, n(x) + tr, .25, 127 if acc[i] else 80, gate=0.5 if acc[i] else 0.35)
    beat += 4
p.note(beat, "A1", 1, 127, gate=0.8)
pieces.append(p)

# ---------------------------------------------------------------- original: Juno Dawn
p = Piece("Juno Dawn", "original, 2026", 14, [("P_LEVEL", 88)], bpm=78)                      # 15 Juno Pad
chords = [["D3", "F#3", "A3", "C#4", "E4"], ["B2", "D3", "F#3", "A3", "C#4"],
          ["G2", "B2", "D3", "F#3", "C#4"], ["A2", "D3", "E3", "F#3", "B3"]]
beat = 0.0
for rep in range(2):
    for ch in chords:
        p.chord(beat, ch, 8, 75, gate=0.98)
        beat += 8
mel = [("F#5", 3), ("E5", 1), ("D5", 2), ("A4", 2), ("B4", 3), ("C#5", 1), ("D5", 2), ("F#5", 2),
       ("G5", 3), ("F#5", 1), ("D5", 2), ("B4", 2), ("A4", 4), ("E5", 4)]
mb = 32.0
for x, d in mel:
    p.note(mb, x, d, 92, gate=0.97); mb += d
p.chord(beat, ["D3", "A3", "D4", "F#4", "A4", "E5"], 8, 70, gate=0.98)
pieces.append(p)

# ---------------------------------------------------------------- original: Unison Anthem
p = Piece("Unison Anthem", "original, 2026", 24, [], bpm=100)               # 25 Unison Lead
tune = [("E4", 1), ("B4", 1), ("A4", .5), ("G4", .5), ("F#4", 1),
        ("G4", 1.5), ("A4", .5), ("B4", 2),
        ("C5", 1), ("B4", 1), ("A4", .5), ("G4", .5), ("A4", 1),
        ("F#4", 3), ("-", 1),
        ("E4", 1), ("B4", 1), ("D5", .5), ("C5", .5), ("B4", 1),
        ("C5", 1.5), ("D5", .5), ("E5", 2),
        ("D5", 1), ("B4", .5), ("G4", .5), ("A4", 1), ("F#4", 1),
        ("E4", 4)]
beat = 0.0
for rep in range(2):
    for i, (x, d) in enumerate(tune):
        if x != "-":
            nxt = tune[i + 1][0] if i + 1 < len(tune) else "-"
            # legato: hold each note just past the start of the next, so the stack glides
            p.note(beat, n(x) + (12 if rep else 0), d, 100, gate=(1 + 0.03 / d) if nxt != "-" else 0.9)
        beat += d
pieces.append(p)

# ================================================================ step 18: two parts, LFO 2 and the matrix
def arp_raw(bpm):
    """the Tempo setting nearest a tempo, and the tempo it really gives (arp.c: arp_bpm_of)"""
    best = min(range(128), key=lambda r: abs(40 + (r * 200 + 63) // 127 - bpm))
    return best, 40 + (best * 200 + 63) // 127

# ---------------------------------------------------------------- original: Two Hands
# Split at C4: the left hand's chords arpeggiated on Part B (14 Arp Pluck), the right hand's tune on
# Part A (30 Singing Lead: its vibrato fades in on the long notes; harder notes are brighter)
raw, bpm = arp_raw(100)
p = Piece("Two Hands", "original, 2026", 29, [("P_REV_LEVEL", 55), ("P_DLY_LEVEL", 30)], bpm=bpm,
          mode='split', split='C4', b=13,
          b_sets=[("P_ARP", 70), ("P_ARP_TEMPO", raw), ("P_ARP_DIV", 64), ("P_ARP_OCT", 32), ("P_ARP_GATE", 50),
                  ("P_ARP_LATCH", 0), ("P_ARP_SYNC", 0), ("P_LEVEL", 127), ("P_DLY_LEVEL", 0), ("P_REV_LEVEL", 40)])
left = [["A2", "C3", "E3"], ["F2", "A2", "C3"], ["C3", "E3", "G3"], ["G2", "B2", "D3"]]
tune = [[("E5", 2, 80), ("A5", 2, 100), ("G5", 1, 70), ("E5", 1, 70), ("D5", 2, 85)],
        [("C5", 4, 110), ("A4", 2, 70), ("C5", 2, 80)],
        [("E5", 2, 80), ("G5", 2, 95), ("A5", 1, 75), ("G5", 1, 70), ("E5", 2, 85)],
        [("D5", 6, 120), ("-", 2, 0)],
        [("E5", 2, 85), ("A5", 2, 105), ("B5", 1, 80), ("C6", 1, 90), ("B5", 2, 95)],
        [("A5", 4, 120), ("F5", 2, 75), ("A5", 2, 85)],
        [("G5", 2, 90), ("E5", 2, 80), ("D5", 1, 70), ("C5", 1, 70), ("D5", 2, 85)],
        [("B4", 6, 115), ("-", 2, 0)]]
beat = 0.0
for rnd in range(3):                                    # once alone, then twice with the tune
    for i, ch in enumerate(left):
        p.chord(beat, ch, 8, 90, gate=0.999)
        if rnd:
            b = beat
            for x, d, v in tune[(rnd - 1) * 4 + i]:
                if x != "-": p.note(b, x, d, v, gate=0.97)
                b += d
        beat += 8
p.chord(beat, ["A2", "E3", "A3"], 8, 90, gate=0.999)
p.note(beat, "A5", 8, 115, gate=0.98)
pieces.append(p)

# ---------------------------------------------------------------- Satie: Gymnopedie No. 1 (1888), the first phrase
# Split at C5, Part A an octave down: the tune is written an octave up so it lands above the split,
# and sounds where Satie wrote it. Part B (29 Drift Pad) plays the left hand, each chord drifting
# on its own; Part A (30 Singing Lead) the tune.
p = Piece("Gymnopedie No. 1", "E. Satie, 1888", 29, [("P_REV_LEVEL", 75), ("P_AMP_A", 30), ("P_VEL_AMP", 110)], bpm=70,
          mode='split', split='C5', oct_a=-1, b=28, balance=-6,
          b_sets=[("P_AMP_A", 40), ("P_AMP_R", 85), ("P_REV_LEVEL", 75), ("P_LEVEL", 80)])
def lh(beat, bass, chord):
    p.note(beat, bass, 3, 70, gate=0.98)
    p.chord(beat + 1, chord, 2, 58, gate=0.98)
GB = ("G2", ["B3", "D4", "F#4"])
DA = ("D2", ["A3", "C#4", "F#4"])
mel = [(1, "F#6"), (2, "A6"), (3, "G6"), (4, "F#6"), (5, "C#6"), (6, "B5"), (7, "C#6"), (8, "D6"), (9, "A5")]
beat = 0.0
for rep in range(2):
    start = beat
    bars = 12 if rep == 0 else 8
    for bar in range(bars):
        lh(beat, *(GB if bar % 2 == 0 else DA))
        beat += 3
    tb = start + 12 if rep == 0 else start              # the tune comes in at bar 5, then again at once
    for b, x in mel:
        p.note(tb + b, x, 3 if x == "A5" else 1, 88 + (12 if x in ("A6", "D6") else 0), gate=0.97)
    p.note(tb + 12, "F#5", 12, 85, gate=0.98)            # held over four bars
p.bpm(beat - 6, 62)
lh(beat, *GB)
p.note(beat, "F#5", 6, 60, gate=0.98)
p.chord(beat + 3, ["D2", "A3", "C#4", "F#4"], 6, 55, gate=0.98)
pieces.append(p)

# ---------------------------------------------------------------- original: Gatekeeper
# Split at C3: Part B (24 Deep Sub) the bass, Part A (28 Trance Gate) the chords, chopped in time by
# LFO 2 (8.1 Hz: sixteenths at 121.5 BPM, from the start of each chord); the mod wheel opens the filter
p = Piece("Gatekeeper", "original, 2026", 27, [("P_DLY_LEVEL", 35), ("P_DLY_TIME", 90)], bpm=121.5,
          mode='split', split='C3', b=23, b_sets=[("P_LEVEL", 80)])
prog = [("A1", ["A3", "C4", "E4"]), ("F1", ["F3", "A3", "C4"]), ("C2", ["G3", "C4", "E4"]), ("G1", ["G3", "B3", "D4"])]
beat = 0.0
for rnd in range(4):
    for i, (bass, ch) in enumerate(prog):
        p.note(beat, bass, 4, 100, gate=0.98)
        top = ch if rnd < 2 else ch + [ch[0][:-1] + str(int(ch[0][-1]) + 1)]
        p.chord(beat, top, 4, 100, gate=0.995)
        beat += 4
    lo, hi = [(0, 0), (0, 64), (64, 127), (127, 0)][rnd]  # the wheel: up over two rounds, then down
    for k in range(16):
        p.cc(beat - 16 + k, 1, lo + (hi - lo) * k // 15)
p.cc(beat, 1, 0)
p.note(beat, "A1", 4, 110, gate=0.9)
p.chord(beat, ["A3", "C4", "E4", "A4"], 4, 110, gate=0.9)
pieces.append(p)

# ---------------------------------------------------------------- original: Sample and Hold
# Split at C3: Part B (17 Acid Bass) a bass line, Part A (27 S&H Bleeps) long notes made busy by
# sample-and-hold on the filter; the mod wheel speeds it up
p = Piece("Sample and Hold", "original, 2026", 26, [], bpm=120, mode='split', split='C3', b=16,
          b_sets=[("P_GLIDE", 20), ("P_LEVEL", 110)])
bassline = ["E1", "E1", "E2", "E1", "G1", "E1", "D2", "E1"]
roots = [0, 0, 5, 5, 3, 3, -2, -2]                      # E, A, G, D
held = ["B4", "B4", "C#5", "E5", "D5", "B4", "A4", "F#4"]
beat = 0.0
for rnd in range(2):
    for bar in range(8):
        for i, x in enumerate(bassline):
            p.note(beat + i * .5, n(x) + roots[bar], .5, 120 if i % 4 == 0 else 85, gate=0.55)
        if bar % 2 == 0:
            p.note(beat, n(held[bar]) + (12 if rnd else 0), 8, 100, gate=0.98)
        beat += 4
    for k in range(16):
        p.cc(beat - 32 + 2 * k, 1, (k * 8) if rnd == 0 else max(0, 127 - k * 8))
p.cc(beat, 1, 0)
p.note(beat, "E1", 4, 120, gate=0.9)
p.note(beat, "E5", 4, 100, gate=0.9)
pieces.append(p)

# ---------------------------------------------------------------- write demos.c
out = ['/*', ' * SPDX-FileCopyrightText: 2026 S. Rae', ' * SPDX-License-Identifier: Apache-2.0', ' */',
       '/* The built-in demo pieces (step 12). Written by tools/make_demos.py: change that, not this. */',
       '#include "demos.h"', '#include "engine.h"', '']
for i, p in enumerate(pieces):
    ev = p.events()
    out.append('static const seq_event_t s_ev%d[%d] = {' % (i, len(ev)))
    line = '   '
    for t, s, a, b in ev:
        item = ' {%d,0x%02X,%d,%d},' % (t, s, a, b)
        if len(line) + len(item) > 110: out.append(line); line = '   '
        line += item
    out.append(line)
    out.append('};')
    out.append('static const demo_set_t s_set%d[] = { %s{ -1, 0 } };' % (i, ''.join('{ %s, %d }, ' % s for s in p.sets)))
    out.append('static const demo_set_t s_setb%d[] = { %s{ -1, 0 } };' % (i, ''.join('{ %s, %d }, ' % s for s in p.b_sets)))
    print('%-28s %5d events, %4.0f s' % (p.title, len(ev), ev[-1][0] / 1000))
out.append('')
out.append('const demo_t g_demos[] = {')
for i, p in enumerate(pieces):
    out.append('    { "%s", "%s", %d, s_set%d, s_ev%d, %d, %d, %d, %d, s_setb%d, %d, %d, %d },' % (
        p.title, p.by, p.slot, i, i, len(p.events()), p.mode, p.split, p.b, i, p.oct_a, p.oct_b, p.balance))
out.append('};')
out.append('const int g_demo_count = sizeof(g_demos) / sizeof(g_demos[0]);')
here = os.path.dirname(os.path.abspath(__file__))
open(os.path.join(here, '..', 'main', 'demos.c'), 'w', newline='\n').write('\n'.join(out) + '\n')
