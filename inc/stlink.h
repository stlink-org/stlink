/**
  ******************************************************************************
  * @file             stlink.h
  * @brief            Common top level stlink interfaces
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef STLINK_H
#define STLINK_H

#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <stdbool.h>

#include "stlink_api.h"
#include "stm32.h"
#include "stm32_flash.h"

#include "version.h"


#ifdef __cplusplus
extern "C" {
#endif

/** Number of elements of a statically sized array (internal helper) */
#define STLINK_ARRAY_SIZE(x) (sizeof(x) / sizeof(x[0]))

/**
 * Size of the data buffer stlink_t::q_buf.
 * Bounds the length of a single stlink_read_mem32(), stlink_write_mem32() or
 * stlink_write_mem8() transfer.
 */
#define Q_BUF_LEN (1024 * 100)

/** State of the target core, as last read by stlink_status() (stlink_t::core_stat) */
enum target_state {
    TARGET_UNKNOWN = 0,       ///< not read yet, or the read failed
    TARGET_RUNNING = 1,       ///< core is running
    TARGET_HALTED = 2,        ///< core is halted (debug state)
    TARGET_RESET = 3,         ///< core is held in or just left reset
    TARGET_DEBUG_RUNNING = 4, ///< running under debugger control (not reported by the current backends)
};

/** @cond STLINK_INTERNAL */
/* Core status codes of the ST-LINK protocol */
#define STLINK_CORE_RUNNING                0x80
#define STLINK_CORE_HALTED                 0x81
/** @endcond */

/** @name ST-LINK adapter modes, as returned by stlink_current_mode() */
/** @{ */
#define STLINK_DEV_DFU_MODE                   0 ///< DFU (firmware update) mode
#define STLINK_DEV_MASS_MODE                  1 ///< USB mass storage mode (idle)
#define STLINK_DEV_DEBUG_MODE                 2 ///< debug mode (SWD or JTAG)
#define STLINK_DEV_UNKNOWN_MODE              -1 ///< mode could not be determined
/** @} */

/** @name NRST pin states for stlink_backend_t::jtag_reset */
/** @{ */
#define STLINK_DEBUG_APIV2_DRIVE_NRST_LOW  0x00 ///< drive NRST low (assert reset)
#define STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH 0x01 ///< release NRST
/** @} */

/** @cond STLINK_INTERNAL */
/* Baud rate divisors for SWDCLK (ST-LINK/V2) */
#define STLINK_SWDCLK_4MHZ_DIVISOR            0
#define STLINK_SWDCLK_1P8MHZ_DIVISOR          1
#define STLINK_SWDCLK_1P2MHZ_DIVISOR          2
#define STLINK_SWDCLK_950KHZ_DIVISOR          3
#define STLINK_SWDCLK_480KHZ_DIVISOR          7
#define STLINK_SWDCLK_240KHZ_DIVISOR         15
#define STLINK_SWDCLK_125KHZ_DIVISOR         31
#define STLINK_SWDCLK_100KHZ_DIVISOR         40
#define STLINK_SWDCLK_50KHZ_DIVISOR          79
#define STLINK_SWDCLK_25KHZ_DIVISOR         158
#define STLINK_SWDCLK_15KHZ_DIVISOR         265
#define STLINK_SWDCLK_5KHZ_DIVISOR          798
/** @endcond */

/** @name Serial number of the ST-LINK adapter (hex string, see stlink_t::serial) */
/** @{ */
#define STLINK_SERIAL_LENGTH                 24 ///< characters of the serial number
#define STLINK_SERIAL_BUFFER_SIZE   (STLINK_SERIAL_LENGTH + 1) ///< buffer size including the terminating NUL
/** @} */

/** Maximum number of SWD frequencies an ST-LINK/V3 reports (internal) */
#define STLINK_V3_MAX_FREQ_NB                10

/** @name SWO trace buffer sizes and frequencies */
/** @{ */
#define STLINK_V2_TRACE_BUF_LEN            2048 ///< trace buffer of the ST-LINK/V2 in bytes
#define STLINK_V3_TRACE_BUF_LEN            8192 ///< trace buffer of the ST-LINK/V3 in bytes
#define STLINK_V2_MAX_TRACE_FREQUENCY   2000000 ///< maximum SWO frequency of the ST-LINK/V2 in Hz
#define STLINK_V3_MAX_TRACE_FREQUENCY  24000000 ///< maximum SWO frequency of the ST-LINK/V3 in Hz
#define STLINK_DEFAULT_TRACE_FREQUENCY  2000000 ///< default SWO frequency in Hz
/** @} */

/**
 * @name Features of the ST-LINK firmware (stlink_version_t::flags)
 * Map the relevant features, quirks and workaround for specific firmware version of stlink.
 * Set by stlink_version() from the hardware generation and the firmware version
 * of the ST-LINK; the code tests these flags instead of version numbers.
 */
/** @{ */
#define STLINK_F_HAS_TRACE              (1U << 0)  ///< SWO trace capture (V2 from J13, V3)
#define STLINK_F_HAS_SWD_SET_FREQ       (1U << 1)  ///< SWD frequency can be set (V2 from J22, V3)
#define STLINK_F_HAS_JTAG_SET_FREQ      (1U << 2)  ///< JTAG frequency can be set (V2 from J24, V3)
#define STLINK_F_HAS_MEM_16BIT          (1U << 3)  ///< 16 bit memory accesses (V2 from J26, V3)
#define STLINK_F_HAS_GETLASTRWSTATUS2   (1U << 4)  ///< extended status of the last read/write command (V2 from J15, V3)
#define STLINK_F_HAS_DAP_REG            (1U << 5)  ///< DAP register access (V2 from J24, V3), see stlink_read_dap_reg()
#define STLINK_F_QUIRK_JTAG_DP_READ     (1U << 6)  ///< quirk of DP reads in JTAG mode (V2 J24 to J31)
#define STLINK_F_HAS_AP_INIT            (1U << 7)  ///< access port initialisation (V2 from J28, V3)
#define STLINK_F_HAS_DPBANKSEL          (1U << 8)  ///< DP bank selection (V2 from J32, V3 from J2)
#define STLINK_F_HAS_RW8_512BYTES       (1U << 9)  ///< 8 bit transfers of up to 512 bytes (V3 from J6)
#define STLINK_F_HAS_TARGET_VOLTAGE     (1U << 10) ///< target voltage measurement (V2 from J13, V3)
#define STLINK_F_HAS_NRST               (1U << 11) ///< NRST pin can be driven (V2, V3)
// Memory read/write commands accept the MEM-AP CSW value (from V2J32 / V3J2),
// introduced together with DP bank selection
#define STLINK_F_HAS_CSW                STLINK_F_HAS_DPBANKSEL ///< memory commands accept the MEM-AP CSW (V2J32 / V3J2 and later)
/** @} */

