/**
  ******************************************************************************
  * @file             common_flash_internal.h
  * @brief            Flash functions of common_flash.c used inside the library (internal)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-22
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef COMMON_FLASH_INTERNAL_H
#define COMMON_FLASH_INTERNAL_H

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
 * @brief  Wait until the flash controller is idle and tell whether it is.
 * @param  sl device handle
 * @retval 0 if the flash controller is idle, -1 if it is still busy after 30 s
 *         (logged, recorded as STLINK_ERR_TIMEOUT, see stlink_last_error()) or
 *         if its status register cannot be read
 * @note   wait_flash_busy() of common_flash.h is this function without the
 *         result: its signature is part of the ABI of libstlink.so.1.
 */
STLINK_LOCAL
int32_t wait_flash_busy_checked(stlink_t *sl);

/**
 * @brief  Read a register of the flash controller whose value is modified and
 *         written back.
 * @param  sl  device handle
 * @param  reg address of the register
 * @param  val receives the value
 * @retval 0 on success, -1 if the register cannot be read (logged); the caller
 *         writes nothing then
 */
STLINK_LOCAL
int32_t read_flash_reg(stlink_t *sl, uint32_t reg, uint32_t *val);

/** @} */
/** @endcond */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // COMMON_FLASH_INTERNAL_H
