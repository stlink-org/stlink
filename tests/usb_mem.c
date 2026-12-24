/**
  ******************************************************************************
  * @file             usb_mem.c
  * @brief            Hardware-free test of the memory commands of the libusb backend (libusb mock)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Replaces libusb_bulk_transfer() and usleep() with mocks (linker option --wrap,
 * see tests/CMakeLists.txt) and runs the memory commands of the libusb backend
 * (_stlink_usb_read_mem32(), _stlink_usb_write_mem32(), _stlink_usb_write_mem8())
 * on a handle of that backend. The mock answers the status queries
 * (GETLASTRWSTATUS2, GETLASTRWSTATUS) from a script. Checked are
 *  - a WAIT status (AP or DP) repeats the whole command with the same command
 *    bytes and data, after 1, 2, 4, ... 128 ms, and is not recorded if a
 *    repetition succeeds
 *  - after 8 repetitions a WAIT is a failed access (STLINK_ERR_TARGET)
 *  - other error statuses and transport errors are not repeated
 *  - _stlink_usb_get_rw_status() still reports a WAIT as failure
 *  - the repetition also works below stlink_read_mem(), stlink_write_mem() and
 *    stlink_read_debug32() on access port 1
 *  - _stlink_usb_target_voltage() decodes the reply, also with bytes from 0x80
 *    in the high byte (no shift into the sign bit, checked by UBSan builds)
 *  - _stlink_usb_read_reg() and _stlink_usb_read_unsupported_reg() refuse a
 *    register index out of range without a transfer
 */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_cmd.h>
#include <stlink_error.h>
#include <logging.h>
#include <read_write.h>
#include <usb.h>

#include "test_util.h"


/* === Private Defines === */

#define EP_REQ        0x01U                     // endpoints of the mock handle
#define EP_REP        0x81U
#define MAX_RECORDS   16U                       // memory commands and delays recorded per check
#define MAX_DATA      64U                       // data bytes recorded per write command
#define MAX_RETRIES   8U                        // repetitions after a WAIT, as in OpenOCD
#define TEST_ADDR     0x20000100U
#define TEST_LEN      16U

#define AP_WAIT       STLINK_DEBUG_ERR_AP_WAIT
#define DP_WAIT       STLINK_DEBUG_ERR_DP_WAIT
#define AP_FAULT      STLINK_DEBUG_ERR_AP_FAULT
#define OK            STLINK_DEBUG_ERR_OK


/* === Private Structures === */

/** The memory commands of the backend under test */
enum mem_op {
    OP_READ32,  ///< _stlink_usb_read_mem32()
    OP_WRITE32, ///< _stlink_usb_write_mem32()
    OP_WRITE8,  ///< _stlink_usb_write_mem8()
};


/* === Variables === */

static char handle_tag;                                     // its address is the libusb device handle
static struct stlink_libusb slu;                            // backend data of the handle
static stlink_backend_t mem_backend;                        // the memory commands of the libusb backend

/* mock state */
static uint32_t expect_data = 0;                            // length of the data transfer after a write command
static uint32_t pending_read = 0;                           // length of the data of a read command to send
static uint32_t pending_addr = 0;                           // its address
static bool pending_status = false;                         // a status query was received
static bool pending_voltage = false;                        // a target voltage query was received
static uint8_t voltage_reply[8];                            // reply to it: factor, reading (little endian)
static uint32_t n_transfers = 0;                            // bulk transfers since mock_clear()
static uint32_t fail_transfer = 0;                          // bulk transfer that fails (1 = first), 0 = none
static uint32_t n_mem_cmds = 0;                             // memory commands received
static unsigned char mem_cmd[MAX_RECORDS][STLINK_CMD_SIZE]; // their bytes
static unsigned char mem_data[MAX_RECORDS][MAX_DATA];       // the data sent after each write command
static uint32_t n_status = 0;                               // status queries received
static uint8_t status_script[MAX_RECORDS];                  // status of the n-th query, 0 for OK
static uint32_t n_sleeps = 0;                               // usleep() calls
static uint32_t sleeps[MAX_RECORDS];                        // their delays in us


/* === Functions === */

int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout);

