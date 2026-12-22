/**
  ******************************************************************************
  * @file             write_mem.c
  * @brief            Tests of stlink_write_mem() without any hardware
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Checks stlink_write_mem() against a mock backend that emulates the memory of a
 * target: the bytes written on the target (exactly the range, from the buffer of
 * the caller, which stays unchanged), every stlink_write_mem32() and
 * stlink_write_mem8() call compared with the expected sequence (8 bit transfers
 * of at most 3 bytes before the first and behind the last word boundary, 32 bit
 * transfers of whole words that do not cross a multiple of 1 KiB), the limit of
 * the 8 bit transfers with and without STLINK_F_HAS_RW8_512BYTES, the parameter
 * checks, the end of the 32 bit address space, the handling of backend errors at
 * every transfer and the error categories (stlink_last_error()). A failed write
 * is logged at debug level only, a NULL pointer as an error.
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

#define TAR_BLOCK  0x400U            // no 32 bit transfer may cross a multiple of 1 KiB

#define RAM_BASE   0x20000000U       // emulated SRAM
#define RAM_SIZE   0x10000U          // a multiple of TAR_BLOCK
#define TOP_BASE   0xFFFFF000U       // emulated region at the end of the 32 bit address space
#define TOP_SIZE   0x1000U

#define MAX_CALLS  256U              // backend calls recorded per write
#define STALE_BYTE 0xEEU             // written by the mock to stlink_t::q_buf after each transfer

#define WIDTH_8    8U                // stlink_write_mem8()
#define WIDTH_32   32U               // stlink_write_mem32()


/* === Private Structures === */

/** One stlink_write_mem32() or stlink_write_mem8() call */
struct mem_call {
    uint32_t width; ///< WIDTH_8 or WIDTH_32
    uint32_t addr;  ///< target address
    uint32_t len;   ///< number of bytes
};

/** Record of the calls that reached the mock backend */
struct mock_stats {
    uint32_t calls;                    ///< number of calls
    uint32_t bad_calls;                ///< calls with an invalid request
    struct mem_call call[MAX_CALLS];   ///< the first MAX_CALLS calls
    uint32_t fail_at_call;             ///< call number that fails (1 = first), 0 = none
    enum stlink_error fail_category;   ///< category recorded for a failed call, STLINK_ERR_NONE for none
};


/* === Variables === */

static int32_t failures = 0;
static int32_t error_logs = 0;
static int32_t failure_logs = 0;      // debug messages about a failed write
static struct mock_stats stats;
static stlink_backend_t backend;
static stlink_t sl;
static uint8_t ram[RAM_SIZE];         // emulated memory
static uint8_t top[TOP_SIZE];
static uint8_t ram_ref[RAM_SIZE];     // expected content of the emulated memory
static uint8_t top_ref[TOP_SIZE];


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Initial content of the emulated target memory at an address.
  * @param  addr Target address
  * @retval The byte at @p addr
  */
static uint8_t pattern(uint32_t addr) {
    return ((uint8_t) ((addr * 7U) ^ (addr >> 8) ^ (addr >> 13)));
}

/**
  * @brief  Private Helper Function
  *         Byte of the emulated memory or of its expected content at an address.
  * @param  ref  0 for the emulated memory (ram, top), 1 for the expected content (ram_ref, top_ref)
  * @param  addr Target address
  * @retval Pointer to the byte, NULL if @p addr is not mapped
  * @note   The offset into the SRAM region has a variable of its own. Written as
  *         array + (addr - RAM_BASE), GCC 13 for 32 bit targets moves the
  *         constant to the array (array - RAM_BASE, an address outside of it)
  *         and reports that address with -Warray-bounds, although the offset
  *         is checked.
  */
static uint8_t *byte_at(int32_t ref, uint32_t addr) {
    uint32_t ram_offset = addr - RAM_BASE;

    if(addr >= RAM_BASE && ram_offset < RAM_SIZE) { return ((ref ? ram_ref : ram) + ram_offset); }

    if(addr >= TOP_BASE) { return ((ref ? top_ref : top) + (addr - TOP_BASE)); }

    return (NULL);
}

/**
  * @brief  Private Helper Function
  *         Check whether a range lies inside one of the emulated memory regions.
  * @param  addr Start address
  * @param  len  Number of bytes
  * @retval 1 if the range is writable, 0 otherwise
  */
