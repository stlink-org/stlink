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
 * Replaces the libusb functions called by the library with a mock of one
 * STLINK-V3 (linker option --wrap, see tests/CMakeLists.txt). stlink_open_usb()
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


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define MOCK_SERIAL       "00112233445566778899AABB" // serial of the mock ST-LINK
#define MOCK_SERIAL_INDEX 3                          // index of the serial string descriptor
#define MOCK_MAX_CMDS     16                         // commands recorded per check
#define MOCK_CMD_LEN      16                         // length of an ST-LINK command (STLINK_CMD_SIZE)

#define DP                STLINK_DAP_PORT_DP

/* Feature flags of the firmware versions under test, as set by stlink_hw_capabilities() */
#define FLAGS_V2J22       (STLINK_F_HAS_SWD_SET_FREQ)                         // no DAP register commands
#define FLAGS_V2J24       (STLINK_F_HAS_SWD_SET_FREQ | STLINK_F_HAS_DAP_REG)  // no INIT_AP, no DP banks
#define FLAGS_V3J7        (STLINK_F_HAS_SWD_SET_FREQ | STLINK_F_HAS_DAP_REG | STLINK_F_HAS_AP_INIT | \
                           STLINK_F_HAS_DPBANKSEL)


/* === Variables === */

static int32_t failures = 0;

static bool emulate = false;                                // false: every bulk transfer fails
static unsigned char cmds[MOCK_MAX_CMDS][MOCK_CMD_LEN];     // commands received since mock_clear()
static uint32_t n_cmds = 0;                                 // number of commands received
static uint8_t status_of_cmd[MOCK_MAX_CMDS];                // status of the n-th reply, 0 for STLINK_DEBUG_ERR_OK
static int32_t reply_len_of_cmd[MOCK_MAX_CMDS];             // length of the n-th reply, 0 for the regular one
static int32_t transfer_error_at = -1;                      // command whose transfer fails, -1 for none
static uint32_t read_value = 0;                             // value of the READ_DAP_REG replies
static unsigned char reply[MOCK_CMD_LEN];                   // reply to the last command
static int32_t reply_len = 0;                               // its length
static uint32_t n_open = 0, n_close = 0, n_init = 0, n_exit = 0;
static char dev_tag, handle_tag, ctx_tag;                   // their addresses are the libusb objects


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
  * @brief  Private Helper Function
  *         Discard the log messages of the library.
  * @param  user    Unused
  * @param  level   Unused
  * @param  tag     Unused
  * @param  message Unused
  * @retval None
  * @note   The open with failing transfers logs errors on purpose; the checks
  *         use the return values and error categories instead.
  */
static void discard_log(void *user, int32_t level, const char *tag, const char *message) {
    (void)user;
    (void)level;
    (void)tag;
    (void)message;
}

int __wrap_libusb_init(libusb_context **ctx);

/**
  * @brief  Mock of libusb_init().
  * @param  ctx Receives the context
  * @retval 0
  */
int __wrap_libusb_init(libusb_context **ctx) {
    if(ctx != NULL) { *ctx = (libusb_context *)&ctx_tag; }

    n_init++;
    return (0);
}

void __wrap_libusb_exit(libusb_context *ctx);

/**
  * @brief  Mock of libusb_exit().
  * @param  ctx The context
  * @retval None
  */
void __wrap_libusb_exit(libusb_context *ctx) {
    (void)ctx;
    n_exit++;
}

int __wrap_libusb_set_option(libusb_context *ctx, enum libusb_option option, ...);

/**
  * @brief  Mock of libusb_set_option().
  * @param  ctx    The context
  * @param  option The option
  * @retval 0
  */
int __wrap_libusb_set_option(libusb_context *ctx, enum libusb_option option, ...) {
    (void)ctx;
    (void)option;
    return (0);
}

ssize_t __wrap_libusb_get_device_list(libusb_context *ctx, libusb_device ***list);

