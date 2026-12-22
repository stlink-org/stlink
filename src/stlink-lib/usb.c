/**
  ******************************************************************************
  * @file             usb.c
  * @brief            USB commands & interaction with ST-LINK devices
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "usb.h"

#include <stlink_threads.h>

#include "logging.h"
#include "read_write.h"
#include "stlink_error_internal.h"
#include "stlink_hw.h"


static inline uint32_t le_to_h_u32(const uint8_t* buf) {
    return ((uint32_t) ((uint32_t) buf[0] | (uint32_t) buf[1] << 8 | (uint32_t) buf[2] << 16 | (uint32_t) buf[3] << 24));
}

static int32_t _stlink_match_speed_map(const uint32_t *map, uint32_t map_size, uint32_t khz) {
    uint32_t i;
    int32_t speed_index = -1;
    int32_t speed_diff = INT_MAX;
    int32_t last_valid_speed = -1;
    bool match = true;

    for(i = 0; i < map_size; i++) {
        if(!map[i]) { continue; }

        last_valid_speed = i;

        if(khz == map[i]) {
            speed_index = i;
            break;
        } else {
            int32_t current_diff = khz - map[i];
            // get abs value for comparison
            current_diff = (current_diff > 0) ? current_diff : -current_diff;

            if(current_diff < speed_diff) {
                speed_diff = current_diff;
                speed_index = i;
            }
        }
    }

    if(speed_index == -1) {
        // This will only be here if we cannot match the slow speed.
        // Use the slowest speed we support.
        speed_index = last_valid_speed;
        match = false;
    } else if(i == map_size) {
        match = false;
    }

    if(speed_index == -1) { return (-1); } // the map holds no frequency at all

    if(!match) {
        ILOG("Unable to match requested speed %d kHz, using %d kHz\n", khz, map[speed_index]);
    }

    return (speed_index);
}

void _stlink_usb_close(stlink_t* sl) {
    if(!sl) { return; }

    struct stlink_libusb * const handle = sl->backend_data;

    // maybe we couldn't even get the usb device?
    if(handle != NULL) {
        if(handle->usb_handle != NULL) { libusb_close(handle->usb_handle); }
        libusb_exit(handle->libusb_ctx);
        free(handle);
    }
}

/* Check mode of send_recv_record() for the status of a memory access, in addition to
 * the CMD_CHECK_* modes of stlink.h: the status is checked as with CMD_CHECK_STATUS,
 * but a WAIT status is neither logged nor recorded, send_recv_record() returns
 * SEND_RECV_WAIT instead, so that the caller can repeat the memory access. */
#define CMD_CHECK_STATUS_WAIT 4
#define SEND_RECV_WAIT        (-2)

/* Status block (CSW) of the mass storage framing (ST-LINK/V1): length, signature
 * 'U' 'S' 'B' 'S' and the status "command failed", the values checked by
 * get_usb_mass_storage_status() and stlink_q() of the legacy backend (sg_legacy.c). */
#define STLINK_SG_CSW_LEN       13
#define STLINK_SG_CSW_SIGNATURE 0x53425355
#define STLINK_SG_CSW_FAILED    1

/* A command or memory access answered with a WAIT status is repeated at most this
 * number of times, after 1, 2, 4, ... ms: as in OpenOCD (MAX_WAIT_RETRIES and
 * stlink_cmd_allow_retry() in src/jtag/drivers/stlink_usb.c, commit 9fce8a21c). */
#define STLINK_USB_WAIT_RETRIES 8

/**
  * @brief  Private Helper Function
  *         Send a command to the ST-LINK and receive the reply, record the
  *         category of a failure on the device handle.
  * @param  sl          Pointer to the stlink context that records the category
  *                     of a failure (see stlink_last_error()), NULL to record
  *                     nothing
  * @param  handle      Private data of the libusb backend (stlink_t::backend_data)
  * @param  terminate   With the mass storage framing (ST-LINK/V1): read the
  *                     status block after the transfer
  * @param  txbuf       Command or data to send
  * @param  txsize      Number of bytes to send
  * @param  rxbuf       Receives the reply, may point to the same area as @p txbuf
  * @param  rxsize      Number of bytes of the reply, 0 for none
  * @param  check_error CMD_CHECK_NO, CMD_CHECK_REP_LEN, CMD_CHECK_STATUS,
  *                     CMD_CHECK_RETRY (status check, retry on a wait error up
  *                     to STLINK_USB_WAIT_RETRIES times) or
  *                     CMD_CHECK_STATUS_WAIT (status check, a wait error is
  *                     returned to the caller)
  * @param  cmd         Name of the command for the log
  * @retval the number of bytes of the reply (of the sent data if no reply is
  *         expected), -1 on failure, SEND_RECV_WAIT for a wait error with
  *         CMD_CHECK_STATUS_WAIT
  * @note   With the mass storage framing (ST-LINK/V1) the status block is read
  *         after the reply into a buffer and a length of its own, as in
  *         stlink_q() of the legacy backend (sg_legacy.c): it used to overwrite
  *         the length of the reply, so a reply of wrong length was recorded as
  *         STLINK_ERR_TRANSPORT, but the call returned 13 (the length of the
  *         status block) as success. The status block is also read after a
  *         reply of wrong length, which keeps the transfers in sequence.
  * @note   The status block is checked as by stlink_q() of the legacy backend:
  *         a wrong length or signature is recorded as STLINK_ERR_TRANSPORT,
  *         the status 1 (command failed) as STLINK_ERR_TARGET and fails the
  *         call, another status other than 0 is only logged. The tag is not
  *         compared, as stlink_q() only logs a mismatch.
  * @note   send_recv() keeps its exported signature, which has no device
  *         handle, and calls this function with NULL. The commands of the
  *         libusb backend call it with their handle, so a failure is recorded
  *         at its single source: a failed USB transfer and a reply of
  *         wrong length as STLINK_ERR_TRANSPORT, an error status in the reply
  *         as STLINK_ERR_TARGET, except STLINK_DEBUG_ERR_UNKNOWN_CMD (command
  *         not supported by the firmware) and STLINK_DEBUG_ERR_BAD_AP (access
  *         port number above the limit of the firmware) as
  *         STLINK_ERR_UNSUPPORTED. This also covers the status of memory
  *         accesses (get_last_rw_status()).
  * @note   STLINK_DEBUG_ERR_BAD_AP as in OpenOCD (commit 5c55fbb06 "stlink:
  *         handle error bad-AP"): the firmware rejects an access port number
  *         above its limit with this status. The limit depends on the firmware
  *         version (OpenOCD documentation: 3 with V2J29, 8 with V2J32).
  */
static ssize_t send_recv_record(stlink_t *sl, struct stlink_libusb* handle, int32_t terminate,
                                unsigned char* txbuf, uint32_t txsize, unsigned char* rxbuf,
                                uint32_t rxsize, int32_t check_error, const char *cmd) {
    // Note: txbuf and rxbuf can point to the same area
    int32_t res, t, retry = 0;

    while (1) {
        res = 0;
        t = libusb_bulk_transfer(handle->usb_handle, handle->ep_req, txbuf, (int32_t) txsize, &res, 3000);

        if(t) {
            ELOG("%s send request failed: %s\n", cmd, libusb_error_name(t));
            stlink_set_error(sl, STLINK_ERR_TRANSPORT);
            return (-1);
        } else if((size_t) res != txsize) {
            ELOG("%s send request wrote %u bytes, instead of %u\n", cmd, (uint32_t) res, (uint32_t) txsize);
        }

        if(rxsize != 0) {
            t = libusb_bulk_transfer(handle->usb_handle, handle->ep_rep, rxbuf, (int32_t) rxsize, &res, 3000);

            if(t) {
                ELOG("%s read reply failed: %s\n", cmd, libusb_error_name(t));
                stlink_set_error(sl, STLINK_ERR_TRANSPORT);
                return (-1);
            }

            /* Checking the command execution status stored in the first byte of the response */
            if(handle->protocol != 1 && check_error >= CMD_CHECK_STATUS &&
                        rxbuf[0] != STLINK_DEBUG_ERR_OK) {
                switch(rxbuf[0]) {
                case STLINK_DEBUG_ERR_AP_WAIT:
                case STLINK_DEBUG_ERR_DP_WAIT:
                    if(check_error == CMD_CHECK_RETRY && retry < STLINK_USB_WAIT_RETRIES) {
                        uint32_t delay_us = (1 << retry) * 1000;
                        DLOG("%s wait error (0x%02X), delaying %u us and retry\n", cmd, rxbuf[0], delay_us);
                        usleep(delay_us);
                        retry++;
                        continue;
                    }
                    if(check_error == CMD_CHECK_STATUS_WAIT) { return (SEND_RECV_WAIT); }
                    DLOG("%s wait error (0x%02X)\n", cmd, rxbuf[0]);
                    break;
                case STLINK_DEBUG_ERR_FAULT: DLOG("%s response fault\n", cmd); break;
                case STLINK_DEBUG_ERR_AP_FAULT: DLOG("%s access port fault\n", cmd); break;
                case STLINK_DEBUG_ERR_DP_FAULT: DLOG("%s debug port fault\n", cmd); break;
                case STLINK_DEBUG_ERR_AP_ERROR: DLOG("%s access port error\n", cmd); break;
                case STLINK_DEBUG_ERR_DP_ERROR: DLOG("%s debug port error\n", cmd); break;
                case STLINK_DEBUG_ERR_WRITE_VERIFY:  DLOG("%s verification error\n", cmd); break;
                case STLINK_DEBUG_ERR_WRITE:  DLOG("%s write error\n", cmd); break;
                case STLINK_DEBUG_ERR_GET_IDCODE: DLOG("%s no target answered (IDCODE read failed)\n", cmd); break;
                case STLINK_DEBUG_ERR_JTAG_NOT_ACTIVE: DLOG("%s needs JTAG mode\n", cmd); break;
                case STLINK_DEBUG_ERR_BAD_AP:
                    DLOG("%s access port number not supported by the probe firmware\n", cmd);
                    break;
                case STLINK_DEBUG_ERR_UNKNOWN_CMD: DLOG("%s not supported by the probe firmware\n", cmd); break;
                default: DLOG("%s error (0x%02X)\n", cmd, rxbuf[0]); break;
                }

                stlink_set_error(sl, (rxbuf[0] == STLINK_DEBUG_ERR_UNKNOWN_CMD ||
                                      rxbuf[0] == STLINK_DEBUG_ERR_BAD_AP) ? STLINK_ERR_UNSUPPORTED
                                                                           : STLINK_ERR_TARGET);
                return (-1);
            }

            if(check_error == CMD_CHECK_REP_LEN && res != (int32_t) rxsize) {
                ELOG("%s wrong reply length\n", cmd);
                stlink_set_error(sl, STLINK_ERR_TRANSPORT);
                res = -1;
            }
        }

        if((handle->protocol == 1) && terminate) {
            // read the SG reply, keep the length of the reply in res
            unsigned char sg_buf[STLINK_SG_CSW_LEN];
            int32_t sg_len = 0;
            t = libusb_bulk_transfer(handle->usb_handle, handle->ep_rep, sg_buf, STLINK_SG_CSW_LEN, &sg_len, 3000);

            if(t) {
                ELOG("%s read storage failed: %s\n", cmd, libusb_error_name(t));
                stlink_set_error(sl, STLINK_ERR_TRANSPORT);
                return (-1);
            }

            // The STLink doesn't seem to evaluate the sequence number.
            handle->sg_transfer_idx++;

            // status block checked as in get_usb_mass_storage_status() and stlink_q() (sg_legacy.c)
            if(sg_len != STLINK_SG_CSW_LEN || stlink_buf_read_u32(sg_buf, 0) != STLINK_SG_CSW_SIGNATURE) {
                ELOG("%s invalid status block (%d bytes, signature %#x)\n", cmd, sg_len,
                     (sg_len >= 4) ? stlink_buf_read_u32(sg_buf, 0) : 0);
                stlink_set_error(sl, STLINK_ERR_TRANSPORT);
                return (-1);
            }

            if(sg_buf[12] != 0) { WLOG("%s status not passed: %02x\n", cmd, sg_buf[12]); }

            if(sg_buf[12] == STLINK_SG_CSW_FAILED) {
                stlink_set_error(sl, STLINK_ERR_TARGET);
                return (-1);
            }
        }

        return (res);
    }
}

