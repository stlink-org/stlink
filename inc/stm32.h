/**
  ******************************************************************************
  * @file             stm32.h
  * @brief            STM32-specific defines & identification parametres
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef STM32_H
#define STM32_H

#include <stdint.h>


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/* STM32 Cortex-M core ids (CPUTAPID) */
enum stm32_core_id {
    STM32_CORE_ID_M0_SWD        = ((uint32_t) 0x0bb11477), // (RM0091 Section 32.5.3) F0 SW-DP
    STM32_CORE_ID_M0P_SWD       = ((uint32_t) 0x0bc11477), // (RM0444 Section 40.5.3) G0 SW-DP
                                                           // (RM0377 Section 27.5.3) L0 SW-DP
    STM32_CORE_ID_M3_r1p1_SWD   = ((uint32_t) 0x1ba01477), // (RM0008 Section 31.8.3) F1 SW-DP
    STM32_CORE_ID_M3_r1p1_JTAG  = ((uint32_t) 0x3ba00477), // (RM0008 Section 31.6.3) F1 JTAG
    STM32_CORE_ID_M3_r2p0_SWD   = ((uint32_t) 0x2ba01477), // (RM0033 Section 32.8.3) F2 SW-DP
                                                           // (RM0038 Section 30.8.3) L1 SW-DP
    STM32_CORE_ID_M3_r2p0_JTAG  = ((uint32_t) 0x0ba00477), // (RM0033 Section 32.6.3) F2 JTAG
                                                           // (RM0038 Section 30.6.2) L1 JTAG
    STM32_CORE_ID_M4_r0p1_SWD   = ((uint32_t) 0x1ba01477), // text of (RM0316 Section 33.8.3) F3, (RM0351 Section
                                                           // 48.8.3) L4 and (RM0432 Section 57.8.3) L4+ SW-DP; the
                                                           // tables "SW-DP registers" of RM0351 and RM0432 give
                                                           // 0x2ba01477 as IDCODE of the SW-DP
    STM32_CORE_ID_M4_r0p1_JTAG  = ((uint32_t) 0x4ba00477), // (RM0316 Section 33.6.3) F3 JTAG
                                                           // (RM0351 Section 48.6.3) L4 JTAG
                                                           // (RM0432 Section 57.6.3) L4+ JTAG
    STM32_CORE_ID_M4F_r0p1_SWD  = ((uint32_t) 0x2ba01477), // (RM0090 Section 38.8.3) F4 SW-DP
                                                           // (RM0440 chapter "Debug support (DBG)") G4 SW-DP
    STM32_CORE_ID_M4F_r0p1_JTAG = ((uint32_t) 0x4ba00477), // (RM0090 Section 38.6.3) F4 JTAG
                                                           // (RM0440 chapter "Debug support (DBG)") G4 JTAG
    STM32_CORE_ID_M7F_SWD       = ((uint32_t) 0x5ba02477), // (RM0385 Section 40.8.3) F7 SW-DP
                                                           // (RM0473 Section 33.4.4) WB SW-DP
                                                           // (RM0453 Section 38.4.1) WL SW-DP
    STM32_CORE_ID_M7F_JTAG      = ((uint32_t) 0x5ba00477), // (RM0385 Section 40.6.3) F7 JTAG
    STM32_CORE_ID_M7F_M33_SWD   = ((uint32_t) 0x6ba02477), // (RM0481 Section 58.3.3) H5 SW-DP
                                                           // (RM0433 Section 60.4.1) H7 SW-DP
    STM32_CORE_ID_M7F_M33_JTAG  = ((uint32_t) 0x6ba00477), // (RM0481 Section 58.3.1) H5 JTAG
                                                           // (RM0433 Section 60.4.1) H7 JTAG
                                                           // (RM0473 Section 33.4.1) WB JTAG
                                                           // (RM0453 Section 38.3.8) WL JTAG
    STM32_CORE_ID_M33_SWD       = ((uint32_t) 0x0be02477), // (RM0438 Section 52.2.10) L5 SW-DP
                                                           // (RM0487 Section 57.3.3) U3 SW-DP
                                                           // (RM0456 Section 75.3.3) U5 SW-DP
    STM32_CORE_ID_M33_JTAGD     = ((uint32_t) 0x0be01477), // (RM0438 Section 52.2.10) L5 JTAG-DP
                                                           // (RM0487 Section 57.3.3) U3 JTAG-DP
                                                           // (RM0456 Section 75.3.3) U5 JTAG-DP
    STM32_CORE_ID_M33_JTAG      = ((uint32_t) 0x0ba04477), // (RM0438 Section 52.2.8) L5 JTAG
                                                           // (RM0487 Section 57.3.1) U3 JTAG
                                                           // (RM0456 Section 75.3.1) U5 JTAG
};

