/**
  ******************************************************************************
  * @file             usb_transport.c
  * @brief            Hardware-free test of the transport of the libusb backend
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Replaces libusb_bulk_transfer() with a mock of the ST-LINK side (linker
 * option --wrap, see tests/CMakeLists.txt) and calls the functions of the
 * libusb backend on a handle set up here. Checked are
 *  - the mass storage framing of the ST-LINK/V1: the status block is read after
 *    every command, a reply of wrong length fails the call (it used to be
 *    recorded as STLINK_ERR_TRANSPORT while the call returned the length of
 *    the status block as success), the length of a reply is returned; a status
 *    block of wrong length or signature and the status "command failed" fail
 *    the call
 *  - the error categories of the trace read: reply of wrong length, buffer too
 *    small, failed transfer of the trace data
 *  - the error category of INIT_AP on firmware without STLINK_F_HAS_AP_INIT
 *  - the SWD frequency of the STLINK-V3: one of the frequencies the adapter
 *    reports is set; an adapter that reports none fails the call and no
 *    frequency is set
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
#include <read_write.h>
#include <usb.h>


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define EP_REQ          (0x02 | LIBUSB_ENDPOINT_OUT) // endpoints of an ST-LINK/V2 (stlink_hw.c)
#define EP_REP          (0x01 | LIBUSB_ENDPOINT_IN)
#define EP_TRACE        (0x03 | LIBUSB_ENDPOINT_IN)
#define CSW_LEN         13                           // USB mass storage command status wrapper
#define MAX_REPLY       64
#define COM_FREQ_REPLY  52                           // GET_COM_FREQ: status, count at 8, frequencies from 12
#define COM_FREQ_MAX    10


/* === Private Structures === */

/** What the mock returns on the next read of the reply endpoint */
enum mock_phase {
    PHASE_IDLE,  ///< nothing pending: a read fails
    PHASE_REPLY, ///< the reply of the last command
    PHASE_CSW    ///< the status block (mass storage framing only)
};


/* === Variables === */

static int32_t failures = 0;

static bool msc_framing = false;           // mass storage framing (ST-LINK/V1)
static enum mock_phase phase = PHASE_IDLE;
static int32_t reply_len = 0;              // length of the reply to the last command
static int32_t reply_len_override = -1;    // length of the next reply, -1 for the requested one
static unsigned char reply[MAX_REPLY];     // content of the reply
static uint32_t commands = 0;              // commands received
static uint32_t csw_reads = 0;             // status blocks returned
static int32_t csw_len = CSW_LEN;          // length of the status block returned
static uint32_t csw_signature = 0x53425355; // signature of the status block, "USBS"
static uint8_t csw_status = 0;             // status of the status block, 0: command passed
static uint32_t trace_len = 0;             // bytes waiting in the trace buffer
static bool trace_error = false;           // the transfer of the trace data fails
static uint8_t com_freq_count = 0;         // STLINK-V3: number of SWD frequencies reported by GET_COM_FREQ
static uint32_t com_freqs[COM_FREQ_MAX];   // STLINK-V3: the frequencies in kHz
static uint32_t set_com_freq_cmds = 0;     // STLINK-V3: SET_COM_FREQ commands received
static uint32_t set_com_freq_khz = 0;      // STLINK-V3: frequency of the last SET_COM_FREQ
static char handle_tag;                    // its address is the libusb_device_handle


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Discard the log messages of the library.
  * @param  user    Unused
  * @param  level   Unused
  * @param  tag     Unused
  * @param  message Unused
  * @retval None
  */
static void discard_log(void *user, int32_t level, const char *tag, const char *message) {
    (void)user;
    (void)level;
    (void)tag;
    (void)message;
}

int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout);

