/**
  ******************************************************************************
  * @file             stlink_error_internal.h
  * @brief            Recording of error categories inside the library (internal)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef STLINK_ERROR_INTERNAL_H
#define STLINK_ERROR_INTERNAL_H

/* === Public Includes === */

#include <stddef.h>
#include <stdint.h>

#include "stlink.h"
#include "stlink_error.h"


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
 * @brief  Private Helper Function
 *         Record the category of an error detected on a device handle.
 * @param  sl  device handle, NULL records nothing
 * @param  err the category, read by the application with stlink_last_error()
 * @retval None
 * @note   static inline, so that the setter is not exported from the shared
 *         library on any platform (STLINK_LOCAL has no effect on Windows).
 *         Called once at each place where the library detects the error,
 *         a later error overwrites the category. A function that accesses the
 *         target after it detected its failure (e.g. stlink_flash_loader_run()
 *         for the log) records the category after these accesses.
 */
static inline void stlink_set_error(stlink_t *sl, enum stlink_error err) {
    if(sl != NULL) {
        sl->last_error = (int32_t) err;
    }
}

/** @} */
/** @endcond */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // STLINK_ERROR_INTERNAL_H
