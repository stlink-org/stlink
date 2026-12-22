/**
  ******************************************************************************
  * @file             swo_trace.h
  * @brief            SWO trace: target configuration and capture
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef SWO_TRACE_H
#define SWO_TRACE_H

/* === Public Includes === */

#include <stdbool.h>
#include <stdint.h>

#include "stlink.h"
#include "stlink_api.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/* === Public Defines === */


/* === Public Structures === */


/* === Public Variables === */


/* === Public Functions === */

/**
 * @addtogroup api_trace
 * @{
 */

/**
 * @brief  Start capturing SWO trace data in the ST-LINK.
 * @param  sl        device handle
 * @param  frequency trace (SWO) frequency in Hz, at most stlink_t::max_trace_freq
 * @retval 0  on success
 * @retval -1 on error or if the backend does not implement it
 * @note   Needs an ST-LINK with STLINK_F_HAS_TRACE. stlink_backend_t::trace_enable
 *         is optional and NULL in the legacy ST-LINK/V1 backend; a missing
 *         member is recorded as STLINK_ERR_UNSUPPORTED (see stlink_last_error()).
 *         The same applies to stlink_trace_disable() and stlink_trace_read().
 */
STLINK_API
int32_t stlink_trace_enable(stlink_t *sl, uint32_t frequency);

/**
 * @brief  Stop capturing SWO trace data in the ST-LINK.
 * @param  sl device handle
 * @retval 0  on success
 * @retval -1 on error or if the backend does not implement it
 */
STLINK_API
int32_t stlink_trace_disable(stlink_t *sl);

/**
 * @brief  Read the SWO trace data captured by the ST-LINK since the last call.
 * @param  sl   device handle
 * @param  buf  receives the trace data
 * @param  size size of @p buf in bytes; the USB backend returns -1 if more data
 *              is waiting than fits into @p buf (st-trace passes a buffer of
 *              STLINK_V3_TRACE_BUF_LEN bytes)
 * @retval >=0 number of bytes read, 0 if no data is waiting
 * @retval -1  on error or if the backend does not implement it
 * @note   Poll this function while the target runs: the data that does not fit
 *         into the trace buffer of the ST-LINK is lost.
 */
STLINK_API
int32_t stlink_trace_read(stlink_t *sl, uint8_t *buf, uint32_t size);

/**
 * @brief  Enable the trace clock and pins in the family-specific DBGMCU_CR of the target.
 * @param  sl device handle of a connected target (stlink_t::flash_type is evaluated)
 * @retval 0  on success
 * @retval -1 if the register read or write failed
 * @note   DBGMCU address and bit layout per family:
 *           F/G4/L4/WB (and all other flash types): DBGMCU_CR at 0xE0042004,
 *                       TRACE_IOEN at bit 5, asynchronous trace mode
 *           C5/H5:      DBGMCU_CR at 0x44024004, TRACE_IOEN at bit 4, TRACE_CLKEN at 5
 *           L5/U3/U5:   DBGMCU_CR at 0xE0044004, same layout as C5/H5
 *           H7:         DBGMCU_CR at 0x5C001004, no TRACE_IOEN; TRACECLKEN,
 *                       D1DBGCKEN and D3DBGCKEN are set (verified on H753)
 *         DBG_STOP and DBG_STANDBY are set as well, DBG_SLEEP except on
 *         H5, L5, U3 and U5, where bit 0 is reserved (C5 has DBG_SLEEP).
 * @note   Read-modify-write: TRACE_MODE[1:0] is cleared (asynchronous mode)
 *         where the field exists, all other bits of DBGMCU_CR are kept, e.g.
 *         the watchdog stop bits that stlink_force_debug() sets in the
 *         DBGMCU_CR of the STM32F1. Nothing is written if the read fails.
 */
STLINK_API
int32_t stlink_trace_configure_dbgmcu(stlink_t *sl);

/**
 * @brief  Configure the trace port of the target for asynchronous NRZ (UART-like) SWO output.
 * @param  sl              device handle of a connected target (stlink_t::flash_type is evaluated)
 * @param  core_frequency  core clock of the target in Hz; 0 leaves the prescaler
 *                         untouched, e.g. if the firmware sets it itself
 * @param  trace_frequency trace (SWO) frequency in Hz, as for stlink_trace_enable();
 *                         must not be 0 if @p core_frequency is given
 * @param  force           write the prescaler even if it is out of range and return 0
 * @retval 0  on success
 * @retval -1 if the prescaler (core_frequency / trace_frequency - 1) exceeds
 *            STM32_REG_TPI_ACPR_MAX and @p force is not set, if
 *            @p trace_frequency is 0 while @p core_frequency is given, or if a
 *            register write failed (all registers are written nevertheless;
 *            @p force does not change this result, and the failed write
 *            records its category, see stlink_last_error())
 * @note   On most families this is the Cortex-M TPIU at 0xE0040000 (CSPSR,
 *         ACPR, FFCR, SPPR). The H7 has no TPIU there; its SWO at 0x5C003000
 *         (prescaler in SWO_CODR) and the SWTF funnel at 0x5C004000 are
 *         unlocked and configured instead (verified on H753). H7A3/7B0/7B3 and
 *         H72x/H73x have no SWO funnel, the two SWTF writes have no effect there.
 */
STLINK_API
int32_t stlink_trace_configure_port(stlink_t *sl, uint32_t core_frequency,
                                    uint32_t trace_frequency, bool force);

/**
 * @brief  Read the clock prescaler of the trace port of the target.
 * @param  sl        device handle of a connected target (stlink_t::flash_type is evaluated)
 * @param  prescaler receives the prescaler (TPI_ACPR, SWO_CODR on H7): 0 if the
 *                   trace port is not configured or the read failed. The SWO
 *                   frequency is core clock / (prescaler + 1).
 * @retval 0  on success
 * @retval -1 if the read failed or @p prescaler is NULL
 * @note   The H7 has no TPIU at 0xE0040000, TPI_ACPR would read 0 there.
 */
STLINK_API
int32_t stlink_trace_read_prescaler(stlink_t *sl, uint32_t *prescaler);

/** @} */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // SWO_TRACE_H
