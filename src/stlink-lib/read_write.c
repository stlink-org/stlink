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


/* The transfers of stlink_read_mem() and stlink_write_mem() never cross a multiple of
 * this size. A MEM-AP only guarantees the automatic increment of the 10 least
 * significant bits of its transfer address register (TAR); whether bit 10 and above
 * are incremented is IMPLEMENTATION DEFINED (ARM IHI 0031G, ADIv5, C2.2.2). OpenOCD
 * splits the memory accesses of the ST-LINK in the same way (stlink_max_block_size()
 * in src/jtag/drivers/stlink_usb.c, 1 KiB unless a Cortex-M3/M4 is detected).
 * A transfer is therefore at most 1 KiB long: within the limits of all backends
 * (reads of the ST-LINK/V1 up to 6 KiB, larger reads can stall an ST-LINK/V2),
 * of stlink_t::q_buf and of the uint16_t length. st-server passes the transfer to
 * its local backend unchanged. */
#define STLINK_TAR_AUTOINCR_BLOCK 0x400U

#if (STLINK_TAR_AUTOINCR_BLOCK > Q_BUF_LEN) || (STLINK_TAR_AUTOINCR_BLOCK % 4 != 0) || \
    (STLINK_TAR_AUTOINCR_BLOCK > 0xFFFFU) || ((STLINK_TAR_AUTOINCR_BLOCK & (STLINK_TAR_AUTOINCR_BLOCK - 1)) != 0)
#error "STLINK_TAR_AUTOINCR_BLOCK must be a power of 2, a multiple of 4 and fit stlink_t::q_buf and a uint16_t length"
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
uint16_t stlink_buf_read_u16(const unsigned char *c, const int32_t pt) {
    return ((uint16_t) c[pt]) | ((uint16_t) c[pt + 1] << 8);
}

/**
 * @brief  Encode a 16 bit value little endian into a buffer.
 * @param  buf destination, 2 bytes
 * @param  ui  the value
 * @retval None
 */
void stlink_buf_write_u16(unsigned char *buf, uint16_t ui) {
    buf[0] = (uint8_t) ui;
    buf[1] = (uint8_t) (ui >> 8);
}

/**
 * @brief  Decode a little endian 32 bit value from a buffer.
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
uint32_t stlink_buf_read_u32(const unsigned char *c, const int32_t pt) {
    return ((uint32_t) c[pt]) | ((uint32_t) c[pt + 1] << 8) |
           ((uint32_t) c[pt + 2] << 16) | ((uint32_t) c[pt + 3] << 24);
}

/**
 * @brief  Encode a 32 bit value little endian into a buffer.
 * @param  buf destination, 4 bytes
 * @param  ui  the value
 * @retval None
 */