/**
 * MEM-AP CSW for secure memory accesses on Armv8-M targets (AHB5-AP), internal.
 * DbgSwEnable | MasterType = debug | SPROT = 0 (secure) | HPROT = privileged data access
 */
#define STLINK_CSW_SECURE               0xab000000

/** @name Additional MCU features (stlink_t::chip_flags, from the chip description file) */
/** @{ */
#define CHIP_F_HAS_DUAL_BANK            (1U << 0) ///< flash has two banks
#define CHIP_F_HAS_SWO_TRACING          (1U << 1) ///< SWO trace is supported
/** @} */

/** @cond STLINK_INTERNAL */
/* Error codes of the ST-LINK protocol */
#define STLINK_DEBUG_ERR_OK                 0x80
#define STLINK_DEBUG_ERR_FAULT              0x81
#define STLINK_DEBUG_ERR_JTAG_NOT_ACTIVE    0x08 // JTAG-only command while the probe is not in JTAG mode
#define STLINK_DEBUG_ERR_GET_IDCODE         0x09 // no target answered: reading the DP IDCODE failed
#define STLINK_DEBUG_ERR_WRITE              0x0c
#define STLINK_DEBUG_ERR_WRITE_VERIFY       0x0d
#define STLINK_DEBUG_ERR_AP_WAIT            0x10
#define STLINK_DEBUG_ERR_AP_FAULT           0x11
#define STLINK_DEBUG_ERR_AP_ERROR           0x12
#define STLINK_DEBUG_ERR_DP_WAIT            0x14
#define STLINK_DEBUG_ERR_DP_FAULT           0x15
#define STLINK_DEBUG_ERR_DP_ERROR           0x16
#define STLINK_DEBUG_ERR_BAD_AP             0x1d // access port number above the limit of the probe firmware
#define STLINK_DEBUG_ERR_UNKNOWN_CMD        0x42 // command not supported by the probe firmware

/* Reply checks of the USB backend */
#define CMD_CHECK_NO                           0
#define CMD_CHECK_REP_LEN                      1
#define CMD_CHECK_STATUS                       2
#define CMD_CHECK_RETRY                        3 // check status and retry if wait error
/** @endcond */

/** Size of the command buffer stlink_t::c_buf (internal) */
#define C_BUF_LEN                             32

/**
 * Maximum amount of RCC registers that are used for enabling DMAs (internal),
 * see flash_loader_t::rcc_dma_bkp and stlink_t::rcc_dma_bkp_ext
 */
#define RCC_DMA_BKP_COUNT_MAX                  2

/**
 * Core registers of the target.
 * Filled by stlink_read_all_regs(), stlink_read_reg(), stlink_read_unsupported_reg()
 * and stlink_read_all_unsupported_regs().
 */
struct stlink_reg {
    uint32_t r[16];      ///< R0..R15 (R13 = SP, R14 = LR, R15 = PC), register index 0..15
    uint32_t s[32];      ///< FPU registers S0..S31, register index 0x20..0x3f of stlink_read_unsupported_reg()
    uint32_t xpsr;       ///< xPSR, register index 16
    uint32_t main_sp;    ///< MSP, register index 17
    uint32_t process_sp; ///< PSP, register index 18
    uint32_t rw;         ///< register index 19 (meaning depends on the ST-LINK firmware)
    uint32_t rw2;        ///< register index 20 (meaning depends on the ST-LINK firmware)
    uint8_t control;     ///< CONTROL, register index 0x1c of stlink_read_unsupported_reg()
    uint8_t faultmask;   ///< FAULTMASK, register index 0x1d
    uint8_t basepri;     ///< BASEPRI, register index 0x1e
    uint8_t primask;     ///< PRIMASK, register index 0x1f
    uint32_t fpscr;      ///< FPSCR, register index 0x40
};

/** Address in the memory space of the target */
typedef uint32_t stm32_addr_t;

/**
 * State of a flash loader running in the SRAM of the target.
 * Filled by stlink_flashloader_start(), used by stlink_flashloader_write() and
 * stlink_flashloader_stop(). The caller only provides the storage.
 * @note The layout is the one of v1.9.0, because applications allocate this
 *       structure. Targets that enable their DMAs in more than one RCC register
 *       keep the backup of the further registers in stlink_t::rcc_dma_bkp_ext.
 */
typedef struct flash_loader {
    stm32_addr_t loader_addr; ///< loader sram addr
    stm32_addr_t buf_addr;    ///< buffer sram address
    uint32_t rcc_dma_bkp;     ///< backup of the DMA enable bits of the first RCC register
    uint32_t iwdg_kr;         ///< IWDG key register address
} flash_loader_t;

/** Decoded CPUID register of the Cortex-M core, see stlink_cpu_id() */
typedef struct _cortex_m3_cpuid_ {
    uint16_t implementer_id; ///< implementer code, 0x41 = ARM
    uint16_t variant;        ///< variant (major revision)
    uint16_t part;           ///< part number, e.g. 0xc24 = Cortex-M4
    uint8_t revision;        ///< revision (minor revision)
} cortex_m3_cpuid_t;

/** Version of the debug API of the ST-LINK firmware */
enum stlink_jtag_api_version {
    STLINK_JTAG_API_V1 = 1, ///< ST-LINK/V1 up to firmware J11
    STLINK_JTAG_API_V2,     ///< ST-LINK/V1 from firmware J12, ST-LINK/V2 and V2-1
    STLINK_JTAG_API_V3,     ///< ST-LINK/V3
};

/** Version and features of the ST-LINK adapter, read by stlink_version() (stlink_t::version) */
typedef struct stlink_version_ {
    uint32_t stlink_v;   ///< hardware generation: 1, 2 or 3
    uint32_t jtag_v;     ///< firmware version of the JTAG/SWD part (the "J" in V2J45)
    uint32_t swim_v;     ///< firmware version of the SWIM part
    uint32_t st_vid;     ///< USB vendor id
    uint32_t stlink_pid; ///< USB product id
    // jtag api version supported
    enum stlink_jtag_api_version jtag_api; ///< debug API supported by the firmware
    // one bit for each feature supported. See macros STLINK_F_*
    uint32_t flags;      ///< supported features, STLINK_F_* bits
} stlink_version_t;

