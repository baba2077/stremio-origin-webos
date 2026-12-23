#!/bin/bash
# tests/bestfmt/run.sh: format detection, blame priority (DV ahead of HEVC10/HDR), and 4K HDR non-DV TV rating
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d)
cc -std=c11 -D_GNU_SOURCE -DSB_BEST_PURE -Wall -Wextra -Wno-unused-parameter -Isrc -Ithird_party/cjson \
  tests/bestfmt/test.c src/core/best.c third_party/cjson/cJSON.c -lm -o "$T/t" && "$T/t"
r=$?
rm -rf "$T"
exit $r
