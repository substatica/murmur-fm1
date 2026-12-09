# murmur

murmur is a live granular processor for the M-VAVE FM-1. Sound comes in over USB, from a computer or from a USB audio
interface plugged into the FM-1. murmur keeps the last few seconds of it, and a flock of grains wheels through that
recording like a murmuration of starlings. Where each grain reads and where it sits in the stereo field follow the
flock, and the screen shows the recording with the flock flying over it.

> **murmur makes no sound of its own.** It is an effect, not a synth: it needs audio coming in over USB, from a
> computer or from a USB audio interface plugged into the FM-1. With nothing coming in, the keys, PLAY and ARP
> are silent. See Getting sound in.

![The GRAIN page: the recording as a waveform, the window shaded on it, the flock as dots in the window, then POS, SIZE, DENS and PITCH](img/screen-grain.png "murmur's GRAIN page")

---

## Contents

1. Install
2. Getting sound in
3. The screen
4. The pages
5. The buttons and keys
6. Presets and saving
7. Options
8. MIDI
9. Troubleshooting

---

## 1. Install

To install it from the browser, use Chrome or Edge. Connect the FM-1 by USB, open the installer and press Install.
The browser asks once to allow MIDI, so allow it. Don't unplug the cable while it writes.

To install it from a terminal, run `python3 tools/fm1_install.py murmur-VERSION.fwsc` from fm1-base.

To try it first, open the emulator. It runs the same code in your browser. The browser has no USB audio, so there
murmur plays a soft demo sound of its own in place of an input.

To go back to the stock firmware, use the installer's last section, which writes M-VAVE's own firmware back.

---

## 2. Getting sound in

**murmur only processes what comes in. It has no sound of its own**: no oscillators, no samples. Without an input
the keys, PLAY and ARP make no sound, because they play grains of the recording, and the recording is empty. Use
one of these two:

**From a computer.** Connect the FM-1 to the computer by USB. It shows up as a sound card called "MURMUR FM-1". Play
audio to the output named "murmur In" (on Windows, "Speakers (murmur In)"), and murmur granulates it. The computer
can record murmur's sound from the input named "murmur Out".

**From an audio interface.** Plug a class-compliant USB audio interface (USB Audio Class 1.0, 16-bit, 44.1 or
48 kHz, one or two inputs) into the FM-1. Hold HOME for OPTIONS and set INPUT to INTERFACE. The header says USB IN
and then READY once the interface is found. **The FM-1 does not power its USB port**, so the interface needs its own
power or a powered USB hub.