/** Transport of a device (not used by the current backends) */
enum transport_type {
    TRANSPORT_TYPE_ZERO = 0,
    TRANSPORT_TYPE_LIBSG,
    TRANSPORT_TYPE_LIBUSB,
    TRANSPORT_TYPE_INVALID
};

/** How to connect to the target, see stlink_target_connect() */
enum connect_type {
    CONNECT_HOT_PLUG = 0,    ///< attach without halting or resetting the running target (exception: see stlink_load_device_params())
    CONNECT_NORMAL = 1,      ///< attach and reset the target (RESET_AUTO)
    CONNECT_UNDER_RESET = 2, ///< hold NRST while attaching, then halt the core at the reset vector
};

/** Kind of reset, see stlink_reset() */
enum reset_type {
    RESET_AUTO = 0,          ///< NRST (with STLINK_F_HAS_NRST) and the system reset command of the ST-LINK, software reset if no reset is detected
    RESET_HARD = 1,          ///< NRST (with STLINK_F_HAS_NRST) and the system reset command of the ST-LINK
    RESET_SOFT = 2,          ///< software reset via AIRCR.SYSRESETREQ
    RESET_SOFT_AND_HALT = 3, ///< software reset, core halted at the reset vector
};

/** How to run the core, see stlink_run() */
enum run_type {
    RUN_NORMAL = 0,       ///< run with interrupts enabled
    RUN_FLASH_LOADER = 1, ///< run with interrupts masked (C_MASKINTS), used for the flash loader
};


/**
 * Handle of an open ST-LINK device and its target.
 * Created by stlink_open_usb(), stlink_open_usb_at(), stlink_open_remote() or
 * stlink_probe_usb(), released by stlink_close(). The structure is public for historical reasons;
 * applications read the target description with the functions of
 * @ref api_target_info instead of the fields, see struct _stlink.
 */
typedef struct _stlink stlink_t;

/**
 * Progress events of longer operations (erase, flash write) and information about files
 * written to the target. Without a handler (see stlink_set_progress_handler()) the
 * progress is printed to stdout.
 */
enum stlink_progress_event {
    STLINK_PROGRESS_FILE,             ///< file to be written: path, size, md5, checksum
    STLINK_PROGRESS_MASS_ERASE_START, ///< mass erase started
    STLINK_PROGRESS_MASS_ERASE_TICK,  ///< mass erase still running (about once a second)
    STLINK_PROGRESS_MASS_ERASE_DONE,  ///< mass erase finished
    STLINK_PROGRESS_PAGE_ERASED,      ///< flash page or sector erased: addr, size
    STLINK_PROGRESS_ERASE_DONE,       ///< erase of a flash section finished
    STLINK_PROGRESS_WRITE,            ///< flash write progress: done of total in unit
    STLINK_PROGRESS_WRITE_DONE,       ///< flash write finished
};

/** Unit of stlink_progress::done and stlink_progress::total */
enum stlink_progress_unit {
    STLINK_PROGRESS_UNIT_PAGES,     ///< flash pages
    STLINK_PROGRESS_UNIT_HALFPAGES, ///< half pages (STM32L0/L1)
    STLINK_PROGRESS_UNIT_BYTES,     ///< bytes
};

/** A progress event and its data, passed to a stlink_progress_handler_t */
struct stlink_progress {
    enum stlink_progress_event event; ///< the event
    enum stlink_progress_unit unit;   ///< STLINK_PROGRESS_WRITE
    uint32_t done;                    ///< STLINK_PROGRESS_WRITE
    uint32_t total;                   ///< STLINK_PROGRESS_WRITE
    uint32_t addr;                    ///< STLINK_PROGRESS_PAGE_ERASED
    uint32_t size;                    ///< STLINK_PROGRESS_PAGE_ERASED, STLINK_PROGRESS_FILE (file size)
    const char *path;                 ///< STLINK_PROGRESS_FILE
    uint8_t md5[16];                  ///< STLINK_PROGRESS_FILE
    uint32_t checksum;                ///< STLINK_PROGRESS_FILE: sum of all bytes, as shown by the ST tools
};

/**
 * Progress handler, see stlink_set_progress_handler()
 * @param sl       the device the progress belongs to
 * @param user     pointer given to stlink_set_progress_handler()
 * @param progress event and its data, only valid during the call
 */
typedef void (*stlink_progress_handler_t)(stlink_t *sl, void *user, const struct stlink_progress *progress);

#include "stlink_backend.h"

/**
 * Handle of an open ST-LINK device and its target (see stlink_t).
 *
 * Applications read the target description (chip_id, core_id, flash_type,
 * flash_base, flash_size, flash_pgsz, sram_*, sys_*, option_*, otp_*,
 * chip_flags, serial, max_trace_freq, core_stat, version) with the functions
 * of @ref api_target_info, e.g. stlink_get_flash_size() for flash_size, and
 * set verbose, opt, flash_size and flash_pgsz with stlink_set_verbose(),
 * stlink_set_skip_erased_tail(), stlink_set_flash_size() and
 * stlink_set_flash_pagesize(). Accessing these
 * fields directly still works for compatibility with earlier versions. The
 * memory functions transfer their data through q_buf. All other fields are
 * internal; applications must not modify them.
 */
struct _stlink {
    struct _stlink_backend *backend; ///< backend implementing the device access (internal)
    void *backend_data;              ///< private data of the backend (internal)

    // room for the command header
    unsigned char c_buf[C_BUF_LEN]; ///< command buffer (internal)
    // data transferred from or to device
    unsigned char q_buf[Q_BUF_LEN]; ///< data buffer of stlink_read_mem32(), stlink_write_mem32() and stlink_write_mem8()
    int32_t q_len;                  ///< number of valid bytes in q_buf after a read (internal)

    // transport layer verboseness: 0 for no debug info, 10 for lots
    int32_t verbose; ///< verbosity of the debug output for this device (UDEBUG adds data dumps);
                     ///< set by stlink_v1_open(), after stlink_open_usb() set by the application
    int32_t opt;     ///< skip trailing erased bytes when writing flash (st-flash --opt)
    uint32_t core_id;            ///< set by stlink_core_id(), result from STLINK_DEBUGREADCOREID
    uint32_t chip_id;            ///< set by stlink_load_device_params(), used to identify flash and sram
    uint8_t ap;                  ///< set by stlink_probe_ap(), access port for debug/memory access (0 = AP0)
    enum target_state core_stat; ///< set by stlink_status()

    char serial[STLINK_SERIAL_BUFFER_SIZE]; ///< serial number of the ST-LINK as hex string
    int32_t freq; ///< set by stlink_open_usb(), SWD frequency in kHz as requested (0 = default)

