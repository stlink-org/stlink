    .syntax unified
    .text

    /*
     * STM32U5 flash loader.
     *
     * Arguments:
     *   r0 - source memory ptr (SRAM staging buffer)
     *   r1 - target memory ptr (flash)
     *   r2 - count of bytes (padded to a multiple of 16 by the host)
     *   r3 - flash register base (used to check for secure state)
     *
     * The U5 NVM is programmed one 128-bit quad-word (16 bytes) (regular programming) or 8
     * quad-words (128 bytes) (burst programming) at a time.
     * FLASH_SR is at 0x40022020, with BSY in bit 16 and WDW in bit 17 (RM0487, p. 270).
     * FLASH_SSR is at 0x50022024, with BSY in bit 16 and WDW in bit 17 (RM0487, p. 272).
     * FLASH_CR is at 0x40022028, with PG in bit 0 and BWR in bit 14 (RM0487, p. 273).
     * FLASH_SCR is at 0x5002202c, with PG in bit 0 and BWR in bit 14 (RM0487, p. 275).
     */

    .global copy
copy:
    # select flash register depending on secure/non-secure access (TrustZone enabled/disabled)
    ldr r12, flash_base_s
    cmp r12, r3
    bne non_secure_access
    ldrb r10, flash_off_sr_s
    ldrb r11, flash_off_cr_s
    b prepare_registers

non_secure_access:
    ldr r12, flash_base_ns
    ldrb r10, flash_off_sr_ns
    ldrb r11, flash_off_cr_ns

prepare_registers:
    ldr r8, flash_mask_sr_busy
    ldr r9, flash_mask_sr_error
    add r10, r10, r12
    add r11, r11, r12

check_burst_possible:
    # check if address is aligned on 32-word (128 bytes) boundary
    tst r1, #0x7f
    bne program_regular
    # check if at least 128 bytes remain to be written
    bics r3, r2, #0x7f
    beq program_regular

    # stop programming and start again with BWR bit set
    ldr r4, [r11]
    bic r4, #0x00000001
    str r4, [r11]
    # ensure PG is 0
    dsb sy
    ldr r12, flash_mask_cr_program
    orr r4, r12
    str r4, [r11]
    # ensure programming mode is set before continuing
    dsb sy

program_burst:
    # copy four words and increment addresses
    ldmia r0!, {r4, r5, r6, r7}
    stmia r1!, {r4, r5, r6, r7}

    sub r3, r3, #16
    # check if 128 have been written (i. e. multiple of 128 bytes are left)
    tst r3, #0x7f
    bne program_burst

    # ensure the burst write has been issued before polling status
    dsb sy

    # exit if WDW bit is still set (more data expected)
    ldr r4, [r10]
    tst r4, #0x20000
    bne exit

program_burst_wait:
    # wait until the BSY bit in FLASH_SR/SSR is reset
    ldr r4, [r10]
    tst r4, r8
    bne program_burst_wait

    # check for error conditions
    tst r4, r9
    bne exit

    sub r2, r2, #128
    # loop while bytes remain
    cmp r3, #0
    bgt program_burst

    # stop programming and start again without BWR bit set
    ldr r4, [r11]
    ldr r12, flash_mask_cr_program
    bic r4, r12
    str r4, [r11]
    # ensure PG is 0
    dsb sy
    orr r4, #0x00000001
    str r4, [r11]
    # ensure programming mode is set before continuing
    dsb sy

    cbz r2, exit
    b check_burst_possible

program_regular:
    # copy quad-word and increment addresses
    ldmia r0!, {r4, r5, r6, r7}
    stmia r1!, {r4, r5, r6, r7}

    # ensure the quad-word write has been issued before polling status
    dsb sy

    # exit if WDW bit is still set
    ldr r4, [r10]
    tst r4, #0x20000
    bne exit

program_regular_wait:
    # wait until the BSY bit in FLASH_SR/SSR is reset
    ldr r4, [r10]
    tst r4, r8
    bne program_regular_wait

    # check for error conditions
    tst r4, r9
    bne exit

    # loop while bytes remain
    subs r2, r2, #16
    bgt check_burst_possible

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
flash_off_cr_ns:
    .byte 0x28
flash_off_cr_s:
    .byte 0x2c
    .align 4
flash_mask_sr_busy:
    .word 0x00010000
flash_mask_sr_error:
    .word 0x000020fa
flash_mask_cr_program:
    .word 0x00004001
