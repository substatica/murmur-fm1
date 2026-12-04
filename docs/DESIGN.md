# murmur design

Research notes as of 2026-12-04, plus the plan. The upstream commits referenced here are pinned below.

## 1. Platform facts

| | |
| --- | --- |
| SoC | JieLi AC79 family (WL82), dual-core pi32v2, 360 MHz stock (320 MHz is JieLi's rated clock; JIANT offers the switch) |
| RAM | ~512 KiB on-chip SRAM (`0x01C00000..0x01C80000`). **No PSRAM.** |
| Flash | XIP from `0x02000120`, app slot ~584 KiB (`0x8EA90`) in JIANT's map |
| Audio out | I2S at ~44,117.6 Hz (not locked to USB's 44,100). The engine runs at nominal 44.1 kHz. |
| Toolchain | JieLi clang 4.0.1 for pi32v2, **Linux x86-64 only** (`tools/get_toolchain.sh` in JIANT). We build in WSL Ubuntu locally and in GitHub Actions (ubuntu-24.04), as JIANT's CI does. |
| Packaging | `.fwsc` = app + update loader + 3 files from the JieLi AC79 SDK (Apache-2.0, `AC79NN_SDK_V1.2.1`) |

The official `m-vave/fm1_open` SDK (Windows toolchain 2.5.3, binary engine `libfm1_engine.a`) has **no USB host
support**, so we do not use it as the base.

## 2. Where USB host audio input comes from

- **Melodee** (`keremimo/melodee`, `firmware/src/usb_host.c`): USB host enumeration for USB-MIDI keyboards (enumeration
  originally contributed by recursivefieldinstruments). Register sequences follow the AC79 SDK's USB0 host code.
- **JIANT FM V10.41** took Melodee's `usb_host.c`, made it input-only, and in **V10.53** added the audio-interface path:
  a UAC1 isochronous IN endpoint polled every frame, 16-bit, 1 or 2 channels, 44.1 kHz (48 kHz since V10.57, converted
  by a polyphase FIR, `uac_fir.h`). Packets go into the same ring as the "USB IN+OUT" device-mode input (`uin`), which
  `audio.c` drains with a fill-tracking linear interpolator. That interpolator absorbs the drift between the
  interface's clock and the FM-1's I2S clock.
- In JIANT, the host code lives in the **Bluetooth flash segment** (`.btapp.text`) only because JIANT's app slot is
  full. A lean murmur build can link it into the app slot normally.
- **JIANT BYTE** (`juanjiant-bit/JIANT-BYTE`) carries the same code in `firmware/src/usb_host.c` (527 lines) plus
  `usb_host_desc.h` (155 lines). This is our reference copy.

Behaviour to keep from upstream:

- **Power-on is always USB device mode.** Host mode is a runtime choice and is never saved, so the web installer and
  update path always work and a bad state can't lock the user out of reflashing. This is a hard invariant for murmur.
- While host mode is on there is no USB connection to a computer.
- The FM-1 does not drive VBUS: the interface needs its own power or a powered hub.

## 3. Memory budget for the grain buffer

With no PSRAM, the live buffer is the dominant RAM cost. A lean build (no sequencer, songs, multiple engines or large
UI canvases) should free roughly **256 KiB** for it:

| Buffer format (256 KiB) | Length at 44.1 kHz |
| --- | --- |
| 16-bit stereo | ~1.5 s |
| 16-bit mono | ~3.0 s |
| 8-bit µ-law stereo | ~3.0 s |
| 8-bit µ-law mono | ~5.9 s |

So we plan selectable **quality modes** (resolution against length), a well-known approach for hardware granular
processors with small RAM. Freezing a capture to flash (as zp12 does for samples) is a later feature.

JIANT's own `eng_grain.c` granulates live input with an 8 s history, but it is compiled only for host ports
(`FELUCCA_HOST_POWER`: emulator, Android), not for the FM-1 itself. That fits the budget above.

For comparison, KARMA's CLOUD (on the device) records mono 8-bit µ-law at 22.05 kHz into 64 KiB (1.49 s), sharing
the ring with another effect because KARMA is full. murmur has nothing else competing for RAM, so it can afford 4×
that.

## 3b. Engine starting point: Clouds' granular player

Sources and licenses: [SOURCES.md](SOURCES.md) #5, #6.

- **Start from KARMA's `cloud_dsp.c`** (MIT, Emilie Gillet; fixed-point port of Clouds' `GranularSamplePlayer`). It
  already runs on the FM-1 in the audio ISR with 16 grains, and has a measured overload behaviour (grain cap that
  sheds under load and recovers). It plugs in over a ring through `CL_RING_T` / `CL_RD`, so 16-bit and µ-law storage
  are both just a macro.
- **Upgrade it toward the original** where the budget allows, checking each step against the float reference
  (`pichenettes/eurorack` `clouds/dsp`, built on the host as KARMA's `tests/cloud_ref` does):
  more grains (24–32, one more core if needed), Hermite reads, stereo recording, full rate (44.1 kHz) in the
  high-quality modes.
- **Add what KARMA left out**, all MIT in Clouds: the diffuser (`fx/diffuser.h`), the reverb (`fx/reverb.h`), and
  possibly the WSOLA pitch-shifter / looping-delay modes later.
- **murmur's own additions** (ideas from JIANT `eng_grain.c` and GrainBrick's public feature list; no code from
  GrainBrick): playhead travel modes (forward / reverse / ping-pong / random / key-picked position), grain pitch
  played from the keys with scale quantise, shimmer feedback (octave-shifted grains fed back), and grains synced to
  MIDI clock.

## 4. Architecture

```
USB interface ─(iso IN, 1 kHz frames)─► usb_host.c ─► uin ring ─► drift interpolator ─┐
                                                                                        ▼
                                              record head ─► circular grain buffer (SRAM, quality mode)
                                                                                        │
keys / knobs / MIDI ─► params (smoothed) ─► grain scheduler ─► grain voices (N) ◄───────┘
                                                                     │
                                       feedback ◄─ mix ◄─ window × interp read, pan
                                                    │
                                                    ▼
                                    dry/wet ─► (diffuser / reverb) ─► I2S out
```

- **Core 0**: audio ISR block render (record, grain voices, mix), UI and USB main loop.
- **Core 1**: available (as in JIANT) to split grain voices if the CPU budget demands it.
- **Grain voice**: start position, playback rate (pitch), window phase, direction, pan. Window from a LUT (Hann /
  triangle / tukey / percussive). Read with linear interpolation (cubic if the budget allows).
- **Scheduler**: density (grains per second, or synced to MIDI clock), random jitter on onset, position and pitch.

### Controls (first pass, to refine on hardware)

| Control | Function |
| --- | --- |
| POSITION | how far back in the buffer grains read |
| SIZE | grain length (~5 ms … ~1 s) |
| DENSITY | grains per second / overlap |
| PITCH | grain transpose; keys play it chromatically |
| SPRAY | random position jitter |
| SPREAD | stereo spread and pitch randomisation |
| REVERSE | share of reversed grains |
| FEEDBACK | output written back into the buffer |
| MIX | dry/wet |
| FREEZE (button) | stop the record head; the cloud plays the frozen buffer |

The FM-1's 4 knobs are paged with the panel buttons; exact mapping is decided once the base boots.

## 5. Base and code import strategy

**Decision: build a lean tree, importing a minimal subset of JIANT BYTE at a pinned commit.** We won't fork the whole
firmware and strip it down: JIANT/BYTE is a full groovebox (hundreds of files, sequencer, songs, BLE, generators), and
most of it would have to go.

Import (verbatim where possible, headers kept, modifications marked):

- `firmware/hal/*` (registers, GPIO, LCD, input, audio, timers, IRQ, flash, multicore, clock)
- `firmware/crt0.S`, `firmware/app.ld` (rewritten memory map), `firmware/loader/*` (update loader, keeps updates
  working)
- `firmware/src/usb.c` (device mode: MIDI, update entry) and `usb_host.c` / `usb_host_desc.h` (host + UAC input),
  `uac_fir.h`
- `firmware/src/audio.c` I2S path (trimmed to the input ring, the drift interpolator and output)
- `firmware/src/ota*.c`, `storage*.c`, `lcd.c`/`gfx.c` (as needed), `libc.c`
- build tooling: `build.sh`, `tools/build.py`, `tools/get_toolchain.sh`, the `fm1pkg` packager

From KARMA ([SOURCES.md](SOURCES.md) #5): `cloud_dsp.c` (MIT) and, as reference, `cloud.c` (µ-law codec, grain
cap, feedback).

Written fresh: the engine around the grain player (`src/grain/*`), `src/ui/*` (murmur's screens), `src/main.c` glue,
host-side test harness. Do **not** import Felucca Assets (icons atlas, panel image, sample pack), which are all rights
reserved.

## 6. Plan

1. **Bootstrap** (this commit): repo, license, docs.
2. **Base import, passthrough**: import the subset above, build in WSL and in GitHub Actions, and boot to a test
   screen. Host mode on, the interface's input passed straight to the output.
   *Milestone: hear the interface through the FM-1.*
3. **Engine on the desktop**: `src/grain` as portable C with a host test harness (WAV in → WAV out), plus golden
   renders and a cycle-cost estimate.
4. **Engine on the device**: buffer quality modes, CPU budget per grain, voice count, second core if needed.
5. **Performance UI**: knob pages, keys for pitch, FREEZE, screen (buffer view and grain positions), MIDI CC/notes,
   presets in flash.
6. **Packaging and release**: `.fwsc`, own package identity (check The Firmware Hub catalog for collisions), web or
   CLI install, manual.

## 7. Open questions

- Package identity string (`FM-1_9xx`) for murmur: pick one that doesn't collide with existing firmware.
- Should a USB audio *device* mode input ("IN+OUT": computer or phone plays into the FM-1) also be offered? It's
  already in the imported `usb.c` and costs little.
- Is a stereo buffer worth halving the length? Decide after listening tests.

## Upstream sources

Pinned commits, licenses and what each one may be used for: [SOURCES.md](SOURCES.md). murmur is GPL-3.0-only.
