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

## Hardware required for FM-1 audio in

From a computer, a USB cable is all you need: the FM-1 shows up as a sound card called "MURMUR FM-1".

Without a computer, you need two things:

- A class-compliant USB audio interface. A small USB sound card works:
  [Amazon](https://referrals.substatica.com/?sku=usb-sound-card),
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-sound-card).
- Power for it, because the FM-1 doesn't power its USB port. A USB charge splitter cable (a USB-C OTG Y cable with
  a charging input) does this: [Amazon](https://referrals.substatica.com/?sku=usb-charge-splitter),
  [AliExpress](https://referrals.substatica.com/?sku=ali-express-usb-charge-splitter).

Plug the interface into the FM-1, hold HOME and set INPUT to INTERFACE.

These are referral links: buying through them supports murmur.

M-VAVE and FM-1 are trademarks of their owners. murmur is not affiliated with M-VAVE or Mutable Instruments.
