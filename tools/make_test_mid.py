#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 S. Rae
# SPDX-License-Identifier: Apache-2.0
"""Writes a small MIDI file for test/demo_test.c: two tracks, a tempo change, running status,
a drum note (left out), a program change and a CC 7 (left out), a pedal (kept)."""
import struct, sys
def vlq(n):
    b = [n & 0x7F]; n >>= 7
    while n: b.append(0x80 | (n & 0x7F)); n >>= 7
    return bytes(reversed(b))
def track(events):
    data = b''.join(vlq(d) + bytes(e) for d, e in events) + vlq(0) + bytes([0xFF, 0x2F, 0])
    return b'MTrk' + struct.pack('>I', len(data)) + data
div = 480
t1 = track([(0, [0xFF, 0x51, 3, 0x07, 0xA1, 0x20]),      # 500000 us a beat: 120 BPM
            (0, [0xC0, 5]),                              # program change: left out
            (0, [0x90, 60, 100]), (480, [0x80, 60, 0]),  # 0 ms .. 500 ms
            (480, [0xFF, 0x51, 3, 0x0F, 0x42, 0x40]),    # at beat 2 (1000 ms): 60 BPM
            (0, [0x90, 67, 100]), (480, [67, 0]),        # running status, velocity 0 = off: 2000 ms
            (0, [0xB0, 64, 127]),                        # pedal: kept
            (0, [7, 100]),                               # running status CC 7: left out
            (480, [0x80, 72, 0])])                       # 3000 ms (an off with no on: still an event)
t2 = track([(480, [0x91, 64, 90]), (240, [0x81, 64, 0]), # 500 ms .. 750 ms
            (0, [0x99, 36, 100]), (10, [0x89, 36, 0])])  # drums: left out
head = b'MThd' + struct.pack('>IHHH', 6, 1, 2, div)
open(sys.argv[1] if len(sys.argv) > 1 else 'test.mid', 'wb').write(head + t1 + t2)
