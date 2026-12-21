/**
  ******************************************************************************
  * @file             read_mem.c
  * @brief            Tests of stlink_read_mem() without any hardware
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Checks stlink_read_mem() against a mock backend that emulates the memory of a
 * target: the bytes copied to the buffer, the blocks requested from
 * stlink_read_mem32() (word aligned, none crossing a multiple of 1 KiB, as few
 * as possible, without gaps or overlaps, at most 3 bytes before and behind the
 * range), the parameter checks, the end of the 32 bit address space and the
 * handling of backend errors. A failed read is logged at debug level only, a
 * NULL pointer as an error. The error category (stlink_last_error()) is
 * STLINK_ERR_PARAM for invalid parameters, a failed block keeps the category
 * of the backend.
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <stlink_error.h>
#include <logging.h>
#include <read_write.h>
#include <stlink_error_internal.h>


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define TAR_BLOCK  0x400U            // no block of stlink_read_mem() may cross a multiple of 1 KiB
#define OLD_BLOCK  0x1800U           // block size of stlink_read_mem() before the 1 KiB limit (6 KiB)

#define RAM_BASE   0x20000000U       // emulated SRAM
#define RAM_SIZE   0x10000U         // a multiple of TAR_BLOCK
#define TOP_BASE   0xFFFFF000U       // emulated region at the end of the 32 bit address space
#define TOP_SIZE   0x1000U

#define GUARD      16U               // guard bytes before and behind the buffer of the caller
#define GUARD_BYTE 0xCDU
#define STALE_BYTE 0xEEU             // written to stlink_t::q_buf behind the data of a block


/* === Private Structures === */

/** Record of the stlink_read_mem32() calls that reached the mock backend */
struct mock_stats {
    uint32_t calls;          ///< number of calls
    uint32_t bad_calls;      ///< calls with an unaligned address, a bad length or a block that wraps around or
                             ///< crosses a multiple of TAR_BLOCK
    uint64_t first_addr;     ///< address of the first block
    uint64_t end_addr;       ///< end (exclusive) of the last block
    uint64_t total_len;      ///< sum of the block lengths
    uint32_t gaps;           ///< blocks that do not start where the previous one ended
    uint32_t fail_at_call;   ///< call number that fails (1 = first), 0 = none
    enum stlink_error fail_category; ///< category the mock records for a failed call, STLINK_ERR_NONE for none
};


/* === Variables === */

static int32_t failures = 0;
static int32_t error_logs = 0;
static int32_t failure_logs = 0;      // debug messages about a failed read
static struct mock_stats stats;
static stlink_backend_t backend;
static stlink_t sl;


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Content of the emulated target memory at an address.
  * @param  addr Target address
  * @retval The byte at @p addr
  */
static uint8_t pattern(uint32_t addr) {
    return ((uint8_t) ((addr * 7U) ^ (addr >> 8) ^ (addr >> 13)));
}

/**
  * @brief  Private Helper Function
  *         Check whether a range lies inside one of the emulated memory regions.
  * @param  addr Start address
  * @param  len  Number of bytes
  * @retval 1 if the range is readable, 0 otherwise
  */
