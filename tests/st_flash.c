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
 *    are rejected before any option byte is written
 *  - FLASH_OPTR of STM32C0, L5, U0, U3 and U5: the option control register
 *    and the option byte word are written with the requested value before the
 *    programming is started, and read back as written (round trip); st-flash
 *    --area=optcr writes the requested value on STM32L5, U3 and U5
 * Whether the core halts after a reset while DHCSR.C_HALT is set is not
 * modelled as a fact: the reset checks run with both behaviours.
 */


/* === Private Includes === */

#include <dirent.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_error.h>
#include <calculate.h>
#include <chipid.h>
#include <common_flash.h>
#include <flash_loader.h>
#include <logging.h>
#include <map_file.h>
#include <option_bytes.h>
#include <usb.h>

#include "stlink_error_internal.h"


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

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
#define ERASED      0xa5U         // SRAM content before a test

#define GUARD_SECONDS 30          // a check that takes longer is taken as an endless loop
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
    uint32_t reg_write_addr[MAX_REG_WRITES]; ///< writes outside of the emulated memory (registers): address
    uint32_t reg_write_val[MAX_REG_WRITES];  ///< and value
    uint32_t n_reg_writes;         ///< number of these writes
    uint32_t reg_read_addr[MAX_REG_READS];   ///< registers that read as reg_read_val instead of 0
    uint32_t reg_read_val[MAX_REG_READS];
    uint32_t n_reg_reads;          ///< number of entries in reg_read_addr
    uint32_t loader_target;        ///< r1 of the last loader run
    uint32_t loader_count;         ///< r2 of the last loader run
};


