/**
  ******************************************************************************
  * @file             option_bytes.h
  * @brief            Read and write option bytes and option control registers
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef OPTION_BYTES_H
#define OPTION_BYTES_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "stlink.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/** @cond STLINK_INTERNAL */
/**
 * @addtogroup api_internal
 * @{
 */

/**
 * @name Family specific option byte access
 * Implementations behind the generic option byte functions (stlink_read_option_bytes32()
 * etc.), which select them by stlink_t::flash_type or stlink_t::chip_id. Each one reads
 * a 32 bit option byte or option control register of one device family into
 * @p option_byte and returns 0 on success, -1 on error.
 */
/** @{ */
/** STM32F0/F1/F3: read FLASH_OBR. */
int32_t stlink_read_option_control_register_f0(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_bytes_f0(stlink_t *sl, stm32_addr_t addr, uint8_t* base, uint32_t len);
// static int32_t stlink_write_option_control_register_f0(stlink_t *sl, uint32_t option_cr);
/** STM32F2: read FLASH_OPTCR. */
int32_t stlink_read_option_control_register_f2(stlink_t *sl, uint32_t *option_byte);
/** STM32F2: read the option bytes (FLASH_OPTCR). */
int32_t stlink_read_option_bytes_f2(stlink_t *sl, uint32_t *option_byte);
/** STM32F4: read FLASH_OPTCR. */
int32_t stlink_read_option_control_register_f4(stlink_t *sl, uint32_t *option_byte);
/** STM32F4: read the option bytes (FLASH_OPTCR). */
int32_t stlink_read_option_bytes_f4(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_bytes_f4(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
/** STM32F7: read the option bytes (last word of the option byte area; -1 if stlink_t::option_size is below 4). */
int32_t stlink_read_option_bytes_f7(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_bytes_f7(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
/** STM32F7: read FLASH_OPTCR. */
int32_t stlink_read_option_control_register_f7(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_control_register_f7(stlink_t *sl, uint32_t option_cr);
/** STM32F7: read FLASH_OPTCR1. */
int32_t stlink_read_option_control_register1_f7(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_control_register1_f7(stlink_t *sl, uint32_t option_cr1);
/** STM32F7: read the boot address option bytes (FLASH_OPTCR1). */
int32_t stlink_read_option_bytes_boot_add_f7(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_bytes_boot_add_f7(stlink_t *sl, uint32_t option_byte_boot_add);
/** STM32G0/G4: read FLASH_OPTR. */
int32_t stlink_read_option_control_register_gx(stlink_t *sl, uint32_t *option_byte);
/** STM32G0/G4: read the option bytes (FLASH_OPTR). */
int32_t stlink_read_option_bytes_gx(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_bytes_gx(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
// static int32_t stlink_write_option_bytes_h7(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
// static int32_t stlink_write_option_bytes_l0(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
// static int32_t stlink_write_option_bytes_l4(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
// static int32_t stlink_write_option_bytes_wb(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);
/** STM32WB/WL: read FLASH_OPTR. */
int32_t stlink_read_option_control_register_wb(stlink_t *sl, uint32_t *option_byte);
// static int32_t stlink_write_option_control_register_wb(stlink_t *sl, uint32_t option_cr);
/** All other devices: read the 32 bit word at stlink_t::option_base. */
int32_t stlink_read_option_bytes_generic(stlink_t *sl, uint32_t *option_byte);
/** @} */

/** @} */
/** @endcond */

/**
 * @addtogroup api_option_bytes
 * @{
 */

/**
 * Write option bytes.
 *
 * Unlocks the flash and the option bytes, programs them with the procedure of
 * the device family and locks both again. On STM32C0, U0, F0, F1, F3, G0, G4, L0,
 * L1, L4, L5, U5, WB and WL the option bytes are then reloaded (OBL_LAUNCH),
 * which resets the target; on F2, F4, F7 and H7 they take effect at the next reset.
 *
 * Supported families: STM32C0, U0 (as C0), C5, F0, F1, F2, F3, F4, F7, G0, G4, H5, H7, L0,
 * L1, L4, L5, U3, U5, WB, WL, if the chip description defines the option bytes
 * (stlink_t::option_base not 0; not the case for some devices). The range
 * @p addr, @p len has to lie inside the option byte area, and its handling
 * differs per family: STM32C0/U0, F2, F4, G0, G4 and L4 write only the first 32 bit
 * word of @p base to the option register, so @p addr has to be
 * stlink_t::option_base and @p len at least 4; STM32F7 writes one 32 bit word at
 * a word aligned @p addr; STM32H7, L0, L1, L5, U3, U5, WB and WL write whole
 * 32 bit words from a word aligned @p addr; STM32F0/F1/F3 require @p addr =
 * 0x1FFFF800 and at least 12 bytes. Another range is rejected before any option
 * byte is written (STLINK_ERR_PARAM, see stlink_last_error()). On STM32H5 and
 * C5 the first 32 bit word, at stlink_t::option_base, is programmed through
 * FLASH_OPTSR_PRG; a value that changes PRODUCT_STATE (H5) or RDP_LEVEL (C5) in
 * bits 15:8 is refused, and the device should be reset afterwards.
 *
 * @warning Wrong option bytes can lock the device permanently (read
 *          protection level 2, write protection, boot configuration).
 *
 * @param sl   device handle
 * @param addr address of the first option byte to write, inside the option byte area
 *             (stlink_t::option_base, stlink_t::option_size)
 * @param base option byte values, in the layout of the memory mapped option bytes
 * @param len  number of bytes
 * @return     0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_write_option_bytes(stlink_t *sl, stm32_addr_t addr, uint8_t *base, uint32_t len);

/**
 * Write option bytes from a binary file.
 *
 * As stlink_write_option_bytes(), for a file. Reports the file to the progress
 * handler (STLINK_PROGRESS_FILE).
 *
 * The core is not started: the option byte area holds no vector table. Some
 * families load the new option bytes only at the next reset (STM32F2/F4, F7,
 * H5, C5), so reset the device afterwards (st-flash does).
 *
 * @param sl   device handle
 * @param path binary file
 * @param addr address of the first option byte to write
 * @return     0 on success, -1 on error
 */
STLINK_API
int32_t stlink_fwrite_option_bytes(stlink_t *sl, const char *path, stm32_addr_t addr);

/**
 * Read the option control register.
 * Supported families: STM32C0, U0 (as C0), F0, F1, F3, F7, L5, U3, U5, WB, WL.
 * @param sl          device handle
 * @param option_byte receives the register value
 * @return            0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_read_option_control_register32(stlink_t *sl, uint32_t *option_byte);

/**
 * Write the option control register.
 * Supported families: STM32C0, U0 (as C0), F0, F1, F3, F7, L5, U3, U5, WB, WL.
 * Unlocks and locks the flash and the option bytes.
 * @param sl        device handle
 * @param option_cr new register value
 * @return          0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_write_option_control_register32(stlink_t *sl, uint32_t option_cr);

/**
 * Read the option control register 1 (STM32F7 and STM32F42x/F43x/F469/F479 only).
 * @param sl          device handle
 * @param option_byte receives the register value
 * @return            0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_read_option_control_register1_32(stlink_t *sl, uint32_t *option_byte);

/**
 * Write the option control register 1 (STM32F7 and STM32F42x/F43x/F469/F479 only).
 * Unlocks and locks the flash and the option bytes. On STM32F4 the option bytes
 * of bank 1 (FLASH_OPTCR) are programmed again with their current value, because
 * both banks can only be updated together.
 * @param sl         device handle
 * @param option_cr1 new register value
 * @return           0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_write_option_control_register1_32(stlink_t *sl, uint32_t option_cr1);

/**
 * Read the option control register 2 (STM32F72x/F73x only), which holds the
 * PCROP option bytes.
 * @param sl          device handle
 * @param option_byte receives the register value
 * @return            0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_read_option_control_register2_32(stlink_t *sl, uint32_t *option_byte);

/**
 * Write the option control register 2 (STM32F72x/F73x only).
 * Unlocks and locks the flash and the option bytes. The option bytes of
 * FLASH_OPTCR are programmed again with their current value, because its
 * start bit triggers the programming.
 *
 * @warning Wrong option bytes can lock flash sectors against reading (PCROP).
 *
 * @param sl         device handle
 * @param option_cr2 new register value
 * @return           0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_write_option_control_register2_32(stlink_t *sl, uint32_t option_cr2);

/**
 * Read the main option byte word.
 *
 * Selected by chip id: the option register for STM32C0, F2, F4 (chip ids 0x413
 * and 0x421), G0 (categories 1 and 2), G4 and U0, the 32 bit word at
 * stlink_t::option_base for all other devices.
 *
 * @param sl          device handle
 * @param option_byte receives the value
 * @return            0 on success, -1 on error or if the device has no option bytes
 */
STLINK_API
int32_t stlink_read_option_bytes32(stlink_t *sl, uint32_t* option_byte);

/**
 * Write the 32 bit option byte word at stlink_t::option_base.
 * Shorthand for stlink_write_option_bytes() with 4 bytes, so it fails on
 * STM32F0/F1/F3, which require at least 12 bytes.
 * @param sl          device handle
 * @param option_byte new value
 * @return            0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_write_option_bytes32(stlink_t *sl, uint32_t option_byte);

/**
 * Read the boot address option bytes (STM32F7 only).
 * @param sl          device handle
 * @param option_byte receives the value
 * @return            0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_read_option_bytes_boot_add32(stlink_t *sl, uint32_t* option_byte);

/**
 * Write the boot address option bytes (STM32F7 only).
 * Unlocks and locks the flash and the option bytes.
 * @param sl                    device handle
 * @param option_bytes_boot_add new value
 * @return                      0 on success, -1 on error or for an unsupported device
 */
STLINK_API
int32_t stlink_write_option_bytes_boot_add32(stlink_t *sl, uint32_t option_bytes_boot_add);

/** @} */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // OPTION_BYTES_H
