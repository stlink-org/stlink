/**
  ******************************************************************************
  * @file             flash_loader.c
  * @brief            Flash loaders
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "flash_loader.h"

#include "common_flash.h"
#include "common_flash_internal.h"
#include "helper.h"
#include "logging.h"
#include "progress.h"
#include "read_write.h"
#include "stlink.h"
#include "stlink_error_internal.h"
#include "stm32.h"


#define FLASH_REGS_BANK2_OFS      0x40
#define FLASH_BANK2_START_ADDR    0x08080000

#define STM32F0_WDG_KR            0x40003000
#define STM32H7_WDG_KR            0x58004800

#define STM32F0_WDG_KR_KEY_RELOAD 0xAAAA

/*
 * !!! DO NOT MODIFY FLASH LOADERS DIRECTLY !!!
 *
 * Edit assembly files in the '/flashloaders' instead. The sizes of binary
 * flash loaders must be aligned by 4 (it's written by stlink_write_mem32)
 */

// flashloaders/stm32f0.s -- compiled with thumb2
static const uint8_t loader_code_stm32vl[] = {
    0x00, 0xbf, 0x00, 0xbf,
    0x09, 0x4f, 0x1f, 0x44,
    0x09, 0x4d, 0x3d, 0x44,
    0x04, 0x88, 0x0c, 0x80,
    0x02, 0x30, 0x02, 0x31,
    0x4f, 0xf0, 0x01, 0x07,
    0x2c, 0x68, 0x3c, 0x42,
    0xfc, 0xd1, 0x4f, 0xf0,
    0x14, 0x07, 0x3c, 0x42,
    0x01, 0xd1, 0x02, 0x3a,
    0xf0, 0xdc, 0x00, 0xbe,
    0x00, 0x20, 0x02, 0x40,
    0x0c, 0x00, 0x00, 0x00
};

// flashloaders/stm32f0.s -- thumb1 only, same sequence as for STM32VL, the bank offset in r3 is added
static const uint8_t loader_code_stm32f0[] = {
    0xc0, 0x46, 0xc0, 0x46,
    0x08, 0x4f, 0x1f, 0x44,
    0x08, 0x4d, 0x3d, 0x44,
    0x04, 0x88, 0x0c, 0x80,
    0x02, 0x30, 0x02, 0x31,
    0x06, 0x4f, 0x2c, 0x68,
    0x3c, 0x42, 0xfc, 0xd1,
    0x05, 0x4f, 0x3c, 0x42,
    0x01, 0xd1, 0x02, 0x3a,
    0xf2, 0xdc, 0x00, 0xbe,
    0x00, 0x20, 0x02, 0x40,
    0x0c, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00,
    0x14, 0x00, 0x00, 0x00
};

// flashloaders/stm32wb0.s
static const uint8_t loader_code_stm32wb0[] = {
    0x0b, 0x4b, 0xc9, 0x1a,
    0x89, 0x08, 0x09, 0x4f,
    0xb9, 0x61, 0x40, 0x37,
    0x78, 0xc8, 0x78, 0xc7,
    0x50, 0x3f, 0x0d, 0x25,
    0x3d, 0x61, 0xcc, 0x24,
    0x3c, 0x60, 0x3c, 0x69,
    0x2c, 0x40, 0xfc, 0xd0,
    0x64, 0x08, 0x02, 0xd1,
    0x04, 0x31, 0x10, 0x3a,
    0xee, 0xdc, 0x00, 0xbe,
    0x00, 0x10, 0x00, 0x40,
    0x00, 0x00, 0x04, 0x10
};

// flashloaders/stm32lx.s -- compiled for armv6-m for compatibility with both
// armv6-m cores (STM32L0) and armv7-m cores (STM32L1)
static const uint8_t loader_code_stm32lx[] = {
    0x04, 0x68, 0x0c, 0x60,
    0x04, 0x30, 0x04, 0x31,
    0x04, 0x3a, 0xf9, 0xdc,
    0x00, 0xbe, 0x00, 0x00
};

// flashloaders/stm32f4.s
static const uint8_t loader_code_stm32f4[] = {
    0xdf, 0xf8, 0x24, 0xc0,
    0xdf, 0xf8, 0x24, 0xa0,
    0xe2, 0x44, 0x04, 0x68,
    0x0c, 0x60, 0x00, 0xf1,
    0x04, 0x00, 0x01, 0xf1,
    0x04, 0x01, 0xba, 0xf8,
    0x00, 0x40, 0x14, 0xf0,
    0x01, 0x0f, 0xfa, 0xd1,
    0x04, 0x3a, 0xf2, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0x00, 0x3c, 0x02, 0x40,
    0x0e, 0x00, 0x00, 0x00
};

// flashloaders/stm32f4lv.s
static const uint8_t loader_code_stm32f4_lv[] = {
    0xdf, 0xf8, 0x24, 0xc0,
    0xdf, 0xf8, 0x24, 0xa0,
    0xe2, 0x44, 0x04, 0x78,
    0x0c, 0x70, 0x00, 0xf1,
    0x01, 0x00, 0x01, 0xf1,
    0x01, 0x01, 0xba, 0xf8,
    0x00, 0x40, 0x14, 0xf0,
    0x01, 0x0f, 0xfa, 0xd1,
    0x01, 0x3a, 0xf2, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0x00, 0x3c, 0x02, 0x40,
    0x0e, 0x00, 0x00, 0x00
};

// flashloaders/stm32h5.s -- 128-bit quad-word programming, waits on NSSR BSY
static const uint8_t loader_code_stm32h5[] = {
    0xdf, 0xf8, 0x34, 0xc0,
    0xdf, 0xf8, 0x34, 0xa0,
    0xe2, 0x44, 0x04, 0x68,
    0x45, 0x68, 0x86, 0x68,
    0xc7, 0x68, 0x0c, 0x60,
    0x4d, 0x60, 0x8e, 0x60,
    0xcf, 0x60, 0x00, 0xf1,
    0x10, 0x00, 0x01, 0xf1,
    0x10, 0x01, 0xbf, 0xf3,
    0x4f, 0x8f, 0xda, 0xf8,
    0x00, 0x40, 0x14, 0xf0,
    0x01, 0x0f, 0xfa, 0xd1,
    0x10, 0x3a, 0xea, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0x00, 0x20, 0x02, 0x40,
    0x20, 0x00, 0x00, 0x00
};

// flashloaders/stm32l4.s
static const uint8_t loader_code_stm32l4[] = {
    0xdf, 0xf8, 0x28, 0xc0,
    0xdf, 0xf8, 0x28, 0xa0,
    0xe2, 0x44, 0x05, 0x68,
    0x44, 0x68, 0x0d, 0x60,
    0x4c, 0x60, 0x00, 0xf1,
    0x08, 0x00, 0x01, 0xf1,
    0x08, 0x01, 0xda, 0xf8,
    0x00, 0x40, 0x14, 0xf4,
    0x80, 0x3f, 0xfa, 0xd1,
    0x08, 0x3a, 0xf0, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0x00, 0x20, 0x02, 0x40,
    0x10, 0x00, 0x00, 0x00
};

// flashloaders/stm32f7.s
static const uint8_t loader_code_stm32f7[] = {
    0xdf, 0xf8, 0x28, 0xc0,
    0xdf, 0xf8, 0x28, 0xa0,
    0xe2, 0x44, 0x04, 0x68,
    0x0c, 0x60, 0x00, 0xf1,
    0x04, 0x00, 0x01, 0xf1,
    0x04, 0x01, 0xbf, 0xf3,
    0x4f, 0x8f, 0xba, 0xf8,
    0x00, 0x40, 0x14, 0xf0,
    0x01, 0x0f, 0xfa, 0xd1,
    0x04, 0x3a, 0xf0, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0x00, 0x3c, 0x02, 0x40,
    0x0e, 0x00, 0x00, 0x00
};

// flashloaders/stm32f7lv.s
static const uint8_t loader_code_stm32f7_lv[] = {
    0xdf, 0xf8, 0x28, 0xc0,
    0xdf, 0xf8, 0x28, 0xa0,
    0xe2, 0x44, 0x04, 0x78,
    0x0c, 0x70, 0x00, 0xf1,
    0x01, 0x00, 0x01, 0xf1,
    0x01, 0x01, 0xbf, 0xf3,
    0x4f, 0x8f, 0xba, 0xf8,
    0x00, 0x40, 0x14, 0xf0,
    0x01, 0x0f, 0xfa, 0xd1,
    0x01, 0x3a, 0xf0, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0x00, 0x3c, 0x02, 0x40,
    0x0e, 0x00, 0x00, 0x00
};