void stlink_buf_write_u32(unsigned char *buf, uint32_t ui) {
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
 * @note   Kept for binary and source compatibility with v1.9.0; the library uses the internal stlink_buf_read_u16().
 */
uint16_t read_uint16(const unsigned char *c, const int32_t pt) {
    return (stlink_buf_read_u16(c, pt));
}

/**
 * @brief  Encode a 16 bit value little endian into a buffer (deprecated name).
 * @param  buf destination, 2 bytes
 * @param  ui  the value
 * @retval None
 * @note   Kept for binary and source compatibility with v1.9.0; the library uses the internal stlink_buf_write_u16().
 */
void write_uint16(unsigned char *buf, uint16_t ui) {
    stlink_buf_write_u16(buf, ui);
}

/**
 * @brief  Decode a little endian 32 bit value from a buffer (deprecated name).
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_buf_read_u32().
 */
uint32_t read_uint32(const unsigned char *c, const int32_t pt) {
    return (stlink_buf_read_u32(c, pt));
}

/**
 * @brief  Encode a 32 bit value little endian into a buffer (deprecated name).
 * @param  buf destination, 4 bytes
 * @param  ui  the value
 * @retval None
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_buf_write_u32().
 */
void write_uint32(unsigned char *buf, uint32_t ui) {
    stlink_buf_write_u32(buf, ui);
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
  *         start address in stlink_verify_write_flash()).
  *         Each block starts at the first byte still missing rounded down to a
  *         multiple of 4 and ends at the next multiple of
  *         STLINK_TAR_AUTOINCR_BLOCK, or earlier at the end of the range rounded
  *         up to a multiple of 4. Only the first block can start before the
  *         range, all further blocks start on a multiple of
  *         STLINK_TAR_AUTOINCR_BLOCK. Only the last block can end behind the
  *         range. Only the bytes of the range are copied, so nothing is written
  *         outside of buf[0..len-1].
  * @note   The range is checked with 64 bit arithmetic: addr + len may be 2^32
  *         at most. As 2^32 is a multiple of 4, rounding the end up never leaves
  *         the 32 bit address space, and a block never wraps around to address 0.
  * @note   A failed block ends the read at once with -1, a partial read is never
  *         reported as success.
  * @note   A range beyond 2^32 and a failed block are logged at debug level only,
  *         the caller reports the failure: a debugger reads unreadable addresses
  *         in normal use (e.g. GDB above the initial stack pointer). A NULL
  *         @p sl or @p buf is a programming error and is logged as an error.
  * @note   A NULL @p buf and a range beyond 2^32 are recorded as STLINK_ERR_PARAM
  *         (see stlink_last_error()), as the invalid parameters of
  *         stlink_read_mem32(); a NULL @p sl has no handle to record on. A
  *         failed block keeps the category recorded by stlink_read_mem32() and
  *         the backend.
  */
int32_t stlink_read_mem(stlink_t *sl, stm32_addr_t addr, uint8_t *buf, uint32_t len) {
    uint32_t done = 0; // bytes already copied to buf

    if(sl == NULL || buf == NULL) {
        ELOG("stlink_read_mem: device handle or buffer is NULL\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    DLOG("*** stlink_read_mem %u bytes from %#010x ***\n", len, addr);

    if((uint64_t) addr + len > (uint64_t) UINT32_MAX + 1) {
        DLOG("Read of %u bytes from %#010x exceeds the 32 bit address space\n", len, addr);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    while(done < len) {
        uint32_t next = addr + done;                   // first byte still missing, no overflow (checked above)
        uint32_t block_addr = next & ~(uint32_t) 3;    // word aligned start of the block
        uint32_t head = next - block_addr;             // bytes read before the range, 0 after the first block
        uint32_t copy_len = len - done;                // bytes of the range in this block
        uint32_t room;                                 // bytes from block_addr to the next boundary
        uint32_t block_len;

        // a multiple of 4 from 4 to STLINK_TAR_AUTOINCR_BLOCK, as block_addr is word aligned
        room = STLINK_TAR_AUTOINCR_BLOCK - (block_addr & (STLINK_TAR_AUTOINCR_BLOCK - 1U));

        if(copy_len > room - head) {
            copy_len = room - head;
        }

        // head + copy_len <= room, a multiple of 4: so is block_len, the block ends on the boundary at the latest
        block_len = (head + copy_len + 3) & ~(uint32_t) 3;

        if(stlink_read_mem32(sl, block_addr, (uint16_t) block_len) != 0) {
            DLOG("Failed to read %u bytes from %#010x\n", block_len, block_addr);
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

/**
  * @brief  Write a buffer of the caller of any length to target memory at any
  *         address.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the first byte, no alignment needed
  * @param  buf  The @p len bytes to write
  * @param  len  Number of bytes; 0 returns 0 without accessing the target
  * @retval 0 on success or if @p len is 0
  * @retval -1 if @p sl or @p buf is NULL, if addr + len exceeds 2^32 or if a
  *         transfer fails
  * @note   Each transfer starts at the first byte still to write. While that
  *         byte is not word aligned, or fewer than 4 bytes are left, the bytes
  *         up to the next multiple of 4 (at most 3) are written with one
  *         stlink_write_mem8() call. Otherwise the whole words up to the next
  *         multiple of STLINK_TAR_AUTOINCR_BLOCK are written with one
  *         stlink_write_mem32() call. Only the bytes of the range are written.
  * @note   Whole words are written with 32 bit accesses and only the bytes
  *         outside of them with 8 bit accesses, as by the 'M' packet of
  *         st-util (gdb-server.c) and by OpenOCD (stlink_usb_write_ap_mem() in
  *         src/jtag/drivers/stlink_usb.c). The 8 bit transfers stay far below
  *         the limit of stlink_write_mem8(), which the USB backend checks
  *         (_stlink_usb_write_mem8(): 64 bytes, 512 with
  *         STLINK_F_HAS_RW8_512BYTES; the ST-LINK/V1 accepts 64 bytes).
  * @note   The range is checked with 64 bit arithmetic as in stlink_read_mem(),
  *         so no transfer wraps around to address 0.
  * @note   A failed transfer ends the write at once with -1. It is logged at
  *         debug level only, as a range beyond 2^32; the caller reports the
  *         failure, as for stlink_read_mem(). A NULL @p sl or @p buf is a
  *         programming error and is logged as an error.
  * @note   A NULL @p buf and a range beyond 2^32 are recorded as STLINK_ERR_PARAM
  *         (see stlink_last_error()); a NULL @p sl has no handle to record on. A
  *         failed transfer keeps the category recorded by stlink_write_mem32(),
  *         stlink_write_mem8() and the backend.
  */
int32_t stlink_write_mem(stlink_t *sl, stm32_addr_t addr, const uint8_t *buf, uint32_t len) {
    uint32_t done = 0; // bytes of buf already written

    if(sl == NULL || buf == NULL) {
        ELOG("stlink_write_mem: device handle or buffer is NULL\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    DLOG("*** stlink_write_mem %u bytes to %#010x ***\n", len, addr);

    if((uint64_t) addr + len > (uint64_t) UINT32_MAX + 1) {
        DLOG("Write of %u bytes to %#010x exceeds the 32 bit address space\n", len, addr);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    while(done < len) {
        uint32_t next = addr + done;   // first byte still to write, no overflow (checked above)
        uint32_t chunk = len - done;   // bytes of this transfer
        int32_t ret;

        if(next % 4 != 0 || chunk < 4) {
            // up to the next multiple of 4: 1 to 3 bytes with 8 bit accesses
            if(chunk > 4 - next % 4) {
                chunk = 4 - next % 4;
            }

            memcpy(sl->q_buf, buf + done, chunk);
            ret = stlink_write_mem8(sl, next, (uint16_t) chunk);
        } else {
            // whole words up to the next boundary, with 32 bit accesses
            uint32_t room = STLINK_TAR_AUTOINCR_BLOCK - (next & (STLINK_TAR_AUTOINCR_BLOCK - 1U));

            chunk &= ~(uint32_t) 3;

            if(chunk > room) {
                chunk = room;
            }

            memcpy(sl->q_buf, buf + done, chunk);
            ret = stlink_write_mem32(sl, next, (uint16_t) chunk);
        }

        if(ret != 0) {
            DLOG("Failed to write %u bytes to %#010x\n", chunk, next);
            return (-1);
        }

        done += chunk;
    }

    return (0);
}

/**
  * @brief  Read a core register of the halted core.
  * @param  sl    Pointer to the stlink context
  * @param  r_idx 0..15: R0..R15, 16: xPSR, 17: MSP, 18: PSP, 19, 20: see stlink_reg::rw
  * @param  regp  Receives the value in the field matching @p r_idx
  * @retval 0 on success, -1 on error or if @p r_idx is out of range
  * @note   An index out of range is recorded as STLINK_ERR_PARAM (see
  *         stlink_last_error()).
  */
int32_t stlink_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    DLOG("*** stlink_read_reg\n");
    DLOG(" (%d) ***\n", r_idx);

    if(r_idx > 20 || r_idx < 0) {
        ELOG("Register index must be in [0..20]\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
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
  *         missing member is recorded as STLINK_ERR_UNSUPPORTED, an index out
  *         of range as STLINK_ERR_PARAM (see stlink_last_error()).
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
        stlink_set_error(sl, STLINK_ERR_PARAM);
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
  *         missing member is recorded as STLINK_ERR_UNSUPPORTED, an index out
  *         of range as STLINK_ERR_PARAM (see stlink_last_error()).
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
        stlink_set_error(sl, STLINK_ERR_PARAM);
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
