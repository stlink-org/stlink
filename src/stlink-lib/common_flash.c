/**
  ******************************************************************************
  * @file             common_flash.c
  * @brief            Flash operations
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "common_flash.h"

#include "calculate.h"
#include "common_flash_internal.h"
#include "flash_loader.h"
#include "helper.h"
#include "logging.h"
#include "map_file.h"
#include "progress.h"
#include "read_write.h"
#include "stlink_error_internal.h"
#include "stm32.h"


#define DEBUG_FLASH 0

// Upper bound for a single program/erase operation to finish. Mass erases are
// polled separately (wait_flash_busy_progress), so this only needs to cover
// the slowest page/sector erase with some margin.
#define FLASH_BUSY_TIMEOUT_MS 30000

/**
  * @brief  Private Helper Function
  *         STM32G0/G4: tell whether the device is operated in dual-bank mode.
  * @param  sl        Pointer to the stlink context
  * @param  dual_bank Receives true in dual-bank mode
  * @retval 0 on success, -1 if FLASH_OPTR cannot be read (logged)
  * @note   - G0B1/G0C1 (RM0444): 512 KB devices are always dual-bank, 256 KB
  *           devices only when FLASH_OPTR.DUAL_BANK is set, 128 KB devices are
  *           single-bank.
  *         - G4 Cat.3 (RM0440): dual-bank only when FLASH_OPTR.DBANK is set.
  *         - G4 Cat.2 and Cat.4 are always single-bank (no BKER/MER2 bits).
  */
static int32_t get_gx_dual_bank(stlink_t *sl, bool *dual_bank) {
    uint32_t optr_bit, optr;

    if(sl->flash_type == STM32_FLASH_TYPE_G0 && (sl->chip_flags & CHIP_F_HAS_DUAL_BANK) &&
       sl->flash_size == 256 * 1024) {
        optr_bit = STM32_FLASH_G0_OPTR_DUAL_BANK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G4 && sl->chip_id == STM32_CHIPID_G4_CAT3) {
        optr_bit = STM32_FLASH_G4_OPTR_DBANK;
    } else {
        *dual_bank = (sl->flash_type == STM32_FLASH_TYPE_G0 && (sl->chip_flags & CHIP_F_HAS_DUAL_BANK) &&
                      sl->flash_size > 256 * 1024);
        return (0);
    }

    if(read_flash_reg(sl, STM32_FLASH_Gx_OPTR, &optr)) {
        return (-1);
    }

    *dual_bank = (optr >> optr_bit) & 1u;
    return (0);
}

uint32_t get_stm32l0_flash_base(stlink_t *sl) {
    switch (sl->chip_id) {
    case STM32_CHIPID_L0_CAT1:
    case STM32_CHIPID_L0_CAT2:
    case STM32_CHIPID_L0_CAT3:
    case STM32_CHIPID_L0_CAT5:
        return (STM32_FLASH_L0_REGS_ADDR);

    case STM32_CHIPID_L1_CAT2:
    case STM32_CHIPID_L1_MD:
    case STM32_CHIPID_L1_MD_PLUS:
    case STM32_CHIPID_L1_MD_PLUS_HD:
    case STM32_CHIPID_L152_RE:
        return (STM32_FLASH_L1_REGS_ADDR);

    default:
        WLOG("Flash base use default L0 address\n");
        return (STM32_FLASH_L0_REGS_ADDR);
    }
}

/* STM32L5: Switch to voltage range 0 if currently set to range 2.
 * Voltage range 0 or 1 is needed to perform flash operations (RM0438 p. 181).
 */
static int32_t set_stm32l5_voltage_range_0(stlink_t *sl) {
    uint32_t mask = 0b11 << STM32L5_PWR_CR1_VOS;
    uint32_t reg_val;
    int32_t ret;

    ret = stlink_read_debug32(sl, STM32L5_PWR_CR1, &reg_val);
    if (ret) {
        return ret;
    }

    if ((reg_val & mask) == (0b10 << STM32L5_PWR_CR1_VOS)) {
        reg_val &= ~mask;
        ret = stlink_write_debug32(sl, STM32L5_PWR_CR1, reg_val);
        if (ret) {
            return ret;
        }
    }

    return 0;
}

/**
  * @brief  STM32U3: Switch to voltage range 1.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, the non-zero result of a failed register access, or
  *         -1 if the MSIS clock or a voltage range does not become ready within
  *         1 s
  * @note   Needed to program flash as described in RM0487, p. 333. A timeout
  *         is recorded as STLINK_ERR_TIMEOUT (see stlink_last_error()).
  */
static int32_t set_stm32u3_voltage_range_1(stlink_t *sl) {
    int32_t ret;
    uint32_t reg_val;
    uint32_t start;

    /* Turn on PWR clock. */
    ret = stlink_write_debug32(sl, STM32U3_RCC_AHB1ENR2, STM32U3_RCC_AHB2_PWREN);
    if (ret) {
        return ret;
    }

    /* Check if voltage range 1 is already set. */
    ret = stlink_read_debug32(sl, STM32U3_PWR_VOSR, &reg_val);
    if (ret) {
        return ret;
    }
    const uint32_t range_1_mask = (1 << STM32U3_PWR_VOSR_R1EN) | (1 << STM32U3_PWR_VOSR_BOOSTEN) |
                                  (1 << STM32U3_PWR_VOSR_R1RDY) | (1 << STM32U3_PWR_VOSR_BOOSTRDY);
    if ((reg_val & range_1_mask) == range_1_mask) {
        return 0;
    }

    /* Turn on MSIS clock. */
    ret = stlink_read_debug32(sl, STM32U3_RCC_CR, &reg_val);
    if (ret) {
        return ret;
    }
    if (!(reg_val & (1 << STM32U3_RCC_CR_MSISON))) {
        ret = stlink_write_debug32(sl, STM32U3_RCC_CR, reg_val | (1 << STM32U3_RCC_CR_MSISON));
        if (ret) {
            return ret;
        }
        start = time_ms();
        while (!(reg_val & (1 << STM32U3_RCC_CR_MSISON))) {
            if ((uint32_t)(time_ms() - start) > 1000) {
                ELOG("Timeout while waiting for MSIS clock to turn on.\n");
                stlink_set_error(sl, STLINK_ERR_TIMEOUT);
                return -1;
            }
            ret = stlink_read_debug32(sl, STM32U3_RCC_CR, &reg_val);
            if (ret) {
                return ret;
            }
        }
    }

    /* Select MSIS clock as EPOD input clock. With MSIS, BOOSTDIV is forced by hardware and does not
     * have to be selected. */
    ret = stlink_write_debug32(sl, STM32U3_RCC_CFGR4, 1 << STM32U3_RCC_CFGR4_BOOSTSEL);
    if (ret) {
        return ret;
    }

    reg_val = 0x00;
    /* Wait for current voltage range to be ready. */
    const uint32_t range_en_mask = (1 << STM32U3_PWR_VOSR_R1EN) | (1 << STM32U3_PWR_VOSR_R2EN);
    start = time_ms();
    while (!(reg_val & range_en_mask) ||
           ((reg_val >> (STM32U3_PWR_VOSR_R1RDY - STM32U3_PWR_VOSR_R1EN)) & range_en_mask) !=
               (reg_val & range_en_mask)) {
        if ((uint32_t)(time_ms() - start) > 1000) {
            ELOG("Timeout while waiting for current voltage range to be ready.\n");
            stlink_set_error(sl, STLINK_ERR_TIMEOUT);
            return -1;
        }
        ret = stlink_read_debug32(sl, STM32U3_PWR_VOSR, &reg_val);
        if (ret) {
            return ret;
        }
    }

    /* Set voltage range. */
    reg_val = (1 << STM32U3_PWR_VOSR_R1EN) | (1 << STM32U3_PWR_VOSR_BOOSTEN);
    ret = stlink_write_debug32(sl, STM32U3_PWR_VOSR, reg_val);
    if (ret) {
        return ret;
    }
    start = time_ms();
    while ((reg_val & range_1_mask) != range_1_mask) {
        if ((uint32_t)(time_ms() - start) > 1000) {
            ELOG("Timeout while waiting for voltage range 1 to be ready.\n");
            stlink_set_error(sl, STLINK_ERR_TIMEOUT);
            return -1;
        }
        ret = stlink_read_debug32(sl, STM32U3_PWR_VOSR, &reg_val);
        if (ret) {
            return ret;
        }
    }

    return 0;
}

uint32_t get_stm32l5_u3_u5_flash_base(stlink_t *sl) {
    return (sl->flash_secure ? STM32_FLASH_L5_U3_U5_SEC_REGS_ADDR : STM32_FLASH_L5_U3_U5_REGS_ADDR);
}

/*
 * STM32L5/U3/U5: flash control, status and key register of the active security domain.
 * With TrustZone enabled, secure pages are erased and programmed through the secure
 * registers (SECCR, SECSR, SECKEYR), see stlink_flash_secure_enable().
 */
uint32_t get_stm32l5_u3_u5_flash_cr(stlink_t *sl) {
    return (sl->flash_secure ? STM32_FLASH_L5_U3_U5_SECCR : STM32_FLASH_L5_U3_U5_NSCR);
}

uint32_t get_stm32l5_u3_u5_flash_sr(stlink_t *sl) {
    return (sl->flash_secure ? STM32_FLASH_L5_U3_U5_SECSR : STM32_FLASH_L5_U3_U5_NSSR);
}

/**
  * @brief  Private Helper Function
  *         Get the error flags of the flash status register of the connected chip.
  * @param  sl Pointer to the stlink context
  * @retval Bit mask of the error flags, 0 for an unknown flash type
  * @note   Clearing and checking the flags both use this mask, so they always
  *         agree; only on STM32H7 the check is limited to a part of it, see
  *         check_flash_error(). Flags that only some members of a family have
  *         are added by chip id, because their bits are reserved on the other
  *         members.
  */
static uint32_t get_flash_sr_error_mask(stlink_t *sl) {
    uint32_t mask = 0;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        if(sl->chip_id == STM32_CHIPID_U031xx || sl->chip_id == STM32_CHIPID_U073xx_U083xx) {
            mask = STM32_FLASH_U0_SR_ERROR_MASK;
        } else {
            mask = STM32_FLASH_C0_SR_ERROR_MASK;
        }
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        mask = FLASH_SR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_F2_F4:
        mask = STM32_FLASH_F4_SR_ERROR_MASK;
        if(sl->chip_id != STM32_CHIPID_F2 && sl->chip_id != STM32_CHIPID_F4) {
            mask |= (1 << STM32_FLASH_F4_SR_RDERR);
        }
        break;
    case STM32_FLASH_TYPE_F7:
        mask = STM32_FLASH_F7_SR_ERROR_MASK;
        if(sl->chip_id == STM32_CHIPID_F72xxx) {
            mask |= (1 << STM32_FLASH_F7_SR_RD_ERR);
        }
        break;
    case STM32_FLASH_TYPE_G0:
        mask = STM32_FLASH_G0_SR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_G4:
        mask = STM32_FLASH_G4_SR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_H7:
        mask = STM32_FLASH_H7_SR_ERROR_MASK;
        if(sl->chip_id != STM32_CHIPID_H7Ax) {
            mask |= (1 << STM32_FLASH_H7_SR_OPERR);
        }
        if(sl->chip_id != STM32_CHIPID_H74xxx) {
            mask |= (1 << STM32_FLASH_H7_SR_CRCRDERR);
        }
        break;
    case STM32_FLASH_TYPE_L0_L1:
        if(get_stm32l0_flash_base(sl) == STM32_FLASH_L1_REGS_ADDR) {
            mask = STM32_FLASH_L1_SR_ERROR_MASK;
            if(sl->chip_id != STM32_CHIPID_L1_MD && sl->chip_id != STM32_CHIPID_L1_CAT2) {
                mask |= (1 << STM32_FLASH_L1_SR_OPTVERRUSR);
            }
        } else {
            mask = STM32_FLASH_L0_SR_ERROR_MASK;
        }
        break;
    case STM32_FLASH_TYPE_L4:
        mask = STM32_FLASH_L4_SR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        mask = sl->flash_secure ? STM32_FLASH_L5_U3_U5_SECSR_ERROR_MASK : STM32_FLASH_L5_U3_U5_NSSR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_H5:
        mask = STM32_FLASH_H5_NSSR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_WB_WL:
        mask = STM32_FLASH_WB_SR_ERROR_MASK;
        break;
    case STM32_FLASH_TYPE_WB0:
        mask = STM32_FLASH_WB0_IRQ_ERR_MASK;
        break;
    case STM32_FLASH_TYPE_C5:
        mask = STM32_FLASH_C5_SR_ERROR_MASK;
        break;
    default:
        break;
    }

    return (mask);
}

static uint32_t get_stm32l5_u3_u5_flash_keyr(stlink_t *sl) {
    return (sl->flash_secure ? STM32_FLASH_L5_U3_U5_SECKEYR : STM32_FLASH_L5_U3_U5_NSKEYR);
}

