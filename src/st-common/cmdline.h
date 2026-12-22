/**
  ******************************************************************************
  * @file             cmdline.h
  * @brief            Tools: command line helpers shared by st-flash, st-info, st-server and st-util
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


/* === Public Defines === */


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

#endif // CMDLINE_H