/* STM32 flash types */
enum stm32_flash_type {
    STM32_FLASH_TYPE_UNKNOWN   =  0,
    STM32_FLASH_TYPE_C0        =  1,
    STM32_FLASH_TYPE_F0_F1_F3  =  2,
    STM32_FLASH_TYPE_F1_XL     =  3,
    STM32_FLASH_TYPE_F2_F4     =  4,
    STM32_FLASH_TYPE_F7        =  5,
    STM32_FLASH_TYPE_G0        =  6,
    STM32_FLASH_TYPE_G4        =  7,
    STM32_FLASH_TYPE_H7        =  8,
    STM32_FLASH_TYPE_L0_L1     =  9,
    STM32_FLASH_TYPE_L4        = 10,
    STM32_FLASH_TYPE_L5        = 11,
    /**
     * @deprecated Alias of STM32_FLASH_TYPE_L5 (same value), kept for source
     * compatibility with v1.9.0, where STM32L5 and STM32U5 shared this flash
     * type. Since v1.9.1 STM32U5 devices report STM32_FLASH_TYPE_U5.
     */
    STM32_FLASH_TYPE_L5_U5     = STM32_FLASH_TYPE_L5,
    STM32_FLASH_TYPE_WB_WL     = 12,
    STM32_FLASH_TYPE_WB0       = 13,
    STM32_FLASH_TYPE_H5        = 14,
    STM32_FLASH_TYPE_C5        = 15,
    STM32_FLASH_TYPE_U5        = 16,
    STM32_FLASH_TYPE_U3        = 17,
};

/* STM32 chip-ids */
// See DBGMCU_IDCODE register (0xE0042000) in appropriate programming manual
// stm32 chipids, only lower 12 bits...

enum stm32_chipids {
    STM32_CHIPID_UNKNOWN          = 0x000,

