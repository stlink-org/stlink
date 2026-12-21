/**
  ******************************************************************************
  * @file             usb.h
  * @brief            USB commands & interaction with ST-LINK devices
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef USB_H
#define USB_H

#if !defined(_MSC_VER)
#include <sys/time.h>
#endif // _MSC_VER

#if defined(_WIN32)
#include <windows.h>
#endif // _WIN32

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <unistd.h>

#include "stlink.h"
#include "stlink_backend.h"
#include "stlink_cmd.h"
#include "stm32_register.h"

#include "libusb_settings.h"
#include "logging.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/** @cond STLINK_INTERNAL */

/**
 * @name USB vendor and product ids of the ST-LINK versions
 * Kept for compatibility. The library itself uses the table of ST-LINK variants
 * in stlink_hw.c, which these macros follow (checked by tests/hw.c).
 */
/** @{ */
#define STLINK_USB_VID_ST                   0x0483
#define STLINK_USB_PID_STLINK               0x3744
#define STLINK_USB_PID_STLINK_32L           0x3748
#define STLINK_USB_PID_STLINK_32L_AUDIO     0x374a // ST-LINK/V2-1 with the "STM32+Audio" firmware
#define STLINK_USB_PID_STLINK_NUCLEO        0x374b // ST-LINK/V2-1
#define STLINK_USB_PID_STLINK_V2_1          0x3752 // ST-LINK/V2-1 without mass storage
#define STLINK_USB_PID_STLINK_V3_USBLOADER  0x374d
#define STLINK_USB_PID_STLINK_V3E_PID       0x374e
#define STLINK_USB_PID_STLINK_V3S_PID       0x374f
#define STLINK_USB_PID_STLINK_V3_2VCP_PID   0x3753
#define STLINK_USB_PID_STLINK_V3_NO_MSD_PID 0x3754
#define STLINK_USB_PID_STLINK_V3P           0x3757

#define STLINK_V1_USB_PID(pid) ((pid) == STLINK_USB_PID_STLINK)

#define STLINK_V2_USB_PID(pid) ((pid) == STLINK_USB_PID_STLINK_32L)

#define STLINK_V2_1_USB_PID(pid) ((pid) == STLINK_USB_PID_STLINK_32L_AUDIO || \
                                  (pid) == STLINK_USB_PID_STLINK_NUCLEO || \
                                  (pid) == STLINK_USB_PID_STLINK_V2_1)

#define STLINK_V3_USB_PID(pid) ((pid) == STLINK_USB_PID_STLINK_V3_USBLOADER || \
                                (pid) == STLINK_USB_PID_STLINK_V3E_PID || \
                                (pid) == STLINK_USB_PID_STLINK_V3S_PID || \
                                (pid) == STLINK_USB_PID_STLINK_V3_2VCP_PID || \
                                (pid) == STLINK_USB_PID_STLINK_V3_NO_MSD_PID || \
                                (pid) == STLINK_USB_PID_STLINK_V3P)

#define STLINK_SUPPORTED_USB_PID(pid) (STLINK_V1_USB_PID(pid) || \
                                       STLINK_V2_USB_PID(pid) || \
                                       STLINK_V2_1_USB_PID(pid) || \
                                       STLINK_V3_USB_PID(pid))

#define STLINK_SG_SIZE 31
#define STLINK_CMD_SIZE 16

enum SCSI_Generic_Direction {SG_DXFER_TO_DEV = 0, SG_DXFER_FROM_DEV = 0x80};
/** @} */

/** Private data of the libusb backend (stlink_t::backend_data) */
struct stlink_libusb {
    libusb_context* libusb_ctx;
    libusb_device_handle* usb_handle;
    uint32_t ep_req;
    uint32_t ep_rep;
    uint32_t ep_trace;
    int32_t protocol;
    uint32_t sg_transfer_idx;
    uint32_t cmd_len;
};

/**
 * @name Implementation of the libusb backend
 * The functions behind stlink_backend_t for the libusb backend, see there for
 * their contract. Exported only because they are not static; use the stlink_*
 * functions instead.
 */