/**
  * @brief  Mock of libusb_get_device_list(): one ST-LINK.
  * @param  ctx  The context
  * @param  list Receives the NULL terminated list
  * @retval 1, LIBUSB_ERROR_NO_MEM if out of memory
  */
ssize_t __wrap_libusb_get_device_list(libusb_context *ctx, libusb_device ***list) {
    (void)ctx;

    libusb_device **devs = calloc(2, sizeof(libusb_device *));

    if(devs == NULL) { return (LIBUSB_ERROR_NO_MEM); }

    devs[0] = (libusb_device *)&dev_tag;
    *list = devs;
    return (1);
}

void __wrap_libusb_free_device_list(libusb_device **list, int unref_devices);

/**
  * @brief  Mock of libusb_free_device_list().
  * @param  list          The list
  * @param  unref_devices Unused
  * @retval None
  */
void __wrap_libusb_free_device_list(libusb_device **list, int unref_devices) {
    (void)unref_devices;
    free(list);
}

int __wrap_libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *desc);

/**
  * @brief  Mock of libusb_get_device_descriptor(): an STLINK-V3 without bridge functions.
  * @param  dev  The device
  * @param  desc Receives the descriptor
  * @retval 0
  */
int __wrap_libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *desc) {
    (void)dev;
    memset(desc, 0, sizeof(*desc));
    desc->bLength = LIBUSB_DT_DEVICE_SIZE;
    desc->bDescriptorType = LIBUSB_DT_DEVICE;
    desc->idVendor = STLINK_USB_VID_ST;
    desc->idProduct = STLINK_USB_PID_STLINK_V3E_PID;
    desc->iSerialNumber = MOCK_SERIAL_INDEX;
    desc->bNumConfigurations = 1;
    return (0);
}

uint8_t __wrap_libusb_get_bus_number(libusb_device *dev);

/**
  * @brief  Mock of libusb_get_bus_number().
  * @param  dev The device
  * @retval 1
  */
uint8_t __wrap_libusb_get_bus_number(libusb_device *dev) {
    (void)dev;
    return (1);
}

uint8_t __wrap_libusb_get_device_address(libusb_device *dev);

/**
  * @brief  Mock of libusb_get_device_address().
  * @param  dev The device
  * @retval 10
  */
uint8_t __wrap_libusb_get_device_address(libusb_device *dev) {
    (void)dev;
    return (10);
}

int __wrap_libusb_open(libusb_device *dev, libusb_device_handle **handle);

/**
  * @brief  Mock of libusb_open().
  * @param  dev    The device
  * @param  handle Receives the handle
  * @retval 0
  */
int __wrap_libusb_open(libusb_device *dev, libusb_device_handle **handle) {
    (void)dev;
    *handle = (libusb_device_handle *)&handle_tag;
    n_open++;
    return (0);
}

void __wrap_libusb_close(libusb_device_handle *handle);

/**
  * @brief  Mock of libusb_close().
  * @param  handle The handle
  * @retval None
  */
void __wrap_libusb_close(libusb_device_handle *handle) {
    (void)handle;
    n_close++;
}

int __wrap_libusb_control_transfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request,
                                   uint16_t value, uint16_t w_index, unsigned char *data, uint16_t length,
                                   unsigned int timeout);

/**
  * @brief  Mock of libusb_control_transfer(), called by libusb_get_string_descriptor().
  * @param  handle       The handle
  * @param  request_type bmRequestType
  * @param  request      bRequest
  * @param  value        wValue: descriptor type and index
  * @param  w_index      wIndex: language id
  * @param  data         Buffer of the data stage
  * @param  length       wLength
  * @param  timeout      Timeout in ms
  * @retval Number of bytes returned, LIBUSB_ERROR_PIPE for any other request
  * @note   Answers the string descriptor zero (US English) and the serial
  *         number (24 characters, descriptor length 50).
  */
