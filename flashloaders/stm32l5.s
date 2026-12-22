    .syntax unified
    .text

    /*
     * STM32L5 flash loader.
     *
     * Arguments:
     *   r0 - source memory ptr (SRAM staging buffer)
     *   r1 - target memory ptr (flash)
     *   r2 - count of bytes (padded to a multiple of 8 by the host)
     *   r3 - flash register base (used to check for secure state)
     *
     * The L5 NVM is programmed one 64-bit double-word (8 bytes) (regular programming) or 16
     * double-words (128 bytes) (burst programming) at a time.
     * FLASH_SR is at 0x40022020, with BSY in bit 16 (RM0487, p. 270).
     * FLASH_SSR is at 0x50022024, with BSY in bit 16 (RM0487, p. 272).
     */

    .global copy
copy:
    # select flash register depending on secure/non-secure access (TrustZone enabled/disabled)
    ldr r12, flash_base_s
    cmp r12, r3
    bne non_secure_access
    ldrb r10, flash_off_sr_s
    b prepare_registers

non_secure_access:
    ldr r12, flash_base_ns
    ldrb r10, flash_off_sr_ns

prepare_registers:
    ldr r9, flash_mask_sr_error
    add r10, r10, r12

loop:
    # copy double-word and increment addresses
    ldmia r0!, {r4, r5}
    stmia r1!, {r4, r5}

    # ensure the double-word write has been issued before polling status
    dsb sy

wait:
    # wait until the BSY bit in FLASH_SR/SSR is reset
    ldr r4, [r10]
    tst r4, #0x10000
    bne wait

    # check for error conditions
    tst r4, r9
    bne exit

    # loop while bytes remain
    subs r2, r2, #8
    bgt loop

exit:
    bkpt

    .align 4
flash_base_ns:
    .word 0x40022000
flash_base_s:
    .word 0x50022000
flash_off_sr_ns:
    .byte 0x20
flash_off_sr_s:
    .byte 0x24
    .align 4
flash_mask_sr_error:
    .word 0x000020fa
