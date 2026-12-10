#!/bin/sh
# Builds test/live_host.cpp (the ESP32's side of the link, for the emulator check) with the same
# rcheevos sources the firmware uses. Usage: tools/build_live_host.sh <output>   (run `pio run` once
# first: that fetches lib/rcheevos)
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
rc=$here/lib/rcheevos
objs=$(mktemp -d)
for f in "$rc"/src/client/*.c "$rc"/src/runtime/*.c "$rc"/src/api/*.c "$rc"/src/util/*.c; do
    case $f in *raintegration*) continue ;; esac
    cc -c -w -O1 -DRC_DISABLE_LUA -DRC_NO_THREADS -I"$rc/include" -I"$rc/src" "$f" -o "$objs/$(basename "$f").o"
done
c++ -std=c++17 -Wall -DRC_NO_THREADS -I"$here/src" -I"$rc/include" "$here/test/live_host.cpp" "$objs"/*.o -o "$1"
rm -rf "$objs"
