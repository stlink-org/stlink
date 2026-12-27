/**
  ******************************************************************************
  * @file             read_write.h
  * @brief            Read and write operations
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef READ_WRITE_H
#define READ_WRITE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "stlink.h"
#include "stlink_backend.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/** @cond STLINK_INTERNAL */
/**
 * @addtogroup api_internal
 * @{
 */

/**
 * @brief  Decode a little endian 16 bit value from a buffer.
 * @note   Internal helper of the library (USB command encoding), not exported.
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
STLINK_LOCAL
uint16_t stlink_buf_read_u16(const unsigned char *c, const int32_t pt);

/**
 * @brief  Encode a 16 bit value little endian into a buffer.
 * @note   Internal helper of the library (USB command encoding), not exported.
 * @param  buf destination, 2 bytes
 * @param  ui  the value
 */
STLINK_LOCAL
void stlink_buf_write_u16(unsigned char *buf, uint16_t ui);

/** @} */
/** @endcond */

/**
 * @addtogroup api_util
 * @{
 */

/**
 * @brief  Decode a little endian 32 bit value from a buffer, e.g. from stlink_t::q_buf after stlink_read_mem32().
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
STLINK_API
uint32_t stlink_buf_read_u32(const unsigned char *c, const int32_t pt);

/**
 * @brief  Encode a 32 bit value little endian into a buffer, e.g. into stlink_t::q_buf before stlink_write_mem32().
 * @param  buf destination, 4 bytes
 * @param  ui  the value
 */
STLINK_API
void stlink_buf_write_u32(unsigned char *buf, uint32_t ui);

/** @} */

/**
 * @brief  Decode a little endian 16 bit value from a buffer.
 * @deprecated Internal helper, no longer part of the public API.
 * @ingroup api_legacy
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
STLINK_DEPRECATED("internal helper, no longer part of the public API")
STLINK_API
uint16_t read_uint16(const unsigned char *c, const int32_t pt);

/**
 * @brief  Encode a 16 bit value little endian into a buffer.
 * @deprecated Internal helper, no longer part of the public API.
 * @ingroup api_legacy
 * @param  buf destination, 2 bytes
 * @param  ui  the value
 */
STLINK_DEPRECATED("internal helper, no longer part of the public API")
STLINK_API
void write_uint16(unsigned char *buf, uint16_t ui);

/**
 * @brief  Decode a little endian 32 bit value from a buffer.
 * @deprecated Use stlink_buf_read_u32().
 * @ingroup api_legacy
 * @param  c  buffer
 * @param  pt offset of the value in @p c
 * @retval the value
 */
STLINK_DEPRECATED("use stlink_buf_read_u32()")
STLINK_API
uint32_t read_uint32(const unsigned char *c, const int32_t pt);

/**
 * @brief  Encode a 32 bit value little endian into a buffer.
 * @deprecated Use stlink_buf_write_u32().
 * @ingroup api_legacy
 * @param  buf destination, 4 bytes
 * @param  ui  the value
 */
STLINK_DEPRECATED("use stlink_buf_write_u32()")
STLINK_API
void write_uint32(unsigned char *buf, uint32_t ui);

/**
 * @addtogroup api_memory
 * @{
 */

/**
 * Read a 32 bit word from the target.
 *
 * Suited for registers (core debug, peripherals, flash controller). For blocks
 * of memory use stlink_read_mem32() or stlink_read_mem().
 *
 * @note On targets whose CPU is on access port 1 (e.g. STM32H5) and for secure
 *       addresses the USB backend reads through the memory path, so a failed
 *       access on the target is reported as for stlink_read_mem32().
 *
 * @param sl   device handle
 * @param addr address, word aligned
 * @param data receives the word
 * @return     0 on success, -1 on error
 */
STLINK_API
int32_t stlink_read_debug32(stlink_t *sl, uint32_t addr, uint32_t *data);

/**
 * Write a 32 bit word to the target.
 * @param sl   device handle
 * @param addr address, word aligned
 * @param data the word
 * @return     0 on success, -1 on error
 */
