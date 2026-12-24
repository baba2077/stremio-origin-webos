#!/bin/bash
# tests/addonorder/run.sh: custom addon order snapshot, move, and sync-safe reapplication (core/addonorder.c)
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d)
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Isrc -Ithird_party/cjson \
  src/core/addonorder.c third_party/cjson/cJSON.c tests/addonorder/test.c -o "$T/t" && "$T/t"
r=$?; rm -rf "$T"; exit $r