/**
  * @brief  Mock of libusb_bulk_transfer(): an ST-LINK with a target that answers
  *         the status queries from status_script.
  * @param  handle      The device handle, must be the one of the test
  * @param  endpoint    EP_REQ for commands and data, EP_REP for replies
  * @param  data        Data to send or buffer for the reply
  * @param  length      Number of bytes
  * @param  transferred Receives the number of bytes transferred
  * @param  timeout     Not used
  * @retval 0, LIBUSB_ERROR_IO for the transfer number fail_transfer or an
  *         unexpected transfer
  * @note   The data of a read is pattern byte i ^ number of the read command, so
  *         that the data of a repeated read can be told apart.
  */
int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout) {
    (void) timeout;
    n_transfers++;
    *transferred = 0;

    if(handle != (libusb_device_handle *) &handle_tag || n_transfers == fail_transfer || length < 0) {
        return (LIBUSB_ERROR_IO);
    }

    if(endpoint == EP_REQ && expect_data != 0) {
        // data of a write command
        if(n_mem_cmds >= 1 && n_mem_cmds <= MAX_RECORDS) {
            memcpy(mem_data[n_mem_cmds - 1], data, (uint32_t) length < MAX_DATA ? (uint32_t) length : MAX_DATA);
        }

        expect_data = 0;
    } else if(endpoint == EP_REQ && length == STLINK_CMD_SIZE && data[0] == STLINK_DEBUG_COMMAND) {
        uint32_t len = (uint32_t) data[6] | ((uint32_t) data[7] << 8);

        switch(data[1]) {
        case STLINK_DEBUG_READMEM_32BIT:
        case STLINK_DEBUG_WRITEMEM_32BIT:
        case STLINK_DEBUG_WRITEMEM_8BIT:
            if(n_mem_cmds < MAX_RECORDS) { memcpy(mem_cmd[n_mem_cmds], data, STLINK_CMD_SIZE); }

            n_mem_cmds++;

            if(data[1] == STLINK_DEBUG_READMEM_32BIT) {
                pending_read = len;
                pending_addr = stlink_buf_read_u32(data, 2);
            } else {
                expect_data = len;
            }

            break;
        case STLINK_DEBUG_APIV2_GETLASTRWSTATUS:
        case STLINK_DEBUG_APIV2_GETLASTRWSTATUS2:
            n_status++;
            pending_status = true;
            break;
        default:
            return (LIBUSB_ERROR_IO);
        }
    } else if(endpoint == EP_REQ && length == STLINK_CMD_SIZE && data[0] == STLINK_GET_TARGET_VOLTAGE) {
        pending_voltage = true;
    } else if(endpoint == EP_REP && pending_voltage && length == (int) sizeof(voltage_reply)) {
        memcpy(data, voltage_reply, sizeof(voltage_reply));
        pending_voltage = false;
    } else if(endpoint == EP_REP && pending_read != 0) {
        for(int i = 0; i < length; i++) { data[i] = (uint8_t) ((pending_addr + (uint32_t) i) ^ n_mem_cmds); }

        pending_read = 0;
    } else if(endpoint == EP_REP && pending_status) {
        uint8_t status = (n_status <= MAX_RECORDS) ? status_script[n_status - 1] : 0;

        memset(data, 0, (size_t) length);
        data[0] = (status != 0) ? status : OK;
        pending_status = false;
    } else {
        return (LIBUSB_ERROR_IO);
    }

    *transferred = length;
    return (0);
}

int __wrap_usleep(useconds_t usec);

/**
  * @brief  Mock of usleep(): records the delay and returns at once.
  * @param  usec Delay in microseconds
  * @retval 0
  */