/** @{ */
// static inline uint32_t le_to_h_u32(const uint8_t* buf);
// static int32_t _stlink_match_speed_map(const uint32_t *map, uint32_t map_size, uint32_t khz);
/** libusb backend: implementation of stlink_backend_t::close. */
void _stlink_usb_close(stlink_t* sl);
/** Send a command to the ST-LINK and receive the reply (transport of the libusb backend). */
ssize_t send_recv(struct stlink_libusb* handle, int32_t terminate, unsigned char* txbuf, uint32_t txsize,
                    unsigned char* rxbuf, uint32_t rxsize, int32_t check_error, const char *cmd);
// static inline int32_t send_only(struct stlink_libusb* handle, int32_t terminate, unsigned char* txbuf,
//                                  uint32_t txsize, const char *cmd);
// static int32_t fill_command(stlink_t * sl, enum SCSI_Generic_Direction dir, uint32_t len);
/** libusb backend: implementation of stlink_backend_t::version. */
int32_t _stlink_usb_version(stlink_t *sl);
/** libusb backend: implementation of stlink_backend_t::target_voltage. */
int32_t _stlink_usb_target_voltage(stlink_t *sl);
/** libusb backend: implementation of stlink_backend_t::read_debug32. */
int32_t _stlink_usb_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data);
/** libusb backend: implementation of stlink_backend_t::write_debug32. */
int32_t _stlink_usb_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data);
// static int32_t get_last_rw_status(stlink_t *sl, unsigned char *rdata, int32_t check_error);
// static int32_t mem_access_status(stlink_t *sl, uint32_t *retry);
/** Read the status of the last memory read/write command, the reply overwrites stlink_t::q_buf (libusb backend helper). */
int32_t _stlink_usb_get_rw_status(stlink_t *sl);
/** libusb backend: implementation of stlink_backend_t::write_mem32. */
int32_t _stlink_usb_write_mem32(stlink_t *sl, uint32_t addr, uint16_t len);
/** libusb backend: implementation of stlink_backend_t::write_mem8. */
int32_t _stlink_usb_write_mem8(stlink_t *sl, uint32_t addr, uint16_t len);
/** libusb backend: implementation of stlink_backend_t::current_mode. */
int32_t _stlink_usb_current_mode(stlink_t * sl);
/** libusb backend: implementation of stlink_backend_t::core_id. */
int32_t _stlink_usb_core_id(stlink_t * sl);
/** Read the core state from DHCSR (debug API V2/V3), used by the status operation of the libusb backend. */
int32_t _stlink_usb_status_v2(stlink_t *sl);
/** libusb backend: implementation of stlink_backend_t::status. */
int32_t _stlink_usb_status(stlink_t * sl);
/** libusb backend: implementation of stlink_backend_t::force_debug. */
int32_t _stlink_usb_force_debug(stlink_t *sl);
/** libusb backend: implementation of stlink_backend_t::enter_swd_mode. */
int32_t _stlink_usb_enter_swd_mode(stlink_t * sl);
/** libusb backend: implementation of stlink_backend_t::init_ap. */
int32_t _stlink_usb_init_ap(stlink_t * sl, uint8_t ap);
/** libusb backend: implementation of stlink_backend_t::exit_dfu_mode. */
int32_t _stlink_usb_exit_dfu_mode(stlink_t* sl);
/** libusb backend: implementation of stlink_backend_t::reset. */
int32_t _stlink_usb_reset(stlink_t * sl);
/** libusb backend: implementation of stlink_backend_t::jtag_reset. */
int32_t _stlink_usb_jtag_reset(stlink_t * sl, int32_t value);
/** libusb backend: implementation of stlink_backend_t::step. */
int32_t _stlink_usb_step(stlink_t* sl);
/** libusb backend: implementation of stlink_backend_t::run. */
int32_t _stlink_usb_run(stlink_t* sl, enum run_type type);
/** libusb backend: implementation of stlink_backend_t::set_swdclk. */
int32_t _stlink_usb_set_swdclk(stlink_t* sl, int32_t clk_freq);
/** libusb backend: implementation of stlink_backend_t::exit_debug_mode. */
int32_t _stlink_usb_exit_debug_mode(stlink_t *sl);
/** libusb backend: implementation of stlink_backend_t::read_mem32. */
int32_t _stlink_usb_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len);
/** libusb backend: implementation of stlink_backend_t::read_all_regs. */
int32_t _stlink_usb_read_all_regs(stlink_t *sl, struct stlink_reg *regp);
/** libusb backend: implementation of stlink_backend_t::read_reg. */
int32_t _stlink_usb_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp);
/** libusb backend: implementation of stlink_backend_t::read_unsupported_reg. */
int32_t _stlink_usb_read_unsupported_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp);
/** libusb backend: implementation of stlink_backend_t::read_all_unsupported_regs. */
int32_t _stlink_usb_read_all_unsupported_regs(stlink_t *sl, struct stlink_reg *regp);
/** libusb backend: implementation of stlink_backend_t::write_unsupported_reg. */
int32_t _stlink_usb_write_unsupported_reg(stlink_t *sl, uint32_t val, int32_t r_idx, struct stlink_reg *regp);
/** libusb backend: implementation of stlink_backend_t::write_reg. */
int32_t _stlink_usb_write_reg(stlink_t *sl, uint32_t reg, int32_t idx);
/** libusb backend: implementation of stlink_backend_t::trace_enable. */
int32_t _stlink_usb_enable_trace(stlink_t* sl, uint32_t frequency);
/** libusb backend: implementation of stlink_backend_t::trace_disable. */
int32_t _stlink_usb_disable_trace(stlink_t* sl);
/** libusb backend: implementation of stlink_backend_t::trace_read. */
int32_t _stlink_usb_read_trace(stlink_t* sl, uint8_t* buf, uint32_t size);

