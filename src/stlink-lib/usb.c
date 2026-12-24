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


/* SWD clock frequency and, on the ST-LINK/V2, the divider that selects it */
struct swd_speed {
    uint32_t khz;     // 0: unused entry
    uint16_t divisor;
};

/**
  * @brief  Private Helper Function
  *         Find the SWD clock frequency closest to the requested one.
  * @param  map      Frequencies supported by the ST-LINK
  * @param  map_size Number of entries of @p map
  * @param  khz      Requested frequency in kHz
  * @retval Index of the entry with the requested frequency, otherwise of the
  *         closest one (logged); -1 if the map holds no frequency
  */
static int32_t _stlink_match_speed_map(const struct swd_speed *map, uint32_t map_size, uint32_t khz) {
    uint32_t i;
    int32_t speed_index = -1;
    int32_t speed_diff = INT_MAX;
    int32_t last_valid_speed = -1;
    bool match = true;

    for(i = 0; i < map_size; i++) {
        if(!map[i].khz) { continue; }

        last_valid_speed = i;

        if(khz == map[i].khz) {
            speed_index = i;
            break;
        } else {
            int32_t current_diff = khz - map[i].khz;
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
        ILOG("Unable to match requested speed %d kHz, using %d kHz\n", khz, map[speed_index].khz);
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
#define STLINK_USB_WAIT_DELAY_US(retry) ((1U << (retry)) * 1000U) // delay before repetition number retry + 1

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
  *         stlink_q() of the legacy backend (sg_legacy.c), so the result stays
  *         the length of the reply. The status block is also read after a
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
                        uint32_t delay_us = STLINK_USB_WAIT_DELAY_US(retry);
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


/*
 * The functions of the backend build their command with usb_cmd_begin() and send
 * it with usb_cmd_send(). A failed transfer or an error status of the ST-LINK is
 * recorded on the device handle by send_recv_record() (see stlink_last_error());
 * the functions only note what they record themselves.
 */

/**
  * @brief  Private Helper Function
  *         Start a command in the cleared stlink_t::c_buf.
  * @param  sl  Pointer to the stlink context
  * @param  dir Mass storage framing (ST-LINK/V1): direction of the data phase
  * @param  len Mass storage framing (ST-LINK/V1): length of the data phase
  * @retval Pointer to the first byte of the command: the start of the buffer,
  *         with the mass storage framing behind the command block wrapper
  */
static unsigned char *usb_cmd_begin(stlink_t *sl, enum SCSI_Generic_Direction dir, uint32_t len) {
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
    return (&cmd[i]);
}

/**
  * @brief  Private Helper Function
  *         Send the command in stlink_t::c_buf and receive its reply in
  *         stlink_t::q_buf.
  * @param  sl          Pointer to the stlink context
  * @param  rep_len     Number of bytes of the reply, 0 for none
  * @param  check_error Check of the reply, see send_recv_record()
  * @param  name        Name of the command for the log
  * @retval 0 on success, -1 on failure
  * @note   Commands that need the length of the reply or another reply buffer
  *         call send_recv_record() themselves.
  */
static int32_t usb_cmd_send(stlink_t *sl, uint32_t rep_len, int32_t check_error, const char *name) {
    struct stlink_libusb * const slu = sl->backend_data;
    ssize_t size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, rep_len, check_error, name);

    return (size < 0 ? -1 : 0);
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
  */
int32_t _stlink_usb_version(stlink_t *sl) {
    // STLINK-V3 version is determined by another command
    const bool v3 = (sl->version.stlink_v == 3);
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, v3 ? 16 : 6);

    cmd[0] = v3 ? STLINK_GET_VERSION_APIV3 : STLINK_GET_VERSION;

    return (usb_cmd_send(sl, v3 ? 12 : 6, CMD_CHECK_REP_LEN, "GET_VERSION"));
}

/**
  * @brief  Read the target voltage measured by the ST-LINK (libusb backend,
  *         stlink_backend_t::target_voltage).
  * @param  sl Pointer to the stlink context
  * @retval the voltage in mV, 0 for an invalid reading, -1 on a transport error
  *         or a reply of wrong length
  */
int32_t _stlink_usb_target_voltage(stlink_t *sl) {
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 8);
    uint32_t factor, reading;
    int32_t voltage;

    cmd[0] = STLINK_GET_TARGET_VOLTAGE;

    if(usb_cmd_send(sl, 8, CMD_CHECK_REP_LEN, "GET_TARGET_VOLTAGE") != 0) { return (-1); }

    // decoded unsigned: a byte promoted to int and shifted into the sign bit is undefined
    factor = stlink_buf_read_u32(sl->q_buf, 0);
    reading = stlink_buf_read_u32(sl->q_buf, 4);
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
  */
int32_t _stlink_usb_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    // On targets that live on a non-default AP (e.g. STM32H5 on AP1) the native
    // READDEBUGREG path does not honour the selected AP. The debug registers are
    // memory-mapped in the PPB, so route the access through the MEM-AP instead.
    // The same applies to secure transfers, as READDEBUGREG does not take a CSW.
    if (sl->ap || mem_ap_csw(sl, addr)) {
        if (_stlink_usb_read_mem32(sl, addr, 4) != 0) { return (-1); }
        *data = stlink_buf_read_u32(sl->q_buf, 0);
        return (0);
    }

    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 8);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_READDEBUGREG;
    stlink_buf_write_u32(&cmd[2], addr);

    if(usb_cmd_send(sl, 8, CMD_CHECK_RETRY, "READDEBUGREG") != 0) { return (-1); }

    *data = stlink_buf_read_u32(sl->q_buf, 4);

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
  */
int32_t _stlink_usb_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    // See _stlink_usb_read_debug32: route via the MEM-AP when not on AP0
    // or when a secure transfer is required.
    if (sl->ap || mem_ap_csw(sl, addr)) {
        stlink_buf_write_u32(sl->q_buf, data);
        return (_stlink_usb_write_mem32(sl, addr, 4));
    }

    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_WRITEDEBUGREG;
    stlink_buf_write_u32(&cmd[2], addr);
    stlink_buf_write_u32(&cmd[6], data);

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "WRITEDEBUGREG"));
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
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 12);
    ssize_t ret;

    cmd[0] = STLINK_DEBUG_COMMAND;

    if(sl->version.flags & STLINK_F_HAS_GETLASTRWSTATUS2) {
        cmd[1] = STLINK_DEBUG_APIV2_GETLASTRWSTATUS2;
        ret = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, rdata, 12, check_error, "GETLASTRWSTATUS2");
    } else {
        cmd[1] = STLINK_DEBUG_APIV2_GETLASTRWSTATUS;
        ret = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, rdata, 2, check_error, "GETLASTRWSTATUS");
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
        uint32_t delay_us = STLINK_USB_WAIT_DELAY_US(*retry);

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
  */