/**
  * @brief  Mock of libusb_bulk_transfer(): the ST-LINK side of the commands.
  * @param  handle      The handle
  * @param  endpoint    The endpoint
  * @param  data        Command or data to send, or buffer of the reply
  * @param  length      Length of @p data
  * @param  transferred Receives the number of bytes transferred
  * @param  timeout     Timeout in ms
  * @retval 0, LIBUSB_ERROR_IO for a read without pending reply or a failing trace transfer
  * @note   Mass storage framing: a command block (CBW, "USBC") announces the
  *         length and direction of the data; data to the device is accepted;
  *         the reply (if any) is followed by the status block (CSW, "USBS").
  *         Without the framing a command is answered by its reply only: the
  *         status STLINK_DEBUG_ERR_OK and 0, for GET_TRACE_NB trace_len, for
  *         GET_COM_FREQ the frequencies of com_freqs. The reply has the
  *         requested length (2 bytes without the framing, 52 bytes for
  *         GET_COM_FREQ) unless reply_len_override is set.
  */
int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout) {
    (void)handle;
    (void)timeout;
    *transferred = 0;

    if(endpoint == EP_TRACE) {
        if(trace_error) { return (LIBUSB_ERROR_IO); }

        for(int32_t i = 0; i < length; i++) { data[i] = (unsigned char)(0xa0 + i); }

        *transferred = length;
        return (0);
    }

    if(endpoint == EP_REP) {
        if(phase == PHASE_REPLY) {
            int32_t n = (reply_len < length) ? reply_len : length;
            memcpy(data, reply, (size_t)n);
            *transferred = n;
            phase = msc_framing ? PHASE_CSW : PHASE_IDLE;
            return (0);
        }

        if(phase == PHASE_CSW && length >= CSW_LEN) {
            memset(data, 0, CSW_LEN);
            stlink_buf_write_u32(data, csw_signature);
            data[12] = csw_status;
            *transferred = csw_len;
            phase = PHASE_IDLE;
            csw_reads++;
            return (0);
        }

        return (LIBUSB_ERROR_IO);
    }

    // OUT: a command, or data of a write command
    *transferred = length;

    if(msc_framing && length == STLINK_SG_SIZE && memcmp(data, "USBC", 4) == 0) {
        uint32_t data_len = (uint32_t)data[8] | ((uint32_t)data[9] << 8) |
                            ((uint32_t)data[10] << 16) | ((uint32_t)data[11] << 24);
        commands++;
        reply_len = (reply_len_override >= 0) ? reply_len_override : (int32_t)data_len;
        reply_len_override = -1;
        memset(reply, 0x5a, sizeof(reply));
        phase = ((data[12] & 0x80) != 0 && data_len != 0) ? PHASE_REPLY : PHASE_CSW;
        return (0);
    }

    if(msc_framing) { // data of a write command, followed by the status block
        phase = PHASE_CSW;
        return (0);
    }

    commands++;
    memset(reply, 0, sizeof(reply));
    reply_len = 2;

    if(data[0] == STLINK_DEBUG_COMMAND && data[1] == STLINK_DEBUG_APIV2_GET_TRACE_NB) {
        reply[0] = (unsigned char)(trace_len & 0xff);
        reply[1] = (unsigned char)((trace_len >> 8) & 0xff);
    } else if(data[0] == STLINK_DEBUG_COMMAND && data[1] == STLINK_DEBUG_APIV3_GET_COM_FREQ) {
        reply[0] = STLINK_DEBUG_ERR_OK;
        reply[8] = com_freq_count;

        for(uint32_t i = 0; i < COM_FREQ_MAX; i++) { stlink_buf_write_u32(&reply[12 + 4 * i], com_freqs[i]); }

        reply_len = COM_FREQ_REPLY;
    } else {
        if(data[0] == STLINK_DEBUG_COMMAND && data[1] == STLINK_DEBUG_APIV3_SET_COM_FREQ) {
            set_com_freq_cmds++;
            set_com_freq_khz = stlink_buf_read_u32(data, 4);
        }

        reply[0] = STLINK_DEBUG_ERR_OK; // status of the command
    }

    if(reply_len_override >= 0) {
        reply_len = reply_len_override;
        reply_len_override = -1;
    }

    phase = PHASE_REPLY;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Prepare the mock and the error category for a check.
  * @param  sl The handle
  * @retval None
  */
static void setup(stlink_t *sl) {
    phase = PHASE_IDLE;
    reply_len_override = -1;
    commands = 0;
    csw_reads = 0;
    trace_len = 0;
    trace_error = false;
    com_freq_count = 0;
    memset(com_freqs, 0, sizeof(com_freqs));
    set_com_freq_cmds = 0;
    set_com_freq_khz = 0;
    csw_len = CSW_LEN;
    csw_signature = 0x53425355;
    csw_status = 0;
    stlink_clear_error(sl);
}

/**
  * @brief  Private Helper Function
  *         Mass storage framing of the ST-LINK/V1.
  * @param  sl  The handle
  * @param  slu Its backend data
  * @retval None
  */
static void check_msc_framing(stlink_t *sl, struct stlink_libusb *slu) {
    unsigned char cmd[STLINK_SG_SIZE];

    msc_framing = true;
    slu->protocol = 1;
    slu->cmd_len = STLINK_SG_SIZE;
    sl->version.stlink_v = 1;
    sl->version.jtag_api = STLINK_JTAG_API_V1;

    // GET_VERSION: reply of 6 bytes, then the status block
    setup(sl);
    CHECK(_stlink_usb_version(sl) == 0);
    CHECK(commands == 1 && csw_reads == 1 && phase == PHASE_IDLE);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    // reply of wrong length: the call fails, the status block is read nevertheless
    setup(sl);
    reply_len_override = 4;
    CHECK(_stlink_usb_version(sl) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
    CHECK(commands == 1 && csw_reads == 1 && phase == PHASE_IDLE);

    // memory read: the length of the reply is the length of the data
    setup(sl);
    CHECK(_stlink_usb_read_mem32(sl, 0x20000000, 64) == 0);
    CHECK(sl->q_len == 64);
    CHECK(csw_reads == 1 && stlink_last_error(sl) == STLINK_ERR_NONE);

    // command without reply: the length of the sent data
    setup(sl);
    memset(cmd, 0, sizeof(cmd));
    memcpy(cmd, "USBC", 4);
    CHECK(send_recv(slu, 1, cmd, sizeof(cmd), NULL, 0, CMD_CHECK_NO, "TEST") == (ssize_t)sizeof(cmd));
    CHECK(csw_reads == 1);

    // write: command block, data, status block
    setup(sl);
    CHECK(_stlink_usb_write_mem32(sl, 0x20000000, 8) == 0);
    CHECK(csw_reads == 1 && phase == PHASE_IDLE);

    // status block of wrong length or with a wrong signature
    setup(sl);
    csw_len = CSW_LEN - 1;
    CHECK(_stlink_usb_version(sl) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT && csw_reads == 1);
    setup(sl);
    csw_signature = 0x43425355; // "USBC"
    CHECK(_stlink_usb_version(sl) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);

    // status "command failed" fails the call, another status is only logged (as stlink_q())
    setup(sl);
    csw_status = 1;
    CHECK(_stlink_usb_version(sl) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET);
    setup(sl);
    csw_status = 1;
    CHECK(_stlink_usb_write_mem32(sl, 0x20000000, 8) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TARGET);
    setup(sl);
    csw_status = 2;
    CHECK(_stlink_usb_version(sl) == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    msc_framing = false;
    slu->protocol = 0;
    slu->cmd_len = STLINK_CMD_SIZE;
}

/**
  * @brief  Private Helper Function
  *         Error categories of the trace read and of INIT_AP (ST-LINK/V2).
  * @param  sl The handle
  * @retval None
  */
static void check_trace_and_init_ap(stlink_t *sl) {
    uint8_t buf[16];

    sl->version.stlink_v = 2;
    sl->version.jtag_api = STLINK_JTAG_API_V2;
    sl->version.flags = STLINK_F_HAS_TRACE;

    // 8 bytes waiting
    setup(sl);
    trace_len = 8;
    memset(buf, 0, sizeof(buf));
    CHECK(_stlink_usb_read_trace(sl, buf, sizeof(buf)) == 8);
    CHECK(buf[0] == 0xa0 && buf[7] == 0xa7 && buf[8] == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    // reply of wrong length
    setup(sl);
    reply_len_override = 1;
    CHECK(_stlink_usb_read_trace(sl, buf, sizeof(buf)) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);

    // more data waiting than fits into the buffer
    setup(sl);
    trace_len = sizeof(buf) + 1;
    CHECK(_stlink_usb_read_trace(sl, buf, sizeof(buf)) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);

    // transfer of the trace data fails
    setup(sl);
    trace_len = 4;
    trace_error = true;
    CHECK(_stlink_usb_read_trace(sl, buf, sizeof(buf)) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);

    // INIT_AP on firmware without STLINK_F_HAS_AP_INIT: no command is sent
    setup(sl);
    CHECK(_stlink_usb_init_ap(sl, 1) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED && commands == 0);

    setup(sl);
    sl->version.flags |= STLINK_F_HAS_AP_INIT;
    CHECK(_stlink_usb_init_ap(sl, 1) == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE && commands == 1);
}

/**
  * @brief  Private Helper Function
  *         SWD frequency of the STLINK-V3: one of the frequencies the adapter reports.
  * @param  sl The handle
  * @retval None
  * @note   For an adapter that reports no frequency the entry before the list
  *         was taken (index -1) and sent with SET_COM_FREQ.
  */
static void check_v3_swd_freq(stlink_t *sl) {
    sl->version.stlink_v = 3;
    sl->version.jtag_api = STLINK_JTAG_API_V3;
    sl->version.flags = STLINK_F_HAS_SWD_SET_FREQ;

    // the requested frequency is one of the reported ones
    setup(sl);
    com_freq_count = 4;
    com_freqs[0] = 8000; com_freqs[1] = 4000; com_freqs[2] = 1000; com_freqs[3] = 200;
    CHECK(_stlink_usb_set_swdclk(sl, 1000) == 0);
    CHECK(commands == 2 && set_com_freq_cmds == 1 && set_com_freq_khz == 1000);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    // the default (1000 kHz) is not reported: the closest frequency is set
    setup(sl);
    com_freq_count = 2;
    com_freqs[0] = 8000; com_freqs[1] = 1800;
    CHECK(_stlink_usb_set_swdclk(sl, 0) == 0);
    CHECK(commands == 2 && set_com_freq_cmds == 1 && set_com_freq_khz == 1800);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);

    // no frequency reported: the call fails, no frequency is set
    setup(sl);
    CHECK(_stlink_usb_set_swdclk(sl, 1000) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    CHECK(commands == 1 && set_com_freq_cmds == 0);

    // a count, but only unused entries (0)
    setup(sl);
    com_freq_count = 3;
    CHECK(_stlink_usb_set_swdclk(sl, 0) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
    CHECK(commands == 1 && set_com_freq_cmds == 0);
}

/**
  * @brief  Run the checks.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    static struct stlink_libusb slu;
    stlink_t *sl = calloc(1, sizeof(stlink_t));

    if(sl == NULL) { fprintf(stderr, "out of memory\n"); return (1); }

    stlink_log_set_level(STLINK_LOG_ERROR);
    stlink_log_set_handler(discard_log, NULL);

    slu.usb_handle = (libusb_device_handle *)&handle_tag;
    slu.ep_req = EP_REQ;
    slu.ep_rep = EP_REP;
    slu.ep_trace = EP_TRACE;
    slu.protocol = 0;
    slu.cmd_len = STLINK_CMD_SIZE;
    sl->backend_data = &slu; // only the functions of the libusb backend are called

    check_msc_framing(sl, &slu);
    check_trace_and_init_ap(sl);
    check_v3_swd_freq(sl);

    free(sl);

    if(failures != 0) {
        fprintf(stderr, "test-usb-transport: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-usb-transport: all checks passed\n");
    return (0);
}
