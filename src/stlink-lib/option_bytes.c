/**
  ******************************************************************************
  * @file             option_bytes.c
  * @brief            Read and write option bytes and option control registers
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "option_bytes.h"

#include "common_flash.h"
#include "common_flash_internal.h"
#include "flash_loader.h"
#include "helper.h"
#include "logging.h"
#include "map_file.h"
#include "progress.h"
#include "read_write.h"
#include "stlink_error_internal.h"
#include "stm32.h"


/** How a flash type programs its option bytes with the control register of the flash */
struct option_prog {
    uint32_t cr;         ///< control register with the two bits below
    uint32_t optstrt;    ///< bit that starts the option byte programming, 0: the words are programmed as written
    uint32_t obl_launch; ///< bit that reloads the option bytes
    uint32_t optr;       ///< option register that receives one word, 0: the words are written to their addresses
};

static const struct option_prog option_prog_gx = {STM32_FLASH_Gx_CR, 1u << STM32_FLASH_Gx_CR_OPTSTRT,
                                                  1u << STM32_FLASH_Gx_CR_OBL_LAUNCH, STM32_FLASH_Gx_OPTR};
static const struct option_prog option_prog_l4 = {STM32_FLASH_L4_CR, 1u << STM32_FLASH_L4_CR_OPTSTRT,
                                                  1u << STM32_FLASH_L4_CR_OBL_LAUNCH, STM32_FLASH_L4_OPTR};
static const struct option_prog option_prog_wb = {STM32_FLASH_WB_CR, 1u << STM32_FLASH_WB_CR_OPTSTRT,
                                                  1u << STM32_FLASH_WB_CR_OBL_LAUNCH, 0};
static const struct option_prog option_prog_l5_u3_u5 = {STM32_FLASH_L5_U3_U5_NSCR,
                                                        1u << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT,
                                                        1u << STM32_FLASH_L5_U3_U5_NSCR_OBL_LAUNCH, 0};


/**
 * Write option control register C0
 * @param sl
 * @param option_cr
 * @return 0 on success, -ve on failure.
 */
static int32_t stlink_write_option_control_register_c0(stlink_t *sl, uint32_t option_cr) {
    int32_t ret = 0;

    clear_flash_error(sl);

    if((ret = stlink_write_debug32(sl, STM32_FLASH_C0_OPTR, option_cr))) {
        return ret;
    }

    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    uint32_t cr_reg = (1 << STM32_FLASH_C0_CR_OPTSTRT);
    if((ret = stlink_write_debug32(sl, STM32_FLASH_C0_CR, cr_reg))) {
        return ret;
    }

    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    if((ret = check_flash_error(sl))) {
        return ret;
    }

    // trigger the load of option bytes into option registers
    cr_reg = (1 << STM32_FLASH_C0_CR_OBL_LAUNCH);
    stlink_write_debug32(sl, STM32_FLASH_C0_CR, cr_reg);

    return ret;
}

/**
 * Read option control register F0
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register_f0(stlink_t *sl, uint32_t *option_byte) {
    DLOG("@@@@ Read option control register byte from %#10x\n", FLASH_OBR);
    return stlink_read_debug32(sl, FLASH_OBR, option_byte);
}

// half word of an option byte and its complement
#define VAL_WITH_COMPLEMENT(v) (uint16_t) (((v)&0xFF) | ((~(v)&0xFF)<<8))

/**
  * @brief  Private Helper Function
  *         Tell STM32F0/F3 from STM32F1, whose FLASH_OBR has another layout.
  * @param  sl Pointer to the stlink context
  * @retval true for STM32F0/F3, false for STM32F1
  */
static bool is_f0_or_f3(const stlink_t *sl) {
    switch(sl->chip_id) {
    case 0x422: /* STM32F30x */
    case 0x432: /* STM32F37x */
    case 0x438: /* STM32F303x6/8 and STM32F328 */
    case 0x446: /* STM32F303xD/E and STM32F398xE */
    case 0x439: /* STM32F302x6/8 */
    case 0x440: /* STM32F05x */
    case 0x444: /* STM32F03x */
    case 0x445: /* STM32F04x */
    case 0x448: /* STM32F07x */
    case 0x442: /* STM32F09x */
        return (true);
    default:
        return (false);
    }
}

/**
  * @brief  Private Helper Function
  *         Read the user data and write protection option bytes of STM32F0/F1/F3
  *         from FLASH_OBR and FLASH_WRPR.
  * @param  sl   Pointer to the stlink context
  * @param  data Receives Data0, Data1 and WRP0 to WRP3 as they are in the
  *              option byte area, each followed by its complement
  * @retval 0 on success, -1 if a register cannot be read
  * @note   The registers hold the values loaded at the last reset. The option
  *         byte area itself cannot be read by the debugger on STM32F1 while the
  *         read protection is active (seen on STM32F103xC).
  */
static int32_t read_data_wrp_f0(stlink_t *sl, uint8_t data[12]) {
    uint32_t obr, wrpr;

    if(stlink_read_debug32(sl, FLASH_OBR, &obr) || stlink_read_debug32(sl, FLASH_WRPR, &wrpr)) {
        return (-1);
    }

    obr >>= is_f0_or_f3(sl) ? 16 : 10; // Data0, Data1

    for(uint32_t i = 0; i < 2; i++) { stlink_buf_write_u16(&data[2 * i], VAL_WITH_COMPLEMENT(obr >> (8 * i))); }

    for(uint32_t i = 0; i < 4; i++) { stlink_buf_write_u16(&data[4 + 2 * i], VAL_WITH_COMPLEMENT(wrpr >> (8 * i))); }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Write the option bytes of STM32F0/F1/F3.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the memory mapped option bytes, must be STM32_OPTION_BYTES_BASE_F0
  * @param  base Option bytes, half words of value and complement
  * @param  len  Number of bytes, at least 4 (RDP and USER)
  * @retval 0 on success, -1 on failure
  * @note   Only a write from the start of the area with at least 4 bytes is
  *         accepted; another range is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()).
  * @note   The option bytes can only be erased as a whole. Those behind
  *         @p len, e.g. the write protection, are programmed again with the
  *         values read before the erase, see read_data_wrp_f0().
  */
