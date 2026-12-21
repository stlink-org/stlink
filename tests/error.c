/**
  ******************************************************************************
  * @file             error.c
  * @brief            Tests of the error categories without any hardware
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Checks stlink_last_error(), stlink_clear_error() and stlink_error_string()
 * with a mock backend: the categories recorded by the library functions that
 * fail without a USB transfer, that successful calls keep the category, that
 * stlink_clear_error() resets it, and the descriptions of all categories.
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stlink_error.h>
#include <stm32_register.h>
#include <common_flash.h>
#include <logging.h>
#include <read_write.h>


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define TEST_FLASH_BASE 0x08000000
#define TEST_FLASH_SIZE 0x10000


/* === Private Structures === */


/* === Variables === */

static int32_t failures = 0;

static uint32_t mock_reg_value = 0; // value returned by every register read of the mock


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_debug32: every register reads mock_reg_value.
  * @param  sl   Pointer to the stlink context (unused)
  * @param  addr Register address (unused)
  * @param  data Receives mock_reg_value
  * @retval 0 (success)
  */
static int32_t mock_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    (void) sl;
    (void) addr;
    *data = mock_reg_value;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_debug32: accepts every write.
  * @param  sl   Pointer to the stlink context (unused)
  * @param  addr Register address (unused)
  * @param  data Value (unused)
  * @retval 0 (success)
  */
static int32_t mock_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    (void) sl;
    (void) addr;
    (void) data;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::reset: the system reset command succeeds.
  * @param  sl Pointer to the stlink context (unused)
  * @retval 0 (success)
  */
