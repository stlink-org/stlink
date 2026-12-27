/**
  ******************************************************************************
  * @file             semihosting.c
  * @brief            Hardware-free test of the semihosting of st-util
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Calls do_semihosting() of st-util with a mock backend that emulates the SRAM
 * of a target. SYS_WRITE writes a buffer of the target to a file opened by it;
 * checked is that the file holds the whole buffer, also for a buffer of more
 * than 65535 bytes, which the 16 bit length of the target read truncated.
 * SYS_OPEN: the modes 0 to 11 select the console stream of ":tt", mode 12 is
 * rejected (it read behind the table of the open flags). A file name ends at the
 * length given by the target, also if no zero follows it in the target memory.
 * SYS_OPEN and SYS_REMOVE refuse names outside of the working directory. The
 * calls with a handle refuse a descriptor that SYS_OPEN did not return.
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <logging.h>
#include <read_write.h>

#if !defined(_WIN32)
#include "gdb-remote.h"
#endif
#include "semihosting.h"
#include "test_util.h"


/* === Private Defines === */

#define RAM_BASE 0x20000000U // emulated SRAM
#define RAM_SIZE 0x20000U
#define ARGS     RAM_BASE           // the three arguments of SYS_WRITE
#define BUFFER   (RAM_BASE + 0x10)  // the buffer to write
#define NAME     (RAM_BASE + 0x1f000) // the file name of SYS_OPEN
#define TEST_FILE "test-semihosting.tmp" // in the working directory


/* === Private Structures === */


/* === Variables === */

#if !defined(_WIN32)
/** Stop request read by semihosting.c; st-util defines it in gdb-remote.c, which is not part of this test. */
volatile sig_atomic_t gdb_stop_signal = 0;
#endif

static uint8_t ram[RAM_SIZE];


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_mem32: copies the emulated SRAM to stlink_t::q_buf.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval 0 on success, -1 outside the emulated SRAM
  */
static int32_t mock_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    if(addr < RAM_BASE || (uint64_t)addr + len > (uint64_t)RAM_BASE + RAM_SIZE) { return (-1); }

    memcpy(sl->q_buf, &ram[addr - RAM_BASE], len);
    sl->q_len = len;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Store the three arguments of a semihosting call in the emulated SRAM.
  * @param  a0 First argument
  * @param  a1 Second argument
  * @param  a2 Third argument
  * @retval None
  */
static void set_args(uint32_t a0, uint32_t a1, uint32_t a2) {
    stlink_buf_write_u32(&ram[ARGS - RAM_BASE], a0);
    stlink_buf_write_u32(&ram[ARGS - RAM_BASE + 4], a1);
    stlink_buf_write_u32(&ram[ARGS - RAM_BASE + 8], a2);
}

/**
  * @brief  Private Helper Function
  *         SYS_OPEN of a file name of the target.
  * @param  sl   Pointer to the stlink context with the mock backend
  * @param  name File name, stored in the emulated SRAM
  * @param  mode Mode of SYS_OPEN (0 to 11, the fopen() modes "r" to "a+b")
  * @param  ret  Receives the result of the call (R0)
  * @retval Return value of do_semihosting()
  */
static int32_t sys_open(stlink_t *sl, const char *name, uint32_t mode, uint32_t *ret) {
    memcpy(&ram[NAME - RAM_BASE], name, strlen(name) + 1);
    set_args(NAME, mode, (uint32_t)strlen(name));
    *ret = 0x12345678;
    return (do_semihosting(sl, SEMIHOST_SYS_OPEN, ARGS, ret));
}

/**
  * @brief  Private Helper Function
  *         Run a semihosting call with arguments.
  * @param  sl   Pointer to the stlink context with the mock backend
  * @param  call Number of the call
  * @param  a0   First argument
  * @param  a1   Second argument
  * @param  a2   Third argument
  * @retval Result of the call (R0)
  */
static uint32_t sys_call(stlink_t *sl, uint32_t call, uint32_t a0, uint32_t a1, uint32_t a2) {
    uint32_t ret = 0x12345678;

    set_args(a0, a1, a2);
    CHECK(do_semihosting(sl, call, ARGS, &ret) == 0);
    return (ret);
}

