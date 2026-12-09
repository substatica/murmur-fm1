# murmur design

How murmur is built, and why. Sources and licences: [SOURCES.md](SOURCES.md).

## 1. Platform facts

| | |
| --- | --- |
| SoC | JieLi AC79 family (WL82), dual-core pi32v2 with a single-precision FPU |
| RAM | about 512 KiB of on-chip SRAM. **No PSRAM.** fm1-base gives an app a 336 KiB pool (`.pool`) plus 96 KiB of RAM |
| Audio | I2S at about 44,117.6 Hz (not locked to USB's 44,100). The app renders 256-frame blocks of 24-bit stereo |
| Toolchain | JieLi clang 4.0.1 for pi32v2, **Linux x86-64 only**: WSL Ubuntu locally, GitHub Actions in CI |
| Package | `.fwsc` = app + update loader + 3 files of JieLi's AC79 SDK (Apache-2.0). Identity `FM-1_6800` (dev), `FM-1_68XXYYZZ` (releases) |
| USB | Device mode: the computer sees "MURMUR FM-1", with two audio devices, "murmur In" (what it plays into murmur) and "murmur Out" (murmur's sound), and MIDI |
| Site | `app/site/landing.md` + `app/docs/MANUAL.md` → fm1-base's `make_site.py` (landing, web installer, manual, emulator). The emulator has no USB audio: `demo_in` (`PLAT_WEB` only) plays soft plucks over a drone as the input |

## 2. The base: fm1-base on felucca-bsp

murmur is an **app on [fm1-base](https://github.com/charlesvestal/fm1-base)** (MPL-2.0), which runs on
[felucca-bsp](https://github.com/hugelton/felucca-bsp) (MPL-2.0). fm1-base provides the screen, fonts, panel,
LEDs, audio, MIDI, settings storage, USB device and host, the update loader, and the build/package/install tools.
murmur's code is `app/` (the template's layout: `fm1.toml`, `app.h`, `app.c`, plus `dsp/`).

- The platform is **not vendored**. `tools/fetch_platform.sh` downloads both at pinned commits into `platform/`
  (git-ignored) and applies `patches/`. Upstream updates are a deliberate change of the pins.
- fm1-base's USB host was MIDI-only. **`patches/bsp/0001-usb-host-audio-interface-input.patch`** adds class-compliant
  audio interfaces, ported from JIANT FM V10.53/V10.57:
  - `usb_host_desc.h`: `uh_parse_uac` finds a UAC1 capture stream (PCM, 16-bit, mono or stereo, 44.1 kHz or 48 kHz).
  - `usb_host.c`: `uh_probe_audio` sets the configuration and alternate setting and the sample rate (SET_CUR via
    `uh_ctl_out`). `uh_start_ep` points EP1's DMA at the audio packet buffer, polled every frame. `uh_poll` copies
    each packet into the **same ring the computer's audio uses in device mode** (`uo_ring`); mono is doubled to stereo.
  - `usb.c`: `uac_play` (which drains that ring with a drift-tracking resampler) also runs while the host streams
    (`uh_aud_on`), at a 48/44.1 step for 48 kHz interfaces.
  - An interface that has MIDI as well is taken as an audio input: the host has one IN endpoint.
  - **Received during renders.** fm1-base defers the USB poll while the audio interrupt renders (up to several
    ms). An interface sends a packet every millisecond into a one-packet buffer, so the packets that arrived during a
    render were lost, the ring ran dry and re-primed (~12 ms of silence): choppy audio in host mode. The receive
    alone (`usb_host_audio_poll`) now also runs from the nested 2 kHz tick, as JIANT FM fixed it in V10.6c.
  - **The interface's measured rate.** The reader's base speed is the frames arriving per frame played, averaged
    over ~1.5 s (`uh_rate`), starting from the rate asked for. An interface that refuses or ignores SET_CUR is
    followed anyway; the fill-level steering trims around it.
  - The header shows the input's packets per second (1000 when every one arrives) and, when there are any,
    dropouts per second.
- Because the audio arrives on the computer's path, fm1-base's **`APP_USB_ROUTE`** hands it to the app unchanged
  (`plat_usb_audio_in()` during `app_render`). Either source works: an interface in host mode, or a computer in
  device mode.
- `patches/fm1-base/0001-usb-host-audio.patch` adds `USBH_MSG_AUDIO` to `plat.h` and calls `usb_host_audio_poll`
  from `main_fm1.c`'s TIMER5 while the audio renders.

Behaviour kept from upstream:

- **Power-on is always USB device mode.** Host mode is OPTIONS' INPUT, at run time, and never saved, so the installer and
  updates always work. This is a hard invariant.
- While host mode is on there is no USB connection to a computer.
- The FM-1 does not power its USB port: the interface needs its own supply or a powered hub.

## 3. Memory

| What | Size | Where |
| --- | --- | --- |
| Grain buffer: 131,072 int16 samples, mono | 256 KiB | pool |
| Drawing canvas (240 × 80 px, RGB565) | 37.5 KiB | pool |
| Reverb (16,384 int16) | 32 KiB | pool |
| Delay line (32,768 int16) | 64 KiB | RAM |
| fm1-base's USB input block, misc. | ~2 KiB | pool |
| Engine state (24 grains, 24 birds, feedback line) | ~2 KiB | RAM |
| User presets as shown: 16 names and which slots are used (the values stay in flash; a load or save reads the 868-byte bank onto the stack) | 162 B | pool |
| A preset's glide (from, to, timing) | ~220 B | RAM |
| The LFO, DRIVE and CHORUS state | ~60 B | RAM |
| The engine's code (all of `grain.c`'s unit but `fl_shape`) | 26 KiB | RAM code (.app_ram) |

As built: pool 335,788 of 344,064 bytes (fm1-base keeps 8 KiB spare: 8,276 left), RAM 97,896 of 98,304, RAM code 31,496 of 32,768 (fm1-base's own 4.9 KiB, the engine's 26 KiB). Memory is now nearly full. A new large buffer needs
something given back (the delay line could halve to 0.37 s, or the canvas shrink); more engine code than ~1.3 KiB
needs some of it left in the flash (as `fl_shape`).

**The engine runs from RAM.** Run from the flash (XIP, through its cache), the render slowed in bursts to two or
three blocks' time with an audio interface in host mode (DEEP, VAST, SWARM: dropouts every ~10 s, XR climbing; the
engine's usual ~35–50% then 100–290%): the USB host's code, run 10,000 times a second in TIMER5, took the cache's
lines and the engine waited on the flash. The PC, and the FM-1 with the same audio from a computer, never showed it.
In RAM the slowest block stays under ~80% with the interface. fm1.toml's `ir_pass` (`app/tools/ram_engine.py`)
puts each function of `dsp/grain.c`'s unit in fm1-base's `.app_ram` section (plat.h `PLAT_RAM_CODE`) but `fl_shape`
(6 KiB, past the room; FORM's shapes), which `fl_point` calls through a pointer (`GR_FAR`, allowed in fm1.toml's
`ram_code_allow`); `fl_sin`, `fl_cos` and `fl_sqrt`, which it calls back, are always inlined. RAM code calls nothing
in the flash (fm1-base checks the disassembly), so `gr_process` copies a trigger's parameters word by word, not by
memcpy, and app.c calls the engine through pointers (`PLAT_FAR`: a direct call from the flash does not reach).

The buffer's **quality** setting trades bandwidth for length: FULL 2.97 s, HALF 5.94 s (samples averaged in pairs),
LOFI 11.9 s (fours). Changing quality clears the buffer. Until the buffer is full (after power-on or a quality
change), POSITION and WIDTH are scaled to the part recorded so far, so the grains never read silence.

## 4. The engine (`app/dsp`)

Portable C with no hardware access, built as an -O2 unit of the firmware and by the PC tests.

```
input (USB, 24-bit stereo) ─► mono, 16-bit ─► + feedback ─► record at 1/1, 1/2 or 1/4 rate ─► ring (256 KiB)
                                                  ▲                                            │
                                          soft-limited, low end cut               grains read it (cloud_dsp.c)
                                                  │                                            │
                                              wet mono ◄── 24 grain voices ◄── each started from the next bird
                                                                │                          of the flock (flock.c)
                                     dry/wet crossfade ─► limiter ─► MASTER ─► out
```

- **Grains**: `cloud_dsp.c` is Mutable Instruments Clouds' granular player in fixed point, as KARMA ported it (MIT).
  Up to 24 grains (GRAINS caps it at run time, default 16). It keeps Clouds' scheduling: DENSITY's noon is silence,
  the right half random grains, the left half grains at a steady rate. SIZE runs 10 ms to 0.73 s (Clouds' fixed-point
  limit is just under 32,768 samples).
- **Grain envelope** (replaces Clouds' TEXTURE, which only morphed a symmetric window from clicky slab to bell):
  **FADE IN** and **FADE OUT** are each fade's share of the grain (0 = instant; if they add up past 100 % they are
  scaled to share it), and **CURVE** bends both from linear to cosine. A short fade in with a long fade out gives
  plucked grains; the reverse gives swells that cut off. Computed per sample in fixed point inside `cl_play`
  (`CL_FADES`); the levelling's allowance for overlapping grains follows how much of the grain fades.
- **The murmuration** (`flock.c`): 24 birds, one per grain slot, fly in a 2-D space: x across the selected window of
  the buffer (POSITION ± WIDTH/2), y across the stereo field (scaled by SPREAD). Each new grain takes the next bird in
  turn, so its start position and pan come from where that bird is. The birds follow Reynolds' boids rules
  (cohesion, alignment, separation), plus a wandering attractor, a turning force that makes the flock wheel, soft
  walls and a little noise. **SWIRL** scales the forces and top speed: 0 freezes the flock's shape, 1 makes it fast
  and restless. The weights were tuned by eye on `tests/render`'s flock trace into a loose, wheeling sheet that
  stretches and compresses. Cost: one update per 128 frames (~344 Hz), O(n²) separation over 24 birds. STARLING
  (the default species) flies by its own rules instead, after Hemelrijk's StarDisplay model (see SPECIES).
- **FORM** (the flock in 3D): the birds get a depth. The first eighth of the knob draws them from the free flock into
  a formation; the rest morphs continuously through **SPHERE** (a Fibonacci spiral), **TORUS** (a coil five times
  round a ring), **HELIX** (two strands), **KNOT** (a trefoil), **CUBE** (corners, edges, faces), **LISSAJOUS**
  (3:2:5), and five that move within themselves as well: **WAVE** (a 6×4 sheet, a ripple running across it),
  **GYRO** (three crossed rings, each spinning its own way), **BLOOM** (six petals, cupping open and closed),
  **VORTEX** (a spinning funnel, faster at its narrow end) and **GALAXY** (a two-armed spiral disc, its arms winding
  and unwinding); and four more: **HYPER** (a tesseract turning through the fourth dimension, seen in perspective
  from it, so its inner and outer cubes trade places), **ICOSA** (a breathing icosahedron, a smaller one spinning
  inside), **MOBIUS** (a Möbius strip, the birds running along its two edges and swapping through the twist) and
  **HOPF** (three linked rings of the Hopf fibration, turning in 4D so they slide through one another). The view
  draws the birds alone, no lines. The birds flow along the curves, and the formation tumbles about three axes and is seen in perspective,
  all at SWIRL's pace (at SWIRL 0 it holds still, but still forms). Each bird is pulled to its place in about 25 ms,
  the boids' own forces giving way. The projection is what sounds: x where in the window the grain reads, y its
  pan, and **depth its level** (near 1.0, far 0.6), so a turning shape brings grains forward and back. FORM 0 is
  the free flock exactly, flat and at full level. The view draws near birds bigger, far ones dimmer.
- **MODE** (the MOTION page): **MURMUR**, the flock above (FORM and MORPH apply only here), or **FWD** / **REV**,
  plain scanning granular: a playhead sweeps the window, FWD from its oldest edge to its newest and round again, REV
  the other way, one sweep in **SPEED**'s time (20 s to 0.2 s). The birds are a field of stars round it, SWIRL the
  field's width (0 a tight playhead; curved so it opens fast: half the window by 0.2, most of it at the default 0.4,
  the whole window either side at 1): each star at a random place and pan, and at
  its own speed, up to 0.7 of the playhead's faster or slower (and a drift of its own, so a slow sweep still moves),
  so the field shifts against itself like flying through stars, never a grid moving as one. The fast ones are near
  (drawn larger, their grains full), the slow ones far (smaller, dimmer, their grains down to 0.7). A star that
  leaves the field comes back at its other edge as a new one: a new pan, speed and depth. Each grain still plays
  forwards: only where grains start moves. The stars show the playhead (no line is drawn).
- **SCATTER** (FLOCK K4): each grain's start drawn at random along the path, fresh for every grain, so no pattern
  repeats. FWD/REV: up to half the window either side of its bird along the travel, with a pan drawn toward a random
  one. A formation: a point along its own path near the bird's (up to half the path away: further along the coil,
  the knot, the strand), turned and projected as the birds are. The free murmuration: up to half the window either
  side of the bird. This is murmur's spray (Granulator II's and the GR-1's Spray, Beads' per-grain randomness): every
  grain is cut fresh from the live buffer when it starts, but without it each one starts exactly at its bird, and a
  bird moves little in a grain's time, so a bird's grains repeat nearly the same slice. It defaults to ±8 %; 0 is
  each grain exactly at its bird.