/** @} */

// static stlink_backend_t _stlink_usb_backend = { };

/**
 * Read the serial number of an ST-LINK as hex string.
 *
 * Repairs the 12 byte binary serial reported by some ST-LINK firmware versions.
 *
 * @ingroup api_internal
 * @param handle open libusb device
 * @param desc   its device descriptor
 * @param serial receives the serial, at least STLINK_SERIAL_BUFFER_SIZE bytes; empty on error
 * @return       the length of the serial (STLINK_SERIAL_LENGTH for a valid serial), 0 on error
 */
uint32_t stlink_serial(struct libusb_device_handle *handle, struct libusb_device_descriptor *desc, char *serial);

/** @endcond */

/**
 * @addtogroup api_device
 * @{
 */

/**
 * Open an ST-LINK connected via USB and connect to its target.
 *
 * Opens the ST-LINK with the given serial number, or the first one found. Reads
 * its version, leaves the DFU mode if necessary, sets the SWD frequency and
 * connects to the target with stlink_target_connect(), which identifies the
 * target and fills the target description in the handle (flash, SRAM, option
 * bytes). ST-LINK/V1, V2, V2-1 and V3 are supported.
 *
 * Sets the log level to @p verbose, unless the application has set one with
 * stlink_log_set_level(). Call stlink_init_chipids() before, otherwise the target
 * cannot be identified.
 *
 * @note A handle is also returned if the target could not be identified (e.g.
 *       no target connected, unknown chip). stlink_t::flash_size is 0 then.
 *
 * @param verbose log level, see stlink_log_set_level()
 * @param connect how to connect to the target, see stlink_target_connect()
 * @param serial  serial number of the ST-LINK to open (hex string, as
 *                stlink_t::serial), or NULL or "" for the first ST-LINK found
 * @param freq    SWD frequency in kHz, 0 for the default (see stlink_set_swdclk())
 * @return        the device handle, to be released with stlink_close(), or NULL if no
 *                matching ST-LINK was found or it could not be opened (e.g. in use)
 */
STLINK_API
stlink_t *stlink_open_usb(enum ugly_loglevel verbose, enum connect_type connect, char serial[STLINK_SERIAL_BUFFER_SIZE], int32_t freq);