int32_t _stlink_usb_write_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    struct stlink_libusb * const slu = sl->backend_data;
    uint32_t retry = 0;
    int32_t ret;

    do {
        unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_TO_DEV, len);

        cmd[0] = STLINK_DEBUG_COMMAND;
        cmd[1] = STLINK_DEBUG_WRITEMEM_32BIT;
        stlink_buf_write_u32(&cmd[2], addr);
        stlink_buf_write_u16(&cmd[6], len);
        cmd[8] = sl->ap; // access port selector (0 = AP0)
        fill_mem_ap_csw(sl, &cmd[9], addr);
        ret = send_only(sl, 0, sl->c_buf, slu->cmd_len, "WRITEMEM_32BIT");

        if(ret == -1) { return (ret); }

        ret = send_only(sl, 1, sl->q_buf, len, "WRITEMEM_32BIT");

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
  * @note   A length above the limit is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()).
  */
int32_t _stlink_usb_write_mem8(stlink_t *sl, uint32_t addr, uint16_t len) {
    struct stlink_libusb * const slu = sl->backend_data;
    uint32_t retry = 0;
    int32_t ret;

    if(len > ((sl->version.flags & STLINK_F_HAS_RW8_512BYTES) ? 512 : 64)) {
        ELOG("WRITEMEM_8BIT: bulk packet limits exceeded (data len %d byte)\n", len);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    do {
        unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_TO_DEV, 0);

        cmd[0] = STLINK_DEBUG_COMMAND;
        cmd[1] = STLINK_DEBUG_WRITEMEM_8BIT;
        stlink_buf_write_u32(&cmd[2], addr);
        stlink_buf_write_u16(&cmd[6], len);
        cmd[8] = sl->ap; // access port selector (0 = AP0)
        fill_mem_ap_csw(sl, &cmd[9], addr);
        ret = send_only(sl, 0, sl->c_buf, slu->cmd_len, "WRITEMEM_8BIT");

        if(ret == -1) { return (ret); }

        ret = send_only(sl, 1, sl->q_buf, len, "WRITEMEM_8BIT");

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
  */
int32_t _stlink_usb_current_mode(stlink_t * sl) {
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_GET_CURRENT_MODE;

    if(usb_cmd_send(sl, 2, CMD_CHECK_NO, "GET_CURRENT_MODE") != 0) { return (-1); }

    return (sl->q_buf[0]);
}

/**
  * @brief  Read the id of the debug port into stlink_t::core_id (libusb
  *         backend, stlink_backend_t::core_id).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  */
int32_t _stlink_usb_core_id(stlink_t * sl) {
    const bool v1 = (sl->version.jtag_api == STLINK_JTAG_API_V1);
    const uint32_t rep_len = v1 ? 4 : 12;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, rep_len);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = v1 ? STLINK_DEBUG_READCOREID : STLINK_DEBUG_APIV2_READ_IDCODES;

    if(usb_cmd_send(sl, rep_len, CMD_CHECK_STATUS, "READ_IDCODES") != 0) { return (-1); }

    // API V1: the id from offset 0; V2: status at offset 0, the id from offset 4
    sl->core_id = stlink_buf_read_u32(sl->q_buf, v1 ? 0 : 4);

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
  */
int32_t _stlink_usb_status(stlink_t * sl) {
    // Use _stlink_usb_status_v2() for STLINK_JTAG_API_V2 (and STLINK_JTAG_API_V3)
    if(sl->version.jtag_api != STLINK_JTAG_API_V1) { return (_stlink_usb_status_v2(sl)); }

    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);
    ssize_t size;

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_GETSTATUS;
    size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, 2, CMD_CHECK_NO, "GETSTATUS");

    if(size > 1 && sl->q_buf[0] == STLINK_CORE_RUNNING) {
        sl->core_stat = TARGET_RUNNING;
    } else if(size > 1 && sl->q_buf[0] == STLINK_CORE_HALTED) {
        sl->core_stat = TARGET_HALTED;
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
  */
int32_t _stlink_usb_force_debug(stlink_t *sl) {
    if(sl->version.jtag_api != STLINK_JTAG_API_V1) {
        return (_stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT |
                                                                STM32_REG_DHCSR_C_DEBUGEN));
    }

    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_FORCEDEBUG;

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "FORCEDEBUG"));
}