bool stlink_is_secure_flash_addr(stlink_t *sl, stm32_addr_t addr) {
    return ((sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
             sl->flash_type == STM32_FLASH_TYPE_U5) &&
            addr >= STM32_FLASH_SECURE_BASE && addr < STM32_FLASH_SECURE_BASE + sl->flash_size);
}

/*
 * STM32L5/U3/U5 with TrustZone enabled (FLASH_OPTR.TZEN = 1): secure flash pages can
 * only be erased and programmed through the secure flash alias (0x0c000000) and the
 * secure flash registers, using secure transfers on the MEM-AP. The secure area itself
 * is defined by the option bytes (SECWM) and is not changed here.
 *
 * Switches the flash base address to the secure alias for all subsequent flash
 * operations. Requires an ST-LINK firmware which accepts the CSW in memory commands.
 */
int32_t stlink_flash_secure_enable(stlink_t *sl) {
    uint32_t optr;

    if(sl->flash_type != STM32_FLASH_TYPE_L5 && sl->flash_type != STM32_FLASH_TYPE_U3 &&
       sl->flash_type != STM32_FLASH_TYPE_U5) {
        ELOG("The secure flash alias is only supported for STM32L5/U3/U5 devices\n");
        return (-1);
    }

    if(!(sl->version.flags & STLINK_F_HAS_CSW)) {
        ELOG("Secure memory access requires ST-LINK firmware V2J32 / V3J2 or newer, "
             "please update the ST-LINK firmware\n");
        return (-1);
    }

    if(stlink_read_debug32(sl, STM32_FLASH_L5_U3_U5_OPTR, &optr)) {
        ELOG("Failed to read FLASH_OPTR\n");
        return (-1);
    }

    if(!(optr & (1u << STM32_FLASH_L5_U3_U5_OPTR_TZEN))) {
        ELOG("TrustZone is disabled (FLASH_OPTR.TZEN = 0), the flash has no secure alias. "
             "Use the non-secure address range starting at %#010x instead\n", STM32_FLASH_BASE);
        return (-1);
    }

    if((optr & STM32_FLASH_L5_U3_U5_OPTR_RDP_MASK) != STM32_FLASH_L5_U3_U5_OPTR_RDP_LEVEL_0) {
        ELOG("Secure flash access requires RDP level 0 (FLASH_OPTR.RDP = %#04x)\n",
             optr & STM32_FLASH_L5_U3_U5_OPTR_RDP_MASK);
        return (-1);
    }

    sl->secure_csw = STLINK_CSW_SECURE;
    sl->flash_secure = true;
    sl->flash_base = STM32_FLASH_SECURE_BASE;

    ILOG("TrustZone enabled: using the secure flash alias at %#010x\n", sl->flash_base);
    return (0);
}

uint32_t read_flash_cr(stlink_t *sl, uint32_t bank) {
    uint32_t reg, res;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        reg = STM32_FLASH_C0_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        reg = STM32_FLASH_F4_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        reg = STM32_FLASH_F7_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        reg = STM32_FLASH_Gx_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        reg = STM32_FLASH_L4_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        reg = get_stm32l5_u3_u5_flash_cr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        reg = STM32_FLASH_H5_NSCR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        reg = STM32_FLASH_WB_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        reg = STM32_FLASH_C5_CR;
    } else {
        reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
    }

    // The callers set or clear single bits of the value and write it back: after a failed read
    // they get a register without any bit set, so no bit of an undefined value is written.
    if(stlink_read_debug32(sl, reg, &res)) {
        res = 0;
    }

#if DEBUG_FLASH
    DLOG("CR:0x%x\n", res);
#endif
    return (res);
}

/**
  * @brief  Read a register of the flash controller whose value is modified and
  *         written back.
  * @param  sl  Pointer to the stlink context
  * @param  reg Address of the register
  * @param  val Receives the value
  * @retval 0 on success, -1 if the register cannot be read (logged)
  * @note   The callers write nothing after a failed read: the value would be
  *         undefined or the one of an earlier read, and the same registers hold
  *         the bits that select and start an operation.
  */
int32_t read_flash_reg(stlink_t *sl, uint32_t reg, uint32_t *val) {
    if(stlink_read_debug32(sl, reg, val)) {
        ELOG("Failed to read the flash register %#010x\n", reg);
        return (-1);
    }

    return (0);
}

void lock_flash(stlink_t *sl) {
    uint32_t cr_lock_shift = 0, cr_reg = 0, n = 0, cr2_reg = 0;
    uint32_t cr_mask = 0xffffffffu;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
        cr_lock_shift = STM32_FLASH_C0_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3) {
        cr_reg = FLASH_CR;
        cr_lock_shift = FLASH_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
        cr_reg = FLASH_CR;
        cr2_reg = FLASH_CR2;
        cr_lock_shift = FLASH_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        cr_reg = STM32_FLASH_F4_CR;
        cr_lock_shift = STM32_FLASH_F4_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        cr_reg = STM32_FLASH_F7_CR;
        cr_lock_shift = STM32_FLASH_F7_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
        cr_lock_shift = STM32_FLASH_Gx_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = STM32_FLASH_H7_CR1;
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            cr2_reg = STM32_FLASH_H7_CR2;
        }
        cr_lock_shift = STM32_FLASH_H7_CR_LOCK;
        cr_mask = ~(1u << STM32_FLASH_H7_CR_SER);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        cr_reg = get_stm32l0_flash_base(sl) + FLASH_PECR_OFF;
        cr_lock_shift = STM32_FLASH_L0_PELOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        cr_reg = STM32_FLASH_L4_CR;
        cr_lock_shift = STM32_FLASH_L4_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
        cr_lock_shift = STM32_FLASH_L5_U3_U5_NSCR_NSLOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        cr_reg = STM32_FLASH_H5_NSCR;
        cr_lock_shift = STM32_FLASH_H5_NSCR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
        cr_lock_shift = STM32_FLASH_WB_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        cr_lock_shift = STM32_FLASH_C5_CR_LOCK;
    } else {
        ELOG("unsupported flash method, abort\n");
        return;
    }

    stlink_read_debug32(sl, cr_reg, &n);
    n &= cr_mask;
    n |= (1u << cr_lock_shift);
    stlink_write_debug32(sl, cr_reg, n);

    if(cr2_reg) {
        n = read_flash_cr(sl, BANK_2) | (1u << cr_lock_shift);
        stlink_write_debug32(sl, cr2_reg, n);
    }
}

/*
 * Write 'val' to the register through which the status flags of the given
 * bank are cleared. On most families this is the status register itself
 * (flags are rc_w1), but some families have read-only status registers and a
 * dedicated clear register with CLR_* bits at the same positions as the
 * status flags (H5: NSCCR, H7: CCR1/CCR2, C5: CCR). Writing the status
 * register on those parts is a no-op and leaves latched errors in place.
 */
static inline int32_t write_flash_sr(stlink_t *sl, uint32_t bank, uint32_t val) {
    uint32_t sr_reg;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        sr_reg = STM32_FLASH_C0_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3 ||
               sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
        sr_reg = (bank == BANK_1) ? FLASH_SR : FLASH_SR2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        sr_reg = STM32_FLASH_F4_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        sr_reg = STM32_FLASH_F7_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        sr_reg = STM32_FLASH_Gx_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        // FLASH_SR1/SR2 are read-only, flags are cleared through FLASH_CCR1/CCR2
        sr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CCR1 : STM32_FLASH_H7_CCR2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        sr_reg = get_stm32l0_flash_base(sl) + FLASH_SR_OFF;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        sr_reg = STM32_FLASH_L4_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        sr_reg = get_stm32l5_u3_u5_flash_sr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        // FLASH_NSSR is read-only, flags are cleared through FLASH_NSCCR
        sr_reg = STM32_FLASH_H5_NSCCR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        sr_reg = STM32_FLASH_WB_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        sr_reg = STM32_FLASH_WB0_IRQRAW;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        // FLASH_SR is read-only, flags are cleared through FLASH_CCR
        sr_reg = STM32_FLASH_C5_CCR;
    } else {
        ELOG("method 'write_flash_sr' is unsupported\n");
        return (-1);
    }

    return stlink_write_debug32(sl, sr_reg, val);
}

/**
  * @brief  Private Helper Function
  *         Tell whether CRCRDERR is set in a flash status register of the STM32H7.
  * @param  sl     Pointer to the stlink context
  * @param  sr_reg Address of FLASH_SR1 or FLASH_SR2
  * @retval Bit mask of CRCRDERR if the flag is set, 0 if it is clear or the
  *         register could not be read
  * @note   Chip id 0x450 covers the H745/747/755/757, which have CRCRDERR, and
  *         the H742/743/750/753, where the bit is reserved, so the error mask
  *         leaves the flag out for this id. Clearing it only where it reads as
  *         set covers the first group without writing a reserved bit on the
  *         second.
  */
static uint32_t get_h7_crcrderr_flag(stlink_t *sl, uint32_t sr_reg) {
    uint32_t sr = 0;

    if(stlink_read_debug32(sl, sr_reg, &sr)) {
        return (0);
    }

    return (sr & (1 << STM32_FLASH_H7_SR_CRCRDERR));
}

void clear_flash_error(stlink_t *sl) {
    uint32_t mask = get_flash_sr_error_mask(sl);

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F2_F4:
    case STM32_FLASH_TYPE_F7:
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
    case STM32_FLASH_TYPE_L0_L1:
    case STM32_FLASH_TYPE_L4:
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
    case STM32_FLASH_TYPE_WB_WL:
    case STM32_FLASH_TYPE_WB0:
    case STM32_FLASH_TYPE_C5:
        // C5 resolves to FLASH_CCR in write_flash_sr() (SR is read-only)
        write_flash_sr(sl, BANK_1, mask);
        break;
    case STM32_FLASH_TYPE_F1_XL:
        write_flash_sr(sl, BANK_1, mask);
        write_flash_sr(sl, BANK_2, mask);
        break;
    case STM32_FLASH_TYPE_H7:
        // write_flash_sr() resolves to FLASH_CCR1/CCR2 here (SR1/SR2 are read-only)
        write_flash_sr(sl, BANK_1, mask | get_h7_crcrderr_flag(sl, STM32_FLASH_H7_SR1));
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            write_flash_sr(sl, BANK_2, mask | get_h7_crcrderr_flag(sl, STM32_FLASH_H7_SR2));
        }
        break;
    case STM32_FLASH_TYPE_H5:
        // H5 has a dedicated clear-control register; writing 1 clears the flag.
        stlink_write_debug32(sl, STM32_FLASH_H5_NSCCR, STM32_FLASH_H5_NSCCR_CLEAR_ALL);
        break;
    default:
        break;
    }
}

// Value of read_flash_sr() for a status register that cannot be read or does not exist
#define FLASH_SR_UNREADABLE ((uint32_t) -1)

uint32_t read_flash_sr(stlink_t *sl, uint32_t bank) {
    uint32_t res, sr_reg;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        sr_reg = STM32_FLASH_C0_SR;
    } else if((sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3) ||
               (sl->flash_type == STM32_FLASH_TYPE_F1_XL)) {
        sr_reg = (bank == BANK_1) ? FLASH_SR : FLASH_SR2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        sr_reg = STM32_FLASH_F4_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        sr_reg = STM32_FLASH_F7_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        sr_reg = STM32_FLASH_Gx_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        sr_reg = (bank == BANK_1) ? STM32_FLASH_H7_SR1 : STM32_FLASH_H7_SR2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        sr_reg = get_stm32l0_flash_base(sl) + FLASH_SR_OFF;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        sr_reg = STM32_FLASH_L4_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        sr_reg = get_stm32l5_u3_u5_flash_sr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        sr_reg = STM32_FLASH_H5_NSSR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        sr_reg = STM32_FLASH_WB_SR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        sr_reg = STM32_FLASH_WB0_IRQRAW;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        sr_reg = STM32_FLASH_C5_SR;
    } else {
        ELOG("method 'read_flash_sr' is unsupported\n");
        return (FLASH_SR_UNREADABLE);
    }

    // A status register that cannot be read reads as busy and with every error flag set, so
    // that no operation counts as finished without an error.
    if(stlink_read_debug32(sl, sr_reg, &res)) {
        return (FLASH_SR_UNREADABLE);
    }

    return (res);
}