static int32_t stlink_write_option_bytes_f0(stlink_t *sl, stm32_addr_t addr, uint8_t* base, uint32_t len) {
    int32_t ret = 0;
    uint8_t data[16]; // the whole option byte area

    if(len < 4 || addr != STM32_OPTION_BYTES_BASE_F0) {
        ELOG("Option bytes %#010x (%u bytes): at least 4 bytes from %#010x on have to be written\n",
             addr, len, STM32_OPTION_BYTES_BASE_F0);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return -1;
    }

    if(len < sizeof(data)) {
        if(read_data_wrp_f0(sl, &data[4])) {
            ELOG("Failed to read the current option bytes, nothing is erased\n");
            return -1;
        }

        memcpy(data, base, len);
        base = data;
        len = sizeof(data);
    }

    clear_flash_error(sl);

    WLOG("Erasing option bytes\n");

    /* erase option bytes */
    stlink_write_debug32(sl, FLASH_CR, (1 << FLASH_CR_OPTER) | (1 << FLASH_CR_OPTWRE));
    ret = stlink_write_debug32(sl, FLASH_CR, (1 << FLASH_CR_OPTER) | (1 << FLASH_CR_STRT) | (1 << FLASH_CR_OPTWRE));
    if(ret) {
        return ret;
    }

    // the option bytes are not programmed before their erase has ended
    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    ret = check_flash_error(sl);
    if(ret) {
        return ret;
    }

    WLOG("Writing option bytes to %#10x\n", addr);

    /* Set the Option PG bit to enable programming */
    stlink_write_debug32(sl, FLASH_CR, (1 << FLASH_CR_OPTPG) | (1 << FLASH_CR_OPTWRE));

    /* Use flash loader for write OP
     * because flash memory writable by half word */
    flash_loader_t fl;
    ret = stlink_flash_loader_init(sl, &fl);
    if(ret) {
        return ret;
    }
    ret = stlink_flash_loader_run(sl, &fl, addr, base, len);
    if(ret) {
        return ret;
    }

    /* Reload option bytes */
    stlink_write_debug32(sl, FLASH_CR, (1 << FLASH_CR_OBL_LAUNCH));

    return check_flash_error(sl);
}

/**
 * Write option control register F0
 * @param sl
 * @param option_cr
 * @return 0 on success, -ve on failure.
 */
static int32_t stlink_write_option_control_register_f0(stlink_t *sl, uint32_t option_cr) {
    int32_t ret = 0;
    uint16_t opt_val[8];
    uint8_t data[sizeof(opt_val)]; // opt_val as in the option byte area: little endian half words
    uint32_t protection, optiondata;
    uint16_t user_options, user_data, rdp;
    uint32_t option_offset, user_data_offset;

    ILOG("Asked to write option control register %#10x to %#010x.\n", option_cr, FLASH_OBR);

    /* Clear errors */
    clear_flash_error(sl);

    /* Retrieve current values */
    ret = stlink_read_debug32(sl, FLASH_OBR, &optiondata);
    if(ret) {
        return ret;
    }
    ret = stlink_read_debug32(sl, FLASH_WRPR, &protection);
    if(ret) {
        return ret;
    }

    /* Translate OBR value to flash store structure
     * F0: RM0091, Option byte description, pp. 75-78
     * F1: PM0075, Option byte description, pp. 19-22
     * F3: RM0316, Option byte description, pp. 85-87 */
    if(is_f0_or_f3(sl)) {
        option_offset = 6;
        user_data_offset = 16;
        rdp = 0x55AA;
    } else {
        option_offset = 0;
        user_data_offset = 10;
        rdp = 0x5AA5;
    }

    user_options = (option_cr >> option_offset >> 2) & 0xFFFF;
    user_data = (option_cr >> user_data_offset) & 0xFFFF;

    opt_val[0] = (option_cr & (1 << 1/*OPT_READOUT*/)) ? 0xFFFF : rdp;
    opt_val[1] = VAL_WITH_COMPLEMENT(user_options);
    opt_val[2] = VAL_WITH_COMPLEMENT(user_data);
    opt_val[3] = VAL_WITH_COMPLEMENT(user_data >> 8);
    opt_val[4] = VAL_WITH_COMPLEMENT(protection);
    opt_val[5] = VAL_WITH_COMPLEMENT(protection >> 8);
    opt_val[6] = VAL_WITH_COMPLEMENT(protection >> 16);
    opt_val[7] = VAL_WITH_COMPLEMENT(protection >> 24);

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(opt_val); i++) { stlink_buf_write_u16(&data[2 * i], opt_val[i]); }

    /* Write bytes and check errors */
    ret = stlink_write_option_bytes_f0(sl, STM32_OPTION_BYTES_BASE_F0, data, sizeof(data));
    if(ret) {
        return ret;
    }

    ret = check_flash_error(sl);
    if(!ret) {
        ILOG("Wrote option bytes %#010x to %#010x!\n", option_cr,
             FLASH_OBR);
    }

    return ret;
}

/**
 * Read option control register F2
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register_f2(stlink_t *sl, uint32_t *option_byte) {
    return stlink_read_debug32(sl, STM32_FLASH_F2_OPT_CR, option_byte);
}

/**
 * Read option bytes F2
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_bytes_f2(stlink_t *sl, uint32_t *option_byte) {
    return stlink_read_option_control_register_f2(sl, option_byte);
}

/**
 * Read option control register F4
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register_f4(stlink_t *sl, uint32_t *option_byte) {
    return stlink_read_debug32(sl, STM32_FLASH_F4_OPTCR, option_byte);
}

/**
 * Read option bytes F4
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_bytes_f4(stlink_t *sl, uint32_t *option_byte) {
    return stlink_read_option_control_register_f4(sl, option_byte);
}

/**
  * @brief  Private Helper Function
  *         Write an option register of STM32F2/F4/F7 and program the option
  *         bytes with the start bit of FLASH_OPTCR.
  * @param  sl    Pointer to the stlink context
  * @param  reg   FLASH_OPTCR, or FLASH_OPTCR1/FLASH_OPTCR2 of the devices that
  *               have them
  * @param  value New value of @p reg
  * @retval 0 on success, -1 if FLASH_OPTCR cannot be read, the flash controller
  *         stays busy or reports an error
  * @note   The registers and bits are the same on F2, F4 and F7
  *         (STM32_FLASH_F4_OPTCR and STM32_FLASH_F7_OPTCR, lock bit 0, start
  *         bit 1). FLASH_OPTCR is written without the lock bit and with the
  *         start bit. For FLASH_OPTCR1/OPTCR2 it is written back with its
  *         current value: the option bytes of all registers are programmed
  *         together, so without that value nothing is written. The option
  *         bytes are reloaded at reset only, there is no OBL_LAUNCH.
  */
