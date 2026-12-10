# PS1 Link installer inside a game's disc image: what the BIOS boots in place of the game. See stub.c.
.set noreorder

.section .text.entry, "ax", @progbits
.global _start
_start:
	jal   stub_main            # on the stack the BIOS gave us; it does not come back
	nop
	b     .
	nop

.global biosFlushCache
biosFlushCache:
	addiu $t2, $0, 0xa0
	jr    $t2
	addiu $t1, $0, 0x44

# Load(name, header): read a PS-X EXE into memory and its header into `header`; 1 when it did
.global biosLoad
biosLoad:
	addiu $t2, $0, 0xa0
	jr    $t2
	addiu $t1, $0, 0x42

# Exec(header, 1, 0): run what Load read; comes back only if the program returns
.global biosExec
biosExec:
	addiu $t2, $0, 0xa0
	jr    $t2
	addiu $t1, $0, 0x43

.global enterCriticalSection
enterCriticalSection:
	addiu $a0, $0, 1
	syscall
	jr    $ra
	nop

.global exitCriticalSection
exitCriticalSection:
	addiu $a0, $0, 2
	syscall
	jr    $ra
	nop

.section .rodata.agent, "a"
.balign 4
.global agentImage
agentImage:
	.incbin "AGENT_BIN"