STLINK_API
int32_t stlink_write_debug32(stlink_t *sl, uint32_t addr, uint32_t data);

/**
 * Read a block of target memory into stlink_t::q_buf.
 *
 * The data is placed at the start of stlink_t::q_buf and stays valid until the
 * next operation on the device.
 *
 * @note The USB backend queries the status of the access after the data has
 *       been received (one more USB round trip per block): after a bus or
 *       access port fault the function returns -1, the data is undefined.
 *       The ST-LINK/V1 does not report this status.
 * @note If the status is a WAIT answer of the debug or access port, the USB
 *       backend repeats the whole transfer, up to 8 times, after 1, 2, 4, ...
 *       128 ms; a WAIT that remains is a failed access. The same applies to
 *       stlink_write_mem32() and stlink_write_mem8().
 *
 * To read into a buffer of the application, from any address and with any
 * length, use stlink_read_mem().
 *
 * @param sl   device handle
 * @param addr address, word aligned
 * @param len  number of bytes, a multiple of 4. Keep blocks at 6 KiB or below:
 *             larger reads can stall an ST-LINK/V2. Never above Q_BUF_LEN.
 * @return     0 on success, -1 on a transport error, a failed access on the
 *             target or if @p len is not a multiple of 4
 */
STLINK_API
int32_t stlink_read_mem32(stlink_t *sl, uint32_t addr, uint16_t len);

/**
 * @brief  Read target memory of any length from any address into a buffer of the caller.
 *
 * Splits the range into blocks for stlink_read_mem32() and copies the bytes of
 * the range to @p buf. Each block is checked as described for
 * stlink_read_mem32(), so a failed access on the target is detected (except
 * with an ST-LINK/V1).
 *
 * @note   stlink_read_mem32() needs a word aligned address and a length that is a
 *         multiple of 4. The first block therefore starts at @p addr rounded down
 *         to a multiple of 4 and the last one ends at @p addr + @p len rounded up
 *         to a multiple of 4: up to 3 bytes before and up to 3 bytes behind the
 *         range are read on the target, but not copied to @p buf. At the edge of
 *         a memory region or a peripheral this can cause a bus fault, so the call
 *         fails although the range itself is readable. A range that starts and
 *         ends on a multiple of 4 is read exactly.
 * @note   No block crosses a multiple of 1 KiB, so a block is at most 1 KiB long:
 *         a MEM-AP only guarantees the automatic address increment within such a
 *         range (ADIv5). This is within the limits of all backends (USB,
 *         ST-LINK/V1, st-server). All accesses are 32 bit wide: registers that only
 *         allow 8 or 16 bit accesses cannot be read this way.
 * @note   The data passes through stlink_t::q_buf, whose content is overwritten.
 * @note   A failed read is logged at debug level only, the caller reports it: a
 *         debugger reads unreadable addresses in normal use (e.g. GDB above the
 *         initial stack pointer). A NULL @p sl or @p buf is logged as an error.
 * @note   The category of a failure (stlink_last_error()): STLINK_ERR_PARAM for a
 *         NULL @p buf or a range beyond the 32 bit address space; for a block that
 *         cannot be read the category recorded by stlink_read_mem32() and the
 *         backend, e.g. STLINK_ERR_TRANSPORT or STLINK_ERR_TARGET (the
 *         ST-LINK/V1 and the server side of st-server record none, see
 *         stlink_last_error()).
 * @note   stlink_write_mem() is the counterpart for writes.
 * @param  sl   device handle
 * @param  addr address of the first byte, no alignment needed
 * @param  buf  receives @p len bytes; nothing is written outside of them
 * @param  len  number of bytes; 0 returns 0 without accessing the target
 * @retval 0  on success, or if @p len is 0
 * @retval -1 if @p sl or @p buf is NULL, if the range ends beyond the 32 bit address
 *            space (@p addr + @p len > 2^32) or if a block cannot be read; the
 *            content of @p buf is then undefined, also if some blocks were read
 */
