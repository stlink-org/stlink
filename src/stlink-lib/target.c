/**
  ******************************************************************************
  * @file             target.c
  * @brief            Core control: reset, run, halt, step and state of the core
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stm32_register.h>

#include "common_flash.h"
#include "helper.h"
#include "logging.h"
#include "read_write.h"
#include "stlink_error_internal.h"
#include "target_internal.h"


/* === Private Defines === */

/* WWDG and IWDG stop bits: bit 11 and 12 in the APB1 freeze register of every family (stm32.h) */
#define WDG_STOP_APB1 ((1U << STM32F4_DBGMCU_APB1FZR1_WWDG_STOP) | (1U << STM32F4_DBGMCU_APB1FZR1_IWDG_STOP))


/* === Private Structures === */

/* Watchdog freeze register of a family, see stop_wdg_in_debug() */
struct wdg_freeze {
    enum stm32_flash_type flash_type; // flash type of the target
    uint32_t chip_id;                 // chip id of the target, 0: every chip id of the flash type
    uint32_t reg;                     // DBGMCU freeze register
    uint32_t mask;                    // watchdog stop bits in reg
};


/* === Variables === */

/* The first row that matches the flash type and the chip id applies. Not listed: L0/L1 (told apart by
 * the base of the flash registers), WB0 (no DBGMCU) and the second register of the H7. */
static const struct wdg_freeze wdg_freeze[] = {
    // F0 keeps its DBGMCU at 0x40015800, F3 freezes through DBG_APB1_FZ at 0xE0042008,
    // F1 through DBGMCU_CR bits 8 and 9 (RM0008)
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F0,         STM32F0_C0_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F09x,       STM32F0_C0_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F0xx_SMALL, STM32F0_C0_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F04,        STM32F0_C0_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F0_CAN,     STM32F0_C0_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F3,         STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F37x,       STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F334,       STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F3xx_SMALL, STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F303_HD,    STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F0_F1_F3, 0,                       STM32F0_DBGMCU_CR,
      (1U << STM32F0_DBGMCU_CR_IWDG_STOP) | (1U << STM32F0_DBGMCU_CR_WWDG_STOP) },
    { STM32_FLASH_TYPE_F2_F4,    0,                       STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_F7,       0,                       STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_L4,       0,                       STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_G4,       0,                       STM32F4_DBGMCU_APB1FZR1,        WDG_STOP_APB1 }, // RM0440
    { STM32_FLASH_TYPE_G0,       0,                       STM32L0_DBGMCU_APB1_FZ,         WDG_STOP_APB1 },
    // C0 and U0 (flash type C0) share the F0 DBGMCU at 0x40015800 (RM0490, RM0503)
    { STM32_FLASH_TYPE_C0,       0,                       STM32F0_C0_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_L5,       0,                       STM32L5_U3_U5_DBGMCU_APB1_FZR1, WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_U3,       0,                       STM32L5_U3_U5_DBGMCU_APB1_FZR1, WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_U5,       0,                       STM32L5_U3_U5_DBGMCU_APB1_FZR1, WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_C5,       0,                       STM32C5_H5_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_H5,       0,                       STM32C5_H5_DBGMCU_APB1_FZ,      WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_WB_WL,    0,                       STM32WB_DBGMCU_APB1FZR1,        WDG_STOP_APB1 },
    { STM32_FLASH_TYPE_H7,       0,                       STM32H7_DBGMCU_APB4FZ1,
      1U << STM32H7_DBGMCU_APB4FZ1_IWDG_STOP },
    // WL3x has the flash type of WB0, but a DBGMCU (RM0511)
    { STM32_FLASH_TYPE_WB0,      STM32_CHIPID_WL3x,       STM32WL3_DBGMCU_APB0_FZ,
      1U << STM32WL3_DBGMCU_APB0_FZ_IWDG_STOP },
};


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Freeze the watchdogs of the target while its core is halted.
  * @param  sl Pointer to the stlink context
  * @retval None
  * @note   Sets the IWDG/WWDG stop bits in the family-specific DBGMCU freeze
  *         register(s) of wdg_freeze[]; a register is only written if it could
  *         be read. WB0 has no DBGMCU, there the watchdog clock is disabled
  *         instead. Unknown flash types are left untouched.
  */
