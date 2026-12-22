/**
  ******************************************************************************
  * @file             cmdline.h
  * @brief            Tools: command line helpers shared by the tools
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef CMDLINE_H
#define CMDLINE_H

/* === Public Includes === */

#include <stdint.h>

#include <stlink.h>


/* === Public Defines === */

/** Log level of --debug and -v: all messages of the library. Not UDEBUG (90), which would turn on
 *  the debug output of libusb as well (ugly_libusb_log_level()). */
#define DEBUG_LOG_LEVEL 100


/* === Public Structures === */


/* === Public Variables === */


/* === Public Functions === */

/**
  * @brief  Parse a frequency given on the command line (--freq).
  * @param  str Decimal number in kHz, optionally followed by "k"/"K" (kHz) or "M" (MHz), e.g. "1800", "4M"
  * @retval The frequency in kHz, or -1 for NULL or an invalid suffix (an empty
  *         string gives 0, negative numbers are passed through)
  * @note   Part of the tools, not of the library: command line parsing belongs
  *         into the application. Same behaviour as the deprecated library
  *         function arg_parse_freq(), checked by tests/aliases.c.
  */
int32_t cmdline_parse_freq(const char *str);

/**
  * @brief  Open the ST-LINK selected on the command line (--remote, --serial).
  * @param  verbose Log level passed to the library
  * @param  remote  "host[:port]" of an st-server, NULL for an ST-LINK at the USB of this computer
  * @param  serial  Serial number of the ST-LINK, NULL or "" for the first one; not used with @p remote
  * @param  connect How to connect to the target
  * @param  freq    SWD frequency in kHz, 0 for the default
  * @retval The device handle, NULL if no ST-LINK could be opened
  * @note   stlink_open_usb() takes the serial as a buffer of STLINK_SERIAL_BUFFER_SIZE bytes and
  *         compares STLINK_SERIAL_LENGTH of them, so the argument is copied into a zeroed buffer
  *         of that size (it may be shorter than a serial).
  */
stlink_t *cmdline_open(int32_t verbose, const char *remote, const char *serial, enum connect_type connect,
                       int32_t freq);

#endif // CMDLINE_H