int __wrap_usleep(useconds_t usec) {
    if(n_sleeps < MAX_RECORDS) { sleeps[n_sleeps] = (uint32_t) usec; }

    n_sleeps++;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Clear the records of the mock and set the status script.
  * @param  sl     The handle, its error category is cleared
  * @param  script Status of the first queries, OK after them
  * @param  n      Number of entries of @p script
  * @retval None
  */
static void mock_clear(stlink_t *sl, const uint8_t *script, uint32_t n) {
    expect_data = 0;
    pending_read = 0;
    pending_status = false;
    pending_voltage = false;
    n_transfers = 0;
    fail_transfer = 0;
    n_mem_cmds = 0;
    n_status = 0;
    n_sleeps = 0;
    memset(mem_cmd, 0, sizeof(mem_cmd));
    memset(mem_data, 0, sizeof(mem_data));
    memset(status_script, 0, sizeof(status_script));
    memset(sleeps, 0, sizeof(sleeps));

    for(uint32_t i = 0; i < n && i < MAX_RECORDS; i++) { status_script[i] = script[i]; }

    stlink_clear_error(sl);
}

/**
  * @brief  Private Helper Function
  *         Run one memory command of the backend.
  * @param  sl Pointer to the stlink context
  * @param  op The command
  * @retval Result of the command
  * @note   The data of a write is placed in stlink_t::q_buf before.
  */
static int32_t run_op(stlink_t *sl, enum mem_op op) {
    for(uint32_t i = 0; i < TEST_LEN; i++) { sl->q_buf[i] = (uint8_t) (0xA0U + i); }

    switch(op) {
    case OP_READ32: return (_stlink_usb_read_mem32(sl, TEST_ADDR, TEST_LEN));
    case OP_WRITE32: return (_stlink_usb_write_mem32(sl, TEST_ADDR, TEST_LEN));
    default: return (_stlink_usb_write_mem8(sl, TEST_ADDR + 1, TEST_LEN));
    }
}

/**
  * @brief  Private Helper Function
  *         Run a memory command against a status script and check the
  *         repetitions, delays, result and error category.
  * @param  line     Source line of the call, for the message
  * @param  sl       Pointer to the stlink context
  * @param  op       The command
  * @param  script   Status of the first queries, OK after them
  * @param  n        Number of entries of @p script
  * @param  ret      Expected result
  * @param  attempts Expected number of memory commands sent
  * @param  category Expected error category
  * @retval None
  * @note   Every attempt must send the same command bytes and, for a write,
  *         the same data; the delays must be 1, 2, 4, ... ms; after a
  *         successful read stlink_t::q_buf holds the data of the last attempt.
  */
static void check_op(int32_t line, stlink_t *sl, enum mem_op op, const uint8_t *script, uint32_t n,
                     int32_t ret, uint32_t attempts, enum stlink_error category) {
    int32_t fails = failures;
    int32_t r;

    mock_clear(sl, script, n);
    r = run_op(sl, op);

    CHECK(r == ret);
    CHECK(n_mem_cmds == attempts);
    CHECK(n_status == attempts);
    CHECK(n_sleeps == attempts - 1);
    CHECK(stlink_last_error(sl) == category);

    for(uint32_t i = 0; i < n_sleeps && i < MAX_RECORDS; i++) { CHECK(sleeps[i] == (1000U << i)); }

    for(uint32_t i = 1; i < n_mem_cmds && i < MAX_RECORDS; i++) {
        CHECK(memcmp(mem_cmd[i], mem_cmd[0], STLINK_CMD_SIZE) == 0);

        if(op != OP_READ32) { CHECK(memcmp(mem_data[i], mem_data[0], TEST_LEN) == 0); }
    }

    if(op != OP_READ32) {
        for(uint32_t i = 0; i < TEST_LEN; i++) { CHECK(mem_data[0][i] == (uint8_t) (0xA0U + i)); }
    } else if(ret == 0) {
        for(uint32_t i = 0; i < TEST_LEN; i++) {
            CHECK(sl->q_buf[i] == (uint8_t) ((TEST_ADDR + i) ^ attempts));
        }
    }

    if(failures != fails) { fprintf(stderr, "  in the check of line %d, command %d\n", line, (int32_t) op); }
}

/**
  * @brief  Private Helper Function
  *         The status scripts for one memory command.
  * @param  sl Pointer to the stlink context
  * @param  op The command
  * @retval None
  */
static void check_command(stlink_t *sl, enum mem_op op) {
    static const uint8_t ok[] = { OK };
    static const uint8_t wait1[] = { AP_WAIT };
    static const uint8_t wait3[] = { DP_WAIT, AP_WAIT, DP_WAIT };
    static const uint8_t fault[] = { AP_FAULT };
    static const uint8_t wait_fault[] = { AP_WAIT, AP_FAULT };
    uint8_t wait_max[MAX_RETRIES];      // the last repetition succeeds
    uint8_t wait_over[MAX_RETRIES + 1]; // a WAIT remains after the last repetition

    memset(wait_max, AP_WAIT, sizeof(wait_max));
    memset(wait_over, DP_WAIT, sizeof(wait_over));

    check_op(__LINE__, sl, op, ok, 1, 0, 1, STLINK_ERR_NONE);
    check_op(__LINE__, sl, op, wait1, 1, 0, 2, STLINK_ERR_NONE);
    check_op(__LINE__, sl, op, wait3, 3, 0, 4, STLINK_ERR_NONE);
    check_op(__LINE__, sl, op, wait_max, MAX_RETRIES, 0, MAX_RETRIES + 1, STLINK_ERR_NONE);
    check_op(__LINE__, sl, op, wait_over, MAX_RETRIES + 1, -1, MAX_RETRIES + 1, STLINK_ERR_TARGET);
    check_op(__LINE__, sl, op, fault, 1, -1, 1, STLINK_ERR_TARGET);
    check_op(__LINE__, sl, op, wait_fault, 2, -1, 2, STLINK_ERR_TARGET);

    // a failed USB transfer is not repeated: the second one (data of a write, reply of a read)
    mock_clear(sl, wait1, 1);
    fail_transfer = 2;
    CHECK(run_op(sl, op) == -1);
    CHECK(n_mem_cmds == 1 && n_status == 0 && n_sleeps == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);

    // a failed status query is not repeated either: transfers command, data, status command, status reply
    mock_clear(sl, wait1, 1);
    fail_transfer = 4;
    CHECK(run_op(sl, op) == -1);
    CHECK(n_mem_cmds == 1 && n_status == 1 && n_sleeps == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
}

/**
  * @brief  Private Helper Function
  *         Register reads with an index out of range: refused before a command is
  *         sent, the register set is not changed.
  * @param  sl Pointer to the stlink context
  * @retval None
  */
static void check_reg_index(stlink_t *sl) {
    static const int32_t core[] = { -1, 21, 56, 0x100 };                    // valid: 0..20
    static const int32_t special[] = { -1, 0x13, 0x15, 0x20, 0x3f, 0x60 };  // valid: 0x14, 0x21, 0x40..0x5f
    struct stlink_reg regs, before;

    memset(&regs, 0x5a, sizeof(regs));
    before = regs;

    for(uint32_t i = 0; i < sizeof(core) / sizeof(core[0]); i++) {
        mock_clear(sl, NULL, 0);
        CHECK(_stlink_usb_read_reg(sl, core[i], &regs) == -1);
        CHECK(n_transfers == 0 && stlink_last_error(sl) == STLINK_ERR_PARAM);
    }

    for(uint32_t i = 0; i < sizeof(special) / sizeof(special[0]); i++) {
        mock_clear(sl, NULL, 0);
        CHECK(_stlink_usb_read_unsupported_reg(sl, special[i], &regs) == -1);
        CHECK(n_transfers == 0 && stlink_last_error(sl) == STLINK_ERR_PARAM);
    }

    CHECK(memcmp(&regs, &before, sizeof(regs)) == 0);
}

/**
  * @brief  Run the tests.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    static const uint8_t wait1[] = { AP_WAIT };
    static const uint8_t wait_over[MAX_RETRIES + 1] = {
        AP_WAIT, AP_WAIT, AP_WAIT, AP_WAIT, AP_WAIT, AP_WAIT, AP_WAIT, AP_WAIT, AP_WAIT,
    };
    uint8_t buf[TEST_LEN];
    uint8_t word[4];
    uint32_t value = 0;

    stlink_log_set_handler(test_discard_log, NULL);

    // the backends allocate the handle zero-initialised, as done here
    stlink_t *sl = calloc(1, sizeof(stlink_t));
    if(sl == NULL) { fprintf(stderr, "out of memory\n"); return (1); }

    slu.usb_handle = (libusb_device_handle *) &handle_tag;
    slu.ep_req = EP_REQ;
    slu.ep_rep = EP_REP;
    slu.protocol = 0;
    slu.cmd_len = STLINK_CMD_SIZE;
    mem_backend.read_debug32 = _stlink_usb_read_debug32;
    mem_backend.read_mem32 = _stlink_usb_read_mem32;
    mem_backend.write_mem32 = _stlink_usb_write_mem32;
    mem_backend.write_mem8 = _stlink_usb_write_mem8;
    sl->backend = &mem_backend;
    sl->backend_data = &slu;
    sl->version.stlink_v = 2;
    sl->version.jtag_api = STLINK_JTAG_API_V2;

    // GETLASTRWSTATUS2 (12 byte reply) and GETLASTRWSTATUS (2 byte reply)
    for(int32_t variant = 0; variant < 2; variant++) {
        sl->version.flags = (variant == 0) ? STLINK_F_HAS_GETLASTRWSTATUS2 : 0;
        check_command(sl, OP_READ32);
        check_command(sl, OP_WRITE32);
        check_command(sl, OP_WRITE8);
    }

    sl->version.flags = STLINK_F_HAS_GETLASTRWSTATUS2;
    check_reg_index(sl);

    // _stlink_usb_get_rw_status() alone cannot repeat the access: a WAIT is a failure
    mock_clear(sl, wait1, 1);
    CHECK(_stlink_usb_get_rw_status(sl) == -1);
    CHECK(n_status == 1 && n_sleeps == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET);

    // the callers of the backend: stlink_write_mem(), stlink_read_mem(), stlink_read_debug32() on AP1
    memset(buf, 0x3C, sizeof(buf));
    mock_clear(sl, wait1, 1);
    CHECK(stlink_write_mem(sl, TEST_ADDR, buf, TEST_LEN) == 0);
    CHECK(n_mem_cmds == 2 && n_status == 2 && n_sleeps == 1);
    CHECK(memcmp(mem_data[1], buf, TEST_LEN) == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    mock_clear(sl, wait_over, MAX_RETRIES + 1);
    CHECK(stlink_write_mem(sl, TEST_ADDR, buf, TEST_LEN) == -1);
    CHECK(n_mem_cmds == MAX_RETRIES + 1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET);

    mock_clear(sl, wait1, 1);
    CHECK(stlink_read_mem(sl, TEST_ADDR, buf, TEST_LEN) == 0);
    CHECK(n_mem_cmds == 2 && n_sleeps == 1);
    CHECK(buf[0] == (uint8_t) (TEST_ADDR ^ 2U));

    // on access port 1 stlink_read_debug32() reads through _stlink_usb_read_mem32()
    sl->ap = 1;
    mock_clear(sl, wait1, 1);
    CHECK(stlink_read_debug32(sl, TEST_ADDR, &value) == 0);
    CHECK(n_mem_cmds == 2 && n_sleeps == 1);

    for(uint32_t i = 0; i < 4; i++) { word[i] = (uint8_t) ((TEST_ADDR + i) ^ 2U); } // data of the second read

    CHECK(value == stlink_buf_read_u32(word, 0));
    sl->ap = 0;

    // target voltage: factor 1520, reading 2000 -> 2400 mV * 2000 / 1520
    static const uint8_t reply_typical[8] = { 0xf0, 0x05, 0x00, 0x00, 0xd0, 0x07, 0x00, 0x00 };
    // high bytes from 0x80: promoted to int and shifted by 24 they reached the sign bit
    static const uint8_t reply_high[8] = { 0x01, 0x00, 0x00, 0x80, 0x03, 0x00, 0x00, 0xc0 };

    mock_clear(sl, NULL, 0);
    memcpy(voltage_reply, reply_typical, sizeof(voltage_reply));
    CHECK(_stlink_usb_target_voltage(sl) == 2400 * 2000 / 1520);

    mock_clear(sl, NULL, 0);
    memcpy(voltage_reply, reply_high, sizeof(voltage_reply));
    CHECK(_stlink_usb_target_voltage(sl) == (int32_t) (2400U * 0xc0000003U / 0x80000001U));

    free(sl);

    return (test_result("test-usb-mem", stdout));
}
