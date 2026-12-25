#!/bin/bash
#
# run_tests.sh
#
# BMA800XL - A bare metal Atari 800XL emulator for Raspberry Pi
# Copyright (C) 2026 aminch <https://github.com/aminch>
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Modified for BMApple2, BMAtariST, BMNeXT and BMDOS.
#
# Tests the shared Pi 4/5 ARM smooth scaling and CRT shader (src/av/scaler.*)
# how a frame is shared between cores (src/av/frameshare.h), and where the
# picture goes on the display (src/av/layout.h) on the PC.
# The pictures go to tools/pi4scaler/out/.
#
#   tools/pi4scaler/run_tests.sh
#

set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
make -s -C "$HERE"
rm -rf "$HERE/out"
mkdir -p "$HERE/out"
"$HERE/build/pi4scaler_test" "$HERE/out"
echo
"$HERE/build/layout_test"
echo
# ThreadSanitizer stops on some newer Linux kernels' address layout; run it
# without address space randomisation where setarch is available. Where it
# can't run at all (a kernel with 47-bit addresses, as on a Pi 5, which it
# doesn't support: GitHub issue #1), the test runs without it.
run_share() {
    if command -v setarch > /dev/null
    then
        setarch "$(uname -m)" -R "$@"
    else
        "$@"
    fi
}
LOG="$HERE/out/share_test.log"
if run_share "$HERE/build/share_test" > "$LOG" 2>&1
then
    cat "$LOG"
elif grep -q "ThreadSanitizer: unsupported VMA range" "$LOG"
then
    echo "ThreadSanitizer can't run on this machine's address layout:"
    echo "the frame sharing test runs without it."
    run_share "$HERE/build/share_test_plain"
else
    cat "$LOG"
    exit 1
fi