    STM32_CHIPID_WL3x             = 0x027, /* RM0511, p.176 PART_NUMBER in JTAG_ID */
    STM32_CHIPID_WB05             = 0x028, /* RM0491, p.116 PART_NUMBER in JTAG_ID */
    STM32_CHIPID_WB06_WB07        = 0x01e, /* RM0530, p.125 PART_NUMBER in JTAG_ID */
    STM32_CHIPID_WB09             = 0x032, /* RM0505, p.167 PART_NUMBER in JTAG_ID */
    STM32_CHIPID_F1_MD            = 0x410, /* medium density */
    STM32_CHIPID_F2               = 0x411,
    STM32_CHIPID_F1_LD            = 0x412, /* low density */
    STM32_CHIPID_F4               = 0x413,
    STM32_CHIPID_F1_HD            = 0x414, /* high density */
    STM32_CHIPID_L4               = 0x415,
    STM32_CHIPID_L1_MD            = 0x416, /* medium density */
    STM32_CHIPID_L0_CAT3          = 0x417,
    STM32_CHIPID_F1_CONN          = 0x418, /* connectivity line */
    STM32_CHIPID_F4_HD            = 0x419, /* high density */
    STM32_CHIPID_F1_VL_MD_LD      = 0x420, /* value line medium & low density */
    STM32_CHIPID_F446             = 0x421,
    STM32_CHIPID_F3               = 0x422,
    STM32_CHIPID_F4_LP            = 0x423,
    STM32_CHIPID_L0_CAT2          = 0x425,
    STM32_CHIPID_L1_MD_PLUS       = 0x427, /* medium density plus */
    STM32_CHIPID_F1_VL_HD         = 0x428, /* value line high density */
    STM32_CHIPID_L1_CAT2          = 0x429,
    STM32_CHIPID_U3B5_U3C5        = 0x42a, /* RM0487, p.2848 */
    STM32_CHIPID_U356_U366        = 0x42b, /* RM0487, p.2848 */
    STM32_CHIPID_F1_XLD           = 0x430, /* extra low density plus */
    STM32_CHIPID_F411xx           = 0x431,
    STM32_CHIPID_F37x             = 0x432,
    STM32_CHIPID_F4_DE            = 0x433,
    STM32_CHIPID_F4_DSI           = 0x434,
    STM32_CHIPID_L43x_L44x        = 0x435,
    STM32_CHIPID_L1_MD_PLUS_HD    = 0x436, /* medium density plus & high density */
    STM32_CHIPID_L152_RE          = 0x437,
    STM32_CHIPID_F334             = 0x438,
    STM32_CHIPID_F3xx_SMALL       = 0x439,
    STM32_CHIPID_F0               = 0x440,
    STM32_CHIPID_F412             = 0x441,
    STM32_CHIPID_F09x             = 0x442,
    STM32_CHIPID_C011xx           = 0x443, /* RM0490 (Rev. 5), section 30.10.1 "DBG device ID code register (DBG_IDCODE)" */
    STM32_CHIPID_F0xx_SMALL       = 0x444,
    STM32_CHIPID_F04              = 0x445,
    STM32_CHIPID_F303_HD          = 0x446, /* high density */
    STM32_CHIPID_L0_CAT5          = 0x447,
    STM32_CHIPID_F0_CAN           = 0x448,
    STM32_CHIPID_F7               = 0x449, /* Nucleo F746ZG board */
    STM32_CHIPID_C051xx           = 0x44C, /* RM0490 (Rev. 5), section 30.10.1 "DBG device ID code register (DBG_IDCODE)" */
    STM32_CHIPID_C091xx_C92xx     = 0x44D, /* RM0490 (Rev. 5), section 30.10.1 "DBG device ID code register (DBG_IDCODE)" */
    STM32_CHIPID_C55x_C56x        = 0x44E, /* RM0522, DBGMCU_IDCODE DEV_ID */
    STM32_CHIPID_C53x_C54x        = 0x44F, /* RM0522, DBGMCU_IDCODE DEV_ID */
    STM32_CHIPID_H74xxx           = 0x450, /* RM0433, p.3189 */
    STM32_CHIPID_F76xxx           = 0x451,
    STM32_CHIPID_F72xxx           = 0x452, /* Nucleo F722ZE board */
    STM32_CHIPID_C031xx           = 0x453, /* RM0490 (Rev. 5), section 30.10.1 "DBG device ID code register (DBG_IDCODE)" */
    STM32_CHIPID_U375_U385        = 0x454, /* RM0487, p.2848 */
    STM32_CHIPID_U535_U545        = 0x455, /* RM0456, p.3617 */
    STM32_CHIPID_G0_CAT4          = 0x456, /* G051/G061 */
    STM32_CHIPID_L0_CAT1          = 0x457,
    STM32_CHIPID_F410             = 0x458,
    STM32_CHIPID_U031xx           = 0x459,
    STM32_CHIPID_C59x_C5Ax        = 0x45A, /* RM0522, DBGMCU_IDCODE DEV_ID */
    STM32_CHIPID_G0_CAT2          = 0x460, /* G07x/G08x */
    STM32_CHIPID_L496x_L4A6x      = 0x461,
    STM32_CHIPID_L45x_L46x        = 0x462,
    STM32_CHIPID_F413             = 0x463,
    STM32_CHIPID_L41x_L42x        = 0x464,
    STM32_CHIPID_G0_CAT1          = 0x466, /* G03x/G04x */
    STM32_CHIPID_G0_CAT3          = 0x467, /* G0Bx/G0Cx */
    STM32_CHIPID_G4_CAT2          = 0x468, /* RM0440, section 46.6.1 "MCU device ID code" */
    STM32_CHIPID_G4_CAT3          = 0x469,
    STM32_CHIPID_L4Rx             = 0x470, /* RM0432, p.2247, found on the STM32L4R9I-DISCO board */
    STM32_CHIPID_L4PX             = 0x471, /* RM0432, p.2247 */
    STM32_CHIPID_L5x2xx           = 0x472, /* RM0438, p.2157 */
    STM32_CHIPID_U5Fx_U5Gx        = 0x476, /* RM0456, p.3617 */
    STM32_CHIPID_H52_H53xx        = 0x478, /* RM0481, p.3085 */
    STM32_CHIPID_G4_CAT4          = 0x479,
    STM32_CHIPID_H5Ex_H5Fx        = 0x47A, /* STM32H5E4/H5E5/H5F4/H5F5, DBGMCU_IDCODE DEV_ID */
    STM32_CHIPID_H7Ax             = 0x480, /* RM0455, p.2863 */
    STM32_CHIPID_U59x_U5Ax        = 0x481, /* RM0456, p.3617 */
    STM32_CHIPID_U575_U585        = 0x482, /* RM0456, p.3617 */
    STM32_CHIPID_H72x             = 0x483, /* RM0468, p.3199 */
    STM32_CHIPID_H5xx             = 0x484, /* RM0481, p.3085 */
    STM32_CHIPID_U073xx_U083xx    = 0x489,
    STM32_CHIPID_C071xx           = 0x493, /* RM0490 (Rev. 5), section 30.10.1 "DBG device ID code register (DBG_IDCODE)" */
    STM32_CHIPID_WB55             = 0x495,
    STM32_CHIPID_WLE              = 0x497,
};

