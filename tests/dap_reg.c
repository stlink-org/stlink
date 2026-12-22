/**
  ******************************************************************************
  * @file             dap_reg.c
  * @brief            Hardware-free test of the DAP register access (libusb mock)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Puts one STLINK-V3 on the USB bus of the mock in mock_libusb.c and replaces
 * libusb_bulk_transfer() with a mock of its commands. stlink_open_usb()
 * returns a handle of the USB backend although every ST-LINK command fails
 * while it runs. The test then sets the feature flags of the firmware versions
 * to check and lets the mock answer the commands. Checked are
 *  - stlink_read_dap_reg() and stlink_write_dap_reg(): the command bytes for
 *    the debug port and access ports, the evaluation of the reply, the
 *    initialisation of the access port (STLINK_F_HAS_AP_INIT) except for a read
 *    of the IDR, the read of DP RDBUFF after a write to an access port, the
 *    bits cleared in DP SELECT and DP CTRL/STAT
 *  - the error categories: not supported (other backend, firmware without
 *    STLINK_F_HAS_DAP_REG, banked DP register without STLINK_F_HAS_DPBANKSEL,
 *    "bad AP" and "unknown command" status), invalid parameters, error status
 *    of the debug or access port, USB transfer errors and short replies;
 *    no command is sent if the call is rejected before
 *  - a wait status is retried
 *  - a handle returned by stlink_open_usb() reports no error category
 */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stlink_cmd.h>
#include <stlink_error.h>
#include <logging.h>
#include <usb.h>

#include "mock_libusb.h"
#include "test_util.h"


/* === Private Defines === */

#define MOCK_MAX_CMDS     16 // commands recorded per check
#define MOCK_CMD_LEN      16 // length of an ST-LINK command (STLINK_CMD_SIZE)

#define DP                STLINK_DAP_PORT_DP

/* Feature flags of the firmware versions under test, as set by stlink_hw_capabilities() */
#define FLAGS_V2J22       (STLINK_F_HAS_SWD_SET_FREQ)                         // no DAP register commands
#define FLAGS_V2J24       (STLINK_F_HAS_SWD_SET_FREQ | STLINK_F_HAS_DAP_REG)  // no INIT_AP, no DP banks
#define FLAGS_V3J7        (STLINK_F_HAS_SWD_SET_FREQ | STLINK_F_HAS_DAP_REG | STLINK_F_HAS_AP_INIT | \
                           STLINK_F_HAS_DPBANKSEL)


/* === Variables === */

static bool emulate = false;                                // false: every bulk transfer fails
static unsigned char cmds[MOCK_MAX_CMDS][MOCK_CMD_LEN];     // commands received since mock_clear()
static uint32_t n_cmds = 0;                                 // number of commands received
static uint8_t status_of_cmd[MOCK_MAX_CMDS];                // status of the n-th reply, 0 for STLINK_DEBUG_ERR_OK
static int32_t reply_len_of_cmd[MOCK_MAX_CMDS];             // length of the n-th reply, 0 for the regular one
static int32_t transfer_error_at = -1;                      // command whose transfer fails, -1 for none
static uint32_t read_value = 0;                             // value of the READ_DAP_REG replies
static unsigned char reply[MOCK_CMD_LEN];                   // reply to the last command
static int32_t reply_len = 0;                               // its length


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Clear the recorded commands and the answers of the mock.
  * @param  None
  * @retval None
  */
static void mock_clear(void) {
    memset(cmds, 0, sizeof(cmds));
    memset(status_of_cmd, 0, sizeof(status_of_cmd));
    memset(reply_len_of_cmd, 0, sizeof(reply_len_of_cmd));
    n_cmds = 0;
    transfer_error_at = -1;
    read_value = 0;
}

/**
  * @brief  Private Helper Function
  *         Prepare the device handle for a check: firmware flags, mock, error category.
  * @param  sl    The handle
  * @param  flags Feature flags of the firmware (stlink_version_t::flags)
  * @retval None
  */