static int32_t is_mapped(uint64_t addr, uint64_t len) {
    if(addr >= RAM_BASE && addr + len <= (uint64_t) RAM_BASE + RAM_SIZE) { return (1); }
    if(addr >= TOP_BASE && addr + len <= (uint64_t) TOP_BASE + TOP_SIZE) { return (1); }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::read_mem32: checks and records the request
  *         and copies the emulated memory to stlink_t::q_buf.
  * @param  sl_  Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval 0 on success
  * @retval -1 for an invalid request, an injected error or an unmapped range
  *         (as a bus fault on the target); stats.fail_category is recorded for
  *         the last two, as the USB backend records STLINK_ERR_TARGET
  */
static int32_t mock_read_mem32(stlink_t *sl_, uint32_t addr, uint16_t len) {
    stats.calls++;

    if(addr % 4 != 0 || len % 4 != 0 || len == 0 || len > TAR_BLOCK ||
       (uint64_t) addr + len > (uint64_t) UINT32_MAX + 1 || addr / TAR_BLOCK != (addr + len - 1U) / TAR_BLOCK) {
        stats.bad_calls++;
        return (-1);
    }

    if(stats.calls == 1) {
        stats.first_addr = addr;
    } else if(stats.end_addr != addr) {
        stats.gaps++;
    }

    stats.end_addr = (uint64_t) addr + len;
    stats.total_len += len;

    if(stats.fail_at_call == stats.calls || !is_mapped(addr, len)) {
        if(stats.fail_category != STLINK_ERR_NONE) { stlink_set_error(sl_, stats.fail_category); }

        return (-1);
    }

    for(uint32_t i = 0; i < len; i++) { sl_->q_buf[i] = pattern(addr + i); }

    // stale bytes behind the block must never reach the buffer of the caller
    memset(sl_->q_buf + len, STALE_BYTE, 16);
    sl_->q_len = len;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Log handler: counts the error messages and the debug messages about a
  *         failed read, and keeps the output quiet.
  * @param  user    Not used
  * @param  level   Level of the message
  * @param  tag     Not used
  * @param  message Text of the message
  * @retval None
  * @note   The trace messages of the read functions at debug level start with
  *         "***"; every other debug message of stlink_read_mem() reports a
  *         failed read.
  */
static void log_handler(void *user, int32_t level, const char *tag, const char *message) {
    (void) user;
    (void) tag;

    if(level == STLINK_LOG_ERROR) { error_logs++; }

    if(level == STLINK_LOG_DEBUG && strncmp(message, "***", 3) != 0) { failure_logs++; }
}

/**
  * @brief  Private Helper Function
  *         Reset the records of the mock backend and the error category.
  * @param  fail_at_call Call number that fails (1 = first), 0 = none
  * @retval None
  * @note   A failed call records STLINK_ERR_TARGET, as a bus fault in the USB
  *         backend.
  */
static void reset_stats(uint32_t fail_at_call) {
    memset(&stats, 0, sizeof(stats));
    stats.fail_at_call = fail_at_call;
    stats.fail_category = STLINK_ERR_TARGET;
    error_logs = 0;
    failure_logs = 0;
    stlink_clear_error(&sl);
}

/**
  * @brief  Private Helper Function
  *         Read a range that has to succeed and check the data and the blocks.
  * @param  addr Start address
  * @param  len  Number of bytes, at least 1
  * @retval None
  * @note   The buffer has guard bytes on both sides. The read is repeated into a
  *         buffer of exactly @p len bytes, so that AddressSanitizer reports any
  *         write behind it.
  */
static void check_read(uint32_t addr, uint32_t len) {
    uint8_t *base = malloc(len + 2 * GUARD);
    uint8_t *exact = malloc(len);
    uint8_t *buf;
    uint32_t head = addr % 4;
    uint64_t end = (uint64_t) addr + len;
    uint64_t end_up = (end + 3) & ~(uint64_t) 3;
    uint64_t start_down = addr - head;
    int32_t ret;
    uint32_t i;

    CHECK(base != NULL && exact != NULL);

    if(base == NULL || exact == NULL) {
        free(base);
        free(exact);
        return;
    }

    buf = base + GUARD;
    memset(base, GUARD_BYTE, len + 2 * GUARD);
    reset_stats(0);
    ret = stlink_read_mem(&sl, addr, buf, len);

    CHECK(ret == 0);
    CHECK(stats.bad_calls == 0);
    CHECK(stats.gaps == 0);
    // as few blocks as possible: one per 1 KiB area touched
    CHECK(stats.calls == (end_up - 1) / TAR_BLOCK - start_down / TAR_BLOCK + 1);
    CHECK(stats.first_addr == start_down);                          // at most 3 bytes before the range
    CHECK(stats.end_addr == end_up);                                // at most 3 bytes behind the range
    CHECK(stats.total_len == end_up - start_down);                  // each word read once
    CHECK(error_logs == 0);
    CHECK(failure_logs == 0);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_NONE);

    for(i = 0; i < len; i++) {
        if(buf[i] != pattern(addr + i)) {
            fprintf(stderr, "addr %#010x len %u: wrong byte at offset %u\n", addr, len, i);
            CHECK(buf[i] == pattern(addr + i));
            break;
        }
    }

    for(i = 0; i < GUARD; i++) {
        CHECK(base[i] == GUARD_BYTE);
        CHECK(buf[len + i] == GUARD_BYTE);
    }

    reset_stats(0);
    CHECK(stlink_read_mem(&sl, addr, exact, len) == 0);
    CHECK(memcmp(exact, buf, len) == 0);

    free(exact);
    free(base);
}

/**
  * @brief  Private Helper Function
  *         Read a range that has to fail: the failure is logged once, at debug
  *         level only, and the category of the backend is kept.
  * @param  addr           Start address
  * @param  len            Number of bytes
  * @param  fail_at_call   Call number of the backend that fails (1 = first), 0 = none
  * @param  expected_calls Number of backend calls expected until the failure
  * @retval None
  * @note   Each case runs twice: with a backend that records STLINK_ERR_TARGET
  *         and with one that records nothing (as the ST-LINK/V1 backend).
  */
static void check_fail(uint32_t addr, uint32_t len, uint32_t fail_at_call, uint32_t expected_calls) {
    uint8_t *buf = malloc(len > 0 ? len : 1);

    CHECK(buf != NULL);

    if(buf == NULL) { return; }

    reset_stats(fail_at_call);
    CHECK(stlink_read_mem(&sl, addr, buf, len) == -1);
    CHECK(stats.calls == expected_calls); // no further block after the failure
    CHECK(stats.bad_calls == 0);
    CHECK(error_logs == 0);
    CHECK(failure_logs == 1);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_TARGET);

    reset_stats(fail_at_call);
    stats.fail_category = STLINK_ERR_NONE;
    CHECK(stlink_read_mem(&sl, addr, buf, len) == -1);
    CHECK(stats.calls == expected_calls);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_NONE); // not replaced by another category
    free(buf);
}

