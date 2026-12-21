/**
  ******************************************************************************
  * @file             adapter.c
  * @brief            ST-LINK adapter: mode, version, SWD clock, target voltage
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stm32_register.h>

#include "logging.h"
#include "read_write.h"
#include "stlink_error_internal.h"
#include "stlink_hw.h"
#include "usb.h"


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Switch the ST-LINK to SWD debug mode.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (result of stlink_backend_t::enter_swd_mode)
  */
int32_t stlink_enter_swd_mode(stlink_t *sl) {
    DLOG("*** stlink_enter_swd_mode ***\n");
    return (sl->backend->enter_swd_mode(sl));
}

/**
  * @brief  Leave the debug mode and detach from the target.
  * @param  sl Pointer to the stlink context
  * @retval 0 if the ST-LINK is not in debug mode, otherwise the result of
  *         stlink_backend_t::exit_debug_mode (0 on success, -1 on error)
  * @note   Outside the debug mode no DEBUG_EXIT is sent, as an STLINK-V3
  *         locks up completely on it in mass storage mode.
  * @note   If the target has been identified (flash type known), DHCSR is
  *         written with the key only, which clears C_DEBUGEN, and the vector
  *         catches VC_CORERESET, VC_HARDERR and VC_BUSERR are cleared in DEMCR
  *         if one of them is set, keeping the other DEMCR bits; DFSR.VCATCH is
  *         cleared then as well. A failed DEMCR read skips the DEMCR and DFSR
  *         writes, a failed DEMCR write is logged as a warning; the results of
  *         the DHCSR and DFSR writes are not checked.
  */
int32_t stlink_exit_debug_mode(stlink_t *sl) {
    DLOG("*** stlink_exit_debug_mode ***\n");

    if(stlink_current_mode(sl) != STLINK_DEV_DEBUG_MODE) {
        // STLINK-V3 locks up completely when calling DEBUG_EXIT in MASS mode
        return 0;
    }

    if(sl->flash_type != STM32_FLASH_TYPE_UNKNOWN) {
        // stop debugging if the target has been identified. This must also run
        // when the last command was a reset (core_stat == TARGET_RESET, e.g.
        // `st-flash reset` or `write --reset`, since stlink_run() does not update
        // core_stat): C_DEBUGEN survives system resets, and left set it keeps any
        // armed vector catch live, halting the target with no debugger attached.
        stlink_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY);

        // Disarm the vector catches armed at connect before detaching.
        // stlink_soft_reset() arms DEMCR.VC_CORERESET (halt-on-reset) and
        // VC_HARDERR/VC_BUSERR (halt-on-fault); they live in the debug power
        // domain and survive NRST, so if left armed the core halts on every reset
        // -- including NVIC_SystemReset() from firmware -- or silently at its next
        // hard/bus fault instead of running the fault handler, and the board looks
        // bricked until a power cycle. Only the read failing (dead debug link)
        // stops us, and we preserve the other DEMCR bits (TRCENA, MON_EN).
        const uint32_t vector_catches = STM32_REG_CM3_DEMCR_VC_CORERESET |
                                        STM32_REG_CM3_DEMCR_VC_HARDERR |
                                        STM32_REG_CM3_DEMCR_VC_BUSERR;
        uint32_t demcr = 0;
        if(!stlink_read_debug32(sl, STM32_REG_CM3_DEMCR, &demcr) && (demcr & vector_catches)) {
            if(stlink_write_debug32(sl, STM32_REG_CM3_DEMCR, demcr & ~vector_catches)) {
                WLOG("Could not clear DEMCR vector catches; target may halt on reset or fault\n");
            }
            // clear the stale vector-catch status in DFSR
            stlink_write_debug32(sl, STM32_REG_DFSR, STM32_REG_DFSR_VCATCH);
        }
    }

    return (sl->backend->exit_debug_mode(sl));
}

/**
  * @brief  Leave the DFU mode of the ST-LINK.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (result of stlink_backend_t::exit_dfu_mode)
  */
int32_t stlink_exit_dfu_mode(stlink_t *sl) {
    DLOG("*** stlink_exit_dfu_mode ***\n");
    return (sl->backend->exit_dfu_mode(sl));
}

/**
  * @brief  Close a device and release its handle.
  * @param  sl Pointer to the stlink context, NULL is ignored
  * @retval None
  * @note   Calls stlink_backend_t::close, which releases the device and the
  *         private data of the backend, then frees @p sl; the handle is
  *         invalid afterwards.
  */
void stlink_close(stlink_t *sl) {
    DLOG("*** stlink_close ***\n");

    if(!sl) {
        return;
    }

    sl->backend->close(sl);
    free(sl);
}

/**
  * @brief  Read the firmware version of the ST-LINK and decode it.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 if the backend could not read the version or
  *         stlink_hw_parse_version() could not decode it
  * @note   stlink_hw_parse_version() fills stlink_t::version, including the
  *         feature flags, and stlink_t::max_trace_freq. An ST-LINK without
  *         JTAG/SWD support (jtag_v 0) is only logged as a warning.
  */