/**
 * Open the ST-LINK at a place on the USB and connect to its target.
 *
 * As stlink_open_usb(), but the ST-LINK is selected by the number of its USB
 * bus and its address on that bus, as listed by stlink_list_usb()
 * (stlink_usb_info::bus and stlink_usb_info::address), instead of by its
 * serial number. Bus and address are known without opening a device, so no
 * other USB device is opened.
 *
 * @code
 * struct stlink_usb_info *list = NULL;
 * stlink_t *sl = NULL;
 *
 * if(stlink_list_usb(&list) > 0) {
 *     sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, list->bus, list->address, 0);
 * }
 *
 * stlink_list_usb_free(&list);
 * @endcode
 *
 * @note The address changes when the device is reconnected: take bus and
 *       address from a recent stlink_list_usb().
 * @note As with stlink_open_usb(), the serial number is read after opening the
 *       ST-LINK (stlink_t::serial); an ST-LINK whose serial cannot be read is
 *       not opened.
 *
 * @param verbose log level, see stlink_open_usb()
 * @param connect how to connect to the target, see stlink_target_connect()
 * @param bus     number of the USB bus (stlink_usb_info::bus)
 * @param address address of the ST-LINK on that bus (stlink_usb_info::address)
 * @param freq    SWD frequency in kHz, 0 for the default (see stlink_set_swdclk())
 * @return        the device handle, to be released with stlink_close(), or NULL if
 *                there is no supported ST-LINK at @p bus and @p address or it
 *                could not be opened (e.g. in use); stlink_last_error() gives
 *                STLINK_ERR_PARAM for the NULL handle
 */
STLINK_API
stlink_t *stlink_open_usb_at(stlink_log_level_t verbose, enum connect_type connect, uint8_t bus, uint8_t address,
                             int32_t freq);
// static uint32_t stlink_probe_usb_devs(libusb_device **devs, stlink_t **sldevs[], enum connect_type connect, int32_t freq);

/**
 * Open all ST-LINKs connected via USB and connect to their targets.
 *
 * Every supported ST-LINK is opened as with stlink_open_usb() (in parallel
 * threads), devices that cannot be opened are skipped.
 *
 * @param stdevs  receives an array of device handles; release it with
 *                stlink_probe_usb_free(), also if no device was found. Set to
 *                NULL if libusb fails or out of memory.
 * @param connect how to connect to the targets, see stlink_target_connect()
 * @param freq    SWD frequency in kHz, 0 for the default
 * @return        the number of handles in @p stdevs
 */
STLINK_API
uint32_t stlink_probe_usb(stlink_t **stdevs[], enum connect_type connect, int32_t freq);

/**
 * Close all devices returned by stlink_probe_usb() and free the array.
 * @param stdevs the array from stlink_probe_usb(), set to NULL; NULL or a
 *               pointer to NULL does nothing
 * @param size   number of handles in the array, may be 0
 */
STLINK_API
void stlink_probe_usb_free(stlink_t **stdevs[], uint32_t size);

/**
 * Maximum number of entries of stlink_usb_info::port_path: the depth of the
 * USB topology is limited to 7 by the USB 3.0 specification (documentation of
 * libusb_get_port_numbers()).
 */
#define STLINK_USB_PORT_PATH_MAX 7

/**
 * @brief ST-LINK connected via USB: an entry of the list from stlink_list_usb().
 *
 * Contains only what is known without connecting to the ST-LINK: its USB
 * device descriptor, its place on the bus and its serial number.
 *
 * @note  The entries are allocated by stlink_list_usb() and released with
 *        stlink_list_usb_free(); applications reach them only through the
 *        pointers of the list. Later versions may therefore append fields at
 *        the end of the structure without breaking the binary interface.
 *        Applications must not allocate entries themselves or depend on
 *        sizeof(struct stlink_usb_info).
 */