/** How a device family programs the option bytes (see stlink_write_option_bytes()) */
enum ob_layout {
    OB_ONE_WORD,     ///< one 32 bit value from option_base into the option register (value_reg)
    OB_WORD_AT_ADDR, ///< one 32 bit word at a word aligned address (STM32F7)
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
    uint32_t offset;          ///< OB_WORDS, OB_WORD_AT_ADDR: an offset that is programmed, 0 for none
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

static int32_t failures = 0;
static struct mock_target mt;
static stlink_backend_t mock_backend;
static char tmp_dir[64];
static uint32_t ob_index;    // family checked by check_option_family()
static const struct ob_family *open_family; // family of __wrap_stlink_open_usb(), NULL for the STM32L45x

static const struct ob_family ob_families[] = {
    {"C0", STM32_FLASH_TYPE_C0, STM32_CHIPID_C031xx, 0x1fff7800, 0x80, OB_ONE_WORD,
     STM32_FLASH_C0_OPTR, 0xffffffff, 0, 0, 0},
    {"F0/F1/F3", STM32_FLASH_TYPE_F0_F1_F3, STM32_CHIPID_F1_MD, 0x1ffff800, 0x10, OB_F0,
     0, 0, 0, FLASH_CR, 1U << FLASH_CR_OPTWRE},
    {"F2/F4", STM32_FLASH_TYPE_F2_F4, STM32_CHIPID_F4, 0x40023c14, 0x4, OB_ONE_WORD,
     STM32_FLASH_F4_OPTCR, 0xfffffffc, 0, 0, 0},
    {"F7", STM32_FLASH_TYPE_F7, STM32_CHIPID_F7, 0x1fff0000, 0x20, OB_WORD_AT_ADDR, 0, 0, 8, 0, 0},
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
  */
static void mock_reset(void) {
    mt.reset_st = true;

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
  *         STM32U3 voltage range (range 1 ready) and the emulated memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  data Receives the value
  * @retval 0
  */
static int32_t mock_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    uint8_t *p = mock_map(addr, 4);

    (void) sl;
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
    } else if(addr == STM32U3_PWR_VOSR) { // STM32U3: voltage range 1 set and ready
        *data = (1u << STM32U3_PWR_VOSR_R1EN) | (1u << STM32U3_PWR_VOSR_BOOSTEN) | (1u << STM32U3_PWR_VOSR_R1RDY) |
                (1u << STM32U3_PWR_VOSR_BOOSTRDY);
    } else if(p != NULL) {
        memcpy(data, p, 4);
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
  */
static int32_t mock_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    uint8_t *p = mock_map(addr, 4);

    (void) sl;

    if(mt.opt_reg != 0 && addr == mt.opt_reg) { mt.opt_reg_val = data; }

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
    } else if(addr == REG_L4_CR) {
        mt.l4_cr_writes++;
        mt.optstrt_writes += (data & L4_OPTSTRT) ? 1 : 0;
    } else if(addr == REG_L4_OPTR) {
        mt.optr_writes++;
        mt.optr = data;
    } else if(p != NULL) {
        memcpy(p, &data, 4);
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
  * @retval 0 on success, -1 for an unmapped range
  */
static int32_t mock_write_mem(stlink_t *sl, uint32_t addr, uint16_t len) {
    uint8_t *p = mock_map(addr, len);

    if(p == NULL) { return (-1); }

    memcpy(p, sl->q_buf, len);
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
  */
static int32_t mock_write_reg(stlink_t *sl, uint32_t val, int32_t idx) {
    if(idx == mt.fail_write_reg) {
        stlink_set_error(sl, STLINK_ERR_TRANSPORT);
        return (-1);
    }

    if(idx >= 0 && idx < 21) { mt.regs[idx] = val; }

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
}

/**
  * @brief  Private Helper Function
  *         Log handler: keeps the output quiet.
  * @param  user    Not used
  * @param  level   Not used
  * @param  tag     Not used
  * @param  message Not used
  * @retval None
  */
static void log_handler(void *user, int32_t level, const char *tag, const char *message) {
    (void) user;
    (void) level;
    (void) tag;
    (void) message;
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
  *         Write option bytes that have to be rejected: nothing is written.
  * @param  f    The family
  * @param  addr Address of the first option byte
  * @param  len  Number of bytes
  * @param  size Size of the buffer of the caller, allocated with exactly this size
  * @param  line Line of the caller for the output
  * @retval None
  */
static void check_ob_rejected(const struct ob_family *f, uint32_t addr, uint32_t len, uint32_t size, int32_t line) {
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
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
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
    CHECK(stlink_write_option_bytes(sl, addr, (uint8_t *) words, len) == 0);

    switch(f->layout) {
    case OB_ONE_WORD:
        CHECK(find_reg_write(f->value_reg, &val) && (val & f->value_mask) == (words[0] & f->value_mask));
        break;
    case OB_WORD_AT_ADDR:
        CHECK(find_reg_write(addr, &val) && val == words[0]);
        break;
    case OB_WORDS:
        for(uint32_t i = 0; i < len / 4; i++) {
            // STM32H7 skips the registers that hold no option bytes
            if(f->type == STM32_FLASH_TYPE_H7 && addr + 4 * i == f->base + 4) { continue; }

            CHECK(find_reg_write(addr + 4 * i, &val) && val == words[i]);
        }
        break;
    case OB_F0:
        CHECK(mt.loader_runs == 1 && mt.loader_target == addr && mt.loader_count == len);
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
    if(f->layout == OB_F0) {
        check_ob_written(f, base, 16);
        check_ob_written(f, base, 12);
    } else {
        check_ob_written(f, base, 4);
    }

    if(f->layout == OB_ONE_WORD && f->size >= 8) {
        check_ob_written(f, base, 8);  // documented: only the first word is written
    }

    if((f->layout == OB_WORDS || f->layout == OB_WORD_AT_ADDR) && f->offset != 0) {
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
  * @brief  Run all tests.
  * @retval 0 if all checks passed, 1 otherwise
  */
int main(void) {
    snprintf(tmp_dir, sizeof(tmp_dir), "/tmp/test-st-flash-XXXXXX");

    if(mkdtemp(tmp_dir) == NULL) {
        perror("mkdtemp");
        return (1);
    }

    stlink_log_set_handler(log_handler, NULL);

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
    mock_backend.step = mock_ok;
    mock_backend.current_mode = mock_current_mode;
    mock_backend.force_debug = mock_force_debug;

    run_guarded("st-flash read", check_read);
    run_guarded("st-flash erase", check_erase);
    run_guarded("core state", check_core_state);
    run_guarded("OTP from Intel HEX", check_otp_ihex);
    run_guarded("option bytes from Intel HEX", check_option_ihex);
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

    run_guarded("option register FLASH_OPTR", check_option_register);

    const char *files[] = {"sram.bin", "fl.bin", "end.bin", "img.bin", "rd.bin", "gap.hex",
                           "tail.hex", "tail.bin", "pg0.bin", "ob_gap.hex", "ob.hex", "ob_tail.hex",
                           "ob_tail.bin", "ob_byte1.hex", "ob_short.bin", "ob_byte1.bin", "chk.bin",
                           "chk_bad.bin", "chk_end.bin"};

    for(uint32_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) { remove(tmp_path(files[i])); }

    rmdir(tmp_dir);

    if(failures != 0) {
        fprintf(stderr, "test-st-flash: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-st-flash: all checks passed\n");
    return (0);
}