/**
  * @brief  Switch the ST-LINK to SWD debug mode (libusb backend,
  *         stlink_backend_t::enter_swd_mode).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  * @note   If no target answers (STLINK_DEBUG_ERR_GET_IDCODE), the wiring
  *         hint is logged.
  */
int32_t _stlink_usb_enter_swd_mode(stlink_t * sl) {
    const bool v1 = (sl->version.jtag_api == STLINK_JTAG_API_V1);
    const uint32_t rep_len = v1 ? 0 : 2;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, rep_len);
    int32_t ret;

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = v1 ? STLINK_DEBUG_APIV1_ENTER : STLINK_DEBUG_APIV2_ENTER;
    cmd[2] = STLINK_DEBUG_ENTER_SWD;
    sl->q_buf[0] = 0; // status byte of the reply, checked below
    ret = usb_cmd_send(sl, rep_len, CMD_CHECK_RETRY, "ENTER_SWD");

    // the probe could not read the DP IDCODE: tell the user why entering SWD mode failed
    if(ret != 0 && rep_len > 0 && sl->q_buf[0] == STLINK_DEBUG_ERR_GET_IDCODE) {
        ELOG("No target answered on SWD: check target power, the target voltage connection (VCC sense) "
             "and the SWDIO, SWCLK and GND wiring\n");
    }

    return (ret);
}

/**
  * @brief  Select and initialise an access port (libusb backend,
  *         stlink_backend_t::init_ap).
  * @param  sl Pointer to the stlink context
  * @param  ap Number of the access port (MEM-AP)
  * @retval 0 on success, -1 on error or if the ST-LINK has no STLINK_F_HAS_AP_INIT
  * @note   Required for targets whose debug and memory access is not on the
  *         default AP0 (e.g. STM32H5 uses AP1).
  * @note   Without STLINK_F_HAS_AP_INIT STLINK_ERR_UNSUPPORTED is recorded (see
  *         stlink_last_error()).
  */