STLINK_API
int32_t stlink_read_mem(stlink_t *sl, stm32_addr_t addr, uint8_t *buf, uint32_t len);

/**
 * Write a block from stlink_t::q_buf to target memory with 32 bit accesses.
 *
 * Copy the data to the start of stlink_t::q_buf before the call. Does not
 * program flash; see the @ref api_flash functions for that. As for
 * stlink_read_mem32() the USB backend queries the status of the access on the
 * target afterwards and repeats a transfer answered with WAIT.
 *
 * To write from a buffer of the application, to any address and with any
 * length, use stlink_write_mem().
 *
 * @param sl   device handle
 * @param addr address, word aligned
 * @param len  number of bytes, a multiple of 4, at most Q_BUF_LEN
 * @return     0 on success, -1 on error or if @p len is not a multiple of 4
 */
STLINK_API
int32_t stlink_write_mem32(stlink_t *sl, uint32_t addr, uint16_t len);

/**
 * Write a block from stlink_t::q_buf to target memory with 8 bit accesses.
 *
 * For data that is not a multiple of 4 bytes or not word aligned. Copy the data
 * to the start of stlink_t::q_buf before the call. As for stlink_write_mem32()
 * the USB backend queries the status of the access on the target afterwards
 * (not reported by the ST-LINK/V1).
 *
 * stlink_write_mem() writes from a buffer of the application and takes care of
 * the limit of @p len.
 *
 * @param sl   device handle
 * @param addr address
 * @param len  number of bytes: at most 64, or 512 with STLINK_F_HAS_RW8_512BYTES
 *             (STLINK-V3 from firmware J6); not checked by the legacy ST-LINK/V1 backend
 * @return     0 on success, -1 on a transport error, a failed access on the
 *             target or if @p len exceeds the limit
 */
STLINK_API
int32_t stlink_write_mem8(stlink_t *sl, uint32_t addr, uint16_t len);

/**
 * @brief  Write a buffer of the caller of any length to target memory at any address.
 *
 * The counterpart of stlink_read_mem(). Splits the range into transfers of
 * stlink_write_mem32() and stlink_write_mem8() and copies the data of each
 * transfer from @p buf to stlink_t::q_buf. Each transfer is checked as described
 * for stlink_write_mem32() and stlink_write_mem8(), so a failed access on the
 * target is detected (except with an ST-LINK/V1). Does not program flash; see
 * the @ref api_flash functions for that.
 *
 * @note   Only the bytes of the range are written. Every whole word of the range
 *         (4 bytes from a multiple of 4) is written with a 32 bit access by
 *         stlink_write_mem32(). The bytes before the first and behind the last
 *         multiple of 4 in the range (at most 3 each) are written with 8 bit
 *         accesses by stlink_write_mem8(), one transfer each. A range that
 *         starts and ends on a multiple of 4 is written with 32 bit accesses
 *         only; 16 bit accesses are not used. The transfers are done in
 *         ascending order of the addresses.
 * @note   No transfer crosses a multiple of 1 KiB, so a stlink_write_mem32()
 *         transfer is at most 1 KiB long: a MEM-AP only guarantees the automatic
 *         address increment within such a range (ADIv5). The stlink_write_mem8()
 *         transfers are at most 3 bytes long, below the limit of 64 or 512 bytes.
 * @note   The data passes through stlink_t::q_buf, whose content is overwritten.
 * @note   A failed transfer is logged at debug level only, the caller reports
 *         it, as for stlink_read_mem(). A NULL @p sl or @p buf is logged as an
 *         error.
 * @note   The category of a failure (stlink_last_error()): STLINK_ERR_PARAM for a
 *         NULL @p buf or a range beyond the 32 bit address space; for a failed
 *         transfer the category recorded by stlink_write_mem32(),
 *         stlink_write_mem8() and the backend, e.g. STLINK_ERR_TRANSPORT or
 *         STLINK_ERR_TARGET (the ST-LINK/V1 and the server side of st-server
 *         record none, see stlink_last_error()).
 * @param  sl   device handle
 * @param  addr address of the first byte, no alignment needed
 * @param  buf  the @p len bytes to write; not changed
 * @param  len  number of bytes; 0 returns 0 without accessing the target
 * @retval 0  on success, or if @p len is 0
 * @retval -1 if @p sl or @p buf is NULL, if the range ends beyond the 32 bit address
 *            space (@p addr + @p len > 2^32) or if a transfer fails; the transfers
 *            before the failed one were done, none after it, so the content of
 *            the range on the target is then undefined
 */