uint32_t is_flash_busy(stlink_t *sl) {
    uint32_t sr_busy_shift;
    uint32_t res;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        sr_busy_shift = STM32_FLASH_C0_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3 ||
               sl->flash_type == STM32_FLASH_TYPE_F1_XL ||
               sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        sr_busy_shift = FLASH_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        sr_busy_shift = STM32_FLASH_F4_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        sr_busy_shift = STM32_FLASH_F7_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0) {
        // RM0444 sec. 3.3.7/3.3.8: an operation is only finished once BSY1, BSY2
        // (bank 2 on dual-bank devices, reads as 0 otherwise) and CFGBSY are all
        // cleared. Starting the next operation while CFGBSY is still set results
        // in PGSERR (see #1473).
        return read_flash_sr(sl, BANK_1) &
               ((1u << STM32_FLASH_Gx_SR_BSY) | (1u << STM32_FLASH_G0_SR_BSY2) |
                (1u << STM32_FLASH_G0_SR_CFGBSY));
    } else if(sl->flash_type == STM32_FLASH_TYPE_G4) {
        sr_busy_shift = STM32_FLASH_Gx_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        sr_busy_shift = STM32_FLASH_H7_SR_QW;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        sr_busy_shift = STM32_FLASH_L4_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        sr_busy_shift = STM32_FLASH_L5_U3_U5_NSSR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        sr_busy_shift = STM32_FLASH_H5_NSSR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        sr_busy_shift = STM32_FLASH_WB_SR_BSY;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        // a new C5 program/erase operation may only start when the controller and
        // both internal buffers are idle (RM0522 single-write sequence).
        return read_flash_sr(sl, BANK_1) &
               ((1u << STM32_FLASH_C5_SR_BSY) | (1u << STM32_FLASH_C5_SR_WBNE) |
                (1u << STM32_FLASH_C5_SR_DBNE));
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        res = read_flash_sr(sl, BANK_1);

        if(res == FLASH_SR_UNREADABLE) {
            return (res); // not readable: busy, as for the other families
        }

        uint32_t has_errors = res & STM32_FLASH_WB0_IRQ_ERR_MASK;
        return !has_errors && ((~res) & STM32_FLASH_WB0_IRQ_CMDDONE);
    } else {
        ELOG("method 'is_flash_busy' is unsupported\n");
        return (-1);
    }

    res = read_flash_sr(sl, BANK_1) & (1 << sr_busy_shift);

    if(sl->flash_type == STM32_FLASH_TYPE_F1_XL ||
        (sl->flash_type == STM32_FLASH_TYPE_H7 &&
         sl->chip_flags & CHIP_F_HAS_DUAL_BANK)) {
        res |= read_flash_sr(sl, BANK_2) & (1 << sr_busy_shift);
    }

    return (res);
}

/**
  * @brief  Wait until the flash controller is idle and tell whether it is.
  * @param  sl Pointer to the stlink context
  * @retval 0 if the flash controller is idle, -1 if it is still busy after
  *         FLASH_BUSY_TIMEOUT_MS (logged, recorded as STLINK_ERR_TIMEOUT, see
  *         stlink_last_error()) or if its status register cannot be read
  * @note   A status register that cannot be read reads as busy, see
  *         read_flash_sr(). It is read once more while the controller is busy,
  *         to tell the two apart and to end the wait at once.
  */
int32_t wait_flash_busy_checked(stlink_t *sl) {
    uint32_t start = time_ms();

    while (is_flash_busy(sl)) {
        uint32_t sr = read_flash_sr(sl, BANK_1);

        if(sr == FLASH_SR_UNREADABLE) {
            ELOG("Failed to read the status of the flash controller\n");
            return (-1);
        }

        if((uint32_t)(time_ms() - start) > FLASH_BUSY_TIMEOUT_MS) {
            ELOG("Timeout while waiting for the flash controller (SR: %#010x)\n", sr);
            stlink_set_error(sl, STLINK_ERR_TIMEOUT);
            return (-1);
        }
    }

    return (0);
}

/**
  * @brief  Wait until the flash controller is idle.
  * @param  sl Pointer to the stlink context
  * @retval None
  * @note   wait_flash_busy_checked() without its result: the signature is part
  *         of the ABI of libstlink.so.1 and stays void.
  */
void wait_flash_busy(stlink_t *sl) {
    (void) wait_flash_busy_checked(sl);
}

uint32_t is_flash_waiting_for_data_write(stlink_t *sl) {
    uint32_t sr_wdw_shift;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        sr_wdw_shift = STM32_FLASH_U3_U5_NSSR_WDW;
        break;
    default:
        ELOG("method 'is_flash_waiting_for_data_write' is unsupported\n");
        return (-1);
        break;
    }

    return read_flash_sr(sl, BANK_1) & (1 << sr_wdw_shift);
}

/* STM32H7: error flags that report a failed program or erase operation */
#define STM32_FLASH_H7_SR_WRITE_ERROR_MASK                                 \
    ((1 << STM32_FLASH_H7_SR_WRPERR) | (1 << STM32_FLASH_H7_SR_PGSERR) |   \
     (1 << STM32_FLASH_H7_SR_STRBERR) | (1 << STM32_FLASH_H7_SR_INCERR) |  \
     (1 << STM32_FLASH_H7_SR_OPERR))

/**
  * @brief  Check the flash status register(s) for errors and log them.
  * @param  sl Pointer to the stlink context
  * @retval 0 if no error flag is set, -1 otherwise
  * @note   On STM32H7 only the flags of a failed program or erase operation
  *         are evaluated (WRPERR, PGSERR, STRBERR, INCERR, OPERR). RDPERR,
  *         RDSERR, SNECCERR, DBECCERR and CRCRDERR are raised by read accesses
  *         and by CRC runs. clear_flash_error() clears them as well, but they
  *         do not tell whether the checked operation failed.
  * @note   A set error flag is recorded as STLINK_ERR_FLASH (see
  *         stlink_last_error()).
  */
int32_t check_flash_error(stlink_t *sl) {
    uint32_t res = 0;
    uint32_t WRPERR, PROGERR, PGAERR;
    uint32_t mask = get_flash_sr_error_mask(sl);

    WRPERR = PROGERR = PGAERR = 0;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_C0_SR_WRPERR);
        PROGERR = (1 << STM32_FLASH_C0_SR_PROGERR);
        PGAERR = (1 << STM32_FLASH_C0_SR_PGAERR);
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        res = read_flash_sr(sl, BANK_1) & mask;
        if(sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
            res |= read_flash_sr(sl, BANK_2) & mask;
        }
        WRPERR = (1 << FLASH_SR_WRPRT_ERR);
        PROGERR = (1 << FLASH_SR_PG_ERR);
        break;
    case STM32_FLASH_TYPE_F2_F4:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_F4_SR_WRPERR);
        PGAERR = (1 << STM32_FLASH_F4_SR_PGAERR);
        break;
    case STM32_FLASH_TYPE_F7:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_F7_SR_WRP_ERR);
        PROGERR = (1 << STM32_FLASH_F7_SR_PGP_ERR);
        break;
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
        res = read_flash_sr(sl, BANK_1) & mask;
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            res |= read_flash_sr(sl, BANK_2) & mask;
        }
        WRPERR = (1 << STM32_FLASH_Gx_SR_WRPERR);
        PROGERR = (1 << STM32_FLASH_Gx_SR_PROGERR);
        PGAERR = (1 << STM32_FLASH_Gx_SR_PGAERR);
        break;
    case STM32_FLASH_TYPE_H7:
        mask &= STM32_FLASH_H7_SR_WRITE_ERROR_MASK;
        res = read_flash_sr(sl, BANK_1) & mask;
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            res |= read_flash_sr(sl, BANK_2) & mask;
        }
        WRPERR = (1 << STM32_FLASH_H7_SR_WRPERR);
        break;
    case STM32_FLASH_TYPE_L0_L1:
        res = read_flash_sr(sl, BANK_1) & mask;
        if(get_stm32l0_flash_base(sl) != STM32_FLASH_L1_REGS_ADDR) {
            PROGERR = (1 << STM32_FLASH_L0_SR_NOTZEROERR);
        }
        WRPERR = (1 << STM32_FLASH_L0_SR_WRPERR);
        PGAERR = (1 << STM32_FLASH_L0_SR_PGAERR);
        break;
    case STM32_FLASH_TYPE_L4:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_L4_SR_WRPERR);
        PROGERR = (1 << STM32_FLASH_L4_SR_PROGERR);
        PGAERR = (1 << STM32_FLASH_L4_SR_PGAERR);
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_L5_U3_U5_NSSR_NSWRPERR);
        PROGERR = (1 << STM32_FLASH_L5_U3_U5_NSSR_NSPROGERR);
        PGAERR = (1 << STM32_FLASH_L5_U3_U5_NSSR_NSPGAERR);
        break;
    case STM32_FLASH_TYPE_H5:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_H5_NSSR_WRPERR);
        PROGERR = (1 << STM32_FLASH_H5_NSSR_PGSERR);
        PGAERR = (1 << STM32_FLASH_H5_NSSR_STRBERR);
        break;
    case STM32_FLASH_TYPE_WB_WL:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_WB_SR_WRPERR);
        PROGERR = (1 << STM32_FLASH_WB_SR_PROGERR);
        PGAERR = (1 << STM32_FLASH_WB_SR_PGAERR);
        break;
    case STM32_FLASH_TYPE_C5:
        res = read_flash_sr(sl, BANK_1) & mask;
        WRPERR = (1 << STM32_FLASH_C5_SR_WRPERR);
        break;
    case STM32_FLASH_TYPE_WB0:
        res = read_flash_sr(sl, BANK_1) & mask;
        if (res) {
            if (res & STM32_FLASH_WB0_IRQ_CMDERR) {
                ELOG("Internal error: COMMAND written while busy!\n");
            }
            if (res & STM32_FLASH_WB0_IRQ_ILLCMD) {
                ELOG("FLASH has refused operation (write protected?)\n");
            }
            stlink_set_error(sl, STLINK_ERR_FLASH);
            return -1;
        }
        break;
    default:
        break;
    }

    if(res) {
        if(WRPERR && (WRPERR & res) == WRPERR) {
            ELOG("Flash memory is write protected\n");
            res &= ~WRPERR;
        } else if(PROGERR && (PROGERR & res) == PROGERR) {
            ELOG("Flash memory contains a non-erased value\n");
            res &= ~PROGERR;
        } else if(PGAERR && (PGAERR & res) == PGAERR) {
            ELOG("Invalid flash address\n");
            res &= ~PGAERR;
        }

        if(res) { ELOG("Flash programming error: %#010x\n", res); }
        stlink_set_error(sl, STLINK_ERR_FLASH);
        return (-1);
    }

    return (0);
}

static inline uint32_t is_flash_locked(stlink_t *sl) {
    /* return non zero for true */
    uint32_t cr_lock_shift;
    uint32_t cr_reg;
    uint32_t n;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
        cr_lock_shift = STM32_FLASH_C0_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3 ||
               sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
        cr_reg = FLASH_CR;
        cr_lock_shift = FLASH_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        cr_reg = STM32_FLASH_F4_CR;
        cr_lock_shift = STM32_FLASH_F4_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        cr_reg = STM32_FLASH_F7_CR;
        cr_lock_shift = STM32_FLASH_F7_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
        cr_lock_shift = STM32_FLASH_Gx_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = STM32_FLASH_H7_CR1;
        cr_lock_shift = STM32_FLASH_H7_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        cr_reg = get_stm32l0_flash_base(sl) + FLASH_PECR_OFF;
        cr_lock_shift = STM32_FLASH_L0_PELOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        cr_reg = STM32_FLASH_L4_CR;
        cr_lock_shift = STM32_FLASH_L4_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
        cr_lock_shift = STM32_FLASH_L5_U3_U5_NSCR_NSLOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        cr_reg = STM32_FLASH_H5_NSCR;
        cr_lock_shift = STM32_FLASH_H5_NSCR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
        cr_lock_shift = STM32_FLASH_WB_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        cr_lock_shift = STM32_FLASH_C5_CR_LOCK;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        return 0;
    } else {
        ELOG("unsupported flash method, abort\n");
        return (-1);
    }

    // a failed read leaves the state unknown: reported as locked, so that unlock_flash_if() fails
    if(stlink_read_debug32(sl, cr_reg, &n)) {
        ELOG("Failed to read the flash control register\n");
        return (1);
    }

    return (n & (1u << cr_lock_shift));
}

static void unlock_flash(stlink_t *sl) {
    uint32_t key_reg, key2_reg = 0;
    uint32_t flash_key1 = FLASH_KEY1;
    uint32_t flash_key2 = FLASH_KEY2;
    /* The unlock sequence consists of 2 write cycles where 2 key values are
     * written to the FLASH_KEYR register. An invalid sequence results in a
     * definitive lock of the FPEC block until next reset.
     */

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        key_reg = STM32_FLASH_C0_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3) {
        key_reg = FLASH_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
        key_reg = FLASH_KEYR;
        key2_reg = FLASH_KEYR2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        key_reg = STM32_FLASH_F4_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        key_reg = STM32_FLASH_F7_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        key_reg = STM32_FLASH_Gx_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        key_reg = STM32_FLASH_H7_KEYR1;
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            key2_reg = STM32_FLASH_H7_KEYR2;
        }
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        key_reg = get_stm32l0_flash_base(sl) + FLASH_PEKEYR_OFF;
        flash_key1 = STM32_FLASH_L0_PEKEY1;
        flash_key2 = STM32_FLASH_L0_PEKEY2;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        key_reg = STM32_FLASH_L4_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5) {
        key_reg = get_stm32l5_u3_u5_flash_keyr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_U3) {
        key_reg = get_stm32l5_u3_u5_flash_keyr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_U5) {
        key_reg = get_stm32l5_u3_u5_flash_keyr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        key_reg = STM32_FLASH_H5_NSKEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        key_reg = STM32_FLASH_WB_KEYR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        key_reg = STM32_FLASH_C5_KEYR;
    } else {
        ELOG("unsupported flash method, abort\n");
        return;
    }

    stlink_write_debug32(sl, key_reg, flash_key1);
    stlink_write_debug32(sl, key_reg, flash_key2);

    if(key2_reg) {
        stlink_write_debug32(sl, key2_reg, flash_key1);
        stlink_write_debug32(sl, key2_reg, flash_key2);
    }
}