int32_t _stlink_usb_init_ap(stlink_t * sl, uint8_t ap) {
    if(!(sl->version.flags & STLINK_F_HAS_AP_INIT)) {
        DLOG("ST-LINK firmware cannot initialise an access port\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_INIT_AP;
    cmd[2] = ap;

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "INIT_AP"));
}

/**
  * @brief  Leave the DFU mode of the ST-LINK (libusb backend,
  *         stlink_backend_t::exit_dfu_mode).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on a transport error
  */
int32_t _stlink_usb_exit_dfu_mode(stlink_t* sl) {
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 0);

    cmd[0] = STLINK_DFU_COMMAND;
    cmd[1] = STLINK_DFU_EXIT;

    return (usb_cmd_send(sl, 0, CMD_CHECK_NO, "DFU_EXIT"));
}


/**
  * @brief  Send the system reset command of the ST-LINK (libusb backend,
  *         stlink_backend_t::reset).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  */
int32_t _stlink_usb_reset(stlink_t * sl) {
    const bool v1 = (sl->version.jtag_api == STLINK_JTAG_API_V1);
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = v1 ? STLINK_DEBUG_APIV1_RESETSYS : STLINK_DEBUG_APIV2_RESETSYS; // V2 and V3 share the command

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "RESETSYS"));
}

/**
  * @brief  Drive the NRST pin (libusb backend, stlink_backend_t::jtag_reset).
  * @param  sl    Pointer to the stlink context
  * @param  value STLINK_DEBUG_APIV2_DRIVE_NRST_LOW or STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH
  * @retval 0 on success, -1 on error
  */
int32_t _stlink_usb_jtag_reset(stlink_t * sl, int32_t value) {
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_DRIVE_NRST;
    cmd[2] = value;

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "DRIVE_NRST"));
}


/**
  * @brief  Execute a single instruction on the halted core (libusb backend,
  *         stlink_backend_t::step).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error (of the last DHCSR write with debug API
  *         V2 and V3)
  * @note   Debug API V2 and V3 emulate the step command of API V1 by DHCSR
  *         writes.
  */
int32_t _stlink_usb_step(stlink_t* sl) {
    if(sl->version.jtag_api != STLINK_JTAG_API_V1) {
        // emulates the JTAG v1 API by using DHCSR
        _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT |
                                                        STM32_REG_DHCSR_C_MASKINTS | STM32_REG_DHCSR_C_DEBUGEN);
        _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_STEP |
                                                        STM32_REG_DHCSR_C_MASKINTS | STM32_REG_DHCSR_C_DEBUGEN);
        return _stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_HALT |
                                                               STM32_REG_DHCSR_C_DEBUGEN);
    }

    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_STEPCORE;

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "STEPCORE"));
}

/**
  * @brief  Resume execution of the core (libusb backend, stlink_backend_t::run).
  * @param  sl   Pointer to the stlink context
  * @param  type RUN_NORMAL, or RUN_FLASH_LOADER to keep interrupts masked
  *              (debug API V2 and V3)
  * @retval 0 on success, -1 on error
  * @note   Debug API V2 and V3 write DHCSR, API V1 sends STLINK_DEBUG_RUNCORE.
  */
int32_t _stlink_usb_run(stlink_t* sl, enum run_type type) {
    if(sl->version.jtag_api != STLINK_JTAG_API_V1) {
        return (_stlink_usb_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_DEBUGEN |
                    ((type==RUN_FLASH_LOADER)?STM32_REG_DHCSR_C_MASKINTS:0)));
    }

    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_RUNCORE;

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "RUNCORE"));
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
  */
