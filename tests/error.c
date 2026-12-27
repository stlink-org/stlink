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
 * Further checks with the mock backend: a failed call keeps the category of
 * its failure when it accesses the target afterwards (flash loader), the
 * categories of register index checks, unknown chip ids, missing trace
 * functions and failed file writes, the register writes of
 * stlink_trace_configure_port() and the NRST handling of
 * stlink_target_connect() with CONNECT_UNDER_RESET, the categories of
 * stlink_chip_id() for a target that does not identify itself.
 */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stlink_cmd.h>
#include <stlink_error.h>
#include <stm32_register.h>
#include <common_flash.h>
#include <flash_loader.h>
#include <logging.h>
#include <read_write.h>
#include <swo_trace.h>

#include "test_util.h"


/* === Private Defines === */

#define TEST_FLASH_BASE 0x08000000
#define TEST_FLASH_SIZE 0x10000

#define MOCK_CPUID      0x410FC241 // CPUID of a Cortex-M4; read from every address, chip id 0x241


/* === Private Structures === */


/* === Variables === */

static uint32_t mock_reg_value = 0; // value returned by every register read of the mock

static uint32_t mock_core_stat = TARGET_HALTED;   // core state reported by the status of the mock
static uint32_t mock_r2 = 0;                      // R2 read by the mock, the count left by a flash loader
static bool mock_r2_fails = false;                // the read of R2 fails with STLINK_ERR_TARGET
static bool mock_run_fails = false;               // run fails with STLINK_ERR_TARGET
static bool mock_write_reg_fails = false;         // write_reg fails with STLINK_ERR_TARGET
static bool mock_link_broken = false;             // force_debug and read_all_regs fail as a broken USB link
static uint32_t mock_write_fail_addr = 0;         // write_debug32 to this address fails, 0 for none
static uint32_t mock_writes = 0;                  // calls of write_debug32
static int32_t mock_nrst_fail = -1;               // jtag_reset with this value fails, -1 for none
static uint32_t mock_jtag_resets = 0;             // calls of jtag_reset
static uint32_t mock_special_addr = 0;            // register read with its own value or failure, 0 for none
static uint32_t mock_special_value = 0;           // value of a read of mock_special_addr
static bool mock_special_fails = false;           // a read of mock_special_addr fails
static bool mock_nrst_released = false;           // jtag_reset was called to release NRST
static uint32_t mock_calls_after_release = 0;     // backend calls after the NRST release was attempted


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_debug32: every register reads
  *         mock_reg_value, except mock_special_addr.
  * @param  sl   Pointer to the stlink context, receives the category of a failure
  * @param  addr Register address
  * @param  data Receives mock_reg_value, or mock_special_value for mock_special_addr
  * @retval 0 (success), -1 for mock_special_addr with mock_special_fails
  */
static int32_t mock_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    if(mock_nrst_released) { mock_calls_after_release++; }

    if(mock_special_addr != 0 && addr == mock_special_addr) {
        if(mock_special_fails) {
            sl->last_error = STLINK_ERR_TRANSPORT; // as the libusb backend for a failed transfer
            return (-1);
        }

        *data = mock_special_value;
        return (0);
    }

    *data = mock_reg_value;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_debug32: counts the writes, fails at
  *         mock_write_fail_addr.
  * @param  sl   Pointer to the stlink context (unused)
  * @param  addr Register address
  * @param  data Value (unused)
  * @retval 0 (success), -1 for a write to mock_write_fail_addr
  */
static int32_t mock_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    (void) sl;
    (void) data;
    mock_writes++;
    if(mock_nrst_released) { mock_calls_after_release++; }
    return ((mock_write_fail_addr != 0 && addr == mock_write_fail_addr) ? -1 : 0);
}

/**
  * @brief  Private Helper Function
  *         Mock of the backend members that only succeed: enter_swd_mode,
  *         core_id, step, write_reg, run.
  * @param  sl Pointer to the stlink context (unused)
  * @retval 0 (success)
  */
