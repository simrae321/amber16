# Amber 16

An analogue-style, 16-voice, two-part synthesiser for the **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B**.
You play it from any class-compliant USB MIDI keyboard, and the board's 7" touchscreen is its front
panel.

![The Main page](docs/screen-main.png)

## What it does
- **Voices:** 16, shared between two parts (A and B). Each voice has:
  - two oscillators (saw, pulse with PWM, or triangle) with hard sync, ring modulation, a sub-oscillator and noise;
  - drive (warm or hard) and a resonant filter (12 dB low-pass, 24 dB ladder, high-pass or band-pass);
  - two ADSR envelopes, two LFOs and glide.
- **Two parts:** play one part, layer both, or split the keyboard between them. Each part has its own
  sound, octave, level, pan and effects sends. The controls and graphs take on the colour of the part
  you're editing (amber for A, blue for B).
- **Playing modes:** poly, mono or legato, with unison of up to 8 voices a note.
- **Modulation:** a six-slot modulation matrix, and an XY pad that springs back or holds.
- **Effects:** stereo chorus, ping-pong delay and a plate reverb.
- **Arpeggiator:** six modes, 1–4 octaves, latch, tap tempo, and MIDI-clock sync.
- **Step sequencer:** 8 patterns of up to 16 steps, each with a note part and a drum part, swing, a
  metronome and a one-bar count-in when recording.
- **Drums:** a 14-sound 808-style kit on the keyboard's pads (General MIDI notes on channel 10).
- **Keyboard help:** octave shift, chord memory (hold a chord, then play it from one key), chord names
  as you play, and scale guides on the keyboard picture.
- **Sounds:** 64 patch slots with 36 factory sounds, and a Random button that makes new ones. Back
  them up to, and restore them from, the microSD card as a readable text file.
- **Recording:** record what you play to the microSD card as a WAV file, and play recordings back on
  the synth (you can play along over them).
- **Demos:** built-in pieces (Bach, Pachelbel, Grieg, Satie and originals), plus MIDI files from the card.
- **The screen:** the keys, a live oscilloscope, a filter-response graph, envelopes you can drag, and a
  page for every setting.

| The XY pad | The modulation matrix |
|---|---|
| ![XY page](docs/screen-xy.png) | ![Mod page](docs/screen-mod.png) |

## Hardware
- **The board:** Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (ESP32-P4 revision 3 or later, 32 MB flash,
  32 MB PSRAM, 1024 × 600 touchscreen).
- **A USB MIDI keyboard** in the board's USB host port. Any class-compliant keyboard works. The knob,
  fader and pad mappings were made for an Arturia KeyLab Essential 49 mk3, and fader 9 (or CC 7) is
  the master volume.
- **A microSD card** (optional), for backups, recordings and MIDI files.
- **Sound out:**
  - the board's own codec and speaker connector (mono); and
  - an I2S DAC for proper stereo line out, about 4 ms behind the keys. Either:
    - a **PCM5102A** board: BCK to GPIO 28, LRCK to GPIO 29 and DIN to GPIO 30, plus power and GND; or
    - an **IQaudio DAC+ (PCM5122)**, wired the same way, with SDA and SCL to the board's I2C header
      and 5 V, 3.3 V and GND. It's found on I2C at start-up and set up automatically.

### An enclosure
A suitable case is easy to make: the board, a DAC and the cables fit comfortably in a simple
3D-printed box. Leave openings for the screen, the USB ports, the microSD card and the audio out.
A little weight in the base helps it stay put while you play.

## Building
1. Install **ESP-IDF 6.1** (the VS Code ESP-IDF extension is the easiest way).
2. Clone this repository and open the folder in VS Code.
3. Select the ESP32-P4 target, then **Build**, **Flash** (choose your board's COM port) and **Monitor**.

The first build downloads the board support package and LVGL. It makes `build/amber16.bin`.

### Sharing the board with a media player
The flash is laid out (`partitions.csv`) so that the synth can share the board with a separate
media-player firmware: the synth lives in the first slot and the player in two slots of its own.
When a player is installed, the **♫** panel shows a **Media player** button that restarts the board
into it. With no player installed, the button doesn't appear and nothing else changes.

## Tests
`test/` holds tests that run on a PC with any C compiler (no board needed). Each file's first lines
give the command, for example from `test/`:

```
cc -O2 -I../main arp_test.c ../main/arp.c ../main/engine.c ../main/fx.c -lm -o arp_test && ./arp_test
```

`tools/make_demos.py` writes the demo pieces in `main/demos.c`.

## Licence
Copyright 2026 S. Rae. Licensed under the Apache License, Version 2.0: see `LICENSE` and `NOTICE`.
See `THIRD-PARTY.md` for the software this builds on. The classical demo pieces were composed before
1929 and are in the public domain; the other demo pieces are original.

## Acknowledgements
Developed with the assistance of Claude (Anthropic).
