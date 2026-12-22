/**
  ******************************************************************************
  * @file             cmdline.c
  * @brief            Tools: command line helpers shared by the tools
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
#include <stdio.h>
#include <stdlib.h>

#include <remote.h>
#include <usb.h>

#include "cmdline.h"


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Parse a frequency given on the command line (--freq).
  * @param  str Decimal number in kHz, optionally followed by "k"/"K" (kHz) or "M" (MHz)
  * @retval The frequency in kHz, or -1 for NULL or an invalid suffix
  * @note   Taken over unchanged from the library function arg_parse_freq() of
  *         v1.9.0, which is deprecated because command line parsing is not a
  *         task of the library.
  */
int32_t cmdline_parse_freq(const char *str) {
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
  * @brief  Open the ST-LINK selected on the command line (--remote, --serial).
  * @param  verbose Log level passed to the library
  * @param  remote  "host[:port]" of an st-server, NULL for an ST-LINK at the USB of this computer
  * @param  serial  Serial number of the ST-LINK, NULL or "" for the first one; not used with @p remote
  * @param  connect How to connect to the target
  * @param  freq    SWD frequency in kHz, 0 for the default
  * @retval The device handle, NULL if no ST-LINK could be opened
  */
stlink_t *cmdline_open(int32_t verbose, const char *remote, const char *serial, enum connect_type connect,
                       int32_t freq) {
    char serial_buf[STLINK_SERIAL_BUFFER_SIZE] = "";

    if(remote != NULL) { return stlink_open_remote_str(verbose, remote, connect, freq); }

    if(serial != NULL) { snprintf(serial_buf, sizeof(serial_buf), "%s", serial); }

    return stlink_open_usb(verbose, connect, serial_buf, freq);
}