static int32_t mock_ok(stlink_t *sl) {
    (void) sl;
    if(mock_nrst_released) { mock_calls_after_release++; }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::current_mode: the ST-LINK is in debug mode.
  * @param  sl Pointer to the stlink context (unused)
  * @retval STLINK_DEV_DEBUG_MODE
  */
static int32_t mock_current_mode(stlink_t *sl) {
    (void) sl;
    if(mock_nrst_released) { mock_calls_after_release++; }
    return (STLINK_DEV_DEBUG_MODE);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::status: reports mock_core_stat.
  * @param  sl Pointer to the stlink context
  * @retval 0 (success)
  */
static int32_t mock_status(stlink_t *sl) {
    sl->core_stat = (enum target_state) mock_core_stat;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::force_debug: fails as a broken USB link
  *         if mock_link_broken is set.
  * @param  sl Pointer to the stlink context, receives the category of the failure
  * @retval 0 (success), -1 if mock_link_broken is set
  * @note   Records STLINK_ERR_TRANSPORT like the libusb backend for a failed transfer.
  */
static int32_t mock_force_debug(stlink_t *sl) {
    if(mock_nrst_released) { mock_calls_after_release++; }
    if(mock_link_broken) {
        sl->last_error = STLINK_ERR_TRANSPORT;
        return (-1);
    }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_all_regs: fails as a broken USB link
  *         if mock_link_broken is set.
  * @param  sl   Pointer to the stlink context, receives the category of the failure
  * @param  regp Receives zeroed registers
  * @retval 0 (success), -1 if mock_link_broken is set
  */
static int32_t mock_read_all_regs(stlink_t *sl, struct stlink_reg *regp) {
    memset(regp, 0, sizeof(*regp));
    if(mock_link_broken) {
        sl->last_error = STLINK_ERR_TRANSPORT;
        return (-1);
    }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_reg: R2 reads mock_r2, xPSR has the Thumb bit.
  * @param  sl    Pointer to the stlink context, receives the category of a failure
  * @param  r_idx Register index 0..20
  * @param  regp  Receives the value
  * @retval 0 (success), -1 for R2 with mock_r2_fails
  */
static int32_t mock_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    if(r_idx == 2 && mock_r2_fails) {
        sl->last_error = STLINK_ERR_TARGET; // as the libusb backend for an error status
        return (-1);
    }

    if(r_idx == 16) {
        regp->xpsr = (1U << 24);
    } else if(r_idx < 16) {
        regp->r[r_idx] = (r_idx == 2) ? mock_r2 : 0;
    }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_reg: accepts every write, unless
  *         mock_write_reg_fails is set.
  * @param  sl  Pointer to the stlink context, receives the category of a failure
  * @param  reg Value (unused)
  * @param  idx Register index (unused)
  * @retval 0 (success), -1 with mock_write_reg_fails
  */
static int32_t mock_write_reg(stlink_t *sl, uint32_t reg, int32_t idx) {
    (void) reg;
    (void) idx;
    if(mock_write_reg_fails) {
        sl->last_error = STLINK_ERR_TARGET; // as the libusb backend for an error status
        return (-1);
    }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::run: the core starts, unless mock_run_fails is set.
  * @param  sl   Pointer to the stlink context, receives the category of a failure
  * @param  type Run type (unused)
  * @retval 0 (success), -1 with mock_run_fails
  */
static int32_t mock_run(stlink_t *sl, enum run_type type) {
    (void) type;
    if(mock_run_fails) {
        sl->last_error = STLINK_ERR_TARGET; // as the libusb backend for an error status
        return (-1);
    }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_mem32: the memory reads 0.
  * @param  sl   Pointer to the stlink context, receives the data in q_buf
  * @param  addr Target address (unused)
  * @param  len  Number of bytes
  * @retval 0 (success)
  */
static int32_t mock_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    (void) addr;
    memset(sl->q_buf, 0, len);
    sl->q_len = len;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_mem32 and write_mem8: accepts every write.
  * @param  sl   Pointer to the stlink context (unused)
  * @param  addr Target address (unused)
  * @param  len  Number of bytes (unused)
  * @retval 0 (success)
  */
static int32_t mock_write_mem(stlink_t *sl, uint32_t addr, uint16_t len) {
    (void) sl;
    (void) addr;
    (void) len;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::jtag_reset: fails for mock_nrst_fail and
  *         records STLINK_ERR_TARGET like the libusb backend for an error status.
  * @param  sl    Pointer to the stlink context, receives the category of the failure
  * @param  value STLINK_DEBUG_APIV2_DRIVE_NRST_LOW or _HIGH
  * @retval 0 (success), -1 for mock_nrst_fail
  */
static int32_t mock_jtag_reset(stlink_t *sl, int32_t value) {
    mock_jtag_resets++;
    if(value == STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH) { mock_nrst_released = true; }
    if(value == mock_nrst_fail) {
        sl->last_error = STLINK_ERR_TARGET;
        return (-1);
    }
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
  * @brief  Private Helper Function
  *         A failed flash loader run keeps the category of its failure, also if
  *         the register reads for the log fail afterwards.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  * @note   The timeout takes 500 ms.
  */
static void check_flash_loader_cause(stlink_t *sl) {
    flash_loader_t fl = {0x20000000, 0x20000100, 0, 0};
    const uint8_t data[4] = {1, 2, 3, 4};

    sl->flash_type = STM32_FLASH_TYPE_F2_F4;
    mock_link_broken = true; // the diagnostic accesses fail with STLINK_ERR_TRANSPORT

    // the loader does not stop: timeout
    mock_core_stat = TARGET_RUNNING;
    check_failed(__LINE__, sl, stlink_flash_loader_run(sl, &fl, TEST_FLASH_BASE, data, sizeof(data)),
                 STLINK_ERR_TIMEOUT);

    // the loader stops, but did not program all bytes
    mock_core_stat = TARGET_HALTED;
    mock_r2 = 4;
    check_failed(__LINE__, sl, stlink_flash_loader_run(sl, &fl, TEST_FLASH_BASE, data, sizeof(data)),
                 STLINK_ERR_FLASH);

    // the registers of the loader cannot be written, it cannot be started, or its byte count
    // cannot be read: the category recorded by the backend
    mock_r2 = 0;
    mock_write_reg_fails = true;
    check_failed(__LINE__, sl, stlink_flash_loader_run(sl, &fl, TEST_FLASH_BASE, data, sizeof(data)),
                 STLINK_ERR_TARGET);
    mock_write_reg_fails = false;
    mock_run_fails = true;
    check_failed(__LINE__, sl, stlink_flash_loader_run(sl, &fl, TEST_FLASH_BASE, data, sizeof(data)),
                 STLINK_ERR_TARGET);
    mock_run_fails = false;
    mock_r2_fails = true;
    check_failed(__LINE__, sl, stlink_flash_loader_run(sl, &fl, TEST_FLASH_BASE, data, sizeof(data)),
                 STLINK_ERR_TARGET);
    mock_r2_fails = false;

    // success
    mock_link_broken = false;
    CHECK(stlink_flash_loader_run(sl, &fl, TEST_FLASH_BASE, data, sizeof(data)) == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);
}

/**
  * @brief  Private Helper Function
  *         Failures that recorded no category before: register index, unknown
  *         chip id, missing trace functions, failed write of the output file.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  */
static void check_more_categories(stlink_t *sl) {
    struct stlink_reg regs;
    uint8_t buf[16];

    // register index out of range
    check_failed(__LINE__, sl, stlink_read_reg(sl, 21, &regs), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_read_reg(sl, -1, &regs), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_read_unsupported_reg(sl, 0x1b, &regs), STLINK_ERR_PARAM);
    check_failed(__LINE__, sl, stlink_write_unsupported_reg(sl, 0, 0x41, &regs), STLINK_ERR_PARAM);
    CHECK(stlink_read_reg(sl, 2, &regs) == 0 && stlink_last_error(sl) == STLINK_ERR_NONE);

    // chip id not in the chip database (none is loaded in this test)
    mock_reg_value = MOCK_CPUID;
    check_failed(__LINE__, sl, stlink_load_device_params(sl), STLINK_ERR_UNSUPPORTED);
    CHECK(stlink_get_chip_id(sl) == (MOCK_CPUID & 0xfff));
    mock_reg_value = 0;

    // trace functions not implemented by the backend
    check_failed(__LINE__, sl, stlink_trace_enable(sl, 2000000), STLINK_ERR_UNSUPPORTED);
    check_failed(__LINE__, sl, stlink_trace_disable(sl), STLINK_ERR_UNSUPPORTED);
    check_failed(__LINE__, sl, stlink_trace_read(sl, buf, sizeof(buf)), STLINK_ERR_UNSUPPORTED);

    // the output file cannot be written (Linux: every write to /dev/full fails with ENOSPC)
    FILE *full = fopen("/dev/full", "wb");

    if(full != NULL) {
        fclose(full);
        check_failed(__LINE__, sl, stlink_fread(sl, "/dev/full", false, 0x20000000, 16), STLINK_ERR_FILE);
    } else {
        printf("/dev/full not available, write error of stlink_fread() not checked\n");
    }
}

/**
  * @brief  Private Helper Function
  *         stlink_trace_configure_port() reports a failed register write and
  *         still writes all registers. On STM32H7 the SWTF funnel is written
  *         for the chip id 0x450 only.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  * @note   The devices with the chip ids 0x480 and 0x483 have no SWTF funnel: a
  *         bus fault of the write to its address failed the whole trace setup.
  */
static void check_trace_port(stlink_t *sl) {
    static const uint32_t no_swtf_ids[] = {STM32_CHIPID_H7Ax, STM32_CHIPID_H72x};
    static const uint32_t swtf_regs[] = {STM32_REG_H7_SWTF_LAR, STM32_REG_H7_SWTF_CTRL};
    const uint32_t chip_id = sl->chip_id;

    sl->flash_type = STM32_FLASH_TYPE_F2_F4;

    mock_writes = 0;
    CHECK(stlink_trace_configure_port(sl, 72000000, 2000000, false) == 0);
    CHECK(mock_writes == 4); // CSPSR, ACPR, FFCR, SPPR

    mock_writes = 0;
    mock_write_fail_addr = STM32_REG_TPI_FFCR;
    CHECK(stlink_trace_configure_port(sl, 72000000, 2000000, false) == -1);
    CHECK(mock_writes == 4);
    CHECK(stlink_trace_configure_port(sl, 72000000, 2000000, true) == -1); // force: prescaler only

    sl->flash_type = STM32_FLASH_TYPE_H7;
    sl->chip_id = STM32_CHIPID_H74xxx;
    mock_writes = 0;
    mock_write_fail_addr = STM32_REG_H7_SWO_LAR;
    CHECK(stlink_trace_configure_port(sl, 0, 2000000, false) == -1);
    CHECK(mock_writes == 4); // SWO_LAR, SWO_SPPR, SWTF_LAR, SWTF_CTRL

    // SWTF funnel: written on 0x450, a failed write is reported; not accessed on the other chip ids
    for(uint32_t r = 0; r < sizeof(swtf_regs) / sizeof(swtf_regs[0]); r++) {
        mock_write_fail_addr = swtf_regs[r];
        sl->chip_id = STM32_CHIPID_H74xxx;
        CHECK(stlink_trace_configure_port(sl, 0, 2000000, false) == -1);

        for(uint32_t i = 0; i < sizeof(no_swtf_ids) / sizeof(no_swtf_ids[0]); i++) {
            sl->chip_id = no_swtf_ids[i];
            mock_writes = 0;
            CHECK(stlink_trace_configure_port(sl, 0, 2000000, false) == 0);
            CHECK(mock_writes == 2); // SWO_LAR, SWO_SPPR
        }
    }

    mock_write_fail_addr = 0;
    sl->chip_id = STM32_CHIPID_H74xxx;
    CHECK(stlink_trace_configure_port(sl, 0, 2000000, false) == 0);
    sl->flash_type = STM32_FLASH_TYPE_F2_F4;
    sl->chip_id = chip_id;
}

/**
  * @brief  Private Helper Function
  *         stlink_target_connect() with CONNECT_UNDER_RESET: NRST that cannot
  *         be released fails the connect, NRST that cannot be driven low does not.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  */
static void check_connect_under_reset(stlink_t *sl) {
    mock_reg_value = MOCK_CPUID; // a Cortex-M4 on AP0
    sl->version.flags = STLINK_F_HAS_NRST;

    // NRST release fails: no further access, the category of the failed command is kept
    mock_nrst_fail = STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH;
    mock_nrst_released = false;
    mock_calls_after_release = 0;
    check_failed(__LINE__, sl, stlink_target_connect(sl, CONNECT_UNDER_RESET), STLINK_ERR_TARGET);
    CHECK(mock_nrst_released && mock_calls_after_release == 0);

    // NRST low fails: logged, the sequence goes on and releases NRST
    mock_nrst_fail = STLINK_DEBUG_APIV2_DRIVE_NRST_LOW;
    mock_nrst_released = false;
    mock_calls_after_release = 0;
    stlink_target_connect(sl, CONNECT_UNDER_RESET); // fails later: chip id 0x241 is unknown here
    CHECK(mock_nrst_released && mock_calls_after_release > 0);
    stlink_clear_error(sl);

    // without STLINK_F_HAS_NRST (ST-LINK/V1) NRST is not driven, as by stlink_reset()
    sl->version.flags = 0;
    mock_nrst_fail = STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH;
    mock_jtag_resets = 0;
    stlink_target_connect(sl, CONNECT_UNDER_RESET); // fails later: chip id 0x241 is unknown here
    CHECK(mock_jtag_resets == 0);
    stlink_clear_error(sl);

    mock_nrst_fail = -1;
    mock_nrst_released = false;
    mock_reg_value = 0;
}

/**
  * @brief  Private Helper Function
  *         stlink_chip_id(): a target that does not identify itself is a target
  *         error, a failed read keeps the category of the backend.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  */
static void check_chip_id(stlink_t *sl) {
    uint32_t chip_id = 0;

    // CPUID of no ARM core, e.g. 0x00000018 read from access port 0 of an STM32H5
    mock_reg_value = 0x00000018;
    check_failed(__LINE__, sl, stlink_chip_id(sl, &chip_id), STLINK_ERR_TARGET);
    check_failed(__LINE__, sl, stlink_load_device_params(sl), STLINK_ERR_TARGET);

    // Cortex-M4, DBGMCU_IDCODE reads 0
    mock_reg_value = MOCK_CPUID;
    mock_special_addr = 0xE0042000;
    mock_special_value = 0;
    check_failed(__LINE__, sl, stlink_chip_id(sl, &chip_id), STLINK_ERR_TARGET);
    CHECK(chip_id == 0);

    // the read of DBGMCU_IDCODE fails: the category of the backend is kept
    mock_special_fails = true;
    check_failed(__LINE__, sl, stlink_chip_id(sl, &chip_id), STLINK_ERR_TRANSPORT);

    // the read of the CPUID fails
    mock_special_addr = STM32_REG_CM3_CPUID;
    check_failed(__LINE__, sl, stlink_chip_id(sl, &chip_id), STLINK_ERR_TRANSPORT);

    // success
    mock_special_addr = 0;
    mock_special_fails = false;
    CHECK(stlink_chip_id(sl, &chip_id) == 0 && chip_id == (MOCK_CPUID & 0xfff));
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);
    mock_reg_value = 0;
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
    mock_backend.enter_swd_mode = mock_ok;
    mock_backend.core_id = mock_ok;
    mock_backend.current_mode = mock_current_mode;
    mock_backend.status = mock_status;
    mock_backend.force_debug = mock_force_debug;
    mock_backend.read_all_regs = mock_read_all_regs;
    mock_backend.read_reg = mock_read_reg;
    mock_backend.write_reg = mock_write_reg;
    mock_backend.run = mock_run;
    mock_backend.read_mem32 = mock_read_mem32;
    mock_backend.write_mem32 = mock_write_mem;
    mock_backend.write_mem8 = mock_write_mem;
    mock_backend.jtag_reset = mock_jtag_reset;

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

    check_flash_loader_cause(sl);
    check_more_categories(sl);
    check_trace_port(sl);
    check_connect_under_reset(sl);
    check_chip_id(sl);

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

    return (test_result("test-error", stdout));
}