// flashloaders/stm32l5.s
static const uint8_t loader_code_stm32l5[] = {
    0xdf, 0xf8, 0x40, 0xc0,
    0x9c, 0x45, 0x02, 0xd1,
    0x9f, 0xf8, 0x3d, 0xa0,
    0x03, 0xe0, 0xdf, 0xf8,
    0x30, 0xc0, 0x9f, 0xf8,
    0x34, 0xa0, 0xdf, 0xf8,
    0x38, 0x90, 0xe2, 0x44,
    0x30, 0xc8, 0x30, 0xc1,
    0xbf, 0xf3, 0x4f, 0x8f,
    0xda, 0xf8, 0x00, 0x40,
    0x14, 0xf4, 0x80, 0x3f,
    0xfa, 0xd1, 0x14, 0xea,
    0x09, 0x0f, 0x01, 0xd1,
    0x08, 0x3a, 0xf1, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0xaf, 0xf3, 0x00, 0x80,
    0x00, 0x20, 0x02, 0x40,
    0x00, 0x20, 0x02, 0x50,
    0x20, 0x24, 0x00, 0xbf,
    0xaf, 0xf3, 0x00, 0x80,
    0xfa, 0x20, 0x00, 0x00,
};

// flashloaders/stm32u3.s
static const uint8_t loader_code_stm32u3[] = {
    0xdf, 0xf8, 0xe0, 0xc0,
    0x9c, 0x45, 0x04, 0xd1,
    0x9f, 0xf8, 0xdd, 0xa0,
    0x9f, 0xf8, 0xdb, 0xb0,
    0x05, 0xe0, 0xdf, 0xf8,
    0xcc, 0xc0, 0x9f, 0xf8,
    0xd0, 0xa0, 0x9f, 0xf8,
    0xce, 0xb0, 0xdf, 0xf8,
    0xd0, 0x80, 0xdf, 0xf8,
    0xd0, 0x90, 0xe2, 0x44,
    0xe3, 0x44, 0x11, 0xf0,
    0x7f, 0x0f, 0x3e, 0xd1,
    0x32, 0xf0, 0x7f, 0x03,
    0x3b, 0xd0, 0xdb, 0xf8,
    0x00, 0x40, 0x24, 0xf0,
    0x01, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0xdf, 0xf8,
    0xb0, 0xc0, 0x44, 0xea,
    0x0c, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0xf0, 0xc8,
    0xf0, 0xc1, 0xa3, 0xf1,
    0x10, 0x03, 0x13, 0xf0,
    0x7f, 0x0f, 0xf8, 0xd1,
    0xbf, 0xf3, 0x4f, 0x8f,
    0xda, 0xf8, 0x00, 0x40,
    0x14, 0xf4, 0x00, 0x3f,
    0x30, 0xd1, 0xda, 0xf8,
    0x00, 0x40, 0x14, 0xea,
    0x08, 0x0f, 0xfa, 0xd1,
    0x14, 0xea, 0x09, 0x0f,
    0x28, 0xd1, 0xa2, 0xf1,
    0x80, 0x02, 0x00, 0x2b,
    0xe5, 0xdc, 0xdb, 0xf8,
    0x00, 0x40, 0xdf, 0xf8,
    0x68, 0xc0, 0x24, 0xea,
    0x0c, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0x44, 0xf0,
    0x01, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0x9a, 0xb1,
    0xbd, 0xe7, 0x30, 0xc8,
    0x30, 0xc1, 0xbf, 0xf3,
    0x4f, 0x8f, 0xda, 0xf8,
    0x00, 0x40, 0x14, 0xf4,
    0x00, 0x3f, 0x09, 0xd1,
    0xda, 0xf8, 0x00, 0x40,
    0x14, 0xea, 0x08, 0x0f,
    0xfa, 0xd1, 0x14, 0xea,
    0x09, 0x0f, 0x01, 0xd1,
    0x08, 0x3a, 0xaa, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0xaf, 0xf3, 0x00, 0x80,
    0xaf, 0xf3, 0x00, 0x80,
    0x00, 0x20, 0x02, 0x40,
    0x00, 0x20, 0x02, 0x50,
    0x20, 0x24, 0x28, 0x2c,
    0xaf, 0xf3, 0x00, 0x80,
    0x00, 0x00, 0x01, 0x00,
    0xfa, 0x20, 0x00, 0x00,
    0x01, 0x40, 0x00, 0x00,
};

// flashloaders/stm32u5.s
static const uint8_t loader_code_stm32u5[] = {
    0xdf, 0xf8, 0xe0, 0xc0,
    0x9c, 0x45, 0x04, 0xd1,
    0x9f, 0xf8, 0xdd, 0xa0,
    0x9f, 0xf8, 0xdb, 0xb0,
    0x05, 0xe0, 0xdf, 0xf8,
    0xcc, 0xc0, 0x9f, 0xf8,
    0xd0, 0xa0, 0x9f, 0xf8,
    0xce, 0xb0, 0xdf, 0xf8,
    0xd0, 0x80, 0xdf, 0xf8,
    0xd0, 0x90, 0xe2, 0x44,
    0xe3, 0x44, 0x11, 0xf0,
    0x7f, 0x0f, 0x3e, 0xd1,
    0x32, 0xf0, 0x7f, 0x03,
    0x3b, 0xd0, 0xdb, 0xf8,
    0x00, 0x40, 0x24, 0xf0,
    0x01, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0xdf, 0xf8,
    0xb0, 0xc0, 0x44, 0xea,
    0x0c, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0xf0, 0xc8,
    0xf0, 0xc1, 0xa3, 0xf1,
    0x10, 0x03, 0x13, 0xf0,
    0x7f, 0x0f, 0xf8, 0xd1,
    0xbf, 0xf3, 0x4f, 0x8f,
    0xda, 0xf8, 0x00, 0x40,
    0x14, 0xf4, 0x00, 0x3f,
    0x30, 0xd1, 0xda, 0xf8,
    0x00, 0x40, 0x14, 0xea,
    0x08, 0x0f, 0xfa, 0xd1,
    0x14, 0xea, 0x09, 0x0f,
    0x28, 0xd1, 0xa2, 0xf1,
    0x80, 0x02, 0x00, 0x2b,
    0xe5, 0xdc, 0xdb, 0xf8,
    0x00, 0x40, 0xdf, 0xf8,
    0x68, 0xc0, 0x24, 0xea,
    0x0c, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0x44, 0xf0,
    0x01, 0x04, 0xcb, 0xf8,
    0x00, 0x40, 0xbf, 0xf3,
    0x4f, 0x8f, 0x9a, 0xb1,
    0xbd, 0xe7, 0xf0, 0xc8,
    0xf0, 0xc1, 0xbf, 0xf3,
    0x4f, 0x8f, 0xda, 0xf8,
    0x00, 0x40, 0x14, 0xf4,
    0x00, 0x3f, 0x09, 0xd1,
    0xda, 0xf8, 0x00, 0x40,
    0x14, 0xea, 0x08, 0x0f,
    0xfa, 0xd1, 0x14, 0xea,
    0x09, 0x0f, 0x01, 0xd1,
    0x10, 0x3a, 0xaa, 0xdc,
    0x00, 0xbe, 0x00, 0xbf,
    0xaf, 0xf3, 0x00, 0x80,
    0xaf, 0xf3, 0x00, 0x80,
    0x00, 0x20, 0x02, 0x40,
    0x00, 0x20, 0x02, 0x50,
    0x20, 0x24, 0x28, 0x2c,
    0xaf, 0xf3, 0x00, 0x80,
    0x00, 0x00, 0x01, 0x00,
    0xfa, 0x20, 0x00, 0x00,
    0x01, 0x40, 0x00, 0x00,
};


