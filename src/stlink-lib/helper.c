/**
  ******************************************************************************
  * @file             helper.c
  * @brief            General helper functions
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include <stlink.h>

#include "helper.h"

#if defined(_WIN32)
#include <windows.h> // GetTickCount64()
#else
#include <time.h>    // clock_gettime(), CLOCK_MONOTONIC
#endif // _WIN32

/**
 * @brief  Version of the stlink library in use at run time.
 * @note   Takes the values of version.h at the time the library is built, so
 *         an application gets the version of the library it is linked with,
 *         not the one of the headers it was compiled with.
 * @param  major receives STLINK_VERSION_MAJOR; NULL if not needed
 * @param  minor receives STLINK_VERSION_MINOR; NULL if not needed
 * @param  patch receives STLINK_VERSION_PATCH; NULL if not needed
 * @retval STLINK_VERSION, a string constant
 */
const char *stlink_lib_version(uint32_t *major, uint32_t *minor, uint32_t *patch) {
    if(major != NULL) {
        *major = STLINK_VERSION_MAJOR;
    }

    if(minor != NULL) {
        *minor = STLINK_VERSION_MINOR;
    }

    if(patch != NULL) {
        *patch = STLINK_VERSION_PATCH;
    }

    return (STLINK_VERSION);
}

/**
  * @brief  Milliseconds of a monotonic clock, for timeouts.
  * @retval Time in ms, truncated to 32 bit (wraps around after 2^32 ms)
  * @note   gettimeofday() returned the wall clock, so a change of the system
  *         time shortened or extended a running timeout. Used now:
  *         POSIX clock_gettime() with CLOCK_MONOTONIC, which all implementations
  *         support and which cannot be set
  *         (https://pubs.opengroup.org/onlinepubs/9799919799/functions/clock_gettime.html);
  *         on Windows GetTickCount64(), the milliseconds elapsed since the
  *         system was started, with the resolution of the system timer
  *         (typically 10 to 16 ms), requires _WIN32_WINNT >= 0x0600
  *         (https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-gettickcount64).
  *         The milliseconds are computed in 64 bit, the old signed product
  *         of a 32 bit tv_sec could overflow. clock_gettime() fails only for an
  *         unknown clock (EINVAL) or seconds that do not fit into time_t
  *         (EOVERFLOW), neither applies to CLOCK_MONOTONIC; 0 is returned then.
  */
uint32_t time_ms(void) {
#if defined(_WIN32)
    return (uint32_t) GetTickCount64();
#else
    struct timespec ts;

    if(clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return (0);
    }

    return (uint32_t) ((uint64_t) ts.tv_sec * 1000u + (uint64_t) ts.tv_nsec / 1000000u);
#endif // _WIN32
}

/**
 * @brief  Parse a frequency given on the command line.
 * @param  str decimal number in kHz, optionally followed by "k"/"K" (kHz) or "M" (MHz)
 * @retval the frequency in kHz, or -1 for NULL or an invalid suffix
 */
int32_t stlink_arg_parse_freq(const char *str) {
    if(str == NULL) {
        return -1; // faulty input
    }

    char* tail = NULL;
    int32_t value = (uint32_t) strtol(str, &tail, 10);

    /* == Input value interpretation ==
     *
     * These decimal values represent kHz.
     * The prefix "k" may be added for better understanding, but has no effect.
     * In addition, values can be interpreted as thousands of kHz thus representing MHz.
     * This is achieved by using the prefix "M".
     */

    if(tail == NULL) {
        return -1;             // faulty integer conversion
    } else if(tail[0] == '\0') {
        return value;          // no prefix: kHz
    } else if((tail[0] == 'k' || tail[0] == 'K') && tail[1] == '\0') {
        return value;          // k prefix: kHz
    } else if(tail[0] == 'M' && tail[1] == '\0') {
        return (value * 1000); // M prefix: MHz
    }
    return -1;                 // invalid prefix
}

/**
 * @brief  Parse a frequency given on the command line (deprecated name).
 * @param  str decimal number in kHz, optionally followed by "k"/"K" (kHz) or "M" (MHz)
 * @retval the frequency in kHz, or -1 for NULL or an invalid suffix
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_arg_parse_freq().
 */
int32_t arg_parse_freq(const char *str) {
    return (stlink_arg_parse_freq(str));
}