/**
  * @brief  Send a command to the ST-LINK and receive the reply (transport of
  *         the libusb backend).
  * @param  handle      Private data of the libusb backend (stlink_t::backend_data)
  * @param  terminate   With the mass storage framing (ST-LINK/V1): read the
  *                     status block after the transfer
  * @param  txbuf       Command or data to send
  * @param  txsize      Number of bytes to send
  * @param  rxbuf       Receives the reply, may point to the same area as @p txbuf
  * @param  rxsize      Number of bytes of the reply, 0 for none
  * @param  check_error CMD_CHECK_NO, CMD_CHECK_REP_LEN, CMD_CHECK_STATUS or
  *                     CMD_CHECK_RETRY
  * @param  cmd         Name of the command for the log
  * @retval the number of bytes of the last USB transfer, -1 on failure
  * @note   Kept with its signature of v1.9.0 for binary compatibility. It has
  *         no device handle and therefore records no error category; the
  *         library itself uses send_recv_record().
  */
ssize_t send_recv(struct stlink_libusb* handle, int32_t terminate, unsigned char* txbuf, uint32_t txsize,
                    unsigned char* rxbuf, uint32_t rxsize, int32_t check_error, const char *cmd) {
    return (send_recv_record(NULL, handle, terminate, txbuf, txsize, rxbuf, rxsize, check_error, cmd));
}

/**
  * @brief  Send a command or data without a reply.
  * @param  sl        Pointer to the stlink context, records the category of a failure
  * @param  terminate With the mass storage framing (ST-LINK/V1): read the
  *                   status block after the transfer
  * @param  txbuf     Command or data to send
  * @param  txsize    Number of bytes to send
  * @param  cmd       Name of the command for the log
  * @retval the result of send_recv_record(): -1 on failure
  * @note   Takes the device handle instead of the backend data, so that a
  *         failed transfer is recorded on it (see stlink_last_error()).
  */
static inline int32_t send_only(stlink_t *sl, int32_t terminate, unsigned char* txbuf,
                                uint32_t txsize, const char *cmd) {
    return ((int32_t) send_recv_record(sl, sl->backend_data, terminate, txbuf, txsize, NULL, 0,
                                       CMD_CHECK_NO, cmd));
}


static int32_t fill_command(stlink_t * sl, enum SCSI_Generic_Direction dir, uint32_t len) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd = sl->c_buf;
    int32_t i = 0;
    memset(cmd, 0, sizeof(sl->c_buf));

    if(slu->protocol == 1) {
        cmd[i++] = 'U';
        cmd[i++] = 'S';
        cmd[i++] = 'B';
        cmd[i++] = 'C';
        stlink_buf_write_u32(&cmd[i], slu->sg_transfer_idx);
        stlink_buf_write_u32(&cmd[i + 4], len);
        i += 8;
        cmd[i++] = (dir == SG_DXFER_FROM_DEV) ? 0x80 : 0;
        cmd[i++] = 0;   // logical unit
        cmd[i++] = 0xa; // command length
    }
    return (i);
}

/*
 * MEM-AP CSW for a memory access at 'addr': secure transfers are required for the TrustZone
 * secure aliases (code 0x0c000000-0x0fffffff, SRAM 0x30000000-0x3fffffff, peripherals
 * 0x50000000-0x5fffffff), once enabled by stlink_flash_secure_enable().
 * 0 lets the ST-LINK firmware use its default CSW (non-secure).
 */
static uint32_t mem_ap_csw(stlink_t *sl, uint32_t addr) {
    if(sl->secure_csw == 0) { return (0); }

    if((addr & 0xfc000000) == 0x0c000000 ||
       (addr & 0xf0000000) == 0x30000000 ||
       (addr & 0xf0000000) == 0x50000000) {
        return (sl->secure_csw);
    }

    return (0);
}

/* Memory R/W commands: the AP selector is followed by CSW[31:8] (from V2J32 / V3J2) */
static void fill_mem_ap_csw(stlink_t *sl, unsigned char *cmd, uint32_t addr) {
    uint32_t csw = mem_ap_csw(sl, addr) >> 8;

    cmd[0] = (unsigned char) (csw & 0xff);
    cmd[1] = (unsigned char) ((csw >> 8) & 0xff);
    cmd[2] = (unsigned char) ((csw >> 16) & 0xff);
}

/**
  * @brief  Read the version reply of the ST-LINK into stlink_t::q_buf
  *         (libusb backend, stlink_backend_t::version).
  * @param  sl Pointer to the stlink context; stlink_version_t::stlink_v selects
  *            the command (3: STLINK_GET_VERSION_APIV3, 12 bytes)
  * @retval 0 on success, -1 on a transport error or a reply of wrong length
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_version(stlink_t *sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    uint32_t rep_len;
    int32_t i;

    if(sl->version.stlink_v == 3) {
        // STLINK-V3 version is determined by another command
        rep_len = 12;
        i = fill_command(sl, SG_DXFER_FROM_DEV, 16);
        cmd[i++] = STLINK_GET_VERSION_APIV3;
    } else {
        rep_len = 6;
        i = fill_command(sl, SG_DXFER_FROM_DEV, 6);
        cmd[i++] = STLINK_GET_VERSION;
    }

    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_REP_LEN, "GET_VERSION");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Read the target voltage measured by the ST-LINK (libusb backend,
  *         stlink_backend_t::target_voltage).
  * @param  sl Pointer to the stlink context
  * @retval the voltage in mV, 0 for an invalid reading, -1 on a transport error
  *         or a reply of wrong length
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_target_voltage(stlink_t *sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const rdata = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    uint32_t rep_len = 8;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);
    uint32_t factor, reading;
    int32_t voltage;

    cmd[i++] = STLINK_GET_TARGET_VOLTAGE;

    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, rep_len, CMD_CHECK_REP_LEN, "GET_TARGET_VOLTAGE");

    if(size < 0) {
        return (-1);
    }

    // decoded unsigned: a byte promoted to int and shifted into the sign bit is undefined
    factor = stlink_buf_read_u32(rdata, 0);
    reading = stlink_buf_read_u32(rdata, 4);
    DLOG("target voltage factor=%08x reading=%08x\n", factor, reading);
    if(factor != 0 && reading != 0) {
        voltage = 2400 * reading / factor;
    } else {
        DLOG("voltage reading failed at device side, bad STLink chip?\n");
        voltage = 0;
    }

    return (voltage);
}

/**
  * @brief  Read a 32 bit word of target memory or a debug register (libusb
  *         backend, stlink_backend_t::read_debug32).
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address, word aligned
  * @param  data Receives the value, unchanged on error
  * @retval 0 on success, -1 on error
  * @note   On access port 1 and for secure addresses the word is read with
  *         _stlink_usb_read_mem32(), which checks the status of the access.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const rdata = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    const int32_t rep_len = 8;

    // On targets that live on a non-default AP (e.g. STM32H5 on AP1) the native
    // READDEBUGREG path does not honour the selected AP. The debug registers are
    // memory-mapped in the PPB, so route the access through the MEM-AP instead.
    // The same applies to secure transfers, as READDEBUGREG does not take a CSW.
    if (sl->ap || mem_ap_csw(sl, addr)) {
        if (_stlink_usb_read_mem32(sl, addr, 4) != 0) { return (-1); }
        *data = stlink_buf_read_u32(sl->q_buf, 0);
        return (0);
    }

    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);
    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_READDEBUGREG;
    stlink_buf_write_u32(&cmd[i], addr);
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, rep_len, CMD_CHECK_RETRY, "READDEBUGREG");

    if(size < 0) {
        return (-1);
    }

    *data = stlink_buf_read_u32(rdata, 4);

    return (0);
}

/**
  * @brief  Write a 32 bit word of target memory or a debug register (libusb
  *         backend, stlink_backend_t::write_debug32).
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address, word aligned
  * @param  data Value to write
  * @retval 0 on success, -1 on error
  * @note   On access port 1 and for secure addresses the word is written with
  *         _stlink_usb_write_mem32(), which checks the status of the access.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const rdata = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    const int32_t rep_len = 2;

    // See _stlink_usb_read_debug32: route via the MEM-AP when not on AP0
    // or when a secure transfer is required.
    if (sl->ap || mem_ap_csw(sl, addr)) {
        stlink_buf_write_u32(sl->q_buf, data);
        return (_stlink_usb_write_mem32(sl, addr, 4));
    }

    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);
    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_WRITEDEBUGREG;
    stlink_buf_write_u32(&cmd[i], addr);
    stlink_buf_write_u32(&cmd[i + 4], data);
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, rep_len, CMD_CHECK_RETRY, "WRITEDEBUGREG");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Private Helper Function
  *         Query the status of the last memory read or write command.
  * @param  sl          Pointer to the stlink context
  * @param  rdata       Receives the reply of the ST-LINK, at least 12 bytes
  * @param  check_error CMD_CHECK_STATUS, or CMD_CHECK_STATUS_WAIT to get a WAIT
  *                     status returned as SEND_RECV_WAIT
  * @retval 0 if the access succeeded or the ST-LINK has no status command
  *         (debug API V1), -1 if the access failed on the target or on a
  *         transport error, SEND_RECV_WAIT for a WAIT status of the debug or
  *         access port with CMD_CHECK_STATUS_WAIT
  * @note   The reply buffer is a parameter, so that a read command can query
  *         its status without overwriting the data it has placed in
  *         stlink_t::q_buf. GETLASTRWSTATUS2 is used where the firmware has it
  *         (STLINK_F_HAS_GETLASTRWSTATUS2), GETLASTRWSTATUS otherwise. With
  *         the mass storage framing of the ST-LINK/V1 send_recv_record() does
  *         not evaluate the status byte, so only transport errors are reported.
  *         send_recv_record() records a failed access as STLINK_ERR_TARGET and
  *         a failed transfer as STLINK_ERR_TRANSPORT on @p sl (see
  *         stlink_last_error()); a WAIT status returned as SEND_RECV_WAIT is
  *         not recorded.
  */
static int32_t get_last_rw_status(stlink_t *sl, unsigned char *rdata, int32_t check_error) {
    if(sl->version.jtag_api == STLINK_JTAG_API_V1) { return (0); }

    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd  = sl->c_buf;
    int32_t i;
    ssize_t ret = 0;

    i = fill_command(sl, SG_DXFER_FROM_DEV, 12);
    cmd[i++] = STLINK_DEBUG_COMMAND;

    if(sl->version.flags & STLINK_F_HAS_GETLASTRWSTATUS2) {
        cmd[i++] = STLINK_DEBUG_APIV2_GETLASTRWSTATUS2;
        ret = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, 12, check_error, "GETLASTRWSTATUS2");
    } else {
        cmd[i++] = STLINK_DEBUG_APIV2_GETLASTRWSTATUS;
        ret = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, 2, check_error, "GETLASTRWSTATUS");
    }

    if(ret == SEND_RECV_WAIT) { return (SEND_RECV_WAIT); }

    return (ret < 0 ? -1 : 0);
}

/**
  * @brief  Query the status of the last memory read or write command.
  * @param  sl Pointer to the stlink context
  * @retval 0 if the access succeeded or the ST-LINK has no status command
  *         (debug API V1), -1 if the access failed on the target or on a
  *         transport error
  * @note   The reply is placed in stlink_t::q_buf. Use it after a write
  *         command only. A WAIT status is a failure here. The memory commands
  *         of the backend use mem_access_status() instead, which has a buffer
  *         of its own and repeats the access after a WAIT status.
  */
int32_t _stlink_usb_get_rw_status(stlink_t *sl) {
    return (get_last_rw_status(sl, sl->q_buf, CMD_CHECK_STATUS));
}

