/**
  ******************************************************************************
  * @file             stlink_error.c
  * @brief            Error categories of stlink-lib, recorded per device handle
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


/* === Private Includes === */

#include <stddef.h>
#include <stdint.h>

#include <stlink.h>
#include "stlink_error.h"
#include "stlink_error_internal.h"


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Category of the last error the library detected on a device handle.
  * @param  sl Pointer to the stlink context
  * @retval the recorded category, STLINK_ERR_NONE if none was recorded,
  *         STLINK_ERR_PARAM if @p sl is NULL
  * @note   The category is kept in stlink_t::last_error, which is zero
  *         (STLINK_ERR_NONE) in a new handle: all backends allocate the handle
  *         zero-initialised (calloc() in usb.c and remote.c, memset() in
  *         sg_legacy.c), and the open functions reset it with
  *         stlink_clear_error() before they return the handle.
  */
enum stlink_error stlink_last_error(const stlink_t *sl) {
    if(sl == NULL) {
        return (STLINK_ERR_PARAM);
    }

    return ((enum stlink_error) sl->last_error);
}

/**
  * @brief  Reset the recorded error category of a device handle.
  * @param  sl Pointer to the stlink context, NULL is ignored
  * @retval None
  */
void stlink_clear_error(stlink_t *sl) {
    stlink_set_error(sl, STLINK_ERR_NONE);
}

/**
  * @brief  Short English description of an error category.
  * @param  err The category
  * @retval a string constant, "unknown error" for a value that is no category
  * @note   The switch has no default label, so that the compiler warns
  *         (-Wswitch) when a category is added without a description.
  */
const char *stlink_error_string(enum stlink_error err) {
    switch (err) {
    case STLINK_ERR_NONE:        return ("no error");
    case STLINK_ERR_TRANSPORT:   return ("communication with the ST-LINK or st-server failed");
    case STLINK_ERR_TARGET:      return ("target access failed");
    case STLINK_ERR_TIMEOUT:     return ("timeout");
    case STLINK_ERR_FLASH:       return ("flash programming error");
    case STLINK_ERR_UNSUPPORTED: return ("not supported");
    case STLINK_ERR_PARAM:       return ("invalid parameter or address range");
    case STLINK_ERR_FILE:        return ("file error");
    }

    return ("unknown error");
}
