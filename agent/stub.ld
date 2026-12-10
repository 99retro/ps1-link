/* The installer inside a game's disc image: one loadable piece at STUB_BASE, nothing else. */
ENTRY(_start)
SECTIONS {
    . = 0x801F8000;
    .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.sdata*) }
    .bss : { *(.bss*) *(.sbss*) *(COMMON) }
    /DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.comment) *(.pdr) *(.gnu.attributes) *(.mdebug*) *(.note*) }
}