/**
  * @brief  Private Helper Function
  *         SYS_WRITE of a buffer of the target to a file opened by the target.
  * @param  sl  Pointer to the stlink context with the mock backend
  * @param  len Number of bytes to write
  * @retval None
  */
static void check_sys_write(stlink_t *sl, uint32_t len) {
    uint8_t *back = malloc(len + 1);
    uint32_t fd;

    CHECK(back != NULL);
    if(back == NULL) { return; }

    CHECK(sys_open(sl, TEST_FILE, 5, &fd) == 0 && fd != (uint32_t)-1);
    CHECK(sys_call(sl, SEMIHOST_SYS_WRITE, fd, BUFFER, len) == 0); // number of bytes not written
    CHECK(sys_call(sl, SEMIHOST_SYS_CLOSE, fd, 0, 0) == 0);

    FILE *f = fopen(TEST_FILE, "rb");
    CHECK(f != NULL);

    if(f != NULL) {
        CHECK(fread(back, 1, len + 1, f) == len);
        CHECK(memcmp(back, &ram[BUFFER - RAM_BASE], len) == 0);
        fclose(f);
    }

    free(back);
    remove(TEST_FILE);
}

/**
  * @brief  Private Helper Function
  *         SYS_OPEN and SYS_REMOVE: names outside of the working directory are
  *         refused with EACCES, names below it are passed to the host.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  */
static void check_names(stlink_t *sl) {
    static const char *const refused[] = {
        "/test-semihosting.tmp", "\\test-semihosting.tmp", "C:test-semihosting.tmp", "C:\\test-semihosting.tmp",
        "..", "../test-semihosting.tmp", "a/../../test-semihosting.tmp", "a\\..\\..\\test-semihosting.tmp", "a/..",
    };
    static const char *const allowed[] = { "no-such-dir/file", "..no-such-file", "no-such-file..", "./no-such-file" };
    uint32_t ret;

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(refused); i++) {
        for(uint32_t mode = 0; mode < 12; mode++) {
            CHECK(sys_open(sl, refused[i], mode, &ret) == 0 && ret == (uint32_t)-1);
            CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == EACCES);
        }

        CHECK(sys_call(sl, SEMIHOST_SYS_REMOVE, NAME, (uint32_t)strlen(refused[i]), 0) == (uint32_t)-1);
        CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == EACCES);
    }

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(allowed); i++) {
        CHECK(sys_open(sl, allowed[i], 0, &ret) == 0 && ret == (uint32_t)-1);
        CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == ENOENT);
    }

    // a file in the working directory is created and removed
    CHECK(sys_open(sl, TEST_FILE, 5, &ret) == 0 && ret != (uint32_t)-1);
    CHECK(sys_call(sl, SEMIHOST_SYS_CLOSE, ret, 0, 0) == 0);
    CHECK(sys_call(sl, SEMIHOST_SYS_REMOVE, NAME, (uint32_t)strlen(TEST_FILE), 0) == 0);
    CHECK(remove(TEST_FILE) != 0);
}

/**
  * @brief  Private Helper Function
  *         Handles: a descriptor of st-util that the target has not opened and a
  *         closed one are refused with EBADF; the console streams stay open.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  */