/* Constant STM32 option bytes base memory address */
#define STM32_OPTION_BYTES_BASE_C0  ((uint32_t) 0x1fff7800)

#define STM32_OPTION_BYTES_BASE_F4  ((uint32_t) 0x40023c14)

#define STM32_OPTION_BYTES_BASE_H7  ((uint32_t) 0x52002020)

#define STM32_OPTION_BYTES_BASE_L0  ((uint32_t) 0x1ff80000)
#define STM32_OPTION_BYTES_BASE_L1  ((uint32_t) 0x1ff80000)

#define STM32_OPTION_BYTES_BASE_F7  ((uint32_t) 0x1fff0000)

#define STM32_OPTION_BYTES_BASE_G0  ((uint32_t) 0x1fff7800)
#define STM32_OPTION_BYTES_BASE_L4  ((uint32_t) 0x1fff7800)

#define STM32_OPTION_BYTES_BASE_F2  ((uint32_t) 0x1fffc000)

#define STM32_OPTION_BYTES_BASE_F0  ((uint32_t) 0x1ffff800)
#define STM32_OPTION_BYTES_BASE_F1  ((uint32_t) 0x1ffff800)
#define STM32_OPTION_BYTES_BASE_F3  ((uint32_t) 0x1ffff800)
#define STM32_OPTION_BYTES_BASE_G4  ((uint32_t) 0x1ffff800)

/* ============ */
/* Old defines, formerly in common.c (later common_legacy.c), are below */
/* ============ */

/* Constant STM32 memory address */
#define STM32_SRAM_BASE             ((uint32_t) 0x20000000)
#define STM32_FLASH_BASE            ((uint32_t) 0x08000000)
#define STM32_FLASH_SECURE_BASE     ((uint32_t) 0x0c000000) // TrustZone secure alias of the flash (STM32L5/U5)

#define STM32_F1_FLASH_BANK2_BASE   ((uint32_t) 0x08080000)
#define STM32_H7_FLASH_BANK2_BASE   ((uint32_t) 0x08100000)

// watchdog freeze + RCC constants fixes
// F1 (despite the name): DBGMCU_CR, DBG_IWDG_STOP bit 8, DBG_WWDG_STOP bit 9 (RM0008, RM0041)
#define STM32F0_DBGMCU_CR           ((uint32_t) 0xe0042004)
#define STM32F0_DBGMCU_CR_IWDG_STOP             8
#define STM32F0_DBGMCU_CR_WWDG_STOP             9

// also F3 DBGMCU_APB1_FZ (RM0313, RM0316, RM0364, RM0365, RM0366) and G4 (RM0440)
#define STM32F4_DBGMCU_APB1FZR1     ((uint32_t) 0xe0042008)
#define STM32F4_DBGMCU_APB1FZR1_WWDG_STOP       11
#define STM32F4_DBGMCU_APB1FZR1_IWDG_STOP       12

#define STM32L0_DBGMCU_APB1_FZ      ((uint32_t) 0x40015808)
#define STM32L0_DBGMCU_APB1_FZ_WWDG_STOP        11
#define STM32L0_DBGMCU_APB1_FZ_IWDG_STOP        12

#define STM32L1_DBGMCU_APB1_FZ      ((uint32_t) 0xe0042008)
#define STM32L1_DBGMCU_APB1_FZ_WWDG_STOP        11
#define STM32L1_DBGMCU_APB1_FZ_IWDG_STOP        12

// L5 DBGMCU_APB1FZR1 (RM0438), U3/U5 DBGMCU_APB1LFZR (RM0487, RM0456): same address and bits
#define STM32L5_U3_U5_DBGMCU_APB1_FZR1 ((uint32_t) 0xe0044008)
#define STM32L5_U3_U5_DBGMCU_APB1_FZR1_WWDG_STOP 11
#define STM32L5_U3_U5_DBGMCU_APB1_FZR1_IWDG_STOP 12