static void setup(stlink_t *sl, uint32_t flags) {
    sl->version.stlink_v = 3;
    sl->version.jtag_api = STLINK_JTAG_API_V3;
    sl->version.flags = flags;
    stlink_clear_error(sl);
    mock_clear();
}

/**
  * @brief  Private Helper Function
  *         Compare a recorded command with the expected bytes; the rest of the command must be 0.
  * @param  n        Index of the command
  * @param  expected The expected bytes
  * @param  len      Number of expected bytes
  * @retval true if the command matches
  */
static bool cmd_is(uint32_t n, const unsigned char *expected, uint32_t len) {
    if(n >= n_cmds || n >= MOCK_MAX_CMDS) { return (false); }

    if(memcmp(cmds[n], expected, len) != 0) { return (false); }

    for(uint32_t i = len; i < MOCK_CMD_LEN; i++) {
        if(cmds[n][i] != 0) { return (false); }
    }

    return (true);
}

/**
  * @brief  Mock of libusb_bulk_transfer(): the ST-LINK commands.
  * @param  handle      The handle
  * @param  endpoint    The endpoint, LIBUSB_ENDPOINT_IN set for a reply
  * @param  data        Command to record, or buffer of the reply
  * @param  length      Length of @p data
  * @param  transferred Receives the number of bytes transferred
  * @param  timeout     Timeout in ms
  * @retval 0, LIBUSB_ERROR_IO before emulate is set and for transfer_error_at
  * @note   Replies: READ_DAP_REG 8 bytes (status, 3 bytes 0, read_value little
  *         endian), every other command 2 bytes (status, 0). status_of_cmd and
  *         reply_len_of_cmd change the reply of a single command.
  */
