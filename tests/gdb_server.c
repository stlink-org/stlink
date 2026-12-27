/**
  ******************************************************************************
  * @file             gdb_server.c
  * @brief            Hardware-free test of the GDB server of st-util
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-22
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * st-util (src/st-util/gdb-server.c, main() renamed to st_util_main()) runs in a
 * child process against an emulated STM32F1 medium density device; the test is
 * the GDB client and talks to it over TCP. The emulated device is shared memory,
 * so the client sees every access that st-util has made before a reply. The
 * functions of the library that need a real flash controller or reset are
 * replaced by the linker option --wrap (see tests/CMakeLists.txt). Checked are
 *  - framing: a packet with a wrong checksum, a reply that GDB rejects
 *  - queries: qSupported, target description, memory map, unsupported packets
 *  - registers: g, G, p, P with the core, special and FPU registers
 *  - memory: m, M with any address and length, neighbouring bytes, failed access
 *  - breakpoints and watchpoints: Z, z with the comparator registers, no free one
 *  - run control: s, c, interrupt, lost connection, semihosting calls
 *  - vFlashErase, vFlashWrite, vFlashDone: programmed data, every failing step
 *  - monitor commands, R, k, vKill
 *  - Cortex-M7: caches are cleaned before the core runs if memory was written
 *  - end of a connection with and without --multi, exit codes
 *  - SIGINT and SIGTERM while waiting for GDB, running the core and resuming it after disconnect
 *  - SIGTERM during flash programming, SIGINT during a semihosting read from stdin
 *  - GDB closes the connection before st-util sends and repeats a reply (SIGPIPE is ignored)
 *  - --bind: only 127.0.0.1 without it, an invalid address
 *  - malformed packets: error reply, no access to the target
 */


/* === Private Includes === */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <stlink.h>
#include <stm32_register.h>
#include <common_flash.h>
#include <flash_loader.h>
#include <logging.h>
#include <read_write.h>

#include "semihosting.h"
#include "test_util.h"


/* === Private Defines === */

#define FL_BASE    0x08000000U  // emulated flash, larger than the 64 KiB of one USB transfer
#define FL_SIZE    0x20000U
#define FL_PGSZ    0x400U
#define SR_BASE    0x20000000U  // emulated SRAM
#define SR_SIZE    0x5000U
#define BKPT_ADDR  0x08000100U  // two instructions BKPT 0xAB (semihosting call), one in each halfword
#define STOP_ADDR  0x08000200U  // no BKPT instruction

#define COMP_NUM   6            // breakpoint comparators of the Cortex-M3
#define WATCH_NUM  4            // watchpoint comparators
#define POLLS      2            // reads of the core state until the running core halts
#define SECONDS    20           // limit of one reply and of one run of st-util

// Functions of the emulated device that fail, see mock_device::fail
#define FAIL_OPEN  (1U << 0)
#define FAIL_RESET (1U << 1)
#define FAIL_HALT  (1U << 2)
#define FAIL_RUN   (1U << 3)
#define FAIL_STEP  (1U << 4)
#define FAIL_REGS  (1U << 5)
#define FAIL_ERASE (1U << 6)
#define FAIL_START (1U << 7)
#define FAIL_WRITE (1U << 8)
#define FAIL_PORT  (1U << 9) // the TCP port of st-util is in use

/** Send a packet and compare the reply of st-util */
#define REPLY(packet, expected) check_reply(__LINE__, packet, expected)


/* === Private Structures === */

/** The emulated device and the calls st-util has made, shared by both processes */
struct mock_device {
    uint8_t flash[FL_SIZE];
    uint8_t sram[SR_SIZE];
    struct stlink_reg regs;
    uint32_t written_reg;      // DCRSR index and value of the last write of a special or FPU register
    uint32_t written_value;
    uint32_t fp_ctrl;          // read values: breakpoint unit, core and caches
    uint32_t cpuid;
    uint32_t ctr;
    uint32_t fp_comp[COMP_NUM];
    uint32_t dwt[WATCH_NUM][3]; // DWT_COMP, DWT_MASK, DWT_FUNCTION
    uint32_t fp_enable;        // last value written to FP_CTRL and to DEMCR
    uint32_t demcr;
    uint32_t chip_id;
    uint32_t fail;             // FAIL_...
    uint32_t stops[2];         // addresses at which the running core halts, one after another
    uint32_t n_stops;
    bool interrupt_read;       // send SIGINT while fetching the arguments of SYS_READ
    uint32_t polls;
    uint32_t run_pc;           // program counter when the core was started
    bool running;
    bool in_run;               // inside mock_run()
    uint32_t run_delay;        // time in mock_run() in microseconds
    uint32_t write_delay;      // time in stlink_flashloader_write() in microseconds
    uint32_t n_overlap;        // calls to mock_run() while another call is in progress
    bool programming;          // between stlink_flashloader_start() and stlink_flashloader_stop()
    // numbers of calls
    uint32_t n_open, n_close, n_connect, n_halt, n_run, n_step, n_reset, n_hard_reset, n_access;
    uint32_t n_erase, n_start, n_write, n_stop, n_bad_write;
    uint32_t n_lar, n_dccsw, n_iciallu;
};


/* === Variables === */

static struct mock_device *dev;
static stlink_backend_t mock_backend;
static pid_t server;     // process of st-util
static int gdb;          // socket of the client
static uint16_t port;    // TCP port of st-util
static int reserved;     // socket that keeps the port from other processes until st-util has ended
static int input_fd = -1; // write end of the pipe to the stdin of st-util (--semihosting), -1 otherwise
static char reply[2 * FL_SIZE + 16];


/* === Functions === */

/* --- Prototypes: functions replaced by --wrap, main() of st-util --- */

stlink_t *__wrap_stlink_open_usb(enum ugly_loglevel verbose, enum connect_type connect,
                                 char serial[STLINK_SERIAL_BUFFER_SIZE], int32_t freq);
int32_t __wrap_stlink_target_connect(stlink_t *sl, enum connect_type connect);
int32_t __wrap_stlink_reset(stlink_t *sl, enum reset_type type);
int32_t __wrap_stlink_erase_flash_page(stlink_t *sl, stm32_addr_t flashaddr);
int32_t __wrap_stlink_flashloader_start(stlink_t *sl, flash_loader_t *fl);
int32_t __wrap_stlink_flashloader_write(stlink_t *sl, flash_loader_t *fl, stm32_addr_t addr, uint8_t *base,
                                        uint32_t len);
int32_t __wrap_stlink_flashloader_stop(stlink_t *sl, flash_loader_t *fl);
int32_t st_util_main(int32_t argc, char **argv);

/* --- Emulated device --- */

/**
  * @brief  Private Helper Function
  *         Count a call and tell whether it is one that has to fail.
  * @param  count Counter of the call
  * @param  what  FAIL_... of the call
  * @retval 0, or -1 if the call fails
  */
static int32_t called(uint32_t *count, uint32_t what) {
    (*count)++;
    return ((dev->fail & what) ? -1 : 0);
}

/**
  * @brief  Private Helper Function
  *         Map a target address to the emulated memory.
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval Pointer to the bytes, NULL if the range is not inside one memory
  */
static uint8_t *mock_map(uint32_t addr, uint32_t len) {
    const uint64_t end = (uint64_t) addr + len;

    if(addr >= FL_BASE && end <= FL_BASE + FL_SIZE) { return (&dev->flash[addr - FL_BASE]); }
    if(addr >= SR_BASE && end <= SR_BASE + SR_SIZE) { return (&dev->sram[addr - SR_BASE]); }
    return (NULL);
}

/**
  * @brief  Mock of stlink_backend_t::read_mem32.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval 0 on success, -1 outside of the memories
  */
static int32_t mock_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    const uint8_t *mem = mock_map(addr, len);

    dev->n_access++;

    if(mem == NULL) { return (-1); }

    memcpy(sl->q_buf, mem, len);
    sl->q_len = len;
    if(dev->interrupt_read && addr == SR_BASE) {
        dev->interrupt_read = false;
        raise(SIGINT); // after the check in semihosting_call(), before the host read
    }

    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::write_mem32 and write_mem8.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval 0 on success, -1 outside of the memories
  */