    enum stm32_flash_type flash_type;
    ///< stlink_chipid_params.flash_type, set by stlink_load_device_params(), values: STM32_FLASH_TYPE_xx

    stm32_addr_t flash_base; ///< STM32_FLASH_BASE (STM32WB0: STM32WB0_FLASH_BASE), set by stlink_load_device_params(); the secure alias after stlink_flash_secure_enable()
    uint32_t flash_size;     ///< calculated by stlink_load_device_params()
    uint32_t flash_pgsz;     ///< stlink_chipid_params.flash_pagesize, set by stlink_load_device_params()

    /* sram settings */
    stm32_addr_t sram_base; ///< STM32_SRAM_BASE, set by stlink_load_device_params()
    uint32_t sram_size;     ///< stlink_chipid_params.sram_size, set by stlink_load_device_params()

    /* option settings */
    stm32_addr_t option_base; ///< address of the option bytes, set by stlink_load_device_params()
    uint32_t option_size;     ///< size of the option bytes, set by stlink_load_device_params()

    // bootloader
    stm32_addr_t sys_base; ///< stlink_chipid_params.bootrom_base, set by stlink_load_device_params()
    uint32_t sys_size;     ///< stlink_chipid_params.bootrom_size, set by stlink_load_device_params()

    struct stlink_version_ version; ///< version and features of the ST-LINK, set by stlink_version()

    uint32_t chip_flags; ///< stlink_chipid_params.flags, set by stlink_load_device_params(), values: CHIP_F_xxx

    uint32_t max_trace_freq; ///< set by stlink_open_usb()

    uint32_t otp_base; ///< address of the OTP area, set by stlink_load_device_params()
    uint32_t otp_size; ///< size of the OTP area, set by stlink_load_device_params()

    /* TrustZone settings, set by stlink_flash_secure_enable() */
    bool flash_secure;   ///< flash is programmed via the secure flash alias and the secure flash registers
    uint32_t secure_csw; ///< MEM-AP CSW for accesses to secure alias addresses, 0 = ST-LINK default (non-secure)

    /* Progress reporting, set by stlink_set_progress_handler() */
    stlink_progress_handler_t progress_handler; ///< see stlink_set_progress_handler()
    void *progress_user;                        ///< see stlink_set_progress_handler()

    /* Flash loader state that does not fit into flash_loader_t (layout of v1.9.0) */
    uint32_t rcc_dma_bkp_ext[RCC_DMA_BKP_COUNT_MAX - 1];
    ///< backup of the DMA enable bits of the RCC registers after the first one
    ///< (see flash_loader_t::rcc_dma_bkp), set by stlink_flashloader_start() (internal)

    /* Error reporting, see stlink_error.h */
    int32_t last_error;
    ///< category of the last error detected on this handle (enum stlink_error), read it with
    ///< stlink_last_error(), reset it with stlink_clear_error() (internal)
};


/* === Declaration of functions defined in adapter.c, target.c, device.c, ihex.c and file_io.c === */

/**
 * @addtogroup api_device
 * @{
 */

/**
 * Close a device and release its handle.
 *
 * Releases the backend (USB device, remote connection) and frees @p sl. The
 * target is left in its current state; call stlink_exit_debug_mode() first to
 * detach the debugger cleanly.
 *
 * @param sl device handle, NULL is ignored. Invalid after the call.
 */
STLINK_API
void stlink_close(stlink_t *sl);

/** @} */

/**
 * @addtogroup api_adapter
 * @{
 */

/**
 * Read the firmware version of the ST-LINK.
 *
 * Fills stlink_t::version, including the supported debug API and the feature
 * flags (STLINK_F_*, derived from the hardware generation and the firmware
 * version), and stlink_t::max_trace_freq (0 without STLINK_F_HAS_TRACE).
 * Called by stlink_open_usb(), so applications rarely need it.
 *
 * @note On a handle from stlink_open_remote() the version comes from the
 *       handshake and cannot be read again: the call returns -1, records
 *       STLINK_ERR_UNSUPPORTED (see stlink_last_error()) and leaves
 *       stlink_t::version unchanged.
 *
 * @param sl device handle
 * @return   0 on success, -1 if the version could not be read
 */
STLINK_API
int32_t stlink_version(stlink_t *sl);

/**
 * Query the mode of the ST-LINK.
 * @param sl device handle
 * @return   STLINK_DEV_DFU_MODE, STLINK_DEV_MASS_MODE, STLINK_DEV_DEBUG_MODE, or
 *           STLINK_DEV_UNKNOWN_MODE if the mode is unknown or could not be read
 */
STLINK_API
int32_t stlink_current_mode(stlink_t *sl);

/**
 * Switch the ST-LINK to SWD debug mode.
 * @param sl device handle
 * @return   0 on success, -1 on error
 */
STLINK_API
int32_t stlink_enter_swd_mode(stlink_t *sl);

/**
 * Leave the debug mode and detach from the target.
 *
 * If the ST-LINK is in debug mode and the target has been identified, the debug
 * enable bit (DHCSR.C_DEBUGEN) is cleared and the vector catches armed while
 * connecting (DEMCR.VC_CORERESET, VC_HARDERR, VC_BUSERR) are disarmed, so the
 * target neither halts on its next reset nor on a fault once the debugger is gone.
 * A halted core resumes execution. Call this before stlink_close().
 *
 * @param sl device handle
 * @return   0 on success or if the ST-LINK was not in debug mode, -1 on error
 */
STLINK_API
int32_t stlink_exit_debug_mode(stlink_t *sl);

/**
 * Leave the DFU mode of the ST-LINK.
 * Called by the open functions if the ST-LINK is found in DFU mode.
 * @param sl device handle
 * @return   0 on success, -1 on error
 */
STLINK_API
int32_t stlink_exit_dfu_mode(stlink_t *sl);

/**
 * Set the SWD clock frequency.
 *
 * The frequency supported by the ST-LINK closest to @p freq_khz is selected.
 * Only supported if the ST-LINK has STLINK_F_HAS_SWD_SET_FREQ (ST-LINK/V2 from
 * firmware J22, STLINK-V3). The open functions set the frequency given to them.
 *
 * The legacy ST-LINK/V1 backend (stlink_v1_open()) does not implement it; the
 * call then returns -1.
 *
 * @param sl       device handle
 * @param freq_khz frequency in kHz, 0 selects the default (1800 kHz on V2, 1000 kHz on V3)
 * @return         0 on success, -1 on error or if the ST-LINK or the backend does
 *                 not support it
 */
STLINK_API
int32_t stlink_set_swdclk(stlink_t *sl, int32_t freq_khz);