int32_t stlink_version(stlink_t *sl) {
    DLOG("*** looking up stlink version ***\n");

    if(sl->backend->version(sl)) {
        return (-1);
    }

    // decode the reply and derive the feature flags from the ST-LINK variant
    if(stlink_hw_parse_version(sl)) {
        return (-1);
    }

    DLOG("st vid         = 0x%04x (expect 0x%04x)\n", sl->version.st_vid,
         STLINK_USB_VID_ST);
    DLOG("stlink pid     = 0x%04x\n", sl->version.stlink_pid);
    DLOG("stlink version = 0x%x\n", sl->version.stlink_v);
    DLOG("jtag version   = 0x%x\n", sl->version.jtag_v);
    DLOG("swim version   = 0x%x\n", sl->version.swim_v);

    if(sl->version.jtag_v == 0) {
        WLOG("    warning: stlink doesn't support JTAG/SWD interface\n");
    }

    return (0);
}

/**
  * @brief  Query the mode of the ST-LINK.
  * @param  sl Pointer to the stlink context
  * @retval STLINK_DEV_DFU_MODE, STLINK_DEV_DEBUG_MODE or STLINK_DEV_MASS_MODE
  *         as returned by stlink_backend_t::current_mode,
  *         STLINK_DEV_UNKNOWN_MODE for any other value
  */
int32_t stlink_current_mode(stlink_t *sl) {
    int32_t mode = sl->backend->current_mode(sl);

    switch (mode) {
    case STLINK_DEV_DFU_MODE:
        DLOG("stlink current mode: dfu\n");
        return (mode);
    case STLINK_DEV_DEBUG_MODE:
        DLOG("stlink current mode: debug (jtag or swd)\n");
        return (mode);
    case STLINK_DEV_MASS_MODE:
        DLOG("stlink current mode: mass\n");
        return (mode);
    }

    DLOG("stlink mode: unknown!\n");
    return (STLINK_DEV_UNKNOWN_MODE);
}

/**
  * @brief  Read the target voltage measured by the ST-LINK.
  * @param  sl Pointer to the stlink context
  * @retval the voltage in mV (0 for an invalid reading), -1 on error or if the
  *         ST-LINK or the backend cannot measure it
  * @note   Without STLINK_F_HAS_TARGET_VOLTAGE or without the target_voltage
  *         member of the backend STLINK_ERR_UNSUPPORTED is recorded (see
  *         stlink_last_error()).
  */
int32_t stlink_target_voltage(stlink_t *sl) {
    int32_t voltage = -1;
    DLOG("*** reading target voltage\n");

    if(!(sl->version.flags & STLINK_F_HAS_TARGET_VOLTAGE)) {
        DLOG("reading voltage not supported by this ST-LINK\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
    } else if(sl->backend->target_voltage != NULL) {
        voltage = sl->backend->target_voltage(sl);

        if(voltage != -1) {
            DLOG("target voltage = %imV\n", voltage);
        } else {
            DLOG("error reading target voltage\n");
        }
    } else {
        DLOG("reading voltage not supported by backend\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
    }

    return (voltage);
}

/**
  * @brief  Set the SWD clock frequency.
  * @param  sl       Pointer to the stlink context
  * @param  freq_khz Frequency in kHz, 0 selects the default of the ST-LINK
  * @retval 0 on success
  * @retval -1 on error, if the ST-LINK does not support it or if the backend
  *         does not implement it
  * @note   set_swdclk is optional in stlink_backend_t and NULL in the legacy
  *         ST-LINK/V1 backend, so it is checked before the call. A missing
  *         member is recorded as STLINK_ERR_UNSUPPORTED (see
  *         stlink_last_error()).
  */
int32_t stlink_set_swdclk(stlink_t *sl, int32_t freq_khz) {
    DLOG("*** set_swdclk ***\n");

    if(sl->backend->set_swdclk == NULL) {
        DLOG("setting the SWD clock not supported by backend\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    return (sl->backend->set_swdclk(sl, freq_khz));
}

/**
  * @brief  Log the data of the last transfer (stlink_t::q_buf) at debug level.
  * @param  sl Pointer to the stlink context
  * @retval None
  * @note   Nothing is logged if stlink_t::q_len is not positive or the
  *         verbosity of the device is below UDEBUG. Otherwise the length is
  *         logged, then all bytes on one line; if that line cannot be
  *         allocated, the bytes are not logged.
  */
void stlink_print_data(stlink_t *sl) {
    if(sl->q_len <= 0 || sl->verbose < UDEBUG) {
        return;
    }

    if(sl->verbose > 2) {
        DLOG("data_len = %d 0x%x\n", sl->q_len, sl->q_len);
    }

    // all bytes on one line, as " %02x" each
    char *line = malloc((size_t) sl->q_len * 3 + 2);

    if(line == NULL) {
        return;
    }

    for(int32_t i = 0; i < sl->q_len; i++) {
        snprintf(line + i * 3, 4, " %02x", (uint32_t) sl->q_buf[i]);
    }

    strcpy(line + sl->q_len * 3, "\n");
    DLOG("%s", line);
    free(line);
}
