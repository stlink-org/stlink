/**
  ******************************************************************************
  * @file             helper.h
  * @brief            General helper functions
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef HELPER_H
#define HELPER_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>

#include "stlink_api.h"

#ifdef __cplusplus
extern "C" {
#endif


/** @cond STLINK_INTERNAL */
/**
 * @brief  Milliseconds of a monotonic clock, for timeouts.
 * @ingroup api_internal
 * @note   The clock is not affected by changes of the system time. Its start
 *         point is unspecified and the value wraps around after 2^32 ms, so
 *         only the difference of two values is meaningful: measure a timeout
 *         as (uint32_t)(time_ms() - start), not against a precomputed deadline.
 *         Declared with (void): an empty parameter list is no prototype in C
 *         and raised -Wmissing-prototypes at the definition.
 * @retval Time in ms
 */
uint32_t time_ms(void);
/** @endcond */

/**
 * @brief  Parse a frequency given on the command line.
 * @ingroup api_util
 * @param  str decimal number in kHz, optionally followed by "k"/"K" (kHz) or "M" (MHz), e.g. "1800", "4M"
 * @retval the frequency in kHz, or -1 for NULL or an invalid suffix (an empty
 *         string gives 0, negative numbers are passed through)
 */
STLINK_API
int32_t stlink_arg_parse_freq(const char *str);

/**
 * @brief  Parse a frequency given on the command line.
 * @deprecated Use stlink_arg_parse_freq().
 * @ingroup api_legacy
 * @param  str decimal number in kHz, optionally followed by "k"/"K" (kHz) or "M" (MHz)
 * @retval the frequency in kHz, or -1 for NULL or an invalid suffix
 */
STLINK_DEPRECATED("use stlink_arg_parse_freq()")
STLINK_API
int32_t arg_parse_freq(const char *str);

#ifdef __cplusplus
}
#endif

#endif // HELPER_H