static int32_t is_mapped(uint64_t addr, uint64_t len) {
    if(addr >= RAM_BASE && addr + len <= (uint64_t) RAM_BASE + RAM_SIZE) { return (1); }
    if(addr >= TOP_BASE && addr + len <= (uint64_t) TOP_BASE + TOP_SIZE) { return (1); }
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Fill the emulated memory and the expected content with the pattern.
  * @retval None
  */
static void reset_memory(void) {
    for(uint32_t i = 0; i < RAM_SIZE; i++) { ram[i] = pattern(RAM_BASE + i); }
    for(uint32_t i = 0; i < TOP_SIZE; i++) { top[i] = pattern(TOP_BASE + i); }

    memcpy(ram_ref, ram, sizeof(ram));
    memcpy(top_ref, top, sizeof(top));
}

/**
  * @brief  Private Helper Function
  *         Common part of the mock transfers: check and record the request,
  *         copy stlink_t::q_buf to the emulated memory.
  * @param  sl_   Pointer to the stlink context
  * @param  addr  Target address
  * @param  len   Number of bytes
  * @param  width WIDTH_8 or WIDTH_32
  * @retval 0 on success
  * @retval -1 for an invalid request, an injected error or an unmapped range
  *         (as a bus fault on the target); stats.fail_category is recorded for
  *         the last two, as the USB backend records STLINK_ERR_TARGET
  * @note   32 bit transfers must be word aligned, a multiple of 4 bytes long
  *         and must not cross a multiple of TAR_BLOCK; 8 bit transfers must
  *         not exceed the limit of _stlink_usb_write_mem8() (64 bytes, 512 with
  *         STLINK_F_HAS_RW8_512BYTES). After the transfer stlink_t::q_buf is
  *         overwritten, so that every transfer needs its data copied again.
  */
static int32_t mock_write(stlink_t *sl_, uint32_t addr, uint16_t len, uint32_t width) {
    uint32_t limit8 = (sl_->version.flags & STLINK_F_HAS_RW8_512BYTES) ? 512U : 64U;
    uint64_t end = (uint64_t) addr + len;

    if(stats.calls < MAX_CALLS) {
        stats.call[stats.calls].width = width;
        stats.call[stats.calls].addr = addr;
        stats.call[stats.calls].len = len;
    }

    stats.calls++;

    if(len == 0 || end > (uint64_t) UINT32_MAX + 1 ||
       (width == WIDTH_32 && (addr % 4 != 0 || len % 4 != 0 || len > TAR_BLOCK ||
                              addr / TAR_BLOCK != (addr + len - 1U) / TAR_BLOCK)) ||
       (width == WIDTH_8 && len > limit8)) {
        stats.bad_calls++;
        stlink_set_error(sl_, STLINK_ERR_PARAM);
        return (-1);
    }

    if(stats.fail_at_call == stats.calls || !is_mapped(addr, len)) {
        if(stats.fail_category != STLINK_ERR_NONE) { stlink_set_error(sl_, stats.fail_category); }

        return (-1);
    }

    for(uint32_t i = 0; i < len; i++) { *byte_at(0, addr + i) = sl_->q_buf[i]; }

    memset(sl_->q_buf, STALE_BYTE, len);
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_mem32.
  * @param  sl_  Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval see mock_write()
  */
static int32_t mock_write_mem32(stlink_t *sl_, uint32_t addr, uint16_t len) {
    return (mock_write(sl_, addr, len, WIDTH_32));
}

/**
  * @brief  Private Helper Function
  *         Mock of stlink_backend_t::write_mem8.
  * @param  sl_  Pointer to the stlink context
  * @param  addr Target address
  * @param  len  Number of bytes
  * @retval see mock_write()
  */
static int32_t mock_write_mem8(stlink_t *sl_, uint32_t addr, uint16_t len) {
    return (mock_write(sl_, addr, len, WIDTH_8));
}

/**
  * @brief  Private Helper Function
  *         Log handler: counts the error messages and the debug messages about a
  *         failed write, and keeps the output quiet.
  * @param  user    Not used
  * @param  level   Level of the message
  * @param  tag     Not used
  * @param  message Text of the message
  * @retval None
  * @note   The trace messages of the write functions at debug level start with
  *         "***"; every other debug message of stlink_write_mem() reports a
  *         failed write.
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
  *         Expected transfers of a write: computed per byte, independently of
  *         the loop of stlink_write_mem().
  * @param  addr  Start address
  * @param  len   Number of bytes, at least 1
  * @param  exp   Receives the transfers
  * @param  max   Size of @p exp
  * @retval Number of transfers, more than @p max if they do not fit
  * @note   A byte belongs to a 32 bit transfer if its whole word lies inside
  *         the range, else to an 8 bit transfer. A new transfer starts where
  *         the width changes, at a multiple of 4 for 8 bit transfers and at a
  *         multiple of TAR_BLOCK for 32 bit transfers.
  */
static uint32_t expected_calls(uint32_t addr, uint32_t len, struct mem_call *exp, uint32_t max) {
    uint64_t end = (uint64_t) addr + len;
    uint32_t n = 0;
    uint32_t last_width = 0;

    for(uint64_t a = addr; a < end; a++) {
        uint64_t word = a & ~(uint64_t) 3;
        uint32_t width = (word >= addr && word + 4 <= end) ? WIDTH_32 : WIDTH_8;
        uint32_t unit = (width == WIDTH_32) ? TAR_BLOCK : 4U;

        if(a == addr || width != last_width || a % unit == 0) {
            if(n < max) {
                exp[n].width = width;
                exp[n].addr = (uint32_t) a;
                exp[n].len = 0;
            }

            n++;
            last_width = width;
        }

        if(n <= max) { exp[n - 1].len++; }
    }

    return (n);
}

/**
  * @brief  Private Helper Function
  *         Compare the emulated memory with the expected content.
  * @retval 1 if equal, 0 otherwise
  */
static int32_t memory_as_expected(void) {
    return (memcmp(ram, ram_ref, sizeof(ram)) == 0 && memcmp(top, top_ref, sizeof(top)) == 0);
}

/**
  * @brief  Private Helper Function
  *         Write a range that has to succeed and check the transfers and the
  *         memory.
  * @param  addr Start address
  * @param  len  Number of bytes, at least 1
  * @retval None
  * @note   The buffer of the caller has exactly @p len bytes, so that
  *         AddressSanitizer reports any read behind it. The data differs from
  *         the initial memory content in every byte.
  */
static void check_write(uint32_t addr, uint32_t len) {
    static struct mem_call exp[MAX_CALLS];
    uint8_t *buf = malloc(len);
    uint8_t *copy = malloc(len);
    uint32_t n_exp;
    uint32_t i;

    CHECK(buf != NULL && copy != NULL);

    if(buf == NULL || copy == NULL) {
        free(buf);
        free(copy);
        return;
    }

    for(i = 0; i < len; i++) {
        buf[i] = (uint8_t) (pattern(addr + i) ^ 0x5AU ^ (uint8_t) i);

        if(buf[i] == pattern(addr + i)) { buf[i] ^= 0xFFU; }
    }

    memcpy(copy, buf, len);
    reset_memory();

    for(i = 0; i < len; i++) { *byte_at(1, addr + i) = buf[i]; }

    reset_stats(0);
    CHECK(stlink_write_mem(&sl, addr, buf, len) == 0);
    CHECK(stats.bad_calls == 0);
    CHECK(error_logs == 0);
    CHECK(failure_logs == 0);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_NONE);
    CHECK(memcmp(buf, copy, len) == 0);   // the buffer of the caller is not changed
    CHECK(memory_as_expected());          // exactly the range is written, with the data of buf

    n_exp = expected_calls(addr, len, exp, MAX_CALLS);
    CHECK(n_exp <= MAX_CALLS);
    CHECK(stats.calls == n_exp);

    for(i = 0; i < n_exp && i < stats.calls && i < MAX_CALLS; i++) {
        if(stats.call[i].width != exp[i].width || stats.call[i].addr != exp[i].addr ||
           stats.call[i].len != exp[i].len) {
            fprintf(stderr, "addr %#010x len %u: transfer %u is %u bit %#010x+%u, expected %u bit %#010x+%u\n",
                    addr, len, i, stats.call[i].width, stats.call[i].addr, stats.call[i].len,
                    exp[i].width, exp[i].addr, exp[i].len);
            failures++;
            break;
        }
    }

    free(copy);
    free(buf);
}

/**
  * @brief  Private Helper Function
  *         Write a range that has to fail at a given transfer: the transfers
  *         before it are written, none after it; the failure is logged once,
  *         at debug level only, and the category of the backend is kept.
  * @param  addr         Start address
  * @param  len          Number of bytes
  * @param  fail_at_call Call number of the backend that fails (1 = first), 0 = none
  * @param  n_calls      Number of backend calls expected until the failure
  * @retval None
  * @note   Each case runs twice: with a backend that records STLINK_ERR_TARGET
  *         and with one that records nothing (as the ST-LINK/V1 backend).
  */
static void check_fail(uint32_t addr, uint32_t len, uint32_t fail_at_call, uint32_t n_calls) {
    uint8_t *buf = malloc(len > 0 ? len : 1);

    CHECK(buf != NULL);

    if(buf == NULL) { return; }

    memset(buf, 0xA5, len > 0 ? len : 1);

    for(int32_t pass = 0; pass < 2; pass++) {
        reset_memory();
        reset_stats(fail_at_call);

        if(pass == 1) { stats.fail_category = STLINK_ERR_NONE; }

        CHECK(stlink_write_mem(&sl, addr, buf, len) == -1);
        CHECK(stats.calls == n_calls); // no further transfer after the failure
        CHECK(stats.bad_calls == 0);
        CHECK(error_logs == 0);
        CHECK(failure_logs == 1);
        CHECK(stlink_last_error(&sl) == (pass == 0 ? STLINK_ERR_TARGET : STLINK_ERR_NONE));

        // the transfers before the failed one were written, nothing else
        for(uint32_t i = 0; i + 1 < stats.calls && i < MAX_CALLS; i++) {
            for(uint32_t j = 0; j < stats.call[i].len; j++) {
                *byte_at(1, stats.call[i].addr + j) = 0xA5;
            }
        }

        CHECK(memory_as_expected());
    }

    free(buf);
}

/**
  * @brief  Private Helper Function
  *         Parameter checks: NULL pointers (logged as errors), length 0, end of
  *         the address space (logged at debug level only); NULL buffer and
  *         range recorded as STLINK_ERR_PARAM.
  * @retval None
  */
static void check_parameters(void) {
    static const struct { uint32_t addr; uint32_t len; } beyond[] = {
        { UINT32_MAX, 2 }, { TOP_BASE, TOP_SIZE + 1 }, { RAM_BASE, UINT32_MAX }, { 2, UINT32_MAX },
        { 0xFFFFFFFCU, 5 },
    };
    uint8_t buf[8];

    memset(buf, 0x11, sizeof(buf));
    reset_memory();

    reset_stats(0);
    CHECK(stlink_write_mem(NULL, RAM_BASE, buf, 4) == -1);
    CHECK(stlink_last_error(NULL) == STLINK_ERR_PARAM);
    CHECK(stlink_write_mem(&sl, RAM_BASE, NULL, 4) == -1);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_PARAM);
    stlink_clear_error(&sl);
    CHECK(stlink_write_mem(&sl, RAM_BASE, NULL, 0) == -1);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_PARAM);
    CHECK(stats.calls == 0);
    CHECK(error_logs == 3);

    // length 0: success without accessing the target, also at the last address
    reset_stats(0);
    CHECK(stlink_write_mem(&sl, RAM_BASE + 1, buf, 0) == 0);
    CHECK(stlink_write_mem(&sl, UINT32_MAX, buf, 0) == 0);
    CHECK(stats.calls == 0);
    CHECK(stlink_last_error(&sl) == STLINK_ERR_NONE);

    // beyond the 32 bit address space: rejected before any access
    reset_stats(0);

    for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(beyond); i++) {
        stlink_clear_error(&sl);
        CHECK(stlink_write_mem(&sl, beyond[i].addr, buf, beyond[i].len) == -1);
        CHECK(stlink_last_error(&sl) == STLINK_ERR_PARAM);
    }

    CHECK(stats.calls == 0);
    CHECK(error_logs == 0);
    CHECK(failure_logs == (int32_t) STLINK_ARRAY_SIZE(beyond));
    CHECK(memory_as_expected());
}