int32_t _stlink_usb_set_swdclk(stlink_t* sl, int32_t clk_freq) {
    // SWD clock frequencies of the ST-LINK/V2 and V2-1
    static const struct swd_speed swdclk_v2[] = {
        {    5, STLINK_SWDCLK_5KHZ_DIVISOR   }, {   15, STLINK_SWDCLK_15KHZ_DIVISOR  },
        {   25, STLINK_SWDCLK_25KHZ_DIVISOR  }, {   50, STLINK_SWDCLK_50KHZ_DIVISOR  },
        {  100, STLINK_SWDCLK_100KHZ_DIVISOR }, {  125, STLINK_SWDCLK_125KHZ_DIVISOR },
        {  240, STLINK_SWDCLK_240KHZ_DIVISOR }, {  480, STLINK_SWDCLK_480KHZ_DIVISOR },
        {  950, STLINK_SWDCLK_950KHZ_DIVISOR }, { 1200, STLINK_SWDCLK_1P2MHZ_DIVISOR },
        { 1800, STLINK_SWDCLK_1P8MHZ_DIVISOR }, { 4000, STLINK_SWDCLK_4MHZ_DIVISOR   },
    };
    unsigned char *cmd;

    if(!(sl->version.flags & STLINK_F_HAS_SWD_SET_FREQ)) {
        if(clk_freq) { WLOG("ST-Link firmware does not support frequency setup\n"); }
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    // the command set differs between ST-LINK/V2 and STLINK-V3
    if(sl->version.jtag_api != STLINK_JTAG_API_V3) {
        uint16_t clk_divisor = STLINK_SWDCLK_1P8MHZ_DIVISOR; // default frequency

        if(clk_freq) {
            clk_divisor = swdclk_v2[_stlink_match_speed_map(swdclk_v2, STLINK_ARRAY_SIZE(swdclk_v2), clk_freq)].divisor;
        }

        cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);
        cmd[0] = STLINK_DEBUG_COMMAND;
        cmd[1] = STLINK_DEBUG_APIV2_SWD_SET_FREQ;
        stlink_buf_write_u16(&cmd[2], clk_divisor);

        return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "SWD_SET_FREQ"));
    }

    // STLINK-V3: select one of the frequencies the firmware reports, unused entries stay 0
    struct swd_speed map[STLINK_V3_MAX_FREQ_NB] = { { 0, 0 } };

    cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 16);
    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV3_GET_COM_FREQ;
    cmd[2] = 0; // SWD mode

    if(usb_cmd_send(sl, 52, CMD_CHECK_STATUS, "GET_COM_FREQ") != 0) { return (-1); }

    int32_t speeds_size = sl->q_buf[8];

    if(speeds_size > STLINK_V3_MAX_FREQ_NB) { speeds_size = STLINK_V3_MAX_FREQ_NB; }

    for(int32_t i = 0; i < speeds_size; i++) { map[i].khz = stlink_buf_read_u32(sl->q_buf, 12 + 4 * i); }

    if(!clk_freq) { clk_freq = 1000; } // set default frequency

    int32_t speed_index = _stlink_match_speed_map(map, STLINK_ARRAY_SIZE(map), clk_freq);

    if(speed_index < 0) {
        ELOG("GET_COM_FREQ: the ST-LINK reports no SWD frequency\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 16);
    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV3_SET_COM_FREQ;
    cmd[2] = 0; // SWD mode
    stlink_buf_write_u32(&cmd[4], map[speed_index].khz);

    return (usb_cmd_send(sl, 8, CMD_CHECK_STATUS, "SET_COM_FREQ"));
}

/**
  * @brief  Send the debug exit command to the ST-LINK (libusb backend,
  *         stlink_backend_t::exit_debug_mode).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on a transport error
  */
int32_t _stlink_usb_exit_debug_mode(stlink_t *sl) {
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 0);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_EXIT;

    return (usb_cmd_send(sl, 0, CMD_CHECK_NO, "DEBUG_EXIT"));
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
    uint32_t retry = 0;
    ssize_t size;
    int32_t ret;

    do {
        unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, len);

        cmd[0] = STLINK_DEBUG_COMMAND;
        cmd[1] = STLINK_DEBUG_READMEM_32BIT;
        stlink_buf_write_u32(&cmd[2], addr);
        stlink_buf_write_u16(&cmd[6], len);
        cmd[8] = sl->ap; // access port selector (0 = AP0)
        fill_mem_ap_csw(sl, &cmd[9], addr);
        size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, len, CMD_CHECK_NO, "READMEM_32BIT");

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
  */
