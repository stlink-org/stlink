/**
  ******************************************************************************
  * @file             calculate.h
  * @brief            Calculation of sector numbers and pages
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef CALCULATE_H
#define CALCULATE_H

#include <stdint.h>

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
 * @brief  Sector number of a flash address on STM32F2/F4 with the layout of the
 *         2 MiB dual-bank devices.
 * @deprecated Wrong for devices with another flash layout: the address alone
 *         does not tell the layout of the device. No longer used by the
 *         library; kept with the signature and the behaviour of v1.9.0 for
 *         binary compatibility.
 * @note   Sectors of 16, 64 and 128 KiB; an address from 1 MiB on is taken as
 *         bank 2, starting with sector 12. The result is wrong for devices with
 *         another layout, e.g. the single-bank STM32F413/F423 and devices with
 *         1 MiB in dual-bank mode.
 * @param  flashaddr address inside the flash
 * @retval sector number
 */
uint32_t calculate_F4_sectornum(uint32_t flashaddr);

/**
 * @brief  Sector number of a flash address on STM32F2/F4 (sectors of 16, 64 and 128 KiB).
 * @note   Library internal, not exported (new in v1.9.1).
 *         Single-bank flash is numbered without a gap from sector 0. With two
 *         banks (CHIP_F_HAS_DUAL_BANK set) bank 2 starts at half the flash size
 *         with sector 12, also when bank 1 ends with sector 7 on 1 MiB devices.
 * @param  sl device handle
 * @param  flashaddr address inside the flash
 * @retval sector number
 */
STLINK_LOCAL
uint32_t calculate_F4_device_sectornum(stlink_t *sl, uint32_t flashaddr);

/**
 * @brief  Sector number of a flash address on STM32F7 with the single-bank layout.
 * @deprecated Wrong for F76x/F77x in dual-bank mode: the address alone does
 *         not tell the bank mode of the device. No longer used by the library;
 *         kept with the signature and the behaviour of v1.9.0 for binary
 *         compatibility.
 * @note   Sectors of 32, 128 and 256 KiB, numbered 0 to 11.
 * @param  flashaddr address inside the flash
 * @retval sector number
 */
uint32_t calculate_F7_sectornum(uint32_t flashaddr);

/**
 * @brief  Sector number of a flash address on STM32F7 devices.
 * @note   Library internal, not exported (new in v1.9.1).
 *         Single-bank layout: sectors of 32, 128 and 256 KiB, numbered 0 to 11.
 *         F76x/F77x in dual-bank mode (CHIP_F_HAS_DUAL_BANK set): two banks of
 *         half the flash size with sectors of 16, 64 and 128 KiB; bank 2 starts
 *         with sector 12.
 * @param  sl device handle
 * @param  flashaddr address inside the flash
 * @retval sector number
 */
STLINK_LOCAL
uint32_t calculate_F7_device_sectornum(stlink_t *sl, uint32_t flashaddr);

/**
 * Sector number of a flash address within its bank on STM32H7.
 * @param sl        device handle
 * @param flashaddr address in flash
 * @param bank      BANK_1 or BANK_2
 * @return          the sector number within the bank; 0 if stlink_t::flash_pgsz
 *                  is 0 (logged)
 */
uint32_t calculate_H7_sectornum(stlink_t *sl, uint32_t flashaddr, uint32_t bank);

/**
 * @brief  Tell whether the flash of an STM32L4 or STM32L4+ runs in dual-bank mode.
 * @note   The option bit depends on the device: DUALBANK on L47x/L48x/L49x/L4Ax,
 *         DBANK on the L4+ parts with the full flash size (2 MiB L4R/L4S, 1 MiB
 *         L4P/L4Q) and DB1M on the L4+ parts with half of it. An L4+ in
 *         single-bank mode has pages of 8 KiB instead of 4 KiB.
 * @param  sl device handle
 * @param  dual_bank receives true if the flash is split into two banks of half
 *         the flash size; false in single-bank mode, for a device without a
 *         second bank and if FLASH_OPTR cannot be read
 * @retval 0 on success, -1 if FLASH_OPTR cannot be read (logged)
 */
STLINK_LOCAL
int32_t calculate_L4_dualbank(stlink_t *sl, bool *dual_bank);

/**
 * @brief  Page number of a flash address on STM32L4 and similar devices, taking the
 *         dual bank configuration (FLASH_OPTR) into account.
 * @note   Library internal, not exported (new in v1.9.1).
 * @param  sl device handle
 * @param  flashaddr address in flash
 * @param  page receives the page number as expected by FLASH_CR.PNB (incl. the bank bit)
 * @retval 0 on success, -1 if stlink_t::flash_pgsz is 0 or FLASH_OPTR cannot be read
 *         (logged); the page number must not be used then
 */
STLINK_LOCAL
int32_t calculate_L4_device_page(stlink_t *sl, uint32_t flashaddr, uint32_t *page);

/**
 * Page number of a flash address on STM32L4 and similar devices, taking the
 * dual bank configuration (FLASH_OPTR) into account.
 * @param sl        device handle
 * @param flashaddr address in flash
 * @return          the page number as expected by FLASH_CR.PNB (incl. the bank bit);
 *                  0 if stlink_t::flash_pgsz is 0 (logged), the page number of
 *                  single-bank mode if FLASH_OPTR cannot be read (logged)
 */
uint32_t calculate_L4_page(stlink_t *sl, uint32_t flashaddr);

/** @} */
/** @endcond */

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // CALCULATE_H
