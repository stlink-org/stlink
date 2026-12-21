/**
  ******************************************************************************
  * @file             target_info.c
  * @brief            Tests of the accessor functions of stlink_t without any hardware
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Checks every getter and setter of the target description against a handle
 * filled with distinct values, and their results for a NULL handle. Linked
 * against the shared library, so it also checks that they are exported.
 */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)


/* === Private Structures === */


/* === Variables === */

static int32_t failures = 0;


/* === Functions === */

/**
 * @brief  Private Helper Function
 *         Fill a handle with distinct values in every field the accessors read.
 * @param  sl handle to fill
 * @retval None
 */
static void fill_handle(stlink_t *sl) {
    sl->chip_id = 0x413;
    sl->core_id = 0x2ba01477;
    sl->flash_type = STM32_FLASH_TYPE_F2_F4;
    sl->flash_base = 0x08000000;
    sl->flash_size = 0x100000;
    sl->flash_pgsz = 0x4000;
    sl->sram_base = 0x20000000;
    sl->sram_size = 0x30000;
    sl->sys_base = 0x1fff0000;
    sl->sys_size = 0x7800;
    sl->option_base = 0x40023c14;
    sl->option_size = 4;
    sl->otp_base = 0x1fff7800;
    sl->otp_size = 0x210;
    sl->chip_flags = CHIP_F_HAS_DUAL_BANK | CHIP_F_HAS_SWO_TRACING;
    snprintf(sl->serial, sizeof(sl->serial), "%s", "0123456789ABCDEF01234567");
    sl->max_trace_freq = STLINK_V3_MAX_TRACE_FREQUENCY;
    sl->core_stat = TARGET_HALTED;
    sl->version.stlink_v = 3;
    sl->version.jtag_v = 11;
    sl->version.swim_v = 0;
    sl->version.st_vid = 0x0483;
    sl->version.stlink_pid = 0x374e;
    sl->version.jtag_api = STLINK_JTAG_API_V3;
    sl->version.flags = STLINK_F_HAS_TRACE | STLINK_F_HAS_SWD_SET_FREQ;
    sl->verbose = 0;
    sl->opt = 0;
}

/**
 * @brief  Private Helper Function
 *         Check the getters against a filled handle and a NULL handle.
 * @param  sl handle filled by fill_handle()
 * @retval None
 */
static void check_getters(const stlink_t *sl) {
    CHECK(stlink_get_chip_ID(sl) == 0x413);
    CHECK(stlink_get_core_ID(sl) == 0x2ba01477);
    CHECK(stlink_get_flash_type(sl) == STM32_FLASH_TYPE_F2_F4);
    CHECK(stlink_get_flash_base(sl) == 0x08000000);
    CHECK(stlink_get_flash_size(sl) == 0x100000);
    CHECK(stlink_get_flash_pagesize(sl) == 0x4000);
    CHECK(stlink_get_SRAM_base(sl) == 0x20000000);
    CHECK(stlink_get_SRAM_size(sl) == 0x30000);
    CHECK(stlink_get_system_memory_base(sl) == 0x1fff0000);
    CHECK(stlink_get_system_memory_size(sl) == 0x7800);
    CHECK(stlink_get_option_base(sl) == 0x40023c14);
    CHECK(stlink_get_option_size(sl) == 4);
    CHECK(stlink_get_OTP_base(sl) == 0x1fff7800);
    CHECK(stlink_get_OTP_size(sl) == 0x210);
    CHECK(stlink_get_chip_flags(sl) == (CHIP_F_HAS_DUAL_BANK | CHIP_F_HAS_SWO_TRACING));
    CHECK(stlink_get_max_trace_frequency(sl) == STLINK_V3_MAX_TRACE_FREQUENCY);
    CHECK(stlink_get_core_state(sl) == TARGET_HALTED);

    // the serial number is returned from the handle itself
    CHECK(stlink_get_serial(sl) == sl->serial);
    CHECK(strcmp(stlink_get_serial(sl), "0123456789ABCDEF01234567") == 0);

    // the version is copied, not referenced
    stlink_version_t version;
    memset(&version, 0xa5, sizeof(version));
    CHECK(stlink_get_version(sl, &version) == 0);
    CHECK(version.stlink_v == 3 && version.jtag_v == 11 && version.swim_v == 0);
    CHECK(version.st_vid == 0x0483 && version.stlink_pid == 0x374e);
    CHECK(version.jtag_api == STLINK_JTAG_API_V3);
    CHECK(version.flags == (STLINK_F_HAS_TRACE | STLINK_F_HAS_SWD_SET_FREQ));
    version.jtag_v = 99;
    CHECK(sl->version.jtag_v == 11);
    CHECK(stlink_get_version(sl, NULL) == -1);

    // NULL handle: the documented defaults
    CHECK(stlink_get_chip_ID(NULL) == 0);
    CHECK(stlink_get_core_ID(NULL) == 0);
    CHECK(stlink_get_flash_type(NULL) == STM32_FLASH_TYPE_UNKNOWN);
    CHECK(stlink_get_flash_base(NULL) == 0);
    CHECK(stlink_get_flash_size(NULL) == 0);
    CHECK(stlink_get_flash_pagesize(NULL) == 0);
    CHECK(stlink_get_SRAM_base(NULL) == 0);
    CHECK(stlink_get_SRAM_size(NULL) == 0);
    CHECK(stlink_get_system_memory_base(NULL) == 0);
    CHECK(stlink_get_system_memory_size(NULL) == 0);
    CHECK(stlink_get_option_base(NULL) == 0);
    CHECK(stlink_get_option_size(NULL) == 0);
    CHECK(stlink_get_OTP_base(NULL) == 0);
    CHECK(stlink_get_OTP_size(NULL) == 0);
    CHECK(stlink_get_chip_flags(NULL) == 0);
    CHECK(stlink_get_max_trace_frequency(NULL) == 0);
    CHECK(stlink_get_core_state(NULL) == TARGET_UNKNOWN);
    CHECK(stlink_get_serial(NULL) != NULL && stlink_get_serial(NULL)[0] == '\0');

    memset(&version, 0xa5, sizeof(version));
    CHECK(stlink_get_version(NULL, &version) == -1);
    CHECK(version.stlink_v == 0 && version.jtag_v == 0 && version.swim_v == 0);
    CHECK(version.st_vid == 0 && version.stlink_pid == 0);
    CHECK(version.jtag_api == 0 && version.flags == 0);
    CHECK(stlink_get_version(NULL, NULL) == -1);
}

