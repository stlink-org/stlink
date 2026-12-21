/**
  ******************************************************************************
  * @file             aliases.c
  * @brief            Tests of the stlink_ prefixed names and their deprecated aliases
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * The public functions without the stlink_ prefix got a new name in v1.9.1.
 * The old names stay exported for programs built against v1.9.0. This test
 * calls both names, without any hardware, and expects the same results.
 * It is linked against the shared library (except on Windows), so it also
 * checks that both names are exported.
 * arg_parse_freq() has no successor in the library: it is compared with the
 * copy the tools use, cmdline_parse_freq() (src/st-common/cmdline.c, compiled
 * into this test).
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <helper.h>
#include <map_file.h>
#include <read_write.h>

#include <cmdline.h>


/* === Private Defines === */

#define CHECK(cond) do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define DATA_FILE "test-aliases-data.bin"


/* === Private Structures === */


/* === Variables === */

static int32_t failures = 0;


/* === Functions === */

/**
 * @brief  Check the little endian helpers.
 *         Private Helper Function
 * @retval None
 */
static void check_read_write(void) {
    static const unsigned char le[6] = {0x00, 0x78, 0x56, 0x34, 0x12, 0xff};
    unsigned char buf[4];

    CHECK(stlink_buf_read_u32(le, 1) == 0x12345678);
    stlink_buf_write_u32(buf, 0x12345678);
    CHECK(memcmp(buf, le + 1, 4) == 0);
}

/**
 * @brief  Check the parsing of a frequency by the copy of the tools.
 *         Private Helper Function
 * @retval None
 */
static void check_cmdline_parse_freq(void) {
    CHECK(cmdline_parse_freq("1800") == 1800);
    CHECK(cmdline_parse_freq("4M") == 4000);
    CHECK(cmdline_parse_freq("100k") == 100);
    CHECK(cmdline_parse_freq("100K") == 100);
    CHECK(cmdline_parse_freq("") == 0);
    CHECK(cmdline_parse_freq("-5") == -5);
    CHECK(cmdline_parse_freq("12x") == -1);
    CHECK(cmdline_parse_freq("4MHz") == -1);
    CHECK(cmdline_parse_freq(NULL) == -1);
}

/**
 * @brief  Map and release a file.
 *         Private Helper Function
 * @retval None
 */
static void check_map_file(void) {
    mapped_file_t mf = MAPPED_FILE_INITIALIZER;

    CHECK(stlink_map_file(&mf, DATA_FILE) == 0);
    CHECK(mf.len == 6 && mf.base != NULL && memcmp(mf.base, "stlink", 6) == 0);
    stlink_unmap_file(&mf);
    CHECK(mf.len == 0);
}

// deprecated names, called on purpose: silence only their deprecation warning
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

/**
 * @brief  Call the deprecated names and compare their results with the new names.
 *         Private Helper Function
 * @retval None
 */
static void check_legacy_names(void) {
    static const unsigned char le[6] = {0x00, 0x78, 0x56, 0x34, 0x12, 0xff};
    static const char *const freqs[] = {"1800", "4M", "100k", "100K", "12x", "", "-5", "4MHz", "k", " 8"};
    unsigned char buf_new[4];
    unsigned char buf_old[4];

    // the 16 bit helpers have no public successor, compare with the expected encoding
    CHECK(read_uint16(le, 1) == 0x5678);
    CHECK(read_uint32(le, 2) == stlink_buf_read_u32(le, 2));
    write_uint16(buf_old, 0xa55a);
    CHECK(buf_old[0] == 0x5a && buf_old[1] == 0xa5);
    write_uint32(buf_old, 0x89abcdef);
    stlink_buf_write_u32(buf_new, 0x89abcdef);
    CHECK(memcmp(buf_old, buf_new, 4) == 0);

    for(size_t i = 0; i < sizeof(freqs) / sizeof(freqs[0]); i++) {
        CHECK(arg_parse_freq(freqs[i]) == cmdline_parse_freq(freqs[i]));
    }

    CHECK(arg_parse_freq(NULL) == -1);
    CHECK(arg_parse_freq("4M") == 4000);

    mapped_file_t mf = MAPPED_FILE_INITIALIZER;
    CHECK(map_file(&mf, DATA_FILE) == 0);
    CHECK(mf.len == 6 && mf.base != NULL && memcmp(mf.base, "stlink", 6) == 0);
    unmap_file(&mf);
    CHECK(mf.len == 0);
}

#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/**
 * @brief  Run all checks.
 * @retval 0 if all checks passed, 1 otherwise
 */
int32_t main(void) {
    FILE *f = fopen(DATA_FILE, "wb");

    if(f == NULL) {
        fprintf(stderr, "cannot create %s\n", DATA_FILE);
        return (1);
    }

    size_t written = fwrite("stlink", 1, 6, f);
    fclose(f);

    if(written != 6) {
        fprintf(stderr, "cannot write %s\n", DATA_FILE);
        return (1);
    }

    check_read_write();
    check_cmdline_parse_freq();
    check_map_file();
    check_legacy_names();
    remove(DATA_FILE);

    printf("%s\n", failures ? "test-aliases FAILED" : "test-aliases passed");
    return (failures ? 1 : 0);
}