- **MORPH**: the flock wanders between the formations and the free flock by itself. It picks any other state at
  random, glides straight there (eased in and out, not through the formations between, as FORM's knob does), holds
  it, then picks again. Turned up, the holds shorten from ~12 s to ~1 s and the glides from ~6 s to ~1 s (each hold
  ±40 %). 0 is off (FORM rules). It runs whatever SWIRL is: SWIRL moves the shapes, MORPH changes them. The view
  names the formation it is in.
- **Glides**: PITCH glides (~150 ms) from the knob, and the grains already sounding retune along it
  (`CL_RETUNE`), each keeping its own DETUNE, never sped past the newest sample. POSITION and WIDTH glide ~60 ms.
  MIX, FEEDBACK, the reverb's amount and the delay's time glide too.
- **SPECIES** (FLOCK's second row; MODE MURMUR; it gives way as FORM draws the flock into a formation): how the free
  flock flies, after what is known of each species' flocks (docs/SOURCES.md 19), simplified. **STARLING**: the
  murmuration, flown by the rules of Hildenbrandt, Carere and Hemelrijk's StarDisplay model (docs/SOURCES.md 21),
  flat and simplified for 24 birds. Each bird heeds its 6.5 nearest neighbours however far they are (Ballerini's
  topological range, by a radius each bird adapts). It keeps apart from them (all round, a half-bell falling from a
  hard core), aligns with and is drawn to those it can see (not the 90° behind it), drawn the harder the further out
  at the flock's edge it is (so the edges are dense). It flies at a cruise speed and turns by banking: the steering's
  sideways part rolls it (quickly in, slower back to level, quicker the faster it flies) and the bank's lift turns
  it, so turns lag and sweep through the flock. A roost round the wandering attractor turns back the birds heading
  out of it. Tuned on `tests/render`'s trace: polarisation ~0.85 (real starlings ~0.96; the old boids flock ~0.8),
  out of sight ~10% as before. The radius and the bank use GOOSE's two per-bird arrays (reset when the species
  changes): no RAM. Each bird reacts every fourth flock step (~12 ms; StarDisplay's reaction time is 50 ms), a
  quarter of them each step, its steering kept meanwhile in FWD / REV's two per-bird arrays (unused while the flock
  flies): working out all 24 every step cost the render ~35% more than the boids (on the PC), enough with USB host
  input (its receive runs in the render) to overrun and drop packets on the FM-1; now as the other species. Alignment sums the neighbours' velocities (all near the cruise speed) instead of each one's heading, a square root a neighbour saved: on the FM-1 STARLING is now the lightest species (the engine's slowest block ~17–24% of its time, STATUS' PK; the others 19–25%). Pearce et al.'s projection rule (steering toward the flock's edges against the sky) was read and
  left out: it sorts each bird's view every step and its findings are for flocks of hundreds. Every 4–10 s, an
  agitation wave, a band of birds skittering side to side that sweeps across the
  flock (its grains flutter across the stereo field). The skitter (~6 Hz) and GOOSE's arms each have their own phase,
  wrapped at 2π. Both once took it from the species' clock times a rate, and `fl_sin` brings its argument in one turn
  at a time, so the longer the clock ran, the more each read cost: on the FM-1, VAST (these waves at full tilt) overran
  after ~10 minutes of play. The clock is kept under 256 s, and the times read against it (the next event, DUNLIN's
  turn) move with it. At 65,536 s a float's step is 7.8 ms, more than twice the flock's 2.9 ms step, so adding it
  changed nothing: the clock used to stop there, after ~18 h, and the waves and turns stopped with it. **DUNLIN**: tight and fast, turning all at once every 1.5–3 s:
  one bird turns and the turn spreads from it through the flock in under half a second; each bird flashes (its grains
  louder, from 0.7) as it turns. **GOOSE**: passes. A loose V (uneven spacing, each follower drifting lazily from its place, the arms opening and closing out of step) comes in from off the window on one side, flies straight across it on a gentle slant up or down the stereo field, and off the other side; a second or two after the last bird is out (silent then) it comes back the other way, as if it had turned round out of sight. FORWARD (toward the newest) then back, in turn, SWIRL their speed (a pass in ~10 s to 2 s). At each turn the lead passes on: the front bird of one arm (each arm in turn) takes the point, that arm moves up a place and the old leader goes to its back, no bird changing sides. GOOSE leaves the window whatever BIRDS says; the
  grains come down the V from its point, arm by arm, like wingbeats rippling down it (a strum). **PIGEON**: a fixed
  hierarchy, bird 0 leading, each other bird following the one above it (a binary tree), so a move echoes down the
  ranks. **JACKDAW**: mated pairs, each odd bird beside the even one before it: grains in twos, a little apart.
  **SWALLOW**: a funnel, circling faster as it spirals in, down to the roost (the grains drawn to one place) over
  ~10 s, then out again in ~3. SWIRL sets their pace as it does the flock's. Switched at once (a preset's glide
  doesn't blend it). `tests/grain_test` runs each: it sounds, stays mostly in sight, the jackdaws pair up, the
  funnel narrows.