int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout) {
    (void)handle;
    (void)timeout;

    if(transferred != NULL) { *transferred = 0; }

    if(!emulate) { return (LIBUSB_ERROR_IO); }

    if((endpoint & LIBUSB_ENDPOINT_IN) != 0) {
        int32_t n = (reply_len < length) ? reply_len : length;

        memcpy(data, reply, (size_t)n);
        *transferred = n;
        return (0);
    }

    uint32_t n = n_cmds++;

    if(n < MOCK_MAX_CMDS) {
        memcpy(cmds[n], data, (length < MOCK_CMD_LEN) ? (size_t)length : (size_t)MOCK_CMD_LEN);
    }

    if((int32_t)n == transfer_error_at) { return (LIBUSB_ERROR_IO); }

    memset(reply, 0, sizeof(reply));
    reply[0] = (n < MOCK_MAX_CMDS && status_of_cmd[n] != 0) ? status_of_cmd[n] : STLINK_DEBUG_ERR_OK;

    if(data[0] == STLINK_DEBUG_COMMAND && data[1] == STLINK_DEBUG_APIV2_READ_DAP_REG) {
        reply[4] = (unsigned char)(read_value & 0xff);
        reply[5] = (unsigned char)((read_value >> 8) & 0xff);
        reply[6] = (unsigned char)((read_value >> 16) & 0xff);
        reply[7] = (unsigned char)((read_value >> 24) & 0xff);
        reply_len = 8;
    } else {
        reply_len = 2;
    }

    if(n < MOCK_MAX_CMDS && reply_len_of_cmd[n] != 0) { reply_len = reply_len_of_cmd[n]; }

    *transferred = length;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Reads and writes that succeed: command bytes, initialisation of the
  *         access port, read of DP RDBUFF after an AP write, cleared bits.
  * @param  sl The handle
  * @retval None
  */
static void check_access(stlink_t *sl) {
    uint32_t value;

    // DP DPIDR: F2 45, port 0xffff, address 0x0000
    setup(sl, FLAGS_V3J7);
    read_value = 0x6ba02477;
    value = 0;
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == 0);
    CHECK(value == 0x6ba02477);
    CHECK(n_cmds == 1);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x45, 0xff, 0xff, 0x00, 0x00}, 6));
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    // IDR of an access port: no INIT_AP, also with STLINK_F_HAS_AP_INIT
    setup(sl, FLAGS_V3J7);
    read_value = 0x84770001;
    CHECK(stlink_read_dap_reg(sl, 1, 0xfc, &value) == 0);
    CHECK(value == 0x84770001);
    CHECK(n_cmds == 1);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x45, 0x01, 0x00, 0xfc, 0x00}, 6));

    // other AP register with STLINK_F_HAS_AP_INIT: INIT_AP first
    setup(sl, FLAGS_V3J7);
    read_value = 0x23000052;
    CHECK(stlink_read_dap_reg(sl, 2, 0x00, &value) == 0);
    CHECK(value == 0x23000052);
    CHECK(n_cmds == 2);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x4b, 0x02}, 3));
    CHECK(cmd_is(1, (const unsigned char[]){0xf2, 0x45, 0x02, 0x00, 0x00, 0x00}, 6));

    // highest AP number, firmware without STLINK_F_HAS_AP_INIT (V2J24..J27): no INIT_AP
    setup(sl, FLAGS_V2J24);
    CHECK(stlink_read_dap_reg(sl, STLINK_DAP_AP_MAX, 0xf8, &value) == 0);
    CHECK(n_cmds == 1);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x45, 0xff, 0x00, 0xf8, 0x00}, 6));

    // banked DP register (TARGETID) with STLINK_F_HAS_DPBANKSEL
    setup(sl, FLAGS_V3J7);
    CHECK(stlink_read_dap_reg(sl, DP, 0x24, &value) == 0);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x45, 0xff, 0xff, 0x24, 0x00}, 6));

    // DP write: F2 46, port, address, value; no further command
    setup(sl, FLAGS_V3J7);
    CHECK(stlink_write_dap_reg(sl, DP, 0x00, 0x0000001e) == 0);
    CHECK(n_cmds == 1);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x46, 0xff, 0xff, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00}, 10));

    // DP SELECT: DPBANKSEL cleared; DP CTRL/STAT: CORUNDETECT cleared
    setup(sl, FLAGS_V3J7);
    CHECK(stlink_write_dap_reg(sl, DP, 0x08, 0x010000f3) == 0);
    CHECK(stlink_write_dap_reg(sl, DP, 0x04, 0x50000001) == 0);
    CHECK(n_cmds == 2);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x46, 0xff, 0xff, 0x08, 0x00, 0xf0, 0x00, 0x00, 0x01}, 10));
    CHECK(cmd_is(1, (const unsigned char[]){0xf2, 0x46, 0xff, 0xff, 0x04, 0x00, 0x00, 0x00, 0x00, 0x50}, 10));

    // the same bits at other DP addresses or in an AP register are written unchanged
    setup(sl, FLAGS_V3J7);
    CHECK(stlink_write_dap_reg(sl, DP, 0x14, 0x0000000f) == 0);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x46, 0xff, 0xff, 0x14, 0x00, 0x0f, 0x00, 0x00, 0x00}, 10));

    // AP write with STLINK_F_HAS_AP_INIT: INIT_AP, write, read of DP RDBUFF
    setup(sl, FLAGS_V3J7);
    CHECK(stlink_write_dap_reg(sl, 0, 0x04, 0x20000001) == 0);
    CHECK(n_cmds == 3);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x4b, 0x00}, 3));
    CHECK(cmd_is(1, (const unsigned char[]){0xf2, 0x46, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x00, 0x20}, 10));
    CHECK(cmd_is(2, (const unsigned char[]){0xf2, 0x45, 0xff, 0xff, 0x0c, 0x00}, 6));

    // AP write without STLINK_F_HAS_AP_INIT: write, read of DP RDBUFF
    setup(sl, FLAGS_V2J24);
    CHECK(stlink_write_dap_reg(sl, 3, 0x08, 0xfffffffe) == 0);
    CHECK(n_cmds == 2);
    CHECK(cmd_is(0, (const unsigned char[]){0xf2, 0x46, 0x03, 0x00, 0x08, 0x00, 0xfe, 0xff, 0xff, 0xff}, 10));
    CHECK(cmd_is(1, (const unsigned char[]){0xf2, 0x45, 0xff, 0xff, 0x0c, 0x00}, 6));
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);
}

