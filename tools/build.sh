#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build murmur's firmware: app/build/MURMUR.fwsc (and MURMUR.bin, loader/ota.bin, firmware.json).
#   tools/build.sh [--release X.Y]          (any of fm1-base's tools/build.py options)
# Needs Linux x86-64 (WSL on Windows), Python 3 with Pillow, JieLi's toolchain and three files of the AC79 SDK:
#   JIELI_TOOLCHAIN   default ~/.jieli/toolchain        (platform/fm1-base/tools/get_toolchain.sh installs it)
#   AC79_SDK          default ~/fw-AC79_AIoT_SDK        (AC79NN_SDK_V1.2.1; only cpu/wl82/tools/{uboot.boot,
#                                                        cfg_tool.bin,cfg/eq_cfg_hw.bin}; build.py checks their hashes)
# The platform (fm1-base + felucca-bsp at pinned commits, with patches/) is fetched first if it is missing.
set -e
cd "$(dirname "$0")/.."
[ -f platform/fm1-base/.pinned ] || sh tools/fetch_platform.sh
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
exec python3 platform/fm1-base/tools/build.py app "$@"