int32_t _stlink_usb_read_all_regs(stlink_t *sl, struct stlink_reg *regp) {
    struct stlink_libusb * const slu = sl->backend_data;
    const bool v1 = (sl->version.jtag_api == STLINK_JTAG_API_V1);
    const uint32_t rep_len = v1 ? 84 : 88;
    const int32_t reg_offset = v1 ? 0 : 4; // V1: registers from offset 0; V2: status at offset 0, registers from 4
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, rep_len);
    ssize_t size;

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = v1 ? STLINK_DEBUG_APIV1_READALLREGS : STLINK_DEBUG_APIV2_READALLREGS;
    cmd[2] = sl->ap; // access port selector (0 = AP0)
    size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, rep_len, CMD_CHECK_STATUS, "READALLREGS");

    if(size < 0) {
        return (-1);
    }

    sl->q_len = (int32_t) size;
    stlink_print_data(sl);

    for(int32_t i = 0; i < 16; i++) { regp->r[i] = stlink_buf_read_u32(sl->q_buf, reg_offset + i * 4); }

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
  * @retval 0 on success, -1 on error or if @p r_idx is out of range (recorded as
  *         STLINK_ERR_PARAM, see stlink_last_error())
  */
int32_t _stlink_usb_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    if(r_idx < 0 || r_idx > 20) {
        ELOG("Register index must be in [0..20]\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    struct stlink_libusb * const slu = sl->backend_data;
    const bool v1 = (sl->version.jtag_api == STLINK_JTAG_API_V1);
    const uint32_t rep_len = v1 ? 4 : 8;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, rep_len);
    ssize_t size;
    uint32_t r;

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = v1 ? STLINK_DEBUG_APIV1_READREG : STLINK_DEBUG_APIV2_READREG;
    cmd[2] = (uint8_t) r_idx;
    cmd[3] = sl->ap; // access port selector, after the register index (0 = AP0)
    size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, rep_len, CMD_CHECK_RETRY, "READREG");

    if(size < 0) {
        return (-1);
    }

    sl->q_len = (int32_t) size;
    stlink_print_data(sl);
    r = stlink_buf_read_u32(sl->q_buf, v1 ? 0 : 4); // V1: value at offset 0; V2: status at offset 0, value at 4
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
        regp->rw = r;
        break;
    case 20:
        regp->rw2 = r;
        break;
    default:
        regp->r[r_idx] = r;
    }

    return (0);
}

/**
  * @brief  Read a special or FPU register through DCRSR/DCRDR (libusb backend,
  *         stlink_backend_t::read_unsupported_reg), see the ARMv7-M Architecture
  *         Reference Manual.
  * @param  sl    Pointer to the stlink context
  * @param  r_idx Register number of the DCRSR: 0x14 (CONTROL, FAULTMASK, BASEPRI,
  *               PRIMASK), 0x21 (FPSCR), 0x40..0x5F (S0..S31)
  * @param  regp  Receives the value(s) in the matching field(s), unchanged on error
  * @retval 0 on success, -1 on error or for another @p r_idx (recorded as
  *         STLINK_ERR_PARAM, see stlink_last_error())
  */
int32_t _stlink_usb_read_unsupported_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    uint32_t r;
    int32_t ret;

    if(r_idx != 0x14 && r_idx != 0x21 && (r_idx < 0x40 || r_idx > 0x5F)) {
        ELOG("Invalid special register number %#x\n", (uint32_t) r_idx);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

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
  */
int32_t _stlink_usb_write_reg(stlink_t *sl, uint32_t reg, int32_t idx) {
    const bool v1 = (sl->version.jtag_api == STLINK_JTAG_API_V1);
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = v1 ? STLINK_DEBUG_APIV1_WRITEREG : STLINK_DEBUG_APIV2_WRITEREG;
    cmd[2] = idx;
    stlink_buf_write_u32(&cmd[3], reg);
    cmd[7] = sl->ap; // access port selector, after the register data (0 = AP0)

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "WRITEREG"));
}

/**
  * @brief  Start the SWO trace capture of the ST-LINK (libusb backend,
  *         stlink_backend_t::trace_enable).
  * @param  sl        Pointer to the stlink context
  * @param  frequency SWO frequency in Hz
  * @retval 0 on success, -1 on error
  */
int32_t _stlink_usb_enable_trace(stlink_t* sl, uint32_t frequency) {
    const struct stlink_hw_desc *hw = stlink_hw_of(&sl->version);
    uint32_t max_trace_buf_len = (hw != NULL) ? hw->trace_buf_len : 0;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_TO_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_START_TRACE_RX;
    stlink_buf_write_u16(&cmd[2], 2 * max_trace_buf_len);
    stlink_buf_write_u32(&cmd[4], frequency);

    return (usb_cmd_send(sl, 2, CMD_CHECK_STATUS, "START_TRACE_RX"));
}

/**
  * @brief  Stop the SWO trace capture of the ST-LINK (libusb backend,
  *         stlink_backend_t::trace_disable).
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 on error
  */
