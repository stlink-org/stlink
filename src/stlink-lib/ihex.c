/**
  ******************************************************************************
  * @file             ihex.c
  * @brief            Intel HEX files: parsing into a memory image
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>

#include "logging.h"


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Convert two hexadecimal digits into a byte.
  * @param  hex Pointer to the two characters
  * @retval The value of the byte, 0 if a character is not a hexadecimal digit
  *         (not distinguishable from the value 0x00)
  * @note   TODO: the length is not checked. The second character is only read
  *         if the first one is a hexadecimal digit, so a NUL-terminated string
  *         is not read beyond its end.
  */
static uint8_t stlink_parse_hex(const char *hex) {
    uint8_t d[2];

    for(int32_t i = 0; i < 2; ++i) {
        char c = *(hex + i);

        if(c >= '0' && c <= '9') {
            d[i] = c - '0';
        } else if(c >= 'A' && c <= 'F') {
            d[i] = c - 'A' + 10;
        } else if(c >= 'a' && c <= 'f') {
            d[i] = c - 'a' + 10;
        } else {
            return (0); // error
        }
    }

    return ((d[0] << 4) | (d[1]));
}

/** Largest image of stlink_parse_ihex() in bytes; the largest supported flash has 4 MiB */
#define IHEX_MAX_SIZE (64U * 1024U * 1024U)

/**
  * @brief  Load an Intel HEX file into a contiguous memory image.
  * @param  path           Intel HEX file
  * @param  erased_pattern Fill value for the gaps between the data records
  * @param  mem            Receives the image, unchanged on error
  * @param  size           Receives the size of the image in bytes
  * @param  begin          Receives the address of the first byte of the image
  * @retval 0 on success, -1 on error (file, format, checksum, range, memory)
  * @note   The file is parsed twice: first to find the range of the data, then to
  *         fill the image. Data records of length 0 carry no data and must not
  *         extend the range: at address 0 the end of the range would wrap to
  *         0xffffffff and the size to 0, and the image would be written out of
  *         bounds. For the same reason a record that exceeds the 32 bit address
  *         space is rejected.
  * @note   An image of more than IHEX_MAX_SIZE is rejected. The gaps are part of the
  *         image, so a small file with data in the flash and in the option bytes
  *         took hundreds of megabytes, and a damaged address up to 4 GiB.
  */
int32_t stlink_parse_ihex(const char *path, uint8_t erased_pattern, uint8_t **mem,
                      uint32_t *size, uint32_t *begin) {
    int32_t res = 0;
    *begin = UINT32_MAX;
    uint8_t *data = NULL;
    uint32_t end = 0;
    bool eof_found = false;

    for(int32_t scan = 0; (res == 0) && (scan < 2); ++scan) {
        // parse file two times - first to find memory range, second - to fill it
        if(scan == 1) {
            if(!eof_found) {
                ELOG("No EoF record\n");
                res = -1;
                break;
            }

            // begin == end is an image of one byte
            if(*begin > end) {
                ELOG("No data found in file\n");
                res = -1;
                break;
            }

            if(end - *begin >= IHEX_MAX_SIZE) {
                ELOG("Data range %#010x to %#010x is too large (more than %u MiB)\n", *begin, end,
                     IHEX_MAX_SIZE / (1024U * 1024U));
                res = -1;
                break;
            }

            *size = (end - *begin) + 1;
            data = calloc(1, *size); // use calloc to get NULL if out of memory

            if(!data) {
                ELOG("Cannot allocate %u bytes\n", (*size));
                res = -1;
                break;
            }

            memset(data, erased_pattern, *size);
        }

        FILE *file = fopen(path, "r");

        if(!file) {
            ELOG("Cannot open file\n");
            res = -1;
            break;
        }

        uint32_t lba = 0;
        char line[1 + 5 * 2 + 255 * 2 + 2];

        while (fgets(line, sizeof(line), file)) {
            if(line[0] == '\n' || line[0] == '\r') {
                continue;
            } // skip empty lines

            if(line[0] != ':') { // no marker - wrong file format
                ELOG("Wrong file format - no marker\n");
                res = -1;
                break;
            }

            uint64_t l = strlen(line);

            while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) {
                --l;
            } // trim EoL

            if((l < 11) ||
                (l ==
                 (sizeof(line) - 1))) { // line too short or long - wrong file format
                ELOG("Wrong file format - wrong line length\n");
                res = -1;
                break;
            }

            uint8_t chksum = 0; // check sum

            for(uint32_t i = 1; i < l; i += 2) {
                chksum += stlink_parse_hex(line + i);
            }

            if(chksum != 0) {
                ELOG("Wrong file format - checksum mismatch\n");
                res = -1;
                break;
            }

            uint8_t reclen = stlink_parse_hex(line + 1);

            if(((uint32_t) reclen + 5) * 2 + 1 != l) {
                ELOG("Wrong file format - record length mismatch\n");
                res = -1;
                break;
            }

            uint16_t offset = ((uint16_t) stlink_parse_hex(line + 3) << 8) |
                              ((uint16_t) stlink_parse_hex(line + 5));
            uint8_t rectype = stlink_parse_hex(line + 7);

            switch (rectype) {
            case 0: /* Data */
                if(scan == 0) {
                    uint32_t b = lba + offset;

                    // a record without data does not extend the range
                    if(reclen == 0) {
                        break;
                    }

                    if(b > UINT32_MAX - (reclen - 1u)) {
                        ELOG("Wrong file format - data beyond the 32 bit address space\n");
                        res = -1;
                        break;
                    }

                    uint32_t e = b + reclen - 1;

                    if(b < *begin) {
                        *begin = b;
                    }

                    if(e > end) {
                        end = e;
                    }
                } else {
                    for(uint8_t i = 0; i < reclen; ++i) {
                        uint8_t b = stlink_parse_hex(line + 9 + i * 2);
                        uint32_t addr = lba + offset + i;

                        if(addr >= *begin && addr <= end) {
                            data[addr - *begin] = b;
                        }
                    }
                }
                break;
            case 1: /* EoF */
                eof_found = true;
                break;
            case 2: /* Extended Segment Address, unexpected */
                res = -1;
                break;
            case 3: /* Start Segment Address, unexpected */
                res = -1;
                break;
            case 4: /* Extended Linear Address */
                if(reclen == 2) {
                    lba = ((uint32_t) stlink_parse_hex(line + 9) << 24) |
                          ((uint32_t) stlink_parse_hex(line + 11) << 16);
                } else {
                    ELOG("Wrong file format - wrong LBA length\n");
                    res = -1;
                }
                break;
            case 5: /* Start Linear Address - expected, but ignore */
                break;
            default:
                ELOG("Wrong file format - unexpected record type %d\n", rectype);
                res = -1;
            }

            if(res != 0) {
                break;
            }
        }

        fclose(file);
    }

    if(res == 0) {
        *mem = data;
    } else {
        free(data);
    }

    return (res);
}
