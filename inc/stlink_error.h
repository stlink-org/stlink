/**
  ******************************************************************************
  * @file             stlink_error.h
  * @brief            Error categories of stlink-lib, recorded per device handle
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef STLINK_ERROR_H
#define STLINK_ERROR_H

/* === Public Includes === */

#include "stlink.h"
#include "stlink_api.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/* === Public Defines === */


/* === Public Structures === */

/**
 * @addtogroup api_error
 * @{
 */

/**
 * @brief Category of an error the library detected on a device handle.
 *
 * Read with stlink_last_error(). The return values of the library functions
 * are not changed by this: they still report a failure as -1 (or as
 * documented for the function); the category tells what kind of failure the
 * library detected last.
 *
 * @note The values are part of the binary interface. New categories may be
 *       added with new values; existing values keep their meaning.
 */
enum stlink_error {
    STLINK_ERR_NONE = 0,        ///< no error recorded since the handle was opened or since stlink_clear_error()
    STLINK_ERR_TRANSPORT = 1,   ///< the communication with the ST-LINK (USB transfer) or with st-server (TCP) failed,
                                ///< or a reply had the wrong length
    STLINK_ERR_TARGET = 2,      ///< the ST-LINK reported an error status: e.g. no target answered, a fault of the
                                ///< debug or access port, a failed memory access on the target (bus fault); or
                                ///< the target did not identify itself (no ARM CPUID, chip id 0)
    STLINK_ERR_TIMEOUT = 3,     ///< the target did not finish in time: reset, flash loader, flash controller
    STLINK_ERR_FLASH = 4,       ///< the flash controller reported an error (error flags in the flash status
                                ///< register), or the flash loader did not program all data
    STLINK_ERR_UNSUPPORTED = 5, ///< not supported by the backend or by the ST-LINK firmware, or a chip id that is
                                ///< not in the chip database
    STLINK_ERR_PARAM = 6,       ///< invalid parameter: address range outside the flash, OTP or option byte area,
                                ///< unaligned address or length, unknown reset type, register index out of range,
                                ///< buffer too small
    STLINK_ERR_FILE = 7,        ///< a file could not be opened, mapped or written
};

/** @} */


/* === Public Variables === */


/* === Public Functions === */

/**
 * @addtogroup api_error
 * @{
 */

/**
 * @brief  Category of the last error the library detected on a device handle.
 * @param  sl device handle
 * @retval the category of the last error detected on @p sl since it was opened
 *         or since the last stlink_clear_error(); STLINK_ERR_NONE if none was
 *         recorded; STLINK_ERR_PARAM if @p sl is NULL
 * @note   A handle returned by stlink_open_usb(), stlink_open_usb_at(),
 *         stlink_probe_usb(), stlink_open_remote(), stlink_open_remote_str()
 *         or stlink_v1_open() starts with STLINK_ERR_NONE: the failures that
 *         the open sequence tolerates (e.g. the SWD clock on firmware without
 *         STLINK_F_HAS_SWD_SET_FREQ, or no target connected) are not kept.
 * @note   Successful calls do not reset the value, and failures the library
 *         tolerates (logged as a warning) record their category as well.
 *         Call stlink_clear_error() before an operation and stlink_last_error()
 *         after it failed: a failed call records the category of the failure it
 *         reports, also if it accesses the target afterwards (e.g. the register
 *         reads for the log after a flash loader timeout). A failure that
 *         records no category leaves the previous value (STLINK_ERR_NONE after
 *         stlink_clear_error()).
 * @note   With a handle from stlink_open_remote() the categories detected on
 *         the server side are not transferred: a failed command of the
 *         ST-LINK there is only seen as -1. Failures of the connection itself
 *         are recorded as STLINK_ERR_TRANSPORT.
 * @note   The legacy ST-LINK/V1 backend (stlink_v1_open()) records no
 *         categories of its own.
 * @note   A handle must not be used by more than one thread at a time; this
 *         also applies to this function.
 */
STLINK_API
enum stlink_error stlink_last_error(const stlink_t *sl);

/**
 * @brief  Reset the recorded error category of a device handle to STLINK_ERR_NONE.
 * @param  sl device handle, NULL is ignored
 */
STLINK_API
void stlink_clear_error(stlink_t *sl);

/**
 * @brief  Short English description of an error category, e.g. for log messages.
 * @param  err the category, see stlink_last_error()
 * @retval a string constant, not to be freed; "unknown error" for a value that
 *         is not a category of this library version
 */
STLINK_API
const char *stlink_error_string(enum stlink_error err);

/** @} */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // STLINK_ERROR_H
