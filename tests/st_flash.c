/**
  ******************************************************************************
  * @file             st_flash.c
  * @brief            Hardware-free tests of st-flash and the flash and file functions (mock target)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * st-flash (src/st-flash/flash.c, main() renamed to st_flash_main()) runs
 * against a mock backend: stlink_open_usb() is replaced by the linker option
 * --wrap (see tests/CMakeLists.txt) and returns a handle of an emulated
 * STM32L45x with flash, SRAM and OTP area. The mock emulates the core state
 * (DHCSR, DEMCR, DFSR, AIRCR, NRST), the flash loader (it copies the buffer to
 * the destination and counts down r2) and records the accesses. Checked are
 *  - st-flash read: the SRAM up to its end without a size, unaligned ranges
 *  - st-flash erase and reset: exit code of a failed reset, one reset with
 *    --reset; exit code of a failed reset of --reset
 *  - st-flash reset/erase/write/read: no core register read while the core
 *    runs (DCRSR is only accessible in Debug state), the core runs at the end
 *  - st-flash write of Intel HEX data to the OTP area and the option bytes:
 *    gaps are rejected and nothing is written, --opt is applied as for a
 *    binary file (OTP area) or not at all (option bytes); Intel HEX data and
 *    binary files shorter than the option register or behind its start are
 *    rejected (STM32L4)
 *  - stlink_fread() with Intel HEX output: no leaked stream on a write error
 *  - a page size of 0: no endless loop in the read, verify, alignment, erase
 *    and write loops, no division by 0 in the page erase and the page number
 *    functions; a chip description without page size is not used
 *  - stlink_fcheck_flash() (check_file()) from an unaligned address
 *  - stlink_flash_loader_run(): failed register write, failed start and
 *    failed read of r2
 *  - stlink_mwrite_sram(): odd lengths (block length without rounding)
 *  - stlink_write_option_bytes() per device family: valid ranges are written as
 *    before, a range outside of the area, a start the family does not program
 *    and a length that is too short or no multiple of the words of the family
 *    are rejected before any option byte is written; the memory mapped option
 *    bytes of STM32F7 are not written at all
 *  - FLASH_OPTR of STM32C0, L5, U0, U3 and U5: the option control register
 *    and the option byte word are written with the requested value before the
 *    programming is started, and read back as written (round trip); st-flash
 *    --area=optcr writes the requested value on STM32L5, U3 and U5
 *  - st-flash options: --flash with both forms of its value; --area=option
 *    read stores the 32 bit value and takes no size; a file that cannot be
 *    opened or written is an error and no file descriptor stays open
 *  - st-flash write: a failed write of Intel HEX data is reported with the
 *    name of the function that failed (it named the function for binary files)
 *  - FLASH_OPTCR1 of STM32F7: nothing is written if FLASH_OPTCR cannot be read
 *  - wait loops: the word programming of STM32L0/L1 and the option byte change
 *    of STM32H7 (OPT_BUSY) end with a timeout, the latter also if
 *    FLASH_OPTSR_CUR cannot be read
 *  - stlink_write_otp(): the programming is ended after a failed write
 *  - stlink_mwrite_sram(): SRAM that does not read back as written is an error
 *  - start of a written image: stack pointer and program counter from its
 *    vector table, Thread mode, main stack and no masked interrupts, whatever
 *    state the core was in (after an erase, in an exception, running)
 *  - option bytes of STM32WB/WL and L5: after a flash error of a word the
 *    programming is not started and the error is returned
 *  - STM32H7: a failed block write ends stlink_flashloader_write()
 *  - with the chip descriptions of config/chips: the option byte word of
 *    STM32F7, the option register of STM32F401xB/C, F410, F412 and F413, the
 *    write protection option bytes of STM32L1 (WRP1), the flash loader of
 *    every chip description (independent of the core id), the page size of
 *    STM32L5 and G47x/G48x in single-bank and dual-bank mode, the memory
 *    sizes of STM32F46x/F47x, F72x/F73x and F76x/F77x, the system
 *    memory of STM32WB05/WB06/WB07/WB09/WL3x and STM32C0, the SRAM size of
 *    STM32WB05
 *  - failed register reads: defined values of read_flash_cr(), read_flash_sr()
 *    and the flash size, no start of an option byte programming after one
 *  - a flash controller that stays busy ends the programming, the erase and
 *    the option byte functions with an error; no stop of the flash loader is
 *    missing after a failed start
 *  - page erase of STM32C0/U0, WB/WL and G0: PER is written together with the page number, the
 *    erase waits for CFGBSY
 *  - STM32WB/WL: nothing is written to FLASH_CR while the program and erase
 *    operations are suspended (PESD)
 *  - page erase, mass erase, start and stop of the programming: nothing is
 *    written after a failed read of a register that is written back and after
 *    a failed unlock, nor without the bank mode of STM32G0/G4 and L4; PG of
 *    bank 2 of STM32F1 XL density is cleared in FLASH_CR2;
 *    stlink_read_option_bytes_f7() without an option byte word
 *  - Ctrl+C: a write is completed, a mass erase is not followed by the write, before the first access
 *    nothing is erased; the ST-LINK is closed once and the exit code is an error
 *  - option bytes of STM32F0/F1/F3 that are not written keep their values,
 *    nothing is erased if these cannot be read
 *  - byte order: the option bytes of STM32F0/F1/F3 written with the option
 *    control register and the OTP words of STM32WB0, as the target holds them;
 *    the emulated memory is little endian on every host
 * The clock of the library is replaced, see clock_gettime().
 * Whether the core halts after a reset while DHCSR.C_HALT is set is not
 * modelled as a fact: the reset checks run with both behaviours.
 */


/* === Private Includes === */

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_error.h>
#include <calculate.h>
#include <chipid.h>
#include <common_flash.h>
#include <flash_loader.h>
#include <helper.h>
#include <logging.h>
#include <map_file.h>
#include <option_bytes.h>
#include <read_write.h>
#include <usb.h>

#include "stlink_error_internal.h"
#include "test_util.h"


/* === Private Defines === */

#define FL_BASE     0x08000000U   // emulated flash
#define FL_SIZE     0x10000U
#define FL_PGSZ     0x800U
#define SR_BASE     0x20000000U   // emulated SRAM
#define SR_SIZE     0x8000U
#define OTP_BASE    0x1fff7000U   // OTP area of the STM32L45x/L46x chip description
#define OTP_SIZE    0x400U
#define OB_BASE     0x1fff7800U   // option bytes of the STM32L43x/L44x chip description (FLASH_OPTR)
#define OB_SIZE     0x4U

#define REG_IDCODE  0xe0042000U   // DBGMCU_IDCODE
#define REG_FSIZE   0x1fff75e0U   // flash size register of the STM32L45x/L46x chip description
#define REG_L4_CR   0x40022014U   // FLASH_CR of STM32L4
#define REG_L4_OPTR 0x40022020U   // FLASH_OPTR of STM32L4
#define L4_OPTSTRT  (1U << 17)    // FLASH_CR.OPTSTRT of STM32L4
#define IDCODE_L45x 0x10006462U
#define CPUID_CM4   0x410fc241U
#define DHCSR_KEY   0xa05f0000U
#define AIRCR_KEY   0x05fa0000U
#define XPSR_IPSR   0x1ffU        // exception number in xPSR
#define ERASED      0xa5U         // SRAM content before a test

#define GUARD_SECONDS 30          // a check that takes longer is taken as an endless loop
#define MAX_CHIPS     256         // chip descriptions in TEST_CHIPS_DIR
#define MAX_LOADER    512         // bytes of a flash loader compared
#define MAX_REG_WRITES 64         // register writes recorded by the mock
#define MAX_REG_READS  4          // register values the mock returns


/* === Private Structures === */

/** Emulated target and record of the accesses */
struct mock_target {
    uint8_t flash[FL_SIZE];
    uint8_t sram[SR_SIZE];
    uint8_t otp[OTP_SIZE];
    uint8_t otp_prog[OTP_SIZE];    ///< 1: byte programmed by the flash loader
    uint32_t regs[21];             ///< core registers
    uint8_t special[4];            ///< CONTROL, FAULTMASK, BASEPRI, PRIMASK
    uint32_t bad_core_writes;      ///< writes of core registers or VECTCLRACTIVE while the core runs
    bool halted;                   ///< core in Debug state
    bool c_halt;                   ///< DHCSR.C_HALT
    bool c_debugen;                ///< DHCSR.C_DEBUGEN
    bool reset_st;                 ///< DHCSR.S_RESET_ST, cleared by a read
    bool nrst_low;                 ///< NRST driven low
    bool halt_persists;            ///< a reset with C_HALT and C_DEBUGEN set halts the core
    bool halted_at_detach;         ///< core state when DHCSR.C_DEBUGEN was cleared
    uint32_t detach_count;         ///< writes of DHCSR that cleared C_DEBUGEN
    uint32_t demcr;                ///< DEMCR
    uint32_t dfsr;                 ///< DFSR
    uint32_t nrst_pulses;          ///< NRST released after being driven low
    uint32_t readreg_running;      ///< core register reads while the core runs
    uint32_t bad_reads;            ///< read_mem32 with unaligned address or length
    uint64_t read_lo;              ///< lowest address read with read_mem32
    uint64_t read_hi;              ///< end (exclusive) of the highest block read with read_mem32
    uint32_t l4_cr_writes;         ///< writes to FLASH_CR (erase and program steps)
    uint32_t optstrt_writes;       ///< writes to FLASH_CR with OPTSTRT (option byte programming)
    uint32_t optr_writes;          ///< writes to FLASH_OPTR
    uint32_t optr;                 ///< last value written to FLASH_OPTR
    uint32_t opt_reg;              ///< option register that reads as the last value written to it, 0 for none
    uint32_t opt_reg_val;          ///< last value written to opt_reg
    uint32_t loader_runs;          ///< runs of the flash loader
    uint32_t idcode;               ///< value of DBGMCU_IDCODE
    bool fail_nrst_release;        ///< releasing NRST fails
    bool fail_run_loader;          ///< starting the flash loader fails
    bool fail_read_r2;             ///< reading r2 fails
    int32_t fail_write_reg;        ///< index of the core register whose write fails, -1 for none
    uint32_t fail_read_addr;       ///< register whose read fails without a value, 0 for none
    uint32_t fail_read_skip;       ///< reads of fail_read_addr that succeed before
    uint32_t fail_read_seen;       ///< reads of fail_read_addr, the failed ones included
    uint32_t writes_at_fail;       ///< register writes before the first failed read, UINT32_MAX without one
    uint32_t fail_write_mem_addr;  ///< address of a block whose write (write_mem32, write_mem8) fails, 0 for none
    uint32_t mem_writes;           ///< calls of write_mem32 and write_mem8
    uint32_t corrupt_addr;         ///< address of a byte that does not keep the value written to it, 0 for none
    uint32_t flag_reg;             ///< status register with an injected error flag, 0 for none
    uint32_t flag_val;             ///< value of flag_reg while the flag is set
    uint32_t flag_set_addr;        ///< a write to this address sets the flag
    uint32_t flag_clr_addr;        ///< a write of flag_clr_bit to this address clears the flag
    uint32_t flag_clr_bit;
    bool flag_active;              ///< the flag is set
    uint32_t reg_write_addr[MAX_REG_WRITES]; ///< writes outside of the emulated memory (registers): address
    uint32_t reg_write_val[MAX_REG_WRITES];  ///< and value
    uint32_t n_reg_writes;         ///< number of these writes
    uint32_t reg_read_addr[MAX_REG_READS];   ///< registers that read as reg_read_val instead of 0
    uint32_t reg_read_val[MAX_REG_READS];
    uint32_t n_reg_reads;          ///< number of entries in reg_read_addr
    uint32_t loader_target;        ///< r1 of the last loader run
    uint32_t loader_count;         ///< r2 of the last loader run
    uint32_t stop_cr;              ///< the first write to FLASH_CR with these bits set raises SIGINT, 0 for none
    bool stop_halt;                ///< stlink_backend_t::force_debug raises SIGINT
    uint32_t n_close;              ///< calls of stlink_backend_t::close
};


/** How a device family programs the option bytes (see stlink_write_option_bytes()) */
enum ob_layout {
    OB_ONE_WORD,     ///< one 32 bit value from option_base into the option register (value_reg)
    OB_READ_ONLY,    ///< not programmed, the option registers are written instead (STM32F7)
    OB_WORDS,        ///< 32 bit words from a word aligned address
    OB_F0,           ///< the whole area from option_base with the flash loader (STM32F0/F1/F3)
};

/** Option bytes of a device family as in its chip description */
struct ob_family {
    const char *name;
    enum stm32_flash_type type;
    uint32_t chip_id;
    uint32_t base;            ///< option_base
    uint32_t size;            ///< option_size
    enum ob_layout layout;
    uint32_t value_reg;       ///< OB_ONE_WORD: register that receives the value
    uint32_t value_mask;      ///< bits of value_reg compared (the start bit is set on STM32F2/F4)
    uint32_t offset;          ///< OB_WORDS: an offset that is programmed, 0 for none
    uint32_t read_addr;       ///< register that reads as read_val (option write enable of STM32F0/F1/F3)
    uint32_t read_val;
};

/** FLASH_OPTR of a device family and the start of the option byte programming */
struct optr_family {
    const char *name;         ///< name of the family in ob_families
    uint32_t optr;            ///< address of FLASH_OPTR
    uint32_t cr;              ///< control register with the start bit
    uint32_t optstrt;         ///< start bit of the option byte programming
    bool st_flash;            ///< st-flash --area=optcr is checked as well
};


/* === Variables === */

static struct mock_target mt;
static stlink_backend_t mock_backend;
static char tmp_dir[64];
static uint32_t ob_index;    // family checked by check_option_family()
static uint32_t f7_api;      // function checked by check_f7_optcr_read(), index of f7_api_names
static const struct ob_family *open_family; // family of __wrap_stlink_open_usb(), NULL for the STM32L45x
static bool open_from_chip;  // __wrap_stlink_open_usb() loads the chip description of the device mt.idcode

static const struct ob_family ob_families[] = {
    {"C0", STM32_FLASH_TYPE_C0, STM32_CHIPID_C031xx, 0x1fff7800, 0x80, OB_ONE_WORD,
     STM32_FLASH_C0_OPTR, 0xffffffff, 0, 0, 0},
    {"F0/F1/F3", STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F1_MD, 0x1ffff800, 0x10, OB_F0,
     0, 0, 0, FLASH_CR, 1U << FLASH_CR_OPTWRE},
    {"F2/F4", STM32_FLASH_TYPE_F2_F4, STM32_CHIPID_F4, 0x40023c14, 0x4, OB_ONE_WORD,
     STM32_FLASH_F4_OPTCR, 0xfffffffc, 0, 0, 0},
    {"F7", STM32_FLASH_TYPE_F7, STM32_CHIPID_F7, 0x1fff0000, 0x20, OB_READ_ONLY, 0, 0, 0, 0, 0},
    {"G0", STM32_FLASH_TYPE_G0, STM32_CHIPID_G0_CAT2, 0x1fff7800, 0x80, OB_ONE_WORD,
     STM32_FLASH_Gx_OPTR, 0xffffffff, 0, 0, 0},
    {"G4", STM32_FLASH_TYPE_G4, STM32_CHIPID_G4_CAT2, 0x1ffff800, 0x4, OB_ONE_WORD,
     STM32_FLASH_Gx_OPTR, 0xffffffff, 0, 0, 0},
    {"H5", STM32_FLASH_TYPE_H5, STM32_CHIPID_H5xx, 0x40022050, 0x4, OB_ONE_WORD,
     STM32_FLASH_H5_OPTSR_PRG, 0xffffffff, 0, 0, 0},
    {"C5", STM32_FLASH_TYPE_C5, STM32_CHIPID_C53x_C54x, 0x40022050, 0x4, OB_ONE_WORD,
     STM32_FLASH_C5_OPTSR_PRG, 0xffffffff, 0, 0, 0},
    {"H7", STM32_FLASH_TYPE_H7, STM32_CHIPID_H74xxx, 0x52002020, 0x2c, OB_WORDS, 0, 0, 0xc, 0, 0},
    {"L0", STM32_FLASH_TYPE_L0_L1, STM32_CHIPID_L0_CAT2, 0x1ff80000, 0x20, OB_WORDS, 0, 0, 4, 0, 0},
    {"L4", STM32_FLASH_TYPE_L4, STM32_CHIPID_L45x_L46x, 0x1fff7800, 0x4, OB_ONE_WORD,
     REG_L4_OPTR, 0xffffffff, 0, 0, 0},
    {"L5", STM32_FLASH_TYPE_L5, STM32_CHIPID_L5x2xx, 0x40022040, 0x4, OB_WORDS, 0, 0, 0, 0, 0},
    {"U3", STM32_FLASH_TYPE_U3, STM32_CHIPID_U375_U385, 0x40022040, 0x30, OB_WORDS, 0, 0, 4, 0, 0},
    {"U5", STM32_FLASH_TYPE_U5, STM32_CHIPID_U535_U545, 0x40022040, 0x4, OB_WORDS, 0, 0, 0, 0, 0},
    {"WB", STM32_FLASH_TYPE_WB_WL, STM32_CHIPID_WB55, 0x1fff8000, 0x80, OB_WORDS, 0, 0, 4, 0, 0},
    {"U031", STM32_FLASH_TYPE_C0, STM32_CHIPID_U031xx, 0x1fff7000, 0x1000, OB_ONE_WORD,
     STM32_FLASH_C0_OPTR, 0xffffffff, 0, 0, 0},
    {"U073/U083", STM32_FLASH_TYPE_C0, STM32_CHIPID_U073xx_U083xx, 0x1fff7000, 0x1000, OB_ONE_WORD,
     STM32_FLASH_C0_OPTR, 0xffffffff, 0, 0, 0},
};

static const struct optr_family optr_families[] = {
    {"C0", STM32_FLASH_C0_OPTR, STM32_FLASH_C0_CR, 1U << STM32_FLASH_C0_CR_OPTSTRT, false},
    {"U031", STM32_FLASH_C0_OPTR, STM32_FLASH_C0_CR, 1U << STM32_FLASH_C0_CR_OPTSTRT, false},
    {"U073/U083", STM32_FLASH_C0_OPTR, STM32_FLASH_C0_CR, 1U << STM32_FLASH_C0_CR_OPTSTRT, false},
    {"L5", STM32_FLASH_L5_U3_U5_OPTR, STM32_FLASH_L5_U3_U5_NSCR, 1U << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT, true},
    {"U3", STM32_FLASH_L5_U3_U5_OPTR, STM32_FLASH_L5_U3_U5_NSCR, 1U << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT, true},
    {"U5", STM32_FLASH_L5_U3_U5_OPTR, STM32_FLASH_L5_U3_U5_NSCR, 1U << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT, true},
};

// functions that program FLASH_OPTCR1 of STM32F7
static const char *const f7_api_names[] = {"stlink_write_option_control_register1_32",
                                           "stlink_write_option_bytes_boot_add32", "stlink_write_option_bytes"};

// values of FLASH_OPTR: ST production values of STM32L5, U5 and U3 (RM0438, RM0456, RM0487), a pattern
static const uint32_t optr_values[] = {0x7feff8aaU, 0x1feff8aaU, 0x1feff0aaU, 0x12345678U};


/* === Functions === */

stlink_t *__wrap_stlink_open_usb(enum ugly_loglevel verbose, enum connect_type connect,
                                 char serial[STLINK_SERIAL_BUFFER_SIZE], int32_t freq);
int32_t st_flash_main(int32_t ac, char **av);

/**
  * @brief  Private Helper Function
  *         Map a target address to the emulated memory.
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval Pointer to the bytes, NULL if the range is not inside one region
  */
static uint8_t *mock_map(uint32_t addr, uint32_t len) {
    uint64_t end = (uint64_t) addr + len;

    if(addr >= FL_BASE && end <= (uint64_t) FL_BASE + FL_SIZE) { return (mt.flash + (addr - FL_BASE)); }
    if(addr >= SR_BASE && end <= (uint64_t) SR_BASE + SR_SIZE) { return (mt.sram + (addr - SR_BASE)); }
    if(addr >= OTP_BASE && end <= (uint64_t) OTP_BASE + OTP_SIZE) { return (mt.otp + (addr - OTP_BASE)); }
    return (NULL);
}

/**
  * @brief  Private Helper Function
  *         Emulate a reset of the target.
  * @retval None
  * @note   With DEMCR.VC_CORERESET and C_DEBUGEN set the core halts at the
  *         reset vector (vector catch, DFSR.VCATCH). With C_HALT and C_DEBUGEN
  *         set it halts only if mt.halt_persists is set.
  * @note   MSP and PC are loaded from the vector table at the start of the
  *         flash, so an erased flash gives the MSP 0xfffffffc.
  */
