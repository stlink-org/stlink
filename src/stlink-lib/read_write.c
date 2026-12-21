/**
  ******************************************************************************
  * @file             read_write.c
  * @brief            Read and write operations
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "read_write.h"

#include "logging.h"
#include "stlink_error_internal.h"


/* Largest block that stlink_read_mem() reads with one stlink_read_mem32() call:
 * 6 KiB. The ST-LINK/V1 backend (sg_legacy.c) accepts at most 6 KiB, larger
 * reads can stall an ST-LINK/V2, and the library reads in blocks of this size
 * itself (check_file(), stlink_verify_write_flash(), stlink_fread()). st-server
 * passes the block to its local backend unchanged. */
#define STLINK_READ_MEM_BLOCK_SIZE 0x1800U

#if (STLINK_READ_MEM_BLOCK_SIZE > Q_BUF_LEN) || (STLINK_READ_MEM_BLOCK_SIZE % 4 != 0) || \
    (STLINK_READ_MEM_BLOCK_SIZE > 0xFFFFU)
#error "STLINK_READ_MEM_BLOCK_SIZE must be a multiple of 4 and fit stlink_t::q_buf and a uint16_t length"
#endif


// Endianness
// https://commandcenter.blogspot.com/2012/04/byte-order-fallacy.html
// These functions encode and decode little endian uint16 and uint32 values.

/**
 * @brief  Decode a little endian 16 bit value from a buffer.
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
uint16_t stlink_read_uint16(const unsigned char *c, const int32_t pt) {
    return ((uint16_t) c[pt]) | ((uint16_t) c[pt + 1] << 8);
}

/**
 * @brief  Encode a 16 bit value little endian into a buffer.
 * @param  buf destination, 2 bytes
 * @param  ui  the value
 * @retval None
 */
void stlink_write_uint16(unsigned char *buf, uint16_t ui) {
    buf[0] = (uint8_t) ui;
    buf[1] = (uint8_t) (ui >> 8);
}

/**
 * @brief  Decode a little endian 32 bit value from a buffer.
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
uint32_t stlink_read_uint32(const unsigned char *c, const int32_t pt) {
    return ((uint32_t) c[pt]) | ((uint32_t) c[pt + 1] << 8) |
           ((uint32_t) c[pt + 2] << 16) | ((uint32_t) c[pt + 3] << 24);
}

/**
 * @brief  Encode a 32 bit value little endian into a buffer.
 * @param  buf destination, 4 bytes
 * @param  ui  the value
 * @retval None
 */
void stlink_write_uint32(unsigned char *buf, uint32_t ui) {
    buf[0] = ui;
    buf[1] = ui >> 8;
    buf[2] = ui >> 16;
    buf[3] = ui >> 24;
}

/**
 * @brief  Decode a little endian 16 bit value from a buffer (deprecated name).
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_read_uint16().
 */
uint16_t read_uint16(const unsigned char *c, const int32_t pt) {
    return (stlink_read_uint16(c, pt));
}

/**
 * @brief  Encode a 16 bit value little endian into a buffer (deprecated name).
 * @param  buf destination, 2 bytes
 * @param  ui  the value
 * @retval None
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_write_uint16().
 */
void write_uint16(unsigned char *buf, uint16_t ui) {
    stlink_write_uint16(buf, ui);
}

/**
 * @brief  Decode a little endian 32 bit value from a buffer (deprecated name).
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_read_uint32().
 */
uint32_t read_uint32(const unsigned char *c, const int32_t pt) {
    return (stlink_read_uint32(c, pt));
}

/**
 * @brief  Encode a 32 bit value little endian into a buffer (deprecated name).
 * @param  buf destination, 4 bytes
 * @param  ui  the value
 * @retval None
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_write_uint32().
 */
void write_uint32(unsigned char *buf, uint32_t ui) {
    stlink_write_uint32(buf, ui);
}

int32_t stlink_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    int32_t ret;

    ret = sl->backend->read_debug32(sl, addr, data);
    if(!ret) {
        DLOG("*** stlink_read_debug32  %#010x at %#010x\n", *data, addr);
    }

    return (ret);
}

int32_t stlink_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data) {
    DLOG("*** stlink_write_debug32 %#010x to %#010x\n", data, addr);
    return sl->backend->write_debug32(sl, addr, data);
}

/**
  * @brief  Read a block of target memory into stlink_t::q_buf with 32 bit accesses.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address, word aligned
  * @param  len  Number of bytes, a multiple of 4
  * @retval 0 on success, -1 if @p len is no multiple of 4 or the read failed
  * @note   A length that is no multiple of 4 is recorded as STLINK_ERR_PARAM
  *         (see stlink_last_error()); the ST-LINK firmware returns wrong data
  *         for such a length.
  */
