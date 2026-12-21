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
#include "read_write.h"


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

uint32_t calculate_H7_sectornum(stlink_t *sl, uint32_t flashaddr, uint32_t bank) {
    // sector holding the flash address
    flashaddr &= ~((bank == BANK_1) ? STM32_FLASH_BASE : STM32_H7_FLASH_BANK2_BASE);
    return (flashaddr / sl->flash_pgsz);
}

bool calculate_L4_dualbank(stlink_t *sl) {
    uint32_t flashopt = 0;
    uint32_t dualbank_bit;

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
        return (false);
    }

    stlink_read_debug32(sl, STM32_FLASH_L4_OPTR, &flashopt);
    return ((flashopt >> dualbank_bit) & 1u);
}

// returns BKER:PNB for the given page address
uint32_t calculate_L4_page(stlink_t *sl, uint32_t flashaddr) {
    uint32_t bker = 0;
    flashaddr -= STM32_FLASH_BASE;

    if(calculate_L4_dualbank(sl)) {
        uint32_t banksize = sl->flash_size / 2;

        if(flashaddr >= banksize) {
            flashaddr -= banksize;
            bker = 0x100;
        }
    }

    // For 1MB chips without the dual-bank option set, the page address will
    // overflow into the BKER bit, which gives us the correct bank:page value.
    return (bker | flashaddr / sl->flash_pgsz);
}