/**
  * @brief  Unlock the flash if it is locked.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 if the voltage range cannot be set or the flash
  *         stays locked
  * @note   STM32L5 and U3 need a voltage range that allows flash operations
  *         (L5: range 0 or 1, RM0438; U3: range 1, RM0487). It is set here, before
  *         the lock check, so that it is also in place when the flash is already
  *         unlocked.
  */
int32_t unlock_flash_if(stlink_t *sl) {
    if((sl->flash_type == STM32_FLASH_TYPE_L5 && set_stm32l5_voltage_range_0(sl)) ||
       (sl->flash_type == STM32_FLASH_TYPE_U3 && set_stm32u3_voltage_range_1(sl))) {
        return (-1);
    }

    if(is_flash_locked(sl)) {
        unlock_flash(sl);

        if(is_flash_locked(sl)) {
            WLOG("Failed to unlock flash!\n");
            return (-1);
        }
    }

    DLOG("Successfully unlocked flash\n");
    return (0);
}

/**
  * @brief  Lock the option byte control register(s).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 for an unsupported flash type or if a register
  *         could not be read
  * @note   The lock bit is set in the value read back from the register. If
  *         that read fails nothing is written: the value would be undefined
  *         and the same registers also hold the bits that start an operation.
  */
int32_t lock_flash_option(stlink_t *sl) {
    uint32_t optlock_shift, optcr_reg, n, optcr2_reg = 0;
    int32_t active_bit_level = 1;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        optcr_reg = STM32_FLASH_C0_CR;
        optlock_shift = STM32_FLASH_C0_CR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        optcr_reg = FLASH_CR;
        optlock_shift = FLASH_CR_OPTWRE;
        active_bit_level = 0;
        break;
    case STM32_FLASH_TYPE_F2_F4:
        optcr_reg = STM32_FLASH_F4_OPTCR;
        optlock_shift = STM32_FLASH_F4_OPTCR_LOCK;
        break;
    case STM32_FLASH_TYPE_F7:
        optcr_reg = STM32_FLASH_F7_OPTCR;
        optlock_shift = STM32_FLASH_F7_OPTCR_LOCK;
        break;
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
        optcr_reg = STM32_FLASH_Gx_CR;
        optlock_shift = STM32_FLASH_Gx_CR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_H5:
        optcr_reg = STM32_FLASH_H5_OPTCR;
        optlock_shift = STM32_FLASH_H5_OPTCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_C5:
        optcr_reg = STM32_FLASH_C5_OPTCR;
        optlock_shift = STM32_FLASH_C5_OPTCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_H7:
        optcr_reg = STM32_FLASH_H7_OPTCR;
        optlock_shift = STM32_FLASH_H7_OPTCR_OPTLOCK;
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            optcr2_reg = STM32_FLASH_H7_OPTCR2;
        }
        break;
    case STM32_FLASH_TYPE_L0_L1:
        optcr_reg = get_stm32l0_flash_base(sl) + FLASH_PECR_OFF;
        optlock_shift = STM32_FLASH_L0_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_L4:
        optcr_reg = STM32_FLASH_L4_CR;
        optlock_shift = STM32_FLASH_L4_CR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        optcr_reg = STM32_FLASH_L5_U3_U5_NSCR;
        optlock_shift = STM32_FLASH_L5_U3_U5_NSCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_WB_WL:
        optcr_reg = STM32_FLASH_WB_CR;
        optlock_shift = STM32_FLASH_WB_CR_OPTLOCK;
        break;
    default:
        ELOG("unsupported flash method, abort\n");
        return -1;
    }

    if(stlink_read_debug32(sl, optcr_reg, &n)) {
        ELOG("Failed to read the option control register, lock state left unchanged\n");
        return (-1);
    }

    if(active_bit_level == 0) {
        n &= ~(1u << optlock_shift);
    } else {
        n |= (1u << optlock_shift);
    }

    stlink_write_debug32(sl, optcr_reg, n);

    if(optcr2_reg) {
        if(stlink_read_debug32(sl, optcr2_reg, &n)) {
            ELOG("Failed to read the option control register 2, lock state left unchanged\n");
            return (-1);
        }

        if(active_bit_level == 0) {
            n &= ~(1u << optlock_shift);
        } else {
            n |= (1u << optlock_shift);
        }

        stlink_write_debug32(sl, optcr2_reg, n);
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Tell whether the option byte control register is locked.
  * @param  sl Pointer to the stlink context
  * @retval true if the register is locked, the flash type is unsupported or
  *         the register could not be read; false if it is unlocked
  * @note   A failed read leaves the state unknown. It is reported as locked,
  *         so that unlock_flash_option_if() fails and no option byte operation
  *         is started on an undefined register value.
  */
static bool is_flash_option_locked(stlink_t *sl) {
    uint32_t optlock_shift, optcr_reg;
    int32_t active_bit_level = 1;
    uint32_t n;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        optcr_reg = STM32_FLASH_C0_CR;
        optlock_shift = STM32_FLASH_C0_CR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        optcr_reg = FLASH_CR;
        optlock_shift = FLASH_CR_OPTWRE;
        active_bit_level = 0; /* bit is "option write enable", not lock */
        break;
    case STM32_FLASH_TYPE_F2_F4:
        optcr_reg = STM32_FLASH_F4_OPTCR;
        optlock_shift = STM32_FLASH_F4_OPTCR_LOCK;
        break;
    case STM32_FLASH_TYPE_F7:
        optcr_reg = STM32_FLASH_F7_OPTCR;
        optlock_shift = STM32_FLASH_F7_OPTCR_LOCK;
        break;
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
        optcr_reg = STM32_FLASH_Gx_CR;
        optlock_shift = STM32_FLASH_Gx_CR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_H5:
        optcr_reg = STM32_FLASH_H5_OPTCR;
        optlock_shift = STM32_FLASH_H5_OPTCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_C5:
        optcr_reg = STM32_FLASH_C5_OPTCR;
        optlock_shift = STM32_FLASH_C5_OPTCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_H7:
        optcr_reg = STM32_FLASH_H7_OPTCR;
        optlock_shift = STM32_FLASH_H7_OPTCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_L0_L1:
        optcr_reg = get_stm32l0_flash_base(sl) + FLASH_PECR_OFF;
        optlock_shift = STM32_FLASH_L0_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_L4:
        optcr_reg = STM32_FLASH_L4_CR;
        optlock_shift = STM32_FLASH_L4_CR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        optcr_reg = STM32_FLASH_L5_U3_U5_NSCR;
        optlock_shift = STM32_FLASH_L5_U3_U5_NSCR_OPTLOCK;
        break;
    case STM32_FLASH_TYPE_WB_WL:
        optcr_reg = STM32_FLASH_WB_CR;
        optlock_shift = STM32_FLASH_WB_CR_OPTLOCK;
        break;
    default:
        ELOG("unsupported flash method, abort\n");
        return -1;
    }

    if(stlink_read_debug32(sl, optcr_reg, &n)) {
        ELOG("Failed to read the option control register\n");
        return (true);
    }

    if(active_bit_level == 0) {
        return (!(n & (1u << optlock_shift)));
    }

    return (n & (1u << optlock_shift));
}

static int32_t unlock_flash_option(stlink_t *sl) {
    uint32_t optkey_reg, optkey2_reg = 0;
    uint32_t optkey1 = FLASH_OPTKEY1;
    uint32_t optkey2 = FLASH_OPTKEY2;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        optkey_reg = STM32_FLASH_C0_OPT_KEYR;
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        optkey_reg = FLASH_OPTKEYR;
        optkey1 = STM32_FLASH_F0_OPTKEY1;
        optkey2 = STM32_FLASH_F0_OPTKEY2;
        break;
    case STM32_FLASH_TYPE_F2_F4:
        optkey_reg = STM32_FLASH_F4_OPT_KEYR;
        break;
    case STM32_FLASH_TYPE_F7:
        optkey_reg = STM32_FLASH_F7_OPT_KEYR;
        break;
    case STM32_FLASH_TYPE_G0:
    case STM32_FLASH_TYPE_G4:
        optkey_reg = STM32_FLASH_Gx_OPTKEYR;
        break;
    case STM32_FLASH_TYPE_H5:
        optkey_reg = STM32_FLASH_H5_OPTKEYR;
        break;
    case STM32_FLASH_TYPE_C5:
        optkey_reg = STM32_FLASH_C5_OPTKEYR;
        break;
    case STM32_FLASH_TYPE_H7:
        optkey_reg = STM32_FLASH_H7_OPT_KEYR;
        break;
    case STM32_FLASH_TYPE_L0_L1:
        optkey_reg = get_stm32l0_flash_base(sl) + FLASH_OPTKEYR_OFF;
        optkey1 = STM32_FLASH_L0_OPTKEY1;
        optkey2 = STM32_FLASH_L0_OPTKEY2;
        break;
    case STM32_FLASH_TYPE_L4:
        optkey_reg = STM32_FLASH_L4_OPTKEYR;
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        optkey_reg = STM32_FLASH_L5_U3_U5_OPTKEYR;
        break;
    case STM32_FLASH_TYPE_WB_WL:
        optkey_reg = STM32_FLASH_WB_OPT_KEYR;
        break;
    default:
        ELOG("unsupported flash method, abort\n");
        return (-1);
    }

    stlink_write_debug32(sl, optkey_reg, optkey1);
    stlink_write_debug32(sl, optkey_reg, optkey2);

    if(optkey2_reg) {
        stlink_write_debug32(sl, optkey2_reg, optkey1);
        stlink_write_debug32(sl, optkey2_reg, optkey2);
    }

    return (0);
}

int32_t unlock_flash_option_if(stlink_t *sl) {
    if(is_flash_option_locked(sl)) {
        if(unlock_flash_option(sl)) {
            ELOG("Could not unlock flash option!\n");
            return (-1);
        }

        if(is_flash_option_locked(sl)) {
            ELOG("Failed to unlock flash option!\n");
            return (-1);
        }
    }

    DLOG("Successfully unlocked flash option\n");
    return (0);
}

void write_flash_cr_psiz(stlink_t *sl, uint32_t n,
                                       uint32_t bank) {
    uint32_t cr_reg, psize_shift;
    uint32_t x = read_flash_cr(sl, bank);

    if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
        psize_shift = STM32_FLASH_H7_CR_PSIZE;
    } else {
        cr_reg = STM32_FLASH_F4_CR;
        psize_shift = 8;
    }

    x &= ~(0x03 << psize_shift);
    x |= (n << psize_shift);
#if DEBUG_FLASH
    DLOG("PSIZ:0x%x 0x%x\n", x, n);
#endif
    stlink_write_debug32(sl, cr_reg, x);
}

void clear_flash_cr_pg(stlink_t *sl, uint32_t bank) {
    uint32_t cr_reg, n;
    uint32_t bit = FLASH_CR_PG;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        cr_reg = STM32_FLASH_F4_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        cr_reg = STM32_FLASH_F7_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
        bit = STM32_FLASH_H7_CR_PG;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        cr_reg = STM32_FLASH_L4_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        cr_reg = STM32_FLASH_H5_NSCR;
        bit = STM32_FLASH_H5_NSCR_PG;
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        bit = STM32_FLASH_C5_CR_PG;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
        cr_reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
    } else {
        cr_reg = FLASH_CR;
    }

    n = read_flash_cr(sl, bank) & ~(1 << bit);
    stlink_write_debug32(sl, cr_reg, n);
}

/* ------------------------------------------------------------------------ */

/**
  * @brief  Private Helper Function
  *         Wait until the flash controller has finished a mass erase and report
  *         the progress.
  * @param  sl Pointer to the stlink context
  * @retval 0 if the flash controller is idle, -1 if its status register cannot
  *         be read
  * @note   There is no timeout: the duration of a mass erase depends on the
  *         device and its flash size. A status register that cannot be read
  *         reads as busy (see read_flash_sr()) and ends the wait.
  */
static int32_t wait_flash_busy_progress(stlink_t *sl) {
    int32_t i = 0;
    stlink_progress_event(sl, STLINK_PROGRESS_MASS_ERASE_START, false);

    while (is_flash_busy(sl)) {
        if(read_flash_sr(sl, BANK_1) == FLASH_SR_UNREADABLE) {
            ELOG("Failed to read the status of the flash controller\n");
            return (-1);
        }

        usleep(10000);
        i++;

        if(i % 100 == 0) {
            stlink_progress_event(sl, STLINK_PROGRESS_MASS_ERASE_TICK, false);
        }
    }

    stlink_progress_event(sl, STLINK_PROGRESS_MASS_ERASE_DONE, false);
    return (0);
}

static inline void write_flash_ar(stlink_t *sl, uint32_t n, uint32_t bank) {
    stlink_write_debug32(sl, (bank == BANK_1) ? FLASH_AR : FLASH_AR2, n);
}

