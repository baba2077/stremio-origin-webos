#!/bin/bash
# tests/srcinfo/run.sh: webOS sourceInfo events read into audio / subtitle tracks (platform/webos/srcinfo.h)
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d); cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Isrc -Ithird_party/cjson tests/srcinfo/test.c third_party/cjson/cJSON.c -lm -o "$T/t" && "$T/t"; r=$?; rm -rf "$T"; exit $r