/**
 * Read the target voltage measured by the ST-LINK.
 *
 * Only supported if the ST-LINK has STLINK_F_HAS_TARGET_VOLTAGE (ST-LINK/V2 from
 * firmware J13, STLINK-V3); test the flag to tell "not supported" from an error.
 *
 * @param sl device handle
 * @return   the voltage in mV (0 if the ST-LINK reports an invalid reading), or -1
 *           on error or if the ST-LINK cannot measure it
 */
STLINK_API
int32_t stlink_target_voltage(stlink_t *sl);

/** @} */

/**
 * @addtogroup api_target
 * @{
 */

/**
 * Connect to the target and identify it.
 *
 * Runs the connect sequence selected by @p connect, enters SWD mode and calls
 * stlink_load_device_params(). The open functions already call it; use it to
 * reconnect, e.g. after the target was power cycled.
 *
 * @param sl      device handle
 * @param connect CONNECT_HOT_PLUG: attach to the running target;
 *                CONNECT_NORMAL: attach and reset the target (RESET_AUTO);
 *                CONNECT_UNDER_RESET: hold NRST low while attaching, then halt
 *                the core before its first instruction
 * @return        0 on success, -1 if NRST could not be released (CONNECT_UNDER_RESET),
 *                SWD mode could not be entered or the target could not be identified
 *                (see stlink_load_device_params())
 */
STLINK_API
int32_t stlink_target_connect(stlink_t *sl, enum connect_type connect);

/**
 * Identify the target and load its parameters.
 *
 * Reads the core id, selects the access port of the CPU, reads the chip id and
 * looks it up in the chip database (see stlink_init_chipids()). Fills the target
 * description in @p sl: chip_id, flash_type, flash_base, flash_size,
 * flash_pgsz, sram_base, sram_size, option_base, option_size, otp_base,
 * otp_size, sys_base, sys_size and chip_flags.
 *
 * On targets whose CPU is on access port 1 (e.g. STM32H5) the core is reset and
 * left halted if the flash size cannot be read from the running target, also
 * when connecting with CONNECT_HOT_PLUG.
 *
 * @param sl device handle
 * @return   0 on success (also for a chip with unknown flash type or without a
 *           flash page size in the chip database, then stlink_t::flash_size is
 *           0), -1 if the chip id could not be read or is not in the chip
 *           database
 */
STLINK_API
int32_t stlink_load_device_params(stlink_t *sl);

/**
 * Read the id of the debug port (CPUTAPID) into stlink_t::core_id.
 * @param sl device handle
 * @return   0 on success, -1 on error
 */
STLINK_API
int32_t stlink_core_id(stlink_t *sl);

/**
 * Read and decode the CPUID register of the Cortex-M core.
 * @param sl    device handle
 * @param cpuid receives the decoded register, all fields 0 on error
 * @return      0 on success, -1 on error
 */
STLINK_API
int32_t stlink_cpu_id(stlink_t *sl, cortex_m3_cpuid_t *cpuid);

/**
 * Read the state of the core into stlink_t::core_stat.
 * @param sl device handle
 * @return   0 on success, -1 on error (with the USB backend stlink_t::core_stat is then TARGET_UNKNOWN)
 */
STLINK_API
int32_t stlink_status(stlink_t *sl);

/**
 * Check whether the core is halted.
 * Reads the state with stlink_status().
 * @param sl device handle
 * @return   true if the core is halted, false if it runs or the state could not be read
 */
STLINK_API
bool stlink_is_core_halted(stlink_t *sl);

/**
 * Halt the core.
 *
 * Also freezes the watchdogs while the core is halted (DBGMCU), so the target
 * is not reset by them during a debug session: the independent and the window
 * watchdog on STM32C0, C5, F0, F1, F2, F3, F4, F7, G0, G4, H5, H7 (IWDG1 and
 * WWDG1), L0, L1, L4, L5, U0, U3, U5, WB and WL, the independent watchdog on
 * STM32WL3x. On STM32WB0, which has no such freeze bit, the watchdog is
 * disabled instead. Other families are left unchanged. A failed access while
 * freezing the watchdogs is not reported.
 *
 * @param sl device handle
 * @return   0 on success, -1 on error
 */
STLINK_API
int32_t stlink_force_debug(stlink_t *sl);

/**
 * Resume execution of the halted core.
 *
 * Sets the Thumb bit in xPSR first if it is cleared, as Cortex-M cores cannot
 * execute ARM code (an invalid vector table would otherwise lead to a fault).
 * If xPSR cannot be read or written, this correction is skipped with a warning
 * and the core is started anyway.
 *
 * @param sl   device handle
 * @param type RUN_NORMAL, or RUN_FLASH_LOADER to keep interrupts masked
 * @return     0 on success, -1 on error (of the run command)
 */
STLINK_API
int32_t stlink_run(stlink_t *sl, enum run_type type);

/**
 * Execute a single instruction on the halted core.
 * @param sl device handle
 * @return   0 on success, -1 on error
 */
STLINK_API
int32_t stlink_step(stlink_t *sl);

/**
 * Reset the target.
 *
 * Sets stlink_t::core_stat to TARGET_RESET.
 *
 * @param sl   device handle
 * @param type RESET_AUTO: pulse NRST (if STLINK_F_HAS_NRST) and send the system
 *             reset command of the ST-LINK; if no reset is detected (DHCSR.S_RESET_ST,
 *             e.g. NRST not connected) fall back to a software reset, otherwise
 *             wait up to 500 ms for the core to leave reset;
 *             RESET_HARD: pulse NRST (if STLINK_F_HAS_NRST) and send the system
 *             reset command of the ST-LINK, without checking that a reset
 *             occurred;
 *             RESET_SOFT: software reset via AIRCR.SYSRESETREQ;
 *             RESET_SOFT_AND_HALT: software reset with the core halted at the
 *             reset vector
 * @return     0 on success, -1 for an unknown @p type (nothing is done then),
 *             if NRST could not be released (RESET_AUTO, RESET_HARD), if the
 *             core is still in reset after 500 ms (RESET_AUTO) or the software
 *             reset failed. Other failed accesses during the reset are logged
 *             as warnings. An unknown @p type is recorded as STLINK_ERR_PARAM,
 *             the timeout as STLINK_ERR_TIMEOUT (see stlink_last_error()).
 */
STLINK_API
int32_t stlink_reset(stlink_t *sl, enum reset_type type);

/** @} */