/**
  * @brief  Private Helper Function
  *         Calls rejected before a command is sent: not supported, invalid parameters.
  * @param  sl The handle
  * @retval None
  */
static void check_rejected(stlink_t *sl) {
    uint32_t value = 0x12345678;

    // no handle
    CHECK(stlink_read_dap_reg(NULL, DP, 0x00, &value) == -1);
    CHECK(stlink_write_dap_reg(NULL, DP, 0x00, 0) == -1);

    // firmware without the DAP register commands
    setup(sl, FLAGS_V2J22);
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    stlink_clear_error(sl);
    CHECK(stlink_write_dap_reg(sl, DP, 0x00, 0x1e) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    CHECK(n_cmds == 0 && value == 0x12345678);

    // another backend (remote, ST-LINK/V1), even with the flag
    stlink_backend_t other = *sl->backend;
    stlink_backend_t *usb = sl->backend;
    setup(sl, FLAGS_V3J7);
    sl->backend = &other;
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    stlink_clear_error(sl);
    CHECK(stlink_write_dap_reg(sl, 0, 0x00, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    sl->backend = usb;
    CHECK(n_cmds == 0 && value == 0x12345678);

    // banked DP register without STLINK_F_HAS_DPBANKSEL; bank 0 works
    setup(sl, FLAGS_V2J24);
    CHECK(stlink_read_dap_reg(sl, DP, 0x24, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    stlink_clear_error(sl);
    CHECK(stlink_write_dap_reg(sl, DP, 0x14, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    CHECK(n_cmds == 0);
    CHECK(stlink_read_dap_reg(sl, DP, 0x04, &value) == 0 && n_cmds == 1);

    // a bank of an access port is not a DP bank
    setup(sl, FLAGS_V2J24);
    CHECK(stlink_read_dap_reg(sl, 0, 0xf4, &value) == 0 && n_cmds == 1);

    // invalid port, address or value pointer
    const uint16_t bad_port[] = {STLINK_DAP_AP_MAX + 1, 0x8000, 0xfffe};
    const uint16_t bad_addr[] = {0x01, 0x02, 0x03, 0x100, 0x104, 0xffff};

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(bad_port); i++) {
        setup(sl, FLAGS_V3J7);
        CHECK(stlink_read_dap_reg(sl, bad_port[i], 0x00, &value) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
        stlink_clear_error(sl);
        CHECK(stlink_write_dap_reg(sl, bad_port[i], 0x00, 0) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
        CHECK(n_cmds == 0);
    }

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(bad_addr); i++) {
        setup(sl, FLAGS_V3J7);
        CHECK(stlink_read_dap_reg(sl, DP, bad_addr[i], &value) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
        stlink_clear_error(sl);
        CHECK(stlink_write_dap_reg(sl, 1, bad_addr[i], 0) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
        CHECK(n_cmds == 0);
    }

    setup(sl, FLAGS_V3J7);
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, NULL) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
    CHECK(n_cmds == 0);
}

/**
  * @brief  Private Helper Function
  *         Error status of the ST-LINK, USB errors, short replies and retries.
  * @param  sl The handle
  * @retval None
  */
static void check_errors(stlink_t *sl) {
    uint32_t value;

    // fault of the access port: target error, value unchanged
    setup(sl, FLAGS_V2J24);
    read_value = 0xdeadbeef;
    status_of_cmd[0] = STLINK_DEBUG_ERR_AP_FAULT;
    value = 0x12345678;
    CHECK(stlink_read_dap_reg(sl, 0, 0x0c, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET);
    CHECK(value == 0x12345678 && n_cmds == 1);

    // fault of the debug port on a write
    setup(sl, FLAGS_V3J7);
    status_of_cmd[0] = STLINK_DEBUG_ERR_DP_FAULT;
    CHECK(stlink_write_dap_reg(sl, DP, 0x08, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET && n_cmds == 1);

    // AP write whose failure is reported by the read of DP RDBUFF
    setup(sl, FLAGS_V2J24);
    status_of_cmd[1] = STLINK_DEBUG_ERR_AP_FAULT;
    CHECK(stlink_write_dap_reg(sl, 0, 0x0c, 0x55aa55aa) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET && n_cmds == 2);

    // failed AP write: no read of DP RDBUFF
    setup(sl, FLAGS_V2J24);
    status_of_cmd[0] = STLINK_DEBUG_ERR_AP_ERROR;
    CHECK(stlink_write_dap_reg(sl, 0, 0x0c, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET && n_cmds == 1);

    // AP number above the limit of the firmware ("bad AP"), on INIT_AP or on the access
    setup(sl, FLAGS_V3J7);
    status_of_cmd[0] = STLINK_DEBUG_ERR_BAD_AP;
    CHECK(stlink_read_dap_reg(sl, 9, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED && n_cmds == 1);
    setup(sl, FLAGS_V3J7);
    status_of_cmd[0] = STLINK_DEBUG_ERR_BAD_AP;
    CHECK(stlink_read_dap_reg(sl, 9, 0xfc, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED && n_cmds == 1);
    setup(sl, FLAGS_V3J7);
    status_of_cmd[0] = STLINK_DEBUG_ERR_BAD_AP;
    CHECK(stlink_write_dap_reg(sl, 9, 0x00, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED && n_cmds == 1);

    // command unknown to the firmware
    setup(sl, FLAGS_V2J24);
    status_of_cmd[0] = STLINK_DEBUG_ERR_UNKNOWN_CMD;
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);

    // wait status: the command is sent again
    setup(sl, FLAGS_V2J24);
    read_value = 0x0be12477;
    status_of_cmd[0] = STLINK_DEBUG_ERR_DP_WAIT;
    value = 0;
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == 0);
    CHECK(value == 0x0be12477 && n_cmds == 2);
    CHECK(cmd_is(1, (const unsigned char[]){0xf2, 0x45, 0xff, 0xff, 0x00, 0x00}, 6));
    setup(sl, FLAGS_V2J24);
    status_of_cmd[0] = STLINK_DEBUG_ERR_AP_WAIT;
    CHECK(stlink_write_dap_reg(sl, 1, 0x00, 1) == 0);
    CHECK(n_cmds == 3);
    CHECK(cmd_is(1, (const unsigned char[]){0xf2, 0x46, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00}, 10));

    // wait status that persists: reported as a target error after the retries (1 + STLINK_USB_WAIT_RETRIES commands)
    setup(sl, FLAGS_V2J24);
    memset(status_of_cmd, STLINK_DEBUG_ERR_DP_WAIT, sizeof(status_of_cmd));
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET && n_cmds == 9);

    // USB transfer error
    setup(sl, FLAGS_V3J7);
    transfer_error_at = 0;
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
    setup(sl, FLAGS_V3J7);
    transfer_error_at = 1; // the write after INIT_AP
    CHECK(stlink_write_dap_reg(sl, 0, 0x00, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT && n_cmds == 2);

    // reply without the value
    setup(sl, FLAGS_V2J24);
    read_value = 0x11111111;
    reply_len_of_cmd[0] = 2;
    value = 0x12345678;
    CHECK(stlink_read_dap_reg(sl, DP, 0x00, &value) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT && value == 0x12345678);
}

/**
  * @brief  Run the checks.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    stlink_log_set_level(STLINK_LOG_ERROR);
    stlink_log_set_handler(test_discard_log, NULL);

    mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_V3E_PID, MOCK_SERIAL_ASCII, "00112233445566778899AABB");

    // a handle of the USB backend: every command fails while the device is opened
    stlink_t *sl = stlink_open_usb(UERROR, CONNECT_HOT_PLUG, NULL, 0);

    CHECK(sl != NULL);

    if(sl != NULL) {
        // a new handle reports no error, although every command of the open failed
        CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

        emulate = true;
        check_access(sl);
        check_rejected(sl);
        check_errors(sl);
        stlink_close(sl);
    }

    CHECK(mock_released());

    return (test_result("test-dap-reg", stdout));
}
