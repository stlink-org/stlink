/**
  ******************************************************************************
  * @file             swo_trace.c
  * @brief            SWO trace: target configuration and capture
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
#include <stddef.h>
#include <stdint.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stm32_register.h>

#include "logging.h"
#include "read_write.h"
#include "swo_trace.h"


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Start capturing SWO trace data in the ST-LINK.
  * @param  sl        Pointer to the stlink context
  * @param  frequency Trace frequency in Hz
  * @retval 0 on success
  * @retval -1 on error or if the backend does not implement it
  * @note   trace_enable is optional in stlink_backend_t and NULL in the legacy
  *         ST-LINK/V1 backend, so it is checked before the call.
  */
int32_t stlink_trace_enable(stlink_t *sl, uint32_t frequency) {
    DLOG("*** stlink_trace_enable ***\n");

    if(sl->backend->trace_enable == NULL) {
        DLOG("tracing not supported by backend\n");
        return (-1);
    }

    return (sl->backend->trace_enable(sl, frequency));
}

/**
  * @brief  Stop capturing SWO trace data in the ST-LINK.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success
  * @retval -1 on error or if the backend does not implement it
  * @note   trace_disable is optional in stlink_backend_t and NULL in the legacy
  *         ST-LINK/V1 backend, so it is checked before the call.
  */
int32_t stlink_trace_disable(stlink_t *sl) {
    DLOG("*** stlink_trace_disable ***\n");

    if(sl->backend->trace_disable == NULL) {
        DLOG("tracing not supported by backend\n");
        return (-1);
    }

    return (sl->backend->trace_disable(sl));
}

/**
  * @brief  Read the SWO trace data captured by the ST-LINK.
  * @param  sl   Pointer to the stlink context
  * @param  buf  Receives the trace data
  * @param  size Size of @p buf in bytes
  * @retval >=0 Number of bytes read
  * @retval -1  on error or if the backend does not implement it
  * @note   trace_read is optional in stlink_backend_t and NULL in the legacy
  *         ST-LINK/V1 backend, so it is checked before the call.
  */
int32_t stlink_trace_read(stlink_t *sl, uint8_t *buf, uint32_t size) {
    if(sl->backend->trace_read == NULL) {
        DLOG("tracing not supported by backend\n");
        return (-1);
    }

    return (sl->backend->trace_read(sl, buf, size));
}

/**
  * @brief  Enable the trace pins in the family-specific DBGMCU_CR.
  * @param  sl Pointer to the connected stlink context
  * @retval 0  The DBGMCU_CR write succeeded
  * @retval -1 The DBGMCU_CR write failed
  * @note   The register moved and its layout changed across families:
  *           F/G4/L4/WB: DBGMCU at 0xE0042000, TRACE_IOEN at bit 5
  *           C5/H5:      DBGMCU at 0x44024000, TRACE_IOEN at bit 4, TRACE_EN at 5
  *           L5/U3/U5:   DBGMCU at 0xE0044000, same layout as C5/H5
  *           H7:         DBGMCU at 0x5C001000, no TRACE_IOEN at all; needs
  *                       TRACECLKEN, D1DBGCKEN and D3DBGCKEN (verified on H753)
  *         DBG_SLEEP (bit 0) is reserved on H5, L5 and U5 and is not set there;
  *         U3 is handled like L5 and U5.
  * @note   Moved from st-trace into the library, so that applications can
  *         trace without their own per-family register code.
  */
int32_t stlink_trace_configure_DBGMCU(stlink_t *sl) {
    uint32_t common = STM32_REG_DBGMCU_CR_DBG_STOP | STM32_REG_DBGMCU_CR_DBG_STANDBY;
    int32_t ret;

    if(sl->flash_type != STM32_FLASH_TYPE_H5 && sl->flash_type != STM32_FLASH_TYPE_L5 &&
       sl->flash_type != STM32_FLASH_TYPE_U3 && sl->flash_type != STM32_FLASH_TYPE_U5) {
        common |= STM32_REG_DBGMCU_CR_DBG_SLEEP;
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_H7:
        ret = stlink_write_debug32(sl, STM32_REG_H7_DBGMCU_CR,
                                   common | STM32_REG_H7_DBGMCU_CR_TRACECLKEN |
                                       STM32_REG_H7_DBGMCU_CR_D1DBGCKEN |
                                       STM32_REG_H7_DBGMCU_CR_D3DBGCKEN);
        break;
    case STM32_FLASH_TYPE_C5:
    case STM32_FLASH_TYPE_H5:
        ret = stlink_write_debug32(sl, STM32_REG_DBGMCU_CR_H5,
                                   common | STM32_REG_DBGMCU_CR_TRACE_IOEN_H5 |
                                       STM32_REG_DBGMCU_CR_TRACE_CLKEN_H5);
        break;
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        ret = stlink_write_debug32(sl, STM32_REG_DBGMCU_CR_L5_U3_U5,
                                   common | STM32_REG_DBGMCU_CR_TRACE_IOEN_L5_U3_U5 |
                                       STM32_REG_DBGMCU_CR_TRACE_CLKEN_L5_U3_U5);
        break;
    default:
        ret = stlink_write_debug32(sl, STM32_REG_DBGMCU_CR,
                                   common | STM32_REG_DBGMCU_CR_TRACE_IOEN |
                                       STM32_REG_DBGMCU_CR_TRACE_MODE_ASYNC);
        break;
    }

    return ((ret == 0) ? 0 : -1);
}