/**
 * @brief  Set the program counter, run the core and wait while it is halted.
 * @deprecated Only used by the hardware test of the ST-LINK/V1 backend
 *             (tests/sg_legacy.c). Set the program counter with
 *             stlink_write_reg() (index 15) and start the core with stlink_run().
 * @ingroup api_legacy
 * @param  sl   device handle
 * @param  addr new program counter
 */
STLINK_DEPRECATED("use stlink_write_reg() and stlink_run()")
STLINK_API
void stlink_run_at(stlink_t *sl, stm32_addr_t addr);

/**
 * @addtogroup api_flash
 * @{
 */

/**
 * Size of the flash page or sector containing an address.
 *
 * For devices with sectors of different size (STM32F2, F4, F7) the size of the
 * sector at @p flashaddr is calculated and also stored in stlink_t::flash_pgsz;
 * for all others stlink_t::flash_pgsz is returned unchanged.
 *
 * @param sl        device handle
 * @param flashaddr address in flash
 * @return          the page or sector size in bytes
 */
STLINK_API
uint32_t stlink_calculate_pagesize(stlink_t *sl, uint32_t flashaddr);

/**
 * Value of an erased flash byte of the target.
 * @param sl device handle
 * @return   0x00 for STM32L0/L1, 0xff for all other devices
 */
STLINK_API
uint8_t stlink_get_erased_pattern(stlink_t *sl);

/** @} */

/**
 * @addtogroup api_sram_file
 * @{
 */

/**
 * Read target memory into a file.
 *
 * Reads in chunks of at most one flash page (max. 6 KiB) with
 * stlink_read_mem() and writes a raw binary file or an Intel HEX file. An
 * existing file is overwritten.
 *
 * If @p addr is in the flash (stlink_t::flash_base up to flash_base +
 * stlink_t::flash_size), the range ends at the end of the flash at the latest.
 * Any other range, e.g. in SRAM or system memory, is read with exactly @p size
 * bytes. The file holds exactly the bytes of the range; on the target only the
 * words that hold the range are read.
 *
 * @param sl      device handle
 * @param path    file to write
 * @param is_ihex write Intel HEX instead of raw binary
 * @param addr    first address to read, no alignment needed
 * @param size    number of bytes; 0 reads from @p addr to the end of the flash
 *                (the whole flash for @p addr = flash_base) and is an error if
 *                @p addr is not in the flash
 * @return        0 on success, -1 on a file error, an invalid range or a failed
 *                read (see stlink_read_mem() for the errors it detects)
 */
STLINK_API
int32_t stlink_fread(stlink_t* sl, const char* path, bool is_ihex, stm32_addr_t addr, uint32_t size);

/**
 * Write a binary file into SRAM, verify it and start it.
 *
 * The file must fit into the SRAM of the target and @p addr must be word
 * aligned. After the verification the core is started at the reset vector of
 * the written image: the program counter is set to the word at @p addr + 4 and
 * the core runs (see stlink_mwrite_sram()).
 *
 * @param sl   device handle
 * @param path binary file to write
 * @param addr destination address in SRAM, word aligned
 * @return     0 on success, -1 on error (range, mapping, transfer,
 *             verification); the core is not started then
 */
STLINK_API
int32_t stlink_fwrite_sram(stlink_t *sl, const char* path, stm32_addr_t addr);

/**
 * Write a buffer into SRAM and start it.
 *
 * Writes @p length bytes to @p addr, then sets the program counter to the word
 * at @p addr + 4 (the reset vector of a vector table at @p addr) and runs the
 * core. The written data is read back and compared as by stlink_fwrite_sram();
 * a difference is an error, as a failed transfer is.
 *
 * @param sl     device handle
 * @param data   data to write
 * @param length number of bytes
 * @param addr   destination address in SRAM, word aligned
 * @return       0 on success, -1 if the range is not inside the SRAM, @p addr is
 *               unaligned or a write to the target failed; the core is not
 *               started then
 */
STLINK_API
int32_t stlink_mwrite_sram(stlink_t *sl, uint8_t* data, uint32_t length, stm32_addr_t addr);

/**
 * Load an Intel HEX file into a contiguous memory image.
 *
 * The image covers the lowest to the highest address of the data records; gaps
 * are filled with @p erased_pattern. Supported record types: data (00), end of
 * file (01), extended linear address (04) and start linear address (05, ignored).
 * Segment address records (02, 03) are rejected. Data records of length 0 are
 * ignored; a file without data, a record beyond the 32 bit address space and
 * an image of more than 64 MiB, gaps included, are rejected.
 *
 * @param path           Intel HEX file
 * @param erased_pattern fill value for gaps, see stlink_get_erased_pattern()
 * @param mem            receives the image, allocated with malloc(); the caller
 *                       frees it. Unchanged on error.
 * @param size           receives the size of the image in bytes
 * @param begin          receives the address of the first byte of the image
 * @return               0 on success, -1 on error (file, format, checksum, memory)
 */
STLINK_API
int32_t stlink_parse_ihex(const char* path, uint8_t erased_pattern, uint8_t* *mem, uint32_t* size, uint32_t* begin);

/** @} */

/** @cond STLINK_INTERNAL */
/**
 * @addtogroup api_internal
 * @{
 */

/**
 * Read the chip id (DBGMCU_IDCODE) of the target.
 * Called by stlink_load_device_params(), do not call it directly.
 * @param sl      device handle
 * @param chip_id receives the 12 bit device id; 0 on most errors (unchanged if the CPUID cannot be read)
 * @return        0 on success, non-zero on error
 */
int32_t stlink_chip_id(stlink_t *sl, uint32_t *chip_id);

/**
 * Log stlink_t::core_stat at debug level.
 * Called by stlink_status(), do not call it directly.
 * @param sl device handle
 */
void stlink_core_stat(stlink_t *sl);

/**
 * Log the data of the last transfer (stlink_t::q_buf) at debug level.
 * @param sl device handle
 */
void stlink_print_data(stlink_t *sl);

/**
 * Copy a data block into the buffer of a running flash loader.
 * Pads the block from @p size to @p padded_size with the erased value of the
 * flash (stlink_get_erased_pattern()).
 * @param sl          device handle
 * @param fl          flash loader, see stlink_flashloader_start()
 * @param buf         data
 * @param size        number of bytes in @p buf
 * @param padded_size number of bytes to write, at least @p size
 * @return            0 on success, -1 on error
 */
int32_t stlink_write_buffer_to_sram(stlink_t *sl, flash_loader_t* fl, const uint8_t* buf, uint16_t size, uint16_t padded_size);

/** @} */
/** @endcond */

/* === Declaration of functions defined in target_info.c === */

/**
 * @addtogroup api_target_info
 * @{
 */