/**
  * @brief  Private Helper Function
  *         Query the status of the memory access just sent and decide whether
  *         to repeat it.
  * @param  sl    Pointer to the stlink context
  * @param  retry Number of repetitions of the access so far, 0 after the first
  *               attempt; incremented if the access is to be repeated
  * @retval 0 if the access succeeded, 1 if the access is to be repeated (the
  *         delay has passed), -1 if it failed
  * @note   The ST-LINK answers with STLINK_DEBUG_ERR_AP_WAIT or
  *         STLINK_DEBUG_ERR_DP_WAIT if the target answered an SWD transfer with
  *         WAIT several times in a row; the command was not completed. As in
  *         OpenOCD (stlink_usb_read_ap_mem(), stlink_usb_write_ap_mem(),
  *         commit 9fce8a21c) the whole memory command is then repeated, up to
  *         STLINK_USB_WAIT_RETRIES times, with a delay of 2^retry ms before
  *         each repetition (1 ms ... 128 ms, 255 ms in total). OpenOCD counts
  *         the repetitions per memory operation of the debugger, here they are
  *         counted per command, as the backend does not see the operation.
  * @note   A repeated WAIT is logged at debug level and not recorded; the WAIT
  *         after the last repetition is a failed access, logged and recorded
  *         as STLINK_ERR_TARGET by send_recv_record() like any other error
  *         status. The reply goes to a local buffer, so stlink_t::q_buf keeps
  *         the data of a write for the repetition.
  */
static int32_t mem_access_status(stlink_t *sl, uint32_t *retry) {
    unsigned char rw_status[12];
    int32_t check_error = (*retry < STLINK_USB_WAIT_RETRIES) ? CMD_CHECK_STATUS_WAIT : CMD_CHECK_STATUS;
    int32_t ret = get_last_rw_status(sl, rw_status, check_error);

    if(ret == SEND_RECV_WAIT) {
        uint32_t delay_us = (1U << *retry) * 1000U;

        DLOG("memory access wait error (0x%02X), delaying %u us and repeating it\n", rw_status[0], delay_us);
        usleep(delay_us);
        (*retry)++;
        return (1);
    }

    return (ret);
}

/**
  * @brief  Write a block from stlink_t::q_buf to target memory with 32 bit
  *         accesses (libusb backend, stlink_backend_t::write_mem32).
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address, word aligned
  * @param  len  Number of bytes, a multiple of 4
  * @retval 0 on success, -1 if the access failed on the target or on a
  *         transport error
  * @note   The status of the access is queried after the data has been sent.
  *         A WAIT status repeats the command and the data, see
  *         mem_access_status(); stlink_t::q_buf keeps the data.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_write_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    uint32_t retry = 0;
    int32_t i, ret;

    do {
        i = fill_command(sl, SG_DXFER_TO_DEV, len);
        cmd[i++] = STLINK_DEBUG_COMMAND;
        cmd[i++] = STLINK_DEBUG_WRITEMEM_32BIT;
        stlink_buf_write_u32(&cmd[i], addr);
        stlink_buf_write_u16(&cmd[i + 4], len);
        cmd[i + 6] = sl->ap; // access port selector (0 = AP0)
        fill_mem_ap_csw(sl, &cmd[i + 7], addr);
        ret = send_only(sl, 0, cmd, slu->cmd_len, "WRITEMEM_32BIT");

        if(ret == -1) { return (ret); }

        ret = send_only(sl, 1, data, len, "WRITEMEM_32BIT");

        if(ret == -1) { return (ret); }

        ret = mem_access_status(sl, &retry);
    } while(ret == 1);

    return (ret);
}

/**
  * @brief  Write a block from stlink_t::q_buf to target memory with 8 bit accesses.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes: at most 64, or 512 with STLINK_F_HAS_RW8_512BYTES
  * @retval 0 on success, -1 if @p len exceeds the limit, the access failed on
  *         the target or on a transport error
  * @note   Like _stlink_usb_write_mem32() the status of the access is queried
  *         after the data has been sent, so a bus or access port fault is
  *         reported instead of being ignored. This costs one USB round trip
  *         per call. A WAIT status repeats the command and the data, see
  *         mem_access_status(); stlink_t::q_buf keeps the data.
  * @note   A length above the limit is recorded as STLINK_ERR_PARAM, a failed
  *         transfer or access by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_write_mem8(stlink_t *sl, uint32_t addr, uint16_t len) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    uint32_t retry = 0;
    int32_t i, ret;

    if(len > ((sl->version.flags & STLINK_F_HAS_RW8_512BYTES) ? 512 : 64)) {
        ELOG("WRITEMEM_8BIT: bulk packet limits exceeded (data len %d byte)\n", len);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    do {
        i = fill_command(sl, SG_DXFER_TO_DEV, 0);
        cmd[i++] = STLINK_DEBUG_COMMAND;
        cmd[i++] = STLINK_DEBUG_WRITEMEM_8BIT;
        stlink_buf_write_u32(&cmd[i], addr);
        stlink_buf_write_u16(&cmd[i + 4], len);
        cmd[i + 6] = sl->ap; // access port selector (0 = AP0)
        fill_mem_ap_csw(sl, &cmd[i + 7], addr);
        ret = send_only(sl, 0, cmd, slu->cmd_len, "WRITEMEM_8BIT");

        if(ret == -1) { return (ret); }

        ret = send_only(sl, 1, data, len, "WRITEMEM_8BIT");

        if(ret == -1) { return (ret); }

        ret = mem_access_status(sl, &retry);
    } while(ret == 1);

    return (ret);
}

/**
  * @brief  Query the mode of the ST-LINK (libusb backend,
  *         stlink_backend_t::current_mode).
  * @param  sl Pointer to the stlink context
  * @retval the mode byte of the reply (STLINK_DEV_*_MODE), -1 on a transport
  *         error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_current_mode(stlink_t * sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd  = sl->c_buf;
    unsigned char* const data = sl->q_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_GET_CURRENT_MODE;
    size = send_recv_record(sl, slu, 1, cmd,  slu->cmd_len, data, rep_len, CMD_CHECK_NO, "GET_CURRENT_MODE");

    if(size < 0) {
        return (-1);
    }

    return (sl->q_buf[0]);
}

/**
  * @brief  Read the id of the debug port into stlink_t::core_id (libusb
  *         backend, stlink_backend_t::core_id).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_core_id(stlink_t * sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd  = sl->c_buf;
    unsigned char* const data = sl->q_buf;
    ssize_t size;
    int32_t offset, rep_len = sl->version.jtag_api == STLINK_JTAG_API_V1 ? 4 : 12;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;

    if(sl->version.jtag_api == STLINK_JTAG_API_V1) {
        cmd[i++] = STLINK_DEBUG_READCOREID;
        offset = 0;
    } else {
        cmd[i++] = STLINK_DEBUG_APIV2_READ_IDCODES;
        offset = 4;
    }

    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_STATUS, "READ_IDCODES");

    if(size < 0) {
        return (-1);
    }

    sl->core_id = stlink_buf_read_u32(data, offset);

    return (0);
}

int32_t _stlink_usb_status_v2(stlink_t *sl) {
    int32_t result;
    uint32_t status = 0;

    result = _stlink_usb_read_debug32(sl, STM32_REG_DHCSR, &status);
    DLOG("core status: %08X\n", status);

    if(result != 0) {
        sl->core_stat = TARGET_UNKNOWN;
    } else {
        if(status & STM32_REG_DHCSR_C_HALT) {
            sl->core_stat = TARGET_HALTED;
        } else if(status & STM32_REG_DHCSR_S_RESET_ST) {
            sl->core_stat = TARGET_RESET;
        } else {
            sl->core_stat = TARGET_RUNNING;
        }
    }

    return (result);
}

/**
  * @brief  Read the state of the core into stlink_t::core_stat (libusb
  *         backend, stlink_backend_t::status).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (stlink_t::core_stat is TARGET_UNKNOWN then)
  * @note   Debug API V2 and V3 read DHCSR with _stlink_usb_status_v2().
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_status(stlink_t * sl) {
    // Use _stlink_usb_status_v2() for STLINK_JTAG_API_V2 (and STLINK_JTAG_API_V3)
    if(sl->version.jtag_api != STLINK_JTAG_API_V1) { return (_stlink_usb_status_v2(sl)); }

    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_GETSTATUS;
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_NO, "GETSTATUS");

    if(size > 1) {
        if(sl->q_buf[0] == STLINK_CORE_RUNNING) {
            sl->core_stat = TARGET_RUNNING;
        } else if(sl->q_buf[0] == STLINK_CORE_HALTED) {
            sl->core_stat = TARGET_HALTED;
        } else {
            sl->core_stat = TARGET_UNKNOWN;
        }
    } else {
        sl->core_stat = TARGET_UNKNOWN;
    }

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Halt the core (libusb backend, stlink_backend_t::force_debug).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   Debug API V2 and V3 write DHCSR, API V1 sends STLINK_DEBUG_FORCEDEBUG.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_force_debug(stlink_t *sl) {
    struct stlink_libusb *slu = sl->backend_data;

    int32_t res;

    if(sl->version.jtag_api != STLINK_JTAG_API_V1) {
        res = _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT | STM32_REG_DHCSR_C_DEBUGEN);
        return (res);
    }

    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_FORCEDEBUG;
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "FORCEDEBUG");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Switch the ST-LINK to SWD debug mode (libusb backend,
  *         stlink_backend_t::enter_swd_mode).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   If no target answers (STLINK_DEBUG_ERR_GET_IDCODE), the wiring
  *         hint is logged.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_enter_swd_mode(stlink_t * sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    unsigned char* const data = sl->q_buf;
    const uint32_t rep_len = sl->version.jtag_api == STLINK_JTAG_API_V1 ? 0 : 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    // select correct API-Version for entering SWD mode: V1 API (0x20), V2 API (0x30) or V3 API (0x??)
    if(sl->version.jtag_api == STLINK_JTAG_API_V1) {
        cmd[i++] = STLINK_DEBUG_APIV1_ENTER;
    } else if(sl->version.jtag_api == STLINK_JTAG_API_V2) {
        cmd[i++] = STLINK_DEBUG_APIV2_ENTER;
    } else {
        // STLINK_JTAG_API_V3
        cmd[i++] = STLINK_DEBUG_APIV2_ENTER;
    }

    cmd[i++] = STLINK_DEBUG_ENTER_SWD;
    data[0] = 0; // status byte of the reply, checked below
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "ENTER_SWD");

    // the probe could not read the DP IDCODE: tell the user why entering SWD mode failed
    if(size < 0 && rep_len > 0 && data[0] == STLINK_DEBUG_ERR_GET_IDCODE) {
        ELOG("No target answered on SWD: check target power, the target voltage connection (VCC sense) "
             "and the SWDIO, SWCLK and GND wiring\n");
    }

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Select and initialise an access port (libusb backend,
  *         stlink_backend_t::init_ap).
  * @param  sl Pointer to the stlink context
  * @param  ap Number of the access port (MEM-AP)
  * @retval 0 on success, -1 on error or if the ST-LINK has no STLINK_F_HAS_AP_INIT
  * @note   Required for targets whose debug and memory access is not on the
  *         default AP0 (e.g. STM32H5 uses AP1).
  * @note   Without STLINK_F_HAS_AP_INIT STLINK_ERR_UNSUPPORTED is recorded, a
  *         failed transfer or an error status of the ST-LINK by
  *         send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_init_ap(stlink_t * sl, uint8_t ap) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd  = sl->c_buf;
    unsigned char* const data = sl->q_buf;
    ssize_t size;
    const uint32_t rep_len = 2;

    if(!(sl->version.flags & STLINK_F_HAS_AP_INIT)) {
        DLOG("ST-LINK firmware cannot initialise an access port\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_INIT_AP;
    cmd[i++] = ap;
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "INIT_AP");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Leave the DFU mode of the ST-LINK (libusb backend,
  *         stlink_backend_t::exit_dfu_mode).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on a transport error
  * @note   A failed transfer is recorded on @p sl by send_only() (see
  *         stlink_last_error()).
  */