int32_t _stlink_usb_disable_trace(stlink_t* sl) {
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_TO_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_STOP_TRACE_RX;

    return (usb_cmd_send(sl, 2, CMD_CHECK_STATUS, "STOP_TRACE_RX"));
}

/**
  * @brief  Read the SWO trace data buffered by the ST-LINK (libusb backend,
  *         stlink_backend_t::trace_read).
  * @param  sl   Pointer to the stlink context
  * @param  buf  Receives the trace data
  * @param  size Size of @p buf in bytes
  * @retval the number of bytes read (0 if none were buffered), -1 on error or
  *         if @p buf is too small
  * @note   A reply of wrong length and a failed transfer of the trace data are
  *         recorded as STLINK_ERR_TRANSPORT, a @p buf too small for the
  *         waiting data as STLINK_ERR_PARAM (see stlink_last_error()).
  */
int32_t _stlink_usb_read_trace(stlink_t* sl, uint8_t* buf, uint32_t size) {
    struct stlink_libusb * const slu = sl->backend_data;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_GET_TRACE_NB;
    ssize_t send_size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, 2, CMD_CHECK_NO,
                                         "GET_TRACE_NB");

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
    const uint32_t rep_len = 8;
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, rep_len);
    ssize_t size;

    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_READ_DAP_REG;
    stlink_buf_write_u16(&cmd[2], port);
    stlink_buf_write_u16(&cmd[4], addr);
    size = send_recv_record(sl, slu, 1, sl->c_buf, slu->cmd_len, sl->q_buf, rep_len, CMD_CHECK_RETRY, "READ_DAP_REG");

    if(size < 0) { return (-1); }

    if(size < (ssize_t) rep_len) {
        ELOG("READ_DAP_REG wrong reply length\n");
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    *value = stlink_buf_read_u32(sl->q_buf, 4);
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
    unsigned char *cmd = usb_cmd_begin(sl, SG_DXFER_FROM_DEV, 2);

    DLOG("WRITE_DAP_REG port 0x%04x addr 0x%02x: 0x%08x\n", port, addr, value);
    cmd[0] = STLINK_DEBUG_COMMAND;
    cmd[1] = STLINK_DEBUG_APIV2_WRITE_DAP_REG;
    stlink_buf_write_u16(&cmd[2], port);
    stlink_buf_write_u16(&cmd[4], addr);
    stlink_buf_write_u32(&cmd[6], value);

    return (usb_cmd_send(sl, 2, CMD_CHECK_RETRY, "WRITE_DAP_REG"));
}

/**
  * @brief  Read a register of the debug port or of an access port (contract:
  *         see usb.h).
  * @param  sl    Pointer to the stlink context
  * @param  port  STLINK_DAP_PORT_DP or an access port number
  * @param  addr  Register address
  * @param  value Receives the value
  * @retval 0 on success, -1 on error
  * @note   The access port is initialised as in OpenOCD (stlink_dap_ap_read(),
  *         stlink_dap_open_ap(): "API required to init AP before any AP
  *         access from J28"). OpenOCD keeps track of the initialised access
  *         ports; this function has no state and initialises the port before
  *         every access, as stlink_probe_ap() does for AP1.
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
  * @brief  Write a register of the debug port or of an access port (contract:
  *         see usb.h).
  * @param  sl    Pointer to the stlink context
  * @param  port  STLINK_DAP_PORT_DP or an access port number
  * @param  addr  Register address
  * @param  value Value to write
  * @retval 0 on success, -1 on error
  * @note   As in OpenOCD (stlink_dap_dp_write(), commits 944d3e677 and
  *         d2308da6e): DPBANKSEL is cleared in a value for DP SELECT, as old
  *         firmware cannot switch back to bank 0 and new firmware ignores it,
  *         and CORUNDETECT in a value for DP CTRL/STAT ("ST-Link does not like
  *         that we set CORUNDETECT").
  * @note   The access port is initialised as for a read (stlink_dap_ap_write()
  *         in OpenOCD); DP RDBUFF is read after the write as OpenOCD does
  *         after its queued AP writes (stlink_dap_op_queue_run(), commit
  *         944d3e677).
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

    libusb_set_option(slu->libusb_ctx, LIBUSB_OPTION_LOG_LEVEL, ugly_libusb_log_level(verbose));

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
 */