- **GAIN** (GLOBAL; `gr_params_t.gain`, linear, up to ×16): the input scaled before anything else reads it (the
  buffer, the level meter, the dry signal), slid per chunk, saturated at 24 bits. The panel's −24 to +23.6 dB, 0 dB
  in the middle.
- **FX on the cloud** (the wet signal, so MIX still sets dry against all of it; FEEDBACK takes the cloud before
  them):
  - **DETUNE**: each grain's own random pitch, up to ±100 cents (curved: half the knob is under 25 cents). Set per
    grain through `CL_GRAIN_RATIO`, which also keeps a detuned grain from reading past the newest sample.
  - **DELAY** (`echo.c`, murmur's): a mono line of 32,768 int16 samples (0.74 s), the right channel 11 ms later for
    width. TIME glides (~60 ms, tape-like), REPEATS up to 0.95 round a soft-limited loop, TONE a low-pass in the loop
    (600 Hz to 16 kHz), LEVEL how much is added.
  - **REVERB** (`reverb.c`): Clouds' reverb (MIT), the Griesinger/Dattorro topology with Clouds' delay lengths and
    modulation, ported to C. REVERB is Clouds' amount (× 0.54), DECAY its time (0.35–0.98), DAMP its loop low-pass.
  - **DRIVE** (`fx.c`, murmur's; before the delay and reverb): the cloud through a gain of 1 + 39 × DRIVE² into
    TYPE's curve: SOFT (x / (1 + |x|)), HARD (a clip), FOLD (a triangle wavefolder), BITS (bit depth and sample rate
    crushed together). TONE is a one-pole low-pass after it (800 Hz to 16 kHz); LEVEL crossfades it in, trimmed to
    sit near the clean level.
  - **CHORUS** (`fx.c`; after the delay): a tap on the delay's line (no buffer of its own) at 12 ms ± DEPTH × 8 ms,
    swept by a sine at RATE (0.05–5 Hz), the right channel a quarter turn behind. It needs the delay line: off while
    the delay is. MIX adds it.
- **LFO** (its own page; the app's, per frame): RATE 0.02–10 Hz, SHAPE SINE, TRI, SAW, SQUARE, S+H (a new
  random value each cycle) or DRIFT (glides between random values), DEPTH up to ± half the range round the knob's
  value, DEST any of the sound's parameters (not the switches, GAIN or QUAL), or GRAIN LVL: the cloud's level before its FX
  (`gr_params_t.level`, slid per sample so a SQUARE doesn't click), full at the LFO's top and down by DEPTH at its
  bottom, a tremolo the reverb and echoes smooth over. The knob shows where it is set, the
  sound follows the LFO. Off at DEPTH 0.
- **Feedback** follows Clouds: `in += fb × (SoftLimit(1.4 × fb × cloud + in) − in)`, with the cloud's low end cut
  first (20–120 Hz, rising with the amount, as KARMA does).
- **Output**: dry and wet crossfade (`1 − (1 − m)²` / `1 − m²`, both 3/4 at noon), then a limiter that is
  transparent below −2.5 dB, because grains reading the same sound add up coherently.
- **Pitch**: −48 … +48 semitones (PITCH knob, plus a held note's interval for its grains), fractional, read at the grain's start.
- **Held notes** (keys, MIDI; up to 6): while one is held, grains stream at its pitch, one every half SIZE (about two of its own at once; the first at once), alongside the cloud at PITCH; the engine asks for each as a trigger and gives that grain the note's speed (`grain_ratio`). With DENS at NONE only the notes sound. **KEY SCALE** (OPTIONS) maps the panel's keys a step each from C4 (the sound's own pitch) through CHROM, MAJOR, MINOR, PENTA, MIN PENTA, or the intervals 4TH+5TH and 5TH+OCT; MIDI notes snap down to it. The scales suit a sound on one key centre (a drone, a note); the intervals stay consonant with anything, a chord or a progression too, since a grain is the sound moved whole.

### Changes to the imported `cloud_dsp.c` (listed in its header)

1. `CL_FLOCK_NEXT(pos, pan, slot)`: a hook so the includer chooses each grain's position and pan.
2. A fix to the grain cap: with the cap below the compiled maximum, the free slots it withheld were counted as
   sounding grains, so the scheduler thought the target was met and started none. Found by `tests/grain_test.c`.
3. `CL_FADES`: the grain envelope above, in place of the window's slab-to-bell morph. Then `CL_GRAIN_RATIO`
   (DETUNE), `CL_RETUNE` (sounding grains follow the pitch glide) and a level argument to `CL_FLOCK_NEXT` (FORM's
   depth).
4. `CL_MULS` / `CL_MULU`: every 64-bit multiply through `noinline` helpers, and the levelling in float, for the
   FM-1's CPU fault (felucca-bsp docs/CPU.md).
5. A fix to the steady rate: its count of samples since the last grain (`phasor`) ran on while no grain was wanted
   (DENS just left of noon), overflowed after ~13.5 hours and wrapped negative. No steady grain then started for as
   long again. It is now held under the overflow. Found in review; `tests/grain_test.c` checks it under the sanitizer.

## 5. Controls and screen

| Control | Function |
| --- | --- |
| K1–K4 | the page's four parameters |
| SELECT encoder | scroll the pages, in the panel buttons' order: **GRAIN** (POS, SIZE, DENS, PITCH), **FX** (rows: REVERB — DETUNE, REVERB, DECAY, DAMP; DELAY — TIME, REPEATS, TONE, LEVEL; DRIVE — DRIVE, TYPE, TONE, LEVEL; CHORUS — RATE, DEPTH, MIX; ARP — RATE, INTERVAL, DIR), **FLOCK** (rows: WIDTH, SWIRL, SPREAD, SCATTER; SPECIES), **ENV** (FADE IN, FADE OUT, CURVE, GRAINS; the envelope drawn under them), **LFO** (RATE, DEPTH, SHAPE, DEST), **MOTION** (MODE, SPEED, FORM, MORPH), **GLOBAL** (GAIN, FDBK, MIX, QUAL) |
| header | the preset's name (* once changed); on the right the page and its row (FX DRIVE), and the USB input |
| FX, SEL, ENV, LFO, EDIT, GLO | a page each, left to right as the pages run (HOME the first, GRAIN): FX → FX (again: its next row), SEL → FLOCK, ENV → ENV, LFO → LFO, EDIT → MOTION, GLO → GLOBAL. The current page's button is lit |
| ALGO encoder | the page's rows of four, down and up (a page with more than one shows a mark a row down its right edge, this one lit). FLOCK has two, FX five |
| PRESET encoder | the next (or previous) preset, round: what it steps through is OPTIONS' PRESETS |
| REC | FREEZE (the buffer stops recording; the flock keeps playing what it holds) |
| PLAY | one grain now |
| ARP | **ARP** on/off (lit while on); its settings are FX's ARP row: **RATE** GRAIN (each new grain the next step) or 0.1–20 Hz (a clock, a step every 10 s at the slowest; each new grain takes the step it is on), **INTERVAL** the notes up from the grain's pitch: OCTAVE (0, 12), 2 OCT (0, 12, 24), 5TH (0, 7, 12; the default), 4TH (0, 5, 12), MAJOR (0, 4, 7, 12), MINOR (0, 3, 7, 12), SUS4 (0, 5, 7, 12), MAJ7 (0, 4, 7, 11, 12), MIN7 (0, 3, 7, 10, 12), PENTA (0, 2, 4, 7, 9, 12), **DIR** UP, DOWN, UP+DN (the ends not twice; the default) or RANDOM (any other step next). The cloud's grains and a held note's alike, so the cloud plays the live sound as an arpeggio. On/off is kept; the row is the sound's (presets keep it) |
| SEQ | **RANDOM**: every parameter to a random value, glided to as a preset is (the header: RANDOM). GAIN and QUAL are kept (QUAL would clear the buffer); DENS stays away from noon (no new grains), PITCH is an interval (0, ±5, ±7, ±12, ±19, ±24), MIX at least half wet, FDBK under 60 %, GRAINS 4 at least |
| HOME | tap: back to the GRAIN page (on OPTIONS: back; lit while they show). Hold: **OPTIONS** — SELECT a row, any knob its value, HOME (or a page's button) back: **INPUT** COMPUTER/INTERFACE (USB host mode, for an audio interface plugged into the FM-1; never saved), **BIRDS** FREE/INSIDE (the free flock may swoop out past the window's edges, unseen and silent till it returns; or is kept inside, turning back before them), **COLOR** GREEN/AMBER/CYAN/RED/MONO (the screen's accent, fm1-base's themes; kept), **SAVER** OFF/FLOCK/WAVE+FLOCK/FULL (after SAVER AFTER with no key, button or knob touched — MIDI does not count — the whole screen shows: FLOCK, the birds alone; WAVE+FLOCK, the birds over the window's stretch of the buffer, its waveform the screen's height; FULL, the view itself, all of the buffer with the window on it and the flock; the next touch only wakes it), **SAVER AFTER** 10 s/30 s/1/2/5/10 min (30 s at first; kept in what was the settings' padding, so MRMF stays), **KEY SCALE** CHROM/MAJOR/MINOR/PENTA/MIN PENTA/4TH+5TH/5TH+OCT (the keys a step each through it), **PRESETS** FACTORY/FACTORY+USER/USER/USER+FACTORY (what the PRESET knob steps through, in that order), **GLIDE** OFF/0.5–10 s (a preset's values glide there, eased; OFF: at once), **RESTORE** ON/OFF (power-on as it was left, or as MURMUR), **MIDI CH** ALL/1–16, **STATUS** (read only: the render's CPU load, PK the engine's slowest block in the last second as a share of its time, audio dropouts (XR) and flash erases that held the sound (H), since power-on), **VERSION** (read only: the firmware's, `tools/build.sh --release 0.1.1-beta`'s 0.1.1-BETA, DEV without `--release`; also under the name on the boot screen). Six rows show at a time, scrolled |
| keys | held: grains stream at the key's pitch (C4 the sound's own), alongside the cloud; a chord plays each note (up to 6). OPTIONS' KEY SCALE maps them |
| OCT− / OCT+ | the keys' octave |
| SAVE | the **user presets**, listed (SAVE lit while they show): SELECT a slot (U01–U16), PLAY loads it, OCT− deletes it (OCT− again confirms; anything else keeps it), SAVE again names it and saves there. Naming: the keys type A–Z from F3 and a space on the top key, K1 turns the letter under the cursor through A–Z, 0–9 and `-+.!#&'/`, K2 moves the cursor, OCT+ erases the letter before it; SAVE saves (over one in use, as the screen warns), HOME goes back to the list unsaved. HOME leaves the list; a page's button goes to its page. The help shows each button in brackets, highlighted, before what it does ([SAVE] SAVE); each help line spread evenly from edge to edge (the list's three on one line; naming's two to a line; OPTIONS' [SELECT] ROW [KNOB] VALUE [HOME] BACK) |
| MIDI | notes as keys (note-off lets go; snapped to KEY SCALE); CC 20–47 the parameters (POS, SIZE, DENS, PITCH, FADE IN, FADE OUT, CURVE, GRAINS, WIDTH, SWIRL, SPREAD, SCATTER, MODE, SPEED, FORM, MORPH, DETUNE, REVERB, DECAY, DAMP, TIME, REPEATS, TONE, LEVEL, GAIN, FDBK, MIX, QUAL), CC 48 SPECIES, CC 49–59 DRIVE, TYPE, TONE, LEVEL, CHORUS RATE, DEPTH, MIX, LFO RATE, DEPTH, SHAPE, DEST, CC 60–62 ARP RATE, INTERVAL, DIR; CC 64 FREEZE; program change 0–9 the factory presets, 10–25 the user slots |

**Presets.** Ten factory presets (each the defaults and what it changes): MURMUR (the defaults), VAST (the longest
grains at LOFI's 11.9 s, the window whole, reverb and delay at their most), SHIMMER, GLASS, DRIFT, TIDE, PULSE, SWARM,
ORBIT, DEEP; and 16 user slots (`OBJ_PRESETS`). A load glides every parameter but MODE, QUAL, SPECIES, the DRIVE's TYPE and the LFO's SHAPE and DEST (which switch at once) and GAIN (the source's, not a
preset's: kept)
from where it is to the preset's over GLIDE, eased in and out; a knob turned meanwhile takes that parameter out of the
glide. The header names the preset loaded, with `*` once anything has changed. **LAST**: the sound, the options and
the preset loaded are saved when SAVE is pressed (opening its list), and only then: a save erases a flash sector, which holds everything ~1 ms at a time, and in host mode that lost one of the interface's 1 ms packets (DROP 1), so murmur never saves by itself. Power-on restores them unless RESTORE is off. The name entry takes ideas from norns' text entry (an
encoder through the characters) and the Deluge's typing on its pads (docs/SOURCES.md 17, 18).

Screen (240 × 240): a header (the preset's name, USB input state, messages); **the murmuration view** (the whole buffer as a
waveform, oldest left and now right, the window shaded, the birds as dots, glowing while their grains
sound: lit white as a grain's envelope rises, fading back to grey over ~1 s, so quick grains swell rather than flicker), redrawn at about 30 fps; the page's four parameters; and a footer (input level, buffer length, key
SCALE (lit while notes are held), octave, grains sounding, FROZEN/LIVE).

## 6. Testing

- `tests/run_tests.sh`: engine tests with ASan/UBSan (silence in gives silence out, dry passthrough is bit-exact at
  MIX 0, wet level, FREEZE, DENSITY's noon, determinism, the flock staying inside its window and moving only with
  SWIRL, singing birds matching sounding grains, every quality, sound from the first half second, extreme pitch and
  feedback staying in range, STARLING's waves and DUNLIN's turns still coming after 20 hours). Run in CI on every push.
- `build/tests/render IN.wav OUT.wav name=value … flock=trace.csv`: the engine over a WAV file on a PC, with an
  optional trace of the birds for plotting.
- felucca-bsp's `tests/run_usb_host_tests.sh` models the USB host (including the host + audio build) and checks the
  device descriptors byte for byte; run it after changing the patch.

## 7. Status and next steps

Done: engine and tests; murmuration; app (controls, screen, settings, MIDI); host-audio patch; build scripts and CI.

Not yet done:

1. **First firmware build**: `tools/build.sh` in WSL, or the CI workflow's manual run.
2. **On hardware**: boot, the screen, then input from a computer (device mode), then from an interface (OPTIONS' INPUT).
   Measure the audio interrupt's load at 16 and 24 grains; lower the GRAINS default if needed. KARMA measured
   overloads at 16 grains alongside its other engines, but murmur runs nothing else.
3. Then: Clouds' diffuser and reverb (MIT) on the wet signal; reversed grains; scale-quantised pitch; grains
   synced to MIDI clock; stereo recording at HALF quality.
