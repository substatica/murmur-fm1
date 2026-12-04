#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build and run murmur's PC tests: the engine (app/dsp) with the host C compiler, and the render tool.
#   tests/run_tests.sh            (CC overrides the compiler)
set -e
cd "$(dirname "$0")/.."
CC="${CC:-cc}"
mkdir -p build/tests
FLAGS="-std=c11 -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Iapp/dsp"
$CC $FLAGS -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/grain_test.c app/dsp/grain.c \
    -lm -o build/tests/grain_test 2>/dev/null ||
    $CC $FLAGS tests/grain_test.c app/dsp/grain.c -lm -o build/tests/grain_test   # (no sanitizers on this compiler)
$CC $FLAGS tests/render.c app/dsp/grain.c -o build/tests/render
build/tests/grain_test
echo "render tool: build/tests/render IN.wav OUT.wav [name=value ...]"