int32_t _stlink_usb_exit_dfu_mode(stlink_t* sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, 0);

    cmd[i++] = STLINK_DFU_COMMAND;
    cmd[i++] = STLINK_DFU_EXIT;
    size = send_only(sl, 1, cmd, slu->cmd_len, "DFU_EXIT");

    return (size < 0 ? -1 : 0);
}


/**
  * @brief  Send the system reset command of the ST-LINK (libusb backend,
  *         stlink_backend_t::reset).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_reset(stlink_t * sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t i, rep_len = 2;

    // send reset command
    i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);
    cmd[i++] = STLINK_DEBUG_COMMAND;

    if(sl->version.jtag_api == STLINK_JTAG_API_V1) {
        cmd[i++] = STLINK_DEBUG_APIV1_RESETSYS;
    } else if(sl->version.jtag_api == STLINK_JTAG_API_V2){
        cmd[i++] = STLINK_DEBUG_APIV2_RESETSYS;
    } else {
        // STLINK_JTAG_API_V3;
        cmd[i++] = STLINK_DEBUG_APIV2_RESETSYS;
    }

    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "RESETSYS");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Drive the NRST pin (libusb backend, stlink_backend_t::jtag_reset).
  * @param  sl    Pointer to the stlink context
  * @param  value STLINK_DEBUG_APIV2_DRIVE_NRST_LOW or STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_jtag_reset(stlink_t * sl, int32_t value) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_DRIVE_NRST;
    cmd[i++] = value;
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "DRIVE_NRST");

    return (size < 0 ? -1 : 0);
}


/**
  * @brief  Execute a single instruction on the halted core (libusb backend,
  *         stlink_backend_t::step).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (of the last DHCSR write with debug API
  *         V2 and V3)
  * @note   Debug API V2 and V3 emulate the step command of API V1 by DHCSR
  *         writes.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_step(stlink_t* sl) {
    struct stlink_libusb * const slu = sl->backend_data;

    if(sl->version.jtag_api != STLINK_JTAG_API_V1) {
        // emulates the JTAG v1 API by using DHCSR
        _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT |
                                                        STM32_REG_DHCSR_C_MASKINTS | STM32_REG_DHCSR_C_DEBUGEN);
        _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_STEP |
                                                        STM32_REG_DHCSR_C_MASKINTS | STM32_REG_DHCSR_C_DEBUGEN);
        return _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT |
                                                               STM32_REG_DHCSR_C_DEBUGEN);
    }

    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_STEPCORE;
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "STEPCORE");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Resume execution of the core (libusb backend, stlink_backend_t::run).
  * @param  sl   Pointer to the stlink context
  * @param  type RUN_NORMAL, or RUN_FLASH_LOADER to keep interrupts masked
  *              (debug API V2 and V3)
  * @retval 0 on success, -1 on error
  * @note   Debug API V2 and V3 write DHCSR, API V1 sends STLINK_DEBUG_RUNCORE.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_run(stlink_t* sl, enum run_type type) {
    struct stlink_libusb * const slu = sl->backend_data;

    int32_t res;

    if(sl->version.jtag_api != STLINK_JTAG_API_V1) {
        res = _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_DEBUGEN |
                    ((type==RUN_FLASH_LOADER)?STM32_REG_DHCSR_C_MASKINTS:0));
        return (res);
    }


    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_RUNCORE;
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "RUNCORE");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Set the SWD clock frequency (libusb backend,
  *         stlink_backend_t::set_swdclk).
  * @param  sl       Pointer to the stlink context
  * @param  clk_freq Frequency in kHz, 0 selects the default (1800 kHz on
  *                  ST-LINK/V2, 1000 kHz on STLINK-V3)
  * @retval 0 on success, -1 on error, if the ST-LINK has no
  *         STLINK_F_HAS_SWD_SET_FREQ or if an STLINK-V3 reports no frequency
  * @note   Without STLINK_F_HAS_SWD_SET_FREQ and for an STLINK-V3 that reports
  *         no SWD frequency (no frequency is set then) STLINK_ERR_UNSUPPORTED
  *         is recorded (see stlink_last_error()). stlink_open_usb() sets the
  *         default frequency and ignores the result; it resets the category
  *         before it returns the handle.
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_set_swdclk(stlink_t* sl, int32_t clk_freq) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t rep_len = 2;
    int32_t i;

    if(!(sl->version.flags & STLINK_F_HAS_SWD_SET_FREQ)) {
        if(clk_freq) { WLOG("ST-Link firmware does not support frequency setup\n"); }
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    // the command set differs between ST-LINK/V2 and STLINK-V3
    if(sl->version.jtag_api != STLINK_JTAG_API_V3) {
        uint16_t clk_divisor;
        if(clk_freq) {
            const uint32_t map[] = {5, 15, 25, 50, 100, 125, 240, 480, 950, 1200, 1800, 4000};
            int32_t speed_index = _stlink_match_speed_map(map, STLINK_ARRAY_SIZE(map), clk_freq);
            switch (map[speed_index]) {
            case 5:   clk_divisor = STLINK_SWDCLK_5KHZ_DIVISOR; break;
            case 15:  clk_divisor = STLINK_SWDCLK_15KHZ_DIVISOR; break;
            case 25:  clk_divisor = STLINK_SWDCLK_25KHZ_DIVISOR; break;
            case 50:  clk_divisor = STLINK_SWDCLK_50KHZ_DIVISOR; break;
            case 100: clk_divisor = STLINK_SWDCLK_100KHZ_DIVISOR; break;
            case 125: clk_divisor = STLINK_SWDCLK_125KHZ_DIVISOR; break;
            case 240: clk_divisor = STLINK_SWDCLK_240KHZ_DIVISOR; break;
            case 480: clk_divisor = STLINK_SWDCLK_480KHZ_DIVISOR; break;
            case 950: clk_divisor = STLINK_SWDCLK_950KHZ_DIVISOR; break;
            case 1200: clk_divisor = STLINK_SWDCLK_1P2MHZ_DIVISOR; break;
            default:
            case 1800: clk_divisor = STLINK_SWDCLK_1P8MHZ_DIVISOR; break;
            case 4000: clk_divisor = STLINK_SWDCLK_4MHZ_DIVISOR; break;
            }
        } else { clk_divisor = STLINK_SWDCLK_1P8MHZ_DIVISOR; }

        i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

        cmd[i++] = STLINK_DEBUG_COMMAND;
        cmd[i++] = STLINK_DEBUG_APIV2_SWD_SET_FREQ;
        cmd[i++] = clk_divisor & 0xFF;
        cmd[i++] = (clk_divisor >> 8) & 0xFF;
        size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "SWD_SET_FREQ");

        return (size < 0 ? -1 : 0);

    } else {
        int32_t speed_index;
        uint32_t map[STLINK_V3_MAX_FREQ_NB];
        i = fill_command(sl, SG_DXFER_FROM_DEV, 16);

        cmd[i++] = STLINK_DEBUG_COMMAND;
        cmd[i++] = STLINK_DEBUG_APIV3_GET_COM_FREQ;
        cmd[i++] = 0; // SWD mode
        size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, 52, CMD_CHECK_STATUS, "GET_COM_FREQ");

        if(size < 0) { return (-1); }

        int32_t speeds_size = data[8];
        if(speeds_size > STLINK_V3_MAX_FREQ_NB) {
            speeds_size = STLINK_V3_MAX_FREQ_NB;
        }

        for(i = 0; i < speeds_size; i++) { map[i] = le_to_h_u32(&data[12 + 4 * i]); }

        // Set to zero all the next entries
        for(i = speeds_size; i < STLINK_V3_MAX_FREQ_NB; i++) { map[i] = 0; }

        if(!clk_freq) { clk_freq = 1000; } // set default frequency
        speed_index = _stlink_match_speed_map(map, STLINK_ARRAY_SIZE(map), clk_freq);

        if(speed_index < 0) {
            ELOG("GET_COM_FREQ: the ST-LINK reports no SWD frequency\n");
            stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
            return (-1);
        }

        i = fill_command(sl, SG_DXFER_FROM_DEV, 16);

        cmd[i++] = STLINK_DEBUG_COMMAND;
        cmd[i++] = STLINK_DEBUG_APIV3_SET_COM_FREQ;
        cmd[i++] = 0; // SWD mode
        cmd[i++] = 0;
        cmd[i++] = (uint8_t) ((map[speed_index] >> 0) & 0xFF);
        cmd[i++] = (uint8_t) ((map[speed_index] >> 8) & 0xFF);
        cmd[i++] = (uint8_t) ((map[speed_index] >> 16) & 0xFF);
        cmd[i++] = (uint8_t) ((map[speed_index] >> 24) & 0xFF);

        size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, 8, CMD_CHECK_STATUS, "SET_COM_FREQ");

        return (size < 0 ? -1 : 0);
    }
}

/**
  * @brief  Send the debug exit command to the ST-LINK (libusb backend,
  *         stlink_backend_t::exit_debug_mode).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on a transport error
  * @note   A failed transfer is recorded on @p sl by send_only() (see
  *         stlink_last_error()).
  */
int32_t _stlink_usb_exit_debug_mode(stlink_t *sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd = sl->c_buf;
    ssize_t size;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, 0);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_EXIT;

    size = send_only(sl, 1, cmd, slu->cmd_len, "DEBUG_EXIT");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Read a block of target memory into stlink_t::q_buf with 32 bit accesses.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address, word aligned
  * @param  len  Number of bytes, a multiple of 4
  * @retval 0 on success, -1 if the access failed on the target or on a
  *         transport error
  * @note   The ST-LINK sends the data even if the access failed on the target,
  *         so the status is queried after the data has been received. The
  *         reply of the status command goes to a local buffer, the data in
  *         stlink_t::q_buf stays untouched. This costs one USB round trip per
  *         block. _stlink_usb_read_debug32() reads through this function on
  *         access port 1 (STM32H5) and for secure addresses.
  * @note   A WAIT status repeats the read, see mem_access_status().
  */
int32_t _stlink_usb_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    uint32_t retry = 0;
    ssize_t size;
    int32_t i, ret;

    do {
        i = fill_command(sl, SG_DXFER_FROM_DEV, len);
        cmd[i++] = STLINK_DEBUG_COMMAND;
        cmd[i++] = STLINK_DEBUG_READMEM_32BIT;
        stlink_buf_write_u32(&cmd[i], addr);
        stlink_buf_write_u16(&cmd[i + 4], len);
        cmd[i + 6] = sl->ap; // access port selector (0 = AP0)
        fill_mem_ap_csw(sl, &cmd[i + 7], addr);
        size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, len, CMD_CHECK_NO, "READMEM_32BIT");

        if(size < 0) {
            return (-1);
        }

        sl->q_len = (int32_t) size;
        stlink_print_data(sl);

        ret = mem_access_status(sl, &retry);
    } while(ret == 1);

    return (ret);
}

