# murmur

murmur is live granular firmware for the M-VAVE FM-1. Play sound into it, from a computer or a USB audio interface,
and a flock of grains wheels through the last few seconds like a murmuration of starlings. Where each grain reads,
and where it sits in the stereo field, follow the flock.

**murmur makes no sound of its own.** It is an effect, not a synth: it needs audio coming in, from a computer or
from a USB audio interface. Without an input it is silent.

![The boot screen: a murmuration streaming round the word MURMUR](img/intro.png "murmur starting")

![The flock over the recording: oldest sound left, now right; lit birds are sounding a grain](img/murmuration.gif "The flock at work")

This is version {{VERSION}}. You install it at your own risk, and the installer can put M-VAVE's own firmware back.

- [Try it in the browser](emu/). It runs the same code as the FM-1. The browser has no USB audio, so there murmur
  granulates a demo sound of its own.
- [Install](install/) it from Chrome or Edge, with the FM-1 connected by USB.
- The [Manual](manual/) explains getting sound in, the pages, the flock's species, the arpeggiator, presets and MIDI.
- [Download {{PKG}}](firmware/{{PKG}}) to use the command-line installer: `python3 tools/fm1_install.py {{PKG}}`.
- The [Source](https://github.com/substatica/murmur-fm1) is under GPL-3.0. It's built on fm1-base and felucca-bsp;
  its grains come from Mutable Instruments Clouds (Emilie Gillet, MIT) as ported by KARMA, and its USB host audio
  from JIANT FM.

To use an audio interface, plug it into the FM-1 with its own power (the FM-1 doesn't power its USB port), hold
HOME and set INPUT to INTERFACE.

M-VAVE and FM-1 are trademarks of their owners. murmur is not affiliated with M-VAVE or Mutable Instruments.