static int32_t mock_write_mem(stlink_t *sl, uint32_t addr, uint16_t len) {
    uint8_t *mem = mock_map(addr, len);

    dev->n_access++;

    if(mem == NULL) { return (-1); }

    memcpy(mem, sl->q_buf, len);
    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::read_debug32: breakpoint unit, core id and caches.
  * @param  sl   Pointer to the stlink context
  * @param  addr Register address
  * @param  data Receives the value, 0 for all other registers
  * @retval 0
  * @note   The cache registers describe a Cortex-M7 with 16 KiB of data cache (4 ways of 128
  *         sets with 32 bytes) and an instruction cache, both enabled.
  */
static int32_t mock_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    (void) sl;
    *data = 0;

    if(addr == STM32_REG_CM3_FP_CTRL) { *data = dev->fp_ctrl; }
    if(addr == STM32_REG_CM3_CPUID) { *data = dev->cpuid; }
    if(addr == STM32_REG_CM7_CTR) { *data = dev->ctr; }
    if(addr == STM32_REG_CM7_CLIDR) { *data = 0x09000003; }
    if(addr == STM32_REG_CM7_CCSIDR) { *data = (127U << 13) | (3U << 3) | 1U; }
    if(addr == STM32_REG_CM7_CCR) { *data = STM32_REG_CM7_CCR_DC | STM32_REG_CM7_CCR_IC; }

    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::write_debug32: comparators and cache maintenance.
  * @param  sl   Pointer to the stlink context
  * @param  addr Register address
  * @param  data Value
  * @retval 0
  */
static int32_t mock_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    (void) sl;

    for(uint32_t i = 0; i < COMP_NUM; i++) {
        if(addr == STM32_REG_CM3_FP_COMPn(i)) { dev->fp_comp[i] = data; }
    }

    for(uint32_t i = 0; i < WATCH_NUM; i++) {
        if(addr == STM32_REG_CM3_DWT_COMPn(i)) { dev->dwt[i][0] = data; }
        if(addr == STM32_REG_CM3_DWT_MASKn(i)) { dev->dwt[i][1] = data; }
        if(addr == STM32_REG_CM3_DWT_FUNn(i)) { dev->dwt[i][2] = data; }
    }

    if(addr == STM32_REG_CM3_FP_CTRL) { dev->fp_enable = data; }
    if(addr == STM32_REG_CM3_DEMCR) { dev->demcr = data; }
    if(addr == STM32_REG_CM7_FP_LAR && data == STM32_REG_CM7_FP_LAR_KEY) { dev->n_lar++; }
    if(addr == STM32_REG_CM7_DCCSW) { dev->n_dccsw++; }
    if(addr == STM32_REG_CM7_ICIALLU) { dev->n_iciallu++; }

    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::read_all_regs.
  * @param  sl   Pointer to the stlink context
  * @param  regp Receives the registers
  * @retval 0 on success, -1 with FAIL_REGS
  */
static int32_t mock_read_all_regs(stlink_t *sl, struct stlink_reg *regp) {
    (void) sl;

    if(dev->fail & FAIL_REGS) { return (-1); }

    *regp = dev->regs;
    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::read_reg and read_unsupported_reg.
  * @param  sl    Pointer to the stlink context
  * @param  r_idx Register index, not used: all registers are returned
  * @param  regp  Receives the registers
  * @retval 0 on success, -1 with FAIL_REGS
  */
static int32_t mock_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    (void) r_idx;
    return (mock_read_all_regs(sl, regp));
}

/**
  * @brief  Mock of stlink_backend_t::write_reg.
  * @param  sl    Pointer to the stlink context
  * @param  value Value
  * @param  idx   Register index: 0 to 15, 16 (xPSR), 17 (MSP) or 18 (PSP)
  * @retval 0 on success, -1 with FAIL_REGS
  */
static int32_t mock_write_reg(stlink_t *sl, uint32_t value, int32_t idx) {
    (void) sl;

    if(dev->fail & FAIL_REGS) { return (-1); }

    if(idx < 16) { dev->regs.r[idx] = value; }
    if(idx == 16) { dev->regs.xpsr = value; }
    if(idx == 17) { dev->regs.main_sp = value; }
    if(idx == 18) { dev->regs.process_sp = value; }

    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::write_unsupported_reg: stores index and value.
  * @param  sl    Pointer to the stlink context
  * @param  value Value
  * @param  idx   Register index of the backend
  * @param  regp  Not used
  * @retval 0 on success, -1 with FAIL_REGS
  */
static int32_t mock_write_unsupported_reg(stlink_t *sl, uint32_t value, int32_t idx, struct stlink_reg *regp) {
    (void) sl;
    (void) regp;
    dev->written_reg = (uint32_t) idx;
    dev->written_value = value;
    return ((dev->fail & FAIL_REGS) ? -1 : 0);
}

/**
  * @brief  Mock of stlink_backend_t::run.
  * @param  sl   Pointer to the stlink context
  * @param  type Not used
  * @retval 0 on success, -1 with FAIL_RUN
  */
static int32_t mock_run(stlink_t *sl, enum run_type type) {
    (void) sl;
    (void) type;
    dev->running = true;
    dev->run_pc = dev->regs.r[15];
    dev->polls = 0;

    if(dev->in_run) { dev->n_overlap++; }

    dev->in_run = true;

    if(dev->run_delay) { usleep(dev->run_delay); }

    dev->in_run = false;

    return (called(&dev->n_run, FAIL_RUN));
}

/**
  * @brief  Mock of stlink_backend_t::status.
  * @param  sl Pointer to the stlink context
  * @retval 0
  * @note   The running core halts at the next address of mock_device::stops after POLLS calls;
  *         without a further address it runs until it is halted.
  */
static int32_t mock_status(stlink_t *sl) {
    if(dev->running && dev->n_stops > 0 && ++dev->polls >= POLLS) {
        dev->regs.r[15] = dev->stops[0];
        dev->stops[0] = dev->stops[1];
        dev->n_stops--;
        dev->running = false;
    }

    sl->core_stat = dev->running ? TARGET_RUNNING : TARGET_HALTED;
    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::step.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 with FAIL_STEP
  */
static int32_t mock_step(stlink_t *sl) {
    (void) sl;
    return (called(&dev->n_step, FAIL_STEP));
}

/**
  * @brief  Mock of stlink_backend_t::force_debug.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, -1 with FAIL_HALT
  */
static int32_t mock_force_debug(stlink_t *sl) {
    (void) sl;
    dev->running = false;
    return (called(&dev->n_halt, FAIL_HALT));
}

/**
  * @brief  Mock of stlink_backend_t::current_mode.
  * @param  sl Pointer to the stlink context
  * @retval STLINK_DEV_DEBUG_MODE
  */
static int32_t mock_current_mode(stlink_t *sl) {
    (void) sl;
    return (STLINK_DEV_DEBUG_MODE);
}

/**
  * @brief  Mock of stlink_backend_t::exit_debug_mode.
  * @param  sl Pointer to the stlink context
  * @retval 0
  */
static int32_t mock_exit_debug_mode(stlink_t *sl) {
    (void) sl;
    return (0);
}

/**
  * @brief  Mock of stlink_backend_t::close.
  * @param  sl Pointer to the stlink context
  * @retval None
  */
static void mock_close(stlink_t *sl) {
    (void) sl;
    dev->n_close++;
}

/**
  * @brief  Replaces stlink_open_usb(): opens the emulated device.
  * @param  verbose Not used
  * @param  connect Not used
  * @param  serial  Not used
  * @param  freq    Not used
  * @retval Handle of the device, NULL with FAIL_OPEN
  */
stlink_t *__wrap_stlink_open_usb(enum ugly_loglevel verbose, enum connect_type connect,
                                 char serial[STLINK_SERIAL_BUFFER_SIZE], int32_t freq) {
    stlink_t *sl;

    (void) verbose;
    (void) connect;
    (void) serial;
    (void) freq;

    if(dev->fail & FAIL_OPEN) { return (NULL); }

    sl = calloc(1, sizeof(stlink_t));

    if(sl == NULL) { return (NULL); }

    sl->backend = &mock_backend;
    sl->chip_id = dev->chip_id;
    sl->core_id = 0x1ba01477;
    sl->flash_type = STM32_FLASH_TYPE_F0_F1_F3;
    sl->flash_base = FL_BASE;
    sl->flash_size = FL_SIZE;
    sl->flash_pgsz = FL_PGSZ;
    sl->sram_base = SR_BASE;
    sl->sram_size = SR_SIZE;
    sl->sys_base = 0x1ffff000;
    sl->sys_size = 0x800;
    dev->n_open++;
    return (sl);
}

/**
  * @brief  Replaces stlink_target_connect(): counts the calls.
  * @param  sl      Not used
  * @param  connect Not used
  * @retval 0
  */
int32_t __wrap_stlink_target_connect(stlink_t *sl, enum connect_type connect) {
    (void) sl;
    (void) connect;
    dev->n_connect++;
    return (0);
}

/**
  * @brief  Replaces stlink_reset(): counts the resets.
  * @param  sl   Not used
  * @param  type Kind of reset
  * @retval 0 on success, -1 with FAIL_RESET
  */
int32_t __wrap_stlink_reset(stlink_t *sl, enum reset_type type) {
    (void) sl;
    return (called(type == RESET_HARD ? &dev->n_hard_reset : &dev->n_reset, FAIL_RESET));
}

/**
  * @brief  Replaces stlink_erase_flash_page(): erases a page of the emulated flash.
  * @param  sl        Not used
  * @param  flashaddr Address of the page
  * @retval 0 on success, -1 with FAIL_ERASE or outside of the flash
  */
int32_t __wrap_stlink_erase_flash_page(stlink_t *sl, stm32_addr_t flashaddr) {
    uint8_t *page = mock_map(flashaddr, FL_PGSZ);

    (void) sl;

    if(called(&dev->n_erase, FAIL_ERASE) || page == NULL) { return (-1); }

    memset(page, 0xff, FL_PGSZ);
    return (0);
}

/**
  * @brief  Replaces stlink_flashloader_start().
  * @param  sl Not used
  * @param  fl Not used
  * @retval 0 on success, -1 with FAIL_START
  */
int32_t __wrap_stlink_flashloader_start(stlink_t *sl, flash_loader_t *fl) {
    (void) sl;
    (void) fl;
    dev->programming = true;
    return (called(&dev->n_start, FAIL_START));
}

/**
  * @brief  Replaces stlink_flashloader_write(): programs the emulated flash.
  * @param  sl   Not used
  * @param  fl   Not used
  * @param  addr Address in the flash
  * @param  base Data
  * @param  len  Number of bytes
  * @retval 0 on success, -1 with FAIL_WRITE
  * @note   Programming without stlink_flashloader_start() or of bytes that are not erased is
  *         counted in mock_device::n_bad_write.
  */
int32_t __wrap_stlink_flashloader_write(stlink_t *sl, flash_loader_t *fl, stm32_addr_t addr, uint8_t *base,
                                        uint32_t len) {
    uint8_t *mem = mock_map(addr, len);

    (void) sl;
    (void) fl;

    if(called(&dev->n_write, FAIL_WRITE)) { return (-1); }
    if(dev->write_delay) { usleep(dev->write_delay); }

    if(mem == NULL || !dev->programming) {
        dev->n_bad_write++;
        return (0);
    }

    for(uint32_t i = 0; i < len; i++) {
        if(mem[i] != 0xff) { dev->n_bad_write++; }

        mem[i] = base[i];
    }

    return (0);
}

/**
  * @brief  Replaces stlink_flashloader_stop().
  * @param  sl Not used
  * @param  fl Not used
  * @retval 0
  */
int32_t __wrap_stlink_flashloader_stop(stlink_t *sl, flash_loader_t *fl) {
    (void) sl;
    (void) fl;
    dev->programming = false;
    dev->n_stop++;
    return (0);
}

/* --- GDB client --- */

/**
  * @brief  Private Helper Function
  *         Set the emulated device to its initial state.
  * @retval None
  */
static void reset_device(void) {
    memset(dev, 0, sizeof(*dev));
    dev->chip_id = STM32_CHIPID_F1_MD;
    dev->cpuid = 0x411fc231;             // Cortex-M3
    dev->fp_ctrl = (COMP_NUM << 4) | 1U; // breakpoint unit version 1
    dev->running = true;

    for(uint32_t i = 0; i < FL_SIZE; i++) { dev->flash[i] = (uint8_t) (i * 7 + (i >> 8)); }
    for(uint32_t i = 0; i < SR_SIZE; i++) { dev->sram[i] = (uint8_t) (i * 13 + (i >> 8)); }
    for(uint32_t i = 0; i < 16; i++) { dev->regs.r[i] = 0x12345600U + i; }
    for(uint32_t i = 0; i < 32; i++) { dev->regs.s[i] = 0x3f800000U + i; }

    dev->regs.xpsr = 0x01000003;
    dev->regs.main_sp = 0x20004ff0;
    dev->regs.process_sp = 0x20004f00;
    dev->regs.control = 0x02;
    dev->regs.faultmask = 0x01;
    dev->regs.basepri = 0x80;
    dev->regs.primask = 0x01;
    dev->regs.fpscr = 0x03c00010;
    memcpy(&dev->flash[BKPT_ADDR - FL_BASE], "\xab\xbe\xab\xbe", 4);
}

/**
  * @brief  Private Helper Function
  *         Connect to st-util.
  * @retval None
  * @note   st-util may not listen yet, so the connection is tried again for up to SECONDS.
  */
static void connect_gdb(void) {
    const struct timeval timeout = { .tv_sec = SECONDS };
    const int nodelay = 1; // send each packet at once, like GDB
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(port),
                                .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };

    for(uint32_t i = 0; i < SECONDS * 100; i++) {
        gdb = socket(AF_INET, SOCK_STREAM, 0);
        setsockopt(gdb, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(gdb, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

        if(connect(gdb, (struct sockaddr *) &addr, sizeof(addr)) == 0) { return; }

        close(gdb);
        usleep(10000);
    }

    gdb = -1;
    CHECK(!"no connection to st-util");
}

/**
  * @brief  Private Helper Function
  *         Start st-util in a child process on a free TCP port.
  * @param  option Command line option of st-util, NULL for none
  * @retval None
  * @note   The child process ends after SECONDS at the latest (SIGALRM).
  */
static void start_server(const char *option) {
    struct sockaddr_in addr = { .sin_family = AF_INET };
    socklen_t len = sizeof(addr);
    char port_str[8];
    int input[2];
    const bool semihosting = option && !strcmp(option, "--semihosting");
    const int reuse = !(dev->fail & FAIL_PORT); // st-util sets SO_REUSEADDR as well: it can use the port, too

    reserved = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(setsockopt(reserved, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == 0 &&
          bind(reserved, (struct sockaddr *) &addr, sizeof(addr)) == 0 &&
          getsockname(reserved, (struct sockaddr *) &addr, &len) == 0);
    port = ntohs(addr.sin_port);

    snprintf(port_str, sizeof(port_str), "%u", port);
    if(semihosting && pipe(input) < 0) {
        perror("pipe");
        exit(EXIT_FAILURE);
    }

    fflush(stdout);
    fflush(stderr);
    server = fork();

    if(server < 0) {
        perror("fork");
        exit(EXIT_FAILURE);
    }

    if(server == 0) {
        char *argv[] = { "st-util", "-p", port_str, (char *) option, NULL };

        alarm(SECONDS);
        signal(SIGPIPE, SIG_DFL); // may be ignored by the parent process: st-util has to ignore it itself
        if(semihosting) {
            close(input[1]);
            if(dup2(input[0], STDIN_FILENO) < 0) { exit(99); }
            if(input[0] != STDIN_FILENO) { close(input[0]); }
        }

        exit(freopen("/dev/null", "w", stdout) != NULL ? st_util_main(option != NULL ? 4 : 3, argv) : 99);
    }

    if(semihosting) {
        close(input[0]);
        input_fd = input[1];
    }
}

/**
  * @brief  Private Helper Function
  *         Wait for the end of st-util and check its exit code and that it closed the ST-LINK.
  * @param  line      Line of the check
  * @param  exit_code Expected exit code
  * @retval None
  */
static void check_exit(int32_t line, int32_t exit_code) {
    int status = 0;

    waitpid(server, &status, 0);
    close(reserved);
    if(input_fd >= 0) {
        close(input_fd);
        input_fd = -1;
    }

    if(!WIFEXITED(status) || WEXITSTATUS(status) != exit_code || dev->n_open != dev->n_close) {
        fprintf(stderr, "FAILED line %d: st-util ended with status 0x%x, opened %u, closed %u\n",
                (int) line, (unsigned) status, dev->n_open, dev->n_close);
        failures++;
    }
}

/**
  * @brief  Private Helper Function
  *         Send a packet to st-util and wait for the acknowledgement.
  * @param  data     Data of the packet
  * @param  len      Number of bytes
  * @param  checksum Added to the checksum, 0 for a valid packet
  * @retval '+' or '-', the acknowledgement; 0 if the connection is lost
  */
static char send_packet(const char *data, size_t len, uint8_t checksum) {
    char end[4], ack = 0;

    for(size_t i = 0; i < len; i++) { checksum += (uint8_t) data[i]; }

    snprintf(end, sizeof(end), "#%02x", checksum);

    if(send(gdb, "$", 1, MSG_NOSIGNAL | MSG_MORE) != 1 ||
       (len > 0 && send(gdb, data, len, MSG_NOSIGNAL | MSG_MORE) != (ssize_t) len) ||
       send(gdb, end, 3, MSG_NOSIGNAL) != 3 || recv(gdb, &ack, 1, 0) != 1) { return (0); }

    return (ack);
}

/**
  * @brief  Private Helper Function
  *         Receive a reply of st-util.
  * @param  ack Acknowledgement to send: '+', or '-' to get the reply once more
  * @retval The reply (NUL terminated), NULL if the connection is lost or the checksum is wrong
  */
static const char *receive_reply(char ack) {
    size_t len = 0;
    uint8_t checksum = 0;
    char *end = NULL;

    while (end == NULL || reply + len < end + 3) {
        ssize_t n = recv(gdb, reply + len, sizeof(reply) - 1 - len, 0);

        if(n <= 0) { return (NULL); }

        if(end == NULL) { end = memchr(reply + len, '#', (size_t) n); }

        len += (size_t) n;
    }

    for(const char *c = reply + 1; c < end; c++) { checksum += (uint8_t) *c; }

    end[3] = '\0';

    if(reply[0] != '$' || strtoul(end + 1, NULL, 16) != checksum || send(gdb, &ack, 1, MSG_NOSIGNAL) != 1) {
        return (NULL);
    }

    *end = '\0';
    return (reply + 1);
}

/**
  * @brief  Private Helper Function
  *         Compare the reply to a packet with the expected one.
  * @param  line     Line of the check
  * @param  packet   Data of the packet, no NUL characters
  * @param  expected Expected reply
  * @retval None
  */
static void check_reply(int32_t line, const char *packet, const char *expected) {
    const char *r = send_packet(packet, strlen(packet), 0) == '+' ? receive_reply('+') : NULL;

    if(r == NULL || strcmp(r, expected) != 0) {
        fprintf(stderr, "FAILED line %d: reply to '%.40s' is '%.80s', expected '%.80s'\n",
                (int) line, packet, r == NULL ? "(connection lost)" : r, expected);
        failures++;
    }
}

/**
  * @brief  Private Helper Function
  *         Start a session: the initial device, st-util and a connection.
  * @param  option Command line option of st-util, NULL for none
  * @retval None
  * @note   After the first reply st-util has finished its accesses for the new connection: the
  *         core is halted, the breakpoint unit (KEY, ENABLE) and the watchpoint unit are enabled.
  */
static void start_session(const char *option) {
    reset_device();
    start_server(option);
    connect_gdb();
    REPLY("?", "S05");
    CHECK(!dev->running && dev->fp_enable == 3 && (dev->demcr & STM32_REG_CM3_DEMCR_TRCENA));
}

/**
  * @brief  Private Helper Function
  *         End a session: close the connection; st-util lets the core run and ends with exit code 0.
  * @param  line Line of the check
  * @retval None
  */
static void end_session(int32_t line) {
    close(gdb);
    check_exit(line, 0);
    CHECK(dev->running);
}

/**
  * @brief  Private Helper Function
  *         Check that malformed packets get the reply E00 and do not access the target.
  * @param  packets The packets
  * @param  count   Number of packets
  * @retval None
  */
static void check_malformed(const char *const packets[], size_t count) {
    static struct mock_device before;

    before = *dev;

    for(size_t i = 0; i < count; i++) { REPLY(packets[i], "E00"); }

    CHECK(memcmp(&before, dev, sizeof(before)) == 0);
}

/**
  * @brief  Private Helper Function
  *         Send a monitor command (qRcmd) and compare the reply.
  * @param  line     Line of the check
  * @param  command  The command
  * @param  expected Expected reply
  * @retval None
  */
static void check_monitor(int32_t line, const char *command, const char *expected) {
    char packet[128] = "qRcmd,";

    for(size_t i = 0; command[i] != '\0'; i++) {
        snprintf(packet + 6 + 2 * i, sizeof(packet) - 6 - 2 * i, "%02x", (uint8_t) command[i]);
    }

    check_reply(line, packet, expected);
}

/**
  * @brief  Private Helper Function
  *         Let the core run ('c') to a BKPT instruction and STOP_ADDR and check where st-util
  *         reports the halt.
  * @param  line     Line of the check
  * @param  bkpt     Address of the BKPT instruction
  * @param  semihost The BKPT instruction is a semihosting call: st-util runs it and the core goes on
  * @retval None
  */
static void check_continue(int32_t line, uint32_t bkpt, bool semihost) {
    const uint32_t runs = dev->n_run;

    dev->stops[0] = bkpt;
    dev->stops[1] = STOP_ADDR;
    dev->regs.r[0] = 0x13; // SYS_ERRNO
    dev->n_stops = 2;
    check_reply(line, "c", "S05");

    // the core is started again behind the instruction
    if(dev->n_run - runs != (semihost ? 2 : 1) || dev->regs.r[15] != (semihost ? STOP_ADDR : bkpt) ||
       (semihost && dev->run_pc != bkpt + 2) ||
       dev->regs.r[0] != (semihost ? 0 : 0x13)) {
        fprintf(stderr, "FAILED line %d: semihosting call %s\n", (int) line, semihost ? "not run" : "run");
        failures++;
    }

    dev->n_stops = 0;
}

/* --- Checks --- */

/**
  * @brief  Private Helper Function
  *         Read a document with qXfer packets.
  * @param  object "features:read:target.xml" or "memory-map:read:"
  * @param  chunk  Length of each part
  * @param  doc    Receives the document
  * @param  max    Size of @p doc
  * @retval None
  */
static void read_document(const char *object, uint32_t chunk, char *doc, size_t max) {
    size_t len = 0;

    doc[0] = '\0';

    while (len < max) {
        char packet[64];
        const char *r;

        snprintf(packet, sizeof(packet), "qXfer:%s:%x,%x", object, (unsigned) len, chunk);
        r = send_packet(packet, strlen(packet), 0) == '+' ? receive_reply('+') : NULL;

        if(r != NULL && strcmp(r, "l") == 0) { return; } // end of the document

        CHECK(r != NULL && r[0] == 'm' && strlen(r + 1) <= chunk && strpbrk(r + 1, "}") == NULL);

        if(r == NULL || r[0] != 'm') { return; }

        len += (size_t) snprintf(doc + len, max - len, "%s", r + 1);
    }

    CHECK(!"end of the document missing");
}

/**
  * @brief  Private Helper Function
  *         Framing, qSupported, qXfer and packets that are not supported.
  * @retval None
  */
static void check_queries(void) {
    static const char *const malformed[] = {
        "qXfer:", "qXfer:memory-map", "qXfer:memory-map:read", "qXfer:memory-map:read:", "qXfer:memory-map:read::0",
        "qXfer:memory-map:read::0,", "qXfer:memory-map:read::0,10x", "qXfer:memory-map:read::fffff,10",
        "qXfer:features:read:target.xml:100000000,10"
    };
    static const char *const unsupported[] = {
        "", "Hg0", "D", "X20000000,0:", "qC", "qfThreadInfo", "qAttached", "qXfer", "qXfer:auxv:read::0,10",
        "qXfer:memory-map:write::0,10", "vMustReplyEmpty", "vCont?", "Z0,8000100,2", "z0,8000100,2"
    };
    static char doc[16384], doc2[16384];
    struct timespec start, end;

    start_session(NULL);
    REPLY("qSupported:multiprocess+;swbreak+", "PacketSize=3fff;qXfer:memory-map:read+;qXfer:features:read+");

    for(size_t i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]); i++) { REPLY(unsupported[i], ""); }

    check_malformed(malformed, sizeof(malformed) / sizeof(malformed[0]));

    // the target description and the memory map, in parts of different length
    read_document("features:read:target.xml", 0xfff, doc, sizeof(doc));
    read_document("features:read:target.xml", 0x3d, doc2, sizeof(doc2));
    CHECK(strcmp(doc, doc2) == 0);
    CHECK(strncmp(doc, "<?xml", 5) == 0 && strstr(doc, "org.gnu.gdb.arm.m-profile") != NULL);
    CHECK(strlen(doc) > 9 && strcmp(doc + strlen(doc) - 9, "</target>") == 0);
    read_document("memory-map:read:", 0xfff, doc, sizeof(doc));
    CHECK(strncmp(doc, "<?xml", 5) == 0 && strstr(doc, "</memory-map>") != NULL);
    CHECK(strstr(doc, "<memory type=\"ram\" start=\"0x20000000\" length=\"0x5000\"/>") != NULL);
    CHECK(strstr(doc, "<memory type=\"rom\" start=\"0x1ffff000\" length=\"0x800\"/>") != NULL);
    CHECK(strstr(doc, "<memory type=\"flash\" start=\"0x08000000\" length=\"0x20000\">"
                      "    <property name=\"blocksize\">0x400</property>") != NULL);

    // a packet with a wrong checksum is rejected, a rejected reply is sent again
    CHECK(send_packet("vKill", 5, 1) == '-');
    CHECK(send_packet("?", 1, 0) == '+');
    CHECK(receive_reply('-') != NULL && strcmp(reply + 1, "S05") == 0);
    CHECK(receive_reply('+') != NULL && strcmp(reply + 1, "S05") == 0);

    // detached after vKill, attached again after R
    REPLY("vKill;1", "OK");
    REPLY("?", "OK");
    REPLY("R00", "OK");
    REPLY("?", "S05");
    CHECK(dev->n_reset == 1);

    // the replies are sent without delay (TCP_NODELAY): one takes 40 ms or more otherwise
    clock_gettime(CLOCK_MONOTONIC, &start);

    for(uint32_t i = 0; i < 100; i++) { REPLY("?", "S05"); }

    clock_gettime(CLOCK_MONOTONIC, &end);
    CHECK(end.tv_sec - start.tv_sec < 2);
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         g, G, p and P: values, register numbers of the target description, failed access.
  * @retval None
  */
static void check_registers(void) {
    static const struct { const char *read, *value; } regs[] = {
        {"p0", "00563412"}, {"pf", "0f563412"}, {"p19", "03000001"}, {"p1a", "f04f0020"}, {"p1b", "004f0020"},
        {"p1c", "02"}, {"p1d", "01"}, {"p1e", "80"}, {"p1f", "01"}, // 8 bit: control to primask
        {"p20", "0000803f"}, {"p3f", "1f00803f"}, {"p40", "1000c003"}
    };
    static const char *const malformed[] = {
        "p", "p ", "pg", "p0x", "p10", "p18", "p41", "p100000000",
        "P", "P0", "P0=", "P0=1g", "P=1", "P10=00000000", "P41=00000000", "G", "G00", "G0011223344"
    };
    char all[16 * 8 + 2] = "G";

    start_session(NULL);

    for(size_t i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) { REPLY(regs[i].read, regs[i].value); }

    check_malformed(malformed, sizeof(malformed) / sizeof(malformed[0]));

    // single registers
    REPLY("P3=78563412", "OK");
    REPLY("P19=00000001", "OK");
    REPLY("P1a=00400020", "OK");
    REPLY("P1b=00300020", "OK");
    CHECK(dev->regs.r[3] == 0x12345678 && dev->regs.xpsr == 0x01000000);
    CHECK(dev->regs.main_sp == 0x20004000 && dev->regs.process_sp == 0x20003000);
    REPLY("P1c=03", "OK"); // the backend takes the value of an 8 bit register from the bits 31:24
    CHECK(dev->written_reg == 0x1c && dev->written_value == 0x03000000);
    REPLY("P21=0000803f", "OK");
    CHECK(dev->written_reg == 0x41 && dev->written_value == 0x3f800000);

    // all core registers
    for(uint32_t i = 0; i < 16; i++) { snprintf(all + 1 + 8 * i, 9, "%02x00aa55", (unsigned) i); }

    REPLY(all, "OK");
    CHECK(dev->regs.r[0] == 0x55aa0000 && dev->regs.r[15] == 0x55aa000f);
    REPLY("g", all + 1);

    // registers that cannot be written, or read: they are zero
    dev->fail = FAIL_REGS;
    REPLY(all, "E00");
    REPLY("P3=78563412", "E00");
    REPLY("P1a=00400020", "E00");
    REPLY("P21=0000803f", "OK"); // not reported: not every ST-LINK can write the FPU registers
    memset(all + 1, '0', 16 * 8);
    REPLY("g", all + 1);
    REPLY("p0", "00000000");
    REPLY("p1c", "00");
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         m and M: any address and length, neighbouring bytes, memory that is not accessible.
  * @retval None
  */
static void check_memory(void) {
    static const struct { uint32_t addr, len; } ranges[] = {
        {FL_BASE, 16}, {FL_BASE + 1, 7}, {FL_BASE + 3, 2}, {SR_BASE + 5, 3}, {SR_BASE, 0}, {SR_BASE + 3, 1},
        {SR_BASE + SR_SIZE - 4, 4}, {SR_BASE + 1, 0x2000}, {FL_BASE, 0x1fff}, {FL_BASE + 1, FL_SIZE - 1}
    };
    static const char *const denied[] = {
        "m30000000,4", "m30000001,1", "m20004ffc,8", "mfffffffc,8", "m8000000,80000000", "M30000000,4:00112233"
    };
    static const char *const malformed[] = {
        "m", "m20000000", "m20000000,", "m,4", "mg,4", "m20000000,4x", "m120000000,4", "m20000000,100000000",
        "M", "M20000000,4", "M20000000,4:", "M20000000,4:001122", "M20000000,1:0", "M20000000,1:001",
        "M20000000,1:0011", "M20000000:00"
    };
    static char expected[2 * FL_SIZE + 1], packet[2 * SR_SIZE + 32];

    start_session(NULL);

    for(size_t i = 0; i < sizeof(ranges) / sizeof(ranges[0]); i++) {
        const uint8_t *mem = mock_map(ranges[i].addr, ranges[i].len);

        expected[0] = '\0';

        for(uint32_t k = 0; k < ranges[i].len; k++) { snprintf(expected + 2 * k, 3, "%02x", mem[k]); }

        snprintf(packet, sizeof(packet), "m%x,%x", ranges[i].addr, ranges[i].len);
        REPLY(packet, expected);
    }

    for(size_t i = 0; i < sizeof(denied) / sizeof(denied[0]); i++) { REPLY(denied[i], "E00"); }

    check_malformed(malformed, sizeof(malformed) / sizeof(malformed[0]));

    // write with every alignment of start and end, a long range and no data
    for(uint32_t i = 0; i <= 16; i++) {
        const uint32_t start = i % 4 + 4, len = (i < 16) ? i / 4 + 1 : 0x3001;
        const uint8_t before = dev->sram[start - 1], behind = dev->sram[start + len];
        char *digits;
        uint32_t wrong = 0;

        snprintf(packet, sizeof(packet), "M%x,%x:", SR_BASE + start, len);
        digits = packet + strlen(packet);

        for(uint32_t k = 0; k < len; k++) { snprintf(digits + 2 * k, 3, "%02x", (uint8_t) (0xc3 + i + k)); }

        REPLY(packet, "OK");

        for(uint32_t k = 0; k < len; k++) { wrong += (dev->sram[start + k] != (uint8_t) (0xc3 + i + k)); }

        CHECK(wrong == 0 && dev->sram[start - 1] == before && dev->sram[start + len] == behind);
    }

    REPLY("M20000000,0:", "OK");
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         Z and z: comparator registers of both versions of the breakpoint unit and of the watchpoints.
  * @retval None
  */
static void check_breakpoints(void) {
    static const char *const malformed[] = {
        "Z1", "Z1,", "Z1,8000100", "Z1,8000100,", "Z1,8000100,2x", "Z1,8000101,2", "Z1:8000100,2",
        "Z1,20000100,2", "z1,8000100,2;X1,0",
        "Z2,20000000", "Z2,20000000,0", "Z2,20000000,c", "Z2,20000002,4", "Z2,20000000,10000",
        "z2,20000000,4", "z4,g,4"
    };
    char packet[32];

    start_session(NULL);
    check_malformed(malformed, sizeof(malformed) / sizeof(malformed[0]));

    // version 1: bits 31:30 select the lower, the upper or both halfwords of the word
    REPLY("Z1,8000100,2", "OK");
    CHECK(dev->fp_comp[0] == ((1U << 30) | BKPT_ADDR | 1));
    REPLY("Z1,8000102,2;X1,0", "OK");
    CHECK(dev->fp_comp[0] == ((3U << 30) | BKPT_ADDR | 1) && dev->fp_comp[1] == 0);
    REPLY("z1,8000100,2", "OK");
    CHECK(dev->fp_comp[0] == ((2U << 30) | BKPT_ADDR | 1));
    REPLY("z1,8000102,2", "OK");
    CHECK(dev->fp_comp[0] == 0);
    REPLY("z1,8000102,2", "OK"); // already removed

    // all comparators in use, one released
    for(uint32_t i = 0; i <= COMP_NUM; i++) {
        snprintf(packet, sizeof(packet), "Z1,%x,2", BKPT_ADDR + 4 * i);
        REPLY(packet, i < COMP_NUM ? "OK" : "E00");
    }

    REPLY("z1,8000108,2", "OK");
    CHECK(dev->fp_comp[2] == 0);
    REPLY(packet, "OK");
    CHECK(dev->fp_comp[2] == ((1U << 30) | (BKPT_ADDR + 4 * COMP_NUM) | 1));

    // a word keeps its comparator, also with a free one in front of it
    REPLY("R00", "OK");
    REPLY("Z1,8000100,2", "OK");
    REPLY("Z1,8000200,2", "OK");
    REPLY("z1,8000100,2", "OK");
    REPLY("Z1,8000202,2", "OK");
    REPLY("z1,8000200,2", "OK");
    CHECK(dev->fp_comp[0] == 0 && dev->fp_comp[1] == ((2U << 30) | STOP_ADDR | 1));

    // watchpoints: write, read, access; the mask is the binary logarithm of the length
    REPLY("Z2,20000010,4", "OK");
    REPLY("Z3,20000020,1", "OK");
    REPLY("Z4,20000030,2", "OK");
    REPLY("Z2,20000040,8", "OK");
    REPLY("Z2,20000050,4", "E00"); // no free comparator
    CHECK(dev->dwt[0][0] == 0x20000010 && dev->dwt[0][1] == 2 && dev->dwt[0][2] == 6);
    CHECK(dev->dwt[1][0] == 0x20000020 && dev->dwt[1][1] == 0 && dev->dwt[1][2] == 5);
    CHECK(dev->dwt[2][0] == 0x20000030 && dev->dwt[2][1] == 1 && dev->dwt[2][2] == 7);
    REPLY("z3,20000020,1", "OK");
    CHECK(dev->dwt[1][2] == 0 && dev->dwt[0][2] == 6);
    REPLY("Z2,20000050,4", "OK");
    CHECK(dev->dwt[1][0] == 0x20000050 && dev->dwt[1][2] == 6);

    // a restart clears all of them
    REPLY("R00", "OK");

    for(uint32_t i = 0; i < COMP_NUM; i++) { CHECK(dev->fp_comp[i] == 0); }
    for(uint32_t i = 0; i < WATCH_NUM; i++) { CHECK(dev->dwt[i][2] == 0); }

    end_session(__LINE__);

    // version 2 (Cortex-M7): the full address; the unit is unlocked first
    reset_device();
    dev->cpuid = 0x410fc270;
    dev->fp_ctrl = (1U << 28) | (COMP_NUM << 4) | 1U;
    start_server(NULL);
    connect_gdb();
    REPLY("Z1,8000102,2", "OK");
    CHECK(dev->n_lar == 1 && dev->fp_comp[0] == ((BKPT_ADDR + 2) | 1));
    check_monitor(__LINE__, "semihosting enable", "OK");
    check_continue(__LINE__, BKPT_ADDR + 2, false);
    check_continue(__LINE__, BKPT_ADDR, true);
    REPLY("z1,8000102,2", "OK");
    CHECK(dev->fp_comp[0] == 0);
    REPLY("Z1,20000100,2", "OK"); // not limited to the code region
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         s and c: halt of the core, interrupt of GDB, lost connection, semihosting calls.
  * @retval None
  */
static void check_run_control(void) {
    uint32_t halts;

    start_session(NULL);
    REPLY("s", "S05");
    CHECK(dev->n_step == 1);
    check_continue(__LINE__, BKPT_ADDR, false);

    // the core does not halt on its own: GDB sends an interrupt
    halts = dev->n_halt;
    CHECK(send_packet("c", 1, 0) == '+');

    for(uint32_t i = 0; i < SECONDS * 100 && !dev->running; i++) { usleep(10000); }

    CHECK(dev->running && send(gdb, "?", 1, MSG_NOSIGNAL) == 1); // no interrupt
    usleep(150000);
    CHECK(dev->running && send(gdb, "\x03", 1, MSG_NOSIGNAL) == 1);
    CHECK(receive_reply('+') != NULL && strcmp(reply + 1, "S05") == 0 && !dev->running && dev->n_halt == halts + 1);

    // GDB is gone while the core runs
    CHECK(send_packet("c", 1, 0) == '+');
    end_session(__LINE__);

    // a failed step ends the connection
    start_session(NULL);
    dev->fail = FAIL_STEP;
    REPLY("s", "E00");
    CHECK(receive_reply('+') == NULL);
    end_session(__LINE__);

    // semihosting: enabled and disabled, breakpoint of GDB at the instruction
    start_session("--semihosting");
    check_continue(__LINE__, BKPT_ADDR, true);
    check_monitor(__LINE__, "semihosting disable", "OK");
    check_continue(__LINE__, BKPT_ADDR, false);
    check_monitor(__LINE__, "semihosting enable", "OK");
    check_continue(__LINE__, BKPT_ADDR, true);
    REPLY("Z1,8000100,2", "OK");
    check_continue(__LINE__, BKPT_ADDR, false);
    check_continue(__LINE__, BKPT_ADDR + 2, true);
    REPLY("Z1,8000102,2", "OK");
    check_continue(__LINE__, BKPT_ADDR + 2, false);
    REPLY("z1,8000100,2", "OK");
    check_continue(__LINE__, BKPT_ADDR, true);
    REPLY("Z1,100,2", "OK"); // the same bits 28:2 as the address of the next call
    memcpy(&dev->sram[0x100], "\xab\xbe", 2);
    check_continue(__LINE__, SR_BASE + 0x100, true);
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         vFlashErase, vFlashWrite and vFlashDone: programmed data, rejected blocks, failing steps.
  * @retval None
  */
static void check_flash(void) {
    static const char *const malformed[] = {
        "vFlashErase", "vFlashErase:", "vFlashErase:8000400", "vFlashErase:8000400,", "vFlashErase:8000400,400x",
        "vFlashErase:7fffc00,400", "vFlashErase:8020000,400", "vFlashErase:801fc00,800", "vFlashErase:8000400,fffffc00",
        "vFlashErase:8000500,400", "vFlashErase:8000400,200", // not in the flash, not aligned to a page
        "vFlashWrite", "vFlashWrite:", "vFlashWrite:8000400", "vFlashWrite:g:ab", "vFlashWrite:8000400:ab" // no block
    };
    static const struct { uint32_t fail, starts, writes, stops; } failing[] = {
        {FAIL_RESET, 0, 0, 0}, {FAIL_ERASE, 0, 0, 0}, {FAIL_START, 1, 0, 1}, {FAIL_WRITE, 1, 1, 1}
    };
    static uint8_t image[FL_SIZE];
    // 0x23 '#', 0x24 '$', 0x7d '}' are escaped; the packet holds a NUL character
    static const uint8_t data[] = {0x00, 0x23, 0x24, 0x7d, 0x2a, 0xff, 0x01, 0x80};
    static const char escaped[] = "vFlashWrite:80007fc:\0}\x03}\x04}\x5d\x2a\xff\x01\x80";

    for(uint32_t i = 0; i < 2; i++) {
        start_session(i == 0 ? NULL : "--hot-plug");
        memcpy(image, dev->flash, FL_SIZE);
        memset(image + 0x400, 0xff, 0xc00);
        memcpy(image + 0x400, "0123456789+", 12); // an odd length is filled up with 0
        memcpy(image + 0x7fc, data, sizeof(data)); // in two pages

        check_malformed(malformed, sizeof(malformed) / sizeof(malformed[0]));
        REPLY("vFlashErase:08000400,00000800", "OK");
        REPLY("vFlashErase:08000c00,00000400", "OK");
        REPLY("vFlashWrite:8000400:01234567", "OK");
        REPLY("vFlashWrite:8000408:89+", "OK");
        REPLY("vFlashWrite:8000400:}", "E00"); // the escaped character is missing
        CHECK(send_packet(escaped, sizeof(escaped) - 1, 0) == '+');
        CHECK(receive_reply('+') != NULL && strcmp(reply + 1, "OK") == 0);
        CHECK(dev->n_erase == 0 && dev->n_start == 0); // nothing happens before vFlashDone
        dev->n_connect = dev->n_halt = 0;
        REPLY("vFlashDone", "OK");
        CHECK(memcmp(dev->flash, image, FL_SIZE) == 0);
        CHECK(dev->n_erase == 3 && dev->n_write == 3 && dev->n_bad_write == 0);
        CHECK(dev->n_start == 1 && dev->n_stop == 1 && !dev->programming);
        CHECK(dev->n_connect == 1 && dev->n_reset == (i == 0 ? 2 : 1)); // --hot-plug: the core is halted
        CHECK(dev->n_halt == (i == 0 ? 0 : 1));                         // without a reset
        end_session(__LINE__);
    }

    for(size_t i = 0; i < sizeof(failing) / sizeof(failing[0]); i++) {
        start_session(NULL);
        REPLY("vFlashErase:08000400,00000400", "OK");
        dev->fail = failing[i].fail;
        REPLY("vFlashDone", "E08");
        CHECK(dev->n_start == failing[i].starts && dev->n_write == failing[i].writes);
        CHECK(dev->n_stop == failing[i].stops && !dev->programming);

        // the blocks are released: nothing is erased or programmed any more
        dev->fail = 0;
        dev->n_erase = dev->n_write = 0;
        REPLY("vFlashDone", "OK");
        CHECK(dev->n_erase == 0 && dev->n_write == 0);
        end_session(__LINE__);
    }
}

/**
  * @brief  Private Helper Function
  *         Monitor commands and their failures.
  * @retval None
  */
static void check_monitor_commands(void) {
    uint32_t halts;

    start_session(NULL);
    REPLY("Z1,8000100,2", "OK");
    REPLY("Z2,20000010,4", "OK");
    halts = dev->n_halt;
    check_monitor(__LINE__, "reset", "OK");
    CHECK(dev->n_reset == 1 && dev->n_halt == halts + 1 && dev->fp_comp[0] == 0 && dev->dwt[0][2] == 0);
    check_monitor(__LINE__, "jtag_reset", "OK");
    CHECK(dev->n_hard_reset == 1 && dev->n_halt == halts + 2);
    check_monitor(__LINE__, "resume", "OK");
    CHECK(dev->running);
    check_monitor(__LINE__, "halt", "OK");
    CHECK(!dev->running);
    check_monitor(__LINE__, "semihosting 1", "OK");
    check_monitor(__LINE__, "semihosting 0", "OK");
    check_monitor(__LINE__, "semihosting maybe", "");
    check_monitor(__LINE__, "unknown", "");
    REPLY("qRcmd", "");

    dev->fail = FAIL_RESET;
    check_monitor(__LINE__, "reset", "E00");
    check_monitor(__LINE__, "jtag_reset", "E00");
    dev->fail = FAIL_HALT;
    check_monitor(__LINE__, "halt", "E00");
    check_monitor(__LINE__, "reset", "E00");
    check_monitor(__LINE__, "jtag_reset", "E00");
    dev->fail = FAIL_RUN;
    check_monitor(__LINE__, "resume", "E00");
    dev->fail = 0;
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         Cortex-M7: the caches are cleaned before the core runs, only if memory was written.
  * @retval None
  */
static void check_cache(void) {
    reset_device();
    dev->ctr = 0x8303c003;
    start_server(NULL);
    connect_gdb();
    REPLY("s", "S05");
    CHECK(dev->n_dccsw == 0 && dev->n_iciallu == 0);

    for(uint32_t i = 1; i <= 3; i++) { // step, continue, monitor resume
        REPLY("M20000000,4:00112233", "OK");
        dev->stops[0] = STOP_ADDR;
        dev->n_stops = (i == 2) ? 1 : 0;

        if(i < 3) { REPLY(i == 1 ? "s" : "c", "S05"); }
        if(i == 3) { check_monitor(__LINE__, "resume", "OK"); }

        CHECK(dev->n_dccsw == i * 4 * 128 && dev->n_iciallu == i);
    }

    REPLY("s", "S05");
    CHECK(dev->n_iciallu == 3);
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         End of a connection and of st-util: k, --multi, extended mode, SIGTERM, exit codes.
  * @retval None
  */
static void check_connections(void) {
    // k opens the ST-LINK again, there is no reply
    start_session(NULL);
    REPLY("Z1,8000100,2", "OK");
    dev->n_run = 0;
    CHECK(send_packet("k", 1, 0) == '+');
    REPLY("?", "S05");
    CHECK(dev->n_open == 2 && dev->n_close == 1 && dev->n_run == 1 && dev->fp_comp[0] == 0);
    dev->fail = FAIL_OPEN;
    CHECK(send_packet("k", 1, 0) == '+');
    CHECK(receive_reply('+') == NULL);
    close(gdb);
    check_exit(__LINE__, 1);

    // --multi and the extended mode ('!') wait for the next connection
    for(uint32_t i = 0; i < 2; i++) {
        start_session(i == 0 ? "--multi" : NULL);

        if(i == 1) { REPLY("!", "OK"); }

        REPLY("Z1,8000100,2", "OK");
        close(gdb);
        connect_gdb();
        REPLY("?", "S05");
        CHECK(dev->n_open == 1 && dev->fp_comp[0] == 0); // breakpoints of the last connection are gone
        CHECK(kill(server, SIGTERM) == 0);
        check_exit(__LINE__, 0);
        CHECK(dev->running);
        close(gdb);
    }

    // no ST-LINK, TCP port in use, unknown device
    reset_device();
    dev->fail = FAIL_OPEN;
    start_server(NULL);
    check_exit(__LINE__, 1);
    reset_device();
    dev->fail = FAIL_PORT;
    start_server("--multi");
    check_exit(__LINE__, 1);
    reset_device();
    dev->chip_id = STM32_CHIPID_UNKNOWN;
    start_server(NULL);
    check_exit(__LINE__, 1);
}

/**
  * @brief  Private Helper Function
  *         Check the exit code and that SIGINT and SIGTERM never cause overlapping ST-LINK accesses;
  *         SIGPIPE does not end st-util.
  * @retval None
  * @note   The first pair waits for a GDB packet. The delay in mock_run() lets the test send
  *         a signal while the server is still resuming the core after a disconnect.
  */
static void check_signals(void) {
    for(uint32_t i = 0; i < 8; i++) { // four states of st-util, SIGINT and SIGTERM
        start_session("--multi");

        if(i / 2 == 1) { // the core runs after 'c'
            CHECK(send_packet("c", 1, 0) == '+');
            for(uint32_t n = 0; n < SECONDS * 100 && !dev->running; n++) { usleep(10000); }
        } else if(i / 2 == 2) { // access to the ST-LINK after the end of the connection
            dev->run_delay = 900000; // the signal ends the delay
            close(gdb);
            for(uint32_t n = 0; n < SECONDS * 1000 && !dev->in_run; n++) { usleep(1000); }
            CHECK(dev->in_run);
        } else if(i / 2 == 3) { // waits for the next connection
            close(gdb);
            for(uint32_t n = 0; n < SECONDS * 100 && !dev->running; n++) { usleep(10000); }
            usleep(50000);
        }

        CHECK(kill(server, i % 2 == 0 ? SIGINT : SIGTERM) == 0);
        check_exit(__LINE__, i % 2 == 0 ? 1 : 0);
        CHECK(dev->running && dev->n_overlap == 0);

        if(i / 2 < 2) { close(gdb); }
    }

    // Signal during the first of two pages: stop the loader before writing the second page.
    start_session(NULL);
    REPLY("vFlashErase:08000400,00000800", "OK");
    dev->write_delay = 900000;
    CHECK(send_packet("vFlashDone", 10, 0) == '+');
    for(uint32_t n = 0; n < SECONDS * 1000 && !dev->n_write; n++) { usleep(1000); }
    CHECK(dev->n_write == 1 && dev->programming);
    CHECK(kill(server, SIGTERM) == 0);
    check_exit(__LINE__, 0);
    CHECK(dev->n_write == 1 && dev->n_stop == 1 && !dev->programming && dev->running);
    close(gdb);

    // Signal while waiting on an empty pipe, then just before SYS_READ with a byte already available.
    for(uint32_t i = 0; i < 3; i++) {
        start_session("--semihosting");
        dev->stops[0] = BKPT_ADDR;
        dev->n_stops = 1;
        dev->regs.r[0] = i == 0 ? SEMIHOST_SYS_READC : SEMIHOST_SYS_READ;
        dev->regs.r[1] = SR_BASE;
        stlink_buf_write_u32(dev->sram, STDIN_FILENO);
        stlink_buf_write_u32(dev->sram + 4, SR_BASE + 12);
        stlink_buf_write_u32(dev->sram + 8, 1);
        if(i == 2) {
            dev->interrupt_read = true;
            CHECK(write(input_fd, "X", 1) == 1); // a read that misses the signal would succeed
        }

        CHECK(send_packet("c", 1, 0) == '+');
        if(i != 2) {
            for(uint32_t n = 0; n < SECONDS * 100 && dev->n_stops; n++) { usleep(10000); }
            usleep(500000); // allow time to enter the wait for stdin
            CHECK(!dev->running && dev->regs.r[15] == BKPT_ADDR);
            CHECK(kill(server, SIGINT) == 0);
        }

        check_exit(__LINE__, 1);
        CHECK(dev->running && dev->regs.r[15] == BKPT_ADDR + 2);
        CHECK(dev->regs.r[0] == (i == 0 ? (uint8_t) EOF : 1));
        close(gdb);
    }

    // A character on the pipe reaches R0 and the core continues to the next stop.
    start_session("--semihosting");
    dev->stops[0] = BKPT_ADDR;
    dev->stops[1] = STOP_ADDR;
    dev->n_stops = 2;
    dev->regs.r[0] = SEMIHOST_SYS_READC;
    CHECK(write(input_fd, "A", 1) == 1);
    REPLY("c", "S05");
    CHECK(dev->regs.r[0] == 'A' && dev->regs.r[15] == STOP_ADDR);
    end_session(__LINE__);

    /* GDB sends 16 rejects ('-') in advance and closes the connection while st-util programs a page. The first
     * copy of the reply is answered with a TCP reset, sending the next one must not end st-util by SIGPIPE. */
    start_session(NULL);
    REPLY("vFlashErase:08000400,00000400", "OK");
    dev->write_delay = 900000;
    CHECK(send_packet("vFlashDone", 10, 0) == '+');
    for(uint32_t n = 0; n < SECONDS * 1000 && !dev->n_write; n++) { usleep(1000); }
    CHECK(dev->n_write == 1 && send(gdb, "----------------", 16, MSG_NOSIGNAL) == 16);
    end_session(__LINE__);
}

/**
  * @brief  Private Helper Function
  *         Address the GDB server listens on: 127.0.0.1, or the one of --bind.
  * @retval None
  * @note   127.0.0.2 is another address of the loopback interface on Linux. The
  *         connection to it is tried while st-util is known to listen: it was
  *         connected to 127.0.0.1 before and waits for the next connection (--multi).
  */
static void check_bind(void) {
    struct sockaddr_in other = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK + 1) };

    for(uint32_t all = 0; all < 2; all++) {
        start_session(all ? "--bind=0.0.0.0" : NULL);
        REPLY("!", "OK"); // extended mode: st-util listens again after this connection
        other.sin_port = htons(port);
        close(gdb);
        connect_gdb();
        REPLY("?", "S05");
        close(gdb);

        // st-util listens again after a moment: with 0.0.0.0 the other address can be reached
        bool connected = false;

        for(uint32_t i = 0; i < 50 && !connected; i++) {
            usleep(10000);
            gdb = socket(AF_INET, SOCK_STREAM, 0);
            connected = (connect(gdb, (struct sockaddr *) &other, sizeof(other)) == 0);

            if(!connected) { close(gdb); }
        }

        CHECK(connected == (all != 0));

        if(connected) { close(gdb); }

        CHECK(kill(server, SIGTERM) == 0);
        check_exit(__LINE__, 0);
    }

    reset_device();
    start_server("--bind=localhost");
    check_exit(__LINE__, 1);
}

/**
  * @brief  Run all tests.
  * @retval 0 if all checks passed, 1 otherwise
  */
int main(void) {
    dev = mmap(NULL, sizeof(*dev), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

    if(dev == MAP_FAILED) {
        perror("mmap");
        return (1);
    }

    stlink_log_set_handler(test_discard_log, NULL);

    mock_backend.close = mock_close;
    mock_backend.exit_debug_mode = mock_exit_debug_mode;
    mock_backend.run = mock_run;
    mock_backend.status = mock_status;
    mock_backend.read_debug32 = mock_read_debug32;
    mock_backend.read_mem32 = mock_read_mem32;
    mock_backend.write_debug32 = mock_write_debug32;
    mock_backend.write_mem32 = mock_write_mem;
    mock_backend.write_mem8 = mock_write_mem;
    mock_backend.read_all_regs = mock_read_all_regs;
    mock_backend.read_reg = mock_read_reg;
    mock_backend.read_unsupported_reg = mock_read_reg;
    mock_backend.write_unsupported_reg = mock_write_unsupported_reg;
    mock_backend.write_reg = mock_write_reg;
    mock_backend.step = mock_step;
    mock_backend.current_mode = mock_current_mode;
    mock_backend.force_debug = mock_force_debug;

    check_queries();
    check_registers();
    check_memory();
    check_breakpoints();
    check_run_control();
    check_flash();
    check_monitor_commands();
    check_cache();
    check_connections();
    check_signals();
    check_bind();

    return (test_result("test-gdb-server", stdout));
}