STLINK_API
int32_t stlink_write_mem(stlink_t *sl, stm32_addr_t addr, const uint8_t *buf, uint32_t len);

/**
 * Read a core register of the halted core.
 * @param sl    device handle
 * @param r_idx 0..15: R0..R15, 16: xPSR, 17: MSP, 18: PSP, 19, 20: see stlink_reg::rw
 * @param regp  receives the value in the field matching @p r_idx; other fields are not changed
 * @return      0 on success, -1 on error or if @p r_idx is out of range
 */
STLINK_API
int32_t stlink_read_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp);

/**
 * Write a core register of the halted core.
 * @param sl  device handle
 * @param reg new value
 * @param idx register index, as for stlink_read_reg() (15 = PC)
 * @return    0 on success, -1 on error
 */
STLINK_API
int32_t stlink_write_reg(stlink_t *sl, uint32_t reg, int32_t idx);

/**
 * Read a special or FPU register of the halted core.
 *
 * These registers are not covered by the register commands of the ST-LINK
 * firmware and are accessed through DCRSR/DCRDR (ARMv7-M ARM, C1.6). The
 * register numbering is the one of GDB for Cortex-M targets with FPU.
 *
 * @param sl    device handle
 * @param r_idx 0x1c: CONTROL, 0x1d: FAULTMASK, 0x1e: BASEPRI, 0x1f: PRIMASK
 *              (all four are read together), 0x20..0x3f: S0..S31, 0x40: FPSCR
 * @param regp  receives the value(s) in the matching field(s) of struct stlink_reg
 * @return      0 on success, -1 on error, if @p r_idx is out of range or if the
 *              backend does not implement it (see stlink_write_unsupported_reg())
 */
STLINK_API
int32_t stlink_read_unsupported_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp);

/**
 * Write a special or FPU register of the halted core.
 *
 * Uses DCRSR/DCRDR, see stlink_read_unsupported_reg(). CONTROL, FAULTMASK,
 * BASEPRI and PRIMASK share one register: the other three are read first and
 * written back unchanged.
 *
 * Not implemented by the legacy ST-LINK/V1 backend (stlink_v1_open()); the call
 * then returns -1. The same applies to stlink_read_unsupported_reg() and
 * stlink_read_all_unsupported_regs().
 *
 * @param sl    device handle
 * @param value new value; for 0x1c..0x1f the 8 bit value is taken from bits 31..24
 * @param r_idx register index, as for stlink_read_unsupported_reg()
 * @param regp  scratch, receives the values read for 0x1c..0x1f
 * @return      0 on success, -1 on error, if @p r_idx is out of range or if the
 *              backend does not implement it
 */
STLINK_API
int32_t stlink_write_unsupported_reg(stlink_t *sl, uint32_t value, int32_t r_idx, struct stlink_reg *regp);

/**
 * Read R0..R15, xPSR, MSP, PSP and the registers 19 and 20 of the halted core.
 * @param sl   device handle
 * @param regp receives the registers
 * @return     0 on success, -1 on error
 */
STLINK_API
int32_t stlink_read_all_regs(stlink_t *sl, struct stlink_reg *regp);

/**
 * Read CONTROL, FAULTMASK, BASEPRI, PRIMASK, FPSCR and S0..S31 of the halted core.
 * @param sl   device handle
 * @param regp receives the registers
 * @return     0 on success, -1 on error or if the backend does not implement it
 *             (see stlink_write_unsupported_reg())
 */
STLINK_API
int32_t stlink_read_all_unsupported_regs(stlink_t *sl, struct stlink_reg *regp);

/** @} */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // READ_WRITE_H