struct stlink_usb_info {
    /** next ST-LINK, NULL at the end of the list */
    struct stlink_usb_info *next;
    /** serial number as hex string (as stlink_t::serial), empty if it could not be read */
    char serial[STLINK_SERIAL_BUFFER_SIZE];
    /** USB vendor id (0x0483) */
    uint16_t vid;
    /** USB product id */
    uint16_t pid;
    /** generation, numbered as stlink_version_t::stlink_v: 1, 2 (ST-LINK/V2 and V2-1) or 3 */
    uint32_t stlink_v;
    /** name of the variant, e.g. "ST-LINK/V2-1 (no mass storage)"; constant string of the library, for display */
    const char *name;
    /** number of the USB bus */
    uint8_t bus;
    /** address of the device on the bus, changes when the device is reconnected */
    uint8_t address;
    /**
     * port numbers from the root hub to the ST-LINK (libusb_get_port_numbers()),
     * port_path_len entries: the path through the hubs. Unlike the address,
     * which the host assigns anew at each attachment, it stays the same while
     * the ST-LINK is reconnected to the same port.
     */
    uint8_t port_path[STLINK_USB_PORT_PATH_MAX];
    /** number of valid entries in port_path, 0 if libusb could not tell the path */
    uint8_t port_path_len;
};

/**
 * @brief  List the ST-LINKs connected via USB without connecting to them.
 *
 * Unlike stlink_probe_usb(), no ST-LINK command is sent and the targets are not
 * accessed. Each ST-LINK is only opened with libusb to read the serial number
 * from its USB string descriptors (standard requests on the control endpoint);
 * its interface is not claimed. Only supported ST-LINK variants are listed,
 * other USB devices with the vendor id of ST (e.g. the virtual COM port of an
 * STM32 application) are skipped, as by stlink_open_usb() and stlink_probe_usb().
 *
 * To connect to a listed ST-LINK, pass its serial to stlink_open_usb(), or its
 * bus and address to stlink_open_usb_at().
 *
 * @code
 * struct stlink_usb_info *list = NULL;
 *
 * if(stlink_list_usb(&list) > 0) {
 *     for(struct stlink_usb_info *info = list; info != NULL; info = info->next) {
 *         printf("%s %s\n", info->serial, info->name);
 *     }
 * }
 *
 * stlink_list_usb_free(&list);
 * @endcode
 *
 * @param  list receives the list in the order in which libusb reports the
 *              devices, NULL if no ST-LINK was found or on error. Release it
 *              with stlink_list_usb_free().
 * @retval >=0  number of ST-LINKs in @p list
 * @retval -1   @p list is NULL, libusb could not be initialised or could not
 *              list the devices, or out of memory
 * @note   An ST-LINK whose serial cannot be read, e.g. because the application
 *         lacks the access rights, is listed with an empty serial.
 *         stlink_open_usb() cannot open such an ST-LINK; stlink_open_usb_at()
 *         reads the serial as well and fails if it still cannot be read.
 */
STLINK_API
int32_t stlink_list_usb(struct stlink_usb_info **list);

/**
 * @brief  Free the list returned by stlink_list_usb().
 * @param  list the list from stlink_list_usb(), set to NULL; NULL or a pointer
 *              to NULL does nothing
 */
STLINK_API
void stlink_list_usb_free(struct stlink_usb_info **list);

/** @} */

/**
 * @addtogroup api_memory
 * @{
 */

/** Port number of stlink_read_dap_reg() and stlink_write_dap_reg() that selects the debug port (DP) */
#define STLINK_DAP_PORT_DP                 0xffff

/**
 * Highest access port number of stlink_read_dap_reg() and stlink_write_dap_reg()
 * (APSEL of ADIv5). The ST-LINK firmware supports fewer access ports; the limit
 * depends on its version.
 */
#define STLINK_DAP_AP_MAX                  255