/**
  * @brief  Private Helper Function
  *         Ranges with all start alignments and lengths around the word, 8 bit
  *         limit (64, 512 bytes) and 1 KiB boundaries, with and without
  *         STLINK_F_HAS_RW8_512BYTES, also up to the end of the address space.
  * @retval None
  */
static void check_ranges(void) {
    static const uint32_t lengths[] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17,
        63, 64, 65, 66, 67, 68, 511, 512, 513, 514, 515, 516,
        TAR_BLOCK - 5, TAR_BLOCK - 4, TAR_BLOCK - 3, TAR_BLOCK - 2, TAR_BLOCK - 1,
        TAR_BLOCK, TAR_BLOCK + 1, TAR_BLOCK + 2, TAR_BLOCK + 3, TAR_BLOCK + 4,
        2 * TAR_BLOCK - 1, 2 * TAR_BLOCK, 2 * TAR_BLOCK + 1, 3 * TAR_BLOCK + 5,
        0x1800U - 1, 0x1800U, 0x1800U + 1, 20000,
    };
    static const uint32_t starts[] = { RAM_BASE + 0x400, RAM_BASE + 0x7F8 };
    static const uint32_t flags[] = { 0, STLINK_F_HAS_RW8_512BYTES };

    for(uint32_t f = 0; f < STLINK_ARRAY_SIZE(flags); f++) {
        sl.version.flags = flags[f];

        for(uint32_t s = 0; s < STLINK_ARRAY_SIZE(starts); s++) {
            for(uint32_t off = 0; off < 8; off++) {
                for(uint32_t i = 0; i < STLINK_ARRAY_SIZE(lengths); i++) {
                    check_write(starts[s] + off, lengths[i]);
                }
            }
        }
    }

    sl.version.flags = 0;

    check_write(RAM_BASE, RAM_SIZE);               // the whole SRAM, 64 transfers
    check_write(RAM_BASE + RAM_SIZE - 3, 3);        // up to the end of the SRAM
    check_write(RAM_BASE + 1, RAM_SIZE - 1);
    check_write(RAM_BASE + TAR_BLOCK - 4, 8);       // two 32 bit transfers across a boundary
    check_write(RAM_BASE + TAR_BLOCK - 2, 4);       // two 8 bit transfers across a boundary
    check_write(RAM_BASE + 3, 3);                   // no whole word: 1 and 2 bytes

    check_write(UINT32_MAX, 1);                     // the last byte of the address space
    check_write(UINT32_MAX - 2, 3);
    check_write(0xFFFFFFFCU, 4);                    // the last word
    check_write(TOP_BASE, TOP_SIZE);                // up to 2^32 exactly
    check_write(TOP_BASE + 3, TOP_SIZE - 3);
    check_write(TOP_BASE + 1, TOP_SIZE - 2);
}