/**
  * @brief  Private Helper Function
  *         Parameter checks: NULL pointers (logged as errors), length 0, end of
  *         the address space (logged at debug level only), all recorded as
  *         STLINK_ERR_PARAM.
  * @retval None
  */
static void check_parameters(void) {
    static const struct { uint32_t addr; uint32_t len; } beyond[] = {
        { UINT32_MAX, 2 }, { TOP_BASE, TOP_SIZE + 1 }, { RAM_BASE, UINT32_MAX }, { 2, UINT32_MAX },
    };
    uint8_t buf[8];

    memset(buf, GUARD_BYTE, sizeof(buf));

    reset_stats(0);
    CHECK(stlink_read_mem(NULL, RAM_BASE, buf, 4) == -1);
    CHECK(stlink_last_error(NULL) == STLINK_ERR_PARAM);
    CHECK(stlink_read_mem(&sl, RAM_BASE, NULL, 4) == -1);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_PARAM);
    stlink_clear_error(&sl);
    CHECK(stlink_read_mem(&sl, RAM_BASE, NULL, 0) == -1);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_PARAM);
    CHECK(stats.calls == 0);
    CHECK(error_logs == 3);

    // length 0: success without accessing the target, also at the last address
    reset_stats(0);
    CHECK(stlink_read_mem(&sl, RAM_BASE + 1, buf, 0) == 0);
    CHECK(stlink_read_mem(&sl, UINT32_MAX, buf, 0) == 0);
    CHECK(stats.calls == 0);
    CHECK(buf[0] == GUARD_BYTE);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_NONE);

    // beyond the 32 bit address space: rejected before any access
    reset_stats(0);

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(beyond); i++) {
        stlink_clear_error(&sl);
        CHECK(stlink_read_mem(&sl, beyond[i].addr, buf, beyond[i].len) == -1);
        CHECK(stlink_last_error(&sl) == STLINK_ERR_PARAM);
    }

    CHECK(stats.calls == 0);
    CHECK(error_logs == 0);
    CHECK(failure_logs == 4);
}

