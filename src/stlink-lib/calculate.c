/**
  ******************************************************************************
  * @file             calculate.c
  * @brief            Calculation of sector numbers and pages
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "calculate.h"

#include "common_flash.h"
#include "common_flash_internal.h"
#include "logging.h"
#include "read_write.h"


/**
  * @brief  Sector number of a flash address on STM32F2/F4 with the layout of the
  *         2 MiB dual-bank devices.
  * @param  flashaddr address inside the flash
  * @retval sector number
  * @note   Deprecated, kept with the signature and the behaviour of v1.9.0 for
  *         binary compatibility; the library uses calculate_F4_device_sectornum().
  *         Sectors 0 to 3 have 16 KiB, sector 4 64 KiB and the following ones
  *         128 KiB. An address from 1 MiB above the flash base on is taken as
  *         bank 2, which starts with sector 12.
  */
uint32_t calculate_F4_sectornum(uint32_t flashaddr) {
    uint32_t offset = 0;
    flashaddr &= ~STM32_FLASH_BASE; // page now holding the actual flash address

    if(flashaddr >= 0x100000) {
        offset = 12;
        flashaddr -= 0x100000;
    }

    if(flashaddr < 0x4000) {
        return (offset + 0);
    } else if(flashaddr < 0x8000) {
        return (offset + 1);
    } else if(flashaddr < 0xc000) {
        return (offset + 2);
    } else if(flashaddr < 0x10000) {
        return (offset + 3);
    } else if(flashaddr < 0x20000) {
        return (offset + 4);
    } else {
        return (offset + (flashaddr / 0x20000) + 4);
    }
}

/**
  * @brief  Sector number of a flash address on STM32F2/F4.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr address inside the flash
  * @retval sector number
  * @note   Sectors 0 to 3 have 16 KiB, sector 4 64 KiB and the following ones
  *         128 KiB. With two banks (CHIP_F_HAS_DUAL_BANK set in
  *         stlink_t::chip_flags) bank 2 starts at half the flash size with
  *         sector 12, also when bank 1 ends with sector 7 on 1 MiB devices.
  */
uint32_t calculate_F4_device_sectornum(stlink_t *sl, uint32_t flashaddr) {
    uint32_t offset = 0;
    flashaddr &= ~STM32_FLASH_BASE; // page now holding the actual flash address

    // Dual-bank flash: bank 2 starts at half the flash size with sector 12
    if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
        uint32_t banksize = sl->flash_size / 2;

        if(flashaddr >= banksize) {
            offset = 12;
            flashaddr -= banksize;
        }
    }

    if(flashaddr < 0x4000) {
        return (offset + 0);
    } else if(flashaddr < 0x8000) {
        return (offset + 1);
    } else if(flashaddr < 0xc000) {
        return (offset + 2);
    } else if(flashaddr < 0x10000) {
        return (offset + 3);
    } else if(flashaddr < 0x20000) {
        return (offset + 4);
    } else {
        return (offset + (flashaddr / 0x20000) + 4);
    }
}

/**
  * @brief  Sector number of a flash address on STM32F7 with the single-bank layout.
  * @param  flashaddr address inside the flash
  * @retval sector number
  * @note   Deprecated, kept with the signature and the behaviour of v1.9.0 for
  *         binary compatibility; the library uses calculate_F7_device_sectornum().
  *         Sectors 0 to 3 have 32 KiB, sector 4 128 KiB and the following ones
  *         256 KiB.
  */
uint32_t calculate_F7_sectornum(uint32_t flashaddr) {
    flashaddr &= ~STM32_FLASH_BASE; // Page now holding the actual flash address

    if(flashaddr < 0x20000) {
        return (flashaddr / 0x8000);
    } else if(flashaddr < 0x40000) {
        return (4);
    } else {
        return ((flashaddr / 0x40000) + 4);
    }
}

/**
  * @brief  Sector number of a flash address on STM32F7.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr address inside the flash
  * @retval sector number
  * @note   Single-bank layout: sectors 0 to 3 have 32 KiB, sector 4 128 KiB and
  *         the following ones 256 KiB. F76x/F77x in dual-bank mode
  *         (CHIP_F_HAS_DUAL_BANK set in stlink_t::chip_flags): two banks of half
  *         the flash size, sectors 0 to 3 of each bank have 16 KiB, sector 4
  *         64 KiB and the following ones 128 KiB; bank 2 starts with sector 12.
  */
uint32_t calculate_F7_device_sectornum(stlink_t *sl, uint32_t flashaddr) {
    flashaddr &= ~STM32_FLASH_BASE; // Page now holding the actual flash address

    if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
        // F76x/F77x in dual-bank mode: bank 2 starts at half the flash size with sector 12
        uint32_t offset = 0;
        uint32_t banksize = sl->flash_size / 2;

        if(flashaddr >= banksize) {
            offset = 12;
            flashaddr -= banksize;
        }

        if(flashaddr < 0x10000) {
            return (offset + (flashaddr / 0x4000));
        } else if(flashaddr < 0x20000) {
            return (offset + 4);
        } else {
            return (offset + (flashaddr / 0x20000) + 4);
        }
    }

    if(flashaddr < 0x20000) {
        return (flashaddr / 0x8000);
    } else if(flashaddr < 0x40000) {
        return (4);
    } else {
        return ((flashaddr / 0x40000) + 4);
    }
}

