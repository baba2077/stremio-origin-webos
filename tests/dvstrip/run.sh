#!/bin/bash
# tests/dvstrip/run.sh: Annex-B DV RPU/EL stripping preserves HDR10/HDR10+ SEI and base video byte-for-byte
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d)
cc -std=c11 -Wall -Wextra -Itools/dts tests/dvstrip/test.c -o "$T/t" && "$T/t"
r=$?
rm -rf "$T"
exit $r