static inline void write_flash_cr_snb(stlink_t *sl, uint32_t n, uint32_t bank) {
    uint32_t cr_reg, snb_mask, snb_shift, ser_shift;
    uint32_t x = read_flash_cr(sl, bank);

    if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
        if(sl->chip_id == STM32_CHIPID_H7Ax) {
            // H7A3/H7B0/H7B3 select one of up to 128 sectors per bank in SSN[6:0]
            snb_mask = STM32_FLASH_H7Ax_CR_SSN1_MASK;
            snb_shift = STM32_FLASH_H7Ax_CR_SSN1;
        } else {
            snb_mask = STM32_FLASH_H7_CR_SNB_MASK;
            snb_shift = STM32_FLASH_H7_CR_SNB;
        }
        ser_shift = STM32_FLASH_H7_CR_SER;
    } else {
        cr_reg = STM32_FLASH_F4_CR;
        snb_mask = STM32_FLASH_F4_CR_SNB_MASK;
        snb_shift = STM32_FLASH_F4_CR_SNB;
        ser_shift = STM32_FLASH_F4_CR_SER;
    }

    x &= ~snb_mask;
    x |= (n << snb_shift);
    x |= (1 << ser_shift);
#if DEBUG_FLASH
    DLOG("SNB:0x%x 0x%x\n", x, n);
#endif
    stlink_write_debug32(sl, cr_reg, x);
}

/**
  * @brief  Private Helper Function
  *         Set the page erase bit (PER) in the flash control register.
  * @param  sl   Pointer to the stlink context
  * @param  bank BANK_1 or BANK_2
  * @retval 0 on success, -1 if the register cannot be read (logged); nothing is
  *         written then
  */
static int32_t set_flash_cr_per(stlink_t *sl, uint32_t bank) {
    uint32_t cr_reg, val;
    uint32_t per_shift = FLASH_CR_PER;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        per_shift = STM32_FLASH_C5_CR_PER;
    } else {
        cr_reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
    }

    if(read_flash_reg(sl, cr_reg, &val)) {
        return (-1);
    }

    val |= (1 << per_shift);
    stlink_write_debug32(sl, cr_reg, val);
    return (0);
}

static void clear_flash_cr_per(stlink_t *sl, uint32_t bank) {
    uint32_t cr_reg;
    uint32_t per_shift = FLASH_CR_PER;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        per_shift = STM32_FLASH_C5_CR_PER;
    } else {
        cr_reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
    }

    const uint32_t n = read_flash_cr(sl, bank) & ~(1 << per_shift);
    stlink_write_debug32(sl, cr_reg, n);
}

static inline void write_flash_cr_bker_pnb(stlink_t *sl, uint32_t n) {
    // Clear EOP and all error flags.
    stlink_write_debug32(sl, STM32_FLASH_L4_SR, STM32_FLASH_L4_SR_CLEAR_MASK);
    uint32_t x = read_flash_cr(sl, BANK_1);
    x &= ~STM32_FLASH_L4_CR_OPBITS;
    x &= ~STM32_FLASH_L4_CR_PAGEMASK;
    x &= ~(1 << STM32_FLASH_L4_CR_MER1);
    x &= ~(1 << STM32_FLASH_L4_CR_MER2);
    x |= (n << STM32_FLASH_L4_CR_PNB);
    x |= (uint32_t) (1lu << STM32_FLASH_L4_CR_PER);
#if DEBUG_FLASH
    DLOG("BKER:PNB:0x%x 0x%x\n", x, n);
#endif
    stlink_write_debug32(sl, STM32_FLASH_L4_CR, x);
}

/**
  * @brief  Private Helper Function
  *         Set the start bit of an operation in the flash control register.
  * @param  sl   Pointer to the stlink context
  * @param  bank BANK_1 or BANK_2
  * @retval 0 on success, -1 if the register cannot be read (logged); nothing is
  *         written then, the operation has not been started
  */
static int32_t set_flash_cr_strt(stlink_t *sl, uint32_t bank) {
    uint32_t val, cr_reg, cr_strt;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
        cr_strt = 1 << STM32_FLASH_C0_CR_STRT;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        cr_reg = STM32_FLASH_F4_CR;
        cr_strt = 1 << STM32_FLASH_F4_CR_STRT;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        cr_reg = STM32_FLASH_F7_CR;
        cr_strt = 1 << STM32_FLASH_F7_CR_STRT;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
        cr_strt = (1 << STM32_FLASH_Gx_CR_STRT);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
        cr_strt = 1 << STM32_FLASH_H7_CR_START(sl->chip_id);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        cr_reg = STM32_FLASH_L4_CR;
        cr_strt = (1 << STM32_FLASH_L4_CR_STRT);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
        cr_strt = (1 << STM32_FLASH_L5_U3_U5_NSCR_NSSTRT);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        cr_reg = STM32_FLASH_H5_NSCR;
        cr_strt = (1 << STM32_FLASH_H5_NSCR_STRT);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
        cr_strt = (1 << STM32_FLASH_WB_CR_STRT);
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        cr_strt = (1 << STM32_FLASH_C5_CR_STRT);
    } else {
        cr_reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
        cr_strt = (1 << FLASH_CR_STRT);
    }

    if(read_flash_reg(sl, cr_reg, &val)) {
        return (-1);
    }

    val |= cr_strt;
    stlink_write_debug32(sl, cr_reg, val);
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Set or clear the mass erase bits in the flash control register.
  * @param  sl   Pointer to the stlink context
  * @param  v    true: set, false: clear
  * @param  bank BANK_1 or BANK_2
  * @retval 0 on success, -1 if the control register or the bank mode of
  *         STM32G0/G4 (FLASH_OPTR) cannot be read; nothing is written then
  */
