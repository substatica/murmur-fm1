# murmur

Live granular firmware for the M-VAVE FM-1.

Sound comes into the FM-1 over USB, either from a class-compliant USB audio interface plugged into it (USB host
mode) or from a computer playing into it. murmur records the last few seconds into a buffer, and a flock of grains
wheels through a window of it like a murmuration of starlings. Where each grain reads, and where it sits in the
stereo field, follow the flock. The screen shows the buffer with the flock flying over it.

![The boot screen: a murmuration streaming clockwise round the word MURMUR](docs/img/intro.png)
![The flock over the buffer: oldest sound left, now right; amber birds are sounding a grain](docs/img/murmuration.gif)

*The engine's flock, traced by `tests/render` (SWIRL 0.6, WIDTH 0.3): x is where in the buffer a grain reads, y is
its stereo position, amber birds are sounding a grain.*

**Status:** pre-alpha. The engine is tested on a PC. The firmware is written but has **not yet been built or run
on an FM-1**. See [docs/DESIGN.md](docs/DESIGN.md).

## Hardware you need

- An M-VAVE FM-1.
- For live input on its own: a class-compliant USB audio interface (USB Audio Class 1.0, 16-bit, 44.1 or 48 kHz,
  1 or 2 inputs), with its own power or behind a powered USB hub. **The FM-1 does not power its USB port.**
- Or a computer: in normal (device) mode the FM-1 appears as a USB sound card, and what the computer plays into it
  is murmur's input.

## Playing it

HOME goes back to the GRAIN page; hold it for OPTIONS: INPUT (switches the USB port to host mode for an interface;
it always starts in device mode, so updates keep working), BIRDS (FREE: the flock may swoop out of the window and back; INSIDE: kept in it), COLOR (the screen's accent), SAVER (after 30 s untouched the screen shows the flock alone, the flock over the window's waveform, or the whole view; any touch wakes it), KEY SCALE, PRESETS (which presets the PRESET knob steps through), GLIDE (how long a preset takes to glide in), RESTORE (power-on as you left it) and MIDI CH. K1–K4 play the page's parameters. The pages follow the buttons: HOME GRAIN, FX, SEL FLOCK, ENV,
LFO, EDIT MOTION, GLO GLOBAL (FX again: its next row); SELECT scrolls them, and ALGO scrolls a page's rows (FX:
REVERB, DELAY, DRIVE, CHORUS, ARP; FLOCK: SPECIES). DRIVE has four TYPEs (SOFT, HARD, FOLD, BITS) and a TONE; the LFO moves
any parameter you pick (DEST), the effects' too, or the grains' level (GRAIN LVL: a tremolo), with one of six SHAPEs (SINE, TRI, SAW, SQUARE, S+H, DRIFT). SPECIES changes how the flock flies, after real birds: STARLING (murmuration with agitation
waves), DUNLIN (flash turns), GOOSE (a V flying across and off, then back the other way, strummed), PIGEON (a leader followed down the ranks), JACKDAW (pairs) and
SWALLOW (a funnel spiralling into the roost). GLOBAL has the input's GAIN (-24 to +24 dB), FDBK, MIX and QUAL. ENV is each grain's
envelope: FADE IN, FADE OUT and CURVE. PRESET steps
through the presets: ten factory ones (VAST is the longest grains with reverb and delay at full) and your own. SAVE
lists the user presets: PLAY loads one, OCT- deletes it, REC names it (on the keys) and saves there. Your settings are kept by
themselves. REC freezes the buffer, PLAY fires a grain, ARP arpeggiates the grains (FX's ARP row: RATE, INTERVAL such as octaves, 5ths or chords, and DIR), SEQ rolls a random sound, and held keys stream grains at their pitch (a chord plays each note; KEY SCALE in OPTIONS keeps them in key). Full list:
[docs/DESIGN.md §5](docs/DESIGN.md#5-controls-and-screen).

## Building

```sh
sh tests/run_tests.sh        # engine tests (any Linux/WSL with a C compiler)
sh tools/build.sh            # firmware: app/build/MURMUR.fwsc (Linux x86-64 / WSL; see the script for the toolchain)
```

`tools/fetch_platform.sh` downloads fm1-base and felucca-bsp at pinned commits into `platform/` and applies
`patches/`. GitHub Actions runs the tests on every push; run the **build** workflow by hand to build the firmware.
Install a `.fwsc` with fm1-base's installer (`python3 platform/fm1-base/tools/fm1_install.py app/build/MURMUR.fwsc`).

## Credits

- [fm1-base](https://github.com/charlesvestal/fm1-base) (Charles Vestal) and
  [felucca-bsp](https://github.com/hugelton/felucca-bsp) (Leo Kuroshita, Hügelton Instruments): the platform. Its USB
  host comes from [Melodee](https://github.com/keremimo/melodee) (Kerem Kilic; enumeration by Adrien Tibi,
  Recursive Field Instruments).
- [JIANT FM](https://github.com/juanjiant-bit/JIANT) (Juan Ignacio Antonucci): USB host audio-interface input, ported
  into murmur's platform patch.
- [Clouds](https://github.com/pichenettes/eurorack) by Emilie Gillet (MIT): the granular player, by way of
  [KARMA](https://github.com/eatyourgreensstudio-dotcom/karma-fm1)'s fixed-point port. Not affiliated with or
  endorsed by Mutable Instruments.
- The flock follows Craig Reynolds' boids (1987).

The full source and licence log is [docs/SOURCES.md](docs/SOURCES.md).

## License

GPL-3.0-only (see [LICENSE](LICENSE)).