static void check_handles(stlink_t *sl) {
    FILE *f = fopen(TEST_FILE, "w+b");
    uint32_t fd;

    CHECK(f != NULL);
    if(f == NULL) { return; }

    uint32_t bad[] = { (uint32_t)fileno(f), (uint32_t)-1, 0x7fffffff, 100000, 0 };

    // the last entry: a handle that the target has closed
    CHECK(sys_open(sl, TEST_FILE, 1, &fd) == 0 && fd != (uint32_t)-1);
    CHECK(sys_call(sl, SEMIHOST_SYS_SEEK, fd, 0, 0) == 0);
    CHECK(sys_call(sl, SEMIHOST_SYS_CLOSE, fd, 0, 0) == 0);
    bad[STLINK_ARRAY_SIZE(bad) - 1] = fd;

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(bad); i++) {
        CHECK(sys_call(sl, SEMIHOST_SYS_WRITE, bad[i], BUFFER, 16) == 16); // number of bytes not written
        CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == EBADF);
        CHECK(sys_call(sl, SEMIHOST_SYS_READ, bad[i], BUFFER, 16) == 16);
        CHECK(sys_call(sl, SEMIHOST_SYS_SEEK, bad[i], 0, 0) == (uint32_t)-1);
        CHECK(sys_call(sl, SEMIHOST_SYS_CLOSE, bad[i], 0, 0) == (uint32_t)-1);
    }

    // the descriptor of the test is still open and nothing was written
    CHECK(fseek(f, 0, SEEK_END) == 0 && ftell(f) == 0);
    fclose(f);
    remove(TEST_FILE);

    // console
    struct stat st;
    CHECK(sys_call(sl, SEMIHOST_SYS_CLOSE, STDERR_FILENO, 0, 0) == 0);
    CHECK(sys_call(sl, SEMIHOST_SYS_WRITE, STDERR_FILENO, BUFFER, 0) == 0);
    CHECK(fstat(STDERR_FILENO, &st) == 0);
}

/**
  * @brief  Private Helper Function
  *         SYS_OPEN: console streams of ":tt", mode 12 is rejected.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  */
static void check_sys_open(stlink_t *sl) {
    uint32_t ret;

    // ":tt": stdin for the read modes, stdout for the write modes, stderr for the append modes
    CHECK(sys_open(sl, ":tt", 0, &ret) == 0 && ret == STDIN_FILENO);
    CHECK(sys_open(sl, ":tt", 3, &ret) == 0 && ret == STDIN_FILENO);
    CHECK(sys_open(sl, ":tt", 4, &ret) == 0 && ret == STDOUT_FILENO);
    CHECK(sys_open(sl, ":tt", 7, &ret) == 0 && ret == STDOUT_FILENO);
    CHECK(sys_open(sl, ":tt", 8, &ret) == 0 && ret == STDERR_FILENO);
    CHECK(sys_open(sl, ":tt", 11, &ret) == 0 && ret == STDERR_FILENO);

    // there are 12 modes: mode 12 is no index of the table of the open flags
    CHECK(sys_open(sl, ":tt", 12, &ret) == -1 && ret == (uint32_t)-1);
    CHECK(sys_open(sl, "no-such-dir/file", 12, &ret) == -1 && ret == (uint32_t)-1);
    CHECK(sys_open(sl, "no-such-dir/file", 13, &ret) == -1 && ret == (uint32_t)-1);
}

/**
  * @brief  Private Helper Function
  *         SYS_OPEN and SYS_REMOVE: the length argument ends the name; 0xffffffff is too long.
  * @param  sl Pointer to the stlink context with the mock backend
  * @retval None
  * @note   The name was read up to the byte behind it and used without a terminating zero if
  *         that byte is not zero. With the terminating zero the length 0xffffffff became 0.
  */
static void check_name_length(stlink_t *sl) {
    static const char name[] = "test-semihosting.tmpX"; // the target passes the length without the X
    uint32_t fd;
    uint32_t ret;

    memcpy(&ram[NAME - RAM_BASE], name, sizeof(name));
    set_args(NAME, 4, (uint32_t)strlen(name) - 1);
    CHECK(do_semihosting(sl, SEMIHOST_SYS_OPEN, ARGS, &fd) == 0 && fd != (uint32_t)-1);
    set_args(fd, 0, 0);
    CHECK(do_semihosting(sl, SEMIHOST_SYS_CLOSE, ARGS, &ret) == 0 && ret == 0);
    CHECK(remove("test-semihosting.tmp") == 0);

    set_args(NAME, 0, 0xffffffff);
    CHECK(do_semihosting(sl, SEMIHOST_SYS_OPEN, ARGS, &ret) == -1 && ret == (uint32_t)-1);
    set_args(NAME, 0xffffffff, 0);
    CHECK(do_semihosting(sl, SEMIHOST_SYS_REMOVE, ARGS, &ret) == -1 && ret == (uint32_t)-1);
}