static void mock_reset(void) {
    mt.reset_st = true;
    mt.regs[15] = stlink_buf_read_u32(mt.flash, 4) & ~1U;
    mt.regs[16] = 1U << 24;
    mt.regs[17] = stlink_buf_read_u32(mt.flash, 0) & ~3U;
    memset(mt.special, 0, sizeof(mt.special));

    if(mt.c_debugen && (mt.demcr & STM32_REG_CM3_DEMCR_VC_CORERESET)) {
        mt.halted = true;
        mt.c_halt = true;
        mt.dfsr |= STM32_REG_DFSR_VCATCH;
    } else if(mt.c_debugen && mt.c_halt && mt.halt_persists) {
        mt.halted = true;
    } else {
        mt.halted = false;
        mt.c_halt = false;
    }
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_debug32: debug registers, the
  *         identification registers, the option register mt.opt_reg, the
  *         STM32U3 voltage range (range 1 ready), the status register
  *         mt.flag_reg and the emulated memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  data Receives the value
  * @retval 0 on success, -1 for an injected failure (mt.fail_read_addr); the
  *         value is not written then, as by the libusb backend
  */
static int32_t mock_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    uint8_t *p = mock_map(addr, 4);

    if(mt.fail_read_addr != 0 && addr == mt.fail_read_addr) {
        mt.fail_read_seen++;

        if(mt.fail_read_skip == 0) {
            if(mt.writes_at_fail == UINT32_MAX) { mt.writes_at_fail = mt.n_reg_writes; }

            stlink_set_error(sl, STLINK_ERR_TRANSPORT);
            return (-1);
        }

        mt.fail_read_skip--;
    }

    *data = 0;

    if(addr == STM32_REG_DHCSR) {
        *data = (mt.c_debugen ? STM32_REG_DHCSR_C_DEBUGEN : 0) | (mt.c_halt ? STM32_REG_DHCSR_C_HALT : 0) |
                (mt.halted ? (STM32_REG_DHCSR_S_HALT | STM32_REG_DHCSR_S_REGRDY) : 0) |
                (mt.reset_st ? STM32_REG_DHCSR_S_RESET_ST : 0);
        mt.reset_st = false;
    } else if(addr == STM32_REG_CM3_DEMCR) {
        *data = mt.demcr;
    } else if(addr == STM32_REG_DFSR) {
        *data = mt.dfsr;
    } else if(addr == STM32_REG_CM3_CPUID) {
        *data = CPUID_CM4;
    } else if(addr == REG_IDCODE) {
        *data = mt.idcode;
    } else if(addr == REG_FSIZE) {
        *data = FL_SIZE / 1024;
    } else if(mt.opt_reg != 0 && addr == mt.opt_reg) {
        *data = mt.opt_reg_val;
    } else if(mt.flag_active && addr == mt.flag_reg) {
        *data = mt.flag_val;
    } else if(addr == STM32U3_PWR_VOSR) { // STM32U3: voltage range 1 set and ready
        *data = (1u << STM32U3_PWR_VOSR_R1EN) | (1u << STM32U3_PWR_VOSR_BOOSTEN) | (1u << STM32U3_PWR_VOSR_R1RDY) |
                (1u << STM32U3_PWR_VOSR_BOOSTRDY);
    } else if(p != NULL) {
        *data = stlink_buf_read_u32(p, 0);
    } else {
        for(uint32_t i = 0; i < mt.n_reg_reads; i++) {
            if(mt.reg_read_addr[i] == addr) { *data = mt.reg_read_val[i]; }
        }
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_debug32.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  data Value
  * @retval 0
  * @note   Writes to other peripheral registers are ignored, so the flash
  *         controller reads as idle, unlocked and without errors.
  * @note   The emulated memory holds the bytes of the target: a word is stored
  *         little endian, whatever the byte order of the host is.
  */
static int32_t mock_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    uint8_t *p = mock_map(addr, 4);

    (void) sl;

    if(mt.opt_reg != 0 && addr == mt.opt_reg) { mt.opt_reg_val = data; }

    if(mt.flag_reg != 0 && addr == mt.flag_set_addr) { mt.flag_active = true; }

    if(mt.flag_reg != 0 && addr == mt.flag_clr_addr && (data & mt.flag_clr_bit)) { mt.flag_active = false; }

    if(addr == STM32_REG_DHCSR && (data & 0xffff0000U) == DHCSR_KEY) {
        if(mt.c_debugen && !(data & STM32_REG_DHCSR_C_DEBUGEN)) {
            mt.halted_at_detach = mt.halted;
            mt.detach_count++;
        }

        mt.c_debugen = (data & STM32_REG_DHCSR_C_DEBUGEN) != 0;
        mt.c_halt = (data & STM32_REG_DHCSR_C_HALT) != 0;
        mt.halted = mt.c_debugen && mt.c_halt;
    } else if(addr == STM32_REG_CM3_DEMCR) {
        mt.demcr = data;
    } else if(addr == STM32_REG_DFSR) {
        mt.dfsr &= ~data;
    } else if(addr == STM32_REG_AIRCR) {
        if((data & 0xffff0000U) == AIRCR_KEY && (data & STM32_REG_AIRCR_SYSRESETREQ)) { mock_reset(); }

        if((data & 0xffff0000U) == AIRCR_KEY && (data & STM32_REG_AIRCR_VECTCLRACTIVE)) {
            if(mt.halted) {
                mt.regs[16] &= ~XPSR_IPSR; // no active exception, Thread mode
            } else {
                mt.bad_core_writes++;
            }
        }
    } else if(addr == REG_L4_CR) {
        if(data & mt.stop_cr) {
            mt.stop_cr = 0;
            raise(SIGINT);
        }

        mt.l4_cr_writes++;
        mt.optstrt_writes += (data & L4_OPTSTRT) ? 1 : 0;
    } else if(addr == REG_L4_OPTR) {
        mt.optr_writes++;
        mt.optr = data;
    } else if(p != NULL) {
        stlink_buf_write_u32(p, data);
    }

    if(p == NULL && mt.n_reg_writes < MAX_REG_WRITES) {
        mt.reg_write_addr[mt.n_reg_writes] = addr;
        mt.reg_write_val[mt.n_reg_writes] = data;
    }

    if(p == NULL) { mt.n_reg_writes++; }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_mem32: records the range.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval 0 on success, -1 for an unaligned address or length (as the library
  *         requires them aligned) or an unmapped range (bus fault)
  */
static int32_t mock_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    uint8_t *p = mock_map(addr, len);

    if(addr % 4 != 0 || len % 4 != 0) {
        mt.bad_reads++;
        return (-1);
    }

    if(addr < mt.read_lo) { mt.read_lo = addr; }
    if((uint64_t) addr + len > mt.read_hi) { mt.read_hi = (uint64_t) addr + len; }

    if(p == NULL) { return (-1); }

    memcpy(sl->q_buf, p, len);
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_mem32 and write_mem8.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval 0 on success, -1 for an unmapped range or an injected failure
  *         (mt.fail_write_mem_addr)
  * @note   The byte at mt.corrupt_addr gets another value than the one written.
  */
static int32_t mock_write_mem(stlink_t *sl, uint32_t addr, uint16_t len) {
    uint8_t *p = mock_map(addr, len);

    mt.mem_writes++;

    if(mt.fail_write_mem_addr != 0 && addr == mt.fail_write_mem_addr) {
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    if(p == NULL) { return (-1); }

    memcpy(p, sl->q_buf, len);

    if(mt.corrupt_addr >= addr && mt.corrupt_addr - addr < len) { p[mt.corrupt_addr - addr] ^= 0x01; }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_reg.
  * @param  sl   Pointer to the stlink context
  * @param  idx  Register index
  * @param  regp Receives the register
  * @retval 0 on success, -1 while the core runs (DCRSR is only accessible in
  *         Debug state) or for an injected failure of r2
  */
static int32_t mock_read_reg(stlink_t *sl, int32_t idx, struct stlink_reg *regp) {
    if(!mt.halted) {
        mt.readreg_running++;
        stlink_set_error(sl, STLINK_ERR_TARGET);
        return (-1);
    }

    if(idx == 2 && mt.fail_read_r2) {
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    if(idx == 16) {
        regp->xpsr = mt.regs[16];
    } else if(idx < 16) {
        regp->r[idx] = mt.regs[idx];
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_reg.
  * @param  sl  Pointer to the stlink context
  * @param  val Value
  * @param  idx Register index
  * @retval 0 on success, -1 for an injected failure (mt.fail_write_reg), the
  *         register keeps its value then
  * @note   A write while the core runs has no effect and is counted. The
  *         exception number in xPSR is only changed by VECTCLRACTIVE and a
  *         reset, so that no check relies on writing it.
  */
static int32_t mock_write_reg(stlink_t *sl, uint32_t val, int32_t idx) {
    if(idx == mt.fail_write_reg) {
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    if(!mt.halted) {
        mt.bad_core_writes++;
        return (0);
    }

    if(idx == 16) { val = (val & ~XPSR_IPSR) | (mt.regs[16] & XPSR_IPSR); }

    if(idx >= 0 && idx < 21) { mt.regs[idx] = val; }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_unsupported_reg: CONTROL, FAULTMASK,
  *         BASEPRI and PRIMASK.
  * @param  sl    Pointer to the stlink context
  * @param  val   Value in bits 31..24
  * @param  r_idx Register index 0x1C..0x1F
  * @param  regp  Not used
  * @retval 0 on success, -1 for another register
  * @note   A write while the core runs has no effect and is counted.
  */
static int32_t mock_write_unsupported_reg(stlink_t *sl, uint32_t val, int32_t r_idx, struct stlink_reg *regp) {
    (void) sl;
    (void) regp;

    if(r_idx < 0x1C || r_idx > 0x1F) { return (-1); }

    if(!mt.halted) {
        mt.bad_core_writes++;
        return (0);
    }

    mt.special[r_idx - 0x1C] = (uint8_t) (val >> 24);
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_all_regs.
  * @param  sl   Pointer to the stlink context
  * @param  regp Receives the registers
  * @retval 0
  */
static int32_t mock_read_all_regs(stlink_t *sl, struct stlink_reg *regp) {
    (void) sl;
    memset(regp, 0, sizeof(*regp));
    memcpy(regp->r, mt.regs, sizeof(regp->r));
    regp->xpsr = mt.regs[16];
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::run; RUN_FLASH_LOADER emulates the loader.
  * @param  sl   Pointer to the stlink context
  * @param  type RUN_NORMAL or RUN_FLASH_LOADER
  * @retval 0 on success, -1 for an injected failure of the loader start
  * @note   The loader copies blocks of 8 bytes (the STM32L4 loader) from r0 to
  *         r1 and subtracts them from r2 until r2 is no longer positive, then
  *         the core halts at its breakpoint.
  */
static int32_t mock_run(stlink_t *sl, enum run_type type) {
    if(type == RUN_FLASH_LOADER) {
        if(mt.fail_run_loader) {
            stlink_set_error(sl, STLINK_ERR_TRANSPORT);
            return (-1);
        }

        int32_t count = (int32_t) mt.regs[2];

        mt.loader_runs++;
        mt.loader_target = mt.regs[1];
        mt.loader_count = mt.regs[2];

        do {
            uint8_t *src = mock_map(mt.regs[0], 8);
            uint8_t *dst = mock_map(mt.regs[1], 8);

            if(src != NULL && dst != NULL) { memcpy(dst, src, 8); }

            if(mt.regs[1] >= OTP_BASE && mt.regs[1] + 8 <= OTP_BASE + OTP_SIZE) {
                memset(mt.otp_prog + (mt.regs[1] - OTP_BASE), 1, 8);
            }

            mt.regs[0] += 8;
            mt.regs[1] += 8;
            count -= 8;
        } while(count > 0);

        mt.regs[2] = (uint32_t) count;
        mt.halted = true;
        mt.c_halt = true;
        return (0);
    }

    mt.halted = false;
    mt.c_halt = false;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::status (as the libusb backend with debug API V2).
  * @param  sl Pointer to the stlink context
  * @retval 0
  */
static int32_t mock_status(stlink_t *sl) {
    sl->core_stat = mt.halted ? TARGET_HALTED : TARGET_RUNNING;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::force_debug: halt the core.
  * @param  sl Pointer to the stlink context
  * @retval 0
  */
static int32_t mock_force_debug(stlink_t *sl) {
    (void) sl;

    if(mt.stop_halt) {
        mt.stop_halt = false;
        raise(SIGINT);
    }

    mt.c_debugen = true;
    mt.c_halt = true;
    mt.halted = true;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::reset (system reset command of the ST-LINK).
  * @param  sl Pointer to the stlink context
  * @retval 0
  */
static int32_t mock_sys_reset(stlink_t *sl) {
    (void) sl;
    mock_reset();
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::jtag_reset: drive NRST.
  * @param  sl    Pointer to the stlink context
  * @param  value STLINK_DEBUG_APIV2_DRIVE_NRST_LOW or _HIGH
  * @retval 0 on success, -1 for an injected failure to release NRST
  */
static int32_t mock_jtag_reset(stlink_t *sl, int32_t value) {
    if(value == STLINK_DEBUG_APIV2_DRIVE_NRST_LOW) {
        mt.nrst_low = true;
        return (0);
    }

    if(mt.fail_nrst_release) {
        stlink_set_error(sl, STLINK_ERR_TARGET);
        return (-1);
    }

    if(mt.nrst_low) {
        mt.nrst_low = false;
        mt.nrst_pulses++;
        mock_reset();
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::core_id.
  * @param  sl Pointer to the stlink context
  * @retval 0
  */
static int32_t mock_core_id(stlink_t *sl) {
    sl->core_id = 0x2ba01477;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::current_mode.
  * @param  sl Pointer to the stlink context
  * @retval STLINK_DEV_DEBUG_MODE
  */
static int32_t mock_current_mode(stlink_t *sl) {
    (void) sl;
    return (STLINK_DEV_DEBUG_MODE);
}

/**
  * @brief  Private Helper Function
  *         Mock of the backend functions without effect.
  * @param  sl Pointer to the stlink context
  * @retval 0
  */
static int32_t mock_ok(stlink_t *sl) {
    (void) sl;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::close; stlink_close() frees the handle.
  * @param  sl Pointer to the stlink context
  * @retval None
  */
static void mock_close(stlink_t *sl) {
    (void) sl;
    mt.n_close++;
}

static uint64_t now_ms = 0; // clock of clock_gettime() and usleep()

/**
  * @brief  Replacement of usleep() of the C library: advances the clock of the test.
  * @param  usec Time in microseconds
  * @retval 0
  */
int usleep(useconds_t usec) {
    now_ms += usec / 1000;
    return (0);
}

/**
  * @brief  Replacement of clock_gettime() of the C library: a clock that
  *         advances by 1 ms with every call.
  * @param  clock_id Not used
  * @param  tp       Receives the time
  * @retval 0
  * @note   The definition of the executable precedes the one of the C library
  *         for the whole process (symbol interposition), so time_ms() of the
  *         library reads this clock. A wait loop of the library ends after as
  *         many polls as its timeout has milliseconds, without waiting for them
  *         (30 s for wait_flash_busy(), 60 s for the option bytes of STM32H7).
  *         A mass erase (300 s) takes fewer polls: usleep() advances the clock as well.
  */
int clock_gettime(clockid_t clock_id, struct timespec *tp) {
    (void) clock_id;
    now_ms++;
    tp->tv_sec = (time_t) (now_ms / 1000);
    tp->tv_nsec = (long) (now_ms % 1000) * 1000000L;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Tell whether the library reads the clock of the test.
  * @retval true if time_ms() of the library advances by 1 ms with every call
  */
static bool clock_replaced(void) {
    uint32_t start = time_ms();

    return (time_ms() - start == 1 && time_ms() - start == 2);
}

/**
  * @brief  Private Helper Function
  *         Reset the emulated target: erased flash and OTP, core running.
  * @retval None
  */
static void mock_setup(void) {
    memset(&mt, 0, sizeof(mt));
    memset(mt.flash, 0xff, sizeof(mt.flash));
    memset(mt.otp, 0xff, sizeof(mt.otp));
    memset(mt.sram, ERASED, sizeof(mt.sram));
    mt.regs[16] = 1U << 24; // xPSR with the Thumb bit
    mt.idcode = IDCODE_L45x;
    mt.read_lo = UINT64_MAX;
    mt.fail_write_reg = -1;
    mt.writes_at_fail = UINT32_MAX;
}

/**
  * @brief  Replacement of stlink_open_usb() (linker option --wrap): a handle of
  *         the emulated STM32L45x, or with the flash type, chip id and option
  *         bytes of open_family if it is set.
  * @param  verbose Not used
  * @param  connect Not used
  * @param  serial  Not used
  * @param  freq    Not used
  * @retval New handle, freed by stlink_close()
  */
stlink_t *__wrap_stlink_open_usb(enum ugly_loglevel verbose, enum connect_type connect,
                                 char serial[STLINK_SERIAL_BUFFER_SIZE], int32_t freq) {
    stlink_t *sl = calloc(1, sizeof(stlink_t));

    (void) verbose;
    (void) connect;
    (void) serial;
    (void) freq;

    if(sl == NULL) { return (NULL); }

    sl->backend = &mock_backend;
    sl->core_stat = TARGET_UNKNOWN;
    sl->core_id = 0x2ba01477;
    sl->version.jtag_api = STLINK_JTAG_API_V2;
    sl->version.flags = STLINK_F_HAS_NRST;
    sl->chip_id = STM32_CHIPID_L45x_L46x;
    sl->flash_type = STM32_FLASH_TYPE_L4;
    sl->flash_base = FL_BASE;
    sl->flash_size = FL_SIZE;
    sl->flash_pgsz = FL_PGSZ;
    sl->sram_base = SR_BASE;
    sl->sram_size = SR_SIZE;
    sl->otp_base = OTP_BASE;
    sl->otp_size = OTP_SIZE;
    sl->option_base = OB_BASE;
    sl->option_size = OB_SIZE;

    if(open_family != NULL) {
        sl->flash_type = open_family->type;
        sl->chip_id = open_family->chip_id;
        sl->option_base = open_family->base;
        sl->option_size = open_family->size;
    }

    if(open_from_chip) {
        // st-flash has loaded the chip descriptions it found, which depends on the build type
        stlink_init_chipids(TEST_CHIPS_DIR);

        if(stlink_load_device_params(sl) != 0) {
            free(sl);
            return (NULL);
        }
    }

    return (sl);
}

/**
  * @brief  Private Helper Function
  *         Set up the emulated target as a device of config/chips.
  * @param  chip_id  Device id of the chip description
  * @param  flash_kb Flash size in KiB that the flash size register reads
  * @retval The chip description, NULL if there is none for @p chip_id
  * @note   The flash size register of the STM32L45x (REG_FSIZE) reads its own
  *         value. The chip descriptions of the source tree (TEST_CHIPS_DIR) are
  *         loaded again with every call.
  */
static const struct stlink_chipid_params *chip_setup(uint32_t chip_id, uint32_t flash_kb) {
    const struct stlink_chipid_params *params;

    stlink_init_chipids(TEST_CHIPS_DIR);
    params = stlink_chipid_get_params(chip_id);
    mock_setup();

    if(params != NULL) {
        mt.idcode = chip_id;
        mt.reg_read_addr[0] = params->flash_size_reg & ~3U;
        mt.reg_read_val[0] = (params->flash_size_reg & 2) ? (flash_kb << 16) : flash_kb;
        mt.n_reg_reads = 1;
    }

    return (params);
}

/**
  * @brief  Private Helper Function
  *         A handle of the device set up with chip_setup(), with the
  *         parameters that stlink_load_device_params() takes from its chip
  *         description and its registers.
  * @retval The handle, NULL if the parameters cannot be loaded
  */
static stlink_t *open_chip(void) {
    // the chip descriptions loaded by chip_setup() are used, not loaded again
    stlink_t *sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);

    if((sl != NULL) && (stlink_load_device_params(sl) != 0)) {
        free(sl);
        sl = NULL;
    }

    return (sl);
}

/**
  * @brief  Private Helper Function
  *         Path of a file in the temporary directory of the test.
  * @param  name File name
  * @retval Pointer to a static buffer
  */
static const char *tmp_path(const char *name) {
    static char path[4][128];
    static uint32_t next = 0;
    char *p = path[next++ % 4];

    snprintf(p, sizeof(path[0]), "%s/%s", tmp_dir, name);
    return (p);
}

/**
  * @brief  Private Helper Function
  *         Run st-flash with a command line.
  * @param  args Arguments separated by single spaces, without the program name
  * @retval Return value of st-flash
  */
static int32_t run_st_flash(const char *args) {
    char line[512];
    char *av[16];
    int32_t ac = 0;

    snprintf(line, sizeof(line), "%s", args);
    av[ac++] = "st-flash";

    for(char *t = strtok(line, " "); t != NULL && ac < 15; t = strtok(NULL, " ")) { av[ac++] = t; }

    av[ac] = NULL;
    fflush(stdout);
    return (st_flash_main(ac, av));
}

/**
  * @brief  Private Helper Function
  *         Write a file.
  * @param  path File
  * @param  data Content
  * @param  len  Number of bytes
  * @retval None
  */
static void write_file(const char *path, const uint8_t *data, uint32_t len) {
    FILE *f = fopen(path, "wb");

    CHECK(f != NULL);

    if(f == NULL) { return; }

    CHECK(fwrite(data, 1, len, f) == len);
    fclose(f);
}

/**
  * @brief  Private Helper Function
  *         Read a file.
  * @param  path File
  * @param  buf  Receives the content
  * @param  max  Size of @p buf
  * @retval Number of bytes read, -1 if the file cannot be opened
  */
static int32_t read_file(const char *path, uint8_t *buf, uint32_t max) {
    FILE *f = fopen(path, "rb");
    size_t n;

    if(f == NULL) { return (-1); }

    n = fread(buf, 1, max, f);
    fclose(f);
    return ((int32_t) n);
}

/**
  * @brief  Private Helper Function
  *         Run st-flash and collect what it prints to stdout.
  * @param  args Arguments as for run_st_flash()
  * @param  out  Receives the output as a string
  * @param  max  Size of @p out
  * @retval Return value of st-flash
  */
static int32_t run_st_flash_stdout(const char *args, char *out, uint32_t max) {
    const char *path = tmp_path("stdout.txt");
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    int saved = dup(STDOUT_FILENO);
    int32_t ret;
    int32_t n;

    CHECK(fd >= 0 && saved >= 0);
    fflush(stdout);
    dup2(fd, STDOUT_FILENO);
    close(fd);
    ret = run_st_flash(args);
    fflush(stdout);
    dup2(saved, STDOUT_FILENO);
    close(saved);

    n = read_file(path, (uint8_t *) out, max - 1);
    out[(n > 0) ? n : 0] = '\0';
    remove(path);
    return (ret);
}

/**
  * @brief  Private Helper Function
  *         Append the records of one data block to an Intel HEX file.
  * @param  f    Open file
  * @param  addr Address of the first byte
  * @param  data Bytes
  * @param  len  Number of bytes, the block must not cross a 64 KiB boundary
  * @retval None
  */
static void write_ihex_block(FILE *f, uint32_t addr, const uint8_t *data, uint32_t len) {
    uint8_t sum = (uint8_t) (2 + 4 + (addr >> 24) + (addr >> 16));

    fprintf(f, ":02000004%04X%02X\n", addr >> 16, (uint8_t) (0x100 - sum));

    for(uint32_t off = 0; off < len; off += 16) {
        uint32_t n = (len - off > 16) ? 16 : len - off;
        uint32_t a = (addr + off) & 0xffff;

        sum = (uint8_t) (n + (a >> 8) + a);
        fprintf(f, ":%02X%04X00", n, a);

        for(uint32_t i = 0; i < n; i++) {
            fprintf(f, "%02X", data[off + i]);
            sum += data[off + i];
        }

        fprintf(f, "%02X\n", (uint8_t) (0x100 - sum));
    }
}

/**
  * @brief  Private Helper Function
  *         Count the open file descriptors of the process.
  * @retval Number of entries in /proc/self/fd
  */
static int32_t count_fds(void) {
    DIR *d = opendir("/proc/self/fd");
    int32_t n = 0;

    if(d == NULL) { return (-1); }

    while(readdir(d) != NULL) { n++; }

    closedir(d);
    return (n);
}

/**
  * @brief  Private Helper Function
  *         Run a check in a child process that is stopped after GUARD_SECONDS.
  * @param  name Name of the check for the output
  * @param  fn   The check
  * @retval None
  * @note   A check that does not end (endless loop) or crashes counts as
  *         failed, and the other checks still run.
  */
static void run_guarded(const char *name, void (*fn)(void)) {
    int status = 0;
    pid_t pid;

    fflush(stdout);
    fflush(stderr);
    pid = fork();

    if(pid == 0) {
        alarm(GUARD_SECONDS);
        failures = 0;
        fn();
        fflush(stdout);
        fflush(stderr);
        _exit(failures != 0 ? 1 : 0);
    }

    CHECK(pid > 0);

    if(pid <= 0) { return; }

    waitpid(pid, &status, 0);

    if(WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM) {
        fprintf(stderr, "FAILED %s: no result after %d s (endless loop)\n", name, GUARD_SECONDS);
        failures++;
    } else if(WIFSIGNALED(status)) {
        fprintf(stderr, "FAILED %s: terminated by signal %d\n", name, WTERMSIG(status));
        failures++;
    } else if(!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "FAILED %s\n", name);
        failures++;
    }
}

/**
  * @brief  Private Helper Function
  *         st-flash read: the SRAM up to its end without a size, unaligned ranges.
  * @retval None
  */
static void check_read(void) {
    static uint8_t buf[SR_SIZE + 16];
    char args[256];

    // without a size from above the SRAM base: up to the end of the SRAM
    mock_setup();
    for(uint32_t i = 0; i < SR_SIZE; i++) { mt.sram[i] = (uint8_t) (i * 7 + 3); }
    snprintf(args, sizeof(args), "read %s 0x20000100 0", tmp_path("sram.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.read_hi <= (uint64_t) SR_BASE + SR_SIZE);
    CHECK(read_file(tmp_path("sram.bin"), buf, sizeof(buf)) == (int32_t) (SR_SIZE - 0x100));
    CHECK(memcmp(buf, mt.sram + 0x100, SR_SIZE - 0x100) == 0);

    // unaligned start in the flash: aligned words only, the bytes of the range in the file
    mock_setup();
    for(uint32_t i = 0; i < 64; i++) { mt.flash[i] = (uint8_t) (0x40 + i); }
    snprintf(args, sizeof(args), "read %s 0x08000001 7", tmp_path("fl.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.bad_reads == 0);
    CHECK(mt.read_lo >= FL_BASE && mt.read_hi <= FL_BASE + 8);
    CHECK(read_file(tmp_path("fl.bin"), buf, sizeof(buf)) == 7);
    CHECK(memcmp(buf, mt.flash + 1, 7) == 0);

    // unaligned range at the end of the SRAM: no access beyond it
    mock_setup();
    for(uint32_t i = 0; i < SR_SIZE; i++) { mt.sram[i] = (uint8_t) (i * 5 + 1); }
    snprintf(args, sizeof(args), "read %s 0x20007ffd 3", tmp_path("end.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.bad_reads == 0);
    CHECK(mt.read_hi <= (uint64_t) SR_BASE + SR_SIZE);
    CHECK(read_file(tmp_path("end.bin"), buf, sizeof(buf)) == 3);
    CHECK(memcmp(buf, mt.sram + SR_SIZE - 3, 3) == 0);
}

/**
  * @brief  Private Helper Function
  *         st-flash erase and reset: a failed reset is an error, --reset adds
  *         no reset; a failed reset of --reset is an error.
  * @retval None
  */
static void check_erase(void) {
    char args[256];

    mock_setup();
    mt.fail_nrst_release = true;
    CHECK(run_st_flash("erase") != 0);

    mock_setup();
    CHECK(run_st_flash("erase") == 0);
    CHECK(mt.nrst_pulses == 1);

    mock_setup();
    CHECK(run_st_flash("--reset erase") == 0);
    CHECK(mt.nrst_pulses == 1);

    mock_setup();
    mt.fail_nrst_release = true;
    CHECK(run_st_flash("reset") != 0);

    mock_setup();
    CHECK(run_st_flash("--reset reset") == 0);
    CHECK(mt.nrst_pulses == 1);

    // the reset of --reset after a command without reset
    mock_setup();
    mt.fail_nrst_release = true;
    snprintf(args, sizeof(args), "--reset read %s 0x08000000 0x100", tmp_path("rd.bin"));
    CHECK(run_st_flash(args) != 0);

    mock_setup();
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.nrst_pulses == 1);
}

/**
  * @brief  Private Helper Function
  *         st-flash options: --flash <size> and --flash=<size>; --area=option
  *         read with an optional file and without a size.
  * @retval None
  */
static void check_options(void) {
    static uint8_t buf[FL_SIZE];
    const uint8_t optr[4] = {0xaa, 0xf8, 0xef, 0xff};
    char args[256];

    // both forms force the flash size: a read without a size reads the forced size
    mock_setup();
    for(uint32_t i = 0; i < FL_SIZE; i++) { mt.flash[i] = (uint8_t) (i * 3 + 1); }
    snprintf(args, sizeof(args), "--flash=32k read %s 0x08000000 0", tmp_path("fs.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(read_file(tmp_path("fs.bin"), buf, sizeof(buf)) == 0x8000);
    remove(tmp_path("fs.bin"));
    snprintf(args, sizeof(args), "--flash 32k read %s 0x08000000 0", tmp_path("fs.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(read_file(tmp_path("fs.bin"), buf, sizeof(buf)) == 0x8000);
    CHECK(memcmp(buf, mt.flash, 0x8000) == 0);

    // the option bytes are read as one 32 bit value and stored in the file (little endian)
    mock_setup();
    mt.reg_read_addr[0] = OB_BASE;
    mt.reg_read_val[0] = stlink_buf_read_u32(optr, 0);
    mt.n_reg_reads = 1;
    snprintf(args, sizeof(args), "--area=option read %s", tmp_path("ob_rd.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(read_file(tmp_path("ob_rd.bin"), buf, sizeof(buf)) == 4);
    CHECK(memcmp(buf, optr, sizeof(optr)) == 0);

    // a size was accepted and ignored: rejected, nothing is read
    remove(tmp_path("ob_rd.bin"));
    snprintf(args, sizeof(args), "--area=option read %s 16", tmp_path("ob_rd.bin"));
    CHECK(run_st_flash(args) != 0);
    CHECK(read_file(tmp_path("ob_rd.bin"), buf, sizeof(buf)) == -1);

    // a file that cannot be opened is an error (st-flash returned 0)
    snprintf(args, sizeof(args), "--area=option read %s/no-such-dir/ob.bin", tmp_dir);
    CHECK(run_st_flash(args) != 0);

    // a file that cannot be written is an error and is closed (the file descriptor stayed open)
    int32_t fds = count_fds();
    CHECK(run_st_flash("--area=option read /dev/full") != 0);
    CHECK(count_fds() == fds);
}

/**
  * @brief  Private Helper Function
  *         st-flash write: a failed write is reported with the name of the
  *         function that failed, for Intel HEX data and for binary files.
  * @retval None
  */
static void check_write_messages(void) {
    uint8_t data[8] = {0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
    static const struct {
        uint32_t addr;         // address of the data
        uint32_t len;          // number of bytes
        const char *options;
        bool fail_loader;      // the flash loader fails, otherwise the range is rejected
        const char *ihex;      // function named for Intel HEX data
        const char *binary;    // function named for a binary file
    } cases[] = {
        {FL_BASE, 8, "", true, "stlink_mwrite_flash() == -1", "stlink_fwrite_flash() == -1"},
        {SR_BASE + SR_SIZE - 4, 8, "", false, "stlink_mwrite_sram() == -1", "stlink_fwrite_sram() == -1"},
        {OB_BASE, 2, "", false, "stlink_write_option_bytes() == -1", "stlink_fwrite_option_bytes() == -1"},
        {OTP_BASE, 8, "--area=otp ", true, "stlink_mwrite_flash() == -1", "stlink_fwrite_flash() == -1"},
    };
    static char out[4096];
    char args[256];
    FILE *f;

    for(uint32_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        f = fopen(tmp_path("msg.hex"), "w");
        CHECK(f != NULL);
        if(f == NULL) { return; }
        write_ihex_block(f, cases[i].addr, data, cases[i].len);
        fprintf(f, ":00000001FF\n");
        fclose(f);
        write_file(tmp_path("msg.bin"), data, cases[i].len);

        mock_setup();
        mt.fail_run_loader = cases[i].fail_loader;
        snprintf(args, sizeof(args), "%s--format ihex write %s", cases[i].options, tmp_path("msg.hex"));
        CHECK(run_st_flash_stdout(args, out, sizeof(out)) != 0);
        CHECK(strstr(out, cases[i].ihex) != NULL && strstr(out, cases[i].binary) == NULL);

        if(strstr(out, cases[i].ihex) == NULL) { fprintf(stderr, "  st-flash %s:\n%s", args, out); }

        mock_setup();
        mt.fail_run_loader = cases[i].fail_loader;
        snprintf(args, sizeof(args), "%swrite %s %#010x", cases[i].options, tmp_path("msg.bin"), cases[i].addr);
        CHECK(run_st_flash_stdout(args, out, sizeof(out)) != 0);
        CHECK(strstr(out, cases[i].binary) != NULL && strstr(out, cases[i].ihex) == NULL);

        if(strstr(out, cases[i].binary) == NULL) { fprintf(stderr, "  st-flash %s:\n%s", args, out); }
    }
}

/**
  * @brief  Private Helper Function
  *         No core register read while the core runs, the core runs when
  *         st-flash detaches.
  * @retval None
  */
static void check_core_state(void) {
    uint8_t img[256];
    char args[256];

    for(int32_t persists = 0; persists < 2; persists++) {
        mock_setup();
        mt.halt_persists = persists != 0;
        CHECK(run_st_flash("reset") == 0);
        CHECK(mt.readreg_running == 0);
        CHECK(mt.detach_count == 1 && !mt.halted_at_detach);
        CHECK(mt.nrst_pulses == 1);

        mock_setup();
        mt.halt_persists = persists != 0;
        CHECK(run_st_flash("erase") == 0);
        CHECK(mt.readreg_running == 0);
        CHECK(mt.detach_count == 1 && !mt.halted_at_detach);
    }

    // image with the initial stack pointer and the reset vector 0x08000101
    for(uint32_t i = 0; i < sizeof(img); i++) { img[i] = (uint8_t) i; }
    img[0] = 0x00; img[1] = 0x80; img[2] = 0x00; img[3] = 0x20;
    img[4] = 0x01; img[5] = 0x01; img[6] = 0x00; img[7] = 0x08;
    write_file(tmp_path("img.bin"), img, sizeof(img));

    // the written image is started, st-flash does not touch the running core
    mock_setup();
    snprintf(args, sizeof(args), "write %s 0x08000000", tmp_path("img.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(memcmp(mt.flash, img, sizeof(img)) == 0);
    CHECK(mt.regs[15] == 0x08000101);
    CHECK(mt.readreg_running == 0);
    CHECK(mt.detach_count == 1 && !mt.halted_at_detach);
    CHECK(mt.nrst_pulses == 0);

    // --reset: the vector catch armed before writing halts the core, st-flash resumes it
    mock_setup();
    snprintf(args, sizeof(args), "--reset write %s 0x08000000", tmp_path("img.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.readreg_running == 0);
    CHECK(mt.detach_count == 1 && !mt.halted_at_detach);
    CHECK(mt.nrst_pulses == 1);

    // a read halts the core, st-flash resumes it
    mock_setup();
    snprintf(args, sizeof(args), "read %s 0x08000000 0x100", tmp_path("rd.bin"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.readreg_running == 0);
    CHECK(mt.detach_count == 1 && !mt.halted_at_detach);
}

/**
  * @brief  Private Helper Function
  *         st-flash write of Intel HEX data to the OTP area.
  * @retval None
  */
static void check_otp_ihex(void) {
    uint8_t a[8] = {0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
    uint8_t b[8] = {0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28};
    uint8_t tail[16];
    uint8_t prog_bin[OTP_SIZE];
    char args[256];
    FILE *f;

    // two blocks with a gap of 24 bytes: rejected, nothing written
    f = fopen(tmp_path("gap.hex"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    write_ihex_block(f, OTP_BASE, a, sizeof(a));
    write_ihex_block(f, OTP_BASE + 0x20, b, sizeof(b));
    fprintf(f, ":00000001FF\n");
    fclose(f);

    mock_setup();
    snprintf(args, sizeof(args), "--area=otp --format ihex write %s", tmp_path("gap.hex"));
    CHECK(run_st_flash(args) != 0);

    uint32_t programmed = 0;
    uint32_t in_gap = 0;

    for(uint32_t i = 0; i < OTP_SIZE; i++) {
        programmed += mt.otp_prog[i];
        in_gap += (i >= sizeof(a) && i < 0x20) ? mt.otp_prog[i] : 0;
    }

    if(programmed != 0) {
        fprintf(stderr, "%u OTP bytes programmed, %u of them in the gap\n", programmed, in_gap);
    }

    CHECK(programmed == 0);

    // 8 bytes of data and 8 erased bytes: --opt skips the erased tail as for a binary file
    memcpy(tail, a, 8);
    memset(tail + 8, 0xff, 8);
    f = fopen(tmp_path("tail.hex"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    write_ihex_block(f, OTP_BASE, tail, sizeof(tail));
    fprintf(f, ":00000001FF\n");
    fclose(f);
    write_file(tmp_path("tail.bin"), tail, sizeof(tail));

    mock_setup();
    snprintf(args, sizeof(args), "--opt --area=otp write %s 0x1fff7000", tmp_path("tail.bin"));
    CHECK(run_st_flash(args) == 0);
    memcpy(prog_bin, mt.otp_prog, sizeof(prog_bin));
    CHECK(prog_bin[0] == 1 && prog_bin[7] == 1 && prog_bin[8] == 0);

    mock_setup();
    snprintf(args, sizeof(args), "--opt --area=otp --format ihex write %s", tmp_path("tail.hex"));
    CHECK(run_st_flash(args) == 0);
    CHECK(memcmp(mt.otp_prog, prog_bin, sizeof(prog_bin)) == 0);
    CHECK(memcmp(mt.otp, a, sizeof(a)) == 0);

    // without --opt all 16 bytes are written, as from the binary file
    mock_setup();
    snprintf(args, sizeof(args), "--area=otp --format ihex write %s", tmp_path("tail.hex"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.otp_prog[15] == 1 && mt.otp_prog[16] == 0);
    CHECK(mt.nrst_pulses == 1);
}

/**
  * @brief  Private Helper Function
  *         Range of the data in an Intel HEX file: 64 MiB are loaded, a larger range is rejected
  *         and returns no image.
  * @retval None
  */
static void check_ihex_range(void) {
    static const struct {
        uint32_t first, last; // addresses of the two data bytes
        uint32_t size;        // of the image, 0 if the file is rejected
    } cases[] = {
        {0x08000000, 0x080000ff, 0x100},
        {0x08000000, 0x0bffffff, 64U * 1024U * 1024U},
        {0x08000000, 0x0c000000, 0}, // secure alias of the flash
        {0x08000000, 0x1fff7800, 0}, // option bytes
        {0x00000000, 0xffffffff, 0},
    };
    const uint8_t data = 0x5a;

    for(uint32_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint8_t *mem = NULL;
        uint32_t size = 0, begin = 0;
        FILE *f = fopen(tmp_path("range.hex"), "w");

        CHECK(f != NULL);
        if(f == NULL) { return; }
        write_ihex_block(f, cases[i].first, &data, 1);
        write_ihex_block(f, cases[i].last, &data, 1);
        fputs(":00000001FF\n", f);
        fclose(f);

        CHECK(stlink_parse_ihex(tmp_path("range.hex"), 0xff, &mem, &size, &begin) == (cases[i].size ? 0 : -1));

        if(cases[i].size) {
            CHECK(mem != NULL && size == cases[i].size && begin == cases[i].first);
            CHECK(mem != NULL && mem[0] == data && mem[1] == 0xff && mem[size - 1] == data);
        } else {
            CHECK(mem == NULL);
        }

        free(mem);
    }
}

/**
  * @brief  Private Helper Function
  *         st-flash write of Intel HEX data and binary files to the option bytes.
  * @retval None
  * @note   The gap bytes were filled with the erased value (0xff) and written:
  *         options the file does not contain, e.g. the read protection level.
  * @note   STM32L4 programs FLASH_OPTR from the first word at the start of the
  *         option bytes: data that is shorter or starts behind it is rejected.
  */
static void check_option_ihex(void) {
    uint8_t ob[OB_SIZE] = {0xaa, 0xf8, 0xff, 0xef};
    uint8_t ob_tail[OB_SIZE] = {0xaa, 0xff, 0xff, 0xff};
    uint32_t optr_bin;
    char args[256];
    FILE *f;

    // the first and the last byte, the two bytes between them missing: rejected, nothing written
    f = fopen(tmp_path("ob_gap.hex"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    write_ihex_block(f, OB_BASE, ob, 1);
    write_ihex_block(f, OB_BASE + 3, ob + 3, 1);
    fprintf(f, ":00000001FF\n");
    fclose(f);

    mock_setup();
    snprintf(args, sizeof(args), "--format ihex write %s", tmp_path("ob_gap.hex"));
    CHECK(run_st_flash(args) != 0);

    if(mt.optr_writes != 0) { fprintf(stderr, "FLASH_OPTR written with %#010x\n", mt.optr); }

    CHECK(mt.optr_writes == 0);
    CHECK(mt.optstrt_writes == 0);

    // without gaps: written, then the target is reset
    f = fopen(tmp_path("ob.hex"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    write_ihex_block(f, OB_BASE, ob, sizeof(ob));
    fprintf(f, ":00000001FF\n");
    fclose(f);

    mock_setup();
    snprintf(args, sizeof(args), "--format ihex write %s", tmp_path("ob.hex"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.optr_writes == 1 && mt.optr == 0xeffff8aaU);
    CHECK(mt.optstrt_writes == 1);
    CHECK(mt.nrst_pulses == 1);

    // --opt does not apply to the option bytes: all bytes, as from a binary file
    f = fopen(tmp_path("ob_tail.hex"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    write_ihex_block(f, OB_BASE, ob_tail, sizeof(ob_tail));
    fprintf(f, ":00000001FF\n");
    fclose(f);
    write_file(tmp_path("ob_tail.bin"), ob_tail, sizeof(ob_tail));

    mock_setup();
    snprintf(args, sizeof(args), "--opt write %s 0x1fff7800", tmp_path("ob_tail.bin"));
    CHECK(run_st_flash(args) == 0);
    optr_bin = mt.optr;
    CHECK(mt.optr_writes == 1 && optr_bin == 0xffffffaaU);

    mock_setup();
    snprintf(args, sizeof(args), "--opt --format ihex write %s", tmp_path("ob_tail.hex"));
    CHECK(run_st_flash(args) == 0);
    CHECK(mt.optr_writes == 1 && mt.optr == optr_bin);

    // one byte behind the start of the option bytes: STM32L4 programs FLASH_OPTR only, from
    // the start; the word was read beyond the one byte of data and written to FLASH_OPTR
    f = fopen(tmp_path("ob_byte1.hex"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    write_ihex_block(f, OB_BASE + 1, ob + 1, 1);
    fprintf(f, ":00000001FF\n");
    fclose(f);

    mock_setup();
    snprintf(args, sizeof(args), "--format ihex write %s", tmp_path("ob_byte1.hex"));
    CHECK(run_st_flash(args) != 0);

    if(mt.optr_writes != 0) { fprintf(stderr, "FLASH_OPTR written with %#010x\n", mt.optr); }

    CHECK(mt.optr_writes == 0 && mt.optstrt_writes == 0);

    // binary files: 2 bytes at the start, 3 bytes behind it; the word was read beyond the data
    // of the file and written to FLASH_OPTR
    write_file(tmp_path("ob_short.bin"), ob, 2);
    write_file(tmp_path("ob_byte1.bin"), ob + 1, 3);

    mock_setup();
    snprintf(args, sizeof(args), "write %s 0x1fff7800", tmp_path("ob_short.bin"));
    CHECK(run_st_flash(args) != 0);

    if(mt.optr_writes != 0) { fprintf(stderr, "FLASH_OPTR written with %#010x\n", mt.optr); }

    CHECK(mt.optr_writes == 0 && mt.optstrt_writes == 0);

    mock_setup();
    snprintf(args, sizeof(args), "write %s 0x1fff7801", tmp_path("ob_byte1.bin"));
    CHECK(run_st_flash(args) != 0);

    if(mt.optr_writes != 0) { fprintf(stderr, "FLASH_OPTR written with %#010x\n", mt.optr); }

    CHECK(mt.optr_writes == 0 && mt.optstrt_writes == 0);
}

/**
  * @brief  Private Helper Function
  *         stlink_fread() with Intel HEX output to a full device: the stream is
  *         closed although writing fails.
  * @retval None
  * @note   The C library reports the failed write of its buffer to the call
  *         that fills it, and discards the buffer. Which record fails depends
  *         on the size of the buffer, so the read sizes are swept: for some of
  *         them a record written by stlink_fread_ihex_finalize() fails.
  */
static void check_fread_ihex_write_error(void) {
    stlink_t *sl;
    int32_t fds_before;
    uint32_t leaks = 0;

    if(access("/dev/full", W_OK) != 0) {
        printf("test-st-flash: /dev/full not available, write error check skipped\n");
        return;
    }

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    fds_before = count_fds();

    for(uint32_t size = 1; size <= 0x1800; size += 3) {
        CHECK(stlink_fread(sl, "/dev/full", true, SR_BASE, size) == -1);

        if(count_fds() != fds_before) {
            leaks++;
            fds_before = count_fds();
        }
    }

    if(leaks != 0) { fprintf(stderr, "%u streams not closed\n", leaks); }

    CHECK(leaks == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         A handle without page size as after an unknown flash type.
  * @retval The handle, NULL if out of memory
  */
static stlink_t *open_without_pagesize(void) {
    stlink_t *sl;

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);

    if(sl != NULL) {
        sl->flash_type = STM32_FLASH_TYPE_UNKNOWN;
        sl->flash_size = 0;
        sl->flash_pgsz = 0;
    }

    return (sl);
}

/**
  * @brief  Private Helper Function
  *         Page size 0: stlink_fread(), stlink_fcheck_flash() (check_file())
  *         and stlink_verify_write_flash() read in blocks of 6 KiB.
  * @retval None
  */
static void check_pgsz0_read(void) {
    stlink_t *sl = open_without_pagesize();
    uint8_t buf[0x100];

    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    for(uint32_t i = 0; i < SR_SIZE; i++) { mt.sram[i] = (uint8_t) (i * 3); }

    CHECK(stlink_fread(sl, tmp_path("pg0.bin"), false, SR_BASE, sizeof(buf)) == 0);
    CHECK(read_file(tmp_path("pg0.bin"), buf, sizeof(buf)) == (int32_t) sizeof(buf));
    CHECK(memcmp(buf, mt.sram, sizeof(buf)) == 0);
    CHECK(stlink_fcheck_flash(sl, tmp_path("pg0.bin"), SR_BASE) == 0);
    CHECK(stlink_verify_write_flash(sl, SR_BASE, buf, sizeof(buf)) == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         Page size 0 with a known flash type: the page loops are rejected.
  * @retval None
  */
static void check_pgsz0_flash(void) {
    stlink_t *sl;
    flash_loader_t fl;
    uint8_t data[16] = {0};

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    sl->flash_pgsz = 0;
    stlink_clear_error(sl);
    CHECK(stlink_check_address_alignment(sl, FL_BASE + FL_PGSZ) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);

    stlink_clear_error(sl);
    CHECK(stlink_erase_flash_section(sl, FL_BASE, FL_PGSZ, false) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
    CHECK(mt.l4_cr_writes == 0);

    // STM32F0/F1/F3 step through the data by pages
    sl->flash_type = STM32_FLASH_TYPE_F0_F1_F3;
    memset(&fl, 0, sizeof(fl));
    fl.loader_addr = SR_BASE;
    fl.buf_addr = SR_BASE + 0x100;
    stlink_clear_error(sl);
    CHECK(stlink_flashloader_write(sl, &fl, FL_BASE, data, sizeof(data)) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
    CHECK(mt.loader_runs == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         Page size 0 set in the structure: no division by 0 in the page erase
  *         and in the exported page number functions.
  * @retval None
  */
static void check_pgsz0_division(void) {
    stlink_t *sl;

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    sl->flash_pgsz = 0;
    CHECK(calculate_L4_page(sl, FL_BASE + 0x1000) == 0);
    CHECK(calculate_H7_sectornum(sl, FL_BASE + 0x40000, BANK_1) == 0);

    stlink_clear_error(sl);
    CHECK(stlink_erase_flash_page(sl, FL_BASE + FL_PGSZ) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
    CHECK(mt.l4_cr_writes == 0);

    sl->flash_type = STM32_FLASH_TYPE_H7;
    CHECK(stlink_erase_flash_page(sl, FL_BASE) == -1);
    sl->flash_type = STM32_FLASH_TYPE_G0;
    CHECK(stlink_erase_flash_page(sl, FL_BASE) == -1);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         stlink_fcheck_flash() (check_file()) from an unaligned address: only
  *         aligned words of the range are read, the bytes are compared.
  * @retval None
  */
static void check_fcheck_unaligned(void) {
    stlink_t *sl;
    uint8_t bad[7];

    mock_setup();
    for(uint32_t i = 0; i < 64; i++) { mt.flash[i] = (uint8_t) (0x40 + i); }
    write_file(tmp_path("chk.bin"), mt.flash + 1, 7);
    memcpy(bad, mt.flash + 1, sizeof(bad));
    bad[6] ^= 0x01;
    write_file(tmp_path("chk_bad.bin"), bad, sizeof(bad));

    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    CHECK(stlink_fcheck_flash(sl, tmp_path("chk.bin"), FL_BASE + 1) == 0);
    CHECK(mt.bad_reads == 0);
    CHECK(mt.read_lo >= FL_BASE && mt.read_hi <= FL_BASE + 8);
    CHECK(stlink_fcheck_flash(sl, tmp_path("chk_bad.bin"), FL_BASE + 1) == -1);
    CHECK(mt.bad_reads == 0);

    // at the end of the SRAM: no access beyond it
    for(uint32_t i = 0; i < SR_SIZE; i++) { mt.sram[i] = (uint8_t) (i * 5 + 1); }
    write_file(tmp_path("chk_end.bin"), mt.sram + SR_SIZE - 3, 3);
    mt.read_hi = 0;
    CHECK(stlink_fcheck_flash(sl, tmp_path("chk_end.bin"), SR_BASE + SR_SIZE - 3) == 0);
    CHECK(mt.bad_reads == 0);
    CHECK(mt.read_hi <= (uint64_t) SR_BASE + SR_SIZE);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         A chip description without page size is treated as an unknown flash type.
  * @retval None
  */
static void check_pgsz0_chip_file(void) {
    char chips[80];
    FILE *f;
    stlink_t *sl;

    snprintf(chips, sizeof(chips), "%s/chips", tmp_dir);
    CHECK(mkdir(chips, 0700) == 0);
    f = fopen(tmp_path("chips/no_pagesize.chip"), "w");
    CHECK(f != NULL);
    if(f == NULL) { return; }
    fprintf(f, "dev_type STM32L45x_L46x without flash_pagesize\n"
               "chip_id 0x462\n"
               "flash_type L4\n"
               "flash_size_reg 0x1fff75e0\n"
               "sram_size 0x8000\n"
               "bootrom_base 0x1fff0000\n"
               "bootrom_size 0x7000\n"
               "option_base 0x0\n"
               "option_size 0x0\n"
               "flags none\n"
               "otp_base 0x1fff7000\n"
               "otp_size 0x400\n");
    fclose(f);
    stlink_init_chipids(chips);

    mock_setup();
    sl = calloc(1, sizeof(stlink_t));
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    sl->backend = &mock_backend;
    CHECK(stlink_load_device_params(sl) == 0);
    CHECK(sl->chip_id == 0x462);
    CHECK(sl->flash_type == STM32_FLASH_TYPE_UNKNOWN);
    CHECK(sl->flash_size == 0);
    free(sl);

    remove(tmp_path("chips/no_pagesize.chip"));
    rmdir(chips);
}

/**
  * @brief  Private Helper Function
  *         stlink_flash_loader_run(): a failed start of the loader and a failed
  *         read of r2 are errors with the category of the backend.
  * @retval None
  */
static void check_loader_run(void) {
    stlink_t *sl;
    flash_loader_t fl;
    uint8_t data[64];

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (0x80 + i); }

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mock_force_debug(sl);
    CHECK(stlink_flash_loader_init(sl, &fl) == 0);

    stlink_clear_error(sl);
    CHECK(stlink_flash_loader_run(sl, &fl, FL_BASE, data, sizeof(data)) == 0);
    CHECK(stlink_last_error(sl) == STLINK_ERR_NONE);
    CHECK(memcmp(mt.flash, data, sizeof(data)) == 0);

    mt.fail_run_loader = true;
    stlink_clear_error(sl);
    CHECK(stlink_flash_loader_run(sl, &fl, FL_BASE + 0x100, data, sizeof(data)) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
    mt.fail_run_loader = false;

    mt.fail_read_r2 = true;
    stlink_clear_error(sl);
    CHECK(stlink_flash_loader_run(sl, &fl, FL_BASE + 0x200, data, sizeof(data)) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
    mt.fail_read_r2 = false;

    // a failed write of a loader register: the loader is not started
    for(int32_t idx = 0; idx < 16; idx++) {
        uint32_t runs;

        if(idx > 3 && idx != 15) { continue; }

        mt.fail_write_reg = idx;
        runs = mt.loader_runs;
        stlink_clear_error(sl);
        CHECK(stlink_flash_loader_run(sl, &fl, FL_BASE + 0x300, data, sizeof(data)) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
        CHECK(mt.loader_runs == runs);
    }

    mt.fail_write_reg = -1;
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         A handle of the emulated target with the option bytes of a family.
  * @param  f The family
  * @retval The handle, NULL if out of memory
  */
static stlink_t *open_ob_family(const struct ob_family *f) {
    stlink_t *sl;

    mock_setup();

    if(f->read_addr != 0) {
        mt.reg_read_addr[0] = f->read_addr;
        mt.reg_read_val[0] = f->read_val;
        mt.n_reg_reads = 1;
    }

    open_family = f;
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    open_family = NULL;

    if(sl != NULL) { mock_force_debug(sl); }

    return (sl);
}

/**
  * @brief  Private Helper Function
  *         Find a register write of the mock.
  * @param  addr Address
  * @param  val  Receives the first value written there
  * @retval true if @p addr was written
  * @note   The first value: on STM32F2/F4 the option register is written again
  *         when the option bytes are locked.
  */
static bool find_reg_write(uint32_t addr, uint32_t *val) {
    for(uint32_t i = 0; i < mt.n_reg_writes && i < MAX_REG_WRITES; i++) {
        if(mt.reg_write_addr[i] == addr) {
            *val = mt.reg_write_val[i];
            return (true);
        }
    }

    return (false);
}

/**
  * @brief  Private Helper Function
  *         Find the last recorded register write of the mock to an address.
  * @param  addr Address
  * @param  val  Receives the last value written there
  * @retval true if @p addr was written
  */
static bool find_last_reg_write(uint32_t addr, uint32_t *val) {
    bool found = false;

    for(uint32_t i = 0; i < mt.n_reg_writes && i < MAX_REG_WRITES; i++) {
        if(mt.reg_write_addr[i] == addr) {
            *val = mt.reg_write_val[i];
            found = true;
        }
    }

    return (found);
}

/**
  * @brief  Private Helper Function
  *         Write option bytes that have to be rejected: nothing is written.
  * @param  f    The family
  * @param  addr Address of the first option byte
  * @param  len  Number of bytes
  * @param  size Size of the buffer of the caller, allocated with exactly this size
  * @param  line Line of the caller for the output
  * @retval None
  */
static void check_ob_rejected(const struct ob_family *f, uint32_t addr, uint32_t len, uint32_t size, int32_t line) {
    // a valid range of STM32F7 is refused as well
    const bool read_only = (f->layout == OB_READ_ONLY && len >= 4 && addr >= f->base && addr % 4 == 0 &&
                            (uint64_t) addr + len <= (uint64_t) f->base + f->size);
    stlink_t *sl = open_ob_family(f);
    uint8_t *buf = malloc(size > 0 ? size : 1);
    int32_t failures_before = failures;

    CHECK(sl != NULL && buf != NULL);

    if(sl == NULL || buf == NULL) {
        free(buf);
        stlink_close(sl);
        return;
    }

    for(uint32_t i = 0; i < size; i++) { buf[i] = (uint8_t) (0x31 + i); }

    mt.n_reg_writes = 0;
    stlink_clear_error(sl);
    CHECK(stlink_write_option_bytes(sl, addr, buf, len) == -1);
    CHECK(stlink_last_error(sl) == (read_only ? STLINK_ERR_UNSUPPORTED : STLINK_ERR_PARAM));
    CHECK(mt.loader_runs == 0);

    // STM32F0/F1/F3 check the range after unlocking, and lock the flash again
    if(f->layout != OB_F0) { CHECK(mt.n_reg_writes == 0); }

    if(failures != failures_before) {
        fprintf(stderr, "  %s: %u bytes at %#010x (line %d), %u register writes\n",
                f->name, len, addr, line, mt.n_reg_writes);
    }

    free(buf);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         stlink_write_option_bytes() with 32 bit words.
  * @param  sl    Pointer to the stlink context
  * @param  addr  Address of the first option byte
  * @param  words The words
  * @param  len   Number of bytes, a multiple of 4, at most 32
  * @retval Return value of stlink_write_option_bytes()
  * @note   The function takes the bytes of the option byte area, which holds
  *         the words little endian, whatever the byte order of the host is.
  */
static int32_t write_ob_words(stlink_t *sl, uint32_t addr, const uint32_t *words, uint32_t len) {
    uint32_t data[8];

    for(uint32_t i = 0; i < len / 4; i++) { stlink_buf_write_u32((uint8_t *) &data[i], words[i]); }

    return (stlink_write_option_bytes(sl, addr, (uint8_t *) data, len));
}

/**
  * @brief  Private Helper Function
  *         Write option bytes that have to be accepted.
  * @param  f    The family
  * @param  addr Address of the first option byte
  * @param  len  Number of bytes, a multiple of 4
  * @retval None
  * @note   The data are the words 0x00a1a2a3 + 0x00010000 * i (bits 15:8 not
  *         changed on STM32H5 and C5, whose current value reads as 0).
  */
static void check_ob_written(const struct ob_family *f, uint32_t addr, uint32_t len) {
    stlink_t *sl = open_ob_family(f);
    uint32_t words[8];
    uint32_t val = 0;
    int32_t failures_before = failures;

    CHECK(sl != NULL && len <= sizeof(words));

    if(sl == NULL || len > sizeof(words)) {
        stlink_close(sl);
        return;
    }

    for(uint32_t i = 0; i < 8; i++) { words[i] = 0x00a100a3U + 0x00010000U * i; }

    stlink_clear_error(sl);
    CHECK(write_ob_words(sl, addr, words, len) == 0);

    switch(f->layout) {
    case OB_ONE_WORD:
        CHECK(find_reg_write(f->value_reg, &val) && (val & f->value_mask) == (words[0] & f->value_mask));
        break;
    case OB_READ_ONLY:
        CHECK(!"option bytes that are read-only"); // see check_ob_rejected()
        break;
    case OB_WORDS:
        for(uint32_t i = 0; i < len / 4; i++) {
            // STM32H7 skips the registers that hold no option bytes
            if(f->type == STM32_FLASH_TYPE_H7 && addr + 4 * i == f->base + 4) { continue; }

            CHECK(find_reg_write(addr + 4 * i, &val) && val == words[i]);
        }
        break;
    case OB_F0:
        CHECK(mt.loader_runs == 1 && mt.loader_target == addr && mt.loader_count == f->size);
        break;
    }

    if(failures != failures_before) {
        fprintf(stderr, "  %s: %u bytes at %#010x not written as expected\n", f->name, len, addr);
    }

    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         stlink_write_option_bytes() for the family ob_families[ob_index].
  * @retval None
  */
static void check_option_family(void) {
    const struct ob_family *f = &ob_families[ob_index];
    uint32_t base = f->base;

    // valid ranges: written as before
    if(f->layout == OB_READ_ONLY) {
        check_ob_rejected(f, base, 4, 4, __LINE__);
        check_ob_rejected(f, base + 8, 4, 4, __LINE__);
    } else if(f->layout == OB_F0) {
        check_ob_written(f, base, 16);
        check_ob_written(f, base, 12);
        check_ob_written(f, base, 4);
    } else {
        check_ob_written(f, base, 4);
    }

    if(f->layout == OB_ONE_WORD && f->size >= 8) {
        check_ob_written(f, base, 8);  // documented: only the first word is written
    }

    if(f->layout == OB_WORDS && f->offset != 0) {
        check_ob_written(f, base + f->offset, 4);
    }

    if(f->layout == OB_WORDS && f->size >= 8) {
        check_ob_written(f, base, 8);
    }

    // fewer bytes than one word or the area of STM32F0/F1/F3, from a buffer of exactly this size
    check_ob_rejected(f, base, 2, 2, __LINE__);
    check_ob_rejected(f, base, 0, 4, __LINE__);

    // outside of the area, also a length that wraps around in 32 bit
    check_ob_rejected(f, base + f->size, 4, 4, __LINE__);
    check_ob_rejected(f, base - 4, 4, 4, __LINE__);
    check_ob_rejected(f, base, 0xfffffffcU, 16, __LINE__);

    // a start the family does not program
    if(f->size >= 8) {
        if(f->layout == OB_ONE_WORD || f->layout == OB_F0) {
            check_ob_rejected(f, base + 4, 4, 4, __LINE__);
        } else {
            check_ob_rejected(f, base + 2, 4, 4, __LINE__);
        }
    }

    // a length that is no multiple of the 32 bit words
    if(f->layout == OB_WORDS && f->size >= 8) {
        check_ob_rejected(f, base, 6, 6, __LINE__);
    }

    if(f->layout == OB_WORDS) {
        check_ob_rejected(f, base, 3, 3, __LINE__);
    }
}

/**
  * @brief  Private Helper Function
  *         st-flash write of the option bytes of STM32G4: the address of the reference manual
  *         (0x1FFF7800) and the one of the chip descriptions (0x1FFFF800), no other one.
  * @retval None
  */
static void check_g4_option_address(void) {
    static const uint32_t ids[] = {STM32_CHIPID_G4_CAT2, STM32_CHIPID_G4_CAT3, STM32_CHIPID_G4_CAT4};
    static const uint32_t addrs[] = {0x1fff7800U, 0x1ffff800U, 0x1fff7808U};
    const uint8_t ob[4] = {0xaa, 0xf8, 0xef, 0xff};
    char args[256];

    write_file(tmp_path("ob_g4.bin"), ob, sizeof(ob));

    for(uint32_t i = 0; i < 9; i++) {
        CHECK(chip_setup(ids[i / 3], 128) != NULL);
        mt.opt_reg = STM32_FLASH_Gx_OPTR;
        open_from_chip = true;
        snprintf(args, sizeof(args), "write %s %#x", tmp_path("ob_g4.bin"), addrs[i % 3]);
        CHECK((run_st_flash(args) == 0) == (i % 3 < 2));
        CHECK(mt.opt_reg_val == ((i % 3 < 2) ? 0xffeff8aaU : 0));
        open_from_chip = false;
    }
}

/**
  * @brief  Private Helper Function
  *         Find a family of ob_families by its name.
  * @param  name Name of the family
  * @retval The family, NULL if there is none of this name
  */
static const struct ob_family *find_ob_family(const char *name) {
    for(uint32_t i = 0; i < sizeof(ob_families) / sizeof(ob_families[0]); i++) {
        if(strcmp(ob_families[i].name, name) == 0) { return (&ob_families[i]); }
    }

    return (NULL);
}

/**
  * @brief  Private Helper Function
  *         Check the write of FLASH_OPTR recorded by the mock.
  * @param  o     The family
  * @param  value Requested value
  * @param  what  Function that wrote it, for the output
  * @retval None
  * @note   FLASH_OPTR has to be written with @p value before the start bit of
  *         the option byte programming is set.
  */
static void check_optr_written(const struct optr_family *o, uint32_t value, const char *what) {
    uint32_t n = (mt.n_reg_writes < MAX_REG_WRITES) ? mt.n_reg_writes : MAX_REG_WRITES;
    uint32_t i_optr = n, i_start = n;
    int32_t failures_before = failures;

    for(uint32_t i = 0; i < n; i++) {
        if(i_optr == n && mt.reg_write_addr[i] == o->optr) {
            i_optr = i;
        } else if(i_optr < n && i_start == n && mt.reg_write_addr[i] == o->cr && (mt.reg_write_val[i] & o->optstrt)) {
            i_start = i;
        }
    }

    CHECK(i_optr < n && mt.reg_write_val[i_optr] == value);
    CHECK(i_start < n);

    if(failures != failures_before) {
        fprintf(stderr, "  %s: %s(%#010x) wrote %#010x to FLASH_OPTR\n", o->name, what, value,
                (i_optr < n) ? mt.reg_write_val[i_optr] : 0);
    }
}

/**
  * @brief  Private Helper Function
  *         FLASH_OPTR of STM32C0, L5, U0, U3 and U5: write and read back.
  * @retval None
  * @note   stlink_write_option_control_register32() wrote another value on
  *         STM32L5/U3/U5 (e.g. 0xfff88aaa for 0x1feff8aa), and
  *         stlink_read_option_bytes32() read the word at stlink_t::option_base
  *         on STM32U0 instead of FLASH_OPTR, which the write functions program.
  *         The mock reads FLASH_OPTR as the last value written to it.
  */
static void check_option_register(void) {
    char args[64];

    for(uint32_t k = 0; k < sizeof(optr_families) / sizeof(optr_families[0]); k++) {
        const struct optr_family *o = &optr_families[k];
        const struct ob_family *f = find_ob_family(o->name);

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        for(uint32_t j = 0; j < sizeof(optr_values) / sizeof(optr_values[0]); j++) {
            uint32_t value = optr_values[j];
            uint32_t val = 0;
            stlink_t *sl = open_ob_family(f);

            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            mt.opt_reg = o->optr;

            // option control register
            mt.n_reg_writes = 0;
            CHECK(stlink_write_option_control_register32(sl, value) == 0);
            check_optr_written(o, value, "stlink_write_option_control_register32");
            CHECK(stlink_read_option_control_register32(sl, &val) == 0 && val == value);

            // option byte word
            mt.opt_reg_val = 0;
            mt.n_reg_writes = 0;
            CHECK(stlink_write_option_bytes32(sl, value) == 0);
            check_optr_written(o, value, "stlink_write_option_bytes32");
            val = 0;
            CHECK(stlink_read_option_bytes32(sl, &val) == 0);

            if(val != value) {
                fprintf(stderr, "  %s: stlink_read_option_bytes32() read %#010x, FLASH_OPTR is %#010x\n", o->name,
                        val, value);
            }

            CHECK(val == value);
            stlink_close(sl);

            // st-flash --area=optcr write
            if(o->st_flash) {
                mock_setup();
                mt.opt_reg = o->optr;
                open_family = f;
                snprintf(args, sizeof(args), "--area=optcr write %#010x", value);
                CHECK(run_st_flash(args) == 0);
                open_family = NULL;

                if(mt.opt_reg_val != value) {
                    fprintf(stderr, "  %s: st-flash %s wrote %#010x to FLASH_OPTR\n", o->name, args, mt.opt_reg_val);
                }

                CHECK(mt.opt_reg_val == value);
            }
        }

        // STM32U3/U5: data waiting in the write buffer (WDW) stops the option byte programming,
        // st-flash ends with an error
        if(strcmp(o->name, "U3") == 0 || strcmp(o->name, "U5") == 0) {
            stlink_t *sl = open_ob_family(f);
            uint32_t n = mt.n_reg_reads;

            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            mt.opt_reg = o->optr;
            mt.opt_reg_val = 0;
            mt.reg_read_addr[n] = STM32_FLASH_L5_U3_U5_NSSR;
            mt.reg_read_val[n] = 1u << STM32_FLASH_U3_U5_NSSR_WDW;
            mt.n_reg_reads = n + 1;
            CHECK(stlink_write_option_control_register32(sl, 0x1fe0f0aa) == -1);
            CHECK(stlink_last_error(sl) == STLINK_ERR_FLASH);
            CHECK(mt.opt_reg_val == 0);
            stlink_close(sl);

            mock_setup();
            mt.opt_reg = o->optr;
            mt.reg_read_addr[0] = STM32_FLASH_L5_U3_U5_NSSR;
            mt.reg_read_val[0] = 1u << STM32_FLASH_U3_U5_NSSR_WDW;
            mt.n_reg_reads = 1;
            open_family = f;
            CHECK(run_st_flash("--area=optcr write 0x1fe0f0aa") != 0);
            open_family = NULL;
            CHECK(mt.opt_reg_val == 0);
        }
    }
}

/**
  * @brief  Private Helper Function
  *         stlink_mwrite_sram(): every length writes exactly its bytes.
  * @retval None
  */
static void check_mwrite_sram(void) {
    static const uint32_t lengths[] = {1, 2, 3, 4, 5, 7, 8, 1023, 1024, 1025, 1026, 1027, 2048 + 3, 4097};
    static uint8_t data[4200];
    stlink_t *sl;

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (i * 11 + 5); }

    for(uint32_t n = 0; n < sizeof(lengths) / sizeof(lengths[0]); n++) {
        uint32_t len = lengths[n];

        mock_setup();
        sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mock_force_debug(sl);
        CHECK(stlink_mwrite_sram(sl, data, len, SR_BASE + 0x1000) == 0);
        CHECK(memcmp(mt.sram + 0x1000, data, len) == 0);
        CHECK(mt.sram[0x1000 + len] == ERASED && mt.sram[0x1000 - 1] == ERASED);
        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         FLASH_OPTCR1 of STM32F7 is programmed with the start bit of
  *         FLASH_OPTCR, which is written back with the value read before: if
  *         this read fails, neither register is written. Checked for the
  *         function f7_api_names[f7_api].
  * @retval None
  * @note   The value of the failed read was not initialised and was written to
  *         FLASH_OPTCR with the start bit set. The read of the lock state
  *         before succeeds (mt.fail_read_skip).
  * @note   stlink_write_option_bytes() reaches FLASH_OPTCR1 only with an option
  *         byte area that starts at FLASH_OPTCR, which no chip description of
  *         STM32F7 has; the handle is set up that way here.
  */
static void check_f7_optcr_read(void) {
    const struct ob_family *f = find_ob_family("F7");
    const uint32_t optcr = 0xc0ffaafcU; // current value of FLASH_OPTCR, unlocked
    uint32_t word = 0x00400080U;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    for(uint32_t fails = 0; fails < 2; fails++) {
        stlink_t *sl = open_ob_family(f);
        uint32_t val = 0;
        int32_t ret;

        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        // FLASH_OPTCR reads as optcr and then as written (mt.opt_reg), or not at all after the lock check
        mt.opt_reg = STM32_FLASH_F7_OPTCR;
        mt.opt_reg_val = optcr;
        mt.fail_read_addr = fails ? STM32_FLASH_F7_OPTCR : 0;
        mt.fail_read_skip = 1;
        mt.n_reg_writes = 0;
        stlink_clear_error(sl);

        if(f7_api == 0) {
            ret = stlink_write_option_control_register1_32(sl, word);
        } else if(f7_api == 1) {
            ret = stlink_write_option_bytes_boot_add32(sl, word);
        } else {
            sl->option_base = STM32_FLASH_F7_OPTCR;
            sl->option_size = 8;
            ret = write_ob_words(sl, STM32_FLASH_F7_OPTCR1, &word, 4);
        }

        if(fails) {
            CHECK(ret == -1);
            CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
            CHECK(!find_reg_write(STM32_FLASH_F7_OPTCR1, &val));

            if(find_reg_write(STM32_FLASH_F7_OPTCR, &val)) {
                fprintf(stderr, "  FLASH_OPTCR written with %#010x, its read failed\n", val);
                failures++;
            }
        } else {
            // FLASH_OPTCR is written back with the start bit
            CHECK(ret == 0);
            CHECK(find_reg_write(STM32_FLASH_F7_OPTCR1, &val) && val == word);
            CHECK(find_reg_write(STM32_FLASH_F7_OPTCR, &val) &&
                  val == (optcr | (1U << STM32_FLASH_F7_OPTCR_START)));
        }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         STM32L0/L1: the wait for the flash controller after a word is
  *         programmed ends with a timeout if BSY stays set.
  * @retval None
  * @note   The loop had no timeout and never ended.
  */
static void check_l0_busy_timeout(void) {
    const struct ob_family *f = find_ob_family("L0");
    const uint8_t data[4] = {0x11, 0x22, 0x33, 0x44};
    flash_loader_t fl;
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    sl = open_ob_family(f);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    memset(&fl, 0, sizeof(fl));
    mt.reg_read_addr[0] = STM32_FLASH_L0_REGS_ADDR + FLASH_SR_OFF;
    mt.reg_read_val[0] = 1U << FLASH_SR_BSY;
    mt.n_reg_reads = 1;
    stlink_clear_error(sl);
    (void) stlink_flashloader_write(sl, &fl, FL_BASE, (uint8_t *) data, sizeof(data));
    CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT);
    CHECK(memcmp(mt.flash, data, sizeof(data)) == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         STM32H7: the wait for the end of an option byte change ends with a
  *         timeout if OPT_BUSY stays set.
  * @retval None
  * @note   The loop had no timeout and never ended.
  */
static void check_h7_opt_busy_timeout(void) {
    const struct ob_family *f = find_ob_family("H7");
    uint32_t word = 0x00a100a3U;
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    sl = open_ob_family(f);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mt.reg_read_addr[0] = STM32_FLASH_H7_OPTSR_CUR;
    mt.reg_read_val[0] = 1U << STM32_FLASH_H7_OPTSR_OPT_BUSY;
    mt.n_reg_reads = 1;
    stlink_clear_error(sl);
    CHECK(write_ob_words(sl, f->base, &word, 4) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         STM32H7: the wait for the end of an option byte change ends with an
  *         error if FLASH_OPTSR_CUR cannot be read.
  * @retval None
  * @note   The result of the read was ignored: the loop went on with the value
  *         of the read before, here the one of FLASH_OPTCR without OPT_BUSY, and
  *         success was returned. The read of the current option bytes before
  *         succeeds (mt.fail_read_skip).
  */
static void check_h7_opt_busy_read(void) {
    const struct ob_family *f = find_ob_family("H7");
    uint32_t word = 0x00a100a3U;
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    sl = open_ob_family(f);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mt.fail_read_addr = STM32_FLASH_H7_OPTSR_CUR;
    mt.fail_read_skip = 1;
    stlink_clear_error(sl);
    CHECK(write_ob_words(sl, f->base, &word, 4) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
    stlink_close(sl);

    // without the failure the option bytes are written
    sl = open_ob_family(f);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    CHECK(write_ob_words(sl, f->base, &word, 4) == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         stlink_write_otp(): after a failed write the programming is ended as
  *         by stlink_write_flash(): PG is cleared, the flash is locked and the
  *         clock of the DMA is enabled again (STM32L4).
  * @retval None
  * @note   stlink_flashloader_stop() was not called: PG stayed set, the flash
  *         unlocked and the DMA disabled. The clock enable register reads as
  *         written (mt.opt_reg).
  */
static void check_otp_write_failure(void) {
    const uint32_t ahb1enr = STM32G4_RCC_DMAEN | (1U << 8); // DMA1EN, DMA2EN, FLASHEN
    uint8_t data[16];
    uint32_t cr = 0;
    stlink_t *sl;

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (0x51 + i); }

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mock_force_debug(sl);
    mt.opt_reg = STM32G4_RCC_AHB1ENR;
    mt.opt_reg_val = ahb1enr;
    mt.fail_run_loader = true;
    CHECK(stlink_write_otp(sl, OTP_BASE, data, sizeof(data)) == -1);
    CHECK(mt.loader_runs == 0);
    CHECK(mt.opt_reg_val == ahb1enr);
    CHECK(find_last_reg_write(REG_L4_CR, &cr) && cr == (1U << STM32_FLASH_L4_CR_LOCK));

    if(mt.opt_reg_val != ahb1enr || cr != (1U << STM32_FLASH_L4_CR_LOCK)) {
        fprintf(stderr, "  after the failed write: RCC_AHB1ENR %#010x, last write to FLASH_CR %#010x\n",
                mt.opt_reg_val, cr);
    }

    stlink_close(sl);

    // a successful write ends the same way
    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mock_force_debug(sl);
    mt.opt_reg = STM32G4_RCC_AHB1ENR;
    mt.opt_reg_val = ahb1enr;
    CHECK(stlink_write_otp(sl, OTP_BASE, data, sizeof(data)) == 0);
    CHECK(memcmp(mt.otp, data, sizeof(data)) == 0);
    CHECK(mt.opt_reg_val == ahb1enr);
    CHECK(find_last_reg_write(REG_L4_CR, &cr) && cr == (1U << STM32_FLASH_L4_CR_LOCK));
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         stlink_mwrite_sram(): SRAM that does not read back as written is an
  *         error and the image is not started, as with stlink_fwrite_sram().
  * @retval None
  * @note   Only stlink_fwrite_sram() compared the SRAM with the data. One byte
  *         of the mock does not keep its value (mt.corrupt_addr).
  */
static void check_mwrite_sram_verify(void) {
    const uint32_t addr = SR_BASE + 0x1000;
    uint8_t data[64];
    stlink_t *sl;

    // image with the reset vector 0x20001101
    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (i * 3 + 1); }
    data[4] = 0x01; data[5] = 0x11; data[6] = 0x00; data[7] = 0x20;
    write_file(tmp_path("sram_img.bin"), data, sizeof(data));

    for(uint32_t from_file = 0; from_file < 2; from_file++) {
        for(uint32_t corrupt = 0; corrupt < 2; corrupt++) {
            int32_t failures_before = failures;
            int32_t ret;

            mock_setup();
            sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            mock_force_debug(sl);
            mt.corrupt_addr = corrupt ? addr + 0x21 : 0;
            ret = from_file ? stlink_fwrite_sram(sl, tmp_path("sram_img.bin"), addr)
                            : stlink_mwrite_sram(sl, data, sizeof(data), addr);

            if(corrupt) {
                CHECK(ret == -1);
                CHECK(mt.halted && mt.regs[15] == 0); // not started
            } else {
                CHECK(ret == 0);
                CHECK(memcmp(mt.sram + 0x1000, data, sizeof(data)) == 0);
                CHECK(!mt.halted && mt.regs[15] == 0x20001101U);
            }

            if(failures != failures_before) {
                fprintf(stderr, "  %s(), SRAM %s\n", from_file ? "stlink_fwrite_sram" : "stlink_mwrite_sram",
                        corrupt ? "does not read back as written" : "reads back as written");
            }

            stlink_close(sl);
        }
    }
}

/**
  * @brief  Private Helper Function
  *         Start of a written image: MSP and PC from its vector table, Thread
  *         mode with the main stack and no masked interrupt.
  * @retval None
  * @note   st-flash runs after st-flash erase, which leaves the core in
  *         HardFault with the MSP 0xffffffd8. Only the PC was set, so the image
  *         started with the MSP of the erased flash or, without a reset before
  *         the write, in HardFault.
  * @note   The functions of the library are also called with a running core (as
  *         stlink-gui does) and with a core halted in an interrupt of a firmware
  *         that uses the process stack and masks interrupts. No core register
  *         is written while the core runs.
  */
static void check_image_start(void) {
    static const char *const options[] = {"", "--hot-plug ", "--connect-under-reset "};
    static const uint8_t none[sizeof(mt.special)] = {0};
    const uint32_t sram_addr = SR_BASE + 0x1000;
    uint8_t data[64] = {0};
    char args[256];

    stlink_buf_write_u32(data, 0x20000450U);
    stlink_buf_write_u32(data + 4, 0x08001019U);
    write_file(tmp_path("start.bin"), data, sizeof(data));

    for(uint32_t i = 0; i < 2 * sizeof(options) / sizeof(options[0]); i++) {
        const uint32_t addr = (i % 2) ? sram_addr : FL_BASE;
        int32_t failures_before = failures;

        mock_setup();
        CHECK(run_st_flash("erase") == 0);
        CHECK(mt.regs[17] == 0xfffffffcU); // the erased flash
        mt.regs[16] = (1U << 24) | 3;      // HardFault, 8 words stacked
        mt.regs[17] = 0xffffffd8U;
        snprintf(args, sizeof(args), "%swrite %s 0x%08x", options[i / 2], tmp_path("start.bin"), addr);
        CHECK(run_st_flash(args) == 0);
        CHECK(!mt.halted);
        CHECK(mt.regs[15] == 0x08001019U);
        CHECK(mt.regs[16] == 1U << 24);
        CHECK(mt.regs[17] == 0x20000450U);
        CHECK(mt.bad_core_writes == 0);

        if(failures != failures_before) { fprintf(stderr, "  st-flash %s\n", args); }
    }

    for(uint32_t i = 0; i < 4; i++) {
        const bool in_sram = (i % 2) != 0;
        const bool running = (i / 2) != 0;
        int32_t failures_before = failures;
        stlink_t *sl;

        mock_setup();
        sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        if(!running) { mock_force_debug(sl); }

        // without the flash loader, whose registers can only be written while the core is halted
        sl->flash_type = STM32_FLASH_TYPE_G0;
        sl->chip_id = STM32_CHIPID_G0_CAT1;
        mt.regs[16] = 0x0600fc00U | (16 + 5); // IT/ICI bits, interrupt 5, no Thumb bit
        mt.regs[17] = SR_BASE + 0x40;
        memset(mt.special, 1, sizeof(mt.special));
        mt.special[0] = 3; // process stack, unprivileged

        CHECK((in_sram ? stlink_mwrite_sram(sl, data, sizeof(data), sram_addr)
                       : stlink_mwrite_flash(sl, data, sizeof(data), FL_BASE, NO_ERASE)) == 0);
        CHECK(!mt.halted);
        CHECK(mt.regs[15] == 0x08001019U);
        CHECK(mt.regs[16] == 1U << 24);
        CHECK(mt.regs[17] == 0x20000450U);
        CHECK(memcmp(mt.special, none, sizeof(none)) == 0);
        CHECK(mt.bad_core_writes == 0);

        if(failures != failures_before) {
            fprintf(stderr, "  %s(), core %s\n", in_sram ? "stlink_mwrite_sram" : "stlink_mwrite_flash",
                    running ? "running" : "halted");
        }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         Failed accesses before the start of a written image: the core is not
  *         started, the result of the write is returned.
  * @retval None
  */
static void check_image_start_failure(void) {
    const uint32_t addr = SR_BASE + 0x1000;
    // failed read of the stack pointer and the reset vector, failed write of PC, xPSR and MSP
    const uint32_t fail_read[] = {addr, addr + 4, 0, 0, 0};
    const int32_t fail_write[] = {-1, -1, 15, 16, 17};
    uint8_t data[64] = {0};

    for(uint32_t i = 0; i < sizeof(fail_read) / sizeof(fail_read[0]); i++) {
        int32_t failures_before = failures;
        stlink_t *sl;

        mock_setup();
        sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mock_force_debug(sl);
        mt.fail_read_addr = fail_read[i];
        mt.fail_write_reg = fail_write[i];
        CHECK(stlink_mwrite_sram(sl, data, sizeof(data), addr) == 0);
        CHECK(mt.halted);

        if(failures != failures_before) { fprintf(stderr, "  failure %u\n", i); }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         Option bytes of STM32WB/WL and L5: after a flash error of a word the
  *         programming is not started and the error is returned.
  * @retval None
  * @note   The result of the word was overwritten with the one of the
  *         programming, which was started nevertheless. The status register of
  *         the mock reads the error flag from the write of the word until the
  *         start bit is written (mt.flag_reg), so the programming itself
  *         reports no error.
  */
static void check_option_word_error(void) {
    static const struct {
        const char *name;
        uint32_t sr, flag, cr, optstrt;
    } families[] = {
        {"WB", STM32_FLASH_WB_SR, 1U << STM32_FLASH_WB_SR_WRPERR, STM32_FLASH_WB_CR,
         1U << STM32_FLASH_WB_CR_OPTSTRT},
        {"L5", STM32_FLASH_L5_U3_U5_NSSR, 1U << STM32_FLASH_L5_U3_U5_NSSR_NSWRPERR, STM32_FLASH_L5_U3_U5_NSCR,
         1U << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT},
    };
    uint32_t word = 0x00a100a3U;

    for(uint32_t k = 0; k < sizeof(families) / sizeof(families[0]); k++) {
        const struct ob_family *f = find_ob_family(families[k].name);
        int32_t failures_before = failures;
        bool started = false;
        stlink_t *sl;

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        sl = open_ob_family(f);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mt.flag_reg = families[k].sr;
        mt.flag_val = families[k].flag;
        mt.flag_set_addr = f->base;
        mt.flag_clr_addr = families[k].cr;
        mt.flag_clr_bit = families[k].optstrt;
        mt.n_reg_writes = 0;
        stlink_clear_error(sl);
        CHECK(write_ob_words(sl, f->base, &word, 4) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_FLASH);

        for(uint32_t i = 0; i < mt.n_reg_writes && i < MAX_REG_WRITES; i++) {
            if(mt.reg_write_addr[i] == families[k].cr && (mt.reg_write_val[i] & families[k].optstrt)) {
                started = true;
            }
        }

        CHECK(!started);

        if(failures != failures_before) {
            fprintf(stderr, "  %s: flash error of the option byte word, programming %sstarted\n", f->name,
                    started ? "" : "not ");
        }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         STM32H7: a block that cannot be written ends
  *         stlink_flashloader_write() with an error.
  * @retval None
  * @note   The result of stlink_write_mem32() was ignored: the following
  *         blocks were written and success was returned.
  */
static void check_h7_write_failure(void) {
    const struct ob_family *f = find_ob_family("H7");
    uint8_t data[192];
    flash_loader_t fl;
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (0x20 + i); }

    // no failure, the first and the second block of 64 bytes fail
    for(uint32_t fail = 0; fail < 3; fail++) {
        int32_t failures_before = failures;
        int32_t ret;

        sl = open_ob_family(f);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        memset(&fl, 0, sizeof(fl));
        mt.fail_write_mem_addr = (fail != 0) ? FL_BASE + 64 * (fail - 1) : 0;
        mt.mem_writes = 0;
        stlink_clear_error(sl);
        ret = stlink_flashloader_write(sl, &fl, FL_BASE, data, sizeof(data));

        if(fail == 0) {
            CHECK(ret == 0);
            CHECK(mt.mem_writes == 3 && memcmp(mt.flash, data, sizeof(data)) == 0);
        } else {
            CHECK(ret == -1);
            CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT);
            CHECK(mt.mem_writes == fail);
            CHECK(mt.flash[64 * fail] == 0xff); // the block behind the failed one is not written
        }

        if(failures != failures_before) {
            fprintf(stderr, "  write of block %u fails: result %d, %u blocks written\n", fail, ret, mt.mem_writes);
        }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         STM32L0/L1: if the flash loader cannot be written to the SRAM, the
  *         half pages are written directly.
  * @retval None
  * @note   The first half page was written with the uninitialised loader and
  *         buffer addresses of the flash_loader_t of the caller.
  */
static void check_l0_without_loader(void) {
    const struct ob_family *f = find_ob_family("L0");
    uint8_t data[192];
    flash_loader_t fl;
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (0x20 + i); }

    sl = open_ob_family(f);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    memset(&fl, 0x5a, sizeof(fl)); // the caller does not initialise it
    mt.fail_write_mem_addr = SR_BASE;
    mt.reg_read_addr[0] = STM32_FLASH_L0_REGS_ADDR + FLASH_PECR_OFF; // unlocked
    mt.reg_read_val[0] = 0;
    mt.n_reg_reads = 1;
    CHECK(stlink_flashloader_start(sl, &fl) == 0);
    mt.mem_writes = 0;
    CHECK(stlink_flashloader_write(sl, &fl, FL_BASE, data, sizeof(data)) == 0);
    CHECK(mt.mem_writes == 3 && mt.loader_runs == 0 && memcmp(mt.flash, data, sizeof(data)) == 0);
    stlink_flashloader_stop(sl, &fl);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         STM32F7: stlink_read_option_bytes32() reads the word at the option
  *         byte base (RDP and USER) for all three chip descriptions.
  * @retval None
  * @note   For STM32F76x/F77x the last word of the option byte area was read,
  *         which holds no option bytes.
  */
static void check_f7_option_word(void) {
    static const uint32_t ids[] = {STM32_CHIPID_F7, STM32_CHIPID_F72xxx, STM32_CHIPID_F76xxx};

    for(uint32_t k = 0; k < sizeof(ids) / sizeof(ids[0]); k++) {
        const struct stlink_chipid_params *params = chip_setup(ids[k], 1024);
        uint32_t val = 0;
        stlink_t *sl;

        CHECK(params != NULL);
        if(params == NULL) { continue; }

        mt.reg_read_addr[1] = params->option_base;
        mt.reg_read_val[1] = 0x5500aaffU;
        mt.reg_read_addr[2] = params->option_base + 0x1c;
        mt.reg_read_val[2] = 0x12345678U;
        mt.n_reg_reads = 3;
        sl = open_chip();
        CHECK(sl != NULL);
        if(sl == NULL) { continue; }

        CHECK(stlink_read_option_bytes32(sl, &val) == 0);

        if(val != 0x5500aaffU) {
            fprintf(stderr, "  %s: stlink_read_option_bytes32() read %#010x, the word at %#010x is 0x5500aaff\n",
                    params->dev_type, val, params->option_base);
        }

        CHECK(val == 0x5500aaffU);
        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         STM32F401xB/C, F410, F412 and F413/F423: the option bytes are read
  *         from and written to FLASH_OPTCR, as for STM32F401xD/E.
  * @retval None
  * @note   The chip descriptions had no option bytes (option_base 0), so the
  *         functions and st-flash refused them. FLASH_OPTCR of the mock reads
  *         as written (mt.opt_reg).
  */
static void check_f4_option_register(void) {
    static const uint32_t ids[] = {STM32_CHIPID_F4_DE, STM32_CHIPID_F4_LP, STM32_CHIPID_F410, STM32_CHIPID_F412,
                                   STM32_CHIPID_F413};
    const uint32_t optcr = 0x0fffaaecU; // unlocked
    const uint32_t value = 0x0fffaae4U;

    for(uint32_t k = 0; k < sizeof(ids) / sizeof(ids[0]); k++) {
        const struct stlink_chipid_params *params = chip_setup(ids[k], 256);
        int32_t failures_before = failures;
        uint32_t val = 0;
        char args[64];
        stlink_t *sl;

        CHECK(params != NULL);
        if(params == NULL) { continue; }

        mt.opt_reg = STM32_FLASH_F4_OPTCR;
        mt.opt_reg_val = optcr;
        sl = open_chip();
        CHECK(sl != NULL);
        if(sl == NULL) { continue; }

        CHECK(stlink_get_option_base(sl) == STM32_FLASH_F4_OPTCR && stlink_get_option_size(sl) == 4);
        CHECK(stlink_read_option_bytes32(sl, &val) == 0 && val == optcr);
        mt.n_reg_writes = 0;
        CHECK(stlink_write_option_bytes32(sl, value) == 0);
        CHECK(find_reg_write(STM32_FLASH_F4_OPTCR, &val) && val == (value | (1U << STM32_FLASH_F4_OPTCR_START)));
        stlink_close(sl);

        // st-flash --area=option write
        chip_setup(ids[k], 256);
        mt.opt_reg = STM32_FLASH_F4_OPTCR;
        mt.opt_reg_val = optcr;
        snprintf(args, sizeof(args), "--area=option write %#010x", value);
        open_from_chip = true;
        CHECK(run_st_flash(args) == 0);
        open_from_chip = false;
        val = 0;
        CHECK(find_reg_write(STM32_FLASH_F4_OPTCR, &val) && val == (value | (1U << STM32_FLASH_F4_OPTCR_START)));

        if(failures != failures_before) { fprintf(stderr, "  %s (chip id %#x)\n", params->dev_type, ids[k]); }
    }
}

/**
  * @brief  Private Helper Function
  *         STM32L1: the option byte area of all chip descriptions holds the
  *         write protection, WRP1 can be written.
  * @retval None
  * @note   The area ended after RDP and USER (8 bytes), so the range check of
  *         stlink_write_option_bytes() refused WRP1 at offset 0x08.
  */
static void check_l1_write_protection(void) {
    static const uint32_t ids[] = {STM32_CHIPID_L1_MD, STM32_CHIPID_L1_CAT2, STM32_CHIPID_L1_MD_PLUS,
                                   STM32_CHIPID_L1_MD_PLUS_HD, STM32_CHIPID_L152_RE};
    const uint32_t wrp1[] = {0xfffe0001U, 0xffff0000U}; // half words of value and complement: WRP01, WRP23

    for(uint32_t k = 0; k < sizeof(ids) / sizeof(ids[0]); k++) {
        const struct stlink_chipid_params *params = chip_setup(ids[k], 128);
        int32_t failures_before = failures;
        uint32_t val = 0;
        stlink_t *sl;

        CHECK(params != NULL);
        if(params == NULL) { continue; }

        sl = open_chip();
        CHECK(sl != NULL);
        if(sl == NULL) { continue; }

        CHECK(stlink_get_option_base(sl) == 0x1ff80000U && stlink_get_option_size(sl) == 0x20U);
        mt.n_reg_writes = 0;
        CHECK(write_ob_words(sl, 0x1ff80008U, wrp1, sizeof(wrp1)) == 0);
        CHECK(find_reg_write(0x1ff80008U, &val) && val == wrp1[0]);
        CHECK(find_reg_write(0x1ff8000cU, &val) && val == wrp1[1]);

        if(failures != failures_before) { fprintf(stderr, "  %s (chip id %#x)\n", params->dev_type, ids[k]); }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         Read the device ids of the chip descriptions in TEST_CHIPS_DIR.
  * @param  ids Receives the ids
  * @param  max Size of @p ids
  * @retval Number of ids, 0 if the directory cannot be read
  * @note   The id 0 (unknown device) is left out.
  */
static uint32_t list_chip_ids(uint32_t *ids, uint32_t max) {
    DIR *d = opendir(TEST_CHIPS_DIR);
    struct dirent *e;
    uint32_t n = 0;

    if(d == NULL) { return (0); }

    while((e = readdir(d)) != NULL && n < max) {
        size_t len = strlen(e->d_name);
        char path[512];
        char line[256];
        FILE *f;

        if(len < 5 || strcmp(e->d_name + len - 5, ".chip") != 0) { continue; }

        snprintf(path, sizeof(path), "%s/%s", TEST_CHIPS_DIR, e->d_name);
        f = fopen(path, "r");

        if(f == NULL) { continue; }

        while(fgets(line, sizeof(line), f) != NULL) {
            uint32_t id = 0;

            if(sscanf(line, "chip_id %i", (int *) &id) == 1 && id != 0) { ids[n++] = id; }
        }

        fclose(f);
    }

    closedir(d);
    return (n);
}

/**
  * @brief  Private Helper Function
  *         Tell whether stlink_flashloader_start() loads a flash loader for a
  *         flash type.
  * @param  type The flash type
  * @retval true if the devices of this type are programmed with a flash loader
  */
static bool uses_flash_loader(enum stm32_flash_type type) {
    switch(type) {
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
    case STM32_FLASH_TYPE_F2_F4:
    case STM32_FLASH_TYPE_F7:
    case STM32_FLASH_TYPE_L0_L1:
    case STM32_FLASH_TYPE_L4:
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_H5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
    case STM32_FLASH_TYPE_WB0:
        return (true);
    default:
        return (false);
    }
}

/**
  * @brief  Private Helper Function
  *         Flash loader that stlink_flash_loader_write_to_sram() selects.
  * @param  sl      Handle of the mock target
  * @param  chip_id Chip id of the device
  * @param  type    Its flash type
  * @param  core_id Its core id
  * @param  loader  Receives MAX_LOADER bytes from the start of the SRAM, with the loader
  * @param  size    Receives the size of the loader
  * @retval Result of stlink_flash_loader_write_to_sram()
  */
static int32_t select_loader(stlink_t *sl, uint32_t chip_id, enum stm32_flash_type type, uint32_t core_id,
                             uint8_t *loader, uint32_t *size) {
    stm32_addr_t addr = 0;
    int32_t ret;

    memset(mt.sram, ERASED, MAX_LOADER);
    sl->chip_id = chip_id;
    sl->flash_type = type;
    sl->core_id = core_id;
    *size = 0;
    ret = stlink_flash_loader_write_to_sram(sl, &addr, size);
    memcpy(loader, mt.sram, MAX_LOADER);
    return (ret);
}

/**
  * @brief  Private Helper Function
  *         stlink_flash_loader_write_to_sram(): every chip description in
  *         config/chips whose device is programmed with a flash loader gets
  *         one, and the same one for every core id; a device that is in none
  *         of the chip id lists gets the loader by its core id.
  * @retval None
  * @note   The core ids of the Cortex-M3 r1p1 (0x1ba01477) and the Cortex-M7
  *         (0x5ba02477) selected the loader of STM32F1 or STM32F7 before the
  *         chip id lists of the other families were looked at. They select it
  *         for the other devices only, e.g. of a chip description registered by
  *         the application.
  */
static void check_loader_selection(void) {
    static const uint32_t core_ids[] = {STM32_CORE_ID_M3_r2p0_SWD, STM32_CORE_ID_M3_r1p1_SWD, STM32_CORE_ID_M7F_SWD};
    static uint32_t ids[MAX_CHIPS];
    static uint8_t loader[sizeof(core_ids) / sizeof(core_ids[0])][MAX_LOADER];
    const uint32_t other_id = 0x999; // in no chip id list
    uint32_t size[sizeof(core_ids) / sizeof(core_ids[0])];
    uint32_t n, with_loader = 0, differ = 0;
    stlink_t *sl;

    stlink_init_chipids(TEST_CHIPS_DIR);
    n = list_chip_ids(ids, MAX_CHIPS);
    CHECK(n > 0);

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    for(uint32_t i = 0; i < n; i++) {
        const struct stlink_chipid_params *params = stlink_chipid_get_params(ids[i]);
        bool same = true;

        CHECK(params != NULL && ids[i] != other_id);
        if(params == NULL || !uses_flash_loader(params->flash_type)) { continue; }

        with_loader++;

        for(uint32_t k = 0; k < sizeof(core_ids) / sizeof(core_ids[0]); k++) {
            int32_t ret = select_loader(sl, ids[i], params->flash_type, core_ids[k], loader[k], &size[k]);

            if(ret != 0 || size[k] == 0 || size[k] % 4 != 0 || size[k] > MAX_LOADER) {
                fprintf(stderr, "  %s (chip id %#x): no flash loader with the core id %#010x\n", params->dev_type,
                        ids[i], core_ids[k]);
                failures++;
            }

            if(size[k] != size[0] || memcmp(loader[k], loader[0], MAX_LOADER) != 0) { same = false; }
        }

        if(!same) {
            differ++;
            fprintf(stderr, "  %s (chip id %#x): the flash loader depends on the core id (%u, %u, %u bytes)\n",
                    params->dev_type, ids[i], size[0], size[1], size[2]);
        }
    }

    CHECK(with_loader > 0);
    CHECK(differ == 0);

    // a device in none of the chip id lists: the loader of STM32F1 or STM32F7 by the core id, none otherwise
    CHECK(select_loader(sl, STM32_CHIPID_F1_MD, STM32_FLASH_TYPE_F0_F1_F3, core_ids[0], loader[0], &size[0]) == 0);
    CHECK(select_loader(sl, other_id, STM32_FLASH_TYPE_F0_F1_F3, core_ids[1], loader[1], &size[1]) == 0);
    CHECK(size[1] == size[0] && memcmp(loader[1], loader[0], MAX_LOADER) == 0);
    CHECK(select_loader(sl, STM32_CHIPID_F7, STM32_FLASH_TYPE_F7, core_ids[0], loader[0], &size[0]) == 0);
    CHECK(select_loader(sl, other_id, STM32_FLASH_TYPE_F7, core_ids[2], loader[2], &size[2]) == 0);
    CHECK(size[2] == size[0] && memcmp(loader[2], loader[0], MAX_LOADER) == 0);
    CHECK(select_loader(sl, other_id, STM32_FLASH_TYPE_F0_F1_F3, core_ids[0], loader[0], &size[0]) == -1);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         Flash page size that stlink_load_device_params() sets for a device.
  * @param  chip_id  Device id
  * @param  flash_kb Flash size in KiB
  * @param  optr_reg Address of the option register FLASH_OPTR
  * @param  optr     Its value
  * @param  fails    The read of FLASH_OPTR fails
  * @retval The page size, 0 if the parameters cannot be loaded
  */
static uint32_t chip_page_size(uint32_t chip_id, uint32_t flash_kb, uint32_t optr_reg, uint32_t optr, bool fails) {
    uint32_t pgsz = 0;
    stlink_t *sl;

    if(chip_setup(chip_id, flash_kb) == NULL) { return (0); }

    mt.reg_read_addr[1] = optr_reg;
    mt.reg_read_val[1] = optr;
    mt.n_reg_reads = 2;
    mt.fail_read_addr = fails ? optr_reg : 0;
    sl = open_chip();

    if(sl != NULL) {
        pgsz = sl->flash_pgsz;
        stlink_close(sl);
    }

    return (pgsz);
}

/**
  * @brief  Private Helper Function
  *         stlink_load_device_params(): page size of STM32L5 and STM32G47x/G48x
  *         from the bank mode in FLASH_OPTR.
  * @retval None
  * @note   STM32L5 with 256 KiB of flash in dual-bank mode (DB256K, bit 21) kept
  *         the 4 KiB pages of the single-bank mode. The result of the read of
  *         FLASH_OPTR was not checked and its value not initialised: after a
  *         failed read the page size of the chip description has to stay.
  */
static void check_bank_mode_page_size(void) {
    const uint32_t l5 = STM32_CHIPID_L5x2xx, l5_optr = STM32_FLASH_L5_U3_U5_OPTR;
    const uint32_t g4 = STM32_CHIPID_G4_CAT3, g4_optr = STM32_FLASH_Gx_OPTR;
    const uint32_t dbank = 1U << 22, db256k = 1U << 21;

    // STM32L5: 4 KiB pages, 2 KiB in dual-bank mode (DBANK with 512 KiB, DB256K with 256 KiB)
    CHECK(chip_page_size(l5, 512, l5_optr, 0, false) == 0x1000);
    CHECK(chip_page_size(l5, 512, l5_optr, dbank, false) == 0x800);
    CHECK(chip_page_size(l5, 512, l5_optr, db256k, false) == 0x1000);
    CHECK(chip_page_size(l5, 256, l5_optr, 0, false) == 0x1000);
    CHECK(chip_page_size(l5, 256, l5_optr, db256k, false) == 0x800);
    CHECK(chip_page_size(l5, 256, l5_optr, dbank, false) == 0x1000);
    CHECK(chip_page_size(l5, 512, l5_optr, dbank, true) == 0x1000);
    CHECK(chip_page_size(l5, 256, l5_optr, db256k, true) == 0x1000);

    // STM32G47x/G48x: 2 KiB pages in dual-bank mode (DBANK), 4 KiB in single-bank mode
    CHECK(chip_page_size(g4, 512, g4_optr, 1U << STM32_FLASH_G4_OPTR_DBANK, false) == 0x800);
    CHECK(chip_page_size(g4, 512, g4_optr, 0, false) == 0x1000);
    CHECK(chip_page_size(g4, 512, g4_optr, 0, true) == 0x800);
}

/**
  * @brief  Private Helper Function
  *         Memory sizes and addresses of chip descriptions in config/chips.
  * @retval None
  * @note   STM32F76x/F77x had the address of the flash on the ITCM interface
  *         as system memory, STM32F72x/F73x the system memory and the option
  *         byte area of the larger devices, STM32F46x/F47x the SRAM without
  *         the 64 KiB that follow the first 256 KiB.
  * @note   STM32WB05/WB06/WB07/WB09/WL3x had 16 KiB of system memory at address
  *         0 instead of 6 KiB at 0x10000000. The SRAM size of the STM32WB05 was
  *         not set (0): it has no RAM size code in the flash size register,
  *         from which the other devices of this family take it.
  * @note   STM32C051, C071 and C091/C092 had the 6 KiB of system memory of
  *         STM32C011/C031 instead of 12, 28 and 16 KiB.
  */
static void check_chip_memories(void) {
    static const uint32_t wb0[] = { STM32_CHIPID_WB05, STM32_CHIPID_WB06_WB07, STM32_CHIPID_WB09, STM32_CHIPID_WL3x };
    static const uint32_t c0[][2] = { { STM32_CHIPID_C011xx, 0x1800 }, { STM32_CHIPID_C031xx, 0x1800 },
                                      { STM32_CHIPID_C051xx, 0x3000 }, { STM32_CHIPID_C071xx, 0x7000 },
                                      { STM32_CHIPID_C091xx_C92xx, 0x4000 } }; // chip id, size of the system memory
    stlink_t *sl;

    CHECK(chip_setup(STM32_CHIPID_F76xxx, 1024) != NULL);
    sl = open_chip();
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    CHECK(stlink_get_system_memory_base(sl) == 0x00100000U && stlink_get_system_memory_size(sl) == 0xedc0U);
    stlink_close(sl);

    CHECK(chip_setup(STM32_CHIPID_F72xxx, 512) != NULL);
    sl = open_chip();
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    CHECK(stlink_get_system_memory_base(sl) == 0x00100000U && stlink_get_system_memory_size(sl) == 0x76d8U);
    CHECK(stlink_get_option_base(sl) == 0x1fff0000U && stlink_get_option_size(sl) == 0x30U);
    stlink_close(sl);

    CHECK(chip_setup(STM32_CHIPID_F4_DSI, 2048) != NULL);
    sl = open_chip();
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    CHECK(stlink_get_sram_size(sl) == 0x50000U);
    stlink_close(sl);

    for(uint32_t i = 0; i < sizeof(wb0) / sizeof(wb0[0]); i++) {
        // flash size register: 256 KiB of flash in words (bits 16:0), RAM size code 1 (from bit 17)
        CHECK(chip_setup(wb0[i], (256 * 1024 / 4 - 1) | (1U << STM32_FLASH_WB0_RAM_SIZE)) != NULL);
        sl = open_chip();
        CHECK(sl != NULL);
        if(sl == NULL) { return; }
        CHECK(stlink_get_flash_base(sl) == STM32WB0_FLASH_BASE && stlink_get_flash_size(sl) == 256 * 1024);
        CHECK(stlink_get_system_memory_base(sl) == 0x10000000U && stlink_get_system_memory_size(sl) == 0x1800U);
        CHECK(stlink_get_sram_size(sl) == (wb0[i] == STM32_CHIPID_WB05 ? 0x6000U : 0x8000U));
        stlink_close(sl);
    }

    for(uint32_t i = 0; i < sizeof(c0) / sizeof(c0[0]); i++) {
        CHECK(chip_setup(c0[i][0], 32) != NULL);
        sl = open_chip();
        CHECK(sl != NULL);
        if(sl == NULL) { return; }
        CHECK(stlink_get_system_memory_base(sl) == 0x1fff0000U && stlink_get_system_memory_size(sl) == c0[i][1]);
        CHECK(stlink_get_option_base(sl) == 0x1fff7800U && stlink_get_option_size(sl) == 0x80U);
        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         Tell whether a register was written with one of the given bits after
  *         the first failed read of the mock (mt.writes_at_fail).
  * @param  reg  Address of the register
  * @param  bits The bits
  * @retval true if there is such a write
  */
static bool written_after_failed_read(uint32_t reg, uint32_t bits) {
    for(uint32_t i = mt.writes_at_fail; i < mt.n_reg_writes && i < MAX_REG_WRITES; i++) {
        if(mt.reg_write_addr[i] == reg && (mt.reg_write_val[i] & bits)) { return (true); }
    }

    return (false);
}

/**
  * @brief  Private Helper Function
  *         Failed register reads: the option byte functions return -1 and do
  *         not start a programming or a reload with the value of a failed
  *         read; read_flash_cr(), read_flash_sr() and the flash size have
  *         defined values.
  * @retval None
  * @note   The values were not initialised and the results of the reads not
  *         checked. Every read of the register is failed in turn, with all
  *         reads after it (mt.fail_read_skip); the last reads of a run only
  *         lock the flash again, after the result is known (relock).
  */
static void check_read_failures(void) {
    static const struct {
        const char *name;
        uint32_t reg;     // register whose reads fail
        uint32_t wr_reg;  // register that must not get wr_bits after a failed read
        uint32_t wr_bits;
        uint32_t relock;  // reads of reg after the result of the function is known
    } ob[] = {
        {"G0", STM32_FLASH_Gx_CR, STM32_FLASH_Gx_CR,
         (1U << STM32_FLASH_Gx_CR_OPTSTRT) | (1U << STM32_FLASH_Gx_CR_OBL_LAUNCH), 2},
        {"G4", STM32_FLASH_Gx_CR, STM32_FLASH_Gx_CR,
         (1U << STM32_FLASH_Gx_CR_OPTSTRT) | (1U << STM32_FLASH_Gx_CR_OBL_LAUNCH), 2},
        {"L4", REG_L4_CR, REG_L4_CR, L4_OPTSTRT | (1U << STM32_FLASH_L4_CR_OBL_LAUNCH), 2},
        {"WB", STM32_FLASH_WB_CR, STM32_FLASH_WB_CR,
         (1U << STM32_FLASH_WB_CR_OPTSTRT) | (1U << STM32_FLASH_WB_CR_OBL_LAUNCH), 2},
        {"L5", STM32_FLASH_L5_U3_U5_NSCR, STM32_FLASH_L5_U3_U5_NSCR,
         (1U << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT) | (1U << STM32_FLASH_L5_U3_U5_NSCR_OBL_LAUNCH), 2},
        {"U5", STM32_FLASH_L5_U3_U5_NSCR, STM32_FLASH_L5_U3_U5_NSCR,
         (1U << STM32_FLASH_L5_U3_U5_NSCR_NSOPTSTRT) | (1U << STM32_FLASH_L5_U3_U5_NSCR_OBL_LAUNCH), 2},
        {"L0", STM32_FLASH_L0_REGS_ADDR + FLASH_PECR_OFF, STM32_FLASH_L0_REGS_ADDR + FLASH_PECR_OFF,
         1U << STM32_FLASH_L0_OBL_LAUNCH, 2},
        {"H7", STM32_FLASH_H7_OPTCR, STM32_FLASH_H7_OPTCR, 1U << STM32_FLASH_H7_OPTCR_OPTSTART, 1},
        {"H7", STM32_FLASH_H7_OPTSR_CUR, STM32_FLASH_H7_OPTCR, 1U << STM32_FLASH_H7_OPTCR_OPTSTART, 0},
    };
    static const struct {
        const char *name;
        uint32_t cr, sr;
    } regs[] = {
        {"C0", STM32_FLASH_C0_CR, STM32_FLASH_C0_SR},     {"F2/F4", STM32_FLASH_F4_CR, STM32_FLASH_F4_SR},
        {"F7", STM32_FLASH_F7_CR, STM32_FLASH_F7_SR},     {"G0", STM32_FLASH_Gx_CR, STM32_FLASH_Gx_SR},
        {"H7", STM32_FLASH_H7_CR1, STM32_FLASH_H7_SR1},   {"L4", REG_L4_CR, STM32_FLASH_L4_SR},
        {"WB", STM32_FLASH_WB_CR, STM32_FLASH_WB_SR},     {"L5", STM32_FLASH_L5_U3_U5_NSCR, STM32_FLASH_L5_U3_U5_NSSR},
        {"L0", STM32_FLASH_L0_REGS_ADDR + FLASH_PECR_OFF, STM32_FLASH_L0_REGS_ADDR + FLASH_SR_OFF},
    };
    uint32_t word = 0x00a100a3U;
    const struct stlink_chipid_params *params;
    stlink_t *sl;

    // option bytes: fail the read k of the register and all reads after it
    for(uint32_t c = 0; c < sizeof(ob) / sizeof(ob[0]); c++) {
        const struct ob_family *f = find_ob_family(ob[c].name);
        uint32_t reads = 1;

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        for(uint32_t k = UINT32_MAX; k == UINT32_MAX || k < reads; k++) {
            int32_t failures_before = failures;
            int32_t ret;

            sl = open_ob_family(f);
            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            mt.fail_read_addr = ob[c].reg;
            mt.fail_read_skip = k;
            mt.n_reg_writes = 0;
            ret = write_ob_words(sl, f->base, &word, 4);

            if(k == UINT32_MAX) { // no read fails: count the reads
                CHECK(ret == 0 && mt.fail_read_seen > ob[c].relock);
                reads = mt.fail_read_seen;
            } else {
                if(k < reads - ob[c].relock) { CHECK(ret == -1); }
                CHECK(!written_after_failed_read(ob[c].wr_reg, ob[c].wr_bits));
            }

            if(failures != failures_before) {
                fprintf(stderr, "  option bytes %s: read %u of %u of the register %#010x fails, result %d\n", f->name,
                        k + 1, reads, ob[c].reg, ret);
            }

            stlink_close(sl);
        }
    }

    // the control and the status register: defined values, the flash counts as locked, busy and failed
    for(uint32_t c = 0; c < sizeof(regs) / sizeof(regs[0]); c++) {
        const struct ob_family *f = find_ob_family(regs[c].name);
        int32_t failures_before = failures;

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        sl = open_ob_family(f);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mt.fail_read_addr = regs[c].cr;
        CHECK(read_flash_cr(sl, BANK_1) == 0);
        CHECK(unlock_flash_if(sl) == -1);
        mt.fail_read_addr = regs[c].sr;
        CHECK(read_flash_sr(sl, BANK_1) == UINT32_MAX);
        CHECK(is_flash_busy(sl) != 0);
        CHECK(check_flash_error(sl) == -1);
        mt.n_reg_writes = 0;
        stlink_clear_error(sl);
        CHECK(stlink_erase_flash_page(sl, FL_BASE) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_TRANSPORT && mt.n_reg_writes == 0);

        if(failures != failures_before) { fprintf(stderr, "  %s: control or status register not readable\n", f->name); }

        stlink_close(sl);
    }

    // the flash size register: the size is 0, the other parameters of the device are set
    params = chip_setup(STM32_CHIPID_F4, 1024);
    CHECK(params != NULL);
    if(params == NULL) { return; }
    mt.fail_read_addr = params->flash_size_reg & ~3U;
    sl = open_chip();
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    CHECK(sl->flash_size == 0 && sl->flash_type == STM32_FLASH_TYPE_F2_F4 && sl->flash_pgsz == params->flash_pagesize);
    CHECK(sl->option_base == params->option_base);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         A flash controller that stays busy: the direct programming ends with
  *         a timeout after the first unit, and the page erase, the option byte
  *         programming and the start of the programming return an error.
  * @retval None
  * @note   wait_flash_busy() gave no result: the next units were written, each
  *         after a timeout of its own, and the result came from the error
  *         flags only. The mock sets the busy flag with the first write to
  *         the control register where the wait before an operation has to pass
  *         (mt.flag_reg).
  */
static void check_busy_timeouts(void) {
    static const struct {
        const char *name;
        uint32_t sr, busy;
        uint32_t len;   // bytes to program
        uint32_t unit;  // bytes written before the first wait
    } direct[] = {
        {"WB", STM32_FLASH_WB_SR, 1U << STM32_FLASH_WB_SR_BSY, 64, 8},
        {"WB", STM32_FLASH_WB_SR, 1U << STM32_FLASH_WB_SR_PESD, 64, 8},
        {"WB", STM32_FLASH_WB_SR, 1U << STM32_FLASH_WB_SR_CFGBSY, 64, 8},
        {"G0", STM32_FLASH_Gx_SR, 1U << STM32_FLASH_Gx_SR_BSY, 64, 8},
        {"G0", STM32_FLASH_Gx_SR, 1U << STM32_FLASH_G0_SR_CFGBSY, 64, 8},
        {"G4", STM32_FLASH_Gx_SR, 1U << STM32_FLASH_Gx_SR_BSY, 64, 8},
        {"C0", STM32_FLASH_C0_SR, 1U << STM32_FLASH_C0_SR_BSY, 64, 8},
        {"C0", STM32_FLASH_C0_SR, 1U << STM32_FLASH_C0_SR_CFGBSY, 64, 8},
        {"C5", STM32_FLASH_C5_SR, 1U << STM32_FLASH_C5_SR_BSY, 64, 16},
        {"H7", STM32_FLASH_H7_SR1, 1U << STM32_FLASH_H7_SR_QW, 192, 64},
        {"L0", STM32_FLASH_L0_REGS_ADDR + FLASH_SR_OFF, 1U << FLASH_SR_BSY, 16, 4},
        {"L0", STM32_FLASH_L0_REGS_ADDR + FLASH_SR_OFF, 1U << FLASH_SR_BSY, 192, 0}, // half pages: none written
    };
    uint8_t data[192];
    uint32_t val = 0;
    flash_loader_t fl;
    stlink_t *sl;

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (0x20 + i); }

    for(uint32_t c = 0; c < sizeof(direct) / sizeof(direct[0]); c++) {
        const struct ob_family *f = find_ob_family(direct[c].name);
        int32_t failures_before = failures;
        int32_t ret;

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        sl = open_ob_family(f);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        memset(&fl, 0, sizeof(fl));
        fl.loader_addr = SR_BASE;
        fl.buf_addr = SR_BASE + 0x100;
        mt.reg_read_addr[0] = direct[c].sr;
        mt.reg_read_val[0] = direct[c].busy;
        mt.n_reg_reads = 1;
        stlink_clear_error(sl);
        ret = stlink_flashloader_write(sl, &fl, FL_BASE, data, direct[c].len);
        CHECK(ret == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT);
        CHECK(memcmp(mt.flash, data, direct[c].unit) == 0 && mt.flash[direct[c].unit] == 0xff);

        if(failures != failures_before) {
            fprintf(stderr, "  %s: %u bytes, result %d, byte %u of the flash is %#04x\n", f->name, direct[c].len, ret,
                    direct[c].unit, mt.flash[direct[c].unit]);
        }

        stlink_close(sl);
    }

    // STM32L4, busy from the first write to FLASH_CR on: page erase
    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    mock_force_debug(sl);
    mt.flag_reg = STM32_FLASH_L4_SR;
    mt.flag_val = 1U << STM32_FLASH_L4_SR_BSY;
    mt.flag_set_addr = REG_L4_CR;
    stlink_clear_error(sl);
    CHECK(stlink_erase_flash_page(sl, FL_BASE) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT);

    // the programming is not started while the controller is busy
    stlink_clear_error(sl);
    CHECK(stlink_flashloader_start(sl, &fl) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT && mt.loader_runs == 0);
    stlink_flashloader_stop(sl, &fl);
    stlink_close(sl);

    // option bytes: no reload (OBL_LAUNCH) after the programming did not end
    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    mock_force_debug(sl);
    mt.flag_reg = STM32_FLASH_L4_SR;
    mt.flag_val = 1U << STM32_FLASH_L4_SR_BSY;
    mt.flag_set_addr = REG_L4_CR;
    stlink_clear_error(sl);
    CHECK(stlink_write_option_bytes32(sl, 0xffeff8aaU) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT);
    CHECK(mt.optstrt_writes == 1);
    CHECK(!find_last_reg_write(REG_L4_CR, &val) || !(val & (1U << STM32_FLASH_L4_CR_OBL_LAUNCH)));
    stlink_close(sl);

    // mass erase: busy without end, longer than any mass erase takes
    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    mock_force_debug(sl);
    mt.flag_reg = STM32_FLASH_L4_SR;
    mt.flag_val = 1U << STM32_FLASH_L4_SR_BSY;
    mt.flag_set_addr = REG_L4_CR;
    stlink_clear_error(sl);
    CHECK(stlink_erase_flash_mass(sl) == -1);
    CHECK(stlink_last_error(sl) == STLINK_ERR_TIMEOUT);
    CHECK(find_last_reg_write(REG_L4_CR, &val) && (val & (1U << STM32_FLASH_L4_CR_LOCK)));
    stlink_close(sl);

    // mass erase: the status register cannot be read after the erase is started
    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }
    mock_force_debug(sl);
    mt.fail_read_addr = STM32_FLASH_L4_SR;
    mt.fail_read_skip = 1; // the wait before the erase passes
    CHECK(stlink_erase_flash_mass(sl) == -1);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         Page erase of STM32H5: it is only finished once BSY, WBNE and DBNE are cleared.
  * @retval None
  * @note   The mock sets one of the flags with the first write to FLASH_NSCR and does not clear it.
  */
static void check_h5_buffer_flags(void) {
    static const uint32_t flags[] = {
        0,
        1U << STM32_FLASH_H5_NSSR_BSY,
        1U << STM32_FLASH_H5_NSSR_WBNE,
        1U << STM32_FLASH_H5_NSSR_DBNE,
    };

    for(uint32_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
        stlink_t *sl = open_ob_family(find_ob_family("H5"));

        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mt.flag_reg = flags[i] ? STM32_FLASH_H5_NSSR : 0;
        mt.flag_val = flags[i];
        mt.flag_set_addr = STM32_FLASH_H5_NSCR;
        stlink_clear_error(sl);
        CHECK(stlink_erase_flash_page(sl, FL_BASE) == (flags[i] ? -1 : 0));
        CHECK(stlink_last_error(sl) == (flags[i] ? STLINK_ERR_TIMEOUT : STLINK_ERR_NONE));
        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         Page erase of the devices with CFGBSY: PER and the page number are written
  *         together, and the erase is only finished once CFGBSY is cleared.
  * @retval None
  * @note   The mock sets CFGBSY with the first write to FLASH_CR and does not clear it.
  */
static void check_cfgbsy_page_erase(void) {
    static const struct {
        const char *name;
        uint32_t cr, sr, cfgbsy;
    } dev[] = {
        {"C0", STM32_FLASH_C0_CR, STM32_FLASH_C0_SR, 1U << STM32_FLASH_C0_SR_CFGBSY},
        {"U073/U083", STM32_FLASH_C0_CR, STM32_FLASH_C0_SR, 1U << STM32_FLASH_C0_SR_CFGBSY},
        {"WB", STM32_FLASH_WB_CR, STM32_FLASH_WB_SR, 1U << STM32_FLASH_WB_SR_CFGBSY},
        {"G0", STM32_FLASH_Gx_CR, STM32_FLASH_Gx_SR, 1U << STM32_FLASH_G0_SR_CFGBSY},
    };
    const uint32_t page = 3;

    for(uint32_t c = 0; c < sizeof(dev) / sizeof(dev[0]); c++) {
        const struct ob_family *f = find_ob_family(dev[c].name);
        int32_t failures_before = failures;

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        for(uint32_t busy = 0; busy < 2; busy++) {
            stlink_t *sl = open_ob_family(f);
            uint32_t first_per = 0;

            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            mt.flag_reg = busy ? dev[c].sr : 0;
            mt.flag_val = dev[c].cfgbsy;
            mt.flag_set_addr = dev[c].cr;
            mt.n_reg_writes = 0;
            stlink_clear_error(sl);
            CHECK(stlink_erase_flash_page(sl, FL_BASE + page * sl->flash_pgsz) == (busy ? -1 : 0));
            CHECK(stlink_last_error(sl) == (busy ? STLINK_ERR_TIMEOUT : STLINK_ERR_NONE));

            for(uint32_t i = 0; i < mt.n_reg_writes && i < MAX_REG_WRITES && first_per == 0; i++) {
                if(mt.reg_write_addr[i] == dev[c].cr && (mt.reg_write_val[i] & (1U << FLASH_CR_PER))) {
                    first_per = mt.reg_write_val[i];
                }
            }

            CHECK(((first_per >> 3) & 0x7f) == page); // PNB starts at bit 3 on all of them
            stlink_close(sl);
        }

        if(failures != failures_before) { fprintf(stderr, "  %s\n", f->name); }
    }
}

/**
  * @brief  Private Helper Function
  *         STM32WB/WL with suspended program and erase operations (PESD): the
  *         page erase, the start of the programming and the option byte
  *         functions end with a timeout and do not write FLASH_CR.
  * @retval None
  * @note   Only BSY was checked. A write to FLASH_CR while PESD is set results
  *         in a bus error (RM0434, RM0461).
  */
static void check_wb_suspended(void) {
    const struct ob_family *f = find_ob_family("WB");
    const uint32_t word = 0x00a100a3U;
    flash_loader_t fl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    for(uint32_t op = 0; op < 4; op++) {
        stlink_t *sl = open_ob_family(f);
        int32_t failures_before = failures;
        int32_t ret = 0;
        uint32_t val = 0;

        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        memset(&fl, 0, sizeof(fl));
        mt.reg_read_addr[0] = STM32_FLASH_WB_SR;
        mt.reg_read_val[0] = 1U << STM32_FLASH_WB_SR_PESD;
        mt.n_reg_reads = 1;
        mt.n_reg_writes = 0;
        stlink_clear_error(sl);

        switch(op) {
        case 0:
            ret = stlink_erase_flash_page(sl, FL_BASE);
            break;
        case 1:
            ret = stlink_flashloader_start(sl, &fl);
            break;
        case 2:
            ret = write_ob_words(sl, f->base, &word, 4);
            break;
        case 3:
            ret = stlink_write_option_control_register32(sl, word);
            break;
        }

        CHECK(ret == -1 && stlink_last_error(sl) == STLINK_ERR_TIMEOUT);
        CHECK(!find_reg_write(STM32_FLASH_WB_CR, &val));

        if(failures != failures_before) { fprintf(stderr, "  operation %u, result %d\n", op, ret); }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         stlink_erase_flash_mass() on STM32WB06/WB07/WB09: an error flag that
  *         ends the mass erase command is an error.
  * @retval None
  */
static void check_wb0_mass_erase(void) {
    static const struct {
        uint32_t irqraw;
        int32_t ret;
        enum stlink_error err;
    } end[] = {
        {STM32_FLASH_WB0_IRQ_CMDSTART | STM32_FLASH_WB0_IRQ_CMDDONE, 0, STLINK_ERR_NONE},
        {STM32_FLASH_WB0_IRQ_ILLCMD, -1, STLINK_ERR_FLASH},
        {STM32_FLASH_WB0_IRQ_CMDERR, -1, STLINK_ERR_FLASH},
    };

    for(uint32_t i = 0; i < sizeof(end) / sizeof(end[0]); i++) {
        stlink_t *sl;

        CHECK(chip_setup(STM32_CHIPID_WB06_WB07, 256 * 1024 / 4 - 1) != NULL);
        sl = open_chip();
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mt.flag_reg = STM32_FLASH_WB0_IRQRAW;
        mt.flag_val = end[i].irqraw;
        mt.flag_set_addr = STM32_FLASH_WB0_COMMAND;
        stlink_clear_error(sl);
        CHECK(stlink_erase_flash_mass(sl) == end[i].ret && stlink_last_error(sl) == end[i].err);
        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         stlink_write_flash() and stlink_write_otp(): a failed start of the
  *         programming is ended with stlink_flashloader_stop() as a failed
  *         write is: the flash is locked and the clock of the DMA enabled
  *         again (STM32L4). A start that cannot read the clock enable register
  *         leaves it unchanged, also when the programming is ended.
  * @retval None
  * @note   The flash loader cannot be written to the SRAM here, after the start
  *         has disabled the DMA and masked the interrupts. The clock enable
  *         register reads as written (mt.opt_reg).
  */
static void check_failed_start(void) {
    const uint32_t ahb1enr = STM32G4_RCC_DMAEN | (1U << 8); // DMA1EN, DMA2EN, FLASHEN
    uint8_t data[16];

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (0x61 + i); }

    for(uint32_t otp = 0; otp < 2; otp++) {
        int32_t failures_before = failures;
        uint32_t cr = 0;
        int32_t ret;
        stlink_t *sl;

        mock_setup();
        sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        mock_force_debug(sl);
        mt.opt_reg = STM32G4_RCC_AHB1ENR;
        mt.opt_reg_val = ahb1enr;
        mt.fail_write_mem_addr = SR_BASE;
        ret = otp ? stlink_write_otp(sl, OTP_BASE, data, sizeof(data))
                  : stlink_write_flash(sl, FL_BASE, data, sizeof(data), 0, NO_ERASE);
        CHECK(ret == -1 && mt.loader_runs == 0);
        CHECK(mt.opt_reg_val == ahb1enr);
        CHECK(find_last_reg_write(REG_L4_CR, &cr) && cr == (1U << STM32_FLASH_L4_CR_LOCK));

        if(failures != failures_before) {
            fprintf(stderr, "  %s: RCC_AHB1ENR %#010x, last write to FLASH_CR %#010x\n",
                    otp ? "stlink_write_otp()" : "stlink_write_flash()", mt.opt_reg_val, cr);
        }

        stlink_close(sl);
    }

    // the clock enable register cannot be read by the start: nothing is restored from the missing backup
    flash_loader_t fl;
    stlink_t *sl;

    memset(&fl, 0xa5, sizeof(fl));
    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mt.opt_reg = STM32G4_RCC_AHB1ENR;
    mt.opt_reg_val = ahb1enr;
    mt.fail_read_addr = STM32G4_RCC_AHB1ENR;
    CHECK(stlink_flashloader_start(sl, &fl) == 0);
    mt.fail_read_addr = 0;
    stlink_flashloader_stop(sl, &fl);
    CHECK(mt.opt_reg_val == ahb1enr);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         Page erase, mass erase, start and stop of the programming and the
  *         half page programming of STM32L0/L1 return -1 and write nothing more
  *         after a failed read of a register whose value is written back, and
  *         do not write the control register of a flash that stays locked.
  * @retval None
  * @note   The results of these reads and of unlock_flash_if() were not checked:
  *         an undefined value or the one of an earlier read was written, and
  *         the erase and the programming were started on a locked flash. The
  *         read t[].skip of the register and all reads after it fail; with
  *         t[].lock the register reads these lock bits whatever is written.
  *         Only stlink_flashloader_stop() goes on after the failed read (it
  *         restores the interrupts and the DMA state) and must not write the
  *         register.
  */
static void check_failed_read_unlock(void) {
    enum { ERASE = 1, MASS = 2, START = 4, STOP = 8, HALF = 16, LOCKED = ERASE | MASS | START };
    static const struct {
        const char *name; // family of ob_families
        uint32_t reg;     // register whose read fails or that stays locked
        uint32_t lock;    // lock bits the register reads, 0: its read fails
        uint32_t skip;    // reads of the register that succeed before
        uint32_t ops;     // functions checked
    } t[] = {
        {"L0", STM32_FLASH_L0_REGS_ADDR + FLASH_PECR_OFF, 0, 0, ERASE | START | STOP | HALF},
        {"L0", STM32_FLASH_L0_REGS_ADDR + FLASH_PECR_OFF, 0, 1, ERASE | START | HALF},
        {"G0", STM32_FLASH_Gx_CR, 0, 1, ERASE},
        {"G4", STM32_FLASH_Gx_CR, 0, 1, ERASE},
        {"L5", STM32_FLASH_L5_U3_U5_NSCR, 0, 2, ERASE},
        {"U3", STM32_FLASH_L5_U3_U5_NSCR, 0, 2, ERASE},
        {"U5", STM32_FLASH_L5_U3_U5_NSCR, 0, 2, ERASE},
        {"WB", STM32_FLASH_WB_CR, 0, 1, ERASE},
        {"C0", STM32_FLASH_C0_CR, 0, 1, ERASE},
        {"C5", STM32_FLASH_C5_CR, 0, 2, ERASE},
        {"C5", STM32_FLASH_C5_OPTSR_CUR, 0, 0, ERASE},
        {"H5", STM32_FLASH_H5_OPTSR_CUR, 0, 0, ERASE},
        {"H5", STM32_FLASH_H5_NSCR, 0, 1, ERASE},
        {"H5", STM32_FLASH_H5_NSCR, 0, 2, ERASE},
        {"H5", STM32_FLASH_H5_NSCR, 0, 3, ERASE},
        // the start bit of the page erase, the mass erase bit and its start bit
        {"C0", STM32_FLASH_C0_CR, 0, 2, ERASE},
        {"C5", STM32_FLASH_C5_CR, 0, 3, ERASE},
        {"F0/F1/F3", FLASH_CR, 0, 3, ERASE},
        {"F2/F4", STM32_FLASH_F4_CR, 0, 2, ERASE | MASS},
        {"F7", STM32_FLASH_F7_CR, 0, 2, ERASE | MASS},
        {"G0", STM32_FLASH_Gx_CR, 0, 2, ERASE | MASS},
        {"G4", STM32_FLASH_Gx_CR, 0, 1, MASS},
        {"H7", STM32_FLASH_H7_CR1, 0, 2, ERASE | MASS},
        {"L4", REG_L4_CR, 0, 2, ERASE | MASS},
        {"L5", STM32_FLASH_L5_U3_U5_NSCR, 0, 3, ERASE},
        {"WB", STM32_FLASH_WB_CR, 0, 2, ERASE},
        {"C0", STM32_FLASH_C0_CR, 1U << STM32_FLASH_C0_CR_LOCK, 0, LOCKED},
        {"F0/F1/F3", FLASH_CR, (1U << FLASH_CR_LOCK) | (1U << FLASH_CR_OPTWRE), 0, LOCKED},
        {"F2/F4", STM32_FLASH_F4_CR, 1U << STM32_FLASH_F4_CR_LOCK, 0, LOCKED},
        {"F7", STM32_FLASH_F7_CR, 1U << STM32_FLASH_F7_CR_LOCK, 0, LOCKED},
        {"G0", STM32_FLASH_Gx_CR, 1U << STM32_FLASH_Gx_CR_LOCK, 0, LOCKED},
        {"G4", STM32_FLASH_Gx_CR, 1U << STM32_FLASH_Gx_CR_LOCK, 0, LOCKED},
        {"H5", STM32_FLASH_H5_NSCR, 1U << STM32_FLASH_H5_NSCR_LOCK, 0, LOCKED},
        {"C5", STM32_FLASH_C5_CR, 1U << STM32_FLASH_C5_CR_LOCK, 0, LOCKED},
        {"H7", STM32_FLASH_H7_CR1, 1U << STM32_FLASH_H7_CR_LOCK, 0, LOCKED},
        {"L4", REG_L4_CR, 1U << STM32_FLASH_L4_CR_LOCK, 0, LOCKED},
        {"L5", STM32_FLASH_L5_U3_U5_NSCR, 1U << STM32_FLASH_L5_U3_U5_NSCR_NSLOCK, 0, LOCKED},
        {"U3", STM32_FLASH_L5_U3_U5_NSCR, 1U << STM32_FLASH_L5_U3_U5_NSCR_NSLOCK, 0, LOCKED},
        {"U5", STM32_FLASH_L5_U3_U5_NSCR, 1U << STM32_FLASH_L5_U3_U5_NSCR_NSLOCK, 0, LOCKED},
        {"WB", STM32_FLASH_WB_CR, 1U << STM32_FLASH_WB_CR_LOCK, 0, LOCKED},
    };
    static const char *const op_names[] = {"page erase", "mass erase", "start", "stop", "half pages"};
    uint8_t data[128];
    uint32_t val = 0;
    flash_loader_t fl;

    memset(data, 0x5a, sizeof(data));

    for(uint32_t c = 0; c < sizeof(t) / sizeof(t[0]); c++) {
        const struct ob_family *f = find_ob_family(t[c].name);

        CHECK(f != NULL);
        if(f == NULL) { continue; }

        for(uint32_t op = 0; op < sizeof(op_names) / sizeof(op_names[0]); op++) {
            int32_t failures_before = failures;
            int32_t ret;
            stlink_t *sl;

            if(!(t[c].ops & (1U << op))) { continue; }

            sl = open_ob_family(f);
            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            memset(&fl, 0, sizeof(fl));
            fl.loader_addr = SR_BASE;
            fl.buf_addr = SR_BASE + 0x100;

            if(t[c].lock != 0) {
                mt.reg_read_addr[mt.n_reg_reads] = t[c].reg;
                mt.reg_read_val[mt.n_reg_reads++] = t[c].lock;
            } else {
                mt.fail_read_addr = t[c].reg;
                mt.fail_read_skip = t[c].skip;
            }

            mt.n_reg_writes = 0;

            switch (1U << op) {
            case ERASE: ret = stlink_erase_flash_page(sl, FL_BASE); break;
            case MASS: ret = stlink_erase_flash_mass(sl); break;
            case START: ret = stlink_flashloader_start(sl, &fl); break;
            case STOP: ret = stlink_flashloader_stop(sl, &fl); break;
            default: ret = stm32l1_write_half_pages(sl, &fl, FL_BASE, data, sizeof(data), sizeof(data) / 2); break;
            }

            CHECK(ret == -1);

            if(t[c].lock != 0) {
                CHECK(!find_reg_write(t[c].reg, &val)); // nothing is started on a locked flash
            } else if((1U << op) == STOP) {
                CHECK(mt.writes_at_fail != UINT32_MAX && !written_after_failed_read(t[c].reg, UINT32_MAX));
            } else {
                CHECK(mt.writes_at_fail == mt.n_reg_writes); // the failed read is reached, no write follows
            }

            if(failures != failures_before) {
                fprintf(stderr, "  %s, %s: register %#010x %s, result %d, %u register writes (%u before the read)\n",
                        f->name, op_names[op], t[c].reg, t[c].lock ? "stays locked" : "not readable", ret,
                        mt.n_reg_writes, mt.writes_at_fail);
            }

            stlink_close(sl);
        }
    }
}

/**
  * @brief  Private Helper Function
  *         STM32G0B1/G0C1 and G4 Cat.3 with 256 KiB: without FLASH_OPTR, which
  *         holds the bank mode and the bank swap, no page and no mass erase is
  *         started.
  * @retval None
  * @note   A failed read counted as one bank and as not swapped: the page was
  *         erased in the wrong bank and the mass erase left out bank 2.
  */
static void check_gx_bank_mode_read(void) {
    static const struct {
        uint32_t chip_id;
        enum stm32_flash_type type;
        uint32_t reads; // reads of FLASH_OPTR in the page erase
    } dev[] = {
        {STM32_CHIPID_G0_CAT3, STM32_FLASH_TYPE_G0, 2},
        {STM32_CHIPID_G4_CAT3, STM32_FLASH_TYPE_G4, 1},
    };
    const uint32_t optr = (1U << STM32_FLASH_G0_OPTR_DUAL_BANK) | (1U << STM32_FLASH_G4_OPTR_DBANK);

    for(uint32_t i = 0; i < 2 * sizeof(dev) / sizeof(dev[0]); i++) {
        bool mass = (i & 1U) != 0;
        uint32_t d = i / 2;

        for(uint32_t skip = 0; skip < (mass ? 1 : dev[d].reads); skip++) {
            uint32_t val = 0;
            stlink_t *sl;

            mock_setup();
            sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
            CHECK(sl != NULL);
            if(sl == NULL) { return; }

            sl->chip_id = dev[d].chip_id;
            sl->flash_type = dev[d].type;
            sl->chip_flags = CHIP_F_HAS_DUAL_BANK;
            sl->flash_size = 256 * 1024;
            mt.reg_read_addr[0] = STM32_FLASH_Gx_OPTR;
            mt.reg_read_val[0] = optr;
            mt.n_reg_reads = 1;
            mt.fail_read_addr = STM32_FLASH_Gx_OPTR;
            mt.fail_read_skip = skip;
            CHECK((mass ? stlink_erase_flash_mass(sl) : stlink_erase_flash_page(sl, FL_BASE)) == -1);
            CHECK(!find_reg_write(STM32_FLASH_Gx_CR, &val));
            stlink_close(sl);
        }
    }
}

/**
  * @brief  Private Helper Function
  *         STM32F1 XL density: the end of the programming clears PG of bank 2 in
  *         FLASH_CR2. STM32L4: no page is erased if FLASH_OPTR, which holds the
  *         bank mode, cannot be read. STM32F0/F1/F3: the flash loader is not run
  *         on a flash that stays locked.
  * @retval None
  */
static void check_bank2_pg_l4_optr_f0_lock(void) {
    const struct ob_family *f0 = find_ob_family("F0/F1/F3");
    uint8_t data[16] = {0};
    flash_loader_t fl;
    stlink_t *sl;

    memset(&fl, 0, sizeof(fl));
    fl.loader_addr = SR_BASE;
    fl.buf_addr = SR_BASE + 0x100;

    sl = open_ob_family(f0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    sl->flash_type = STM32_FLASH_TYPE_F1_XL;
    sl->chip_id = STM32_CHIPID_F1_XLD;
    mt.opt_reg = FLASH_CR2; // reads as written
    mt.opt_reg_val = 1U << FLASH_CR_PG;
    CHECK(stlink_flashloader_stop(sl, &fl) == 0);
    CHECK(mt.opt_reg_val == 1U << FLASH_CR_LOCK);
    stlink_close(sl);

    mock_setup();
    sl = __wrap_stlink_open_usb(UDEBUG, CONNECT_NORMAL, NULL, 0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    sl->chip_id = STM32_CHIPID_L4;
    sl->flash_size = 512 * 1024;
    mt.fail_read_addr = REG_L4_OPTR;
    CHECK(stlink_erase_flash_page(sl, FL_BASE + 256 * 1024) == -1 && mt.l4_cr_writes == 0);
    stlink_close(sl);

    sl = open_ob_family(f0);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mt.reg_read_val[0] = 1U << FLASH_CR_LOCK; // FLASH_CR, whatever is written
    CHECK(stlink_flashloader_write(sl, &fl, FL_BASE, data, sizeof(data)) == -1 && mt.loader_runs == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         stlink_read_option_bytes_f7() with an option byte area that holds no
  *         32 bit word is rejected without an access to the target.
  * @retval None
  * @note   The number of words minus 1 wrapped around and the loop read 2^32
  *         words (ended by the guard of run_guarded()).
  */
static void check_f7_option_size(void) {
    const struct ob_family *f = find_ob_family("F7");
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    for(uint32_t size = 0; size < 4; size += 3) {
        uint32_t val = 0;

        sl = open_ob_family(f);
        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        sl->option_size = size;
        mt.fail_read_addr = f->base; // counts the reads of the first word
        mt.fail_read_skip = UINT32_MAX;
        stlink_clear_error(sl);
        CHECK(stlink_read_option_bytes_f7(sl, &val) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM && mt.fail_read_seen == 0);
        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         STM32F0/F1/F3: stlink_write_option_control_register32() passes the
  *         option bytes to the flash loader as they are in the option byte
  *         area, every byte followed by its complement.
  * @retval None
  * @note   On a big endian host the bytes of every half word were swapped.
  */
static void check_f0_option_register(void) {
    static const uint8_t expected[16] = {0xa5, 0x5a, 0x12, 0xed, 0x34, 0xcb, 0x56, 0xa9,  // RDP, USER, Data0, Data1
                                         0x91, 0x6e, 0xd5, 0x2a, 0xb3, 0x4c, 0xf7, 0x08}; // WRP0 to WRP3
    const struct ob_family *f = find_ob_family("F0/F1/F3");
    const uint8_t *data;
    stlink_t *sl;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    sl = open_ob_family(f);
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    mt.reg_read_addr[1] = FLASH_WRPR;
    mt.reg_read_val[1] = 0xf7b3d591U;
    mt.n_reg_reads = 2;
    CHECK(stlink_write_option_control_register32(sl, (0x12U << 2) | (0x5634U << 10)) == 0);
    CHECK(mt.loader_runs == 1 && mt.loader_target == f->base && mt.loader_count == sizeof(expected));
    data = mock_map(mt.regs[0] - (uint32_t) sizeof(expected), sizeof(expected)); // r0: end of the loader buffer
    CHECK(data != NULL && memcmp(data, expected, sizeof(expected)) == 0);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         STM32F0/F1/F3: a write of 4 or 12 option bytes programs the others
  *         again with the values of FLASH_OBR and FLASH_WRPR. If one of them
  *         cannot be read, nothing is erased.
  * @retval None
  * @note   stlink_write_option_bytes32() (st-flash --area=option write) always
  *         failed, as fewer than 12 bytes were rejected.
  * @note   The mock does not map the option byte area: like STM32F1 with an
  *         active read protection, it cannot be read.
  */
static void check_f0_option_bytes_kept(void) {
    static const uint8_t kept[16] = {0, 0, 0, 0, 0x34, 0xcb, 0x56, 0xa9,               // Data0, Data1
                                     0x91, 0x6e, 0xd5, 0x2a, 0xb3, 0x4c, 0xf7, 0x08};  // WRP0 to WRP3
    static const uint8_t written[12] = {0x00, 0xff, 0x0f, 0xf0, 0x11, 0xee, 0x22, 0xdd, 0x33, 0xcc, 0x44, 0xbb};
    static const struct {
        uint32_t chip_id;
        uint32_t obr;       // FLASH_OBR with Data0 0x34 and Data1 0x56
        uint32_t len;
        uint32_t fail_addr; // register that cannot be read, 0 for none
    } cases[] = {
        {STM32_CHIPID_F1_HD, 0x5634U << 10, 4, 0},
        {STM32_CHIPID_F1_HD, 0x5634U << 10, 12, 0},
        {STM32_CHIPID_F0, 0x5634U << 16, 4, 0},
        {STM32_CHIPID_F3, 0x5634U << 16, 4, 0},
        {STM32_CHIPID_F1_HD, 0x5634U << 10, 4, FLASH_OBR},
        {STM32_CHIPID_F1_HD, 0x5634U << 10, 4, FLASH_WRPR},
    };
    const struct ob_family *f = find_ob_family("F0/F1/F3");

    CHECK(f != NULL);
    if(f == NULL) { return; }

    for(uint32_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const uint32_t len = cases[i].len;
        uint8_t expected[sizeof(kept)];
        uint8_t data[sizeof(written)];
        const uint8_t *buf;
        int32_t ret;
        stlink_t *sl = open_ob_family(f);

        CHECK(sl != NULL);
        if(sl == NULL) { return; }

        sl->chip_id = cases[i].chip_id;
        mt.reg_read_addr[1] = FLASH_OBR;
        mt.reg_read_val[1] = cases[i].obr;
        mt.reg_read_addr[2] = FLASH_WRPR;
        mt.reg_read_val[2] = 0xf7b3d591U;
        mt.n_reg_reads = 3;
        mt.fail_read_addr = cases[i].fail_addr;
        mt.n_reg_writes = 0;

        memcpy(data, written, sizeof(written));
        memcpy(expected, kept, sizeof(kept));
        memcpy(expected, written, len);

        if(len == 4) {
            ret = stlink_write_option_bytes32(sl, stlink_buf_read_u32(written, 0));
        } else {
            ret = stlink_write_option_bytes(sl, f->base, data, len);
        }

        if(cases[i].fail_addr != 0) {
            CHECK(ret == -1 && mt.loader_runs == 0);

            for(uint32_t j = 0; j < mt.n_reg_writes && j < MAX_REG_WRITES; j++) {
                CHECK(mt.reg_write_addr[j] != FLASH_CR || !(mt.reg_write_val[j] & (1U << FLASH_CR_OPTER)));
            }
        } else {
            CHECK(ret == 0 && mt.loader_runs == 1 && mt.loader_target == f->base);
            CHECK(mt.loader_count == sizeof(expected));
            buf = mock_map(mt.regs[0] - (uint32_t) sizeof(expected), sizeof(expected)); // r0: end of the loader buffer
            CHECK(buf != NULL && memcmp(buf, expected, sizeof(expected)) == 0);
        }

        stlink_close(sl);
    }
}

/**
  * @brief  Private Helper Function
  *         STM32WB0: the OTP area is written word by word, the bytes in front
  *         of and behind the data as 0xff.
  * @retval None
  * @note   On a big endian host the bytes of every word were in reverse order.
  */
static void check_wb0_otp(void) {
    static const uint32_t expected[] = {0x332211ffU, 0xff665544U}; // from the second byte of the OTP area on
    uint8_t data[] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    uint32_t n = 0;
    flash_loader_t fl;
    stlink_t *sl;

    CHECK(chip_setup(STM32_CHIPID_WB05, 256 * 1024 / 4 - 1) != NULL);
    sl = open_chip();
    CHECK(sl != NULL);
    if(sl == NULL) { return; }

    memset(&fl, 0, sizeof(fl));
    mt.reg_read_addr[1] = STM32_FLASH_WB0_IRQRAW;
    mt.reg_read_val[1] = STM32_FLASH_WB0_IRQ_CMDDONE;
    mt.n_reg_reads = 2;
    mt.n_reg_writes = 0;
    CHECK(stlink_flashloader_write(sl, &fl, stlink_get_otp_base(sl) + 1, data, sizeof(data)) == 0);

    for(uint32_t i = 0; i < mt.n_reg_writes && i < MAX_REG_WRITES; i++) {
        if(mt.reg_write_addr[i] != STM32_FLASH_WB0_DATA0) { continue; }

        CHECK(n < 2 && mt.reg_write_val[i] == expected[n % 2]);
        n++;
    }

    CHECK(n == 2);
    stlink_close(sl);
}

/**
  * @brief  Private Helper Function
  *         Ctrl+C while st-flash programs the flash: the write is completed and st-flash ends with
  *         an error.
  * @retval None
  * @note   The request is kept until the process ends, so each check of it has a process of its own.
  */
static void check_stop_write(void) {
    uint8_t data[FL_PGSZ + 8];
    char args[256];

    for(uint32_t i = 0; i < sizeof(data); i++) { data[i] = (uint8_t) (i * 5 + 1); }

    write_file(tmp_path("stop.bin"), data, sizeof(data));
    mock_setup();
    mt.stop_cr = 1U << STM32_FLASH_L4_CR_PG;
    snprintf(args, sizeof(args), "write %s %#010x", tmp_path("stop.bin"), FL_BASE);
    CHECK(run_st_flash(args) == -1);
    CHECK(mt.stop_cr == 0 && mt.loader_runs > 0 && mt.n_close == 1);
    CHECK(memcmp(mt.flash, data, sizeof(data)) == 0);
}

/**
  * @brief  Private Helper Function
  *         Ctrl+C during the mass erase of `st-flash --mass-erase write`: nothing is written.
  * @retval None
  */
static void check_stop_mass_erase(void) {
    const uint8_t data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    char args[256];

    write_file(tmp_path("stop.bin"), data, sizeof(data));
    mock_setup();
    mt.stop_cr = 1U << STM32_FLASH_L4_CR_MER1;
    snprintf(args, sizeof(args), "--mass-erase write %s %#010x", tmp_path("stop.bin"), FL_BASE);
    CHECK(run_st_flash(args) == -1);
    CHECK(mt.stop_cr == 0 && mt.loader_runs == 0 && mt.n_close == 1);
}

/**
  * @brief  Private Helper Function
  *         Ctrl+C while the core is halted for `st-flash erase`: nothing is erased.
  * @retval None
  */
static void check_stop_before_erase(void) {
    mock_setup();
    mt.stop_halt = true;
    mt.l4_cr_writes = 0;
    CHECK(run_st_flash("erase") == -1);
    CHECK(!mt.stop_halt && mt.l4_cr_writes == 0 && mt.n_close == 1);
}

/**
  * @brief  Run all tests.
  * @retval 0 if all checks passed, 1 otherwise
  */
int main(void) {
    snprintf(tmp_dir, sizeof(tmp_dir), "/tmp/test-st-flash-XXXXXX");

    if(mkdtemp(tmp_dir) == NULL) {
        perror("mkdtemp");
        return (1);
    }

    stlink_log_set_handler(test_discard_log, NULL);

    mock_backend.close = mock_close;
    mock_backend.exit_debug_mode = mock_ok;
    mock_backend.enter_swd_mode = mock_ok;
    mock_backend.exit_dfu_mode = mock_ok;
    mock_backend.core_id = mock_core_id;
    mock_backend.reset = mock_sys_reset;
    mock_backend.jtag_reset = mock_jtag_reset;
    mock_backend.run = mock_run;
    mock_backend.status = mock_status;
    mock_backend.version = mock_ok;
    mock_backend.read_debug32 = mock_read_debug32;
    mock_backend.read_mem32 = mock_read_mem32;
    mock_backend.write_debug32 = mock_write_debug32;
    mock_backend.write_mem32 = mock_write_mem;
    mock_backend.write_mem8 = mock_write_mem;
    mock_backend.read_all_regs = mock_read_all_regs;
    mock_backend.read_reg = mock_read_reg;
    mock_backend.write_reg = mock_write_reg;
    mock_backend.write_unsupported_reg = mock_write_unsupported_reg;
    mock_backend.step = mock_ok;
    mock_backend.current_mode = mock_current_mode;
    mock_backend.force_debug = mock_force_debug;

    run_guarded("st-flash read", check_read);
    run_guarded("st-flash erase", check_erase);
    run_guarded("st-flash options", check_options);
    run_guarded("st-flash write messages", check_write_messages);
    run_guarded("core state", check_core_state);
    run_guarded("OTP from Intel HEX", check_otp_ihex);
    run_guarded("option bytes from Intel HEX", check_option_ihex);
    run_guarded("Intel HEX data range", check_ihex_range);
    run_guarded("stlink_fread() Intel HEX write error", check_fread_ihex_write_error);
    run_guarded("page size 0: read loops", check_pgsz0_read);
    run_guarded("page size 0: flash loops", check_pgsz0_flash);
    run_guarded("page size 0: divisions", check_pgsz0_division);
    run_guarded("page size 0: chip description", check_pgsz0_chip_file);
    run_guarded("stlink_fcheck_flash() unaligned", check_fcheck_unaligned);
    run_guarded("stlink_flash_loader_run() errors", check_loader_run);
    run_guarded("stlink_mwrite_sram() lengths", check_mwrite_sram);

    for(ob_index = 0; ob_index < sizeof(ob_families) / sizeof(ob_families[0]); ob_index++) {
        char name[64];

        snprintf(name, sizeof(name), "option bytes %s", ob_families[ob_index].name);
        run_guarded(name, check_option_family);
    }

    run_guarded("st-flash write, option bytes of STM32G4", check_g4_option_address);
    run_guarded("option register FLASH_OPTR", check_option_register);

    for(f7_api = 0; f7_api < sizeof(f7_api_names) / sizeof(f7_api_names[0]); f7_api++) {
        char name[96];

        snprintf(name, sizeof(name), "STM32F7 FLASH_OPTCR1, %s()", f7_api_names[f7_api]);
        run_guarded(name, check_f7_optcr_read);
    }

    // the timeouts take 30 s and 60 s of the clock of the library
    if(clock_replaced()) {
        run_guarded("STM32L0 word programming, BSY stays set", check_l0_busy_timeout);
        run_guarded("STM32H7 option bytes, OPT_BUSY stays set", check_h7_opt_busy_timeout);
    } else {
        printf("test-st-flash: clock_gettime() not replaced, timeout checks skipped\n");
    }

    run_guarded("STM32H7 option bytes, read of FLASH_OPTSR_CUR", check_h7_opt_busy_read);
    run_guarded("stlink_write_otp() failed write", check_otp_write_failure);
    run_guarded("stlink_mwrite_sram() verification", check_mwrite_sram_verify);
    run_guarded("start of a written image", check_image_start);
    run_guarded("failed start of a written image", check_image_start_failure);
    run_guarded("option bytes STM32WB/L5, flash error of a word", check_option_word_error);
    run_guarded("STM32H7 failed block write", check_h7_write_failure);
    run_guarded("STM32L0 without a flash loader", check_l0_without_loader);
    run_guarded("STM32F7 option byte word", check_f7_option_word);
    run_guarded("STM32F401xB/C, F410, F412, F413 option register", check_f4_option_register);
    run_guarded("STM32L1 write protection option bytes", check_l1_write_protection);
    run_guarded("flash loader of every chip description", check_loader_selection);
    run_guarded("page size by bank mode", check_bank_mode_page_size);
    run_guarded("memories of chip descriptions", check_chip_memories);
    run_guarded("failed register reads", check_read_failures);
    run_guarded("busy flash controller", check_busy_timeouts);
    run_guarded("page erase with CFGBSY", check_cfgbsy_page_erase);
    run_guarded("STM32H5 buffer flags", check_h5_buffer_flags);
    run_guarded("STM32WB suspended flash operations", check_wb_suspended);
    run_guarded("STM32WB0 mass erase refused", check_wb0_mass_erase);
    run_guarded("failed start of the programming", check_failed_start);
    run_guarded("failed register read or unlock", check_failed_read_unlock);
    run_guarded("STM32G0/G4 bank mode not readable", check_gx_bank_mode_read);
    run_guarded("STM32F1 XL bank 2, STM32L4 bank mode, STM32F0 lock", check_bank2_pg_l4_optr_f0_lock);
    run_guarded("STM32F7 option bytes without a word", check_f7_option_size);
    run_guarded("STM32F1 option control register", check_f0_option_register);
    run_guarded("STM32F0/F1/F3 option bytes kept", check_f0_option_bytes_kept);
    run_guarded("STM32WB0 OTP area", check_wb0_otp);
    run_guarded("Ctrl+C during a write", check_stop_write);
    run_guarded("Ctrl+C during a mass erase", check_stop_mass_erase);
    run_guarded("Ctrl+C before an erase", check_stop_before_erase);

    const char *files[] = {"sram.bin", "fl.bin", "end.bin", "img.bin", "rd.bin", "gap.hex",
                           "tail.hex", "tail.bin", "pg0.bin", "ob_gap.hex", "ob.hex", "ob_tail.hex",
                           "ob_tail.bin", "ob_byte1.hex", "ob_short.bin", "ob_byte1.bin", "chk.bin",
                           "chk_bad.bin", "chk_end.bin", "fs.bin", "ob_rd.bin", "msg.hex", "msg.bin",
                           "sram_img.bin", "ob_g4.bin", "stop.bin", "range.hex", "start.bin"};

    for(uint32_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) { remove(tmp_path(files[i])); }

    rmdir(tmp_dir);

    return (test_result("test-st-flash", stdout));
}