/**
 * @brief  Read a register of the debug port (DP) or of an access port (AP) of the target.
 *
 * Sends the DAP register command of the ST-LINK. It reaches registers that the
 * memory functions do not, e.g. the identification of the debug port (DPIDR,
 * address 0x00) or the identification register (IDR, 0xFC) and the control and
 * status word (CSW, 0x00) of an access port.
 *
 * @code
 * uint32_t dpidr, idr;
 *
 * if(stlink_read_dap_reg(sl, STLINK_DAP_PORT_DP, 0x00, &dpidr) == 0 &&
 *    stlink_read_dap_reg(sl, 0, 0xfc, &idr) == 0) {
 *     printf("DPIDR %08x, IDR of AP0 %08x\n", dpidr, idr);
 * }
 * @endcode
 *
 * @param  sl    device handle
 * @param  port  STLINK_DAP_PORT_DP for the debug port, 0..STLINK_DAP_AP_MAX for an access port
 * @param  addr  register address, a multiple of 4 from 0x00 to 0xFC. Access port:
 *               the address within the AP. Debug port: the register in bits 3:2
 *               and the DP bank (DPBANKSEL) in bits 7:4, e.g. 0x24 for TARGETID.
 * @param  value receives the value, unchanged on error
 * @retval 0  on success
 * @retval -1 on error; stlink_last_error() gives STLINK_ERR_UNSUPPORTED if the
 *            handle is not one of the USB backend, the ST-LINK lacks
 *            STLINK_F_HAS_DAP_REG, a DP bank other than 0 is requested without
 *            STLINK_F_HAS_DPBANKSEL or the firmware does not support the access
 *            port number; STLINK_ERR_PARAM for an invalid @p port or @p addr or
 *            a NULL @p value; STLINK_ERR_TARGET if the ST-LINK reports an error
 *            of the debug or access port; STLINK_ERR_TRANSPORT on a USB error
 * @note   Only the USB backend (stlink_open_usb(), stlink_probe_usb()) supports
 *         it; with a handle from stlink_open_remote() or stlink_v1_open() the
 *         function fails with STLINK_ERR_UNSUPPORTED.
 * @note   Needs STLINK_F_HAS_DAP_REG (stlink_t::version): ST-LINK/V2 and V2-1
 *         from firmware J24, all STLINK-V3. The command format and the firmware
 *         thresholds follow OpenOCD. The support on ST-LINK/V2 and V2-1 has not
 *         been verified on hardware.
 * @note   If the firmware has STLINK_F_HAS_AP_INIT, the access port is
 *         initialised before each access, except for a read of its IDR (0xFC).
 * @note   A wait response is retried up to 3 times. After a fault the sticky
 *         error flags of the debug port stay set until they are cleared with a
 *         write to DP ABORT (address 0x00).
 */
STLINK_API
int32_t stlink_read_dap_reg(stlink_t *sl, uint16_t port, uint16_t addr, uint32_t *value);

/**
 * @brief  Write a register of the debug port (DP) or of an access port (AP) of the target.
 *
 * Counterpart of stlink_read_dap_reg(), with the same ports, addresses,
 * requirements and error categories.
 *
 * @param  sl    device handle
 * @param  port  STLINK_DAP_PORT_DP for the debug port, 0..STLINK_DAP_AP_MAX for an access port
 * @param  addr  register address, as for stlink_read_dap_reg()
 * @param  value the value to write
 * @retval 0  on success
 * @retval -1 on error, see stlink_read_dap_reg() for the categories
 * @note   The ST-LINK reports the status of a write to an access port before
 *         the write has completed. The function therefore reads the DP register
 *         RDBUFF (0x0C) afterwards, which reports a failure of the write.
 * @note   Before a write to the debug port, DPBANKSEL (bits 3:0) is cleared in
 *         a value for SELECT (0x08), as the bank is selected with @p addr, and
 *         CORUNDETECT (bit 0) in a value for CTRL/STAT (0x04), which the
 *         ST-LINK does not support.
 * @warning A write to the access port the library uses for its memory accesses
 *          (CSW, TAR) or to DP SELECT can change the result of the following
 *          memory and debug accesses of the library.
 */
STLINK_API
int32_t stlink_write_dap_reg(stlink_t *sl, uint16_t port, uint16_t addr, uint32_t value);

/** @} */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // USB_H