/**
 * @brief  Chip id of the target (stlink_t::chip_id).
 * @param  sl device handle, may be NULL
 * @retval the 12 bit device id (DBGMCU_IDCODE), one of the STM32_CHIPID_*
 *         values, as read by stlink_load_device_params(); 0 if @p sl is NULL
 *         or the chip id has not been read
 */
STLINK_API
uint32_t stlink_get_chip_id(const stlink_t *sl);

/**
 * @brief  Id of the debug port of the target (stlink_t::core_id).
 * @param  sl device handle, may be NULL
 * @retval the CPUTAPID read by stlink_core_id() (called by
 *         stlink_load_device_params()), e.g. STM32_CORE_ID_M4_r0p1_SWD;
 *         0 if @p sl is NULL or it has not been read
 */
STLINK_API
uint32_t stlink_get_core_id(const stlink_t *sl);

/**
 * @brief  Flash type of the target (stlink_t::flash_type).
 * @param  sl device handle, may be NULL
 * @retval the flash type from the chip database, set by
 *         stlink_load_device_params(); STM32_FLASH_TYPE_UNKNOWN if @p sl is
 *         NULL or the target has not been identified
 */
STLINK_API
enum stm32_flash_type stlink_get_flash_type(const stlink_t *sl);

/**
 * @brief  Start address of the flash of the target (stlink_t::flash_base).
 * @param  sl device handle, may be NULL
 * @retval STM32_FLASH_BASE (STM32WB0: STM32WB0_FLASH_BASE), set by
 *         stlink_load_device_params(); the secure alias after
 *         stlink_flash_secure_enable(); 0 if @p sl is NULL
 */
STLINK_API
stm32_addr_t stlink_get_flash_base(const stlink_t *sl);

/**
 * @brief  Size of the flash of the target (stlink_t::flash_size).
 * @param  sl device handle, may be NULL
 * @retval the size in bytes, read from the target by
 *         stlink_load_device_params() or set by stlink_set_flash_size();
 *         0 if @p sl is NULL or the flash of the target is unknown
 * @note   0 on an open handle means that the target was not identified, e.g.
 *         an unknown flash type (see stlink_load_device_params()).
 */
STLINK_API
uint32_t stlink_get_flash_size(const stlink_t *sl);

/**
 * @brief  Flash page size of the target (stlink_t::flash_pgsz).
 * @param  sl device handle, may be NULL
 * @retval the page size in bytes from the chip database, set by
 *         stlink_load_device_params(); 0 if @p sl is NULL
 * @note   On devices with sectors of different size (STM32F2, F4, F7) this is
 *         the size of the sector last calculated by stlink_calculate_pagesize(),
 *         which the flash functions call for each sector.
 */
STLINK_API
uint32_t stlink_get_flash_pagesize(const stlink_t *sl);

/**
 * @brief  Start address of the SRAM of the target (stlink_t::sram_base).
 * @param  sl device handle, may be NULL
 * @retval STM32_SRAM_BASE, set by stlink_load_device_params(); 0 if @p sl is NULL
 */
STLINK_API
stm32_addr_t stlink_get_sram_base(const stlink_t *sl);

/**
 * @brief  Size of the SRAM of the target (stlink_t::sram_size).
 * @param  sl device handle, may be NULL
 * @retval the size in bytes, set by stlink_load_device_params(); 0 if @p sl is NULL
 */
STLINK_API
uint32_t stlink_get_sram_size(const stlink_t *sl);

/**
 * @brief  Start address of the system memory (bootloader ROM) of the target (stlink_t::sys_base).
 * @param  sl device handle, may be NULL
 * @retval the address from the chip database (bootrom_base), set by
 *         stlink_load_device_params(); 0 if @p sl is NULL
 */
STLINK_API
stm32_addr_t stlink_get_system_memory_base(const stlink_t *sl);

/**
 * @brief  Size of the system memory (bootloader ROM) of the target (stlink_t::sys_size).
 * @param  sl device handle, may be NULL
 * @retval the size in bytes from the chip database (bootrom_size), set by
 *         stlink_load_device_params(); 0 if @p sl is NULL
 */
STLINK_API
uint32_t stlink_get_system_memory_size(const stlink_t *sl);

/**
 * @brief  Address of the option bytes of the target (stlink_t::option_base).
 * @param  sl device handle, may be NULL
 * @retval the address from the chip database, set by
 *         stlink_load_device_params(); 0 if @p sl is NULL or the target has no
 *         option bytes in the chip database
 */
STLINK_API
stm32_addr_t stlink_get_option_base(const stlink_t *sl);

/**
 * @brief  Size of the option bytes of the target (stlink_t::option_size).
 * @param  sl device handle, may be NULL
 * @retval the size in bytes from the chip database, set by
 *         stlink_load_device_params(); 0 if @p sl is NULL
 */
STLINK_API
uint32_t stlink_get_option_size(const stlink_t *sl);

/**
 * @brief  Start address of the OTP area of the target (stlink_t::otp_base).
 * @param  sl device handle, may be NULL
 * @retval the address from the chip database, set by
 *         stlink_load_device_params(); 0 if @p sl is NULL or the target has no
 *         OTP area in the chip database
 */
STLINK_API
stm32_addr_t stlink_get_otp_base(const stlink_t *sl);

/**
 * @brief  Size of the OTP area of the target (stlink_t::otp_size).
 * @param  sl device handle, may be NULL
 * @retval the size in bytes from the chip database, set by
 *         stlink_load_device_params(); 0 if @p sl is NULL
 */
STLINK_API
uint32_t stlink_get_otp_size(const stlink_t *sl);

/**
 * @brief  Additional features of the target (stlink_t::chip_flags).
 * @param  sl device handle, may be NULL
 * @retval CHIP_F_* bits from the chip database, set by
 *         stlink_load_device_params(), which also determines
 *         CHIP_F_HAS_DUAL_BANK from the flash size and option bytes on some
 *         devices; 0 if @p sl is NULL
 */
STLINK_API
uint32_t stlink_get_chip_flags(const stlink_t *sl);

/**
 * @brief  Serial number of the ST-LINK (stlink_t::serial).
 * @param  sl device handle, may be NULL
 * @retval the serial number as NUL terminated hex string (at most
 *         STLINK_SERIAL_LENGTH characters), stored in the handle and valid
 *         until stlink_close(); an empty string if @p sl is NULL. Never NULL.
 */
STLINK_API
const char *stlink_get_serial(const stlink_t *sl);

