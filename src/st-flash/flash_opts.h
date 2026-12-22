/**
  ******************************************************************************
  * @file             flash_opts.h
  * @brief            Tool: st-flash - Flash Options
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef FLASH_OPTS_H
#define FLASH_OPTS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stm32.h>

#include <cmdline.h>


#define FLASH_OPTS_INITIALIZER {0, { 0 }, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, NULL}

enum flash_cmd {
    FLASH_CMD_NONE = 0,
    FLASH_CMD_WRITE = 1,
    FLASH_CMD_READ = 2,
    FLASH_CMD_ERASE = 3,
    CMD_RESET = 4
};
enum flash_format {
    FLASH_FORMAT_BINARY = 0,
    FLASH_FORMAT_IHEX = 1
};
enum flash_area {
    FLASH_MAIN_MEMORY = 0,
    FLASH_SYSTEM_MEMORY = 1,
    FLASH_OTP = 2,
    FLASH_OPTION_BYTES = 3,
    FLASH_OPTION_BYTES_BOOT_ADD = 4,
    FLASH_OPTCR = 5,
    FLASH_OPTCR1 = 6,
    FLASH_OPTCR2 = 7
};

/** Area of --area, flash_areas[] is indexed with enum flash_area. The option areas are read and
 *  written as one 32 bit value, for the other ones only the name is set. */
struct flash_area_info {
    const char *name;                                 ///< argument of --area
    int32_t (*read32)(stlink_t *sl, uint32_t *value); ///< read the value, NULL if it is no option area
    int32_t (*write32)(stlink_t *sl, uint32_t value); ///< write the value
    const char *write32_name;                         ///< name of write32 for the error message
    const char *read_desc;                            ///< description for the error message of a read
    const char *write_desc;                           ///< description for the debug message of a write or NULL
    const char *read_args;                            ///< arguments of the read command
    const char *write_args;                           ///< arguments of the write command
};

struct flash_opts {
    enum flash_cmd cmd;
    uint8_t serial[STLINK_SERIAL_BUFFER_SIZE];
    const char* filename;
    stm32_addr_t addr;
    uint32_t size;
    int32_t reset;
    int32_t log_level;
    enum flash_format format;
    enum flash_area area;
    uint32_t val;
    uint32_t flash_size; // --flash=n[k, M]
    int32_t opt;         // enable empty tail data drop optimization
    int32_t mass_erase;  // Use mass-erase when programming flash instead of sector-erase
    int32_t freq;        // --freq=n[k, M] frequency of JTAG/SWD
    enum connect_type connect;
    int32_t hot_plug;    // --hot-plug given explicitly (CONNECT_HOT_PLUG is also the default of connect)
    const char *remote;  // --remote=host[:port] drive an ST-LINK on another machine
};

extern const struct flash_area_info flash_areas[];

int32_t flash_get_opts(struct flash_opts* o, int32_t ac, char** av);

#endif // FLASH_OPTS_H
