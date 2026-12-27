/**
  ******************************************************************************
  * @file             flash.h
  * @brief            Tool: st-flash
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef FLASH_H
#define FLASH_H

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <unistd.h>
#endif // _WIN32

#include <stlink.h>
#include <stm32.h>

#include <chipid.h>
#include <common_flash.h>
#include <logging.h>
#include <map_file.h>
#include <option_bytes.h>
#include <read_write.h>


#define STND_LOG_LEVEL  UINFO
#define ENABLE_OPT      1

#endif // FLASH_H