static int32_t mock_reset(stlink_t *sl) {
    (void) sl;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Check that a call failed with -1 and recorded the expected category,
  *         then reset the category.
  * @param  line     Source line of the call, for the message
  * @param  sl       Pointer to the stlink context
  * @param  ret      Result of the call
  * @param  expected Expected category
  * @retval None
  */
static void check_failed(int32_t line, stlink_t *sl, int32_t ret, enum stlink_error expected) {
    enum stlink_error err = stlink_last_error(sl);

    if(ret != -1 || err != expected) {
        fprintf(stderr, "FAILED line %d: ret %d (expected -1), category %d \"%s\" (expected %d \"%s\")\n",
                line, ret, (int32_t) err, stlink_error_string(err), (int32_t) expected,
                stlink_error_string(expected));
        failures++;
    }

    stlink_clear_error(sl);
}

/**
  * @brief  Run the tests.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    static stlink_backend_t mock_backend; // all members NULL: not supported
    struct stlink_reg regs;
    uint8_t data[4] = {0x61, 0x62, 0x63, 0x64};

    stlink_log_set_level(STLINK_LOG_ERROR); // the failures provoked below log expected error messages

    mock_backend.read_debug32 = mock_read_debug32;
    mock_backend.write_debug32 = mock_write_debug32;
    mock_backend.reset = mock_reset;

    // the backends allocate the handle zero-initialised, as done here
    stlink_t *sl = calloc(1, sizeof(stlink_t));
    if(sl == NULL) { fprintf(stderr, "out of memory\n"); return (1); }
    sl->backend = &mock_backend;
    sl->flash_base = TEST_FLASH_BASE;
    sl->flash_size = TEST_FLASH_SIZE;
    sl->flash_pgsz = 0x400;

    // values are part of the binary interface
    CHECK(STLINK_ERR_NONE == 0 && STLINK_ERR_TRANSPORT == 1 && STLINK_ERR_TARGET == 2);
    CHECK(STLINK_ERR_TIMEOUT == 3 && STLINK_ERR_FLASH == 4 && STLINK_ERR_UNSUPPORTED == 5);
    CHECK(STLINK_ERR_PARAM == 6 && STLINK_ERR_FILE == 7);

    // new handle, NULL handle
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);
    CHECK(stlink_last_error(NULL) == STLINK_ERR_PARAM);
    stlink_clear_error(NULL); // ignored

    // not supported by the backend or the ST-LINK
    check_failed(__LINE__, sl, stlink_set_swdclk(sl, 0), STLINK_ERR_UNSUPPORTED);
    check_failed(__LINE__, sl, stlink_read_all_unsupported_regs(sl, &regs), STLINK_ERR_UNSUPPORTED);
    check_failed(__LINE__, sl, stlink_read_unsupported_reg(sl, 0x20, &regs), STLINK_ERR_UNSUPPORTED);
    check_failed(__LINE__, sl, stlink_write_unsupported_reg(sl, 0, 0x20, &regs), STLINK_ERR_UNSUPPORTED);
    check_failed(__LINE__, sl, stlink_target_voltage(sl), STLINK_ERR_UNSUPPORTED); // no STLINK_F_HAS_TARGET_VOLTAGE
    sl->version.flags = STLINK_F_HAS_TARGET_VOLTAGE;
    check_failed(__LINE__, sl, stlink_target_voltage(sl), STLINK_ERR_UNSUPPORTED); // no backend member
    sl->version.flags = 0;
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE); // reset by check_failed()

    // invalid parameters and address ranges
    check_failed(__LINE__, sl, stlink_write_mem32(sl, 0x20000000, 3), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_read_mem32(sl, 0x20000000, 6), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_reset(sl, (enum reset_type) 42), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_check_address_range_validity(sl, TEST_FLASH_BASE - 4, 4),
                 STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_check_address_range_validity(sl, TEST_FLASH_BASE, TEST_FLASH_SIZE + 1),
                 STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_check_address_range_validity_otp(sl, TEST_FLASH_BASE, 4), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_check_address_alignment(sl, TEST_FLASH_BASE + 0x10), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_mwrite_sram(sl, data, sizeof(data), 0x10), STLINK_ERR_PARAM);

    // successful calls keep the recorded category
    CHECK(stlink_write_mem32(sl, 0x20000000, 3) == -1);
    CHECK(stlink_check_address_range_validity(sl, TEST_FLASH_BASE, TEST_FLASH_SIZE) == 0);
    uint32_t value = 0;
    CHECK(stlink_read_debug32(sl, 0xE000EDF0, &value) == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
    // a later error overwrites it, stlink_clear_error() resets it
    CHECK(stlink_set_swdclk(sl, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    stlink_clear_error(sl);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    // files that cannot be opened (the directory does not exist)
    const char *missing = "test-error-missing-dir/file.bin";
    check_failed(__LINE__, sl, stlink_fwrite_flash(sl, missing, TEST_FLASH_BASE, NO_ERASE), STLINK_ERR_FILE);
    check_failed(__LINE__, sl, stlink_fcheck_flash(sl, missing, TEST_FLASH_BASE), STLINK_ERR_FILE);
    check_failed(__LINE__, sl, stlink_fwrite_sram(sl, missing, 0x20000000), STLINK_ERR_FILE);
    check_failed(__LINE__, sl, stlink_fread(sl, missing, false, 0x20000000, 4), STLINK_ERR_FILE);

    // error flag in the flash status register (STM32F4: write protection error)
    sl->flash_type = STM32_FLASH_TYPE_F2_F4;
    mock_reg_value = (1 << STM32_FLASH_F4_SR_WRPERR);
    check_failed(__LINE__, sl, check_flash_error(sl), STLINK_ERR_FLASH);
    mock_reg_value = 0;
    CHECK(check_flash_error(sl) == 0 && stlink_last_error(sl) == STLINK_ERR_NONE);

    // the core does not leave reset within 500 ms (DHCSR.S_RESET_ST stays set)
    mock_reg_value = STM32_REG_DHCSR_S_RESET_ST;
    check_failed(__LINE__, sl, stlink_reset(sl, RESET_AUTO), STLINK_ERR_TIMEOUT);
    mock_reg_value = 0;

    // descriptions: every category has its own, unknown values have a common one
    static const enum stlink_error all[] = {
        STLINK_ERR_NONE, STLINK_ERR_TRANSPORT, STLINK_ERR_TARGET, STLINK_ERR_TIMEOUT,
        STLINK_ERR_FLASH, STLINK_ERR_UNSUPPORTED, STLINK_ERR_PARAM, STLINK_ERR_FILE,
    };
    const char *unknown = stlink_error_string((enum stlink_error) 99);
    CHECK(unknown != NULL && strcmp(unknown, "unknown error") == 0);
    CHECK(stlink_error_string((enum stlink_error) -1) == unknown);

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(all); i++) {
        const char *text = stlink_error_string(all[i]);
        CHECK(text != NULL && text[0] != '\0' && text != unknown);

        for(uint32_t j = 0; j < i; j++) {
            CHECK(strcmp(text, stlink_error_string(all[j])) != 0);
        }
    }

    free(sl);

    if(failures != 0) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return (1);
    }

    printf("error category tests passed\n");
    return (0);
}