#if !defined(_WIN32)
static int32_t mock_write_stdin(stlink_t *sl, uint32_t addr, uint16_t len) {
    if(addr < RAM_BASE || (uint64_t)addr + len > (uint64_t)RAM_BASE + RAM_SIZE) { return (-1); }
    memcpy(&ram[addr - RAM_BASE], sl->q_buf, len);
    return (0);
}

static void check_stdin(stlink_t *sl) {
    int input[2];
    int original = dup(STDIN_FILENO);
    if(pipe(input) == -1) {
        CHECK(false);
        if(original != -1) { close(original); }
        return;
    }
    if(input[0] != STDIN_FILENO) {
        if(dup2(input[0], STDIN_FILENO) == -1) {
            CHECK(false);
            close(input[0]);
            close(input[1]);
            if(original != -1) { close(original); }
            return;
        }
        close(input[0]);
    }

    /* The write end stays open. Bound the test if a regression blocks on stdin. */
    alarm(5);
    const int flags = fcntl(STDIN_FILENO, F_GETFL);
    CHECK(flags != -1);
    CHECK(fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) == 0);
    CHECK(sys_call(sl, SEMIHOST_SYS_READ, STDIN_FILENO, BUFFER, 1) == 1);
    CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == EAGAIN);
    CHECK(sys_call(sl, SEMIHOST_SYS_READC, 0, 0, 0) == (uint8_t)EOF);
    CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == EAGAIN);
    CHECK(fcntl(STDIN_FILENO, F_SETFL, flags) == 0);

    /* A pending stop must leave the byte for the next request. */
    CHECK(write(input[1], "A", 1) == 1);
    gdb_stop_signal = SIGINT;
    CHECK(sys_call(sl, SEMIHOST_SYS_READC, 0, 0, 0) == (uint8_t)EOF);
    CHECK(sys_call(sl, SEMIHOST_SYS_ERRNO, 0, 0, 0) == EINTR);
    gdb_stop_signal = 0;
    CHECK(sys_call(sl, SEMIHOST_SYS_READ, STDIN_FILENO, BUFFER, 0) == 0);
    CHECK(write(input[1], "bc", 2) == 2);
    close(input[1]);

    /* Mix READC and READ on the same pipe, then check EOF. */
    CHECK(sys_call(sl, SEMIHOST_SYS_READC, 0, 0, 0) == 'A');
    ram[BUFFER - RAM_BASE + 2] = 0x55;
    CHECK(sys_call(sl, SEMIHOST_SYS_READ, STDIN_FILENO, BUFFER, 4) == 2);
    CHECK(memcmp(&ram[BUFFER - RAM_BASE], "bc", 2) == 0);
    CHECK(ram[BUFFER - RAM_BASE + 2] == 0x55);
    CHECK(sys_call(sl, SEMIHOST_SYS_READ, STDIN_FILENO, BUFFER, 4) == 4);
    CHECK(sys_call(sl, SEMIHOST_SYS_READC, 0, 0, 0) == (uint8_t)EOF);

    alarm(0);
    if(original != -1) {
        CHECK(dup2(original, STDIN_FILENO) == STDIN_FILENO);
        close(original);
    } else {
        close(STDIN_FILENO);
    }
}
#endif

/**
  * @brief  Run the checks.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    static stlink_backend_t backend;
    stlink_t *sl = calloc(1, sizeof(stlink_t));

    if(sl == NULL) { fprintf(stderr, "out of memory\n"); return (1); }

    stlink_log_set_level(STLINK_LOG_ERROR);

    backend.read_mem32 = mock_read_mem32;
    sl->backend = &backend;

    for(uint32_t i = 0; i < RAM_SIZE; i++) { ram[i] = (uint8_t)((i * 7U) ^ (i >> 8) ^ (i >> 13)); }

    check_sys_write(sl, 100);
    check_sys_write(sl, 70000); // more than 65535 bytes, less than the limit Q_BUF_LEN - 4
    check_sys_open(sl);
    check_name_length(sl);
    check_names(sl);
    check_handles(sl);
#if !defined(_WIN32)
    backend.write_mem8 = mock_write_stdin;
    backend.write_mem32 = mock_write_stdin;
    check_stdin(sl);
#endif

    free(sl);

    return (test_result("test-semihosting", stdout));
}