int32_t stlink_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    DLOG("*** stlink_read_mem32 ***\n");

    if(len % 4 != 0) { // !!! never ever: fw gives just wrong values
        ELOG("Data length doesn't have a 32 bit alignment: +%d byte.\n", len % 4);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    return (sl->backend->read_mem32(sl, addr, len));
}

/**
  * @brief  Read target memory of any length from any address into a buffer of
  *         the caller.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the first byte, no alignment needed
  * @param  buf  Receives @p len bytes
  * @param  len  Number of bytes; 0 returns 0 without accessing the target
  * @retval 0 on success or if @p len is 0
  * @retval -1 if @p sl or @p buf is NULL, if addr + len exceeds 2^32 or if a
  *         block cannot be read; @p buf then holds undefined data
  * @note   stlink_read_mem32() needs a word aligned address and a length that
  *         is a multiple of 4 (see its documentation and the alignment of the
  *         start address in stlink_verify_write_flash() and the gdb 'm' packet).
  *         Each block starts at the first byte still missing rounded down to a
  *         multiple of 4 and covers up to STLINK_READ_MEM_BLOCK_SIZE bytes from
  *         there, rounded up to a multiple of 4. Only the first block can start
  *         before the range: it is cut so that it ends on a block boundary,
  *         hence all further blocks start word aligned. Only the last block can
  *         end behind the range. Only the bytes of the range are copied, so
  *         nothing is written outside of buf[0..len-1].
  * @note   The range is checked with 64 bit arithmetic: addr + len may be 2^32
  *         at most. As 2^32 is a multiple of 4, rounding the end up never leaves
  *         the 32 bit address space, and a block never wraps around to address 0.
  * @note   A failed block ends the read at once with -1, a partial read is never
  *         reported as success.
  */
int32_t stlink_read_mem(stlink_t *sl, stm32_addr_t addr, uint8_t *buf, uint32_t len) {
    uint32_t done = 0; // bytes already copied to buf

    if(sl == NULL || buf == NULL) {
        ELOG("stlink_read_mem: device handle or buffer is NULL\n");
        return (-1);
    }

    DLOG("*** stlink_read_mem %u bytes from %#010x ***\n", len, addr);

    if((uint64_t) addr + len > (uint64_t) UINT32_MAX + 1) {
        ELOG("Read of %u bytes from %#010x exceeds the 32 bit address space\n", len, addr);
        return (-1);
    }

    while(done < len) {
        uint32_t next = addr + done;                   // first byte still missing, no overflow (checked above)
        uint32_t block_addr = next & ~(uint32_t) 3;    // word aligned start of the block
        uint32_t head = next - block_addr;             // bytes read before the range, 0 after the first block
        uint32_t copy_len = len - done;                // bytes of the range in this block
        uint32_t block_len;

        if(copy_len > STLINK_READ_MEM_BLOCK_SIZE - head) {
            copy_len = STLINK_READ_MEM_BLOCK_SIZE - head;
        }

        // head + copy_len <= STLINK_READ_MEM_BLOCK_SIZE, a multiple of 4: so is block_len
        block_len = (head + copy_len + 3) & ~(uint32_t) 3;

        if(stlink_read_mem32(sl, block_addr, (uint16_t) block_len) != 0) {
            ELOG("Failed to read %u bytes from %#010x\n", block_len, block_addr);
            return (-1);
        }

        memcpy(buf + done, sl->q_buf + head, copy_len);
        done += copy_len;
    }

    return (0);
}

/**
  * @brief  Write a block from stlink_t::q_buf to target memory with 32 bit accesses.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address, word aligned
  * @param  len  Number of bytes, a multiple of 4
  * @retval 0 on success, -1 if @p len is no multiple of 4 or the write failed
  * @note   A length that is no multiple of 4 is recorded as STLINK_ERR_PARAM
  *         (see stlink_last_error()).
  */
int32_t stlink_write_mem32(stlink_t *sl, uint32_t addr, uint16_t len) {
    DLOG("*** stlink_write_mem32 %u bytes to %#x\n", len, addr);

    if(len % 4 != 0) {
        ELOG("Data length doesn't have a 32 bit alignment: +%d byte.\n", len % 4);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    return (sl->backend->write_mem32(sl, addr, len));
}

int32_t stlink_write_mem8(stlink_t *sl, uint32_t addr, uint16_t len) {
    DLOG("*** stlink_write_mem8 ***\n");
    return (sl->backend->write_mem8(sl, addr, len));
}

int32_t stlink_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    DLOG("*** stlink_read_reg\n");
    DLOG(" (%d) ***\n", r_idx);

    if(r_idx > 20 || r_idx < 0) {
        ELOG("Register index must be in [0..20]\n");
        return (-1);
    }

    return (sl->backend->read_reg(sl, r_idx, regp));
}

int32_t stlink_write_reg(stlink_t *sl, uint32_t reg, int32_t idx) {
    DLOG("*** stlink_write_reg\n");
    return (sl->backend->write_reg(sl, reg, idx));
}

