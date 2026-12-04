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
| 1 | [JIANT BYTE](https://github.com/juanjiant-bit/JIANT-BYTE) | Juan Ignacio Antonucci (Juan Jiant); Felucca base by Leo Kuroshita | GPL-3.0-only | `94f8ac9761ea2b8af58c17686682c4b8e5e12856` | Base: HAL, boot, loader/OTA, USB device + host, `uac_fir.h`, build tooling | ✅ import | — (planned) |
| 2 | [JIANT FM](https://github.com/juanjiant-bit/JIANT) | Juan Ignacio Antonucci | GPL-3.0-only | `05f95b9e383b743fda10a69764730b963e85bdc3` | Reference: USB HOST audio-interface input (V10.53/V10.57), `eng_grain.c` (ideas: TRAVEL modes, shimmer feedback) | ✅ import / reference | — |
| 3 | [Melodee](https://github.com/keremimo/melodee) | Kerem Kilic (Ellic Studio); USB host enumeration by recursivefieldinstruments | GPL-3.0-only | `73b54d4946c945a17b28bd99462dbaa07afecca2` | Origin of `usb_host.c` (via JIANT); dual-core audio worker (reference) | ✅ import (via #1) | — |
| 4 | [Felucca](https://github.com/hugelton/Felucca) | Leo Kuroshita (Hügelton Instruments) | Code GPL-3.0-only, plus a section-7 permission for the Felucca Assets | — | Root of the HAL/boot/loader in #1, #2, #3, #5 | ✅ code. ⚠️ **Felucca Assets are all rights reserved** (`assets/icons.png`, `docs/panel.jpg`, the Hügelton Sample Pack / `gen_waves.py` output). Do not import them. | — |
| 5 | [KARMA](https://github.com/eatyourgreensstudio-dotcom/karma-fm1) | Ariel Muchnik (per its LICENSING.md); a SLOOP/Felucca fork | GPL-3.0-only, except `cloud_dsp.c` (MIT, Emilie Gillet) | `de402c47a81ce0877b0da9179236ade97ea0bb51` | `firmware/src/cloud_dsp.c`: Clouds' granular player in fixed point (MIT). `cloud.c` (GPL): µ-law ring, CPU overload grain cap, feedback, FREEZE | ✅ import | — (planned) |
| 6 | [Mutable Instruments eurorack](https://github.com/pichenettes/eurorack), `clouds/` | Emilie Gillet | MIT (STM32 projects' code); hardware CC-BY-SA-3.0, not used | `f4cfa7697095a28d292bff758beb51deb49b5a86` | Float reference for #5: `granular_sample_player.h`, `grain.h`, `mu_law.*`, `fx/diffuser.h`, `fx/reverb.h`, `wsola_sample_player.h`, `looping_sample_player.h` | ✅ import (MIT notice kept) | — |
| 7 | [GrainBrick](https://github.com/ETRNLIAM/GrainBrick) | ETRNLIAM | **No open-source license.** "Original application code is not currently licensed as open source" (README). Repo holds only a README; binaries in Releases. | — | Feature ideas only (from its README: LIVE mode, rhythm/slice patterns, harmonic scale quantise for grains, tempo-synced grains, MIDI clock) | ⛔ **ideas only, no code or assets** | — |
| 8 | [GrainFrog](https://github.com/sashaagafonoff/GrainFrog) | sashaagafonoff | MIT | not read yet | Libretro granular core "inspired by GrainBrick". Possible reference | 🔍 not reviewed | — |
| 9 | [m-vave/fm1_open](https://github.com/m-vave/fm1_open) | M-VAVE | APP: GPL-3.0 + SDK linking exception. Engine: binary SDK with separate terms | (local clone) | Not used: no USB host. Hardware reference only | — | — |
| 10 | JieLi AC79 SDK `AC79NN_SDK_V1.2.1` (gitee Jieli-Tech/fw-AC79_AIoT_SDK) | JieLi Technology | Apache-2.0 | `d179b4484759423312073f5fbb232501aa491047` | 3 files packed into `.fwsc` (`uboot.boot`, `cfg_tool.bin`, `cfg/eq_cfg_hw.bin`), fetched at build time, not in tree | ✅ (ship Apache-2.0 text) | — (planned) |
| 11 | JieLi pi32v2 toolchain (clang 4.0.1) | JieLi | Toolchain, not distributed | — | Build only | — | — |
| 12 | fm1-clk320-probe by curist | curist | MIT | — | Arrives with JIANT's HAL (`fm1_clk320.h`) if imported | ✅ if imported | — |

### Notes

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