static int32_t optcr_start(stlink_t *sl, uint32_t reg, uint32_t value) {
    uint32_t optcr = value;

    if(reg != STM32_FLASH_F4_OPTCR) {
        if(stlink_read_debug32(sl, STM32_FLASH_F4_OPTCR, &optcr)) {
            return (-1);
        }

        stlink_write_debug32(sl, reg, value);
    }

    stlink_write_debug32(sl, STM32_FLASH_F4_OPTCR,
                         (optcr & ~(1 << STM32_FLASH_F4_OPTCR_LOCK)) | (1 << STM32_FLASH_F4_OPTCR_START));

    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    return (check_flash_error(sl));
}

/**
  * @brief  Private Helper Function
  *         Write the option bytes (FLASH_OPTCR) of STM32F2/F4.
  * @param  sl   Pointer to the stlink context
  * @param  addr Not used, the range is checked by the caller
  * @param  base Option bytes, the first 32 bit word is written
  * @param  len  Not used
  * @retval 0 on success, -1 on failure
  */
static int32_t stlink_write_option_bytes_f4(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    uint32_t option_byte;
    (void)addr;
    (void)len;

    // Clear errors
    clear_flash_error(sl);

    stlink_buf_write_u32((unsigned char *)&option_byte, *(uint32_t *)(base));
    return (optcr_start(sl, STM32_FLASH_F4_OPTCR, option_byte));
}

/**
  * @brief  Private Helper Function
  *         Write the option control register 1 (FLASH_OPTCR1) of an STM32F4.
  * @param  sl         Pointer to the stlink context
  * @param  option_cr1 New register value (option bytes of bank 2)
  * @retval 0 on success, negative value on failure
  * @note   Only F42x/F43x/F469/F479 have this register, the caller checks the
  *         chip id. The option bytes of both banks are programmed together,
  *         see optcr_start().
  */
static int32_t stlink_write_option_control_register1_f4(stlink_t *sl, uint32_t option_cr1) {
    // Clear errors
    clear_flash_error(sl);

    ILOG("Asked to write option control register 1 %#010x to %#010x.\n",
         option_cr1, STM32_FLASH_F4_OPTCR1);

    return (optcr_start(sl, STM32_FLASH_F4_OPTCR1, option_cr1));
}

/**
  * @brief  Read the option bytes of STM32F7: all words of the option byte area
  *         are read and logged, the last one is returned as for other devices.
  * @param  sl          Pointer to the stlink context
  * @param  option_byte Receives the last 32 bit word of the option byte area
  * @retval 0 on success, -1 on failure
  * @note   An option byte area without a 32 bit word (stlink_t::option_size
  *         below 4) is rejected as STLINK_ERR_PARAM (see stlink_last_error())
  *         before the target is accessed.
  */