int32_t stlink_flash_loader_init(stlink_t *sl, flash_loader_t *fl) {
    uint32_t size = 0;
    uint32_t dfsr, cfsr, hfsr;

    /* Interrupt masking according to DDI0419C, Table C1-7 firstly force halt */
    stlink_write_debug32(sl, STM32_REG_DHCSR,
                           STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_DEBUGEN |
                           STM32_REG_DHCSR_C_HALT);
    /* and only then disable interrupts */
    stlink_write_debug32(sl, STM32_REG_DHCSR,
                           STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_DEBUGEN |
                           STM32_REG_DHCSR_C_HALT | STM32_REG_DHCSR_C_MASKINTS);

    // allocate the loader in SRAM
    if(stlink_flash_loader_write_to_sram(sl, &fl->loader_addr, &size) == -1) {
        WLOG("Failed to write flash loader to sram!\n");
        return (-1);
    }

    // allocate a one page buffer in SRAM right after loader
    fl->buf_addr = fl->loader_addr + size;
    ILOG("Successfully loaded flash loader in sram\n");

    // set address of IWDG key register for reset it
    if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        fl->iwdg_kr = STM32H7_WDG_KR;
    } else {
        fl->iwdg_kr = STM32F0_WDG_KR;
    }

    /* Clear Fault Status Register for handling flash loader error */
    if(!stlink_read_debug32(sl, STM32_REG_DFSR, &dfsr) && dfsr) {
        ILOG("Clear DFSR\n");
        stlink_write_debug32(sl, STM32_REG_DFSR, dfsr);
    }
    if(!stlink_read_debug32(sl, STM32_REG_CFSR, &cfsr) && cfsr) {
        ILOG("Clear CFSR\n");
        stlink_write_debug32(sl, STM32_REG_CFSR, cfsr);
    }
    if(!stlink_read_debug32(sl, STM32_REG_HFSR, &hfsr) && hfsr) {
        ILOG("Clear HFSR\n");
        stlink_write_debug32(sl, STM32_REG_HFSR, hfsr);
    }

    return (0);
}

static int32_t loader_v_dependent_assignment(stlink_t *sl,
                                            const uint8_t **loader_code, uint32_t *loader_size,
                                            const uint8_t *high_v_loader, uint32_t high_v_loader_size,
                                            const uint8_t *low_v_loader, uint32_t low_v_loader_size) {
    int32_t retval = 0;

    if(!(sl->version.flags & STLINK_F_HAS_TARGET_VOLTAGE)) {
        WLOG("ST-LINK cannot read the target voltage, defaulting to 32-bit writes\n");
        *loader_code = high_v_loader;
        *loader_size = high_v_loader_size;
    } else {
        int32_t voltage = stlink_target_voltage(sl);

        if(voltage == -1) {
            retval = -1;
            ELOG("Failed to read Target voltage\n");
        } else   {
            if(voltage > 2700) {
                *loader_code = high_v_loader;
                *loader_size = high_v_loader_size;
            } else {
                *loader_code = low_v_loader;
                *loader_size = low_v_loader_size;
            }
        }
    }

    return (retval);
}

int32_t stlink_flash_loader_write_to_sram(stlink_t *sl, stm32_addr_t* addr, uint32_t* size) {
    const uint8_t* loader_code;
    uint32_t loader_size;

    if(sl->chip_id == STM32_CHIPID_L1_MD ||
        sl->chip_id == STM32_CHIPID_L1_CAT2 ||
        sl->chip_id == STM32_CHIPID_L1_MD_PLUS ||
        sl->chip_id == STM32_CHIPID_L1_MD_PLUS_HD ||
        sl->chip_id == STM32_CHIPID_L152_RE ||
        sl->chip_id == STM32_CHIPID_L0_CAT1 ||
        sl->chip_id == STM32_CHIPID_L0_CAT2 ||
        sl->chip_id == STM32_CHIPID_L0_CAT3 ||
        sl->chip_id == STM32_CHIPID_L0_CAT5) {
        loader_code = loader_code_stm32lx;
        loader_size = sizeof(loader_code_stm32lx);
    } else if(sl->chip_id == STM32_CHIPID_F1_MD ||
               sl->chip_id == STM32_CHIPID_F1_HD ||
               sl->chip_id == STM32_CHIPID_F1_LD ||
               sl->chip_id == STM32_CHIPID_F1_VL_MD_LD ||
               sl->chip_id == STM32_CHIPID_F1_VL_HD ||
               sl->chip_id == STM32_CHIPID_F1_XLD ||
               sl->chip_id == STM32_CHIPID_F1_CONN ||
               sl->chip_id == STM32_CHIPID_F3 ||
               sl->chip_id == STM32_CHIPID_F3xx_SMALL ||
               sl->chip_id == STM32_CHIPID_F303_HD ||
               sl->chip_id == STM32_CHIPID_F37x ||
               sl->chip_id == STM32_CHIPID_F334) {
        loader_code = loader_code_stm32vl;
        loader_size = sizeof(loader_code_stm32vl);
    } else if(sl->chip_id == STM32_CHIPID_F2 ||
               sl->chip_id == STM32_CHIPID_F4 ||
               sl->chip_id == STM32_CHIPID_F4_DE ||
               sl->chip_id == STM32_CHIPID_F4_LP ||
               sl->chip_id == STM32_CHIPID_F4_HD ||
               sl->chip_id == STM32_CHIPID_F4_DSI ||
               sl->chip_id == STM32_CHIPID_F410 ||
               sl->chip_id == STM32_CHIPID_F411xx ||
               sl->chip_id == STM32_CHIPID_F412 ||
               sl->chip_id == STM32_CHIPID_F413 ||
               sl->chip_id == STM32_CHIPID_F446) {
        int32_t retval;
        retval = loader_v_dependent_assignment(sl,
                                               &loader_code, &loader_size,
                                               loader_code_stm32f4, sizeof(loader_code_stm32f4),
                                               loader_code_stm32f4_lv, sizeof(loader_code_stm32f4_lv));

        if(retval == -1) { return (retval); }
    } else if(sl->chip_id == STM32_CHIPID_F7 ||
               sl->chip_id == STM32_CHIPID_F76xxx ||
               sl->chip_id == STM32_CHIPID_F72xxx) {
        int32_t retval;
        retval = loader_v_dependent_assignment(sl,
                                               &loader_code, &loader_size,
                                               loader_code_stm32f7, sizeof(loader_code_stm32f7),
                                               loader_code_stm32f7_lv, sizeof(loader_code_stm32f7_lv));

        if(retval == -1) { return (retval); }
    } else if(sl->chip_id == STM32_CHIPID_F0 ||
               sl->chip_id == STM32_CHIPID_F04 ||
               sl->chip_id == STM32_CHIPID_F0_CAN ||
               sl->chip_id == STM32_CHIPID_F0xx_SMALL ||
               sl->chip_id == STM32_CHIPID_F09x) {
        loader_code = loader_code_stm32f0;
        loader_size = sizeof(loader_code_stm32f0);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        loader_code = loader_code_stm32wb0;
        loader_size = sizeof(loader_code_stm32wb0);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        loader_code = loader_code_stm32h5;
        loader_size = sizeof(loader_code_stm32h5);
    } else if((sl->chip_id == STM32_CHIPID_L4) ||
               (sl->chip_id == STM32_CHIPID_L41x_L42x) ||
               (sl->chip_id == STM32_CHIPID_L43x_L44x) ||
               (sl->chip_id == STM32_CHIPID_L45x_L46x) ||
               (sl->chip_id == STM32_CHIPID_L4PX) ||
               (sl->chip_id == STM32_CHIPID_L4Rx) ||
               (sl->chip_id == STM32_CHIPID_L496x_L4A6x)) {
        loader_code = loader_code_stm32l4;
        loader_size = sizeof(loader_code_stm32l4);
    } else if(sl->chip_id == STM32_CHIPID_L5x2xx) {
        loader_code = loader_code_stm32l5;
        loader_size = sizeof(loader_code_stm32l5);
    } else if(sl->chip_id == STM32_CHIPID_U356_U366 ||
               sl->chip_id == STM32_CHIPID_U375_U385 ||
               sl->chip_id == STM32_CHIPID_U3B5_U3C5) {
        loader_code = loader_code_stm32u3;
        loader_size = sizeof(loader_code_stm32u3);
    } else if(sl->chip_id == STM32_CHIPID_U535_U545 ||
               sl->chip_id == STM32_CHIPID_U575_U585 ||
               sl->chip_id == STM32_CHIPID_U59x_U5Ax ||
               sl->chip_id == STM32_CHIPID_U5Fx_U5Gx) {
        loader_code = loader_code_stm32u5;
        loader_size = sizeof(loader_code_stm32u5);
    } else if(sl->core_id == STM32_CORE_ID_M3_r1p1_SWD) {
        // A device that is in none of the chip id lists above, e.g. of a chip description added by
        // the application (stlink_register_chipid()), gets the loader by its core id as before:
        // the one of STM32F1 for a Cortex-M3 r1p1, the one of STM32F7 for a Cortex-M7. The core id
        // comes last, so that it does not replace the loader of a device of the lists.
        loader_code = loader_code_stm32vl;
        loader_size = sizeof(loader_code_stm32vl);
    } else if(sl->core_id == STM32_CORE_ID_M7F_SWD) {
        if(loader_v_dependent_assignment(sl, &loader_code, &loader_size,
                                         loader_code_stm32f7, sizeof(loader_code_stm32f7),
                                         loader_code_stm32f7_lv, sizeof(loader_code_stm32f7_lv)) == -1) {
            return (-1);
        }
    } else {
        ELOG("unknown coreid, not sure what flash loader to use, aborting! coreid: %x, chipid: %x\n",
            sl->core_id, sl->chip_id);
        return (-1);
    }

    memcpy(sl->q_buf, loader_code, loader_size);
    int32_t ret = stlink_write_mem32(sl, sl->sram_base, (uint16_t) loader_size);

    if(ret) { return (ret); }

    *addr = sl->sram_base;
    *size = loader_size;

    return (0); // success
}

