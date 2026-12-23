#!/bin/bash
# tests/hproxy/run.sh: hproxy mid-stream Range resume, 302 refresh, status-0 fallback, client close
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d)
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Itests/hproxy/fakesdl -Isrc -Ithird_party/cjson \
  tests/hproxy/test.c src/core/hproxy.c src/core/net.c third_party/cjson/cJSON.c \
  -lcurl -lpthread -lm -ldl -o "$T/t" && "$T/t"
r=$?
rm -rf "$T"
exit $r