static void stop_wdg_in_debug(stlink_t *sl) {
    // F1_XL shares the rows of F0_F1_F3
    const enum stm32_flash_type flash_type =
        (sl->flash_type == STM32_FLASH_TYPE_F1_XL) ? STM32_FLASH_TYPE_F0_F1_F3 : sl->flash_type;
    uint32_t reg = 0;
    uint32_t mask = 0;
    uint32_t value;

    if(flash_type == STM32_FLASH_TYPE_L0_L1) {
        const bool l1 = (get_stm32l0_flash_base(sl) == STM32_FLASH_L1_REGS_ADDR);
        reg = l1 ? STM32L1_DBGMCU_APB1_FZ : STM32L0_DBGMCU_APB1_FZ;
        mask = WDG_STOP_APB1;
    }

    for(size_t i = 0; reg == 0 && i < STLINK_ARRAY_SIZE(wdg_freeze); i++) {
        if(wdg_freeze[i].flash_type == flash_type &&
           (wdg_freeze[i].chip_id == 0 || wdg_freeze[i].chip_id == sl->chip_id)) {
            reg = wdg_freeze[i].reg;
            mask = wdg_freeze[i].mask;
        }
    }

    if(reg == 0) {
        // WB0 has no DBGMCU, the watchdog can only be turned off
        if(flash_type == STM32_FLASH_TYPE_WB0 && !stlink_read_debug32(sl, STM32WB0_RCC_APB0ENR, &value)) {
            stlink_write_debug32(sl, STM32WB0_RCC_APB0ENR, value & (~STM32WB0_RCC_APB0_WDGEN));
        }
        return;
    }

    if(!stlink_read_debug32(sl, reg, &value)) {
        stlink_write_debug32(sl, reg, value | mask);
    }

    // WWDG1 of the H7 is frozen in DBG_APB3FZ1; without this the window watchdog
    // can reset the chip at a breakpoint.
    // IWDG2/WWDG2 of the dual-core H745/747/755/757 are not frozen: their
    // Cortex-M7 freeze bits (APB4FZ1 bit 19, APB1LFZ1 bit 11, RM0399) are
    // reserved on the single-core parts with the same DEV_ID 0x450 (RM0433)
    if(flash_type == STM32_FLASH_TYPE_H7 && !stlink_read_debug32(sl, STM32H7_DBGMCU_APB3FZ1, &value)) {
        stlink_write_debug32(sl, STM32H7_DBGMCU_APB3FZ1, value | (1 << STM32H7_DBGMCU_APB3FZ1_WWDG1_STOP));
    }
}

/**
  * @brief  Drive the NRST pin of the target through the ST-LINK.
  * @param  sl    Pointer to the stlink context
  * @param  value STLINK_DEBUG_APIV2_DRIVE_NRST_LOW or
  *               STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH
  * @retval 0 on success, -1 on error (result of stlink_backend_t::jtag_reset)
  */
int32_t stlink_jtag_reset(stlink_t *sl, int32_t value) {
    DLOG("*** stlink_jtag_reset %d ***\n", value);
    return (sl->backend->jtag_reset(sl, value));
}

/**
  * @brief  Reset the core by a software reset (AIRCR.SYSRESETREQ).
  * @param  sl            Pointer to the stlink context
  * @param  halt_on_reset Non-zero to halt the core at the reset vector
  * @retval 0 on success, -1 if AIRCR could not be written or the reset was not
  *         detected within 500 ms
  * @note   Failed accesses to DHCSR, DEMCR and DFSR before and after the reset
  *         request are logged as warnings and do not abort the reset: the
  *         request itself and the timeout decide the result. A failed read
  *         while waiting keeps the preset value, so the polling continues
  *         until the timeout. The timeout is measured as elapsed time, which
  *         stays correct when time_ms() wraps around.
  * @note   The timeout is recorded as STLINK_ERR_TIMEOUT (see
  *         stlink_last_error()).
  */