static int32_t set_flash_cr_mer(stlink_t *sl, bool v, uint32_t bank) {
    uint32_t val, cr_reg, cr_mer, cr_pg;
    bool dual_bank;

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
        cr_mer = 1 << FLASH_CR_MER;
        cr_pg = 1 << FLASH_CR_PG;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        cr_reg = STM32_FLASH_F4_CR;
        cr_mer = 1 << FLASH_CR_MER;
        if(sl->chip_id == STM32_CHIPID_F4_HD || sl->chip_id == STM32_CHIPID_F4_DSI) {
            // F42x/F43x/F469/F479: MER only erases bank 1, bank 2 needs MER1
            cr_mer |= 1 << STM32_FLASH_F4_CR_MER1;
        }
        cr_pg = 1 << FLASH_CR_PG;
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        cr_reg = STM32_FLASH_F7_CR;
        cr_mer = 1 << FLASH_CR_MER;
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            // F76x/F77x in dual-bank mode: MER only erases bank 1, bank 2 needs MER2.
            // MER2 must stay cleared in single-bank mode.
            cr_mer |= 1 << STM32_FLASH_F7_CR_MER2;
        }
        cr_pg = 1 << FLASH_CR_PG;
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
        cr_mer = (1 << STM32_FLASH_Gx_CR_MER1);

        if(get_gx_dual_bank(sl, &dual_bank)) {
            return (-1);
        }

        if(dual_bank) {
            cr_mer |= (1 << STM32_FLASH_Gx_CR_MER2);
        }
        cr_pg = (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
        cr_mer = (1 << STM32_FLASH_H7_CR_BER);
        cr_pg = (1 << STM32_FLASH_H7_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        cr_reg = STM32_FLASH_L4_CR;
        cr_mer = (1 << STM32_FLASH_L4_CR_MER1) | (1 << STM32_FLASH_L4_CR_MER2);
        cr_pg = (1 << STM32_FLASH_L4_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
        cr_mer = (1 << STM32_FLASH_L5_U3_U5_NSCR_NSMER1) | (1 << STM32_FLASH_L5_U3_U5_NSCR_NSMER2);
        cr_pg = (1 << STM32_FLASH_L5_U3_U5_NSCR_NSPG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        cr_reg = STM32_FLASH_H5_NSCR;
        cr_mer = (1 << STM32_FLASH_H5_NSCR_MER);
        cr_pg = (1 << STM32_FLASH_H5_NSCR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
        cr_mer = (1 << FLASH_CR_MER);
        cr_pg = (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        cr_mer = (1 << STM32_FLASH_C5_CR_MER);
        cr_pg = (1 << STM32_FLASH_C5_CR_PG);
    } else {
        cr_reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
        cr_mer = (1 << FLASH_CR_MER);
        cr_pg = (1 << FLASH_CR_PG);
    }

    if(read_flash_reg(sl, cr_reg, &val)) {
        return (-1);
    }

    if(val & cr_pg) {
        // STM32F030 will drop MER bit if PG was set
        val &= ~cr_pg;
        stlink_write_debug32(sl, cr_reg, val);
    }

    if(v) {
        val |= cr_mer;
    } else {
        val &= ~cr_mer;
    }

    stlink_write_debug32(sl, cr_reg, val);
    return (0);
}

/**
  * @brief  Erase a page of flash, assumes sl is fully populated with things like
  *         chip/core ids.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr An address in the flash page to erase
  * @retval 0 on success, -1 on failure
  * @note   A page size of 0 (stlink_t::flash_pgsz) is rejected as
  *         STLINK_ERR_PARAM before the flash is accessed: the page numbers
  *         below are offsets divided by the page size, a division by 0.
  * @note   If the flash cannot be unlocked (unlock_flash_if()) or a register
  *         whose value is written back or that holds the bank mode cannot be
  *         read (read_flash_reg()), -1 is returned and nothing more is written:
  *         no erase is started on a locked flash or with an undefined page or
  *         bank selection.
  */
int32_t stlink_erase_flash_page(stlink_t *sl, stm32_addr_t flashaddr) {
    int32_t ret = 0; // result of the wait for the erase operation

    if(sl->flash_pgsz == 0) {
        ELOG("Flash page size unknown, page erase failed\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    // wait for ongoing op to finish, no erase is started while the controller is busy
    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    // clear flash IO errors
    clear_flash_error(sl);

    if(sl->flash_type == STM32_FLASH_TYPE_F2_F4 ||
       sl->flash_type == STM32_FLASH_TYPE_F7 ||
       sl->flash_type == STM32_FLASH_TYPE_L4) {
        // unlock if locked
        if(unlock_flash_if(sl)) {
            return (-1);
        }

        // select the page to erase

        // STM32L4
        if(sl->flash_type == STM32_FLASH_TYPE_L4) {
            // calculate the actual bank+page from the address
            uint32_t page;

            if(calculate_L4_device_page(sl, flashaddr, &page)) {
                return (-1);
            }

            DLOG("EraseFlash - Page:0x%x Size:0x%x\n", page,
                 stlink_calculate_pagesize(sl, flashaddr));

            write_flash_cr_bker_pnb(sl, page);

            // STM32F7
        } else if(sl->chip_id == STM32_CHIPID_F7 ||
                   sl->chip_id == STM32_CHIPID_F76xxx) {
            // calculate the actual page from the address
            uint32_t sector = calculate_F7_device_sectornum(sl, flashaddr);

            DLOG("EraseFlash - Sector:0x%x Size:0x%x\n", sector,
                 stlink_calculate_pagesize(sl, flashaddr));

            // in dual-bank mode the SNB values of bank 2 (sectors 12 to 23) start at 16
            if(sector >= 12) {
                sector += 4;
            }

            write_flash_cr_snb(sl, sector, BANK_1);

            // STM32F2
            // STM32F4
        } else {
            // calculate the actual page from the address
            uint32_t sector = calculate_F4_device_sectornum(sl, flashaddr);

            DLOG("EraseFlash - Sector:0x%x Size:0x%x\n", sector,
                 stlink_calculate_pagesize(sl, flashaddr));

            // with two banks the SNB values of bank 2 (sectors 12 to 23) start at 16
            if((sl->chip_flags & CHIP_F_HAS_DUAL_BANK) && sector >= 12) {
                sector += 4;
            }

            write_flash_cr_snb(sl, sector, BANK_1);
        }

        if(set_flash_cr_strt(sl, BANK_1)) { // start erase operation
            return (-1);
        }

        ret = wait_flash_busy_checked(sl); // wait for completion
        lock_flash(sl);                    // TODO: fails to program if this is in
#if DEBUG_FLASH
        DLOG("Erase Final CR:0x%x\n", read_flash_cr(sl, BANK_1));
#endif

        // STM32L0
        // STM32L1
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {

        uint32_t val;
        uint32_t flash_regs_base = get_stm32l0_flash_base(sl);

        // check if the locks are set
        if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
            return (-1);
        }

        if((val & (1 << 0)) || (val & (1 << 1))) {
            // disable pecr protection
            stlink_write_debug32(sl, flash_regs_base + FLASH_PEKEYR_OFF, STM32_FLASH_L0_PEKEY1);
            stlink_write_debug32(sl, flash_regs_base + FLASH_PEKEYR_OFF, STM32_FLASH_L0_PEKEY2);

            // check pecr.pelock is cleared
            if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
                return (-1);
            }

            if(val & (1 << 0)) {
                WLOG("pecr.pelock not clear (%#x)\n", val);
                return (-1);
            }

            // unlock program memory
            stlink_write_debug32(sl, flash_regs_base + FLASH_PRGKEYR_OFF, STM32_FLASH_L0_PRGKEY1);
            stlink_write_debug32(sl, flash_regs_base + FLASH_PRGKEYR_OFF, STM32_FLASH_L0_PRGKEY2);

            // check pecr.prglock is cleared
            if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
                return (-1);
            }

            if(val & (1 << 1)) {
                WLOG("pecr.prglock not clear (%#x)\n", val);
                return (-1);
            }
        }

        // set pecr.{erase,prog}
        val |= (1 << 9) | (1 << 3);
        stlink_write_debug32(sl, flash_regs_base + FLASH_PECR_OFF, val);

        // write 0 to the first word of the page to be erased
        stlink_write_debug32(sl, flashaddr, 0);

        /* MP: It is better to wait for clearing the busy bit after issuing page
         * erase command, even though PM0062 recommends to wait before it.
         * Test shows that a few iterations is performed in the following loop
         * before busy bit is cleared.
         */
        ret = wait_flash_busy_checked(sl);

        // reset lock bits
        if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
            return (-1);
        }

        val |= (1 << 0) | (1 << 1) | (1 << 2);
        stlink_write_debug32(sl, flash_regs_base + FLASH_PECR_OFF, val);
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4 ||
               sl->flash_type == STM32_FLASH_TYPE_L5 ||
               sl->flash_type == STM32_FLASH_TYPE_U3 ||
               sl->flash_type == STM32_FLASH_TYPE_U5 ||
               sl->flash_type == STM32_FLASH_TYPE_WB_WL ||
               sl->flash_type == STM32_FLASH_TYPE_C0 ||
               sl->flash_type == STM32_FLASH_TYPE_C5) {
        uint32_t val;

        if(unlock_flash_if(sl)) {
            return (-1);
        }

        // STM32G0/G4 set PER together with PNB/BKER in a single write below (as
        // the ST HAL does): on G0, setting PER already sets CFGBSY (RM0444).
        if(sl->flash_type != STM32_FLASH_TYPE_G0 && sl->flash_type != STM32_FLASH_TYPE_G4 &&
           set_flash_cr_per(sl, BANK_1)) { // set the 'enable Flash erase' bit
            return (-1);
        }

        // set the page to erase

        // STM32G0
        // STM32G4
        if(sl->flash_type == STM32_FLASH_TYPE_G0 || sl->flash_type == STM32_FLASH_TYPE_G4) {
            bool is_g0 = (sl->flash_type == STM32_FLASH_TYPE_G0);
            uint32_t pnb_len = is_g0 ? STM32_FLASH_G0_CR_PNB_LEN
                             : (sl->chip_id == STM32_CHIPID_G4_CAT4) ? STM32_FLASH_G4_CAT4_CR_PNB_LEN
                             : STM32_FLASH_G4_CR_PNB_LEN;
            uint32_t pnb_mask = (1u << pnb_len) - 1;
            uint32_t bker_bit = is_g0 ? STM32_FLASH_G0_CR_BKER : STM32_FLASH_G4_CR_BKER;
            uint32_t offset = flashaddr - STM32_FLASH_BASE;
            bool dual_bank;
            uint32_t optr = 1u << STM32_FLASH_G0_OPTR_NSWAP_BANK; // not swapped

            if(get_gx_dual_bank(sl, &dual_bank)) {
                return (-1);
            }

            bool upper_half = dual_bank && (offset >= sl->flash_size / 2);

            // The page number follows the logical memory mapping, whereas BKER
            // selects the *physical* bank. On G0B1/G0C1 the banks are swapped in the
            // memory map when FLASH_OPTR.nSWAP_BANK is cleared (active low, the opposite
            // polarity of SWAP_BANK on H5), so the upper half of the address range then
            // belongs to physical bank 1 (and vice versa).
            // Same rule as for H5/C5 below; see also ST community thread
            // "STM32G0 erasing bank2" and apache/nuttx#20081.
            if(dual_bank && is_g0 && read_flash_reg(sl, STM32_FLASH_Gx_OPTR, &optr)) {
                return (-1);
            }

            bool swap_bank = !((optr >> STM32_FLASH_G0_OPTR_NSWAP_BANK) & 1u);
            bool bank2 = (upper_half != swap_bank);

            // In dual-bank mode PNB is the page number *inside* the bank
            // (RM0444/RM0440 sec. 3.7.5, see also HAL FLASH_PageErase()).
            if(upper_half) {
                offset -= sl->flash_size / 2;
            }
            uint32_t flash_page = offset / sl->flash_pgsz;

            DLOG("Page erase at %#x: physical bank %u, page %u%s\n", flashaddr,
                 bank2 ? 2u : 1u, flash_page, swap_bank ? " (banks swapped)" : "");

            if(read_flash_reg(sl, STM32_FLASH_Gx_CR, &val)) {
                return (-1);
            }

            // Sec. 3.3.8 - PGSERR: PG, FSTPG and MER1/MER2 are not cleared by
            // hardware when PER is set (RM0444/RM0440, applies to both G0 and G4).
            val &= ~(1u << STM32_FLASH_Gx_CR_MER1);
            val &= ~(1u << STM32_FLASH_Gx_CR_MER2);
            val &= ~(1u << STM32_FLASH_Gx_CR_FSTPG);
            val &= ~(1u << STM32_FLASH_Gx_CR_PG);

            // BKER only exists on dual-bank capable devices and must be kept
            // cleared in single-bank mode.
            if(bank2) {
                val |= (1u << bker_bit);
            } else if(is_g0 || sl->chip_id == STM32_CHIPID_G4_CAT3) {
                val &= ~(1u << bker_bit);
            }

            val &= ~(pnb_mask << STM32_FLASH_Gx_CR_PNB);
            val |= ((flash_page & pnb_mask) << STM32_FLASH_Gx_CR_PNB) | (1u << FLASH_CR_PER);
            stlink_write_debug32(sl, STM32_FLASH_Gx_CR, val);

            // STM32L5
            // STM32U5
        } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
                sl->flash_type == STM32_FLASH_TYPE_U5) {
            // STM32L5x2xx has two banks with 2k pages or single with 4k pages
            // STM32U356, STM32U366, STM32U375, STM32U385, STM32U3B5 or STM32U3C5 have 2 banks with 4k pages
            // STM32U535, STM32U545, STM32U575 or STM32U585 have 2 banks with 8k pages
            // (secure pages are erased through the secure alias and FLASH_SECCR, same bit layout)
            uint32_t flash_page;
            uint32_t offset = flashaddr - sl->flash_base;

            if(read_flash_reg(sl, get_stm32l5_u3_u5_flash_cr(sl), &val)) {
                return (-1);
            }

            // 4k pages mean two banks on U3 only: an L5 with 4k pages is in single-bank mode,
            // where NSBKER has to stay cleared and the pages are counted through (RM0438)
            if((sl->flash_pgsz == 0x800 || sl->flash_pgsz == 0x2000 ||
                (sl->flash_pgsz == 0x1000 && sl->flash_type == STM32_FLASH_TYPE_U3)) &&
                    offset >= sl->flash_size/2) {
                flash_page = (offset - sl->flash_size/2) / sl->flash_pgsz;
                // set bank 2 for erasure
                val |= (1 << STM32_FLASH_L5_U3_U5_NSCR_NSBKER);
            } else {
                flash_page = (offset / sl->flash_pgsz);
                // set bank 1 for erasure
                val &= ~(1 << STM32_FLASH_L5_U3_U5_NSCR_NSBKER);
            }
            // sec 7.10.9 for U3, sec 7.9.9 for U5, 6.9.9 for L5 (for L5 we have 7 bits instead of
            // 8 bits for U3/U5 but the bit position for 8th bit reserved).
            // Maybe the best solution is to handle each one separately.
            val &= ~(0xFF << STM32_FLASH_L5_U3_U5_NSCR_NSPNB);
            val |= ((flash_page & 0xFF) << STM32_FLASH_L5_U3_U5_NSCR_NSPNB) | (1 << FLASH_CR_PER);
            stlink_write_debug32(sl, get_stm32l5_u3_u5_flash_cr(sl), val);

            // STM32WB
            // STM32WL
        } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
            uint32_t flash_page = ((flashaddr - STM32_FLASH_BASE) / sl->flash_pgsz);

            if(read_flash_reg(sl, STM32_FLASH_WB_CR, &val)) {
                return (-1);
            }

            // sec 3.10.5 - PNB[7:0] is offset by 3.
            val &= ~(0xFF << 3); // Clear previously set page number (if any)
            val |= ((flash_page & 0xFF) << 3);

            stlink_write_debug32(sl, STM32_FLASH_WB_CR, val);

            // STM32C0
        } else if(sl->flash_type == STM32_FLASH_TYPE_C0) {
            uint32_t flash_page = ((flashaddr - STM32_FLASH_BASE) / sl->flash_pgsz);

            if(read_flash_reg(sl, STM32_FLASH_C0_CR, &val)) {
                return (-1);
            }

            val &= ~(STM32_FLASH_C0_CR_PNB_MASK << STM32_FLASH_C0_CR_PNB);
            val |= ((flash_page & STM32_FLASH_C0_CR_PNB_MASK) << STM32_FLASH_C0_CR_PNB);

            stlink_write_debug32(sl, STM32_FLASH_C0_CR, val);

            // STM32C5
        } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
            // RM0522: page erase via CR.PER@2 + CR.PNB@6, bank via CR.BKSEL@31.
            // In dual-bank mode, bank 2 base = flash_base + flash_size/2. Half-size
            // devices can instead use one bank, with PNB spanning the whole flash.
            uint32_t flash_page, optsr = 0;

            if(read_flash_reg(sl, STM32_FLASH_C5_CR, &val) || read_flash_reg(sl, STM32_FLASH_C5_OPTSR_CUR, &optsr)) {
                return (-1);
            }

            bool upper_half = (flashaddr - STM32_FLASH_BASE) >= sl->flash_size / 2;
            bool single_bank = (optsr >> STM32_FLASH_C5_OPTSR_CUR_SINGLE_BANK) & 1u;
            bool swap_bank = (optsr >> STM32_FLASH_C5_OPTSR_CUR_SWAP_BANK) & 1u;

            if(single_bank) {
                flash_page = (flashaddr - STM32_FLASH_BASE) / sl->flash_pgsz;
                val &= ~(1u << STM32_FLASH_C5_CR_BKSEL);
            } else {
                flash_page = (flashaddr - STM32_FLASH_BASE -
                              (upper_half ? sl->flash_size / 2 : 0)) /
                             sl->flash_pgsz;
                if(upper_half != swap_bank) {
                    val |= (1u << STM32_FLASH_C5_CR_BKSEL);
                } else {
                    val &= ~(1u << STM32_FLASH_C5_CR_BKSEL);
                }
            }

            val &= ~(0x7F << STM32_FLASH_C5_CR_PNB);
            val &= ~(1u << STM32_FLASH_C5_CR_PG);
            val &= ~(1u << STM32_FLASH_C5_CR_BER);
            val &= ~(1u << STM32_FLASH_C5_CR_MER);
            val |= ((flash_page & 0x7F) << STM32_FLASH_C5_CR_PNB);
            val |= (1u << STM32_FLASH_C5_CR_PER);
            stlink_write_debug32(sl, STM32_FLASH_C5_CR, val);
        }

        if(set_flash_cr_strt(sl, BANK_1)) { // set the 'start operation' bit
            return (-1);
        }

        ret = wait_flash_busy_checked(sl); // wait for the 'busy' bit to clear
        clear_flash_cr_per(sl, BANK_1);    // clear the 'enable page erase' bit
        lock_flash(sl);

        // STM32H5
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        // STM32H5: sector erase via NSCR. SNB selects the 8 KiB sector within the
        // bank, BKSEL the bank. Each bank holds half of the flash: up to 128
        // sectors on H56x/H57x (RM0481), up to 256 on the 4 MB H5Ex/H5Fx parts.
        uint32_t val, optsr, flash_page;
        uint32_t bank_size = sl->flash_size / 2;
        uint32_t sectors_per_bank = bank_size / sl->flash_pgsz;
        bool upper_half = (flashaddr - STM32_FLASH_BASE) >= bank_size;
        if(upper_half) {
            flash_page = (flashaddr - STM32_FLASH_BASE - bank_size) / sl->flash_pgsz;
        } else {
            flash_page = (flashaddr - STM32_FLASH_BASE) / sl->flash_pgsz;
        }

        // Refuse instead of truncating: a truncated SNB erases another sector.
        if(flash_page >= sectors_per_bank ||
           flash_page > (STM32_FLASH_H5_NSCR_SNB_MASK >> STM32_FLASH_H5_NSCR_SNB)) {
            ELOG("H5 sector erase: address %#x out of range (sector %u, %u sectors per bank)\n",
                 flashaddr, flash_page, sectors_per_bank);
            return (-1);
        }

        if(unlock_flash_if(sl)) {
            return (-1);
        }

        clear_flash_error(sl); // clear stale NSSR flags through NSCCR

        // With the SWAP_BANK option bit set the two physical banks are mapped swapped in the
        // address space. BKSEL selects the physical bank and ignores SWAP_BANK, so invert it
        // against the logical address when the banks are swapped (RM0481).
        if(read_flash_reg(sl, STM32_FLASH_H5_OPTSR_CUR, &optsr) || read_flash_reg(sl, STM32_FLASH_H5_NSCR, &val)) {
            return (-1);
        }

        bool swap_bank = (optsr >> STM32_FLASH_H5_OPTSR_SWAP_BANK) & 1u;

        val &= ~(STM32_FLASH_H5_NSCR_SNB_MASK | (1u << STM32_FLASH_H5_NSCR_BKSEL) |
                 (1u << STM32_FLASH_H5_NSCR_MER) | (1u << STM32_FLASH_H5_NSCR_PG));
        if(upper_half != swap_bank) {
            val |= (1u << STM32_FLASH_H5_NSCR_BKSEL);
        }
        val |= (1u << STM32_FLASH_H5_NSCR_SER) | (flash_page << STM32_FLASH_H5_NSCR_SNB);
        stlink_write_debug32(sl, STM32_FLASH_H5_NSCR, val);

        if(set_flash_cr_strt(sl, BANK_1)) { // start the sector erase
            return (-1);
        }

        ret = wait_flash_busy_checked(sl);

        if(read_flash_reg(sl, STM32_FLASH_H5_NSCR, &val)) {
            return (-1);
        }

        val &= ~(1u << STM32_FLASH_H5_NSCR_SER);
        stlink_write_debug32(sl, STM32_FLASH_H5_NSCR, val);
        lock_flash(sl);

        // STM32WB0
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        uint32_t flash_page = ((flashaddr - sl->flash_base) / sl->flash_pgsz);
        stlink_write_debug32(sl, STM32_FLASH_WB0_IRQRAW, STM32_FLASH_WB0_IRQ_ALL);
        stlink_write_debug32(sl, STM32_FLASH_WB0_ADDRESS, (flash_page * sl->flash_pgsz) >> 2);
        stlink_write_debug32(sl, STM32_FLASH_WB0_COMMAND, STM32_FLASH_WB0_CMD_ERASE_PAGE);
        ret = wait_flash_busy_checked(sl);

        // STM32Fx
    } else if(sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3 ||
               sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
        uint32_t bank = (flashaddr < STM32_F1_FLASH_BANK2_BASE) ? BANK_1 : BANK_2;

        if(unlock_flash_if(sl)) {
            return (-1);
        }

        clear_flash_cr_pg(sl, bank);     // clear the pg bit
        if(set_flash_cr_per(sl, bank)) { // set the page erase bit
            return (-1);
        }

        write_flash_ar(sl, flashaddr, bank); // select the page to erase
        if(set_flash_cr_strt(sl, bank)) { // start erase operation, reset by hw with busy bit
            return (-1);
        }

        ret = wait_flash_busy_checked(sl);
        clear_flash_cr_per(sl, bank); // clear the page erase bit
        lock_flash(sl);

        // STM32H7
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        uint32_t bank = (flashaddr < STM32_H7_FLASH_BANK2_BASE) ? BANK_1 : BANK_2;

        if(unlock_flash_if(sl)) { // unlock if locked
            return (-1);
        }

        uint32_t sector = calculate_H7_sectornum(sl, flashaddr, bank); // calculate the actual page from the address
        write_flash_cr_snb(sl, sector, bank); // select the page to erase
        if(set_flash_cr_strt(sl, bank)) { // start erase operation
            return (-1);
        }

        ret = wait_flash_busy_checked(sl);    // wait for completion
        lock_flash(sl);

        // Unknown Core-ID
    } else {
        WLOG("unknown coreid %x, page erase failed\n", sl->core_id);
        return (-1);
    }

    // an erase operation that did not end is an error, also without an error flag
    if(check_flash_error(sl)) {
        return (-1);
    }

    return (ret);
}