int32_t stlink_read_option_bytes_f7(stlink_t *sl, uint32_t *option_byte) {
    int32_t err = -1;

    if(sl->option_size < 4) {
        ELOG("Option byte area of %u bytes holds no 32 bit word\n", sl->option_size);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    for(uint32_t counter = 0; counter < (sl->option_size / 4 - 1); counter++) {
        uint32_t addr = sl->option_base + counter * (uint32_t) sizeof(uint32_t);
        err = stlink_read_debug32(sl, addr, option_byte);
        if(err == -1) {
            return err;
        } else {
            DLOG("Option bytes at %#10x: %#10x\n", addr, *option_byte);
        }
    }

    return stlink_read_debug32(
        sl,
        sl->option_base + (uint32_t) (sl->option_size / 4 - 1) * sizeof(uint32_t),
        option_byte);
}

/**
  * @brief  Private Helper Function
  *         Write an option register of STM32F7.
  * @param  sl   Pointer to the stlink context
  * @param  addr FLASH_OPTCR or FLASH_OPTCR1 (checked by the caller)
  * @param  base Option bytes, the first 32 bit word is written
  * @param  len  Number of bytes, for the log output only
  * @retval 0 on success, -1 on failure
  */
static int32_t stlink_write_option_bytes_f7(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    const uint32_t option_byte = stlink_buf_read_u32(base, 0);
    int32_t ret = 0;

    // Clear errors
    clear_flash_error(sl);

    ILOG("Asked to write option byte %#10x to %#010x.\n", option_byte, addr);
    ILOG("Write %d option bytes %#010x to %#010x!\n", len, option_byte, addr);

    ret = optcr_start(sl, addr, option_byte);

    if(!ret) {
        ILOG("Wrote %d option bytes %#010x to %#010x!\n", len, option_byte, addr);
    }

    return ret;
}

/**
 * Read option control register F7
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register_f7(stlink_t *sl, uint32_t *option_byte) {
    DLOG("@@@@ Read option control register byte from %#10x\n", STM32_FLASH_F7_OPTCR);
    return stlink_read_debug32(sl, STM32_FLASH_F7_OPTCR, option_byte);
}

/**
 * Write option control register F7
 * @param sl
 * @param option_cr
 * @return 0 on success, -ve on failure.
 */
static int32_t stlink_write_option_control_register_f7(stlink_t *sl, uint32_t option_cr) {
    int32_t ret = 0;

    // Clear errors
    clear_flash_error(sl);

    ILOG("Asked to write option control register %#10x to %#010x.\n",
         option_cr, STM32_FLASH_F7_OPTCR);

    ret = optcr_start(sl, STM32_FLASH_F7_OPTCR, option_cr);
    if(!ret) {
        ILOG("Wrote option bytes %#010x to %#010x!\n", option_cr,
             STM32_FLASH_F7_OPTCR);
    }

    return ret;
}

/**
 * Read option control register1 F7
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register1_f7(stlink_t *sl, uint32_t *option_byte) {
    DLOG("@@@@ Read option control register 1 byte from %#10x\n",
         STM32_FLASH_F7_OPTCR1);
    return stlink_read_debug32(sl, STM32_FLASH_F7_OPTCR1, option_byte);
}

/**
  * @brief  Private Helper Function
  *         Write the option control register 1 (FLASH_OPTCR1) of an STM32F7.
  * @param  sl         Pointer to the stlink context
  * @param  option_cr1 New register value
  * @retval 0 on success, -1 on failure
  * @note   Programmed together with the current value of FLASH_OPTCR, see
  *         optcr_start().
  */
static int32_t stlink_write_option_control_register1_f7(stlink_t *sl, uint32_t option_cr1) {
    int32_t ret = 0;

    // Clear errors
    clear_flash_error(sl);

    ILOG("Asked to write option control register 1 %#010x to %#010x.\n",
         option_cr1, STM32_FLASH_F7_OPTCR1);

    ret = optcr_start(sl, STM32_FLASH_F7_OPTCR1, option_cr1);
    if(!ret) {
        ILOG("Wrote option bytes %#010x to %#010x!\n", option_cr1, STM32_FLASH_F7_OPTCR1);
    }

    return ret;
}

/**
 * Read option bytes boot address F7
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_bytes_boot_add_f7(stlink_t *sl, uint32_t *option_byte) {
    DLOG("@@@@ Read option byte boot address\n");
    return stlink_read_option_control_register1_f7(sl, option_byte);
}

/**
 * Read option control register Gx
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register_gx(stlink_t *sl, uint32_t *option_byte) {
    return stlink_read_debug32(sl, STM32_FLASH_Gx_OPTR, option_byte);
}

/**
 * Read option bytes Gx
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_bytes_gx(stlink_t *sl, uint32_t *option_byte) {
    return stlink_read_option_control_register_gx(sl, option_byte);
}

/**
  * @brief  Private Helper Function
  *         Write option bytes, start their programming (OPTSTRT) and reload
  *         them (OBL_LAUNCH): STM32G0/G4, L0/L1, L4, L5/U3/U5 and WB/WL.
  * @param  sl   Pointer to the stlink context
  * @param  p    Registers and bits of the flash type
  * @param  addr Address of the first option byte word
  * @param  base Option bytes, 32 bit words
  * @param  len  Number of bytes, a multiple of 4 (checked by the caller)
  * @retval 0 on success, -1 on failure
  * @note   With an option register (option_prog::optr) the first word is
  *         written to it. Otherwise every word is written to its address,
  *         followed by a wait and a check of the flash errors: after a flash
  *         error of one of the words the programming is not started and the
  *         error is returned. The option bytes are reloaded in every case,
  *         except if the flash controller stays busy or the control register
  *         cannot be read: then nothing more is written.
  */
static int32_t write_option_bytes_optstrt(stlink_t *sl, const struct option_prog *p, stm32_addr_t addr,
                                          uint8_t *base, uint32_t len) {
    uint32_t val = 0;
    uint32_t data;
    int32_t ret = 0;

    clear_flash_error(sl);

    if(p->optr != 0) {
        stlink_buf_write_u32((unsigned char *)&data, *(uint32_t *)(base));

        if(sl->flash_type == STM32_FLASH_TYPE_L4) {
            WLOG("Writing option bytes 0x%04x\n", data);
        } else {
            WLOG("Writing option bytes %#10x to %#10x\n", data, addr);
        }

        stlink_write_debug32(sl, p->optr, data);
    }

    while (p->optr == 0 && len >= 4) {
        stlink_buf_write_u32((unsigned char *)&data, *(uint32_t *)(base)); // write options bytes

        WLOG("Writing option bytes %#10x to %#10x\n", data, addr);
        stlink_write_debug32(sl, addr, data);

        if(wait_flash_busy_checked(sl)) {
            return (-1);
        }

        if((ret = check_flash_error(sl))) {
            break;
        }

        len -= 4;
        addr += 4;
        base += 4;
    }

    if(ret == 0 && p->optstrt != 0) {
        // Set Options Start bit
        if(stlink_read_debug32(sl, p->cr, &val)) {
            return (-1);
        }

        stlink_write_debug32(sl, p->cr, val | p->optstrt);

        if(wait_flash_busy_checked(sl)) {
            return (-1);
        }

        ret = check_flash_error(sl);
    }

    // Reload options
    if(stlink_read_debug32(sl, p->cr, &val)) {
        return (-1);
    }

    stlink_write_debug32(sl, p->cr, val | p->obl_launch);

    return (ret);
}

// Upper bound for one option byte change of STM32H7 (OPT_BUSY). It lies above
// the longest flash operation of the datasheets, the mass erase with at most
// 26 s for 1 Mbyte (table "Flash memory programming" of DS12110 Rev 11, DS12923
// Rev 3 and DS13313 Rev 5), taken twice for the two banks of the 2 Mbyte devices.
#define H7_OPT_BUSY_TIMEOUT_MS 60000

/**
  * @brief  Private Helper Function
  *         Write the option bytes of STM32H7.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the first option byte register (FLASH_xxx_PRG)
  * @param  base Option bytes, 32 bit words
  * @param  len  Number of bytes, a multiple of 4
  * @retval 0 on success, -1 on failure
  * @note   Waiting for the end of an option byte change (OPT_BUSY) gives up
  *         after H7_OPT_BUSY_TIMEOUT_MS (logged, recorded as STLINK_ERR_TIMEOUT,
  *         see stlink_last_error()) and when FLASH_OPTSR_CUR cannot be read.
  */
static int32_t stlink_write_option_bytes_h7(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    uint32_t val = 0;
    uint32_t data;
    uint32_t start;

    // Wait until previous flash option has completed
    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    // Clear previous error
    stlink_write_debug32(sl, STM32_FLASH_H7_OPTCCR,
                         1 << STM32_FLASH_H7_OPTCCR_CLR_OPTCHANGEERR);

    while (len != 0) {
        switch (addr) {
        case STM32_FLASH_H7_REGS_ADDR + 0x20: // FLASH_OPTSR_PRG
        case STM32_FLASH_H7_REGS_ADDR + 0x2c: // FLASH_PRAR_PRG1
        case STM32_FLASH_H7_REGS_ADDR + 0x34: // FLASH_SCAR_PRG1
        case STM32_FLASH_H7_REGS_ADDR + 0x3c: // FLASH_WPSN_PRG1
        case STM32_FLASH_H7_REGS_ADDR + 0x44: // FLASH_BOOT_PRG
            /* Write to FLASH_xxx_PRG registers */
            stlink_buf_write_u32((unsigned char *)&data, *(uint32_t *)(base)); // write options bytes

            WLOG("Writing option bytes %#10x to %#10x\n", data, addr);

            /* Skip if the value in the CUR register is identical */
            if(stlink_read_debug32(sl, addr - 4, &val)) {
                return (-1);
            }

            if(val == data) {
                break;
            }

            /* Write new option byte values and start modification */
            stlink_write_debug32(sl, addr, data);

            if(stlink_read_debug32(sl, STM32_FLASH_H7_OPTCR, &val)) {
                return (-1);
            }

            val |= (1 << STM32_FLASH_H7_OPTCR_OPTSTART);
            stlink_write_debug32(sl, STM32_FLASH_H7_OPTCR, val);

            /* Wait for the option bytes modification to complete */
            start = time_ms();
            do {
                if((uint32_t)(time_ms() - start) > H7_OPT_BUSY_TIMEOUT_MS) {
                    ELOG("Timeout while waiting for the option byte change (OPT_BUSY)\n");
                    stlink_set_error(sl, STLINK_ERR_TIMEOUT);
                    return (-1);
                }
                if(stlink_read_debug32(sl, STM32_FLASH_H7_OPTSR_CUR, &val)) {
                    return (-1);
                }
            } while ((val & (1 << STM32_FLASH_H7_OPTSR_OPT_BUSY)) != 0);

            /* Check for errors */
            if((val & (1 << STM32_FLASH_H7_OPTSR_OPTCHANGEERR)) != 0) {
                stlink_write_debug32(sl, STM32_FLASH_H7_OPTCCR, 1 << STM32_FLASH_H7_OPTCCR_CLR_OPTCHANGEERR);
                return -1;
            }
            break;

        default:
            /* Skip non-programmable registers */
            break;
        }

        len -= 4;
        addr += 4;
        base += 4;
    }

    return 0;
}

/**
  * @brief  Private Helper Function
  *         Write the option bytes of STM32L0/L1.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the first option byte word
  * @param  base Option bytes, 32 bit words
  * @param  len  Number of bytes, a multiple of 4
  * @retval 0 on success, -1 on failure
  * @note   The words are programmed as they are written (no OPTSTRT) and
  *         reloaded with OBL_LAUNCH in FLASH_PECR.
  */
static int32_t stlink_write_option_bytes_l0(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    const struct option_prog p = {get_stm32l0_flash_base(sl) + FLASH_PECR_OFF, 0, 1u << STM32_FLASH_L0_OBL_LAUNCH, 0};

    return (write_option_bytes_optstrt(sl, &p, addr, base, len));
}

/**
  * @brief  Private Helper Function
  *         Write the option register FLASH_OPTR of STM32L5/U3/U5.
  * @param  sl        Pointer to the stlink context
  * @param  option_cr New value of FLASH_OPTR
  * @retval 0 on success, -1 on failure
  * @note   The value is passed as little endian bytes, as in a file. They were
  *         built with shifts by 4, 8 and 12 bits, which wrote another value to
  *         FLASH_OPTR (e.g. 0xfff88aaa with TZEN set for 0x1feff8aa).
  */
static int32_t stlink_write_option_control_register_l5_u3_u5(stlink_t *sl, uint32_t option_cr) {
    uint32_t data;

    stlink_buf_write_u32((unsigned char *) &data, option_cr);
    return (write_option_bytes_optstrt(sl, &option_prog_l5_u3_u5, STM32_FLASH_L5_U3_U5_OPTR, (uint8_t *) &data, 4));
}

/**
 * Read option control register WB
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register_wb(stlink_t *sl, uint32_t *option_byte) {
    DLOG("@@@@ Read option control register byte from %#10x\n", STM32_FLASH_WB_OPTR);
    return stlink_read_debug32(sl, STM32_FLASH_WB_OPTR, option_byte);
}

/**
 * Write option control register WB
 * @param sl
 * @param option_cr
 * @return 0 on success, -ve on failure.
 */
static int32_t stlink_write_option_control_register_wb(stlink_t *sl, uint32_t option_cr) {
    int32_t ret = 0;

    // Clear errors
    clear_flash_error(sl);

    ILOG("Asked to write option control register %#10x to %#010x.\n",
         option_cr, STM32_FLASH_WB_OPTR);

    /* write option byte */
    stlink_write_debug32(sl, STM32_FLASH_WB_OPTR, option_cr);

    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    // Set Options Start bit
    uint32_t val = (1 << STM32_FLASH_WB_CR_OPTSTRT);
    stlink_write_debug32(sl, STM32_FLASH_WB_CR, val);

    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    ret = check_flash_error(sl);
    if(!ret) {
        ILOG("Wrote option bytes %#010x to %#010x!\n", option_cr, STM32_FLASH_WB_OPTR);
    }

    return ret;
}

/**
 * Read option bytes generic
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_bytes_generic(stlink_t *sl, uint32_t *option_byte) {
    DLOG("@@@@ Read option bytes boot address from %#10x\n", sl->option_base);
    return stlink_read_debug32(sl, sl->option_base, option_byte);
}

/**
  * @brief  Private Helper Function
  *         Program the option status register of STM32H5 and STM32C5.
  * @param  sl   Pointer to the stlink context
  * @param  base New value of FLASH_OPTSR (4 bytes)
  * @retval 0 on success, -1 on failure or if the request is refused
  * @note   The new value is written to FLASH_OPTSR_PRG and programmed with
  *         OPTSTRT in FLASH_OPTCR, which the caller has unlocked.
  *         Bits 15:8 hold PRODUCT_STATE (H5) or RDP_LEVEL (C5). Closing a
  *         device needs no authentication, opening it again does (debug
  *         authentication on H5, OEM key on C5), so a value that changes these
  *         bits is refused. The device should be reset afterwards: the
  *         reference manuals require a reset for some of the option bits and
  *         recommend it for the others.
  */
static int32_t stlink_write_option_bytes_h5_c5(stlink_t *sl, uint8_t *base) {
    uint32_t optcr_reg = STM32_FLASH_H5_OPTCR;
    uint32_t optsr_cur_reg = STM32_FLASH_H5_OPTSR_CUR;
    uint32_t optsr_prg_reg = STM32_FLASH_H5_OPTSR_PRG;
    uint32_t sr_reg = STM32_FLASH_H5_NSSR;
    uint32_t state_mask = STM32_FLASH_H5_OPTSR_PRODUCT_STATE_MASK;
    uint32_t buffer_mask = (1u << STM32_FLASH_H5_NSSR_WBNE) | (1u << STM32_FLASH_H5_NSSR_DBNE);
    uint32_t optstrt = (1u << STM32_FLASH_H5_OPTCR_OPTSTRT);
    uint32_t data, val;

    if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        optcr_reg = STM32_FLASH_C5_OPTCR;
        optsr_cur_reg = STM32_FLASH_C5_OPTSR_CUR;
        optsr_prg_reg = STM32_FLASH_C5_OPTSR_PRG;
        sr_reg = STM32_FLASH_C5_SR;
        state_mask = STM32_FLASH_C5_OPTSR_RDP_LEVEL_MASK;
        buffer_mask = (1u << STM32_FLASH_C5_SR_WBNE) | (1u << STM32_FLASH_C5_SR_DBNE);
        optstrt = (1u << STM32_FLASH_C5_OPTCR_OPTSTRT);
    }

    stlink_buf_write_u32((unsigned char *)&data, *(uint32_t *)(base));

    if(stlink_read_debug32(sl, optsr_cur_reg, &val)) {
        ELOG("Failed to read the current option bytes\n");
        return (-1);
    }

    if((data ^ val) & state_mask) {
        ELOG("Changing the product state or RDP level (bits 15:8) is refused: %#010x -> %#010x\n", val, data);
        return (-1);
    }

    // the caller has waited for BSY, both buffers have to be empty as well
    if(stlink_read_debug32(sl, sr_reg, &val) || (val & buffer_mask)) {
        ELOG("Flash write buffer or data buffer is not empty\n");
        return (-1);
    }

    clear_flash_error(sl);

    WLOG("Writing option bytes %#10x to %#10x\n", data, optsr_prg_reg);
    stlink_write_debug32(sl, optsr_prg_reg, data);

    // start the option byte change
    if(stlink_read_debug32(sl, optcr_reg, &val)) {
        ELOG("Failed to read the option control register\n");
        return (-1);
    }

    stlink_write_debug32(sl, optcr_reg, val | optstrt);

    if(wait_flash_busy_checked(sl) || check_flash_error(sl)) {
        return (-1);
    }

    ILOG("Option bytes programmed, the device should be reset now\n");
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Check the range of an option byte write against the option byte area
  *         and against what the write function of the device family programs.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the first option byte to write
  * @param  len  Number of bytes
  * @retval 0 if the range is written as given, -1 otherwise (logged and recorded
  *         as STLINK_ERR_PARAM, see stlink_last_error())
  * @note   The end of the range is calculated in 64 bit: addr + len wrapped
  *         around in 32 bit, so a huge length passed the check of the area.
  * @note   The rules follow the write functions of the families:
  *         - STM32C0, F2/F4, G0, G4, L4, H5 and C5 program one 32 bit value, the
  *           option register, from the first word of the data. The data has to
  *           start at stlink_t::option_base and hold at least 4 bytes: data of
  *           another address was written into the option register, and of fewer
  *           bytes the word was read beyond the data. Further bytes are not
  *           written (documented, logged as a warning).
  *         - STM32F7 writes one 32 bit word: word aligned, at least 4 bytes,
  *           further bytes are not written (warning). The address has to be an
  *           option register, see stlink_write_option_bytes().
  *         - STM32F0/F1/F3: stlink_write_option_bytes_f0() checks the range.
  *         - All others (STM32H7, L0/L1, WB/WL, L5, U3, U5) program 32 bit words
  *           from @p addr with stlink_write_debug32(): word aligned and a
  *           multiple of 4 bytes. On STM32H7 an unaligned start matched no
  *           option register, nothing was written and success was returned. The
  *           loops of H7, L0/L1 and WB/WL subtracted 4 from the length until it
  *           was 0: any other length wrapped around, and they read and wrote
  *           beyond the data. L5/U3/U5 dropped the remaining bytes and started
  *           the option byte programming without data for fewer than 4 bytes.
  */
static int32_t check_option_bytes_range(stlink_t *sl, stm32_addr_t addr, uint32_t len) {
    bool one_word = false; // the family programs one 32 bit word only
    bool valid;

    if(addr < sl->option_base || len == 0 ||
       (uint64_t) addr + len > (uint64_t) sl->option_base + sl->option_size) {
        ELOG("Option bytes %#010x (%u bytes) outside of the option byte area %#010x (%u bytes)\n",
             addr, len, sl->option_base, sl->option_size);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
    case STM32_FLASH_TYPE_F2_F4:
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
    case STM32_FLASH_TYPE_L4:
    case STM32_FLASH_TYPE_H5:
    case STM32_FLASH_TYPE_C5:
        one_word = true;
        valid = (addr == sl->option_base && len >= 4);
        break;
    case STM32_FLASH_TYPE_F7:
        one_word = true;
        valid = (addr % 4 == 0 && len >= 4);
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        valid = true; // checked by stlink_write_option_bytes_f0()
        break;
    default:
        valid = (addr % 4 == 0 && len % 4 == 0);
        break;
    }

    if(!valid) {
        if(one_word) {
            ELOG("Option bytes %#010x (%u bytes): one 32 bit word at %s is written\n", addr, len,
                 (sl->flash_type == STM32_FLASH_TYPE_F7) ? "a word aligned address" : "the option byte base");
        } else {
            ELOG("Option bytes %#010x (%u bytes): whole 32 bit words at word aligned addresses are written\n",
                 addr, len);
        }

        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    if(one_word && len > 4) {
        WLOG("Only the first 32 bit word of the %u bytes of option bytes is written\n", len);
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Wait for the flash controller and unlock the flash and the option
  *         bytes before the option bytes are programmed.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   STM32U3/U5: no data may wait in the write buffer (WDW) when the
  *         option bytes are programmed (RM0487); the programming is not started
  *         then (STLINK_ERR_FLASH).
  */
static int32_t unlock_option_bytes(stlink_t *sl) {
    // the option bytes are not unlocked and programmed while the controller is busy
    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    if((sl->flash_type == STM32_FLASH_TYPE_U3 || sl->flash_type == STM32_FLASH_TYPE_U5) &&
       is_flash_waiting_for_data_write(sl)) {
        ELOG("Flash write buffer not empty (WDW), option bytes not written\n");
        stlink_set_error(sl, STLINK_ERR_FLASH);
        return (-1);
    }

    if(unlock_flash_if(sl)) {
        ELOG("Flash unlock failed! System reset required to be able to unlock it again!\n");
        return (-1);
    }

    if(unlock_flash_option_if(sl)) {
        ELOG("Flash option unlock failed!\n");
        return (-1);
    }

    return (0);
}

/**
  * @brief  Write option bytes.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the first memory mapped option byte to write
  * @param  base Option bytes
  * @param  len  Number of bytes
  * @retval 0 on success, -1 on failure
  * @note   The range is checked by check_option_bytes_range() before the flash
  *         is unlocked: it has to lie inside the option byte area and match what
  *         the family programs; otherwise no option byte is written and the
  *         error is recorded as STLINK_ERR_PARAM (see stlink_last_error()). On
  *         STM32F0/F1/F3 stlink_write_option_bytes_f0() checks the start and the
  *         length after unlocking, before the option bytes are erased.
  * @note   STM32F7: the option bytes are programmed through FLASH_OPTCR and
  *         FLASH_OPTCR1 only (RM0410). A write to the memory mapped option bytes
  *         (stlink_t::option_base of the chip descriptions) is refused and
  *         recorded as STLINK_ERR_UNSUPPORTED. It is not redirected to
  *         FLASH_OPTCR, whose bits are arranged differently.
  */
int32_t stlink_write_option_bytes(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    int32_t ret = -1;

    if(sl->option_base == 0) {
        ELOG("Option bytes writing is currently not supported for connected chip\n");
        return (-1);
    }

    if(check_option_bytes_range(sl, addr, len)) {
        return (-1);
    }

    if(sl->flash_type == STM32_FLASH_TYPE_F7 && addr != STM32_FLASH_F7_OPTCR && addr != STM32_FLASH_F7_OPTCR1) {
        ELOG("STM32F7: the option bytes at %#010x are read-only, write FLASH_OPTCR or FLASH_OPTCR1 instead "
             "(st-flash --area=optcr, --area=optcr1)\n", addr);
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    if(unlock_option_bytes(sl)) {
        return (-1);
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        ret = stlink_write_option_control_register_c0(sl, stlink_buf_read_u32(base, 0)); // FLASH_OPTR, the first word
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        ret = stlink_write_option_bytes_f0(sl, addr, base, len);
        break;
    case STM32_FLASH_TYPE_F2_F4:
        ret = stlink_write_option_bytes_f4(sl, addr, base, len);
        break;
    case STM32_FLASH_TYPE_F7:
        ret = stlink_write_option_bytes_f7(sl, addr, base, len);
        break;
    case STM32_FLASH_TYPE_L0_L1:
        ret = stlink_write_option_bytes_l0(sl, addr, base, len);
        break;
    case STM32_FLASH_TYPE_L4:
        ret = write_option_bytes_optstrt(sl, &option_prog_l4, addr, base, len);
        break;
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
        ret = write_option_bytes_optstrt(sl, &option_prog_gx, addr, base, len);
        break;
    case STM32_FLASH_TYPE_H7:
        ret = stlink_write_option_bytes_h7(sl, addr, base, len);
        break;
    case STM32_FLASH_TYPE_WB_WL:
        ret = write_option_bytes_optstrt(sl, &option_prog_wb, addr, base, len);
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        ret = write_option_bytes_optstrt(sl, &option_prog_l5_u3_u5, addr, base, len);
        break;
    case STM32_FLASH_TYPE_H5:
    case STM32_FLASH_TYPE_C5:
        ret = stlink_write_option_bytes_h5_c5(sl, base);
        break;
    default: // not reached: for a flash type without option bytes unlock_option_bytes() has failed
        break;
    }

    if(ret) {
        ELOG("Flash option write failed!\n");
    } else {
        ILOG("Wrote %d option bytes to %#010x!\n", len, addr);
    }

    /* Re-lock flash. */
    lock_flash_option(sl);
    lock_flash(sl);

    return ret;
}

/**
  * @brief  Write option bytes from a binary file.
  * @param  sl   Pointer to the stlink context
  * @param  path Readable file path, should be a binary image of the option bytes
  * @param  addr Address of the memory mapped option bytes to write
  * @retval 0 on success, -1 on error
  * @note   The core is not started: the option byte area holds no vector table,
  *         the word at @p addr + 4 is an option byte or register value and no
  *         reset vector. Several families load the new option bytes only at
  *         the next reset, so the caller resets the device (st-flash does).
  * @note   A file that cannot be mapped is recorded as STLINK_ERR_FILE (see
  *         stlink_last_error()).
  */
int32_t stlink_fwrite_option_bytes(stlink_t *sl, const char *path, stm32_addr_t addr) {
    /* Write the file in flash at addr */
    int32_t err;
    mapped_file_t mf = MAPPED_FILE_INITIALIZER;

    if(stlink_map_file(&mf, path) == -1) {
        ELOG("stlink_map_file() == -1\n");
        stlink_set_error(sl, STLINK_ERR_FILE);
        return (-1);
    }

    stlink_progress_file(sl, path, &mf);

    err = stlink_write_option_bytes(sl, addr, mf.base, (uint32_t) mf.len);
    stlink_unmap_file(&mf);

    return (err);
}

/**
 * Read option control register 32
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register32(stlink_t *sl, uint32_t *option_byte) {
    if(sl->option_base == 0) {
        ELOG("Option bytes read is currently not supported for connected chip\n");
        return -1;
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        return stlink_read_debug32(sl, STM32_FLASH_C0_OPTR, option_byte);
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        return stlink_read_option_control_register_f0(sl, option_byte);
    case STM32_FLASH_TYPE_F7:
        return stlink_read_option_control_register_f7(sl, option_byte);
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        return stlink_read_debug32(sl, STM32_FLASH_L5_U3_U5_OPTR, option_byte);
    case STM32_FLASH_TYPE_WB_WL:
        return stlink_read_option_control_register_wb(sl, option_byte);
    default:
        return -1;
    }
}

/**
 * Write option control register 32
 * @param sl
 * @param option_cr
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_write_option_control_register32(stlink_t *sl, uint32_t option_cr) {
    int32_t ret = -1;

    if(unlock_option_bytes(sl)) {
        return (-1);
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        ret = stlink_write_option_control_register_c0(sl, option_cr);
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        ret = stlink_write_option_control_register_f0(sl, option_cr);
        break;
    case STM32_FLASH_TYPE_F7:
        ret = stlink_write_option_control_register_f7(sl, option_cr);
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        ret = stlink_write_option_control_register_l5_u3_u5(sl, option_cr);
        break;
    case STM32_FLASH_TYPE_WB_WL:
        ret =
            stlink_write_option_control_register_wb(sl, option_cr);
        break;
    default:
        ELOG("Option control register writing is currently not implemented for connected chip\n");
        break;
    }

    if(ret) {
        ELOG("Flash option write failed!\n");
    } else {
        ILOG("Wrote option control register %#010x!\n", option_cr);
    }

    /* Re-lock flash. */
    lock_flash_option(sl);
    lock_flash(sl);

    return ret;
}

/**
 * Read option control register1 32
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_control_register1_32(stlink_t *sl, uint32_t *option_byte) {
    if(sl->option_base == 0) {
        ELOG("Option bytes read is currently not supported for connected chip\n");
        return -1;
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_F2_F4:
        // FLASH_OPTCR1 only exists on the F4 parts with a second flash bank (F42x/F43x/F469/F479),
        // it holds the option bytes of bank 2
        if(sl->chip_id == STM32_CHIPID_F4_HD || sl->chip_id == STM32_CHIPID_F4_DSI) {
            return stlink_read_debug32(sl, STM32_FLASH_F4_OPTCR1, option_byte);
        }
        return -1;
    case STM32_FLASH_TYPE_F7:
        return stlink_read_option_control_register1_f7(sl, option_byte);
    default:
        return -1;
    }
}

/**
 * Write option control register1 32
 * @param sl
 * @param option_cr
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_write_option_control_register1_32(stlink_t *sl, uint32_t option_cr1) {
    int32_t ret = -1;

    if(unlock_option_bytes(sl)) {
        return (-1);
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_F2_F4:
        // FLASH_OPTCR1 only exists on the F4 parts with a second flash bank
        if(sl->chip_id == STM32_CHIPID_F4_HD || sl->chip_id == STM32_CHIPID_F4_DSI) {
            ret = stlink_write_option_control_register1_f4(sl, option_cr1);
        } else {
            ELOG("Option control register 1 writing is currently not implemented for "
                 "connected chip\n");
        }
        break;
    case STM32_FLASH_TYPE_F7:
        ret =
            stlink_write_option_control_register1_f7(sl, option_cr1);
        break;
    default:
        ELOG("Option control register 1 writing is currently not implemented for "
             "connected chip\n");
        break;
    }

    if(ret) {
        ELOG("Flash option write failed!\n");
    } else {
        ILOG("Wrote option control register 1 %#010x!\n", option_cr1);
    }

    lock_flash_option(sl);
    lock_flash(sl);

    return (ret);
}

/**
  * @brief  Read the option control register 2 (FLASH_OPTCR2).
  * @param  sl          Pointer to the stlink context
  * @param  option_byte Receives the register value
  * @retval 0 on success, negative value on failure or for an unsupported chip
  * @note   Only STM32F72x/F73x have this register, it holds the PCROP option
  *         bytes.
  */
int32_t stlink_read_option_control_register2_32(stlink_t *sl, uint32_t *option_byte) {
    if(sl->chip_id != STM32_CHIPID_F72xxx) {
        ELOG("Option control register 2 is not available on connected chip\n");
        return (-1);
    }

    return stlink_read_debug32(sl, STM32_FLASH_F7_OPTCR2, option_byte);
}

/**
  * @brief  Write the option control register 2 (FLASH_OPTCR2).
  * @param  sl         Pointer to the stlink context
  * @param  option_cr2 New register value (PCROP option bytes)
  * @retval 0 on success, negative value on failure or for an unsupported chip
  * @note   Only STM32F72x/F73x have this register. It is programmed together
  *         with the current value of FLASH_OPTCR, see optcr_start().
  */
int32_t stlink_write_option_control_register2_32(stlink_t *sl, uint32_t option_cr2) {
    int32_t ret;

    if(sl->chip_id != STM32_CHIPID_F72xxx) {
        ELOG("Option control register 2 is not available on connected chip\n");
        return (-1);
    }

    if(unlock_option_bytes(sl)) {
        return (-1);
    }

    clear_flash_error(sl);
    ret = optcr_start(sl, STM32_FLASH_F7_OPTCR2, option_cr2);

    if(ret) {
        ELOG("Flash option write failed!\n");
    } else {
        ILOG("Wrote option control register 2 %#010x!\n", option_cr2);
    }

    lock_flash_option(sl);
    lock_flash(sl);

    return (ret);
}

/**
  * @brief  Read the main option byte word.
  * @param  sl          Pointer to the stlink context
  * @param  option_byte Receives the value
  * @retval 0 on success, -1 on failure or if the device has no option bytes
  * @note   STM32C0 (and STM32U0, which uses its flash interface) and STM32G4
  *         are selected by their flash type and read FLASH_OPTR, the register
  *         that the write functions program. STM32G0 and STM32F2/F4 are still
  *         selected by chip id: G03x/G04x, G07x/G08x, F2, F405/407/415/417 and
  *         F446 read the option register, the other devices of these flash
  *         types the 32 bit word at stlink_t::option_base.
  */
int32_t stlink_read_option_bytes32(stlink_t *sl, uint32_t *option_byte) {
    if(sl->option_base == 0) {
        ELOG("Option bytes read is currently not supported for connected chip\n");
        return (-1);
    }

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        return stlink_read_debug32(sl, STM32_FLASH_C0_OPTR, option_byte);
    }

    if(sl->flash_type == STM32_FLASH_TYPE_G4 || sl->chip_id == STM32_CHIPID_G0_CAT1 ||
       sl->chip_id == STM32_CHIPID_G0_CAT2) {
        return stlink_read_option_bytes_gx(sl, option_byte);
    }

    if(sl->chip_id == STM32_CHIPID_F2) {
        return stlink_read_option_bytes_f2(sl, option_byte);
    }

    if(sl->chip_id == STM32_CHIPID_F4 || sl->chip_id == STM32_CHIPID_F446) {
        return stlink_read_option_bytes_f4(sl, option_byte);
    }

    return stlink_read_option_bytes_generic(sl, option_byte);
}

/**
 * Write option bytes 32
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_write_option_bytes32(stlink_t *sl, uint32_t option_byte) {
    uint32_t data; // option_byte as in the option byte area: little endian

    WLOG("About to write option byte %#10x to %#10x.\n", option_byte,
         sl->option_base);
    stlink_buf_write_u32((unsigned char *)&data, option_byte);
    return stlink_write_option_bytes(sl, sl->option_base, (uint8_t *)&data, 4);
}

/**
 * Read option bytes boot address 32
 * @param sl
 * @param option_byte
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_read_option_bytes_boot_add32(stlink_t *sl, uint32_t *option_byte) {
    if(sl->option_base == 0) {
        ELOG("Option bytes boot address read is currently not supported for connected chip\n");
        return -1;
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_F7:
        return stlink_read_option_bytes_boot_add_f7(sl, option_byte);
    default:
        return -1;
    }
}

/**
 * Write option bytes boot address 32
 * @param sl
 * @param option_bytes_boot_add
 * @return 0 on success, -ve on failure.
 */
int32_t stlink_write_option_bytes_boot_add32(stlink_t *sl, uint32_t option_bytes_boot_add) {
    int32_t ret = -1;

    if(unlock_option_bytes(sl)) {
        return (-1);
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_F7:
        ILOG("Asked to write option byte boot add %#010x.\n", option_bytes_boot_add);
        ret = stlink_write_option_control_register1_f7(sl, option_bytes_boot_add); // FLASH_OPTCR1 holds BOOT_ADD0/1
        break;
    default:
        ELOG("Option bytes boot address writing is currently not implemented for connected chip\n");
        break;
    }

    if(ret) {
        ELOG("Flash option write failed!\n");
    } else {
        ILOG("Wrote option bytes boot address %#010x!\n", option_bytes_boot_add);
    }

    /* Re-lock flash. */
    lock_flash_option(sl);
    lock_flash(sl);

    return ret;
}