/**
  * @brief  Configure the trace port (TPIU, or SWO and SWTF on H7) for
  *         asynchronous NRZ output.
  * @param  sl              Pointer to the connected stlink context
  * @param  core_frequency  Core clock in Hz; 0 leaves the prescaler untouched
  * @param  trace_frequency Requested SWO frequency in Hz
  * @param  force           Continue even if the prescaler is out of range
  * @retval 0  The trace port was configured
  * @retval -1 The prescaler is out of range and force is not set, or
  *            trace_frequency is 0 while core_frequency is given
  * @note   On most families this is the Cortex-M TPIU at 0xE0040000. There is
  *         no TPIU there on an H7: the CoreSight component ID registers read 0
  *         and every TPI_* write lands in nothing. The H7 keeps SWO at
  *         0x5C003000 and the SWTF funnel at 0x5C004000; both are
  *         lock-protected. Sequence verified on STM32H753.
  *         H7A3/7B0/7B3 and H72x/H73x have no SWO funnel, the two SWTF writes
  *         have no effect there.
  * @note   The results of the register writes are not evaluated (unchanged
  *         from st-trace). trace_frequency 0 is rejected before the division,
  *         st-trace never passes it.
  */
int32_t stlink_trace_configure_port(stlink_t *sl, uint32_t core_frequency,
                                    uint32_t trace_frequency, bool force) {
    if(core_frequency && trace_frequency == 0) {
        ELOG("Trace frequency 0 Hz is invalid.\n");
        return (-1);
    }

    if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        stlink_write_debug32(sl, STM32_REG_H7_SWO_LAR, STM32_REG_TPI_LAR_KEY);
        if(core_frequency) {
            uint32_t prescaler = core_frequency / trace_frequency - 1;
            if(prescaler > STM32_REG_TPI_ACPR_MAX) {
                ELOG("Trace frequency prescaler %d out of range. Try setting a faster "
                     "trace frequency.\n", prescaler);
                if(!force) { return (-1); }
            }
            stlink_write_debug32(sl, STM32_REG_H7_SWO_CODR, prescaler);
        }
        stlink_write_debug32(sl, STM32_REG_H7_SWO_SPPR,
                             STM32_REG_TPI_SPPR_SWO_NRZ);
        stlink_write_debug32(sl, STM32_REG_H7_SWTF_LAR, STM32_REG_TPI_LAR_KEY);
        stlink_write_debug32(sl, STM32_REG_H7_SWTF_CTRL, 1); // enable slave port 0
        return (0);
    }

    stlink_write_debug32(sl, STM32_REG_TPI_CSPSR, STM32_REG_TPI_CSPSR_PORT_SIZE_1);
    if(core_frequency) {
        uint32_t prescaler = core_frequency / trace_frequency - 1;
        if(prescaler > STM32_REG_TPI_ACPR_MAX) {
            ELOG("Trace frequency prescaler %d out of range. Try setting a faster "
                 "trace frequency.\n", prescaler);
            if(!force) { return (-1); }
        }
        stlink_write_debug32(sl, STM32_REG_TPI_ACPR, prescaler);
    }
    stlink_write_debug32(sl, STM32_REG_TPI_FFCR, STM32_REG_TPI_FFCR_TRIG_IN);
    stlink_write_debug32(sl, STM32_REG_TPI_SPPR, STM32_REG_TPI_SPPR_SWO_NRZ);
    return (0);
}

/**
  * @brief  Read the clock prescaler of the trace port.
  * @param  sl        Pointer to the connected stlink context
  * @param  prescaler Receives the prescaler value, 0 if the trace port is not
  *                   configured or the read failed
  * @retval 0  The register was read
  * @retval -1 The read failed or prescaler is NULL
  * @note   The H7 has no TPIU at 0xE0040000; its prescaler is SWO_CODR. TPI_ACPR
  *         reads 0 there, which raised the missing clock warning on every H7.
  */
int32_t stlink_trace_read_prescaler(stlink_t *sl, uint32_t *prescaler) {
    uint32_t value = 0;
    uint32_t prescaler_reg = (sl->flash_type == STM32_FLASH_TYPE_H7) ?
                             STM32_REG_H7_SWO_CODR : STM32_REG_TPI_ACPR;

    if(prescaler == NULL) {
        return (-1);
    }

    if(stlink_read_debug32(sl, prescaler_reg, &value)) {
        *prescaler = 0;
        return (-1);
    }

    *prescaler = value;
    return (0);
}