/**
  * @brief  Erase all flash pages of an address range.
  * @param  sl         Pointer to the stlink context
  * @param  base_addr  Start address, must be the start of a page
  * @param  size       Number of bytes
  * @param  align_size true: erase the last page completely even if the range
  *                    ends inside it; false: fail if the range does not end on
  *                    a page boundary
  * @retval 0 on success, -1 on error (range outside the flash, misaligned,
  *         erase failed)
  * @note   A range that does not end on a page boundary (without
  *         @p align_size) is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()); the range and the start address are checked
  *         by stlink_check_address_range_validity() and
  *         stlink_check_address_alignment(), which record it as well.
  * @note   A page size of 0 (stlink_t::flash_pgsz, e.g. a target with an
  *         unknown flash type) is rejected as STLINK_ERR_PARAM before the
  *         first page is erased: the loop erased the same page again and again.
  */
int32_t stlink_erase_flash_section(stlink_t *sl, stm32_addr_t base_addr, uint32_t size, bool align_size) {
    // Check the address and size validity
    if(stlink_check_address_range_validity(sl, base_addr, size) < 0) {
        return -1;
    }

    // Make sure the requested address is aligned with the beginning of a page
    if(stlink_check_address_alignment(sl, base_addr) < 0) {
        ELOG("The address to erase is not aligned with the beginning of a page\n");
        return -1;
    }

    stm32_addr_t addr = base_addr;
    do {
        uint32_t page_size = stlink_calculate_pagesize(sl, addr);

        if(page_size == 0) {
            ELOG("Flash page size unknown at %#010x\n", addr);
            stlink_set_error(sl, STLINK_ERR_PARAM);
            return (-1);
        }

        // Check if size is aligned with a page, unless we want to completely erase the last page
        if((addr + page_size) > (base_addr + size) && !align_size) {
            ELOG("Invalid size (not aligned with a page). Page size at address %#x is %#x\n", addr, page_size);
            stlink_set_error(sl, STLINK_ERR_PARAM);
            return (-1);
        }

        if(stlink_erase_flash_page(sl, addr)) {
            WLOG("Failed to erase_flash_page(%#x) == -1\n", addr);
            return (-1);
        }

        stlink_progress_page_erased(sl, addr, page_size);

        // check the next page is within the range to erase
        addr += page_size;
    } while (addr < (base_addr + size));

    stlink_progress_event(sl, STLINK_PROGRESS_ERASE_DONE, false);
    return 0;
}

/**
  * @brief  Erase the whole flash.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   STM32L0/L1, WB/WL, WB05 and WL3x are erased page by page. For the
  *         other devices the mass erase of the flash controller is used; it is
  *         not started if the flash cannot be unlocked (unlock_flash_if()).
  */
int32_t stlink_erase_flash_mass(stlink_t *sl) {
    int32_t err = 0;

    // TODO: Use MER bit to mass-erase WB series.
    if(sl->flash_type == STM32_FLASH_TYPE_L0_L1 ||
        sl->flash_type == STM32_FLASH_TYPE_WB_WL) {

        err = stlink_erase_flash_section(sl, sl->flash_base, sl->flash_size, false);

    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        if(sl->chip_id == STM32_CHIPID_WB06_WB07 || sl->chip_id == STM32_CHIPID_WB09) {
            stlink_write_debug32(sl, STM32_FLASH_WB0_IRQRAW, STM32_FLASH_WB0_IRQ_ALL);
            stlink_write_debug32(sl, STM32_FLASH_WB0_COMMAND, STM32_FLASH_WB0_CMD_MASS_ERASE);
            err = wait_flash_busy_progress(sl);
        } else {
            // WB05 & WL3x do not support mass erase
            err = stlink_erase_flash_section(sl, sl->flash_base, sl->flash_size, false);
        }

    } else {
        int32_t wait_err;

        // no erase is started while the controller is busy
        if(wait_flash_busy_checked(sl)) {
            return (-1);
        }

        clear_flash_error(sl);

        if(unlock_flash_if(sl)) {
            return (-1);
        }

        if(sl->flash_type == STM32_FLASH_TYPE_H7 && sl->chip_id != STM32_CHIPID_H7Ax) {
            // set parallelism
            write_flash_cr_psiz(sl, 3 /* 64 bit */, BANK_1);
            if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
                write_flash_cr_psiz(sl, 3 /* 64 bit */, BANK_2);
            }
        }

        bool bank2 = (sl->flash_type == STM32_FLASH_TYPE_F1_XL ||
                      (sl->flash_type == STM32_FLASH_TYPE_H7 && (sl->chip_flags & CHIP_F_HAS_DUAL_BANK)));

        // set the mass erase bit and start the erase operation (reset by hw with busy bit), bank by bank
        if(set_flash_cr_mer(sl, true, BANK_1) || set_flash_cr_strt(sl, BANK_1) ||
           (bank2 && (set_flash_cr_mer(sl, true, BANK_2) || set_flash_cr_strt(sl, BANK_2)))) {
            return (-1);
        }

        wait_err = wait_flash_busy_progress(sl);

        // reset the mass erase bit (must happen before locking, as FLASH_CR is
        // write protected once locked and a stale MERx bit causes PGSERR on the
        // next program operation, e.g. on STM32G0/G4)
        if(set_flash_cr_mer(sl, false, BANK_1) || (bank2 && set_flash_cr_mer(sl, false, BANK_2))) {
            return (-1);
        }

        lock_flash(sl);

        err = check_flash_error(sl);

        if(wait_err) {
            err = -1; // the end of the erase operation is not known
        }
    }

    return (err);
}

/**
  * @brief  Private Helper Function
  *         Start a written image: set the program counter to the reset vector
  *         at @p addr + 4 and run the core.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the vector table of the image
  * @retval 0 on success, -1 if the reset vector could not be read, the program
  *         counter could not be set or the core could not be started (logged)
  * @note   Without the reset vector the new program counter is unknown, so the
  *         program counter is not changed and the core is not started. Running
  *         the core without a new program counter would continue where it was
  *         halted, e.g. at the end of the flash loader.
  */
static int32_t fwrite_finalize_checked(stlink_t *sl, stm32_addr_t addr) {
    uint32_t val = 0;

    // set PC to the reset routine
    if(stlink_read_debug32(sl, addr + 4, &val)) {
        ELOG("Failed to read the reset vector at %#010x, the core is not started\n", addr + 4);
        return (-1);
    }

    if(stlink_write_reg(sl, val, 15)) {
        ELOG("Failed to set the program counter to %#010x, the core is not started\n", val);
        return (-1);
    }

    if(stlink_run(sl, RUN_NORMAL)) {
        ELOG("Failed to start the core\n");
        return (-1);
    }

    return (0);
}

/**
  * @brief  Program a buffer into flash or the OTP area and start a written
  *         flash image.
  * @param  sl         Pointer to the stlink context
  * @param  data       Data to write
  * @param  length     Number of bytes
  * @param  addr       Destination, the start of a flash page or inside the OTP area
  * @param  erase_type SECTION_ERASE, NO_ERASE or MASS_ERASE (ignored for OTP)
  * @retval 0 on success, -1 on error
  * @note   The image is started only if writing succeeded, a partly written
  *         image is not run. A failed start is logged only: the flash has been
  *         written, so the result of the write is returned.
  * @note   An address in the OTP area is written with stlink_write_otp() and
  *         the core is not started, as in stlink_fwrite_flash(): the buffer
  *         path (st-flash --format ihex) wrote OTP data without
  *         stlink_t::opt applied.
  */
int32_t stlink_mwrite_flash(stlink_t *sl, uint8_t *data, uint32_t length,
                            stm32_addr_t addr,
                            const enum erase_type_t erase_type) {
    /* Write the block in flash at addr */
    int32_t err;
    uint32_t num_empty, idx;
    uint8_t erased_pattern = stlink_get_erased_pattern(sl);

    /*
     * This optimisation may cause unexpected garbage data remaining.
     * Therfore it is turned off by default.
     */
    if(sl->opt) {
        idx = length;

        for(num_empty = 0; num_empty != length; ++num_empty) {
            if(data[--idx] != erased_pattern) {
                break;
            }
        }

        num_empty -= (num_empty & 3); // Round down to words

        if(num_empty != 0) {
            ILOG("Ignoring %d bytes of 0x%02x at end of file\n", num_empty, erased_pattern);
        }
    } else {
        num_empty = 0;
    }

    /*
     * TODO: investigate a kind of weird behaviour here:
     * If the file is identified to be all-empty and four-bytes aligned,
     * still flash the whole file even if ignoring message is printed.
     */
    /* In case the address is within the OTP area we use a different flash method */
    if(addr >= sl->otp_base && addr < sl->otp_base + sl->otp_size) {
        // OTP data is no image to start, the core stays halted
        return (stlink_write_otp(sl, addr, data, (num_empty == length) ? length : length - num_empty));
    }

    err = stlink_write_flash(sl, addr, data,
                            (num_empty == length) ? length : length - num_empty,
                            num_empty == length, erase_type);

    if(err == 0 && fwrite_finalize_checked(sl, addr)) {
        WLOG("The flash has been written, but the image was not started\n");
    }

    return (err);
}

