#!/bin/sh
# Builds the installer that goes inside a game's disc image, as a PS-X EXE linked far above any game
# and with the agent inside. Usage: build_stub.sh <gcc> <agent.bin> <python> <out.psexe>
set -e
here=$(cd "$(dirname "$0")" && pwd)
gcc=$1; agent=$2; python=$3; out=$4
prefix=${gcc%gcc}
sed "s|AGENT_BIN|$agent|" "$here/stub_entry.s" > "$out.entry.s"
$gcc -Os -ffreestanding -fno-builtin -fno-pic -mno-abicalls -march=r3000 -mabi=32 -msoft-float -G0 \
    -fno-tree-loop-distribute-patterns -fno-jump-tables -nostdlib -static -Wall -Werror -I"$here" \
    -Wl,-T,"$here/stub.ld" -Wl,-N -Wl,--build-id=none \
    "$out.entry.s" "$here/stub.c" -o "$out.elf"
if ${prefix}objdump -d "$out.elf" | grep -qE '\s(mult|div)u?\s'; then echo "stub: multiply/divide in use" >&2; exit 1; fi
"$python" "$here/tools/convertExecutable.py" "$out.elf" "$out"
size=$(wc -c < "$out")
[ "$size" -le 8192 ] || { echo "stub: $size bytes, more than 4 sectors" >&2; exit 1; }
echo "stub: $size bytes"