int32_t stlink_soft_reset(stlink_t *sl, int32_t halt_on_reset) {
    int32_t ret;
    uint32_t start;
    bool reset_done = false;
    uint32_t dhcsr, dfsr;

    DLOG("*** stlink_soft_reset %s***\n", halt_on_reset ? "(halt) " : "");

    // halt core and enable debugging (if not already done)
    // C_DEBUGEN is required to Halt on reset (DDI0337E, p. 10-6)
    if(stlink_write_debug32(sl, STM32_REG_DHCSR,
                            STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT |
                                STM32_REG_DHCSR_C_DEBUGEN)) {
        WLOG("Soft reset: failed to halt the core (DHCSR write)\n");
    }

    // enable Halt on reset by set VC_CORERESET and TRCENA (DDI0337E, p. 10-10)
    if(halt_on_reset) {
        if(stlink_write_debug32(
               sl, STM32_REG_CM3_DEMCR,
               STM32_REG_CM3_DEMCR_TRCENA | STM32_REG_CM3_DEMCR_VC_HARDERR |
                   STM32_REG_CM3_DEMCR_VC_BUSERR | STM32_REG_CM3_DEMCR_VC_CORERESET)) {
            WLOG("Soft reset: failed to write DEMCR\n");
        }

        // clear VCATCH in the DFSR register
        if(stlink_write_debug32(sl, STM32_REG_DFSR, STM32_REG_DFSR_VCATCH)) {
            WLOG("Soft reset: failed to clear DFSR.VCATCH\n");
        }
    } else {
        if(stlink_write_debug32(sl, STM32_REG_CM3_DEMCR,
                                STM32_REG_CM3_DEMCR_TRCENA |
                                    STM32_REG_CM3_DEMCR_VC_HARDERR |
                                    STM32_REG_CM3_DEMCR_VC_BUSERR)) {
            WLOG("Soft reset: failed to write DEMCR\n");
        }
    }

    // clear S_RESET_ST in the DHCSR register
    if(stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr)) {
        WLOG("Soft reset: failed to read DHCSR (S_RESET_ST not cleared)\n");
    }

    // soft reset (core reset) by SYSRESETREQ (DDI0337E, p. 8-23)
    ret = stlink_write_debug32(sl, STM32_REG_AIRCR,
                               STM32_REG_AIRCR_VECTKEY |
                                   STM32_REG_AIRCR_SYSRESETREQ);
    if(ret) {
        ELOG("Soft reset failed: error write to AIRCR\n");
        return (ret);
    }

    // waiting for a reset within 500ms
    // DDI0337E, p. 10-4, Debug Halting Control and Status Register
    // a failed read keeps the preset value and the polling goes on
    start = time_ms();
    while ((uint32_t)(time_ms() - start) < 500) {
        // DDI0337E, p. 10-4, Debug Halting Control and Status Register
        dhcsr = STM32_REG_DHCSR_S_RESET_ST;
        stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr);
        if((dhcsr & STM32_REG_DHCSR_S_RESET_ST) == 0) {
            if(halt_on_reset) {
                // waiting halt by the SYSRESETREQ exception
                // DDI0403E, p. C1-699, Debug Fault Status Register
                dfsr = 0;
                stlink_read_debug32(sl, STM32_REG_DFSR, &dfsr);
                if((dfsr & STM32_REG_DFSR_VCATCH) == 0) {
                    continue;
                }
            }
            reset_done = true;
            break;
        }
    }

    // reset DFSR register. DFSR is power-on reset only (DDI0337H, p. 7-5)
    if(stlink_write_debug32(sl, STM32_REG_DFSR, STM32_REG_DFSR_CLEAR)) {
        WLOG("Soft reset: failed to clear DFSR\n");
    }

    if(!reset_done) {
        ELOG("Soft reset failed: timeout\n");
        stlink_set_error(sl, STLINK_ERR_TIMEOUT);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Reset the target.
  * @param  sl   Pointer to the stlink context
  * @param  type RESET_AUTO, RESET_HARD, RESET_SOFT or RESET_SOFT_AND_HALT
  * @retval 0 on success, -1 for an unknown @p type, if NRST could not be
  *         released, if the core is still in reset after 500 ms (RESET_AUTO)
  *         or if the software reset failed
  * @note   A failed release of NRST is an error, as the target may stay in
  *         reset. A failed NRST low pulse, system reset command or DHCSR read
  *         before the reset is only logged as a warning: the reset is still
  *         checked afterwards (RESET_AUTO), and RESET_HARD performs no check by
  *         design. The 500 ms timeout is measured as elapsed time, which stays
  *         correct when time_ms() wraps around; a failed read while waiting
  *         keeps the preset value, so the polling continues until the timeout.
  */
int32_t stlink_reset(stlink_t *sl, enum reset_type type) {
    uint32_t dhcsr;
    uint32_t start;

    DLOG("*** stlink_reset ***\n");

    if(type != RESET_AUTO && type != RESET_HARD &&
       type != RESET_SOFT && type != RESET_SOFT_AND_HALT) {
        ELOG("Unknown reset type %d\n", (int32_t) type);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    sl->core_stat = TARGET_RESET;

    if(type == RESET_AUTO) {
        // clear S_RESET_ST in DHCSR register for reset state detection
        if(stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr)) {
            WLOG("Reset: failed to read DHCSR (S_RESET_ST not cleared)\n");
        }
    }

    if(type == RESET_HARD || type == RESET_AUTO) {
        // hardware target reset
        if(sl->version.flags & STLINK_F_HAS_NRST) {
            if(stlink_jtag_reset(sl, STLINK_DEBUG_APIV2_DRIVE_NRST_LOW)) {
                WLOG("Reset: failed to drive NRST low\n");
            }
            // minimum reset pulse duration of 20 us (RM0008, 8.1.2 Power reset)
            usleep(100);
            if(stlink_jtag_reset(sl, STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH)) {
                ELOG("Reset failed: NRST could not be released\n");
                return (-1);
            }
        }
        if(sl->backend->reset(sl)) {
            WLOG("Reset: system reset command of the ST-LINK failed\n");
        }
        usleep(10000);
    }

    if(type == RESET_AUTO) {
        /* Check if the S_RESET_ST bit is set in DHCSR
         * This means that a reset has occurred
         * DDI0337E, p. 10-4, Debug Halting Control and Status Register
         */

        dhcsr = 0;
        int32_t res = stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr);
        if((dhcsr & STM32_REG_DHCSR_S_RESET_ST) == 0 && !res) {
            // reset not done yet --> try reset through AIRCR so that NRST does not need to be connected
            ILOG("NRST is not connected --> using software reset via AIRCR\n");
            DLOG("NRST not connected --> Reset through SYSRESETREQ\n");
            return stlink_soft_reset(sl, 0);
        }

        // waiting for reset the S_RESET_ST bit within 500ms
        // a failed read keeps the preset value and the polling goes on
        start = time_ms();
        while ((uint32_t)(time_ms() - start) < 500) {
            dhcsr = STM32_REG_DHCSR_S_RESET_ST;
            stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr);
            if((dhcsr & STM32_REG_DHCSR_S_RESET_ST) == 0) {
                return (0);
            }
        }

        stlink_set_error(sl, STLINK_ERR_TIMEOUT);
        return (-1);
    }

    if(type == RESET_SOFT || type == RESET_SOFT_AND_HALT) {
        return stlink_soft_reset(sl, (type == RESET_SOFT_AND_HALT));
    }

    return (0); // RESET_HARD: no check of the reset
}

