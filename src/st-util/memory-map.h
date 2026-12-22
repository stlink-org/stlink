/**
  ******************************************************************************
  * @file             memory-map.h
  * @brief            Tool: st-util
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef MEMORY_MAP_H
#define MEMORY_MAP_H

#include <stdint.h>

#include <stm32.h>

/* Start of the address range with the system memory, the OTP area and the option bytes;
 * the regions of memory_map_regions[] below it are boot memory, flash aliases and RAM. */
#define MEMORY_MAP_SYSTEM 0x1ff00000

/* Regions of the gdb memory map that the device parameters (flash, SRAM, system memory,
 * option bytes at a memory address) do not describe. A region at address 0 replaces the
 * alias of the flash there; entries from MEMORY_MAP_SYSTEM on replace the option bytes
 * of the device parameters. */
static const struct memory_map_region {
    uint32_t chip_id;
    const char *type; // "ram" or "rom"
    uint32_t start;
    uint32_t length;  // 0: size of the flash
} memory_map_regions[] = {
    {STM32_CHIPID_F2,            "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F4,            "rom", 0x00000000, 0x100000},   // code = sram, bootrom or flash
    {STM32_CHIPID_F4,            "ram", 0x10000000, 0x10000},    // CCM RAM
    {STM32_CHIPID_F4,            "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_F4,            "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F4_HD,         "ram", 0x10000000, 0x10000},    // CCM RAM
    {STM32_CHIPID_F4_HD,         "ram", 0x60000000, 0x10000000}, // FMC bank 1 (NOR/PSRAM/SRAM)
    {STM32_CHIPID_F4_HD,         "ram", 0x70000000, 0x20000000}, // FMC bank 2 & 3 (NAND flash)
    {STM32_CHIPID_F4_HD,         "ram", 0x90000000, 0x10000000}, // FMC bank 4 (PC card)
    {STM32_CHIPID_F4_HD,         "ram", 0xc0000000, 0x20000000}, // FMC SDRAM bank 1 & 2
    {STM32_CHIPID_F4_HD,         "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F446,          "rom", 0x00000000, 0x100000},   // code = sram, bootrom or flash
    {STM32_CHIPID_F446,          "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_F446,          "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F411xx,        "rom", 0x00000000, 0x100000},   // code = sram, bootrom or flash
    {STM32_CHIPID_F411xx,        "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_F411xx,        "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F4_DE,         "rom", 0x00000000, 0x80000},    // code = sram, bootrom or flash
    {STM32_CHIPID_F4_DE,         "rom", 0x1fff7800, 0x210},      // OTP area
    {STM32_CHIPID_F4_DE,         "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F4_LP,         "rom", 0x1fffc000, 0x10},       // option bytes
    {STM32_CHIPID_F4_DSI,        "rom", 0x1fffc000, 0x10},       // option bytes
    {STM32_CHIPID_F412,          "rom", 0x1fffc000, 0x10},       // option bytes
    {STM32_CHIPID_F410,          "rom", 0x1fffc000, 0x10},       // option bytes
    {STM32_CHIPID_F413,          "rom", 0x1fffc000, 0x10},       // option bytes

    {STM32_CHIPID_F7,            "ram", 0x00000000, 0x4000},     // ITCM RAM (16 KiB)
    {STM32_CHIPID_F7,            "rom", 0x00200000, 0},          // flash on the ITCM interface
    {STM32_CHIPID_F7,            "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals

    {STM32_CHIPID_F76xxx,        "ram", 0x00000000, 0x4000},     // ITCM RAM (16 KiB)
    {STM32_CHIPID_F76xxx,        "rom", 0x00200000, 0},          // flash on the ITCM interface
    {STM32_CHIPID_F76xxx,        "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals

    {STM32_CHIPID_F72xxx,        "ram", 0x00000000, 0x4000},     // ITCM RAM (16 KiB)
    {STM32_CHIPID_F72xxx,        "rom", 0x00200000, 0},          // flash on the ITCM interface
    {STM32_CHIPID_F72xxx,        "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals

    {STM32_CHIPID_G4_CAT2,       "rom", 0x1fff7800, 0x30},       // option bytes
    {STM32_CHIPID_G4_CAT3,       "rom", 0x1fff7800, 0x30},       // option bytes
    {STM32_CHIPID_G4_CAT3,       "rom", 0x1ffff800, 0x30},       // option bytes of bank 2
    {STM32_CHIPID_G4_CAT4,       "rom", 0x1fff7800, 0x30},       // option bytes

    {STM32_CHIPID_H74xxx,        "ram", 0x00000000, 0x10000},    // ITCM RAM (64 KiB)
    {STM32_CHIPID_H74xxx,        "ram", 0x10000000, 0x48000},    // RAM D2 on the AXI bus (288 KiB)
    {STM32_CHIPID_H74xxx,        "ram", 0x24000000, 0x80000},    // RAM D1 (512 KiB)
    {STM32_CHIPID_H74xxx,        "ram", 0x30000000, 0x48000},    // RAM D2 (288 KiB)
    {STM32_CHIPID_H74xxx,        "ram", 0x38000000, 0x10000},    // RAM D3 (64 KiB)
    {STM32_CHIPID_H74xxx,        "ram", 0x38800000, 0x1000},     // backup RAM (4 KiB)

    {STM32_CHIPID_H7Ax,          "ram", 0x00000000, 0x10000},    // ITCM RAM (64 KiB)
    {STM32_CHIPID_H7Ax,          "ram", 0x24000000, 0x100000},   // AXI SRAM1 to SRAM3 (256 + 384 + 384 KiB)
    {STM32_CHIPID_H7Ax,          "ram", 0x30000000, 0x20000},    // AHB SRAM1 and SRAM2 (2 x 64 KiB)
    {STM32_CHIPID_H7Ax,          "ram", 0x38000000, 0x8000},     // SRD SRAM (32 KiB)
    {STM32_CHIPID_H7Ax,          "ram", 0x38800000, 0x1000},     // backup RAM (4 KiB)

    {STM32_CHIPID_H72x,          "ram", 0x00000000, 0x40000},    // ITCM RAM (64 KiB) + RAM shared with D1 (192 KiB)
    {STM32_CHIPID_H72x,          "ram", 0x24000000, 0x50000},    // RAM D1 (128 KiB) + RAM shared with the ITCM
    {STM32_CHIPID_H72x,          "ram", 0x30000000, 0x8000},     // RAM D2 (32 KiB)
    {STM32_CHIPID_H72x,          "ram", 0x38000000, 0x4000},     // RAM D3 (16 KiB)
    {STM32_CHIPID_H72x,          "ram", 0x38800000, 0x1000},     // backup RAM (4 KiB)
    {STM32_CHIPID_H72x,          "ram", 0x60000000, 0x3fffffff}, // external memory
    {STM32_CHIPID_H72x,          "ram", 0xc0000000, 0x1fffffff}, // external devices

    {STM32_CHIPID_L4,            "ram", 0x10000000, 0x8000},     // SRAM2 (32 KiB)
    {STM32_CHIPID_L4,            "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_L4,            "rom", 0x1fff7800, 0x10},       // option bytes
    {STM32_CHIPID_L4,            "rom", 0x1ffff800, 0x10},       // option bytes of bank 2

    {STM32_CHIPID_L43x_L44x,     "ram", 0x10000000, 0x4000},     // SRAM2 (16 KiB)
    {STM32_CHIPID_L43x_L44x,     "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_L43x_L44x,     "rom", 0x1fff7800, 0x10},       // option bytes

    {STM32_CHIPID_L45x_L46x,     "ram", 0x10000000, 0x8000},     // SRAM2 (32 KiB)
    {STM32_CHIPID_L45x_L46x,     "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_L45x_L46x,     "rom", 0x1fff7800, 0x10},       // option bytes

    {STM32_CHIPID_L496x_L4A6x,   "ram", 0x10000000, 0x10000},    // SRAM2 (64 KiB)
    {STM32_CHIPID_L496x_L4A6x,   "ram", 0x60000000, 0x7fffffff}, // AHB3 peripherals
    {STM32_CHIPID_L496x_L4A6x,   "rom", 0x1fff7800, 0x10},       // option bytes
    {STM32_CHIPID_L496x_L4A6x,   "rom", 0x1ffff800, 0x10},       // option bytes of bank 2

    // not checked against the reference manuals yet: the entry of the former generic map
    {STM32_CHIPID_U031xx,        "rom", 0x1ffff800, 0x10},
    {STM32_CHIPID_U073xx_U083xx, "rom", 0x1ffff800, 0x10},
};

#endif // MEMORY_MAP_H
