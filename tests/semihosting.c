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
 * of a target. SYS_WRITE writes a buffer of the target to a temporary file;
 * checked is that the file holds the whole buffer, also for a buffer of more
 * than 65535 bytes, which the 16 bit length of the target read truncated.
 * SYS_OPEN: the modes 0 to 11 select the console stream of ":tt", mode 12 is
 * rejected (it read behind the table of the open flags). A file name ends at the
 * length given by the target, also if no zero follows it in the target memory.
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <logging.h>
#include <read_write.h>

#include "semihosting.h"


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define RAM_BASE 0x20000000U // emulated SRAM
#define RAM_SIZE 0x20000U
#define ARGS     RAM_BASE           // the three arguments of SYS_WRITE
#define BUFFER   (RAM_BASE + 0x10)  // the buffer to write
#define NAME     (RAM_BASE + 0x1f000) // the file name of SYS_OPEN


/* === Private Structures === */


/* === Variables === */

static int32_t failures = 0;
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
  *         SYS_WRITE of a buffer of the target to a temporary file.
  * @param  sl  Pointer to the stlink context with the mock backend
  * @param  len Number of bytes to write
  * @retval None
  */
static void check_sys_write(stlink_t *sl, uint32_t len) {
    FILE *f = tmpfile();
    uint8_t *back = malloc(len + 1);
    uint32_t ret = 0xffffffff;

    if(f == NULL || back == NULL) {
        fprintf(stderr, "test setup failed\n");
        failures++;
        free(back);
        if(f != NULL) { fclose(f); }
        return;
    }

    set_args((uint32_t)fileno(f), BUFFER, len);
    CHECK(do_semihosting(sl, SEMIHOST_SYS_WRITE, ARGS, &ret) == 0);
    CHECK(ret == 0); // number of bytes not written

    fseek(f, 0, SEEK_SET);
    CHECK(fread(back, 1, len + 1, f) == len);
    CHECK(memcmp(back, &ram[BUFFER - RAM_BASE], len) == 0);

    free(back);
    fclose(f);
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

    free(sl);

    if(failures != 0) {
        fprintf(stderr, "test-semihosting: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-semihosting: all checks passed\n");
    return (0);
}