/**
  * @brief  Read R0..R15, xPSR, MSP, PSP, RW and RW2 of the core (libusb
  *         backend, stlink_backend_t::read_all_regs).
  * @param  sl   Pointer to the stlink context
  * @param  regp Receives the registers, unchanged on error
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_read_all_regs(stlink_t *sl, struct stlink_reg *regp) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const cmd = sl->c_buf;
    unsigned char* const data = sl->q_buf;
    ssize_t size;
    uint32_t rep_len = sl->version.jtag_api == STLINK_JTAG_API_V1 ? 84 : 88;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;

    if(sl->version.jtag_api == STLINK_JTAG_API_V1) {
        cmd[i++] = STLINK_DEBUG_APIV1_READALLREGS;
    } else if(sl->version.jtag_api == STLINK_JTAG_API_V2) {
        cmd[i++] = STLINK_DEBUG_APIV2_READALLREGS;
    } else {
        // STLINK_JTAG_API_V3
        cmd[i++] = STLINK_DEBUG_APIV2_READALLREGS;
    }

    cmd[i] = sl->ap; // access port selector (0 = AP0)
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_STATUS, "READALLREGS");

    if(size < 0) {
        return (-1);
    }

    /* V1: regs data from offset 0 */
    /* V2: status at offset 0, regs data from offset 4 */
    int32_t reg_offset = sl->version.jtag_api == STLINK_JTAG_API_V1 ? 0 : 4;
    sl->q_len = (int32_t) size;
    stlink_print_data(sl);

    for(i = 0; i < 16; i++) { regp->r[i] = stlink_buf_read_u32(sl->q_buf, reg_offset + i * 4); }

    regp->xpsr       = stlink_buf_read_u32(sl->q_buf, reg_offset + 64);
    regp->main_sp    = stlink_buf_read_u32(sl->q_buf, reg_offset + 68);
    regp->process_sp = stlink_buf_read_u32(sl->q_buf, reg_offset + 72);
    regp->rw         = stlink_buf_read_u32(sl->q_buf, reg_offset + 76);
    regp->rw2        = stlink_buf_read_u32(sl->q_buf, reg_offset + 80);

    if(sl->verbose < 2) { return (0); }

    DLOG("xpsr       = 0x%08x\n", regp->xpsr);
    DLOG("main_sp    = 0x%08x\n", regp->main_sp);
    DLOG("process_sp = 0x%08x\n", regp->process_sp);
    DLOG("rw         = 0x%08x\n", regp->rw);
    DLOG("rw2        = 0x%08x\n", regp->rw2);

    return (0);
}

/**
  * @brief  Read one core register (libusb backend, stlink_backend_t::read_reg).
  * @param  sl    Pointer to the stlink context
  * @param  r_idx Register index 0..20, see struct stlink_reg
  * @param  regp  Receives the value in the matching field, unchanged on error
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    uint32_t r;
    uint32_t rep_len = sl->version.jtag_api == STLINK_JTAG_API_V1 ? 4 : 8;
    int32_t reg_offset = sl->version.jtag_api == STLINK_JTAG_API_V1 ? 0 : 4;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;

    if(sl->version.jtag_api == STLINK_JTAG_API_V1) {
        cmd[i++] = STLINK_DEBUG_APIV1_READREG;
    } else if(sl->version.jtag_api == STLINK_JTAG_API_V2) {
        cmd[i++] = STLINK_DEBUG_APIV2_READREG;
    } else {
        // STLINK_JTAG_API_V3
        cmd[i++] = STLINK_DEBUG_APIV2_READREG;
    }

    cmd[i++] = (uint8_t) r_idx;
    cmd[i] = sl->ap; // access port selector, after the register index (0 = AP0)
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "READREG");

    if(size < 0) {
        return (-1);
    }

    sl->q_len = (int32_t) size;
    stlink_print_data(sl);
    r = stlink_buf_read_u32(sl->q_buf, reg_offset);
    DLOG("r_idx (%2d) = 0x%08x\n", r_idx, r);

    switch (r_idx) {
    case 16:
        regp->xpsr = r;
        break;
    case 17:
        regp->main_sp = r;
        break;
    case 18:
        regp->process_sp = r;
        break;
    case 19:
        regp->rw = r; // XXX ?(primask, basemask etc.)
        break;
    case 20:
        regp->rw2 = r; // XXX ?(primask, basemask etc.)
        break;
    default:
        regp->r[r_idx] = r;
    }

    return (0);
}

/* See section C1.6 of the ARMv7-M Architecture Reference Manual */
int32_t _stlink_usb_read_unsupported_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    uint32_t r;
    int32_t ret;

    sl->q_buf[0] = (unsigned char)r_idx;

    for(int32_t i = 1; i < 4; i++) { sl->q_buf[i] = 0; }

    ret = _stlink_usb_write_mem32(sl, STM32_REG_DCRSR, 4);

    if(ret == -1) { return (ret); }

    ret = _stlink_usb_read_mem32(sl, STM32_REG_DCRDR, 4);

    if(ret == -1) { return (ret); }

    r = stlink_buf_read_u32(sl->q_buf, 0);
    DLOG("r_idx (%2d) = 0x%08x\n", r_idx, r);

    switch (r_idx) {
    case 0x14:
        regp->primask = (uint8_t) (r & 0xFF);
        regp->basepri = (uint8_t) ((r >> 8) & 0xFF);
        regp->faultmask = (uint8_t) ((r >> 16) & 0xFF);
        regp->control = (uint8_t) ((r >> 24) & 0xFF);
        break;
    case 0x21:
        regp->fpscr = r;
        break;
    default:
        regp->s[r_idx - 0x40] = r;
        break;
    }

    return (0);
}

int32_t _stlink_usb_read_all_unsupported_regs(stlink_t *sl, struct stlink_reg *regp) {
    int32_t ret;

    ret = _stlink_usb_read_unsupported_reg(sl, 0x14, regp);

    if(ret == -1) { return (ret); }

    ret = _stlink_usb_read_unsupported_reg(sl, 0x21, regp);

    if(ret == -1) { return (ret); }

    for(int32_t i = 0; i < 32; i++) {
        ret = _stlink_usb_read_unsupported_reg(sl, 0x40 + i, regp);

        if(ret == -1) { return (ret); }
    }

    return (0);
}

/* See section C1.6 of the ARMv7-M Architecture Reference Manual */
int32_t _stlink_usb_write_unsupported_reg(stlink_t *sl, uint32_t val, int32_t r_idx, struct stlink_reg *regp) {
    int32_t ret;

    if(r_idx >= 0x1C && r_idx <= 0x1F) { // primask, basepri, faultmask, or control
        /* These are held in the same register */
        ret = _stlink_usb_read_unsupported_reg(sl, 0x14, regp);

        if(ret == -1) { return (ret); }

        val = (uint8_t) (val >> 24);

        switch (r_idx) {
        case 0x1C: /* control */
            val = (((uint32_t) val) << 24) |
                  (((uint32_t) regp->faultmask) << 16) |
                  (((uint32_t) regp->basepri) << 8) |
                  ((uint32_t) regp->primask);
            break;
        case 0x1D: /* faultmask */
            val = (((uint32_t) regp->control) << 24) |
                  (((uint32_t) val) << 16) |
                  (((uint32_t) regp->basepri) << 8) |
                  ((uint32_t) regp->primask);
            break;
        case 0x1E: /* basepri */
            val = (((uint32_t) regp->control) << 24) |
                  (((uint32_t) regp->faultmask) << 16) |
                  (((uint32_t) val) << 8) |
                  ((uint32_t) regp->primask);
            break;
        case 0x1F: /* primask */
            val = (((uint32_t) regp->control) << 24) |
                  (((uint32_t) regp->faultmask) << 16) |
                  (((uint32_t) regp->basepri) << 8) |
                  ((uint32_t) val);
            break;
        }

        r_idx = 0x14;
    }

    stlink_buf_write_u32(sl->q_buf, val);

    ret = _stlink_usb_write_mem32(sl, STM32_REG_DCRDR, 4);

    if(ret == -1) { return (ret); }

    sl->q_buf[0] = (unsigned char)r_idx;
    sl->q_buf[1] = 0;
    sl->q_buf[2] = 0x01;
    sl->q_buf[3] = 0;

    return (_stlink_usb_write_mem32(sl, STM32_REG_DCRSR, 4));
}

/**
  * @brief  Write one core register (libusb backend, stlink_backend_t::write_reg).
  * @param  sl  Pointer to the stlink context
  * @param  reg Value to write
  * @param  idx Register index 0..20, see struct stlink_reg
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_write_reg(stlink_t *sl, uint32_t reg, int32_t idx) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    uint32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;

    if(sl->version.jtag_api == STLINK_JTAG_API_V1) {
        cmd[i++] = STLINK_DEBUG_APIV1_WRITEREG;
    } else if(sl->version.jtag_api == STLINK_JTAG_API_V2) {
        cmd[i++] = STLINK_DEBUG_APIV2_WRITEREG;
    } else {
        // STLINK_JTAG_API_V3
        cmd[i++] = STLINK_DEBUG_APIV2_WRITEREG;
    }

    cmd[i++] = idx;
    stlink_buf_write_u32(&cmd[i], reg);
    cmd[i + 4] = sl->ap; // access port selector, after the register data (0 = AP0)
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_RETRY, "WRITEREG");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Start the SWO trace capture of the ST-LINK (libusb backend,
  *         stlink_backend_t::trace_enable).
  * @param  sl        Pointer to the stlink context
  * @param  frequency SWO frequency in Hz
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_enable_trace(stlink_t* sl, uint32_t frequency) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    uint32_t rep_len = 2;
    const struct stlink_hw_desc *hw = stlink_hw_of(&sl->version);
    uint32_t max_trace_buf_len = (hw != NULL) ? hw->trace_buf_len : 0;

    int32_t i = fill_command(sl, SG_DXFER_TO_DEV, rep_len);
    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_START_TRACE_RX;
    stlink_buf_write_u16(&cmd[i + 0], 2 * max_trace_buf_len);
    stlink_buf_write_u32(&cmd[i + 2], frequency);

    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_STATUS, "START_TRACE_RX");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Stop the SWO trace capture of the ST-LINK (libusb backend,
  *         stlink_backend_t::trace_disable).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   A failed transfer or an error status of the ST-LINK is recorded
  *         on @p sl by send_recv_record() (see stlink_last_error()).
  */
int32_t _stlink_usb_disable_trace(stlink_t* sl) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    ssize_t size;
    uint32_t rep_len = 2;

    int32_t i = fill_command(sl, SG_DXFER_TO_DEV, rep_len);
    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_STOP_TRACE_RX;

    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_STATUS, "STOP_TRACE_RX");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Read the SWO trace data buffered by the ST-LINK (libusb backend,
  *         stlink_backend_t::trace_read).
  * @param  sl   Pointer to the stlink context
  * @param  buf  Receives the trace data
  * @param  size Size of @p buf in bytes
  * @retval the number of bytes read (0 if none were buffered), -1 on error or
  *         if @p buf is too small
  * @note   A failed GET_TRACE_NB command is recorded on @p sl by
  *         send_recv_record(), a reply of wrong length and a failed transfer of
  *         the trace data as STLINK_ERR_TRANSPORT, a @p buf too small for the
  *         waiting data as STLINK_ERR_PARAM (see stlink_last_error()).
  */
