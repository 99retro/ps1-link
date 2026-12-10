# PS1 Link agent, entry points. Linked at AGENT_BASE; see agent.h.
.set noreorder
.set noat

.set STATE_HI, 0x8000
.set STATE_LO, 0xD0A0
.set STACK,    0x0160          # AGENT_STACK_TOP - AGENT_STATE - 16

.section .text.entry, "ax", @progbits
.global _start
_start:
	j     breakpoint           # +0: the 0x80000040 vector jumps here
	nop

# +8: the 0x80000080 vector jumps here on every exception. Only $k0/$k1 are ours.
	mfc0  $k0, $13             # CAUSE
	lui   $k1, 0x1f80
	andi  $k0, 0x007c
	bnez  $k0, chain           # not an interrupt
	nop
	lw    $k0, 0x1070($k1)     # I_STAT
	lw    $k1, 0x1074($k1)     # I_MASK
	nop
	and   $k0, $k1
	andi  $k0, 0x0001          # vertical blank, and the game wants it
	beqz  $k0, chain
	nop

	lui   $k0, STATE_HI
	ori   $k0, STATE_LO
	sw    $ra, 0x60($k0)
	bal   save
	nop
	jal   agent_frame
	nop
	bal   restore
	nop
	lw    $ra, 0x60($k0)

chain:
	lui   $k0, STATE_HI
	ori   $k0, STATE_LO
	lw    $k0, 0x00($k0)       # the BIOS handler
	nop
	jr    $k0
	nop

# COP0 breakpoint. Twice per boot: when the BIOS copies its shell to RAM, and at the game's entry.
breakpoint:
	lui   $k0, STATE_HI
	ori   $k0, STATE_LO
	lbu   $k1, 0x0d($k0)       # stage
	mtc0  $0, $7               # DCIC: breakpoint off
	bnez  $k1, at_game
	nop

	# The shell is being copied: undo the write and make the copy return (the shell is a stub the
	# loader left there), then ask for another break when the game starts.
	addiu $k1, $0, 1
	sb    $k1, 0x0d($k0)
	sw    $0, -1($a0)
	lw    $k1, 0x04($k0)       # entry
	nop
	mtc0  $k1, $3              # BPC
	addiu $k1, $0, -1
	mtc0  $k1, $11             # BPCM
	lui   $k1, 0xe180          # break on execution, kernel and user
	mtc0  $k1, $7
	jr    $ra
	rfe

at_game:
	# The kernel is as the game will find it: put our hook on the exception vector.
	sw    $ra, 0x60($k0)
	bal   save
	nop
	jal   agent_install
	nop
	addiu $t2, $0, 0xa0        # FlushCache(): the vector was rewritten
	jalr  $t2
	addiu $t1, $0, 0x44
	bal   restore
	nop
	lw    $ra, 0x60($k0)
	mfc0  $k0, $14             # EPC = the game's entry
	nop
	jr    $k0
	rfe

# Everything C may clobber, into the state block; then our own stack.
save:
	lui   $k0, STATE_HI
	ori   $k0, STATE_LO
	sw    $at, 0x10($k0)
	sw    $v0, 0x14($k0)
	sw    $v1, 0x18($k0)
	sw    $a0, 0x1c($k0)
	sw    $a1, 0x20($k0)
	sw    $a2, 0x24($k0)
	sw    $a3, 0x28($k0)
	sw    $t0, 0x2c($k0)
	sw    $t1, 0x30($k0)
	sw    $t2, 0x34($k0)
	sw    $t3, 0x38($k0)
	sw    $t4, 0x3c($k0)
	sw    $t5, 0x40($k0)
	sw    $t6, 0x44($k0)
	sw    $t7, 0x48($k0)
	sw    $t8, 0x4c($k0)
	sw    $t9, 0x50($k0)
	sw    $sp, 0x54($k0)
	mfhi  $t0
	mflo  $t1
	sw    $t0, 0x58($k0)
	sw    $t1, 0x5c($k0)
	jr    $ra
	addiu $sp, $k0, STACK

restore:
	lui   $k0, STATE_HI
	ori   $k0, STATE_LO
	lw    $t0, 0x58($k0)
	lw    $t1, 0x5c($k0)
	mthi  $t0
	mtlo  $t1
	lw    $at, 0x10($k0)
	lw    $v0, 0x14($k0)
	lw    $v1, 0x18($k0)
	lw    $a0, 0x1c($k0)
	lw    $a1, 0x20($k0)
	lw    $a2, 0x24($k0)
	lw    $a3, 0x28($k0)
	lw    $t0, 0x2c($k0)
	lw    $t1, 0x30($k0)
	lw    $t2, 0x34($k0)
	lw    $t3, 0x38($k0)
	lw    $t4, 0x3c($k0)
	lw    $t5, 0x40($k0)
	lw    $t6, 0x44($k0)
	lw    $t7, 0x48($k0)
	lw    $t8, 0x4c($k0)
	lw    $t9, 0x50($k0)
	lw    $sp, 0x54($k0)
	jr    $ra
	nop
