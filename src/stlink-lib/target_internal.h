/**
  ******************************************************************************
  * @file             target_internal.h
  * @brief            Reset functions of target.c used inside the library (internal)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef TARGET_INTERNAL_H
#define TARGET_INTERNAL_H

/* === Public Includes === */

#include <stdint.h>

#include "stlink.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/* === Public Defines === */


/* === Public Structures === */


/* === Public Variables === */


/* === Public Functions === */

/** @cond STLINK_INTERNAL */
/**
 * @addtogroup api_internal
 * @{
 */

/**
 * @brief  Drive the NRST pin of the target through the ST-LINK.
 * @param  sl    device handle
 * @param  value STLINK_DEBUG_APIV2_DRIVE_NRST_LOW or STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH
 * @retval 0 on success, -1 on error
 * @note   Used by stlink_reset() and stlink_target_connect(). Not marked
 *         STLINK_LOCAL: libstlink.so.1 of v1.9.0 exports it.
 */
int32_t stlink_jtag_reset(stlink_t *sl, int32_t value);

/**
 * @brief  Reset the core by a software reset (AIRCR.SYSRESETREQ).
 * @param  sl            device handle
 * @param  halt_on_reset non-zero to halt the core at the reset vector
 * @retval 0 on success, -1 if AIRCR could not be written or the reset was not
 *         detected within 500 ms
 * @note   Used by stlink_reset(), stlink_load_device_params() and
 *         stlink_target_connect(). Not marked STLINK_LOCAL: libstlink.so.1 of
 *         v1.9.0 exports it.
 */
int32_t stlink_soft_reset(stlink_t *sl, int32_t halt_on_reset);

/** @} */
/** @endcond */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // TARGET_INTERNAL_H