int __wrap_libusb_control_transfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request,
                                   uint16_t value, uint16_t w_index, unsigned char *data, uint16_t length,
                                   unsigned int timeout) {
    unsigned char desc[2 + 2 * sizeof(MOCK_SERIAL)];
    uint32_t len;

    (void)handle;
    (void)w_index;
    (void)timeout;

    if(request_type != LIBUSB_ENDPOINT_IN || request != LIBUSB_REQUEST_GET_DESCRIPTOR ||
       (value >> 8) != LIBUSB_DT_STRING) {
        return (LIBUSB_ERROR_PIPE);
    }

    if((value & 0xff) == 0) {
        desc[0] = 4;
        desc[1] = LIBUSB_DT_STRING;
        desc[2] = 0x09;
        desc[3] = 0x04;
        len = 4;
    } else if((value & 0xff) == MOCK_SERIAL_INDEX) {
        len = 2 + 2 * (uint32_t)strlen(MOCK_SERIAL);
        desc[0] = (unsigned char)len;
        desc[1] = LIBUSB_DT_STRING;

        for(uint32_t i = 0; i < strlen(MOCK_SERIAL); i++) {
            desc[2 + 2 * i] = (unsigned char)MOCK_SERIAL[i];
            desc[3 + 2 * i] = 0;
        }
    } else {
        return (LIBUSB_ERROR_PIPE);
    }

    if(len > length) { len = length; }

    memcpy(data, desc, len);
    return ((int)len);
}

int __wrap_libusb_get_string_descriptor_ascii(libusb_device_handle *handle, uint8_t desc_index,
                                              unsigned char *data, int length);

/**
  * @brief  Mock of libusb_get_string_descriptor_ascii(): the serial number.
  * @param  handle     The handle
  * @param  desc_index Index of the string descriptor
  * @param  data       Receives the NUL terminated string
  * @param  length     Size of @p data
  * @retval Length of the string, LIBUSB_ERROR_PIPE for another index
  */
int __wrap_libusb_get_string_descriptor_ascii(libusb_device_handle *handle, uint8_t desc_index,
                                              unsigned char *data, int length) {
    (void)handle;

    if(desc_index != MOCK_SERIAL_INDEX || length <= (int)strlen(MOCK_SERIAL)) { return (LIBUSB_ERROR_PIPE); }

    memcpy(data, MOCK_SERIAL, sizeof(MOCK_SERIAL));
    return ((int)strlen(MOCK_SERIAL));
}

int __wrap_libusb_kernel_driver_active(libusb_device_handle *handle, int interface_number);

/**
  * @brief  Mock of libusb_kernel_driver_active().
  * @param  handle           The handle
  * @param  interface_number The interface
  * @retval 0, no kernel driver
  */
int __wrap_libusb_kernel_driver_active(libusb_device_handle *handle, int interface_number) {
    (void)handle;
    (void)interface_number;
    return (0);
}

int __wrap_libusb_get_configuration(libusb_device_handle *handle, int *config);

/**
  * @brief  Mock of libusb_get_configuration().
  * @param  handle The handle
  * @param  config Receives the configuration, 1
  * @retval 0
  */
int __wrap_libusb_get_configuration(libusb_device_handle *handle, int *config) {
    (void)handle;
    *config = 1;
    return (0);
}

int __wrap_libusb_claim_interface(libusb_device_handle *handle, int interface_number);

/**
  * @brief  Mock of libusb_claim_interface().
  * @param  handle           The handle
  * @param  interface_number The interface
  * @retval 0
  */
int __wrap_libusb_claim_interface(libusb_device_handle *handle, int interface_number) {
    (void)handle;
    (void)interface_number;
    return (0);
}

int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout);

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
    stlink_log_set_handler(discard_log, NULL);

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

    CHECK(n_open == n_close && n_init == n_exit);

    if(failures != 0) {
        fprintf(stderr, "test-dap-reg: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-dap-reg: all checks passed\n");
    return (0);
}