/**
 * @brief  Maximum SWO trace frequency of the ST-LINK (stlink_t::max_trace_freq).
 * @param  sl device handle, may be NULL
 * @retval the frequency in Hz (STLINK_V2_MAX_TRACE_FREQUENCY or
 *         STLINK_V3_MAX_TRACE_FREQUENCY), set by stlink_version() (with
 *         stlink_open_remote(): from the handshake); 0 if the ST-LINK has no
 *         STLINK_F_HAS_TRACE or @p sl is NULL
 */
STLINK_API
uint32_t stlink_get_max_trace_frequency(const stlink_t *sl);

/**
 * @brief  State of the core, as last read by stlink_status() (stlink_t::core_stat).
 * @param  sl device handle, may be NULL
 * @retval the state stored in the handle, without accessing the target: call
 *         stlink_status() first to read the current state; TARGET_UNKNOWN if
 *         @p sl is NULL
 */
STLINK_API
enum target_state stlink_get_core_state(const stlink_t *sl);

/**
 * @brief  Copy the version and features of the ST-LINK (stlink_t::version).
 * @param  sl      device handle, may be NULL
 * @param  version receives a copy of the version read by stlink_version()
 *                 (called by stlink_open_usb(); from the handshake with
 *                 stlink_open_remote()); all fields 0 if @p sl is NULL.
 *                 May be NULL, then nothing is copied.
 * @retval 0 on success, -1 if @p sl or @p version is NULL
 */
STLINK_API
int32_t stlink_get_version(const stlink_t *sl, stlink_version_t *version);

/**
 * @brief  Set the verbosity of the debug output of a device (stlink_t::verbose).
 * @param  sl      device handle, may be NULL
 * @param  verbose 0 (the value after stlink_open_usb() and stlink_open_remote())
 *                 or a log level (UERROR, UWARN, UINFO, UDEBUG) as set by the
 *                 tools. With 1 or more the progress of the flash functions
 *                 that is only shown in verbose mode is printed to stdout
 *                 (without a progress handler, see stlink_set_progress_handler());
 *                 with UDEBUG the data read from the target is logged at
 *                 debug level. The log level itself is set by
 *                 stlink_log_set_level().
 * @retval 0 on success, -1 if @p sl is NULL
 */
STLINK_API
int32_t stlink_set_verbose(stlink_t *sl, int32_t verbose);

/**
 * @brief  Skip trailing erased bytes when writing the flash (stlink_t::opt, st-flash --opt).
 * @param  sl     device handle, may be NULL
 * @param  enable true: stlink_mwrite_flash() and stlink_fwrite_flash() do not
 *                write the bytes at the end of the data that equal the erased
 *                value (stlink_get_erased_pattern()), rounded down to whole
 *                words; false (default): all bytes are written
 * @retval 0 on success, -1 if @p sl is NULL
 * @note   The skipped bytes are not written, and flash pages that hold only
 *         skipped bytes are not erased either (SECTION_ERASE erases the pages
 *         of the written data), so old content can remain there. That is why
 *         it is off by default.
 */
STLINK_API
int32_t stlink_set_skip_erased_tail(stlink_t *sl, bool enable);

/**
 * @brief  Override the flash size of the target (stlink_t::flash_size, st-flash --flash=).
 * @param  sl         device handle, may be NULL
 * @param  flash_size flash size in bytes to use instead of the one read from
 *                    the target, e.g. for a target reporting less flash than it
 *                    has (STM32F103C8 with 128 KiB)
 * @retval 0 on success, -1 if @p sl is NULL, @p flash_size is 0, or
 *         stlink_t::flash_base + @p flash_size exceeds 0xffffffff, on
 *         STM32L5/U3/U5 also STM32_FLASH_SECURE_BASE + @p flash_size (the
 *         secure alias, see stlink_flash_secure_enable());
 *         stlink_t::flash_size is unchanged then
 * @note   Call it after the target has been identified: stlink_load_device_params()
 *         (also called by stlink_target_connect()) reads the size again. The
 *         size bounds the address range accepted by the flash erase and write
 *         functions and the flash range of stlink_fread(); on dual bank
 *         devices the second bank is taken to start at half of it. The flash
 *         of the target is not changed.
 */
STLINK_API
int32_t stlink_set_flash_size(stlink_t *sl, uint32_t flash_size);

/**
 * @brief  Set the flash page size of the target (stlink_t::flash_pgsz).
 * @param  sl       device handle, may be NULL
 * @param  pagesize page size in bytes, e.g. a value read before with
 *                  stlink_get_flash_pagesize()
 * @retval 0 on success, -1 if @p sl is NULL, @p pagesize is 0, or
 *         stlink_t::flash_base + @p pagesize exceeds 0xffffffff;
 *         stlink_t::flash_pgsz is unchanged then
 * @note   On devices with sectors of different size (STM32F2, F4, F7)
 *         stlink_calculate_pagesize() overwrites the value with the size of the
 *         sector it calculated; use this function to restore the previous value
 *         afterwards (as st-util does). stlink_load_device_params() (also called
 *         by stlink_target_connect()) sets it from the chip database again. The
 *         flash erase and write functions use the page size to address the
 *         pages: a value that does not match the target makes them erase or
 *         program the wrong pages.
 */
STLINK_API
int32_t stlink_set_flash_pagesize(stlink_t *sl, uint32_t pagesize);

/** @} */

/* === Declaration of functions defined in progress.c === */

/**
 * Report the progress of operations on this device to the application instead of stdout.
 * @ingroup api_progress
 * @param sl      the device
 * @param handler function receiving the progress, NULL restores the output on stdout
 * @param user    pointer passed to every call of the handler
 */
STLINK_API
void stlink_set_progress_handler(stlink_t *sl, stlink_progress_handler_t handler, void *user);

/* === Declaration of functions defined in helper.c === */

/**
 * @brief  Version of the stlink library in use at run time.
 * @ingroup api_version
 * @note   STLINK_VERSION and STLINK_VERSION_MAJOR, _MINOR and _PATCH (version.h)
 *         give the version of the headers an application was compiled with.
 *         This function gives the version of the library actually linked,
 *         which can differ when the shared library is replaced.
 * @param  major receives the major version number; NULL if not needed
 * @param  minor receives the minor version number; NULL if not needed
 * @param  patch receives the patch version number; NULL if not needed
 * @retval the version string of the library build (STLINK_VERSION, e.g. "1.9.1",
 *         or a git description such as "1.9.0-75-gc5685d2d"); a string constant,
 *         not to be freed
 */
STLINK_API
const char *stlink_lib_version(uint32_t *major, uint32_t *minor, uint32_t *patch);

#ifdef __cplusplus
}
#endif

#endif // STLINK_H