int32_t _stlink_usb_read_trace(stlink_t* sl, uint8_t* buf, uint32_t size) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const data = sl->q_buf;
    unsigned char* const cmd  = sl->c_buf;
    uint32_t rep_len = 2;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_GET_TRACE_NB;
    ssize_t send_size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, data, rep_len, CMD_CHECK_NO, "GET_TRACE_NB");

    if(send_size < 0) {
        return (-1);
    } else if(send_size != 2) {
        ELOG("STLINK_DEBUG_APIV2_GET_TRACE_NB reply size %d\n", (int32_t) send_size);
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    uint16_t trace_count = stlink_buf_read_u16(sl->q_buf, 0);

    if(trace_count > size) {
        ELOG("read_trace insufficient buffer length\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return -1;
    }

    if(trace_count != 0) {
        int32_t res = 0;
        int32_t t = libusb_bulk_transfer(slu->usb_handle, slu->ep_trace, buf, trace_count, &res, 3000);

        if(t || res != (int32_t) trace_count) {
            ELOG("read_trace read error %d\n", t);
            stlink_set_error(sl, STLINK_ERR_TRANSPORT);
            return (-1);
        }
    }

    return trace_count;
}

static stlink_backend_t _stlink_usb_backend = {
    _stlink_usb_close,
    _stlink_usb_exit_debug_mode,
    _stlink_usb_enter_swd_mode,
    NULL, // don't enter_jtag_mode here...
    _stlink_usb_exit_dfu_mode,
    _stlink_usb_core_id,
    _stlink_usb_reset,
    _stlink_usb_jtag_reset,
    _stlink_usb_run,
    _stlink_usb_status,
    _stlink_usb_version,
    _stlink_usb_read_debug32,
    _stlink_usb_read_mem32,
    _stlink_usb_write_debug32,
    _stlink_usb_write_mem32,
    _stlink_usb_write_mem8,
    _stlink_usb_read_all_regs,
    _stlink_usb_read_reg,
    _stlink_usb_read_all_unsupported_regs,
    _stlink_usb_read_unsupported_reg,
    _stlink_usb_write_unsupported_reg,
    _stlink_usb_write_reg,
    _stlink_usb_step,
    _stlink_usb_current_mode,
    _stlink_usb_force_debug,
    _stlink_usb_target_voltage,
    _stlink_usb_set_swdclk,
    _stlink_usb_enable_trace,
    _stlink_usb_disable_trace,
    _stlink_usb_read_trace,
    _stlink_usb_init_ap
};

/*
 * Registers of the ADIv5 debug port (DP) and access port (AP) used by the DAP
 * register functions, addresses in the packed format of the ST-LINK command
 * (DP bank in bits 7:4), as in OpenOCD (src/target/arm_adi_v5.h).
 */
#define DAP_ADDR_MAX                 0xfc       // highest register address (DP and AP)
#define DAP_DP_BANK_MASK             0xf0       // DP bank (DPBANKSEL) in the packed address
#define DAP_DP_CTRL_STAT             0x04       // DP CTRL/STAT
#define DAP_DP_SELECT                0x08       // DP SELECT
#define DAP_DP_RDBUFF                0x0c       // DP RDBUFF
#define DAP_DP_CTRL_STAT_CORUNDETECT 0x00000001 // CTRL/STAT: CORUNDETECT
#define DAP_DP_SELECT_DPBANKSEL      0x0000000f // SELECT: DPBANKSEL
#define DAP_AP_IDR                   0xfc       // AP identification register

/**
  * @brief  Private Helper Function
  *         Check whether a DAP register access can be sent.
  * @param  sl   Pointer to the stlink context, NULL fails without recording
  * @param  port STLINK_DAP_PORT_DP or an access port number up to STLINK_DAP_AP_MAX
  * @param  addr Register address, a multiple of 4 up to 0xFC (DP: bank in bits 7:4)
  * @param  op   Name of the public function for the log
  * @retval 0 if the access can be sent, -1 otherwise
  * @note   Records STLINK_ERR_UNSUPPORTED for another backend (the commands
  *         need the libusb backend; stlink_backend_t has no member for them
  *         and is kept as in v1.9.0), without STLINK_F_HAS_DAP_REG and for a
  *         DP bank other than 0 without STLINK_F_HAS_DPBANKSEL, and
  *         STLINK_ERR_PARAM for a port or address out of range.
  * @note   Ranges as in OpenOCD (src/jtag/drivers/stlink_usb.c): the port
  *         0xffff selects the DP (STLINK_DEBUG_PORT_ACCESS), any other value
  *         is an AP number up to 255 (DP_APSEL_MAX of ADIv5); register
  *         addresses are 0, 4, ... 0xFC (doc/openocd.texi, commands dpreg and
  *         apreg). Banked DP registers need firmware V2J32 / V3J2
  *         (stlink_dap_dp_read(), stlink_dap_dp_write(), OpenOCD commit
  *         d2308da6e).
  */
static int32_t dap_reg_check(stlink_t *sl, uint16_t port, uint16_t addr, const char *op) {
    if(sl == NULL) { return (-1); }

    if(sl->backend != &_stlink_usb_backend || !(sl->version.flags & STLINK_F_HAS_DAP_REG)) {
        WLOG("%s: DAP register access not supported by this backend or ST-LINK firmware\n", op);
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    if((port != STLINK_DAP_PORT_DP && port > STLINK_DAP_AP_MAX) || addr > DAP_ADDR_MAX || (addr & 3) != 0) {
        ELOG("%s: invalid port 0x%04x or register address 0x%04x\n", op, port, addr);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    if(port == STLINK_DAP_PORT_DP && (addr & DAP_DP_BANK_MASK) != 0 &&
       !(sl->version.flags & STLINK_F_HAS_DPBANKSEL)) {
        WLOG("%s: banked DP registers not supported by the ST-LINK firmware\n", op);
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Send the command STLINK_DEBUG_APIV2_READ_DAP_REG.
  * @param  sl    Pointer to the stlink context, checked by dap_reg_check()
  * @param  port  STLINK_DAP_PORT_DP or an access port number
  * @param  addr  Register address
  * @param  value Receives the value, unchanged on error
  * @retval 0 on success, -1 on error
  * @note   Command and reply as in OpenOCD (stlink_read_dap_register(),
  *         commit 944d3e677): port and address as 16 bit little endian values
  *         after the opcode; reply of 8 bytes, the status in byte 0 and the
  *         value little endian in bytes 4..7. The status is checked by
  *         send_recv_record(), which retries a wait response like for the
  *         other register commands and records a failure on @p sl. A reply
  *         shorter than 8 bytes is recorded as STLINK_ERR_TRANSPORT. The reply
  *         is received in stlink_t::q_buf.
  */
static int32_t dap_read_reg_cmd(stlink_t *sl, uint16_t port, uint16_t addr, uint32_t *value) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const rdata = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    const uint32_t rep_len = 8;
    ssize_t size;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_READ_DAP_REG;
    cmd[i++] = (unsigned char) (port & 0xff);
    cmd[i++] = (unsigned char) (port >> 8);
    cmd[i++] = (unsigned char) (addr & 0xff);
    cmd[i++] = (unsigned char) (addr >> 8);
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, rep_len, CMD_CHECK_RETRY, "READ_DAP_REG");

    if(size < 0) { return (-1); }

    if(size < (ssize_t) rep_len) {
        ELOG("READ_DAP_REG wrong reply length\n");
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    *value = le_to_h_u32(&rdata[4]);
    DLOG("READ_DAP_REG port 0x%04x addr 0x%02x: 0x%08x\n", port, addr, *value);
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Send the command STLINK_DEBUG_APIV2_WRITE_DAP_REG.
  * @param  sl    Pointer to the stlink context, checked by dap_reg_check()
  * @param  port  STLINK_DAP_PORT_DP or an access port number
  * @param  addr  Register address
  * @param  value Value to write
  * @retval 0 on success, -1 on error
  * @note   Command and reply as in OpenOCD (stlink_write_dap_register(),
  *         commit 944d3e677): port and address as 16 bit and the value as
  *         32 bit little endian values after the opcode; reply of 2 bytes with
  *         the status in byte 0, checked by send_recv_record() as for
  *         dap_read_reg_cmd(). The reply is received in stlink_t::q_buf.
  */
static int32_t dap_write_reg_cmd(stlink_t *sl, uint16_t port, uint16_t addr, uint32_t value) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char* const rdata = sl->q_buf;
    unsigned char* const cmd = sl->c_buf;
    const uint32_t rep_len = 2;
    ssize_t size;
    int32_t i = fill_command(sl, SG_DXFER_FROM_DEV, rep_len);

    DLOG("WRITE_DAP_REG port 0x%04x addr 0x%02x: 0x%08x\n", port, addr, value);
    cmd[i++] = STLINK_DEBUG_COMMAND;
    cmd[i++] = STLINK_DEBUG_APIV2_WRITE_DAP_REG;
    cmd[i++] = (unsigned char) (port & 0xff);
    cmd[i++] = (unsigned char) (port >> 8);
    cmd[i++] = (unsigned char) (addr & 0xff);
    cmd[i++] = (unsigned char) (addr >> 8);
    cmd[i++] = (unsigned char) (value & 0xff);
    cmd[i++] = (unsigned char) ((value >> 8) & 0xff);
    cmd[i++] = (unsigned char) ((value >> 16) & 0xff);
    cmd[i++] = (unsigned char) ((value >> 24) & 0xff);
    size = send_recv_record(sl, slu, 1, cmd, slu->cmd_len, rdata, rep_len, CMD_CHECK_RETRY, "WRITE_DAP_REG");

    return (size < 0 ? -1 : 0);
}

/**
  * @brief  Read a register of the debug port or of an access port (public API,
  *         see usb.h).
  * @param  sl    Pointer to the stlink context
  * @param  port  STLINK_DAP_PORT_DP or an access port number up to STLINK_DAP_AP_MAX
  * @param  addr  Register address, a multiple of 4 up to 0xFC (DP: bank in bits 7:4)
  * @param  value Receives the value, unchanged on error
  * @retval 0 on success, -1 on error (category recorded on @p sl)
  * @note   An access port is initialised with _stlink_usb_init_ap() before
  *         the access if the firmware has STLINK_F_HAS_AP_INIT, except for a
  *         read of the IDR, as OpenOCD does (stlink_dap_ap_read(),
  *         stlink_dap_open_ap(): "API required to init AP before any AP
  *         access from J28"). OpenOCD keeps track of the initialised access
  *         ports; this function has no state and initialises the port before
  *         every access (stlink_probe_ap() likewise initialises AP1 without
  *         tracking whether it was initialised before).
  * @note   The library only uses SWD, so the DP read quirk of the JTAG mode
  *         (STLINK_F_QUIRK_JTAG_DP_READ) does not apply.
  */
int32_t stlink_read_dap_reg(stlink_t *sl, uint16_t port, uint16_t addr, uint32_t *value) {
    if(dap_reg_check(sl, port, addr, "stlink_read_dap_reg") != 0) { return (-1); }

    if(value == NULL) {
        ELOG("stlink_read_dap_reg: no place for the value\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    if(port != STLINK_DAP_PORT_DP && addr != DAP_AP_IDR && (sl->version.flags & STLINK_F_HAS_AP_INIT) &&
       _stlink_usb_init_ap(sl, (uint8_t) port) != 0) {
        return (-1);
    }

    return (dap_read_reg_cmd(sl, port, addr, value));
}

/**
  * @brief  Write a register of the debug port or of an access port (public API,
  *         see usb.h).
  * @param  sl    Pointer to the stlink context
  * @param  port  STLINK_DAP_PORT_DP or an access port number up to STLINK_DAP_AP_MAX
  * @param  addr  Register address, a multiple of 4 up to 0xFC (DP: bank in bits 7:4)
  * @param  value Value to write
  * @retval 0 on success, -1 on error (category recorded on @p sl)
  * @note   As in OpenOCD (stlink_dap_dp_write(), commits 944d3e677 and
  *         d2308da6e): DPBANKSEL is cleared in a value for DP SELECT, as old
  *         firmware cannot switch back to bank 0 and new firmware ignores it,
  *         and CORUNDETECT in a value for DP CTRL/STAT ("ST-Link does not like
  *         that we set CORUNDETECT").
  * @note   An access port is initialised before the write if the firmware has
  *         STLINK_F_HAS_AP_INIT (stlink_dap_ap_write() in OpenOCD). The
  *         ST-LINK returns the status of an AP write before the write has
  *         completed, so DP RDBUFF is read afterwards, which OpenOCD does
  *         after its queued AP writes (stlink_dap_op_queue_run(), commit
  *         944d3e677); its status is the status of the write.
  */
int32_t stlink_write_dap_reg(stlink_t *sl, uint16_t port, uint16_t addr, uint32_t value) {
    uint32_t rdbuff;

    if(dap_reg_check(sl, port, addr, "stlink_write_dap_reg") != 0) { return (-1); }

    if(port == STLINK_DAP_PORT_DP) {
        if(addr == DAP_DP_SELECT && (value & DAP_DP_SELECT_DPBANKSEL) != 0) {
            DLOG("stlink_write_dap_reg: DPBANKSEL cleared in DP SELECT, select the bank with the address\n");
            value &= ~(uint32_t) DAP_DP_SELECT_DPBANKSEL;
        }

        if(addr == DAP_DP_CTRL_STAT && (value & DAP_DP_CTRL_STAT_CORUNDETECT) != 0) {
            DLOG("stlink_write_dap_reg: CORUNDETECT cleared in DP CTRL/STAT\n");
            value &= ~(uint32_t) DAP_DP_CTRL_STAT_CORUNDETECT;
        }

        return (dap_write_reg_cmd(sl, port, addr, value));
    }

    if((sl->version.flags & STLINK_F_HAS_AP_INIT) && _stlink_usb_init_ap(sl, (uint8_t) port) != 0) {
        return (-1);
    }

    if(dap_write_reg_cmd(sl, port, addr, value) != 0) { return (-1); }

    return (dap_read_reg_cmd(sl, STLINK_DAP_PORT_DP, DAP_DP_RDBUFF, &rdbuff));
}

static stlink_t *stlink_usb_open_device(enum ugly_loglevel verbose, enum connect_type connect,
                                        char serial[STLINK_SERIAL_BUFFER_SIZE],
                                        int32_t bus, int32_t addr, int32_t freq);

/* Argument structure for threaded probing */
struct stlink_probe_arg {
    int32_t bus;
    int32_t addr;
    enum connect_type connect;
    int32_t freq;
    stlink_t *res;
};

/* Worker invoked by each thread to open one of the devices the probe found */
static void stlink_probe_worker(void *varg) {
    struct stlink_probe_arg *arg = (struct stlink_probe_arg *)varg;
    arg->res = stlink_usb_open_device(0, arg->connect, NULL, arg->bus, arg->addr, arg->freq);
}

/* return the length of serial or (0) in case of errors */
uint32_t stlink_serial(struct libusb_device_handle *handle, struct libusb_device_descriptor *desc, char *serial) {
    unsigned char desc_serial[(STLINK_SERIAL_LENGTH) * 2];

    /* truncate the string in the serial buffer */
    serial[0] = '\0';

    /* get the LANGID from String Descriptor Zero */
    int32_t ret = libusb_get_string_descriptor(handle, 0, 0, desc_serial, sizeof(desc_serial));
    if(ret < 4) { return 0; }

    uint32_t langid = desc_serial[2] | (desc_serial[3] << 8);

    /* get the serial */
    ret = libusb_get_string_descriptor(handle, desc->iSerialNumber, langid, desc_serial,
        sizeof(desc_serial));
    if(ret < 0) { return 0; } // could not read serial

    unsigned char len = desc_serial[0];

    if(len == ((STLINK_SERIAL_LENGTH + 1) * 2)) { /* len == 50 */
        /* good ST-Link adapter */
        ret = libusb_get_string_descriptor_ascii(
            handle, desc->iSerialNumber, (unsigned char *)serial, STLINK_SERIAL_BUFFER_SIZE);
        if(ret < 0) { return 0; }
    } else if(len == ((STLINK_SERIAL_LENGTH / 2 + 1) * 2)) { /* len == 26 */
        /* fix-up the buggy serial */
        for(uint32_t i = 0; i < STLINK_SERIAL_LENGTH; i += 2) {
            sprintf(serial + i, "%02X", desc_serial[i + 2]);
        }
        serial[STLINK_SERIAL_LENGTH] = '\0';
    } else {
        return 0;
    }

    return (uint32_t)strlen(serial);
}

/**
  * @brief  Private Helper Function
  *         Select the ST-LINK variant of a USB device by its device descriptor.
  * @param  desc  Device descriptor of the USB device
  * @retval NULL  Not an ST-LINK: another vendor id, or a product id of ST that is
  *               not in the table of ST-LINK variants (e.g. the virtual COM port
  *               of an STM32 application)
  * @retval !NULL Descriptor of the ST-LINK variant
  * @note   The one filter for ST-LINKs, shared by stlink_open_usb(),
  *         stlink_probe_usb() and stlink_list_usb().
  */
static const struct stlink_hw_desc *stlink_usb_variant(const struct libusb_device_descriptor *desc) {
    if(desc->idVendor != STLINK_USB_VID_ST) { return (NULL); }

    return (stlink_hw_lookup(desc->idProduct));
}

/**
  * @brief  Private Helper Function
  *         Read the serial number of an ST-LINK that is not open yet.
  * @param  dev    The libusb device of the ST-LINK
  * @param  desc   Its device descriptor
  * @param  serial Receives the serial as hex string, at least
  *                STLINK_SERIAL_BUFFER_SIZE bytes; empty on error
  * @retval Length of the serial (STLINK_SERIAL_LENGTH for a valid serial), 0 if
  *         the device cannot be opened or the serial cannot be read
  * @note   Opens the device only for reading its string descriptors with
  *         stlink_serial() and closes it again. libusb_open() sends no request
  *         over the bus; the string descriptors are read with standard
  *         GET_DESCRIPTOR requests on the control endpoint. No interface is
  *         claimed and no ST-LINK command is sent.
  */
static uint32_t stlink_usb_read_serial(libusb_device *dev, struct libusb_device_descriptor *desc, char *serial) {
    struct libusb_device_handle *handle;

    serial[0] = '\0';

    if(libusb_open(dev, &handle) != 0) { return (0); } // could not open device

    uint32_t serial_len = stlink_serial(handle, desc, serial);

    libusb_close(handle);

    return (serial_len);
}

/**
 * @brief Private Helper Function
 *        Open a stlink, by serial or by its place on the bus
 * @param verbose Verbosity loglevel
 * @param connect Type of connect to target
 * @param serial  Serial number to search for, when NULL the first stlink found is opened (hex string)
 * @param bus     Bus of the device to open, or (-1) to search by serial
 * @param addr    Address of the device on that bus, unused when bus is negative
 * @param freq    SWD frequency in kHz, 0 for the default
 * @retval NULL   Error while opening the stlink
 * @retval !NULL  Stlink found and ready to use
 * @note  ST-LINKs are selected with stlink_usb_variant(), their serial is read
 *        with stlink_usb_read_serial(). Shared by stlink_open_usb(),
 *        stlink_open_usb_at() and the threads of stlink_probe_usb().
 */
static stlink_t *stlink_usb_open_device(enum ugly_loglevel verbose, enum connect_type connect,
                                        char serial[STLINK_SERIAL_BUFFER_SIZE],
                                        int32_t bus, int32_t addr, int32_t freq) {
    stlink_t* sl = NULL;
    struct stlink_libusb* slu = NULL;
    int32_t ret = -1;
    int32_t config;
    const struct stlink_hw_desc *hw = NULL;

    sl = calloc(1, sizeof(stlink_t));
    if(sl == NULL) { goto on_malloc_error; }

    slu = calloc(1, sizeof(struct stlink_libusb));
    if(slu == NULL) { goto on_malloc_error; }

    sl->backend = &_stlink_usb_backend;
    sl->backend_data = slu;

    sl->core_stat = TARGET_UNKNOWN;

    if(libusb_init(&(slu->libusb_ctx))) {
        WLOG("failed to init libusb context, wrong version of libraries?\n");
        goto on_error;
    }

#if LIBUSB_API_VERSION < 0x01000106
    libusb_set_debug(slu->libusb_ctx, ugly_libusb_log_level(verbose));
#else
    libusb_set_option(slu->libusb_ctx, LIBUSB_OPTION_LOG_LEVEL, ugly_libusb_log_level(verbose));
#endif

    libusb_device **list = NULL;
    ssize_t cnt = libusb_get_device_list(slu->libusb_ctx, &list);
    struct libusb_device_descriptor desc;

    while (cnt-- > 0) {
        bool match;

        libusb_get_device_descriptor(list[cnt], &desc);

        // Only ST-LINKs: other devices with the vendor id of ST, e.g. the virtual
        // COM port of an STM32 application, can have a serial of the same length.
        hw = stlink_usb_variant(&desc);

        if(hw == NULL) { continue; }

        if(bus >= 0) {
            // Bus and address are known without reading from the device, so the
            // caller's device is reached without opening any of the others.
            match = (libusb_get_bus_number(list[cnt]) == bus) &&
                    (libusb_get_device_address(list[cnt]) == addr);
        } else {
            // could not open the device or read the serial
            if(stlink_usb_read_serial(list[cnt], &desc, sl->serial) != STLINK_SERIAL_LENGTH) { continue; }

            // no serial provided, or the serial matches this device
            match = ((serial == NULL) || (*serial == 0)) || (strncmp(serial, sl->serial, STLINK_SERIAL_LENGTH) == 0);
        }

        // fixup version and protocol from the ST-LINK variant
        if(match) {
            slu->protocol = hw->msc_framing ? 1 : 0;
            sl->version.stlink_v = stlink_hw_major(hw);
            break;
        }
    }

    if(cnt < 0) {
        if(bus >= 0) {
            WLOG("No ST-Link device at %03d:%03d\n", bus, addr);
        } else {
            WLOG("Couldn't find any ST-Link devices\n");
        }
        libusb_free_device_list(list, 1);
        goto on_error;
    } else {
        ret = libusb_open(list[cnt], &slu->usb_handle);

        if(ret != 0) {
            WLOG("Error %d (%s) opening ST-Link v%d device %03d:%03d\n", ret,
                 strerror(errno),
                 sl->version.stlink_v,
                 libusb_get_bus_number(list[cnt]),
                 libusb_get_device_address(list[cnt]));
            libusb_free_device_list(list, 1);
            goto on_error;
        }
    }

    libusb_free_device_list(list, 1);

    // Nothing has read the serial of a device that was found by address. Same as
    // in the search above, one that cannot be read means the device is not usable.
    if((bus >= 0) && (stlink_serial(slu->usb_handle, &desc, sl->serial) != STLINK_SERIAL_LENGTH)) {
        WLOG("Could not read the serial of device %03d:%03d\n", bus, addr);
        goto on_libusb_error;
    }

// libusb_kernel_driver_active is not available on Windows.
#if !defined(_WIN32)
    if(libusb_kernel_driver_active(slu->usb_handle, 0) == 1) {
        ret = libusb_detach_kernel_driver(slu->usb_handle, 0);

        if(ret < 0) {
            WLOG("libusb_detach_kernel_driver(() error %s\n", strerror(-ret));
            goto on_libusb_error;
        }
    }
#endif // NOT _WIN32

    if(libusb_get_configuration(slu->usb_handle, &config)) {
        // this may fail for a previous configured device
        WLOG("libusb_get_configuration()\n");
        goto on_libusb_error;
    }

    if(config != 1) {
        DLOG("setting new configuration (%d -> 1)\n", config);

        if(libusb_set_configuration(slu->usb_handle, 1)) {
            // this may fail for a previous configured device
            WLOG("libusb_set_configuration() failed\n");
            goto on_libusb_error;
        }
    }

    if(libusb_claim_interface(slu->usb_handle, 0)) {
        WLOG("Stlink usb device found, but unable to claim (probably already in use?)\n");
        goto on_libusb_error;
    }

    // TODO: Could use the scanning technique from STM8 code here...
    // Endpoints of the ST-LINK variant
    slu->ep_rep = hw->ep_rep | LIBUSB_ENDPOINT_IN;
    slu->ep_req = hw->ep_req | LIBUSB_ENDPOINT_OUT;
    slu->ep_trace = hw->ep_trace | LIBUSB_ENDPOINT_IN;

    slu->sg_transfer_idx = 0;
    slu->cmd_len = (slu->protocol == 1) ? STLINK_SG_SIZE : STLINK_CMD_SIZE;

    // initialize stlink version (sl->version)
    stlink_version(sl);

    int32_t mode = stlink_current_mode(sl);
    if(mode == STLINK_DEV_DFU_MODE) {
        DLOG("-- exit_dfu_mode\n");
        _stlink_usb_exit_dfu_mode(sl);
    }

    if(connect == CONNECT_UNDER_RESET) {
        // for the connect under reset only
        // OpenOСD says (official documentation is not available) that
        // the NRST pin must be pull down before selecting the SWD/JTAG mode
        if(mode == STLINK_DEV_DEBUG_MODE) {
            DLOG("-- exit_debug_mode\n");
            _stlink_usb_exit_debug_mode(sl);
        }

        _stlink_usb_jtag_reset(sl, STLINK_DEBUG_APIV2_DRIVE_NRST_LOW);
    }

    sl->freq = freq;
    // set the speed before entering the mode as the chip discovery phase
    // should be done at this speed too
    // set the stlink clock speed (default is 1800 kHz)
    DLOG("JTAG/SWD freq set to %d\n", freq);
    _stlink_usb_set_swdclk(sl, freq);

    stlink_target_connect(sl, connect);

    // a new handle reports no error: the open sequence tolerates failures (e.g. no SWD clock setting
    // on firmware without STLINK_F_HAS_SWD_SET_FREQ, no target connected), see stlink_last_error()
    stlink_clear_error(sl);
    return (sl);

on_libusb_error:
    stlink_close(sl);
    return (NULL);

on_error:
    if(slu->libusb_ctx) { libusb_exit(slu->libusb_ctx); }

on_malloc_error:
    if(sl != NULL) { free(sl); }
    if(slu != NULL) { free(slu); }

    return (NULL);
}

/**
 * Open a stlink
 * @param verbose Verbosity loglevel
 * @param connect Type of connect to target
 * @param serial  Serial number to search for, when NULL the first stlink found is opened (hex string)
 * @retval NULL   Error while opening the stlink
 * @retval !NULL  Stlink found and ready to use
 */
stlink_t *stlink_open_usb(enum ugly_loglevel verbose, enum connect_type connect, char serial[STLINK_SERIAL_BUFFER_SIZE], int32_t freq) {
    // The loglevel is process wide, so only a caller that asked for one sets it,
    // and only if the application didn't set it with stlink_log_set_level().
    stlink_log_open_level(verbose);
    return (stlink_usb_open_device(verbose, connect, serial, -1, -1, freq));
}

/**
 * @brief  Open the ST-LINK at a place on the USB, given by bus number and address.
 * @param  verbose Log level, see stlink_open_usb()
 * @param  connect How to connect to the target, see stlink_target_connect()
 * @param  bus     Number of the USB bus, as stlink_usb_info::bus
 * @param  address Address of the ST-LINK on that bus, as stlink_usb_info::address
 * @param  freq    SWD frequency in kHz, 0 for the default
 * @retval NULL    No supported ST-LINK at @p bus / @p address, or it could not be opened
 * @retval !NULL   The device handle
 * @note   Same sequence as stlink_open_usb(); only the device is selected by its
 *         place on the bus, which is known without opening the other devices.
 */
stlink_t *stlink_open_usb_at(stlink_log_level_t verbose, enum connect_type connect, uint8_t bus, uint8_t address,
                             int32_t freq) {
    stlink_log_open_level(verbose);
    return (stlink_usb_open_device(verbose, connect, NULL, bus, address, freq));
}

/**
  * @brief  Open the ST-LINKs of a libusb device list, one thread per device.
  * @param  devs    NULL terminated device list from libusb_get_device_list()
  * @param  sldevs  Receives the array of the opened device handles, NULL if out
  *                 of memory
  * @param  connect How to connect to the targets, see stlink_target_connect()
  * @param  freq    SWD frequency in kHz, 0 for the default
  * @retval Number of handles in @p sldevs
  * @note   ST-LINKs are selected with stlink_usb_variant(); devices that cannot
  *         be opened are skipped.
  */
static uint32_t stlink_probe_usb_devs(libusb_device **devs, stlink_t **sldevs[], enum connect_type connect, int32_t freq) {
    stlink_t **_sldevs;
    libusb_device *dev;
    int32_t i = 0;
    uint32_t slcnt = 0;
    uint32_t slcur = 0;

    /* Count STLINKs */
    while ((dev = devs[i++]) != NULL) {
        struct libusb_device_descriptor desc;
        int32_t ret = libusb_get_device_descriptor(dev, &desc);

        if(ret < 0) {
            WLOG("failed to get libusb device descriptor (libusb error: %d)\n", ret);
            break;
        }

        if(desc.idVendor != STLINK_USB_VID_ST) { continue; }

        if(stlink_usb_variant(&desc) == NULL) {
            WLOG("skipping ST device : %#04x:%#04x)\n", desc.idVendor, desc.idProduct);
            continue;
        }

        slcnt++;
    }

    _sldevs = calloc(slcnt, sizeof(stlink_t *)); // allocate list of pointers

    if(!_sldevs) {
        *sldevs = NULL;
        return (0);
    }

    /* Collect serials for all devices to probe */
    struct stlink_probe_arg *args = calloc(slcnt, sizeof(*args));
    stlink_thread_t *threads = calloc(slcnt, sizeof(*threads));

    if(!args || !threads) {
        free(_sldevs);
        free(args);
        free(threads);
        *sldevs = NULL;
        return 0;
    }

    i = 0;
    uint32_t job_idx = 0;

    while ((dev = devs[i++]) != NULL) {
        struct libusb_device_descriptor desc;
        int32_t ret = libusb_get_device_descriptor(dev, &desc);

        if(ret < 0) {
            WLOG("failed to get libusb device descriptor (libusb error: %d)\n", ret);
            break;
        }

        if(stlink_usb_variant(&desc) == NULL) { continue; }

        /* prepare thread args */
        args[job_idx].bus = libusb_get_bus_number(dev);
        args[job_idx].addr = libusb_get_device_address(dev);
        args[job_idx].connect = connect;
        args[job_idx].freq = freq;
        args[job_idx].res = NULL;

        /* spawn worker thread */
        int32_t rc = stlink_thread_create(&threads[job_idx], stlink_probe_worker, &args[job_idx]);
        if(rc != 0) {
            ELOG("Failed to create probe thread (error %d)\n", rc);
            args[job_idx].res = NULL;
            /* do not increment job_idx in this case, but continue scanning */
            continue;
        }

        job_idx++;
    }

    /* Join threads and collect successful opens */
    for(uint32_t n = 0; n < job_idx; n++) {
        stlink_thread_join(threads[n]);
        if(args[n].res) {
            _sldevs[slcur++] = args[n].res;
        } else {
            ELOG("Failed to open device %03d:%03d\n", args[n].bus, args[n].addr);
        }
    }

    free(args);
    free(threads);
    *sldevs = _sldevs;

    return (slcur);
}

/**
  * @brief  Open all ST-LINKs connected via USB and connect to their targets.
  * @param  stdevs  Receives the array of device handles, NULL if libusb fails
  *                 or out of memory
  * @param  connect How to connect to the targets, see stlink_target_connect()
  * @param  freq    SWD frequency in kHz, 0 for the default
  * @retval Number of handles in @p stdevs
  * @note   @p stdevs is set to NULL before anything can fail, so it is
  *         defined on every return and the caller can always pass it to
  *         stlink_probe_usb_free(), even if its own pointer was not
  *         initialised.
  * @note   Every successful libusb_init() is paired with libusb_exit(), also
  *         if the device list cannot be read (libusb counts the references of
  *         the default context).
  */
uint32_t stlink_probe_usb(stlink_t **stdevs[], enum connect_type connect, int32_t freq) {
    libusb_device **devs;
    stlink_t **sldevs;

    uint32_t slcnt = 0;
    int32_t r;
    ssize_t cnt;

    *stdevs = NULL;

    r = libusb_init(NULL);

    if(r < 0) { return (0); }

    cnt = libusb_get_device_list(NULL, &devs);

    if(cnt < 0) {
        libusb_exit(NULL);
        return (0);
    }

    slcnt = stlink_probe_usb_devs(devs, &sldevs, connect, freq);
    libusb_free_device_list(devs, 1);

    libusb_exit(NULL);

    *stdevs = sldevs;

    return (slcnt);
}

/**
  * @brief  Close all devices returned by stlink_probe_usb() and free the array.
  * @param  stdevs The array from stlink_probe_usb(), set to NULL. NULL or a
  *                pointer to NULL is accepted and does nothing.
  * @param  size   Number of handles in the array
  * @retval None
  * @note   The array is freed for @p size 0 as well: stlink_probe_usb()
  *         allocates it also when no ST-LINK was found, and calloc() may
  *         return memory for a size of 0.
  */
void stlink_probe_usb_free(stlink_t ***stdevs, uint32_t size) {
    if(stdevs == NULL || *stdevs == NULL) { return; }

    for(uint32_t n = 0; n < size; n++) { stlink_close((*stdevs)[n]); }

    free(*stdevs);
    *stdevs = NULL;
}

/**
  * @brief  List the ST-LINKs connected via USB without connecting to them.
  * @param  list Receives the list, NULL if no ST-LINK was found or on error
  * @retval >=0  Number of ST-LINKs in @p list
  * @retval -1   @p list is NULL, libusb could not be initialised or could not
  *              list the devices, or out of memory
  * @note   Uses a libusb context of its own and leaves the default context of
  *         the application alone. Each ST-LINK is opened only to read its
  *         serial (stlink_usb_read_serial()), no ST-LINK command is sent. Bus
  *         number, address, port path and the variant are known without opening
  *         the device. The entries are kept in a list, so that fields can be added
  *         at the end of struct stlink_usb_info without changing the binary
  *         interface.
  */
int32_t stlink_list_usb(struct stlink_usb_info **list) {
    libusb_context *ctx = NULL;
    libusb_device **devs = NULL;
    struct stlink_usb_info *head = NULL;
    struct stlink_usb_info **tail = &head;
    int32_t count = 0;

    if(list == NULL) { return (-1); }

    *list = NULL;

    int32_t ret = libusb_init(&ctx);

    if(ret != 0) {
        WLOG("failed to init libusb context (libusb error: %d)\n", ret);
        return (-1);
    }

    ssize_t cnt = libusb_get_device_list(ctx, &devs);

    if(cnt < 0) {
        WLOG("failed to get the libusb device list (libusb error: %d)\n", (int32_t)cnt);
        libusb_exit(ctx);
        return (-1);
    }

    for(ssize_t i = 0; i < cnt; i++) {
        struct libusb_device_descriptor desc;

        ret = libusb_get_device_descriptor(devs[i], &desc);

        if(ret != 0) {
            WLOG("failed to get libusb device descriptor (libusb error: %d)\n", ret);
            continue;
        }

        const struct stlink_hw_desc *hw = stlink_usb_variant(&desc);

        if(hw == NULL) { continue; }

        struct stlink_usb_info *info = calloc(1, sizeof(*info));

        if(info == NULL) {
            count = -1;
            break;
        }

        info->vid = desc.idVendor;
        info->pid = desc.idProduct;
        info->stlink_v = stlink_hw_major(hw);
        info->name = hw->name;
        info->bus = libusb_get_bus_number(devs[i]);
        info->address = libusb_get_device_address(devs[i]);

        // LIBUSB_ERROR_OVERFLOW (deeper than USB 3.0 allows) leaves the path empty
        ret = libusb_get_port_numbers(devs[i], info->port_path, (int) sizeof(info->port_path));
        info->port_path_len = (ret > 0) ? (uint8_t) ret : 0;

        // same validity check as stlink_open_usb(): a serial of another length is not used
        if(stlink_usb_read_serial(devs[i], &desc, info->serial) != STLINK_SERIAL_LENGTH) {
            info->serial[0] = '\0';
            WLOG("could not open %s %03d:%03d or read its serial\n", info->name, info->bus, info->address);
        }

        *tail = info;
        tail = &info->next;
        count++;
    }

    libusb_free_device_list(devs, 1);
    libusb_exit(ctx);

    if(count < 0) {
        stlink_list_usb_free(&head);
        return (-1);
    }

    *list = head;
    return (count);
}

/**
  * @brief  Free the list returned by stlink_list_usb().
  * @param  list The list from stlink_list_usb(), set to NULL. NULL or a pointer
  *              to NULL is accepted and does nothing.
  * @retval None
  */
void stlink_list_usb_free(struct stlink_usb_info **list) {
    if(list == NULL) { return; }

    struct stlink_usb_info *info = *list;

    while (info != NULL) {
        struct stlink_usb_info *next = info->next;
        free(info);
        info = next;
    }

    *list = NULL;
}