/**
  * @brief  Private Helper Function
  *         Get the number of bytes the SRAM flash loader of the device
  *         programs in one step.
  * @param  sl Pointer to the stlink context
  * @retval Block size in bytes, 1 for devices without a flash loader
  * @note   Taken from the copy loops of the loader sources in flashloaders/:
  *         half-words in stm32f0.s (STM32F0/F1/F3), words in stm32f4.s,
  *         stm32f7.s and stm32lx.s (STM32L0/L1), double-words in stm32l4.s,
  *         stm32l5.s and stm32u3.s (regular programming), quad-words in
  *         stm32h5.s, stm32u5.s and stm32wb0.s. The burst programming of
  *         stm32u3.s/stm32u5.s only takes whole 128 byte blocks. The low
  *         voltage loaders stm32f4lv.s and stm32f7lv.s program single bytes
  *         and stop at the end of the data.
  */
static uint8_t get_flash_loader_block_size(stlink_t *sl) {
    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_WB0:
    case STM32_FLASH_TYPE_H5:
    case STM32_FLASH_TYPE_U5:
        return (16);
    case STM32_FLASH_TYPE_L4:
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
        return (8);
    case STM32_FLASH_TYPE_F2_F4:
    case STM32_FLASH_TYPE_F7:
    case STM32_FLASH_TYPE_L0_L1:
        return (4);
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        return (2);
    default:
        return (1);
    }
}

/**
  * @brief  Program one block with the flash loader and wait for it to finish.
  * @param  sl     Pointer to the stlink context
  * @param  fl     Flash loader, see stlink_flash_loader_init()
  * @param  target Destination address in flash
  * @param  buf    Data, @p size bytes
  * @param  size   Number of bytes, at most the size of the loader buffer
  * @retval 0 on success, -1 on error or timeout
  * @note   The loaders program whole blocks (get_flash_loader_block_size()),
  *         so for a @p size that is not a multiple of the block they also
  *         program the bytes behind the data up to the end of the last block.
  *         The buffer in SRAM is therefore completed to a whole block with the
  *         erased value, so no stale SRAM content is programmed there. The H5,
  *         L5, U3, U5 and WB0 loaders expect a whole number of blocks, the
  *         others get @p size and stop after the block that contains the last
  *         byte.
  *         The 500 ms wait for the loader is measured as elapsed time: a
  *         precomputed deadline failed when time_ms() wrapped around in
  *         between, and the run was reported as an error.
  * @note   A loader that does not stop within 500 ms is recorded as
  *         STLINK_ERR_TIMEOUT, a loader that did not program all bytes as
  *         STLINK_ERR_FLASH (see stlink_last_error()).
  * @note   A failed write of the loader registers (r0 to r3, pc), a failed
  *         start of the loader (stlink_run()) and a failed read of the
  *         remaining byte count (r2) are errors with the category that the
  *         backend recorded. Their results were ignored: after a failed
  *         register write the loader ran with stale registers, e.g. a count
  *         left from the previous block; a loader that was not started left
  *         the core halted, which looked like a finished loader, and its
  *         unchanged count was reported as a flash write error
  *         (STLINK_ERR_FLASH); after a failed read of r2 an uninitialised
  *         value decided between success and error.
  * @note   The category of the error is recorded (again) after the register
  *         reads for the diagnostic output, so a failure of these reads does
  *         not replace the cause of the error.
  */
int32_t stlink_flash_loader_run(stlink_t *sl, flash_loader_t* fl, stm32_addr_t target, const uint8_t* buf, uint32_t size) {
    struct stlink_reg rr;
    uint32_t start;
    bool halted = false;
    enum stlink_error cause = STLINK_ERR_NONE; // category of the error, recorded after the diagnostic output
    uint32_t flash_base = 0;
    uint32_t dhcsr, dfsr, cfsr, hfsr;
    uint16_t padded_size = size; // bytes in the loader buffer
    uint16_t count = size;       // bytes to program, passed in r2
    uint8_t block_size = get_flash_loader_block_size(sl);

    uint16_t unaligned_cnt = size % block_size;
    if (unaligned_cnt) {
        padded_size = size + (block_size - unaligned_cnt);
    }

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_WB0:
    case STM32_FLASH_TYPE_H5:
    case STM32_FLASH_TYPE_L5:
    case STM32_FLASH_TYPE_U3:
    case STM32_FLASH_TYPE_U5:
        count = padded_size; // these loaders expect whole blocks
        break;
    default:
        break;
    }

    DLOG("Running flash loader, write address:%#x, size: %u, padded_size: %u\n", target, size, padded_size);

    if(stlink_write_buffer_to_sram(sl, fl, buf, size, padded_size) == -1) {
        ELOG("stlink_write_buffer_to_sram() == -1\n");
        return (-1);
    }

    if((sl->flash_type == STM32_FLASH_TYPE_F1_XL) && (target >= FLASH_BANK2_START_ADDR)) {
        flash_base = FLASH_REGS_BANK2_OFS;
    } else if (sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        flash_base = get_stm32l5_u3_u5_flash_base(sl);
    }

    /* Setup core */
    if(stlink_write_reg(sl, fl->buf_addr, 0) ||     // source
       stlink_write_reg(sl, target, 1) ||           // target
       stlink_write_reg(sl, count, 2) ||            // count
       stlink_write_reg(sl, flash_base, 3) ||       // flash register base
                                                    // only used on VL/F1_XL and L5/U3/U5, but harmless for others
       stlink_write_reg(sl, fl->loader_addr, 15)) { // pc register
        ELOG("Failed to set up the registers of the flash loader\n");
        cause = stlink_last_error(sl); // recorded by the backend
        goto error;
    }

    /* Reset IWDG */
    if(fl->iwdg_kr) {
        stlink_write_debug32(sl, fl->iwdg_kr, STM32F0_WDG_KR_KEY_RELOAD);
    }

    /* Run loader */
    if(stlink_run(sl, RUN_FLASH_LOADER)) {
        ELOG("Failed to start the flash loader\n");
        cause = stlink_last_error(sl); // recorded by the backend
        goto error;
    }

/*
 * This piece of code used to try to spin for .1 second by waiting doing 10000 rounds of 10 µs.
 * But because this usually runs on Unix-like OSes, the 10 µs get rounded up to the "tick"
 * (actually almost two ticks) of the system. 1 ms. Thus, the ten thousand attempts, when
 * "something goes wrong" that requires the error message "flash loader run error" would wait
 * for something like 20 seconds before coming up with the error.
 * By increasing the sleep-per-round to the same order-of-magnitude as the tick-rounding that
 * the OS uses, the wait until the error message is reduced to the same order of magnitude
 * as what was intended. -- REW.
 */

    // wait until done (reaches breakpoint)
    start = time_ms();
    while ((uint32_t)(time_ms() - start) < 500) {
        usleep(10000);

        if(stlink_is_core_halted(sl)) {
            halted = true;
            break;
        }
    }

    if(!halted) {
        ELOG("Flash loader run error\n");
        cause = STLINK_ERR_TIMEOUT;
        goto error;
    }

    // check written byte count
    if(stlink_read_reg(sl, 2, &rr)) {
        ELOG("Failed to read the byte count of the flash loader (r2)\n");
        cause = stlink_last_error(sl); // recorded by the backend
        goto error;
    }

    /*
    * The flash loader subtracts the size of the written block (1-16 bytes)
    * from the remaining count each time. A count that is not a multiple of
    * the block ends negative (down to -7 with the L4 loader); the bytes
    * written behind the data come from the padding of the buffer, which
    * holds the erased value.
    */
    if((int32_t) rr.r[2] > 0 || (int32_t) rr.r[2] < -7) {
        ELOG("Flash loader write error at 0x%08X\n", target + count - rr.r[2]);
        cause = STLINK_ERR_FLASH;
        goto error;
    }

    return (0);

