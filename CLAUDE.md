# murmur-fm1

Live granular firmware for the M-VAVE FM-1 (JieLi AC79 / pi32v2, bare metal). Audio comes in from a class-compliant USB
audio interface with the FM-1 as USB host. Design and plan: docs/DESIGN.md.

## Rules

- Power-on must always be USB device mode. Host mode is a runtime toggle and is never persisted, so the FM-1 can
  always be reflashed.
- License: GPL-3.0-only. Imported upstream files keep their copyright headers. Mark our changes with a "Portions
  Copyright" line, as JIANT does.
- Log every outside source (code read, imported, or used for ideas) in docs/SOURCES.md, with license and commit,
  **before** importing anything. Only import code whose license allows it (GPL-3.0, or MIT / Apache-2.0 / MPL-2.0
  with notices kept). Unlicensed sources such as GrainBrick are ideas only. Felucca Assets are all rights reserved.
- No PSRAM: about 512 KiB of SRAM in total. Account for every large buffer in docs/DESIGN.md §3.
- Upstream reference code: juanjiant-bit/JIANT-BYTE (pinned commit in docs/DESIGN.md). Read it with `gh api`, not a
  local clone.
- Toolchain is Linux x86-64 only: build in WSL (Ubuntu) or GitHub Actions.