/**
  * @brief  Private Helper Function
  *         Ranges with all start alignments and lengths around the word, 1 KiB
  *         and former 6 KiB block boundaries, also up to the end of the address
  *         space.
  * @retval None
  * @note   The ranges start at offsets 0 to 7 from a multiple of 1 KiB and from
  *         8 bytes before one, so that the first block ends on a boundary after
  *         a few bytes.
  */
static void check_ranges(void) {
    static const uint32_t lengths[] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17,
        TAR_BLOCK - 5, TAR_BLOCK - 4, TAR_BLOCK - 3, TAR_BLOCK - 2, TAR_BLOCK - 1,
        TAR_BLOCK, TAR_BLOCK + 1, TAR_BLOCK + 2, TAR_BLOCK + 3, TAR_BLOCK + 4,
        2 * TAR_BLOCK - 1, 2 * TAR_BLOCK, 2 * TAR_BLOCK + 1, 3 * TAR_BLOCK + 5,
        OLD_BLOCK - 1, OLD_BLOCK, OLD_BLOCK + 1, 20000,
    };
    static const uint32_t starts[] = { RAM_BASE + 0x400, RAM_BASE + 0x7F8 };

    for(uint32_t s = 0; s < STLINK_ARRAY_SIZE(starts); s++) {
        for(uint32_t off = 0; off < 8; off++) {
            for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(lengths); i++) {
                check_read(starts[s] + off, lengths[i]);
            }
        }
    }

    check_read(RAM_BASE, RAM_SIZE);               // the whole SRAM, 64 blocks
    check_read(RAM_BASE + RAM_SIZE - 3, 3);        // up to the end of the SRAM
    check_read(RAM_BASE + 1, RAM_SIZE - 1);
    check_read(RAM_BASE + TAR_BLOCK - 2, 4);       // across a boundary: 2 blocks
    check_read(RAM_BASE + TAR_BLOCK - 4, 8);

    check_read(UINT32_MAX, 1);                     // the last byte of the address space
    check_read(UINT32_MAX - 2, 3);
    check_read(TOP_BASE, TOP_SIZE);                // up to 2^32 exactly
    check_read(TOP_BASE + 3, TOP_SIZE - 3);
}

/**
  * @brief  Private Helper Function
  *         Errors of the backend: the read fails and stops at the failed block.
  * @retval None
  */
static void check_errors(void) {
    uint32_t len = 3 * TAR_BLOCK + 5;              // 4 blocks from RAM_BASE + 0x101

    check_fail(RAM_BASE + 0x101, len, 1, 1);       // first block
    check_fail(RAM_BASE + 0x101, len, 2, 2);       // a block in the middle
    check_fail(RAM_BASE + 0x101, len, 4, 4);       // last block
    check_fail(RAM_BASE + 2, 1, 1, 1);             // a single partial word

    // a range that runs into unmapped memory: bus fault reported by the backend
    check_fail(RAM_BASE + RAM_SIZE - 2, 4, 0, 2);  // split at the 1 KiB boundary at the end of the SRAM
    check_fail(RAM_BASE + RAM_SIZE - TAR_BLOCK, TAR_BLOCK + 1, 0, 2);
    check_fail(RAM_BASE - 1, 2, 0, 1);
}

/**
  * @brief  Run all tests.
  * @retval 0 if all checks passed, 1 otherwise
  */
int main(void) {
    stlink_log_set_handler(log_handler, NULL);

    memset(&backend, 0, sizeof(backend));
    backend.read_mem32 = mock_read_mem32;
    memset(&sl, 0, sizeof(sl));
    sl.backend = &backend;

    check_parameters();
    check_ranges();
    check_errors();

    if(failures != 0) {
        fprintf(stderr, "test-read_mem: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-read_mem: all checks passed\n");
    return (0);
}
