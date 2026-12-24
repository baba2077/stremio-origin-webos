#!/bin/bash
# tests/disclang/run.sh: Discover language filter query builder, parser, and language table (core/disclang.c)
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d)
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -DDISCLANG_TEST -Isrc -Ithird_party/cjson \
  src/core/disclang.c third_party/cjson/cJSON.c tests/disclang/test.c -o "$T/t" && "$T/t"
r=$?; rm -rf "$T"; exit $r
