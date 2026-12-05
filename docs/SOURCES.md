# Sources and licenses

Every outside source murmur reads, imports or takes ideas from, with its license and how we may use it. Add an entry
**before** importing code, and update its "Used in murmur" column when files land. The release's credits and
LICENSES/ folder are built from this file.

murmur is **GPL-3.0-only**. Rules:

- GPL-3.0(-only) code: may be imported. Keep the original copyright and SPDX headers. Mark our changes with a
  "Portions Copyright (C) 2026 … (murmur)" line.
- MIT / Apache-2.0 / MPL-2.0 code: may be imported into the GPL-3.0 whole. Keep the file's own license notice in the
  file, and ship the license text in `LICENSES/`.
- No license, or "all rights reserved": **ideas only**. No code, assets, text or UI art copied. Credit as inspiration
  if wanted.
- Assets (fonts, icons, samples) are checked separately from code. Several FM-1 firmwares hold assets under
  different terms than their code.
- Trademarks (Mutable Instruments, Clouds, Erica Synths, M-VAVE, …) only to say where code comes from. No affiliation
  or endorsement is implied.

## Log

Retrieved 2026-12-04 unless noted. Commits are the ones read.

| # | Source | Author | License | Commit | What we take | Status | Used in murmur |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | [JIANT BYTE](https://github.com/juanjiant-bit/JIANT-BYTE) | Juan Ignacio Antonucci (Juan Jiant); Felucca base by Leo Kuroshita | GPL-3.0-only | `94f8ac9761ea2b8af58c17686682c4b8e5e12856` | Read for its USB host audio code (same as #2's) | ✅ reference | Superseded as base by #13/#14 |
| 2 | [JIANT FM](https://github.com/juanjiant-bit/JIANT) | Juan Ignacio Antonucci | GPL-3.0-only | `05f95b9e383b743fda10a69764730b963e85bdc3` | USB HOST audio-interface input (V10.53/V10.57): UAC1 descriptor parsing, SET_CUR rate, isochronous IN polling, mono→stereo, 48 kHz handling. Ideas from `eng_grain.c` | ✅ ported | `patches/bsp/0001-usb-host-audio-interface-input.patch` (`uh_parse_uac`, `uh_ctl_out`, the audio branch of `uh_poll`), credited in the patched code |
| 3 | [Melodee](https://github.com/keremimo/melodee) | Kerem Kilic (Ellic Studio); USB host enumeration by Adrien Tibi (Recursive Field Instruments) | GPL-3.0-only (Melodee); MPL-2.0 for the parts relicensed into #14 | `73b54d4946c945a17b28bd99462dbaa07afecca2` | Origin of the USB host code, now in #14 | ✅ via #14 | `platform/fm1-base/bsp/chip/usb_host.c` (fetched) |
| 4 | [Felucca](https://github.com/hugelton/Felucca) | Leo Kuroshita (Hügelton Instruments) | Code GPL-3.0-only, plus a section-7 permission for the Felucca Assets | — | Root of the HAL/boot/loader in #1, #2, #3, #5 | ✅ code. ⚠️ **Felucca Assets are all rights reserved** (`assets/icons.png`, `docs/panel.jpg`, the Hügelton Sample Pack / `gen_waves.py` output). Do not import them. | — |
| 5 | [KARMA](https://github.com/eatyourgreensstudio-dotcom/karma-fm1) | Ariel Muchnik (per its LICENSING.md); a SLOOP/Felucca fork | GPL-3.0-only, except `cloud_dsp.c` (MIT, Emilie Gillet) | `de402c47a81ce0877b0da9179236ade97ea0bb51` | `firmware/src/cloud_dsp.c`: Clouds' granular player in fixed point (MIT). `cloud.c` (GPL): knob mapping, feedback, down-sampled recording | ✅ imported | `app/dsp/cloud_dsp.c` (MIT notice kept; **modified**: the `CL_FLOCK_NEXT` hook, a fix to the grain cap's count of sounding grains, the `CL_FADES` grain envelope, and 64-bit multiplies through helpers for the FM-1's CPU fault; changes listed in its header). `app/dsp/grain.c` follows `cloud.c`'s knob mapping and feedback (credited there) |
| 6 | [Mutable Instruments eurorack](https://github.com/pichenettes/eurorack), `clouds/` | Emilie Gillet | MIT (STM32 projects' code); hardware CC-BY-SA-3.0, not used | `f4cfa7697095a28d292bff758beb51deb49b5a86` | `fx/reverb.h` and the parts of `fx/fx_engine.h` it uses; its parameter settings from `granular_processor.cc`. Reference for #5 | ✅ ported | `app/dsp/reverb.c` (C port, MIT notice kept in full, changes listed in its header). `app/dsp/grain.c` uses Clouds' reverb settings (credited) |
| 7 | [GrainBrick](https://github.com/ETRNLIAM/GrainBrick) | ETRNLIAM | **No open-source license.** "Original application code is not currently licensed as open source" (README). Repo holds only a README; binaries in Releases. | — | Feature ideas only (from its README: LIVE mode, rhythm/slice patterns, harmonic scale quantise for grains, tempo-synced grains, MIDI clock) | ⛔ **ideas only, no code or assets** | — |
| 8 | [GrainFrog](https://github.com/sashaagafonoff/GrainFrog) | sashaagafonoff | MIT | not read yet | Libretro granular core "inspired by GrainBrick". Possible reference | 🔍 not reviewed | — |
| 9 | [m-vave/fm1_open](https://github.com/m-vave/fm1_open) | M-VAVE | APP: GPL-3.0 + SDK linking exception. Engine: binary SDK with separate terms | (local clone) | Not used: no USB host. Hardware reference only | — | — |
| 10 | JieLi AC79 SDK `AC79NN_SDK_V1.2.1` (gitee Jieli-Tech/fw-AC79_AIoT_SDK) | JieLi Technology | Apache-2.0 | `d179b4484759423312073f5fbb232501aa491047` | 3 files packed into `.fwsc` (`uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`), fetched at build time, not in tree | ✅ (ship Apache-2.0 text) | Fetched by `.github/workflows/build.yml`; fm1-base's build checks their hashes |
| 11 | JieLi pi32v2 toolchain (clang 4.0.1) | JieLi | Toolchain, not distributed | — | Build only | — | — |
| 12 | fm1-clk320-probe by curist | curist | MIT | — | Not imported (it came with JIANT's HAL; murmur uses #14) | — | — |
| 13 | [fm1-base](https://github.com/charlesvestal/fm1-base) | Charles Vestal, with Leo Kuroshita and others (its CREDITS.md) | MPL-2.0 (per file); a few opt-in parts GPL-3.0-only (Link: not used) | `0a31f39f6cf4d263e34debda6ebf03375c799ffb` | **The platform**: screen, drawing and fonts, panel, LEDs, audio, MIDI, storage, the USB audio route to the app, build/package/install tools | ✅ used unmodified except one patch | Fetched into `platform/` by `tools/fetch_platform.sh` (not vendored). `patches/fm1-base/0001-usb-host-audio.patch` (MPL-2.0 file, our change published as the patch). The app follows its `template/` structure |
| 14 | [felucca-bsp](https://github.com/hugelton/felucca-bsp) | Leo Kuroshita (Hügelton Instruments); USB host by Kerem Kilic and Adrien Tibi (MPL permission in its NOTICE) | MPL-2.0 | `7a9d4da25e966b7635b6282f6da87025a4568e7e` (the one #13 pins) | Chip layer, USB device + MIDI host, update loader | ✅ used, patched | Fetched with #13. `patches/bsp/0001-usb-host-audio-interface-input.patch` adds audio-interface input to its host (MPL-2.0 files; the patch ports GPL code from #2, so the patched files are distributed under GPL-3.0-only as part of murmur) |
| 15 | Craig Reynolds, "Flocks, herds and schools: a distributed behavioral model" (SIGGRAPH 1987) | — | Published algorithm (boids) | — | The flocking rules (cohesion, alignment, separation) | ✅ idea | `app/dsp/flock.c`, written fresh |
| 16 | Granular "spray" as a control: Ableton Granulator II (Robert Henke), Tasty Chips GR-1, Mutable Instruments Beads (per-grain randomisation) | Robert Henke; Tasty Chips Electronics; Emilie Gillet | Commercial products / their manuals; Beads' code (MIT) not read | — | The idea of a per-grain random start offset round the position, on by default | ✅ idea only, no code | SCATTER's role and default in `app/dsp/flock.c` (`flock_next`), written fresh |
| 17 | [monome norns](https://github.com/monome/norns), `lua/lib/textentry.lua` | monome and contributors | GPL-3.0 | `227aa0442181e3eab3fc189ee6b5342648ce7300` | Read for its text entry: an encoder scrolls through the characters, a key adds one, another deletes | ✅ idea only, no code | The SAVE screen's name entry (K1 scrolls the character under the cursor), `app/app.c`, written fresh |
| 18 | Synthstrom Deluge (its QWERTY keyboard on the pads, from its manual) | Synthstrom Audible | Firmware GPL-3.0; code not read | — | The idea of typing a name on the instrument's own keys | ✅ idea only, no code | The SAVE screen: the note keys type A–Z and space, `app/app.c`, written fresh |
| 19 | Bird flocking research: Ballerini et al., "Interaction ruling animal collective behavior depends on topological rather than metric distance" (PNAS 2008) and Cavagna et al. (PNAS 2010) on starlings; Storms et al., "Complex patterns of collective escape in starling flocks under predation" (Behav. Ecol. Sociobiol. 2019) and Hemelrijk et al. (2015) on agitation waves; Potts, "The chorus-line hypothesis of manoeuvre coordination in avian flocks" (Nature 1984) on dunlin; Portugal et al., "Upwash exploitation and downwash avoidance by flap phasing in ibis formation flight" (Nature 2014); Nagy et al., "Hierarchical group dynamics in pigeon flocks" (Nature 2010); Jolles et al., "Heterogeneous structure in mixed-species corvid flocks in flight" (Animal Behaviour 2013) on jackdaw pairs, and Ling et al., "Behavioural plasticity and the transition to order in jackdaw flocks" (Nature Communications 2019); accounts of tree swallow roost descents (funnel) | the papers' authors | Published research (facts and findings; no code) | — | How each species' flock moves: starlings' agitation waves, dunlin's fast turns spreading as a wave from one bird, the V with leaders swapping and flaps in phase along the arms, pigeons' leader-follower hierarchy, jackdaws flying in pairs, swallows spiralling down into a roost | ✅ ideas only, no code | SPECIES in `app/dsp/flock.c`, written fresh (simplified: not models of the papers) |
| 20 | Granular instruments' performance features (retrieved 2026-12-05): Hologram Electronics Microcosm (its Arp, Mosaic, Seq, Blocks effects; hologramelectronics.com/microcosm and reviews), Tasty Chips GR-1 / GR-MEGA (the GR-MEGA's multi-mode arpeggiator), Mutable Instruments Clouds / Beads (freeze, looping delay, slice looping), Make Noise Morphagene (splices, Organize), MXR Textures and Eventide H9000 (reverse grains) | the makers | Product pages, manuals and reviews (descriptions; no code) | — | The idea of an arpeggiator for grains: each new grain the next step of an interval pattern | ✅ ideas only, no code | ARP (`grain_ratio` in `app/dsp/grain.c`, the patterns in `app/app.c`), written fresh |

### Notes

- **GPL and JieLi's binaries.** murmur is GPL-3.0-only, so it must **not** enable fm1-base's `ble = true` or
  `wifi = true` on JieLi's stacks: those link JieLi's binary libraries, which a GPL firmware can't do without a
  section-7 permission from every GPL copyright holder (fm1-base LICENSING.md). fm1-base's own stacks
  (`ble_stack = "own"`) are MPL/GPL and fine if ever wanted. Today `app/fm1.toml` has no radio at all.
- **fm1-base's fonts** (Barlow Semi Condensed, Terminus: SIL OFL 1.1, in `assets/fonts/` with their licences) are
  rasterised into the firmware; their licence texts travel with a release (fm1-base's build copies them).
- **The flock** (`app/dsp/flock.c`) is murmur's own code. Boids are a published, freely usable algorithm (#15).
- **KARMA CLOUD.** Its `cloud_dsp.c` is Clouds' `GranularSamplePlayer` in fixed point. It keeps Gillet's grain
  scheduling (random or steady seeding, the same RNG sequence), the window morph (clicky slab → triangle → bell),
  equal-power random pan and 1/√n levelling. It differs in using 12–16 grains (Clouds: 40–64) and linear rather than
  Hermite reads. KARMA records mono 8-bit µ-law at 22.05 kHz, 32768 samples = 1.49 s, shared with its punch-in ring.
  It caps grains under CPU overload (`cl_cap`, minimum 4, recovering after ~1 s calm). Missing from it: Clouds'
  diffuser, reverb, stereo recording, and the pitch-shifter, looping-delay and spectral modes.
- **JIANT `eng_grain.c`.** GPL-3.0-only, live granular with an 8 s history, built for host ports only. Ideas: TRAVEL
  (FWD / REV / PING / RAND / STRETCH / FREEZE / KEY), shimmer feedback (+OCT / +5TH / −OCT), QUANT for grain detune.
- **GrainBrick.** Not FM-1 software; it runs on Linux handhelds (TrimUI Brick, Anbernic). Only the README is public.
  Nothing from it may be copied. Its feature list is a reference for what a performance-oriented granular instrument
  offers, nothing more.