error:
    dhcsr = dfsr = cfsr = hfsr = 0;
    stlink_force_debug(sl); // ensure we can read regs, even after timeout
    stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr);
    stlink_read_debug32(sl, STM32_REG_DFSR, &dfsr);
    stlink_read_debug32(sl, STM32_REG_CFSR, &cfsr);
    stlink_read_debug32(sl, STM32_REG_HFSR, &hfsr);
    stlink_read_all_regs(sl, &rr);

    WLOG("Loader state: PC 0x%08X\n", rr.r[15]);
    WLOG("              R0 0x%08X R1 0x%08X\n", rr.r[0], rr.r[1]);
    WLOG("              R2 0x%08X R3 0x%08X\n", rr.r[2], rr.r[3]);
    WLOG("              R4 0x%08X R5 0x%08X\n", rr.r[4], rr.r[5]);
    WLOG("              R6 0x%08X R7 0x%08X\n", rr.r[6], rr.r[7]);
    if(dhcsr != 0x3000B || dfsr || cfsr || hfsr) {
        WLOG("MCU state: DHCSR 0x%X DFSR 0x%X CFSR 0x%X HFSR 0x%X\n", dhcsr, dfsr, cfsr, hfsr);
    }

    if(cause != STLINK_ERR_NONE) { stlink_set_error(sl, cause); }
    return (-1);
}


/* === Content from old source file flashloader.c === */

#define L1_WRITE_BLOCK_SIZE 0x80
#define L0_WRITE_BLOCK_SIZE 0x40

int32_t stm32l1_write_half_pages(stlink_t *sl, flash_loader_t *fl, stm32_addr_t addr, uint8_t *base, uint32_t len, uint32_t pagesize) {
    uint32_t count, off;
    uint32_t num_half_pages = len / pagesize;
    uint32_t val;
    uint32_t flash_regs_base = get_stm32l0_flash_base(sl);
    bool use_loader = (fl->loader_addr != 0); // 0: stlink_flashloader_start() could not load it
    int32_t ret = 0;

    // enable half page write
    if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
        return (-1);
    }

    val |= (1 << STM32_FLASH_L1_FPRG);
    stlink_write_debug32(sl, flash_regs_base + FLASH_PECR_OFF, val);
    val |= (1 << STM32_FLASH_L1_PROG);
    stlink_write_debug32(sl, flash_regs_base + FLASH_PECR_OFF, val);

    // no half page is written while the controller is busy
    ret = wait_flash_busy_checked(sl);

    for(count = 0; ret == 0 && count < num_half_pages; count++) {
        if(use_loader) {
            ret = stlink_flash_loader_run(sl, fl, addr + count * pagesize, base + count * pagesize, pagesize);
            if(ret && count == 0) {
                /* It seems that stm32lx devices have a problem when it is blank */
                WLOG("Failed to use flash loader, fallback to soft write\n");
                use_loader = false;
            }
        }
        if(!use_loader) {
            ret = 0;
            for(off = 0; off < pagesize && !ret; off += 64) {
                uint32_t chunk = (pagesize - off > 64) ? 64 : pagesize - off;
                memcpy(sl->q_buf, base + count * pagesize + off, chunk);
                ret = stlink_write_mem32(sl, addr + count * pagesize + off, (uint16_t) chunk);
            }
        }

        if(ret) {
            WLOG("l1_stlink_flash_loader_run(%#x) failed! == -1\n", addr + count * pagesize);
            break;
        }

        // show progress; writing procedure is slow and previous errors are misleading
        stlink_progress_write(sl, STLINK_PROGRESS_UNIT_HALFPAGES, count + 1, num_half_pages, true);

        // wait for sr.busy to be cleared
        ret = wait_flash_busy_checked(sl);
    }

    // disable half page write
    if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
        return (-1);
    }

    val &= ~((1 << STM32_FLASH_L1_FPRG) | (1 << STM32_FLASH_L1_PROG));
    stlink_write_debug32(sl, flash_regs_base + FLASH_PECR_OFF, val);
    return (ret);
}