/**
  * @brief  Resume execution of the core.
  * @param  sl   Pointer to the stlink context
  * @param  type RUN_NORMAL, or RUN_FLASH_LOADER to keep interrupts masked
  * @retval 0 on success, -1 on error (result of the run command)
  * @note   The Thumb bit in xPSR is only checked if xPSR could be read: the
  *         backends leave the register structure unchanged on a failed read.
  *         The run command is sent also then: stlink_run() is also called
  *         after RESET_AUTO (st-flash), when the core is already running.
  */
int32_t stlink_run(stlink_t *sl, enum run_type type) {
    struct stlink_reg rr;
    DLOG("*** stlink_run ***\n");

    /* Make sure we are in Thumb mode
     * Cortex-M chips don't support ARM mode instructions
     * xPSR may be incorrect if the vector table has invalid data */
    if(stlink_read_reg(sl, 16, &rr)) {
        WLOG("Failed to read xPSR, Thumb bit not checked\n");
    } else if((rr.xpsr & (1 << 24)) == 0) {
        ILOG("Go to Thumb mode\n");
        if(stlink_write_reg(sl, rr.xpsr | (1 << 24), 16)) {
            WLOG("Failed to set the Thumb bit in xPSR\n");
        }
    }

    return (sl->backend->run(sl, type));
}

