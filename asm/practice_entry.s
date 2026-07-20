// practice_entry — VANILLA-PURE boot continuation.
//
// The patched entry_point (written into the ROM by tools/practice_patch.py)
// only PI-DMAs the practice segment to 0x80400000 and jumps here. This code
// runs FROM the practice segment and finishes the boot:
// 1. zero the practice segment BSS,
// 2. do the vanilla entry_point work byte-for-byte equivalently
// (zero main BSS, set $sp, jump to main_func).
// No stack exists yet — pure asm, only t8/t9/t0/t1/sp are touched (nothing
// is live this early; vanilla itself clobbers t0-t2).
//
// Under PRACTICE_ROM=0 this object is unreferenced and discarded.

.set noat
.set noreorder

#include "macros.inc"

.section .text, "ax"

glabel practice_entry
    /* ---- zero practice BSS (word steps; linker aligns the bounds) ---- */
    la    $t8, _practiceSegmentNoloadStart
    la    $t9, _practiceSegmentNoloadEnd
    beq   $t8, $t9, .Lmain_bss
     nop
.Lprac_bss:
    sw    $zero, ($t8)
    addiu $t8, $t8, 4
    sltu  $at, $t8, $t9
    bnez  $at, .Lprac_bss
     nop

.Lmain_bss:
    /* ---- vanilla entry_point work: zero main BSS ---- */
    la    $t0, _mainSegmentNoloadStart
    la    $t1, _mainSegmentNoloadEnd
.Lmain_loop:
    sw    $zero, ($t0)
    sw    $zero, 4($t0)
    addiu $t0, $t0, 8
    sltu  $at, $t0, $t1
    bnez  $at, .Lmain_loop
     nop

    /* ---- vanilla tail: stack pointer + jump to main_func ---- */
    la    $sp, gIdleThreadStack + 0xA00
    la    $t2, main_func
    jr    $t2
     nop