static void set_flash_cr_pg(stlink_t *sl, uint32_t bank) {
    uint32_t cr_reg, x;

    x = read_flash_cr(sl, bank);

    if(sl->flash_type == STM32_FLASH_TYPE_C0) {
        cr_reg = STM32_FLASH_C0_CR;
        x |= (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_F2_F4) {
        cr_reg = STM32_FLASH_F4_CR;
        x |= (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_F7) {
        cr_reg = STM32_FLASH_F7_CR;
        x |= (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        cr_reg = STM32_FLASH_L4_CR;
        x &= ~STM32_FLASH_L4_CR_OPBITS;
        x |= (1 << STM32_FLASH_L4_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        cr_reg = get_stm32l5_u3_u5_flash_cr(sl);
        x |= (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5) {
        cr_reg = STM32_FLASH_H5_NSCR;
        x |= (1 << STM32_FLASH_H5_NSCR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4) {
        cr_reg = STM32_FLASH_Gx_CR;
        // RM0444/RM0440 sec. 3.3.8: PGSERR is raised if PER, MER1/MER2 or FSTPG
        // are still set while programming (e.g. left over from a previous erase).
        x &= ~((1u << STM32_FLASH_Gx_CR_PER) | (1u << STM32_FLASH_Gx_CR_MER1) |
               (1u << STM32_FLASH_Gx_CR_MER2) | (1u << STM32_FLASH_Gx_CR_FSTPG));
        x |= (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL) {
        cr_reg = STM32_FLASH_WB_CR;
        x |= (1 << FLASH_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        cr_reg = STM32_FLASH_C5_CR;
        x |= (1 << STM32_FLASH_C5_CR_PG);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        cr_reg = (bank == BANK_1) ? STM32_FLASH_H7_CR1 : STM32_FLASH_H7_CR2;
        x |= (1 << STM32_FLASH_H7_CR_PG);
    } else {
        cr_reg = (bank == BANK_1) ? FLASH_CR : FLASH_CR2;
        x = (1 << FLASH_CR_PG);
    }

    stlink_write_debug32(sl, cr_reg, x);
}

// Backup of an RCC register that could not be read (a backup holds DMA enable bits only)
#define RCC_DMA_BKP_NONE UINT32_MAX

/**
  * @brief  Disable the DMAs of the target and back up their enable bits, or
  *         restore the enable bits from the backup.
  * @param  sl       Pointer to the stlink context
  * @param  fl       Pointer to the flash loader state
  * @param  bckpRstr 0: back up and disable, otherwise: restore the backup
  * @retval None
  * @note   flash_loader_t keeps the layout of v1.9.0 because the application
  *         allocates it, so it holds the backup of the first RCC register only.
  *         The backup of the further registers (STM32U5: AHB3ENR) is kept in
  *         stlink_t::rcc_dma_bkp_ext, which the library allocates.
  * @note   A register that cannot be read is not changed. Its backup is marked
  *         as missing (RCC_DMA_BKP_NONE), and nothing is restored from it: the
  *         backup would be an undefined value or the one of an earlier start.
  */
static void set_dma_state(stlink_t *sl, flash_loader_t *fl, int32_t bckpRstr) {
    uint32_t rcc[RCC_DMA_BKP_COUNT_MAX] = {0};
    uint32_t rcc_dma_mask[RCC_DMA_BKP_COUNT_MAX] = {0};
    uint8_t  rcc_count = 1; // Chips that use more than one register for enabling DMAs need to set this accordingly.
    uint32_t value = 0;

    switch (sl->flash_type) {
    case STM32_FLASH_TYPE_C0:
        rcc[0] = STM32C0_RCC_AHBENR;
        rcc_dma_mask[0] = STM32C0_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_F0_F1_F3:
    case STM32_FLASH_TYPE_F1_XL:
        rcc[0] = STM32F1_RCC_AHBENR;
        rcc_dma_mask[0] = STM32F1_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_F2_F4:
    case STM32_FLASH_TYPE_F7:
        rcc[0] = STM32F4_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32F4_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_G0:
        rcc[0] = STM32G0_RCC_AHBENR;
        rcc_dma_mask[0] = STM32G0_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_G4:
    case STM32_FLASH_TYPE_L4:
        rcc[0] = STM32G4_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32G4_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_L0_L1:
        if(get_stm32l0_flash_base(sl) == STM32_FLASH_L1_REGS_ADDR) {
            rcc[0] = STM32L1_RCC_AHBENR;
            rcc_dma_mask[0] = STM32L1_RCC_DMAEN;
        } else {
            rcc[0] = STM32L0_RCC_AHBENR;
            rcc_dma_mask[0] = STM32L0_RCC_DMAEN;
        }
        break;
    case STM32_FLASH_TYPE_L5:
        rcc[0] = STM32L5_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32L5_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_U3:
        rcc[0] = STM32U3_RCC_AHB1ENR1;
        rcc_dma_mask[0] = STM32U3_RCC_AHB1_DMAEN;
        break;
    case STM32_FLASH_TYPE_U5:
        rcc_count = 2;
        rcc[0] = STM32U5_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32U5_RCC_AHB1_DMAEN;
        rcc[1] = STM32U5_RCC_AHB3ENR;
        rcc_dma_mask[1] = STM32U5_RCC_AHB3_DMAEN;
        break;
    case STM32_FLASH_TYPE_H5:
        rcc[0] = STM32H5_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32H5_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_H7:
        rcc[0] = STM32H7_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32H7_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_WB_WL:
        rcc[0] = STM32WB_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32WB_RCC_DMAEN;
        break;
    case STM32_FLASH_TYPE_WB0:
        rcc[0] = STM32WB0_RCC_AHBENR;
        rcc_dma_mask[0] = STM32WB0_RCC_AHB_DMAEN;
        break;
    case STM32_FLASH_TYPE_C5:
        rcc[0] = STM32C5_RCC_AHB1ENR;
        rcc_dma_mask[0] = STM32C5_RCC_DMAEN;
        break;
    default:
        return;
    }

    for (uint8_t i = 0; i < rcc_count && i < RCC_DMA_BKP_COUNT_MAX; i++) {
        uint32_t *bkp = (i == 0) ? &fl->rcc_dma_bkp : &sl->rcc_dma_bkp_ext[i - 1];

        if(bckpRstr && *bkp == RCC_DMA_BKP_NONE) { continue; }

        if(stlink_read_debug32(sl, rcc[i], &value)) {
            if(!bckpRstr) { *bkp = RCC_DMA_BKP_NONE; }
        } else {
            if(bckpRstr) {
                value = (value & (~rcc_dma_mask[i])) | *bkp;
            } else {
                *bkp = value & rcc_dma_mask[i];
                value &= ~rcc_dma_mask[i];
            }
            stlink_write_debug32(sl, rcc[i], value);
        }
    }
}

/**
  * @brief  Prepare the flash for programming.
  * @param  sl Pointer to the stlink context
  * @param  fl Receives the state of the flash loader
  * @retval 0 on success, -1 on error
  * @note   If the flash cannot be unlocked (unlock_flash_if()) or, on
  *         STM32L0/L1, FLASH_PECR cannot be read, -1 is returned and the
  *         programming mode is not set. The caller ends a failed start with
  *         stlink_flashloader_stop() as well.
  */
int32_t stlink_flashloader_start(stlink_t *sl, flash_loader_t *fl) {
    // disable DMA
    set_dma_state(sl, fl, 0);

    // wait for ongoing op to finish, programming is not started while the controller is busy
    if(wait_flash_busy_checked(sl)) {
        return (-1);
    }

    // Clear errors
    clear_flash_error(sl);

    if((sl->flash_type == STM32_FLASH_TYPE_F2_F4) ||
        (sl->flash_type == STM32_FLASH_TYPE_F7) ||
        (sl->flash_type == STM32_FLASH_TYPE_L4)) {
        ILOG("Starting Flash write for F2/F4/F7/L4\n");

        // Flash loader initialisation
        if(stlink_flash_loader_init(sl, fl) == -1) {
            ELOG("stlink_flash_loader_init() == -1\n");
            return (-1);
        }

        if(unlock_flash_if(sl)) { // first unlock the cr
            return (-1);
        }

        int32_t voltage;
        if(!(sl->version.flags & STLINK_F_HAS_TARGET_VOLTAGE)) {
            WLOG("ST-LINK cannot read the target voltage, use default voltage 3.2 V\n");
            voltage = 3200;
        } else {
            voltage = stlink_target_voltage(sl);
        }

        if(voltage == -1) {
            ELOG("Failed to read Target voltage\n");
            return (-1);
        }

        if(sl->flash_type == STM32_FLASH_TYPE_L4) {
            // L4 does not have a byte-write mode
            if(voltage < 1710) {
                ELOG("Target voltage (%d mV) too low for flash writes!\n", voltage);
                return (-1);
            }
        } else {
            if(voltage > 2700) {
                ILOG("enabling 32-bit flash writes\n");
                write_flash_cr_psiz(sl, 2, BANK_1);
            } else {
                ILOG("Target voltage (%d mV) too low for 32-bit flash, using 8-bit flash writes\n", voltage);
                write_flash_cr_psiz(sl, 0, BANK_1);
            }
        }

        // set programming mode
        set_flash_cr_pg(sl, BANK_1);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H5 ||
            sl->flash_type == STM32_FLASH_TYPE_L5 ||
            sl->flash_type == STM32_FLASH_TYPE_U3 ||
            sl->flash_type == STM32_FLASH_TYPE_U5) {
        ILOG("Starting Flash write for H5/L5/U3/U5\n");

        // H5/L5/U3/U5 programs via an SRAM loader, so it must be staged into SRAM first
        // (this sets fl->loader_addr / fl->buf_addr used by the loader run).
        if(stlink_flash_loader_init(sl, fl) == -1) {
            ELOG("stlink_flash_loader_init() == -1\n");
            return (-1);
        }

        if ((sl->flash_type == STM32_FLASH_TYPE_U3 || sl->flash_type == STM32_FLASH_TYPE_U5) &&
                is_flash_waiting_for_data_write(sl)) {
            ELOG("WDW bit not clear\n");
            return -1;
        }

        if(unlock_flash_if(sl)) { // unlock the flash control register
            return (-1);
        }

        set_flash_cr_pg(sl, BANK_1); // set PG 'allow programming' bit
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL ||
               sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4 ||
               sl->flash_type == STM32_FLASH_TYPE_C5 ||
               sl->flash_type == STM32_FLASH_TYPE_C0) {
        ILOG("Starting Flash write for WB/WL/G0/G4/C0/C5\n");

        if(unlock_flash_if(sl)) { // unlock flash if necessary
            return (-1);
        }

        set_flash_cr_pg(sl, BANK_1); // set PG 'allow programming' bit
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        ILOG("Starting Flash write for L0\n");

        uint32_t val;
        uint32_t flash_regs_base = get_stm32l0_flash_base(sl);

        // disable pecr protection
        stlink_write_debug32(sl, flash_regs_base + FLASH_PEKEYR_OFF, STM32_FLASH_L0_PEKEY1);
        stlink_write_debug32(sl, flash_regs_base + FLASH_PEKEYR_OFF, STM32_FLASH_L0_PEKEY2);

        // check pecr.pelock is cleared
        if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
            return (-1);
        }

        if(val & (1 << 0)) {
            ELOG("pecr.pelock not clear\n");
            return (-1);
        }

        // unlock program memory
        stlink_write_debug32(sl, flash_regs_base + FLASH_PRGKEYR_OFF, STM32_FLASH_L0_PRGKEY1);
        stlink_write_debug32(sl, flash_regs_base + FLASH_PRGKEYR_OFF, STM32_FLASH_L0_PRGKEY2);

        // check pecr.prglock is cleared
        if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
            return (-1);
        }

        if(val & (1 << 1)) {
            ELOG("pecr.prglock not clear\n");
            return (-1);
        }

        /* Flash loader initialisation */
        if(stlink_flash_loader_init(sl, fl) == -1) {
            // L0/L1 have fallback to soft write, see stm32l1_write_half_pages()
            WLOG("stlink_flash_loader_init() == -1\n");
            fl->loader_addr = 0;
        }
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB0) {
        ILOG("Starting Flash write for WB0\n");

        if(stlink_flash_loader_init(sl, fl) == -1) {
            ELOG("stlink_flash_loader_init() == -1\n");
            return (-1);
        }
    } else if((sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3) ||
               (sl->flash_type == STM32_FLASH_TYPE_F1_XL)) {
        ILOG("Starting Flash write for VL/F0/F3/F1_XL\n");

        // flash loader initialisation
        if(stlink_flash_loader_init(sl, fl) == -1) {
            ELOG("stlink_flash_loader_init() == -1\n");
            return (-1);
        }

        // unlock flash
        if(unlock_flash_if(sl)) {
            return (-1);
        }

        // set programming mode
        set_flash_cr_pg(sl, BANK_1);
        if(sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
            set_flash_cr_pg(sl, BANK_2);
        }
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        ILOG("Starting Flash write for H7\n");

        if(unlock_flash_if(sl)) { // unlock the cr
            return (-1);
        }

        set_flash_cr_pg(sl, BANK_1); // set programming mode
        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            set_flash_cr_pg(sl, BANK_2);
        }
        if(sl->chip_id != STM32_CHIPID_H7Ax) {
            // set parallelism
            write_flash_cr_psiz(sl, 3 /* 64 bit */, BANK_1);
            if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
                write_flash_cr_psiz(sl, 3 /* 64 bit */, BANK_2);
            }
        }
    } else {
        ELOG("unknown coreid, not sure how to write: %x\n", sl->core_id);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Program data into erased flash or OTP memory.
  * @param  sl   Pointer to the stlink context
  * @param  fl   State from stlink_flashloader_start()
  * @param  addr Destination address, aligned to the programming unit of the device
  * @param  base Data, @p len bytes
  * @param  len  Number of bytes
  * @retval 0 on success, -1 on error
  * @note   No byte behind @p base + @p len is read. A partial last programming
  *         unit (word on STM32L0/L1, 64 byte block on STM32H7, loader block on
  *         the devices with a flash loader) is completed with the erased value
  *         (stlink_get_erased_pattern()).
  * @note   A page size of 0 (stlink_t::flash_pgsz) is rejected as
  *         STLINK_ERR_PARAM: the STM32F0/F1/F3 path stepped through the data
  *         by pages and never ended, the progress output of other families
  *         divided by it.
  * @note   STM32F0/F1/F3 lock the flash after every page. If it cannot be
  *         unlocked for the next one (unlock_flash_if()), -1 is returned and
  *         the flash loader is not run.
  */
int32_t stlink_flashloader_write(stlink_t *sl, flash_loader_t *fl, stm32_addr_t addr, uint8_t *base, uint32_t len) {
    uint32_t off;
    bool is_exclusively_otp = addr >= sl->otp_base && addr < sl->otp_base + sl->otp_size;
    bool is_exclusively_flash = addr >= sl->flash_base && addr < sl->flash_base + sl->flash_size;

    if(sl->flash_pgsz == 0) {
        ELOG("Flash page size unknown, not sure how to write\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    if((sl->flash_type == STM32_FLASH_TYPE_F2_F4) ||
        (sl->flash_type == STM32_FLASH_TYPE_F7) ||
        (sl->flash_type == STM32_FLASH_TYPE_L4) ||
        (sl->flash_type == STM32_FLASH_TYPE_H5) ||
        (sl->flash_type == STM32_FLASH_TYPE_L5) ||
        (sl->flash_type == STM32_FLASH_TYPE_U3) ||
        (sl->flash_type == STM32_FLASH_TYPE_U5) ||
        (sl->flash_type == STM32_FLASH_TYPE_WB0 && is_exclusively_flash)) {
        uint32_t buf_size = sl->sram_size - 0x1000;
        buf_size = buf_size > 0x8000 ? 0x8000 : buf_size;
        for(off = 0; off < len;) {
            uint32_t size = len - off > buf_size ? buf_size : len - off;
            if(stlink_flash_loader_run(sl, fl, addr + off, base + off, size) == -1) {
                ELOG("stlink_flash_loader_run(%#x) failed! == -1\n", (addr + off));
                check_flash_error(sl);
                return (-1);
            }

            off += size;
        }
    } else if(sl->flash_type == STM32_FLASH_TYPE_C5) {
        // C5 programs flash in 16-byte (128-bit) rows: four 32-bit words are
        // latched, then the controller commits one row per BSY cycle (RM0522;
        // matches the DFP mem_loader_program). Writing a single word leaves the
        // row incomplete and the controller stalls, so write whole rows via one
        // MEM-AP transfer and wait for BSY only once per row.
        const uint32_t row = 16;

        const uint32_t padded_len = (len + row - 1) & ~(row - 1);
        if(len != padded_len) { WLOG("Aligning data size to 16 bytes\n"); }

        DLOG("Starting %3u row write\n", padded_len / row);

        for(off = 0; off < padded_len; off += row) {
            uint32_t bytes_to_copy = len - off < row ? len - off : row;
            memcpy(sl->q_buf, base + off, bytes_to_copy);
            memset(sl->q_buf + bytes_to_copy, 0xFF, row - bytes_to_copy);

            if((off % sl->flash_pgsz) > (sl->flash_pgsz - row - 1)) {
                stlink_progress_write(sl, STLINK_PROGRESS_UNIT_PAGES, (off / sl->flash_pgsz + 1),
                                      (padded_len / sl->flash_pgsz), false);
            }

            if(stlink_write_mem32(sl, addr + off, (uint16_t)row)) {
                ELOG("stlink_write_mem32(%#x) failed! == -1\n", (addr + off));
                check_flash_error(sl);
                return (-1);
            }

            if(wait_flash_busy_checked(sl) || check_flash_error(sl)) {
                return (-1);
            }
        }

        stlink_progress_event(sl, STLINK_PROGRESS_WRITE_DONE, false);
    } else if(sl->flash_type == STM32_FLASH_TYPE_WB_WL ||
               sl->flash_type == STM32_FLASH_TYPE_G0 ||
               sl->flash_type == STM32_FLASH_TYPE_G4 ||
               sl->flash_type == STM32_FLASH_TYPE_C0) {

        DLOG("Starting %3u page write\n", len / sl->flash_pgsz);
        uint32_t data[2];
        for (off = 0; off < len; off += sizeof(data)) {
            if ((off % sl->flash_pgsz) >= (sl->flash_pgsz - sizeof(data))) {
                stlink_progress_write(sl, STLINK_PROGRESS_UNIT_PAGES, (off / sl->flash_pgsz + 1),
                                      (len / sl->flash_pgsz), false);
            }

            memset(&data, 0xFF, sizeof(data));
            memcpy(&data, base + off, (len - off) < sizeof(data) ? (len - off) : sizeof(data));
            for (uint8_t i = 0; i < sizeof(data) / sizeof(data[0]); i++) {
                stlink_write_debug32(sl, addr + off + i * sizeof(uint32_t), data[i]);
            }

            // wait for 'busy' bit in FLASH_SR to clear
            if(wait_flash_busy_checked(sl)) {
                return (-1);
            }
        }
        stlink_progress_event(sl, STLINK_PROGRESS_WRITE_DONE, false);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        uint32_t flash_regs_base = get_stm32l0_flash_base(sl);
        uint32_t pagesize = (flash_regs_base == STM32_FLASH_L0_REGS_ADDR)? L0_WRITE_BLOCK_SIZE : L1_WRITE_BLOCK_SIZE;
        uint8_t erased_pattern = stlink_get_erased_pattern(sl);

        DLOG("Starting %3u page write\n", len / sl->flash_pgsz);

        off = 0;

        if(len > pagesize) {
            if(stm32l1_write_half_pages(sl, fl, addr, base, len, pagesize)) {
                return (-1);
            } else {
                off = (uint32_t) ((uint64_t) (len / pagesize) * pagesize);
            }
        }

        // write remaining word in program memory
        for(; off < len; off += sizeof(uint32_t)) {
            uint8_t word[sizeof(uint32_t)];
            uint32_t chunk = (len - off < sizeof(word)) ? len - off : sizeof(word);

            if((off % sl->flash_pgsz) > (sl->flash_pgsz - 5)) {
                stlink_progress_write(sl, STLINK_PROGRESS_UNIT_PAGES, (off / sl->flash_pgsz + 1), (len / sl->flash_pgsz), false);
            }

            // complete a partial last word with the erased value, no read behind base + len
            memset(word, erased_pattern, sizeof(word));
            memcpy(word, base + off, chunk);
            stlink_write_debug32(sl, addr + off, stlink_buf_read_u32(word, 0));

            // wait for sr.busy to be cleared
            if(wait_flash_busy_checked(sl)) {
                return (-1);
            }

            // TODO: check redo write operation
        }
        stlink_progress_event(sl, STLINK_PROGRESS_WRITE_DONE, false);
    } else if((sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3) || (sl->flash_type == STM32_FLASH_TYPE_F1_XL)) {
        int32_t write_block_count = 0;
        for(off = 0; off < len; off += sl->flash_pgsz) {
            // adjust last write size
            uint32_t size = len - off > sl->flash_pgsz ? sl->flash_pgsz : len - off;

            // unlock and set programming mode
            if(unlock_flash_if(sl)) {
                return (-1);
            }

            DLOG("Finished unlocking flash, running loader!\n");

            if(stlink_flash_loader_run(sl, fl, addr + off, base + off, size) == -1) {
                ELOG("stlink_flash_loader_run(%#x) failed! == -1\n", (addr + off));
                check_flash_error(sl);
                return (-1);
            }

            lock_flash(sl);

            // show progress; writing procedure is slow and previous errors are
            // misleading
            stlink_progress_write(sl, STLINK_PROGRESS_UNIT_PAGES, ++write_block_count,
                                  (len + sl->flash_pgsz - 1) / sl->flash_pgsz, true);
        }
        stlink_progress_event(sl, STLINK_PROGRESS_WRITE_DONE, true);
    } else if(sl->flash_type == STM32_FLASH_TYPE_H7) {
        uint8_t erased_pattern = stlink_get_erased_pattern(sl);

        /* Program STM32H7x in blocks of 64 bytes, a whole number of flash words on every line:
         * 2 flash words of 256 bits on STM32H742/743/750/753 (RM0433 Rev 9), STM32H745/747/755/757
         * (RM0399 Rev 5) and STM32H723/725/730/733/735 (RM0468 Rev 3), 4 flash words of 128 bits
         * on STM32H7A3/7B3/7B0 (RM0455 Rev 13). The flash controller executes one write command
         * while the next one waits in its write queue, and stalls the bus while the queue is
         * full, so a block is written in one transfer and QW is polled once per block
         * (wait_flash_busy()). */
        for(off = 0; off < len;) {
            uint32_t chunk = (len - off > 64) ? 64 : len - off;
            memcpy(sl->q_buf, base + off, chunk);
            // complete a partial last block with the erased value, not with stale q_buf data
            memset(sl->q_buf + chunk, erased_pattern, 64 - chunk);

            if(stlink_write_mem32(sl, addr + off, 64)) {
                ELOG("stlink_write_mem32(%#x) failed! == -1\n", (addr + off));
                check_flash_error(sl);
                return (-1);
            }

            if(wait_flash_busy_checked(sl)) {
                return (-1);
            }

            off += chunk;

            // show progress
            stlink_progress_write(sl, STLINK_PROGRESS_UNIT_BYTES, off, len, true);
        }
        stlink_progress_event(sl, STLINK_PROGRESS_WRITE_DONE, true);
    } else if((sl->flash_type == STM32_FLASH_TYPE_WB0) && is_exclusively_otp) {
        // WB0 OTP area can not be written with BURSTWRITE as implemented in flashloader
        // Writes are done as 32bit words, out of bounds bytes are written as 0xFF (no change to flash)
        for(off = 0; off < len; ) {
            uint32_t current_addr = addr + off;
            uint32_t remaining = len - off;
            uint32_t word_base = current_addr & (~0x03);
            uint32_t unused_front = current_addr - word_base;
            uint32_t max_bytes = 4 - unused_front;
            uint32_t bytes_to_copy = remaining < max_bytes ? remaining : max_bytes;

            uint32_t data_word = 0xFFFFFFFF;
            memcpy(((uint8_t*)&data_word) + unused_front, base + off, bytes_to_copy);

            stlink_write_debug32(sl, STM32_FLASH_WB0_IRQRAW, STM32_FLASH_WB0_IRQ_ALL);
            stlink_write_debug32(sl, STM32_FLASH_WB0_DATA0, data_word);
            stlink_write_debug32(sl, STM32_FLASH_WB0_ADDRESS, (current_addr) >> 2);
            stlink_write_debug32(sl, STM32_FLASH_WB0_COMMAND, STM32_FLASH_WB0_CMD_OTPWRITE);

            if (wait_flash_busy_checked(sl) || check_flash_error(sl)) {
                ELOG("Failed to writing OTP word at 0x%08X!\n", current_addr);
                return (-1);
            }
            off += bytes_to_copy;
        }
    } else {
        return (-1);
    }

    return check_flash_error(sl);
}

/*
 * STM32L4 devices with FLASH_SR.PEMPTY boot from system memory instead of main
 * flash while PEMPTY is set. The flag is only re-evaluated on power-on reset or
 * option byte loading, so after programming a previously empty device it stays
 * set and a plain system reset starts the bootloader. Clear it (by toggling,
 * RM0394/RM0432) once the first flash word is programmed. This also recovers
 * devices left in that state by older stlink versions.
 */
static void stlink_l4_sync_pempty(stlink_t *sl) {
    uint32_t sr, first_word;

    switch(sl->chip_id) {
    case STM32_CHIPID_L41x_L42x:
    case STM32_CHIPID_L43x_L44x:
    case STM32_CHIPID_L45x_L46x:
    case STM32_CHIPID_L4PX:
    case STM32_CHIPID_L4Rx:
        break;
    default:
        return; // L47x/L48x, L49x/L4Ax: no PEMPTY flag (bit 17 reserved)
    }

    if(stlink_read_debug32(sl, STM32_FLASH_L4_SR, &sr) ||
       stlink_read_debug32(sl, STM32_FLASH_BASE, &first_word)) {
        return;
    }

    if((sr & (1u << STM32_FLASH_L4_SR_PEMPTY)) && first_word != 0xffffffff) {
        DLOG("Clearing FLASH_SR.PEMPTY so the device boots from main flash\n");
        stlink_write_debug32(sl, STM32_FLASH_L4_SR, (1u << STM32_FLASH_L4_SR_PEMPTY));
    }
}

/**
  * @brief  Finish programming: clear the programming bit, lock the flash,
  *         unmask the interrupts and restore the DMA state.
  * @param  sl Pointer to the stlink context
  * @param  fl State from stlink_flashloader_start()
  * @retval 0 on success, -1 if FLASH_PECR of an STM32L0/L1 cannot be read
  * @note   STM32L0/L1: the lock bits are set in the value read from FLASH_PECR.
  *         Without that value nothing is written to the register; the
  *         interrupts and the DMA state are restored in every case.
  */
int32_t stlink_flashloader_stop(stlink_t *sl, flash_loader_t *fl) {
    uint32_t dhcsr;
    int32_t ret = 0;

    if(sl->flash_type == STM32_FLASH_TYPE_L4) {
        stlink_l4_sync_pempty(sl);
    }

    if((sl->flash_type == STM32_FLASH_TYPE_C0) ||
        (sl->flash_type == STM32_FLASH_TYPE_F0_F1_F3) ||
        (sl->flash_type == STM32_FLASH_TYPE_F1_XL) ||
        (sl->flash_type == STM32_FLASH_TYPE_F2_F4) ||
        (sl->flash_type == STM32_FLASH_TYPE_F7) ||
        (sl->flash_type == STM32_FLASH_TYPE_G0) ||
        (sl->flash_type == STM32_FLASH_TYPE_G4) ||
        (sl->flash_type == STM32_FLASH_TYPE_H7) ||
        (sl->flash_type == STM32_FLASH_TYPE_L4) ||
        (sl->flash_type == STM32_FLASH_TYPE_L5) ||
        (sl->flash_type == STM32_FLASH_TYPE_U3) ||
        (sl->flash_type == STM32_FLASH_TYPE_U5) ||
        (sl->flash_type == STM32_FLASH_TYPE_H5) ||
        (sl->flash_type == STM32_FLASH_TYPE_WB_WL) ||
        (sl->flash_type == STM32_FLASH_TYPE_C5)) {

        clear_flash_cr_pg(sl, BANK_1);
        if((sl->flash_type == STM32_FLASH_TYPE_H7 && sl->chip_flags & CHIP_F_HAS_DUAL_BANK) ||
            sl->flash_type == STM32_FLASH_TYPE_F1_XL) {
            clear_flash_cr_pg(sl, BANK_2);
        }
        lock_flash(sl);
    } else if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        uint32_t val;
        uint32_t flash_regs_base = get_stm32l0_flash_base(sl);

        // reset lock bits; without the current value of FLASH_PECR nothing is written to it
        if(read_flash_reg(sl, flash_regs_base + FLASH_PECR_OFF, &val)) {
            ret = -1;
        } else {
            val |= (1 << 0) | (1 << 1) | (1 << 2);
            stlink_write_debug32(sl, flash_regs_base + FLASH_PECR_OFF, val);
        }
    }

    // enable interrupt
    if(!stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr)) {
        stlink_write_debug32(sl, STM32_REG_DHCSR, STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_DEBUGEN |
                             (dhcsr & (~STM32_REG_DHCSR_C_MASKINTS)));
    }

    // restore DMA state
    set_dma_state(sl, fl, 1);

    return (ret);
}
