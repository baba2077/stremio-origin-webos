#!/bin/bash
# tests/audmatch/run.sh: the TV's audio list matched to the file's own tracks when webOS leaves some out (core/audmatch.h)
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d); cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Isrc tests/audmatch/test.c -o "$T/t" && "$T/t"; r=$?; rm -rf "$T"; exit $r