// H7: the independent watchdog is frozen through DBGMCU_APB4FZ1 (bit 18, WDGLSD1 in RM0433)
#define STM32H7_DBGMCU_APB4FZ1      ((uint32_t) 0x5c001054)
#define STM32H7_DBGMCU_APB4FZ1_IWDG_STOP        18

#define STM32WB_DBGMCU_APB1FZR1     ((uint32_t) 0xe004203c)
#define STM32WB_DBGMCU_APB1FZR1_WWDG_STOP       11
#define STM32WB_DBGMCU_APB1FZR1_IWDG_STOP       12

// H7: WWDG1 lives in DBG_APB3FZ1 and was never frozen (RM0433)
#define STM32H7_DBGMCU_APB3FZ1      ((uint32_t) 0x5c001034)
#define STM32H7_DBGMCU_APB3FZ1_WWDG1_STOP      6

// F0/C0/U0 keep DBGMCU at 0x40015800 (RM0091, RM0360, RM0490, RM0503); layout as L0
#define STM32F0_C0_DBGMCU_APB1_FZ   ((uint32_t) 0x40015808)

// C5/H5 keep DBGMCU at 0x44024000 (RM0522, RM0481, RM0517): DBGMCU_APB1LFZR, address
// for software; the debugger view of the same register is 0xE00E4008
#define STM32C5_H5_DBGMCU_APB1_FZ   ((uint32_t) 0x44024008)
#define STM32C5_H5_DBGMCU_APB1_FZ_WWDG_STOP  11
#define STM32C5_H5_DBGMCU_APB1_FZ_IWDG_STOP  12

// WL3x has a DBGMCU (RM0511, DBG_APB0_FZ)
#define STM32WL3_DBGMCU_APB0_FZ     ((uint32_t) 0x40008004)
#define STM32WL3_DBGMCU_APB0_FZ_IWDG_STOP     14

#define STM32C0_RCC_AHBENR          ((uint32_t) 0x40021038) // RM0490 (Rev. 5), section 6.4.24 "RCC register map"
#define STM32C0_RCC_DMAEN           ((uint32_t) 0x00000001) // DMAEN // RM0490 (Rev. 5), section 6.4.24 "RCC register map"

// == STM32C5 == (RM0522)
// C5 RCC register map: RCC_BASE = AHB3PERIPH_BASE(0x44020000) + 0x0C00,
// AHB1ENR is at RCC_BASE + 0x088.
// DMA clocks: LPDMA1EN@0 | LPDMA2EN@1.
#define STM32C5_RCC_AHB1ENR 0x44020C88 // RM0522, RCC AHB1 peripheral clock enable register
#define STM32C5_RCC_DMAEN 0x00000003   // LPDMA2EN | LPDMA1EN

#define STM32F1_RCC_AHBENR          ((uint32_t) 0x40021014)
#define STM32F1_RCC_DMAEN           ((uint32_t) 0x00000003) // DMA2EN | DMA1EN

#define STM32F4_RCC_AHB1ENR         ((uint32_t) 0x40023830)
#define STM32F4_RCC_DMAEN           ((uint32_t) 0x00600000) // DMA2EN | DMA1EN

#define STM32G0_RCC_AHBENR          ((uint32_t) 0x40021038)
#define STM32G0_RCC_DMAEN           ((uint32_t) 0x00000003) // DMA2EN | DMA1EN

#define STM32G4_RCC_AHB1ENR         ((uint32_t) 0x40021048)
#define STM32G4_RCC_DMAEN           ((uint32_t) 0x00000003) // DMA2EN | DMA1EN

#define STM32L0_RCC_AHBENR          ((uint32_t) 0x40021030)
#define STM32L0_RCC_DMAEN           ((uint32_t) 0x00000001) // DMAEN

#define STM32L1_RCC_AHBENR          ((uint32_t) 0x4002381c)
// L1: DMA1EN@24, DMA2EN@25 (RM0038, AHBENR); old value enabled GPIOE/F
#define STM32L1_RCC_DMAEN           ((uint32_t) 0x03000000) // DMA2EN | DMA1EN

#define STM32L5_RCC_AHB1ENR         ((uint32_t) 0x40021048) // RM0438, p.91,377
#define STM32L5_RCC_DMAEN           ((uint32_t) 0x00000007) // DMAMUX1EN | DMA2EN | DMA1EN // RM0438
#define STM32L5_PWR_CR1             ((uint32_t) 0x40007000) // RM0438, p.93,324
#define STM32L5_PWR_CR1_VOS                     9