/**
 * @brief  Private Helper Function
 *         Check the setters, including the rejected values of stlink_set_flash_size().
 * @param  sl handle filled by fill_handle()
 * @retval None
 */
static void check_setters(stlink_t *sl) {
    CHECK(stlink_set_verbose(sl, 90) == 0);
    CHECK(sl->verbose == 90);
    CHECK(stlink_set_verbose(sl, 0) == 0);
    CHECK(sl->verbose == 0);
    CHECK(stlink_set_verbose(NULL, 50) == -1);

    CHECK(stlink_set_skip_erased_tail(sl, true) == 0);
    CHECK(sl->opt == 1);
    CHECK(stlink_set_skip_erased_tail(sl, false) == 0);
    CHECK(sl->opt == 0);
    CHECK(stlink_set_skip_erased_tail(NULL, true) == -1);

    // e.g. st-flash --flash=128k on a target reporting 64 KiB
    CHECK(stlink_set_flash_size(sl, 128 * 1024) == 0);
    CHECK(sl->flash_size == 128 * 1024 && stlink_get_flash_size(sl) == 128 * 1024);

    // rejected, the size stays unchanged
    CHECK(stlink_set_flash_size(sl, 0) == -1);
    CHECK(sl->flash_size == 128 * 1024);
    CHECK(stlink_set_flash_size(sl, 0xf8000000) == -1); // 0x08000000 + size = 2^32
    CHECK(sl->flash_size == 128 * 1024);
    CHECK(stlink_set_flash_size(sl, UINT32_MAX) == -1);
    CHECK(sl->flash_size == 128 * 1024);

    // largest size whose end still fits into 32 bit
    CHECK(stlink_set_flash_size(sl, 0xf7ffffff) == 0);
    CHECK(sl->flash_size == 0xf7ffffff);
    CHECK(stlink_set_flash_size(NULL, 0x10000) == -1);
}

/**
 * @brief  Run the accessor tests.
 * @retval 0 if all checks passed, 1 otherwise
 */
int32_t main(void) {
    stlink_t *sl = calloc(1, sizeof(stlink_t));

    if(sl == NULL) {
        fprintf(stderr, "out of memory\n");
        return (1);
    }

    fill_handle(sl);
    check_getters(sl);
    check_setters(sl);

    free(sl);

    fprintf(stderr, "%s\n", failures ? "test-target_info FAILED" : "test-target_info passed");
    return (failures ? 1 : 0);
}