stlink_t *stlink_open_usb_at(stlink_log_level_t verbose, enum connect_type connect, uint8_t bus, uint8_t address,
                             int32_t freq) {
    stlink_log_open_level(verbose);
    return (stlink_usb_open_device(verbose, connect, NULL, bus, address, freq));
}

/* Argument of a thread of stlink_probe_usb(): the ST-LINK to open and the result */
struct stlink_probe_arg {
    int32_t bus;
    int32_t addr;
    enum connect_type connect;
    int32_t freq;
    bool started; // the thread was created
    stlink_t *res;
};

/**
  * @brief  Private Helper Function
  *         Thread of stlink_probe_usb(): open one ST-LINK by its place on the bus.
  * @param  varg The struct stlink_probe_arg of the ST-LINK, receives the handle
  * @retval None
  */
static void stlink_probe_worker(void *varg) {
    struct stlink_probe_arg *arg = (struct stlink_probe_arg *)varg;
    arg->res = stlink_usb_open_device(0, arg->connect, NULL, arg->bus, arg->addr, arg->freq);
}

/**
  * @brief  Open all ST-LINKs connected via USB and connect to their targets.
  * @param  stdevs  Receives the array of device handles, NULL if libusb fails
  *                 or out of memory
  * @param  connect How to connect to the targets, see stlink_target_connect()
  * @param  freq    SWD frequency in kHz, 0 for the default
  * @retval Number of handles in @p stdevs
  * @note   @p stdevs is set to NULL before anything can fail, so the caller
  *         can pass it to stlink_probe_usb_free() after every return.
  * @note   The ST-LINKs are selected with stlink_usb_variant() in one pass
  *         over the device list, before the first thread starts, so the
  *         warnings of the selection precede the output of the threads. The
  *         arrays have an entry per USB device, an upper bound for the number
  *         of ST-LINKs. Every successful libusb_init() is paired with
  *         libusb_exit().
  */
uint32_t stlink_probe_usb(stlink_t **stdevs[], enum connect_type connect, int32_t freq) {
    libusb_device **devs;
    uint32_t jobs = 0;
    uint32_t slcnt = 0;

    *stdevs = NULL;

    if(libusb_init(NULL) < 0) { return (0); }

    ssize_t cnt = libusb_get_device_list(NULL, &devs);

    if(cnt < 0) {
        libusb_exit(NULL);
        return (0);
    }

    stlink_t **sldevs = calloc((size_t) cnt, sizeof(*sldevs));
    struct stlink_probe_arg *args = calloc((size_t) cnt, sizeof(*args));
    stlink_thread_t *threads = calloc((size_t) cnt, sizeof(*threads));

    if(!sldevs || !args || !threads) {
        free(sldevs);
        sldevs = NULL;
        goto out;
    }

    /* Select the ST-LINKs */
    for(ssize_t i = 0; i < cnt; i++) {
        struct libusb_device_descriptor desc;
        int32_t ret = libusb_get_device_descriptor(devs[i], &desc);

        if(ret < 0) {
            WLOG("failed to get libusb device descriptor (libusb error: %d)\n", ret);
            break;
        }

        if(stlink_usb_variant(&desc) == NULL) {
            if(desc.idVendor == STLINK_USB_VID_ST) {
                WLOG("skipping ST device : %#04x:%#04x)\n", desc.idVendor, desc.idProduct);
            }

            continue;
        }

        args[jobs].bus = libusb_get_bus_number(devs[i]);
        args[jobs].addr = libusb_get_device_address(devs[i]);
        args[jobs].connect = connect;
        args[jobs].freq = freq;
        jobs++;
    }

    /* Open them in parallel, one thread per ST-LINK */
    for(uint32_t n = 0; n < jobs; n++) {
        int32_t rc = stlink_thread_create(&threads[n], stlink_probe_worker, &args[n]);

        args[n].started = (rc == 0);

        if(rc != 0) { ELOG("Failed to create probe thread (error %d)\n", rc); }
    }

    /* Join threads and collect successful opens */
    for(uint32_t n = 0; n < jobs; n++) {
        if(!args[n].started) { continue; }

        stlink_thread_join(threads[n]);

        if(args[n].res) {
            sldevs[slcnt++] = args[n].res;
        } else {
            ELOG("Failed to open device %03d:%03d\n", args[n].bus, args[n].addr);
        }
    }

out:
    free(args);
    free(threads);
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
  *         the application alone.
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
