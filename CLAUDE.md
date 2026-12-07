# murmur-fm1

Live granular firmware for the M-VAVE FM-1 (JieLi AC79 / pi32v2, bare metal), an app on fm1-base + felucca-bsp.
Audio comes in over USB: an audio interface with the FM-1 as host (patched BSP), or a computer in device mode.
Design: docs/DESIGN.md. Sources and licences: docs/SOURCES.md.

## Layout

- `app/`: the fm1-base app (`fm1.toml`, `app.h`, `app.c`). `app/dsp/`: the engine (portable C, no hardware): `grain.c`
  (includes `flock.c` and `cloud_dsp.c`), shared with the PC tests. On the FM-1 it runs from RAM
  (`app/tools/ram_engine.py`, DESIGN §3): RAM code may call nothing in the flash.
- `platform/` (git-ignored): fm1-base and felucca-bsp at pinned commits, made by `tools/fetch_platform.sh`, which also
  applies `patches/`. Never edit `platform/` without regenerating the patch from it.
- `tests/`: engine tests (`run_tests.sh`) and `render` (WAV in → WAV out, `flock=trace.csv`).

## Rules

- Power-on must always be USB device mode. Host mode is a runtime toggle (OPTIONS' INPUT) and is never persisted, so the
  FM-1 can always be reflashed.
- License: GPL-3.0-only. Imported files keep their copyright and licence headers. Mark changes inside them with
  "(murmur)" and list them in the file's header. Never enable `ble`/`wifi` on JieLi's binary stacks (GPL conflict).
- Log every outside source (code read, imported, or used for ideas) in docs/SOURCES.md, with licence and commit,
  **before** importing anything. Only import code whose licence allows it. Unlicensed sources such as GrainBrick are
  ideas only. Felucca Assets are all rights reserved.
- No PSRAM: account for every large buffer in docs/DESIGN.md §3.
- `cloud_dsp.c`'s fixed point keeps grain sizes under 32,768 samples (its `hint` is size << 16).
- Run `sh tests/run_tests.sh` (in WSL) after any engine change. The toolchain is Linux x86-64 only: build in WSL or
  CI (`.github/workflows/build.yml`, firmware job by manual dispatch).
