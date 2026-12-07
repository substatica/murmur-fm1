#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 murmur contributors
"""fm1.toml ir_pass: the engine's code (dsp/grain.c's unit) in RAM on the FM-1, fm1-base's section .app_ram
(plat.h PLAT_RAM_CODE), out of the way of the flash cache's misses. Run from the flash, the render slowed
several-fold in bursts while the USB host's code (10,000 times a second) took the cache's lines. All of it but KEEP;
app.c calls it through pointers (PLAT_FAR: a direct call from the flash does not reach).
    ram_engine.py IN.ll OUT.ll [UNIT]"""
import re, sys

KEEP = {"fl_shape"}   # (the formations' shapes, 6 KiB: past the room; called through a pointer, GR_FAR)
src, dst = sys.argv[1], sys.argv[2]
unit = sys.argv[3] if len(sys.argv) > 3 else ""
text = open(src).read()
if unit == "dsp/grain.c":
    def tag(m):
        line, name = m.group(0), m.group(1)
        if name in KEEP or " section " in line:
            return line
        return line[:-1].rstrip() + ' section ".app_ram" {'
    text = re.sub(r'^define [^\n]*@"?([\w.]+)"?\([^\n]*\{$', tag, text, flags=re.M)
open(dst, "w").write(text)
