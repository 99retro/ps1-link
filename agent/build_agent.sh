#!/bin/sh
# Builds the agent as a raw image linked at its final address. Usage: build_agent.sh <gcc> <out.bin>
set -e
here=$(cd "$(dirname "$0")" && pwd)
gcc=$1; out=$2
prefix=${gcc%gcc}
$gcc -Os -ffreestanding -fno-builtin -fno-pic -mno-abicalls -march=r3000 -mabi=32 -msoft-float -G0 \
    -fno-tree-loop-distribute-patterns -fno-tree-scev-cprop -fno-move-loop-invariants -fno-jump-tables -nostdlib -static -Wall -Werror \
    -Wl,-Ttext=0x8000C400 -Wl,-e,_start -Wl,--build-id=none \
    "$here/agent_entry.s" "$here/agent.c" -o "$out.elf"
${prefix}objcopy -O binary -j .text "$out.elf" "$out"
truncate -s 3232 "$out"      # the loader copies the whole code area
# The copy is only .text: anything in a data section would live outside the agent's memory.
if ${prefix}size -A "$out.elf" | awk '$1 ~ /^\.(data|sdata|rodata|bss|sbss)/ && $2 + 0 > 0 { bad = 1 } END { exit !bad }'; then
    echo "agent: unexpected data section" >&2; ${prefix}size -A "$out.elf" >&2; exit 1
fi
if ${prefix}objdump -d "$out.elf" | grep -qE '\s(mult|div)u?\s'; then echo "agent: multiply/divide in use" >&2; exit 1; fi
# The stack is the 216 bytes between the state block and AGENT_STACK_TOP (interrupts are off: nothing nests).
frame=$(${prefix}objdump -d "$out.elf" | awk '/addiu\tsp,sp,-/ { sub(/.*sp,sp,-/, ""); if ($1 + 0 > max) max = $1 + 0 } END { print max + 0 }')
[ "$frame" -le 200 ] || { echo "agent: a stack frame of $frame bytes, more than 200" >&2; exit 1; }
size=$(${prefix}size -A "$out.elf" | awk '$1 == ".text" { print $2 }')
[ "$size" -le 3232 ] || { echo "agent: $size bytes, more than 3232" >&2; exit 1; }
echo "agent: $size bytes of 3232"