#define STM32U3_RCC_BASE            ((uint32_t) 0x40030c00)   // RM0487, p.113
#define STM32U3_RCC_AHB1ENR1        (STM32U3_RCC_BASE + 0x88) // RM0487, p.434
#define STM32U3_RCC_AHB1_DMAEN      ((uint32_t) 0x00000001)   // GPDMA1EN // RM0487, p.442
#define STM32U3_RCC_AHB1ENR2        (STM32U3_RCC_BASE + 0x94) // RM0487, p.444
#define STM32U3_RCC_AHB2_PWREN      ((uint32_t) 0x00000004)   // RM0487, p.444
#define STM32U3_RCC_CR              (STM32U3_RCC_BASE + 0x00) // RM0487, p.417
#define STM32U3_RCC_CR_MSISON                   0
#define STM32U3_RCC_CR_MSISRDY                  2
#define STM32U3_RCC_CFGR4           (STM32U3_RCC_BASE + 0x28) // RM0487, p.478
#define STM32U3_RCC_CFGR4_BOOSTSEL              0
#define STM32U3_PWR_VOSR            ((uint32_t) 0x4003080c)   // RM0487, p.113,391
#define STM32U3_PWR_VOSR_R1EN                   0
#define STM32U3_PWR_VOSR_R2EN                   1
#define STM32U3_PWR_VOSR_BOOSTEN                8
#define STM32U3_PWR_VOSR_R1RDY                  16
#define STM32U3_PWR_VOSR_R2RDY                  17
#define STM32U3_PWR_VOSR_BOOSTRDY               24

#define STM32U5_RCC_AHB1ENR         ((uint32_t) 0x46020c88) // RM0456, p.145,553
#define STM32U5_RCC_AHB1_DMAEN      ((uint32_t) 0x00040001) // GPDMAEN | DMA2DEN // RM0456, p.553
#define STM32U5_RCC_AHB3ENR         ((uint32_t) 0x46020c94) // RM0456, p.145,561
#define STM32U5_RCC_AHB3_DMAEN      ((uint32_t) 0x00000200) // LPDMA1EN // RM0456, p.561

#define STM32H7_RCC_AHB1ENR         ((uint32_t) 0x58024538)
#define STM32H7_RCC_DMAEN           ((uint32_t) 0x00000003) // DMA2EN | DMA1EN

#define STM32WB_RCC_AHB1ENR         ((uint32_t) 0x58000048)
// One mask for WB and WL: DMA1EN@0, DMA2EN@1 (not on WB10/15/1M/30/50), DMAMUX1EN@2
#define STM32WB_RCC_DMAEN           ((uint32_t) 0x00000007) // DMAMUX1EN | DMA2EN | DMA1EN

#define STM32WB0_FLASH_BASE         ((uint32_t) 0x10040000)
#define STM32WB0_JTAG_ID            ((uint32_t) 0x40000004)
#define STM32WB0_JTAG_PART_NR                   12
#define STM32WB0_RCC_AHBENR         ((uint32_t) 0x48400050)
#define STM32WB0_RCC_AHB_DMAEN      ((uint32_t) 0x00000001)
#define STM32WB0_RCC_APB0ENR        ((uint32_t) 0x48400054)
#define STM32WB0_RCC_APB0_WDGEN     ((uint32_t) 0x00004000)

// H5 RCC register map: RCC at 0x44020C00, AHB1ENR at offset 0x088 (RM0481)
#define STM32H5_RCC_AHB1ENR         ((uint32_t) 0x44020C88)
#define STM32H5_RCC_DMAEN           ((uint32_t) 0x00000003) // GPDMA2EN | GPDMA1EN

// U5 keeps PWR at 0x46020800 (RM0456)
#define STM32U5_PWR_CR1             ((uint32_t) 0x46020800) // RM0456

/*
 * Deprecated, kept for source compatibility with v1.9.0.
 * Names installed with v1.9.0 that have been renamed since: aliases of their
 * successors, with the same values. Do not use them in new code.
 */
/** @deprecated Use STM32H7_DBGMCU_APB4FZ1 (same register, named as in RM0433). */
#define STM32H7_DBGMCU_APB1HFZ                  STM32H7_DBGMCU_APB4FZ1
/** @deprecated Use STM32H7_DBGMCU_APB4FZ1_IWDG_STOP. */
#define STM32H7_DBGMCU_APB1HFZ_IWDG_STOP        STM32H7_DBGMCU_APB4FZ1_IWDG_STOP

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // STM32_H