/**
  * @brief  Read a special or FPU register of the halted core.
  * @param  sl    Pointer to the stlink context
  * @param  r_idx 0x1C..0x1F: CONTROL, FAULTMASK, BASEPRI, PRIMASK (read together),
  *               0x20..0x3F: S0..S31, 0x40: FPSCR
  * @param  regp  Receives the value(s) in the matching field(s)
  * @retval 0 on success
  * @retval -1 on error, if @p r_idx is out of range or if the backend does not
  *         implement it
  * @note   read_unsupported_reg is optional in stlink_backend_t and NULL in the
  *         legacy ST-LINK/V1 backend, so it is checked before the call. A
  *         missing member is recorded as STLINK_ERR_UNSUPPORTED (see
  *         stlink_last_error()).
  */
int32_t stlink_read_unsupported_reg(stlink_t *sl, int32_t r_idx,
                                struct stlink_reg *regp) {
    int32_t r_convert;

    DLOG("*** stlink_read_unsupported_reg\n");
    DLOG(" (%d) ***\n", r_idx);

    /* Convert to values used by STM32_REG_DCRSR */
    if(r_idx >= 0x1C &&
        r_idx <= 0x1F) { // primask, basepri, faultmask, or control
        r_convert = 0x14;
    } else if(r_idx == 0x40) { // FPSCR
        r_convert = 0x21;
    } else if(r_idx >= 0x20 && r_idx < 0x40) {
        r_convert = 0x40 + (r_idx - 0x20);
    } else {
        ELOG("Register address must be in [0x1C..0x40]\n");
        return (-1);
    }

    if(sl->backend->read_unsupported_reg == NULL) {
        DLOG("reading special registers not supported by backend\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    return (sl->backend->read_unsupported_reg(sl, r_convert, regp));
}

/**
  * @brief  Write a special or FPU register of the halted core.
  * @param  sl    Pointer to the stlink context
  * @param  val   New value; for 0x1C..0x1F the 8 bit value is taken from bits 31..24
  * @param  r_idx Register index, as for stlink_read_unsupported_reg()
  * @param  regp  Scratch, receives the values read for 0x1C..0x1F
  * @retval 0 on success
  * @retval -1 on error, if @p r_idx is out of range or if the backend does not
  *         implement it
  * @note   write_unsupported_reg is optional in stlink_backend_t and NULL in the
  *         legacy ST-LINK/V1 backend, so it is checked before the call. A
  *         missing member is recorded as STLINK_ERR_UNSUPPORTED (see
  *         stlink_last_error()).
  */
int32_t stlink_write_unsupported_reg(stlink_t *sl, uint32_t val, int32_t r_idx,
                                 struct stlink_reg *regp) {
    int32_t r_convert;

    DLOG("*** stlink_write_unsupported_reg\n");
    DLOG(" (%d) ***\n", r_idx);

    /* Convert to values used by STM32_REG_DCRSR */
    if(r_idx >= 0x1C &&
        r_idx <= 0x1F) { /* primask, basepri, faultmask, or control */
        r_convert = r_idx; // the backend function handles this
    } else if(r_idx == 0x40) { // FPSCR
        r_convert = 0x21;
    } else if(r_idx >= 0x20 && r_idx < 0x40) {
        r_convert = 0x40 + (r_idx - 0x20);
    } else {
        ELOG("Register address must be in [0x1C..0x40]\n");
        return (-1);
    }

    if(sl->backend->write_unsupported_reg == NULL) {
        DLOG("writing special registers not supported by backend\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    return (sl->backend->write_unsupported_reg(sl, val, r_convert, regp));
}

int32_t stlink_read_all_regs(stlink_t *sl, struct stlink_reg *regp) {
    DLOG("*** stlink_read_all_regs ***\n");
    return (sl->backend->read_all_regs(sl, regp));
}

/**
  * @brief  Read CONTROL, FAULTMASK, BASEPRI, PRIMASK, FPSCR and S0..S31 of the
  *         halted core.
  * @param  sl   Pointer to the stlink context
  * @param  regp Receives the registers
  * @retval 0 on success
  * @retval -1 on error or if the backend does not implement it
  * @note   read_all_unsupported_regs is optional in stlink_backend_t and NULL in
  *         the legacy ST-LINK/V1 backend, so it is checked before the call. A
  *         missing member is recorded as STLINK_ERR_UNSUPPORTED (see
  *         stlink_last_error()).
  */
int32_t stlink_read_all_unsupported_regs(stlink_t *sl, struct stlink_reg *regp) {
    DLOG("*** stlink_read_all_unsupported_regs ***\n");

    if(sl->backend->read_all_unsupported_regs == NULL) {
        DLOG("reading special registers not supported by backend\n");
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    return (sl->backend->read_all_unsupported_regs(sl, regp));
}