/**
  * @brief  Log stlink_t::core_stat at debug level.
  * @param  sl Pointer to the stlink context
  * @retval None
  */
void stlink_core_stat(stlink_t *sl) {
    switch (sl->core_stat) {
    case TARGET_RUNNING:
        DLOG("  core status: running\n");
        return;
    case TARGET_HALTED:
        DLOG("  core status: halted\n");
        return;
    case TARGET_RESET:
        DLOG("  core status: reset\n");
        return;
    case TARGET_DEBUG_RUNNING:
        DLOG("  core status: debug running\n");
        return;
    default:
        DLOG("  core status: unknown\n");
    }
}

/**
  * @brief  Read the state of the core into stlink_t::core_stat and log it.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (result of stlink_backend_t::status)
  * @note   The state is logged by stlink_core_stat() also after a failed read.
  */
int32_t stlink_status(stlink_t *sl) {
    int32_t ret;

    DLOG("*** stlink_status ***\n");
    ret = sl->backend->status(sl);
    stlink_core_stat(sl);
    return (ret);
}

/**
  * @brief  Execute a single instruction on the halted core.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (result of stlink_backend_t::step)
  */
int32_t stlink_step(stlink_t *sl) {
    DLOG("*** stlink_step ***\n");
    return (sl->backend->step(sl));
}

/**
  * @brief  Force the core into the debug mode, i.e. halt it.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, otherwise the result of stlink_backend_t::force_debug
  * @note   The watchdogs are frozen with stop_wdg_in_debug() after a successful
  *         halt only.
  */
int32_t stlink_force_debug(stlink_t *sl) {
    DLOG("*** stlink_force_debug_mode ***\n");
    int32_t res = sl->backend->force_debug(sl);
    if(res) {
        return (res);
    }
    // Stop the watchdogs in the halted state for suppress target reboot
    stop_wdg_in_debug(sl);
    return (0);
}

/**
  * @brief  Check whether the core is halted.
  * @param  sl Pointer to the stlink context
  * @retval true if stlink_t::core_stat is TARGET_HALTED after stlink_status(),
  *         false otherwise
  * @note   The result of stlink_status() is not evaluated: after a failed read
  *         the state left in stlink_t::core_stat by the backend decides.
  */
bool stlink_is_core_halted(stlink_t *sl) {
    stlink_status(sl);
    return (sl->core_stat == TARGET_HALTED);
}

/**
  * @brief  Set the program counter, run the core and wait while it is halted.
  * @param  sl   Pointer to the stlink context
  * @param  addr New program counter
  * @retval None
  * @note   Deprecated, kept for binary compatibility with v1.9.0. The results
  *         of stlink_write_reg() and stlink_run() are not checked; the state of
  *         the core is read every 3 s until it is no longer halted.
  */
void stlink_run_at(stlink_t *sl, stm32_addr_t addr) {
    stlink_write_reg(sl, addr, 15); /* pc register */
    stlink_run(sl, RUN_NORMAL);

    while (stlink_is_core_halted(sl)) {
        usleep(3000000);
    }
}
