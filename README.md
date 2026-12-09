# murmur

Live granular firmware for the M-VAVE FM-1.

**[Install it with the web installer](https://substatica.github.io/murmur-fm1/install/)** from Chrome or Edge, with
the FM-1 connected by USB. The current version is **0.1.1-beta**. [The site](https://substatica.github.io/murmur-fm1/)
also has the manual and an emulator that runs in the browser.

## Hardware required for audio input

**murmur makes no sound of its own: it is an effect, and it needs an audio input.** With no input, it is silent.

From a computer, a USB cable is all you need. The FM-1 appears as a USB sound card called "MURMUR FM-1": play into
"murmur In" and record "murmur Out". Without a computer, you need two things:

- **USB sound card:** [Amazon](https://referrals.substatica.com/?sku=usb-sound-card),
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-sound-card). Any class-compliant USB audio
  interface works (USB Audio Class 1.0, 16-bit, 44.1 or 48 kHz, 1 or 2 inputs).
- **USB charge splitter cable:** [Amazon](https://referrals.substatica.com/?sku=usb-charge-splitter),
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-charge-splitter). **The FM-1 does not power
  its USB port**, so the sound card needs power: this USB-C OTG Y cable has a charging input. A powered USB hub
  works too.

Plug the sound card into the FM-1, hold HOME and set INPUT to INTERFACE. These are referral links: buying through
them supports murmur.

## About

Sound comes into the FM-1 over USB, either from a class-compliant USB audio interface plugged into it (USB host
mode) or from a computer playing into it. murmur records the last few seconds into a buffer, and a flock of grains
wheels through a window of it like a murmuration of starlings. Where each grain reads, and where it sits in the
stereo field, follow the flock. The screen shows the buffer with the flock flying over it.

![The boot screen: a murmuration streaming clockwise round the word MURMUR, the version under it](docs/img/intro.png)
![The flock over the buffer: oldest sound left, now right; amber birds are sounding a grain](docs/img/murmuration.gif)

*The engine's flock, traced by `tests/render` (SWIRL 0.6, WIDTH 0.3): x is where in the buffer a grain reads, y is
its stereo position, amber birds are sounding a grain.*

**Status:** beta. Besides the web installer, the package `murmur-0.1.1-beta.fwsc` is on the
[releases page](https://github.com/substatica/murmur-fm1/releases), for the command-line installer. The FM-1 shows
the version on its boot screen and in OPTIONS (VERSION). It runs on the FM-1; the engine is also tested on a PC. The
user's manual is [app/docs/MANUAL.md](app/docs/MANUAL.md); the design is [docs/DESIGN.md](docs/DESIGN.md).

## Playing it

HOME goes back to the GRAIN page; hold it for OPTIONS: INPUT (switches the USB port to host mode for an interface;
it always starts in device mode, so updates keep working), BIRDS (FREE: the flock may swoop out of the window and back; INSIDE: kept in it), COLOR (the screen's accent), SAVER (untouched a while, the screen shows the flock alone, the flock over the window's waveform, or the whole view; any touch wakes it), SAVER AFTER (how long: 10 s to 10 min), KEY SCALE, PRESETS (which presets the PRESET knob steps through), GLIDE (how long a preset takes to glide in), RESTORE (power-on as you left it), MIDI CH, STATUS (the load and any dropouts) and VERSION (the firmware's version). K1–K4 play the page's parameters. The pages follow the buttons: HOME GRAIN, FX, SEL FLOCK, ENV,
LFO, EDIT MOTION, GLO GLOBAL (FX again: its next row); SELECT scrolls them, and ALGO scrolls a page's rows (FX:
REVERB, DELAY, DRIVE, CHORUS, ARP; FLOCK: SPECIES). DRIVE has four TYPEs (SOFT, HARD, FOLD, BITS) and a TONE; the LFO moves
any parameter you pick (DEST), the effects' too, or the grains' level (GRAIN LVL: a tremolo), with one of six SHAPEs (SINE, TRI, SAW, SQUARE, S+H, DRIFT). SPECIES changes how the flock flies, after real birds: STARLING (a murmuration, after a published
starling model, with agitation waves), DUNLIN (flash turns), GOOSE (a V flying across and off, then back the other way, strummed), PIGEON (a leader followed down the ranks), JACKDAW (pairs) and
SWALLOW (a funnel spiralling into the roost). GLOBAL has the input's GAIN (-24 to +24 dB), FDBK, MIX and QUAL. ENV is each grain's
envelope: FADE IN, FADE OUT and CURVE. PRESET steps
through the presets: ten factory ones (VAST is the longest grains with reverb and delay at full) and your own. SAVE
lists the user presets: PLAY loads one, OCT- deletes it, SAVE again names it (on the keys) and saves there. Pressing SAVE also saves
your settings for the next power-on (never automatically). REC freezes the buffer, PLAY fires a grain, ARP arpeggiates the grains (FX's ARP row: RATE, INTERVAL such as octaves, 5ths or chords, and DIR), SEQ rolls a random sound, and held keys stream grains at their pitch (a chord plays each note; KEY SCALE in OPTIONS keeps them in key). Full list:
[docs/DESIGN.md §5](docs/DESIGN.md#5-controls-and-screen).

## Building

```sh
sh tests/run_tests.sh        # engine tests (any Linux/WSL with a C compiler)
sh tools/build.sh            # firmware: app/build/murmur.fwsc (Linux x86-64 / WSL; see the script for the toolchain)
```

`tools/fetch_platform.sh` downloads fm1-base and felucca-bsp at pinned commits into `platform/` and applies
`patches/`. GitHub Actions runs the tests on every push; run the **build** workflow by hand to build the firmware.
Install a `.fwsc` with fm1-base's installer (`python3 platform/fm1-base/tools/fm1_install.py app/build/murmur.fwsc`).

### The site

The site has a landing page, the web installer, the manual and the emulator. Its sources are
[app/site/landing.md](app/site/landing.md) and [app/docs/MANUAL.md](app/docs/MANUAL.md), with their images. In
the browser emulator there is no USB audio, so murmur granulates a demo sound of its own (`demo_in` in `app.c`,
`PLAT_WEB` only). To build the site, use WSL with Emscripten 6.0.10 (`source ~/emsdk/emsdk_env.sh`):

```sh
sh tools/build.sh --release 0.1.1-beta                                   # app/build/murmur-0.1.1-beta.fwsc, identity FM-1_68000101
python3 platform/fm1-base/tools/build.py app --web --release 0.1.1-beta  # the emulator: app/build/emu
python3 platform/fm1-base/tools/make_site.py app app/build/murmur-0.1.1-beta.fwsc 0.1.1-beta app/build/site
```

`--release` sets the version the FM-1 shows (0.1.1-BETA; a build without it says DEV). To check the site locally, run
`python3 -m http.server -d app/build/site`. Then
`sh platform/fm1-base/tools/publish_site.sh app 0.1.1-beta` pushes it to the `gh-pages` branch. GitHub Pages needs the
repository to be public (or a paid plan). `fm1.toml`'s `install` and `site` already point at
`substatica.github.io/murmur-fm1`.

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
- The flock follows Craig Reynolds' boids (1987); STARLING follows Hildenbrandt, Carere and Hemelrijk's StarDisplay
  model of starling murmurations (2010).

The full source and licence log is [docs/SOURCES.md](docs/SOURCES.md).

## License

GPL-3.0-only (see [LICENSE](LICENSE)).