/**
  * @brief  Sector number of a flash address within its bank on STM32H7.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr address inside the flash
  * @param  bank      BANK_1 or BANK_2
  * @retval the sector number within the bank
  * @note   The base address of the bank (STM32_FLASH_BASE for BANK_1,
  *         STM32_H7_FLASH_BANK2_BASE otherwise) is masked out of @p flashaddr,
  *         the remaining offset is divided by the sector size
  *         (stlink_t::flash_pgsz).
  * @note   A sector size of 0 (stlink_t::flash_pgsz set to 0 in the structure)
  *         is logged as an error and gives 0 instead of a division by 0. The
  *         library checks the page size before (stlink_erase_flash_page()).
  */
uint32_t calculate_H7_sectornum(stlink_t *sl, uint32_t flashaddr, uint32_t bank) {
    if(sl->flash_pgsz == 0) {
        ELOG("Flash sector size unknown\n");
        return (0);
    }

    // sector holding the flash address
    flashaddr &= ~((bank == BANK_1) ? STM32_FLASH_BASE : STM32_H7_FLASH_BANK2_BASE);
    return (flashaddr / sl->flash_pgsz);
}

/**
  * @brief  Tell whether the flash of an STM32L4 or STM32L4+ runs in dual-bank mode.
  * @param  sl        Pointer to the stlink context
  * @param  dual_bank Receives true if the flash is split into two banks of half
  *                   the flash size, false in single-bank mode, for a device
  *                   without a second bank and if FLASH_OPTR cannot be read
  * @retval 0 on success, -1 if FLASH_OPTR cannot be read (logged)
  * @note   Reads the option bit from FLASH_OPTR: DUALBANK on L47x/L48x/L49x/L4Ax,
  *         DBANK on the L4+ parts with the full flash size (2 MiB L4R/L4S,
  *         1 MiB L4P/L4Q) and DB1M, at the bit position of DUALBANK, on the
  *         L4+ parts with half of it. Other chip ids give false without reading
  *         the register.
  */
int32_t calculate_L4_dualbank(stlink_t *sl, bool *dual_bank) {
    uint32_t flashopt;
    uint32_t dualbank_bit;

    *dual_bank = false;

    switch (sl->chip_id) {
    case STM32_CHIPID_L4:
    case STM32_CHIPID_L496x_L4A6x:
        dualbank_bit = STM32_FLASH_L4_OPTR_DUALBANK;
        break;
    case STM32_CHIPID_L4Rx:
        // 2 MB parts use DBANK, 1 MB parts use DB1M
        dualbank_bit = (sl->flash_size > 0x100000) ? STM32_FLASH_L4_OPTR_DBANK :
                                                    STM32_FLASH_L4_OPTR_DUALBANK;
        break;
    case STM32_CHIPID_L4PX:
        // 1 MB parts use DBANK, 512 KB parts use DB1M
        dualbank_bit = (sl->flash_size > 0x80000) ? STM32_FLASH_L4_OPTR_DBANK :
                                                   STM32_FLASH_L4_OPTR_DUALBANK;
        break;
    default:
        return (0);
    }

    if(read_flash_reg(sl, STM32_FLASH_L4_OPTR, &flashopt)) {
        return (-1);
    }

    *dual_bank = (flashopt >> dualbank_bit) & 1u;
    return (0);
}

/**
  * @brief  Page number of a flash address on STM32L4 and similar devices, taking
  *         the dual-bank configuration (FLASH_OPTR) into account.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr address inside the flash
  * @param  page      Receives the page number as expected by FLASH_CR, BKER:PNB:
  *                   in dual-bank mode (calculate_L4_dualbank()) bit 8 (0x100)
  *                   selects bank 2, which starts at half the flash size
  * @retval 0 on success, -1 if the page size is unknown or FLASH_OPTR cannot be
  *         read: @p page must not be used then, it may belong to another bank
  * @note   For 1 MiB chips without the dual-bank option set, the page number
  *         overflows into the BKER bit, which gives the correct bank:page value.
  */
int32_t calculate_L4_device_page(stlink_t *sl, uint32_t flashaddr, uint32_t *page) {
    uint32_t bker = 0;
    bool dual_bank;
    int32_t ret;

    if(sl->flash_pgsz == 0) {
        ELOG("Flash page size unknown\n");
        *page = 0;
        return (-1);
    }

    flashaddr -= STM32_FLASH_BASE;
    ret = calculate_L4_dualbank(sl, &dual_bank);

    if(dual_bank && flashaddr >= sl->flash_size / 2) {
        flashaddr -= sl->flash_size / 2;
        bker = 0x100;
    }

    // For 1MB chips without the dual-bank option set, the page address will
    // overflow into the BKER bit, which gives us the correct bank:page value.
    *page = bker | flashaddr / sl->flash_pgsz;
    return (ret);
}

/**
  * @brief  Page number of a flash address on STM32L4 and similar devices.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr address inside the flash
  * @retval the page number, see calculate_L4_device_page(); 0 if the page size
  *         is unknown, the one of single-bank mode if FLASH_OPTR cannot be read
  * @note   The signature is part of the ABI of libstlink.so.1 and has no error
  *         result; the library uses calculate_L4_device_page().
  */
uint32_t calculate_L4_page(stlink_t *sl, uint32_t flashaddr) {
    uint32_t page;

    (void) calculate_L4_device_page(sl, flashaddr, &page);
    return (page);
}
