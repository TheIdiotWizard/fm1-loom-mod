#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# SEQ-8's tests: what goes out over MIDI, message by message (tests/seq8/run.py, in the simulator), and the update path
# against this build's package (./build.sh first). LOOM-8's own, for the synths SEQ-8 no longer plays, are kept in
# tests/run_loom8_tests.sh: most of them do not apply here.
#   tests/run_tests.sh
set -eu
cd "$(dirname "$0")/.."
[ -x app/build/host/seq8_host ] || ./build.sh --host
python3 tests/seq8/run.py --keep app/build/seq8
B=app/build
PKG=$(ls $B/seq8-[0-9]*.fwsc $B/seq8.fwsc 2>/dev/null | head -1)
if [ -n "$PKG" ]; then
    mkdir -p $B/tests
    cc -w -o $B/tests/ota_test base/tests/ota_test.c && $B/tests/ota_test "$PKG"
fi