/**
  * @brief  Program a binary file into flash or the OTP area and start a
  *         written flash image.
  * @param  sl         Pointer to the stlink context
  * @param  path       Readable file path, should be a binary image
  * @param  addr       Where to start writing, in flash or in the OTP area
  * @param  erase_type SECTION_ERASE, NO_ERASE or MASS_ERASE (ignored for OTP)
  * @retval 0 on success, -1 on error
  * @note   Only a flash image is started, and only if writing succeeded. OTP
  *         data is no image: its word at @p addr + 4 is no reset vector, so the
  *         core is not started and stays halted (in the flash loader on
  *         devices that use one). A failed start is logged only, the result of
  *         the write is returned.
  * @note   A file that cannot be mapped is recorded as STLINK_ERR_FILE (see
  *         stlink_last_error()).
  */
int32_t stlink_fwrite_flash(stlink_t *sl, const char *path, stm32_addr_t addr,
                            const enum erase_type_t erase_type) {
    /* Write the file in flash at addr */
    int32_t err;
    uint32_t num_empty, idx;
    uint8_t erased_pattern = stlink_get_erased_pattern(sl);
    mapped_file_t mf = MAPPED_FILE_INITIALIZER;

    if(stlink_map_file(&mf, path) == -1) {
        ELOG("stlink_map_file() == -1\n");
        stlink_set_error(sl, STLINK_ERR_FILE);
        return (-1);
    }

    stlink_progress_file(sl, path, &mf);

    if(sl->opt) {
        idx = (uint32_t) mf.len;

        for(num_empty = 0; num_empty != mf.len; ++num_empty) {
            if(mf.base[--idx] != erased_pattern) {
                break;
            }
        }

        num_empty -= (num_empty & 3); // round down to words

        if(num_empty != 0) {
            ILOG("Ignoring %d bytes of 0x%02x at end of file\n", num_empty, erased_pattern);
        }
    } else {
        num_empty = 0;
    }

    /*
     * TODO: investigate a kind of weird behaviour here:
     * If the file is identified to be all-empty and four-bytes aligned,
     * still flash the whole file even if ignoring message is printed.
     */

    /* In case the address is within the OTP area we use a different flash method */
    if(addr >= sl->otp_base && addr < sl->otp_base + sl->otp_size) {
        // OTP data is no image to start, the core stays halted
        err = stlink_write_otp(sl, addr, mf.base,
                               (num_empty == mf.len) ? (uint32_t) mf.len : (uint32_t) mf.len - num_empty);
    } else {
        err = stlink_write_flash(sl, addr, mf.base,
                               (num_empty == mf.len) ? (uint32_t) mf.len : (uint32_t)mf.len - num_empty,
                               num_empty == mf.len, erase_type);

        if(err == 0 && fwrite_finalize_checked(sl, addr)) {
            WLOG("The flash has been written, but the image was not started\n");
        }
    }
    stlink_unmap_file(&mf);
    return (err);
}


/**
  * @brief  Compare a binary file with the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  path Binary file
  * @param  addr Address of the first byte to compare
  * @retval 0 if the memory matches the file, -1 if it differs or the file or
  *         the target memory cannot be read
  * @note   A file that cannot be mapped is recorded as STLINK_ERR_FILE (see
  *         stlink_last_error()).
  */
int32_t stlink_fcheck_flash(stlink_t *sl, const char *path, stm32_addr_t addr) {
    // check the contents of path are at addr

    int32_t res;
    mapped_file_t mf = MAPPED_FILE_INITIALIZER;

    if(stlink_map_file(&mf, path) == -1) {
        stlink_set_error(sl, STLINK_ERR_FILE);
        return (-1);
    }

    res = check_file(sl, &mf, addr);
    stlink_unmap_file(&mf);
    return (res);
}

/**
  * @brief  Verify that address..address+length is identical to data..data+length.
  * @param  sl      Pointer to the stlink context
  * @param  address Target address of the first byte to compare
  * @param  data    Host side buffer to check against
  * @param  length  Number of bytes
  * @retval 0 if the memory matches, -1 at the first difference or if the
  *         memory cannot be read
  * @note   The result of stlink_read_mem32() is checked: after a failed read
  *         stlink_t::q_buf holds undefined data, which could match by chance
  *         or report a wrong offset.
  * @note   The memory is read in blocks of one flash page, at most 0x1800
  *         bytes; without a page size (stlink_t::flash_pgsz 0) in blocks of
  *         0x1800 bytes: a block of 0 bytes never ended the loop.
  */
int32_t stlink_verify_write_flash(stlink_t *sl, stm32_addr_t address, uint8_t *data, uint32_t length) {
    uint32_t off;
    uint32_t chunk_size = (sl->flash_pgsz == 0 || sl->flash_pgsz > 0x1800) ? 0x1800 : sl->flash_pgsz;
    ILOG("Starting verification of write complete\n");

    for(off = 0; off < length; ) {
        uint32_t aligned_size;
        uint32_t read_address = address + off;
        uint32_t aligned_read_address = read_address & ~(4 - 1);
        uint32_t alignment_offset = read_address - aligned_read_address;
        uint32_t cmp_size = chunk_size - alignment_offset;

        if((off + cmp_size) > length) {
            cmp_size = length - off;
        }

        aligned_size = alignment_offset + cmp_size;
        if(aligned_size & (4 - 1)) {
            aligned_size = (aligned_size + 4) & ~(4 - 1);
        }

        if(stlink_read_mem32(sl, aligned_read_address, (uint16_t) aligned_size) != 0) {
            ELOG("Verification of flash failed: cannot read %u bytes at %#010x\n",
                 aligned_size, aligned_read_address);
            return (-1);
        }

        if(memcmp(sl->q_buf + alignment_offset, data + off, cmp_size)) {
            ELOG("Verification of flash failed at offset: %u\n", off);
            return (-1);
        }

        off += cmp_size;
    }

    ILOG("Flash written and verified! jolly good!\n");
    return (0);
}

/**
  * @brief  Check that an address range is inside the flash.
  * @param  sl   Pointer to the stlink context
  * @param  addr Start address
  * @param  size Number of bytes
  * @retval 0 if the range is inside the flash, -1 otherwise (logged)
  * @note   A range outside the flash is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()).
  */
int32_t stlink_check_address_range_validity(stlink_t *sl, stm32_addr_t addr, uint32_t size) {
    uint32_t logvar;
    if(addr < sl->flash_base || addr >= (sl->flash_base + sl->flash_size)) {
        logvar = sl->flash_base + sl->flash_size - 1;
        ELOG("Invalid address, it should be within 0x%08x - 0x%08x\n", sl->flash_base, logvar);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }
    if((addr + size) > (sl->flash_base + sl->flash_size)) {
        logvar = sl->flash_base + sl->flash_size - addr;
        ELOG("The size exceeds the size of the flash (0x%08x bytes available)\n", logvar);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }
    return 0;
}

/**
  * @brief  Check that an address range is inside the OTP area.
  * @param  sl   Pointer to the stlink context
  * @param  addr Start address
  * @param  size Number of bytes
  * @retval 0 if the range is inside the OTP area, -1 otherwise (logged)
  * @note   A range may end exactly at the end of the OTP area, as for the
  *         flash in stlink_check_address_range_validity().
  * @note   A range outside the OTP area is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()).
  */
int32_t stlink_check_address_range_validity_otp(stlink_t *sl, stm32_addr_t addr, uint32_t size) {
    uint32_t logvar;
    if(addr < sl->otp_base || addr >= (sl->otp_base + sl->otp_size)) {
        logvar = sl->otp_base + sl->otp_size - 1;
        ELOG("Invalid address, it should be within 0x%08x - 0x%08x\n", sl->otp_base, logvar);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }
    if((addr + size) > (sl->otp_base + sl->otp_size)) {
        logvar = sl->otp_base + sl->otp_size - addr;
        ELOG("The size exceeds the size of the OTP Area (0x%08x bytes available)\n", logvar);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }
    return 0;
}

/**
  * @brief  Check that an address is the start of a flash page or sector.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address in flash
  * @retval 0 if @p addr starts a page, -1 otherwise
  * @note   An address inside a page is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()).
  * @note   A page size of 0 below @p addr (stlink_t::flash_pgsz, e.g. a
  *         target with an unknown flash type) is rejected the same way: the
  *         loop over the pages never ended.
  */
int32_t stlink_check_address_alignment(stlink_t *sl, stm32_addr_t addr) {
    stm32_addr_t page = sl->flash_base;

    while (page < addr) {
        uint32_t page_size = stlink_calculate_pagesize(sl, page);

        if(page_size == 0) {
            ELOG("Flash page size unknown at %#010x\n", page);
            stlink_set_error(sl, STLINK_ERR_PARAM);
            return -1;
        }

        page += page_size;
    }

    if(page != addr) {
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return -1;
    }

    return 0;
}

/**
  * @brief  Erase (optionally), program and verify flash.
  * @param  sl         Pointer to the stlink context
  * @param  addr       Destination, the start of a flash page
  * @param  base       Data to write, @p len bytes
  * @param  len        Number of bytes, any length
  * @param  eraseonly  Only erase the pages (with SECTION_ERASE), do not program
  * @param  erase_type SECTION_ERASE to erase the pages first, NO_ERASE or
  *                    MASS_ERASE if the flash was erased before
  * @retval 0 on success, -1 on error
  * @note   No byte behind @p base + @p len is read. A length that is not a
  *         multiple of the programming unit of the device is completed with
  *         the erased value by stlink_flashloader_write(); only @p len bytes
  *         are verified. The page alignment of @p addr is checked for every
  *         length.
  */
int32_t stlink_write_flash(stlink_t *sl, stm32_addr_t addr, uint8_t *base,
                           uint32_t len, uint8_t eraseonly,
                           const enum erase_type_t erase_type) {
    int32_t ret;
    flash_loader_t fl;
    ILOG("Attempting to write %d (%#x) bytes to stm32 address: %u (%#x)\n", len, len, addr, addr);

    // check addr range is inside the flash
    stlink_calculate_pagesize(sl, addr);

    // Check the address and size validity
    if(stlink_check_address_range_validity(sl, addr, len) < 0) {
        return (-1);
    }

    if(stlink_check_address_alignment(sl, addr) < 0) {
        ELOG("addr not a multiple of current pagesize (%u bytes), not supported, "
             "check page start address and compare with flash module organisation "
             "in related ST reference manual of your device.\n",
             sl->flash_pgsz);
        return (-1);
    }

    // make sure we've loaded the context with the chip details
    stlink_core_id(sl);

    // Erase this section of the flash
    if((erase_type == SECTION_ERASE) &&
        stlink_erase_flash_section(sl, addr, len, true) < 0) {
        ELOG("Failed to erase the flash prior to writing\n");
        return (-1);
    }

    if(eraseonly) {
        return (0);
    }

    ret = stlink_flashloader_start(sl, &fl);
    if(ret) {
        // a failed start has changed the state as well (DMA clock, interrupt masking, lock, PG)
        stlink_flashloader_stop(sl, &fl);
        return ret;
    }
    ret = stlink_flashloader_write(sl, &fl, addr, base, len);
    if(ret) {
        // leave the flash controller in a clean state (PG cleared, locked), otherwise
        // a stale PG bit breaks the page erase of the next attempt (PGSERR)
        stlink_flashloader_stop(sl, &fl);
        return ret;
    }
    ret = stlink_flashloader_stop(sl, &fl);
    if(ret) {
        return ret;
    }

    return (stlink_verify_write_flash(sl, addr, base, len));
}

/**
  * @brief  Program and verify the OTP area.
  * @param  sl   Pointer to the stlink context
  * @param  addr Destination inside the OTP area
  * @param  base Data to write, @p len bytes
  * @param  len  Number of bytes
  * @retval 0 on success, -1 on error
  * @note   After a failed start or write stlink_flashloader_stop() is called
  *         as in stlink_write_flash(): it ends the programming mode of the
  *         flash controller and restores the interrupt masking and the DMA
  *         state of the target.
  */
int32_t stlink_write_otp(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    int32_t ret;
    flash_loader_t fl;
    ILOG("Attempting to write %d (%#x) bytes to stm32 address: %u (%#x)\n", len, len, addr, addr);

    // Check the address and size validity
    if(stlink_check_address_range_validity_otp(sl, addr, len) < 0) {
        return (-1);
    }

    // make sure we've loaded the context with the chip details
    stlink_core_id(sl);

    ret = stlink_flashloader_start(sl, &fl);
    if(ret) {
        stlink_flashloader_stop(sl, &fl);
        return ret;
    }
    ret = stlink_flashloader_write(sl, &fl, addr, base, len);
    if(ret) {
        stlink_flashloader_stop(sl, &fl);
        return ret;
    }
    ret = stlink_flashloader_stop(sl, &fl);
    if(ret) {
        return ret;
    }

    return (stlink_verify_write_flash(sl, addr, base, len));
}

/**
  * @brief  Start a written image: set the program counter to the reset vector
  *         at @p addr + 4 and run the core.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the vector table of the image
  * @retval None
  * @note   The signature is part of the ABI of libstlink.so.1 and stays void.
  *         Errors are logged by fwrite_finalize_checked(); if the reset vector
  *         cannot be read, the program counter is not changed and the core is
  *         not started.
  */
void stlink_fwrite_finalize(stlink_t *sl, stm32_addr_t addr) {
    (void) fwrite_finalize_checked(sl, addr);
}