A small USB sound card works as the interface. You can buy one from
[Amazon](https://referrals.substatica.com/?sku=usb-sound-card) or
[AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-sound-card). To give it power, use a USB charge
splitter cable from [Amazon](https://referrals.substatica.com/?sku=usb-charge-splitter) or
[AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-charge-splitter). It's a USB-C OTG Y cable with
a charging input. These are referral links: buying through them supports murmur.

The FM-1 always starts in computer mode, so a computer can always reach it for an update. Switch to INTERFACE again
after each power-on.

The input can be stereo. murmur records it summed to mono, then the grains are spread across the stereo field by
the flock. The dry signal (MIX) stays stereo.

---

## 3. The screen

| Part | What it shows |
| --- | --- |
| Header | The preset's name, with `*` once you've changed something. On the right, the page and its row (FX ARP), and the USB input. After a change, a message shows here for a moment. |
| The view | The recording as a waveform, the oldest sound on the left and now on the right. The shaded band is the window the grains read from. The dots are the birds, one per grain, lit white while their grain sounds. Up and down is the stereo field. |
| The page | The page names, this one lit, and its four parameters with their values. A mark down the right edge shows when a page has more rows. |
| Footer | The input level, the recording's length, the KEY SCALE, the octave, the grains sounding, and FROZEN or LIVE. |

---

## 4. The pages

K1 to K4 play the four parameters on the page. Each page has a button, and the buttons run in the same order as the
pages: HOME for GRAIN, then FX, SEL (FLOCK), ENV, LFO, EDIT (MOTION) and GLO (GLOBAL). The SELECT knob scrolls through
them. FX and FLOCK have more than one row of four: ALGO scrolls the rows, and pressing FX again goes to its next row.

### GRAIN

| Knob | What it does |
| --- | --- |
| POS | Where in the recording the window sits, from now back to the oldest sound. |
| SIZE | Each grain's length, 10 ms to 0.73 s. |
| DENS | How often grains start. Noon is none. Right of noon, grains at random (RND); left of noon, at a steady rate. |
| PITCH | −48 to +48 semitones. The grains already sounding glide to it. |

### FX

Five rows, each with its own name in the header.

| Row | Knobs |
| --- | --- |
| REVERB | DETUNE (each grain's own small pitch spread), REVERB (how much), DECAY, DAMP (darker) |
| DELAY | TIME (10 ms to 0.74 s), REPEATS, TONE, LEVEL |
| DRIVE | DRIVE (how hard), TYPE (SOFT, HARD, FOLD, BITS), TONE, LEVEL |
| CHORUS | RATE, DEPTH, MIX |
| ARP | RATE, INTERVAL, DIR. See ARP below. |

![The FX page on its ARP row: RATE 3.1 Hz, INTERVAL 5TH, DIR UP+DN](img/screen-arp.png "FX, the ARP row")

### FLOCK

| Knob | What it does |
| --- | --- |
| WIDTH | How much of the recording the window takes in. |
| SWIRL | How fast and restless the flock is. 0 freezes it. |
| SPREAD | How wide the grains spread across the stereo field. |
| SCATTER | Moves each grain's start a random amount along the recording, so no slice repeats. |

The second row is **SPECIES**, how the flock flies, after real birds:

- **STARLING**: a murmuration, after a scientific model of real starling flocks: each bird follows its seven or so
  nearest neighbours and banks into its turns, so turns sweep through the flock. Agitation waves skitter across it
  now and then.
- **DUNLIN**: a tight flock that turns all at once, flashing louder as it turns.
- **GOOSE**: a loose V that flies across the window and off the other side, then comes back the other way. The grains
  come down the V from its point, like a strum. It's silent while it's out of sight.
- **PIGEON**: a leader followed down the ranks, so each move echoes.
- **JACKDAW**: pairs, so grains come in twos.
- **SWALLOW**: a funnel spiralling down into one place and out again.

![The FLOCK page: WIDTH, SWIRL, SPREAD and SCATTER](img/screen-flock.png "FLOCK")

### ENV

FADE IN, FADE OUT and CURVE shape each grain, and the shape is drawn under them. A short fade in with a long fade out
gives plucked grains. The reverse gives swells. GRAINS caps how many sound at once, up to 24.

### LFO

| Knob | What it does |
| --- | --- |
| RATE | 0.02 to 10 Hz. |
| DEPTH | How far it moves its destination. 0 is off. |
| SHAPE | SINE, TRI, SAW, SQUARE, S+H (a new random value each cycle) or DRIFT (glides between random values). |
| DEST | What it moves: any of the sound's parameters, the effects' too, or GRAIN LVL, a tremolo on the grains. |

The knob you're modulating still shows where you set it. The sound follows the LFO.

### MOTION

| Knob | What it does |
| --- | --- |
| MODE | MURMUR (the flock), or FWD / REV: a playhead sweeping the window, with the birds as a field of stars around it. |
| SPEED | FWD and REV only: one sweep in 20 s down to 0.2 s. |
| FORM | MURMUR only: draws the flock into a turning 3D shape, from SPHERE through to HOPF. Near birds sound louder. |
| MORPH | MURMUR only: the flock wanders between the shapes and the free flock by itself. |

### GLOBAL

| Knob | What it does |
| --- | --- |
| GAIN | The input's level, −24 to +24 dB, before anything else. |
| FDBK | Feeds the grains back into the recording. |
| MIX | Dry against wet. |
| QUAL | FULL (2.97 s), HALF (5.94 s) or LOFI (11.9 s). Changing it clears the recording. |

---

## 5. The buttons and keys

| Control | What it does |
| --- | --- |
| HOME | Back to the GRAIN page. Hold it for OPTIONS. |
| REC | FREEZE: the recording stops, and the flock keeps playing what it holds. Press again to go live. |
| PLAY | One grain now. |
| ARP | Turns the arpeggiator on and off. It lights while it's on. |
| SEQ | Rolls a random sound. GAIN and QUAL stay as they are. |
| SAVE | The user presets. See Presets and saving. |
| OCT− · OCT+ | The keys' octave. |
| PRESET knob | The next or previous preset. |
| Keys | While you hold a key, grains stream at its pitch (C4 is the sound's own pitch), alongside the cloud. A chord plays each note, up to six. OPTIONS' KEY SCALE maps the keys to a scale. |

### ARP

ARP steps each grain through a pattern of notes above its pitch, so the cloud plays the live sound as an arpeggio.
Its settings are on FX's ARP row:

- **RATE**: GRAIN (each new grain takes the next note, so DENS sets the pace), or a clock from 0.1 to 20 Hz.
- **INTERVAL**: OCTAVE, 2 OCT, 5TH, 4TH, MAJOR, MINOR, SUS4, MAJ7, MIN7 or PENTA.
- **DIR**: UP, DOWN, UP+DN or RANDOM.

---

## 6. Presets and saving

Turn PRESET to step through ten factory presets (MURMUR, VAST, SHIMMER, GLASS, DRIFT, TIDE, PULSE, SWARM, ORBIT,
DEEP) and your own. A preset glides in over OPTIONS' GLIDE time.

Press SAVE for your 16 user preset slots. Turn SELECT to pick one. PLAY loads it, OCT− deletes it (press OCT− again to
confirm), and SAVE again names it and saves it there. HOME leaves.

![The user presets: U01 to U05, and the help: SAVE save, PLAY load, OCT− delete](img/screen-save.png "SAVE")

To name a preset, type on the keys (A to Z from F3, a space on the top key), or turn K1 for the letter and K2 to move
the cursor. OCT+ erases. SAVE saves, and HOME goes back without saving.

Pressing SAVE also saves your current sound and options, so the next power-on starts from there (unless RESTORE is
off). murmur never saves by itself: if you power off without pressing SAVE, the changes since you last pressed it are
lost.

---

## 7. Options

Hold HOME. Turn SELECT to pick a row and any knob to change it. HOME goes back.

![OPTIONS: INPUT, BIRDS, COLOR, SAVER, SAVER AFTER, KEY SCALE](img/screen-options.png "OPTIONS")

| Option | What it does |
| --- | --- |
| INPUT | COMPUTER or INTERFACE (an audio interface plugged into the FM-1). Never kept: the FM-1 starts in COMPUTER. |
| BIRDS | FREE: the flock may swoop out of the window and back. INSIDE: it stays in. |
| COLOR | The screen's accent: GREEN, AMBER, CYAN, RED or MONO. |
| SAVER | After SAVER AFTER untouched: OFF, FLOCK (the birds alone), WAVE+FLOCK (the birds over the window's waveform) or FULL (the whole view, full screen). Any touch wakes it. |
| SAVER AFTER | How long untouched before the saver shows: 10 s, 30 s (at first), 1, 2, 5 or 10 min. |
| KEY SCALE | What the keys play: CHROM, MAJOR, MINOR, PENTA, MIN PENTA, 4TH+5TH or 5TH+OCT. |
| PRESETS | What the PRESET knob steps through: FACTORY, FACTORY+USER, USER or USER+FACTORY. |
| GLIDE | How long a preset takes to glide in: OFF to 10 s. |
| RESTORE | ON: power-on as you left it. OFF: power-on as MURMUR. |
| MIDI CH | ALL or 1 to 16. |
| STATUS | Read only, as `17% PK 25% XR 0 H 0`: the CPU load; PK, the slowest block of sound in the last second as a share of the time it has (near 100%, sound is about to drop out); XR, audio dropouts; H, saves that interrupted the sound. |
| VERSION | Read only: the firmware's version, as `0.1.1-BETA`. The boot screen shows it too, under MURMUR. |

![The FULL screen saver: the whole recording, the window and the flock across the whole screen](img/screen-saver.png "SAVER FULL")

---

## 8. MIDI

MIDI comes in over USB. Notes play like the keys, snapped to KEY SCALE. CC 20 to 62 set the parameters, CC 64
(sustain) is FREEZE, and program changes 0 to 9 load the factory presets and 10 to 25 the user slots.

| CC | Parameter |
| --- | --- |
| 20–23 | POS, SIZE, DENS, PITCH |
| 24–27 | FADE IN, FADE OUT, CURVE, GRAINS |
| 28–31 | WIDTH, SWIRL, SPREAD, SCATTER |
| 32–35 | MODE, SPEED, FORM, MORPH |
| 36–39 | DETUNE, REVERB, DECAY, DAMP |
| 40–43 | delay TIME, REPEATS, TONE, LEVEL |
| 44–47 | GAIN, FDBK, MIX, QUAL |
| 48 | SPECIES |
| 49–52 | DRIVE, TYPE, TONE, LEVEL |
| 53–55 | chorus RATE, DEPTH, MIX |
| 56–59 | LFO RATE, DEPTH, SHAPE, DEST |
| 60–62 | ARP RATE, INTERVAL, DIR |

---

## 9. Troubleshooting

If you hear nothing, check that sound is coming in: murmur has no sound of its own, and the IN meter in the footer
moves with the input. Check that DENS isn't at noon (no grains), and that MIX isn't all the way dry.

If an audio interface isn't found, give it power (the FM-1 doesn't power its USB port), and set INPUT to INTERFACE
again. It must be USB Audio Class 1.0, 16-bit, at 44.1 or 48 kHz.

If you hear crackles, hold HOME and look at STATUS. If XR rises (or PK sits near 100%), try fewer GRAINS. If H rises, it's a save
interrupting the sound.

If the installer doesn't find the FM-1, use Chrome or Edge, allow MIDI when the browser asks, and close other programs
that use the FM-1's MIDI port. If INPUT is on INTERFACE, switch the FM-1 off and on first: it starts in computer
mode.

If the FM-1 doesn't start after an install, it starts in SAFE MODE after two failed starts. USB still works, so the
web installer can reach it: install again, or put the stock firmware back.

---

murmur is free software under the GPL-3.0. It's built on fm1-base and felucca-bsp. Its grains come from Mutable
Instruments Clouds (Emilie Gillet, MIT) as ported by KARMA, and its USB host audio from JIANT FM. murmur is not
affiliated with or endorsed by Mutable Instruments or M-VAVE. M-VAVE and FM-1 are trademarks of their owners.