/**
  * @brief  Private Helper Function
  *         Errors of the backend at every transfer of a write: the write stops
  *         at the failed transfer.
  * @retval None
  */
static void check_errors(void) {
    uint32_t addr = RAM_BASE + TAR_BLOCK - 7;       // 8 bit (3), 32 bit (4), 32 bit (1 KiB), 32 bit (8), 8 bit (2)
    uint32_t len = 3 + 4 + TAR_BLOCK + 8 + 2;

    for(uint32_t k = 1; k <= 5; k++) { check_fail(addr, len, k, k); }

    check_fail(RAM_BASE + 2, 1, 1, 1);             // a single 8 bit transfer
    check_fail(RAM_BASE + 4, 4, 1, 1);             // a single 32 bit transfer

    // a range that runs into unmapped memory: bus fault reported by the backend
    check_fail(RAM_BASE + RAM_SIZE - 2, 4, 0, 2);  // 8 bit transfer of 2 bytes, then 2 bytes unmapped
    check_fail(RAM_BASE + RAM_SIZE - 4, 8, 0, 2);  // 32 bit transfer, then one unmapped word
    check_fail(RAM_BASE - 1, 2, 0, 1);             // unmapped first byte
}

/**
  * @brief  Run all tests.
  * @retval 0 if all checks passed, 1 otherwise
  */
int main(void) {
    stlink_log_set_handler(log_handler, NULL);

    memset(&backend, 0, sizeof(backend));
    backend.write_mem32 = mock_write_mem32;
    backend.write_mem8 = mock_write_mem8;
    memset(&sl, 0, sizeof(sl));
    sl.backend = &backend;

    check_parameters();
    check_ranges();
    check_errors();

    if(failures != 0) {
        fprintf(stderr, "test-write_mem: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-write_mem: all checks passed\n");
    return (0);
}
