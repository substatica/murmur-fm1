# murmur

Live granular firmware for the M-VAVE FM-1.

murmur turns the FM-1 into a granular processor. A class-compliant USB audio interface plugged into the FM-1's USB-C
port (USB host mode) feeds a continuously recording buffer, and a cloud of grains reads from it, played from the
FM-1's keys and knobs.

**Status:** pre-alpha, nothing builds yet. See [docs/DESIGN.md](docs/DESIGN.md) for the architecture and the plan.

## Hardware you need

- An M-VAVE FM-1.
- A class-compliant USB audio interface (USB Audio Class 1.0, 16 bit, 44.1 or 48 kHz, 1 or 2 inputs).
- Power for the interface. **The FM-1 does not power its USB port**, so the interface needs its own supply, or a
  powered USB hub between the two.

## Credits

murmur builds on the bare-metal FM-1 work of the community firmware scene:

- [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (Hügelton Instruments): the bare-metal HAL, boot,
  update loader and build tooling.
- [JIANT FM / JIANT BYTE](https://github.com/juanjiant-bit/JIANT-BYTE) by Juan Ignacio Antonucci (Juan Jiant): USB
  audio-interface input in host mode, sample-rate conversion, many HAL refinements.
- [Melodee](https://github.com/keremimo/melodee) by Kerem Kilic: USB host enumeration, with contributions by
  recursivefieldinstruments.

- [KARMA](https://github.com/eatyourgreensstudio-dotcom/karma-fm1): the fixed-point port of Clouds' granular player
  (`cloud_dsp.c`) and its CPU-overload handling on the FM-1.
- [Clouds](https://github.com/pichenettes/eurorack) by Emilie Gillet (MIT): the granular player, diffuser and reverb
  designs. Not affiliated with or endorsed by Mutable Instruments.

Each imported file keeps its original copyright header. The full source and license log is
[docs/SOURCES.md](docs/SOURCES.md).

## License

GPL-3.0-only (see [LICENSE](LICENSE)), as required by the upstream code.
