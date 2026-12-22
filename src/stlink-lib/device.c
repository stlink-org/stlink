/**
  ******************************************************************************
  * @file             device.c
  * @brief            Target identification, device parameters and connection
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stm32_register.h>

#include "calculate.h"
#include "chipid.h"
#include "helper.h"
#include "logging.h"
#include "read_write.h"
#include "stlink_error_internal.h"
#include "target_internal.h"


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Read the id of the debug port into stlink_t::core_id.
  * @param  sl Pointer to the stlink context
  * @retval Result of stlink_backend_t::core_id: 0 on success, -1 on error
  *         (logged)
  * @note   After a successful read with a verbosity above 2 the data of the
  *         transfer is logged (stlink_print_data()).
  */
int32_t stlink_core_id(stlink_t *sl) {
    int32_t ret;

    DLOG("*** stlink_core_id ***\n");
    ret = sl->backend->core_id(sl);

    if(ret == -1) {
        ELOG("Failed to read core_id\n");
        return (ret);
    }

    if(sl->verbose > 2) {
        stlink_print_data(sl);
    }

    DLOG("core_id = 0x%08x\n", sl->core_id);
    return (ret);
}

/**
  * @brief  Value of an erased flash byte of the target.
  * @param  sl Pointer to the stlink context
  * @retval 0x00 for STM32_FLASH_TYPE_L0_L1 (STM32L0/L1), 0xff for all other
  *         flash types
  */
uint8_t stlink_get_erased_pattern(stlink_t *sl) {
    if(sl->flash_type == STM32_FLASH_TYPE_L0_L1) {
        return (0x00);
    } else {
        return (0xff);
    }
}

/**
  * @brief  Read and decode the CPUID register of the Cortex-M core.
  * @param  sl    Pointer to the stlink context
  * @param  cpuid Receives the decoded register; all fields 0 if it cannot be
  *               read
  * @retval 0 on success, -1 if the register could not be read
  * @note   Decoded after the CPUID register description of the Cortex-M
  *         technical reference manual.
  */
int32_t stlink_cpu_id(stlink_t *sl, cortex_m3_cpuid_t *cpuid) {
    uint32_t raw;

    if(stlink_read_debug32(sl, STM32_REG_CM3_CPUID, &raw)) {
        cpuid->implementer_id = 0;
        cpuid->variant = 0;
        cpuid->part = 0;
        cpuid->revision = 0;
        return (-1);
    }

    cpuid->implementer_id = (raw >> 24) & 0x7f;
    cpuid->variant = (raw >> 20) & 0xf;
    cpuid->part = (raw >> 4) & 0xfff;
    cpuid->revision = raw & 0xf;
    return (0);
}

/**
  * @brief  Size of the flash page or sector containing an address.
  * @param  sl        Pointer to the stlink context
  * @param  flashaddr Address in flash
  * @retval stlink_t::flash_pgsz, updated for devices with sectors of different
  *         size
  * @note   For STM32F2, F4 and F7 (chip ids listed in the code) the size of the
  *         sector at @p flashaddr is calculated and stored in
  *         stlink_t::flash_pgsz. With two banks (CHIP_F_HAS_DUAL_BANK) the
  *         sectors of bank 2 are numbered from 12 and have the sizes of the
  *         sectors of bank 1. For all other devices flash_pgsz is returned
  *         unchanged.
  */
uint32_t stlink_calculate_pagesize(stlink_t *sl, uint32_t flashaddr) {

    if((sl->chip_id == STM32_CHIPID_F2) ||
        (sl->chip_id == STM32_CHIPID_F4) ||
        (sl->chip_id == STM32_CHIPID_F4_DE) ||
        (sl->chip_id == STM32_CHIPID_F4_LP) ||
        (sl->chip_id == STM32_CHIPID_F4_HD) ||
        (sl->chip_id == STM32_CHIPID_F411xx) ||
        (sl->chip_id == STM32_CHIPID_F446) ||
        (sl->chip_id == STM32_CHIPID_F4_DSI) ||
        (sl->chip_id == STM32_CHIPID_F72xxx) ||
        (sl->chip_id == STM32_CHIPID_F412) ||
        (sl->chip_id == STM32_CHIPID_F410) ||
        (sl->chip_id == STM32_CHIPID_F413)) {
        uint32_t sector = calculate_F4_device_sectornum(sl, flashaddr);

        // with two banks the sectors of bank 2 are numbered from 12
        if((sl->chip_flags & CHIP_F_HAS_DUAL_BANK) && sector >= 12) {
            sector -= 12;
        }

        if(sector < 4) {
            sl->flash_pgsz = 0x4000;
        } else if(sector < 5) {
            sl->flash_pgsz = 0x10000;
        } else {
            sl->flash_pgsz = 0x20000;
        }
    } else if(sl->chip_id == STM32_CHIPID_F7 ||
               sl->chip_id == STM32_CHIPID_F76xxx) {
        uint32_t sector = calculate_F7_device_sectornum(sl, flashaddr);

        if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK) {
            // F76x/F77x in dual-bank mode: each bank holds sectors of 16, 64 and 128 KB
            if(sector >= 12) {
                sector -= 12;
            }

            if(sector < 4) {
                sl->flash_pgsz = 0x4000;
            } else if(sector < 5) {
                sl->flash_pgsz = 0x10000;
            } else {
                sl->flash_pgsz = 0x20000;
            }
        } else if(sector < 4) {
            sl->flash_pgsz = 0x8000;
        } else if(sector < 5) {
            sl->flash_pgsz = 0x20000;
        } else {
            sl->flash_pgsz = 0x40000;
        }
    }

    return (sl->flash_pgsz);
}

/**
  * @brief  Read the chip id (DBGMCU_IDCODE) of the target.
  * @param  sl      Pointer to the stlink context
  * @param  chip_id Receives the 12 bit device id; 0 on most errors (unchanged
  *                 if the CPUID cannot be read)
  * @retval 0 on success, non-zero on error
  * @note   Called by stlink_load_device_params(), do not call it directly.
  *         On Cortex-M33 targets the STM32H5 is told apart from L5/U3/U5 by
  *         its DBGMCU_IDCODE at 0x44024000, as the read of the L5 address
  *         0xE0044000 gives 0 on the H5. The H5 is accessed through access
  *         port 1, where stlink_read_debug32() goes through the memory path
  *         of the USB backend. That path reports a failed access on the
  *         target instead of returning undefined data, so on access port 1 a
  *         failed read of 0xE0044000 selects 0x44024000 as well. On access
  *         port 0 only a read of 0 selects it, so L5/U3/U5 and the other
  *         families are not affected.
  * @note   A failed read keeps the category recorded by the backend. A CPUID
  *         that was read but is not one of an ARM core, and a chip id that
  *         was read as 0, are recorded as STLINK_ERR_TARGET (see
  *         stlink_last_error()): the target did not identify itself, e.g.
  *         because the access port shows no core or the core is in a state
  *         that does not allow debug access.
  */
int32_t stlink_chip_id(stlink_t *sl, uint32_t *chip_id) {
    int32_t ret;
    cortex_m3_cpuid_t cpu_id;

    // Read the CPU ID to determine where to read the core id
    if(stlink_cpu_id(sl, &cpu_id)) {
        ELOG("Can not connect to target. Please use \'connect under reset\' and try again\n");
        return -1;
    }

    if(cpu_id.implementer_id != STM32_REG_CMx_CPUID_IMPL_ARM) {
        ELOG("Can not connect to target. Please use \'connect under reset\' and try again\n");
        stlink_set_error(sl, STLINK_ERR_TARGET);
        return -1;
    }

    /*
     * the chip_id register in the reference manual have
     * DBGMCU_IDCODE / DBG_IDCODE name
     */

    if((sl->core_id == STM32_CORE_ID_M7F_M33_SWD || sl->core_id == STM32_CORE_ID_M7F_M33_JTAG) &&
        cpu_id.part == STM32_REG_CMx_CPUID_PARTNO_CM7) {
        // STM32H7 chipid in 0x5c001000 (RM0433 pg3189)
        ret = stlink_read_debug32(sl, 0x5c001000, chip_id);
    } else if(cpu_id.part == STM32_REG_CMx_CPUID_PARTNO_CM0 ||
               cpu_id.part == STM32_REG_CMx_CPUID_PARTNO_CM0P) {
        // STM32F0 (RM0091, pg914; RM0360, pg713)
        // STM32L0 (RM0377, pg813; RM0367, pg915; RM0376, pg917)
        // STM32G0 (RM0444, pg1367)
        ret = stlink_read_debug32(sl, 0x40015800, chip_id);

        if (*chip_id == 0) {
            // these devices don't have a DBG_IDCODE register
            // we follow STM32CubeProg and use PART_NUMBER from JTAG_ID instead
            // STM32WB05 (RM0491, pg115)
            // STM32WB06/WB07 (RM0530, pg105)
            // STM32WB09 (RM0505, pg167)
            // STM32WL3x (RM0511, pg176)
            ret = stlink_read_debug32(sl, STM32WB0_JTAG_ID, chip_id);
            *chip_id = (*chip_id) >> STM32WB0_JTAG_PART_NR;
        }
    } else if(cpu_id.part == STM32_REG_CMx_CPUID_PARTNO_CM33) {
        // STM32L5 (RM0438, pg2157)
        // STM32U3 (RM0487, pg2848)
        // STM52U5 (RM0456, pg3616)
        ret = stlink_read_debug32(sl, 0xE0044000, chip_id);
        if ((!ret && !(*chip_id)) || (ret && sl->ap != 0)) {
            // STM32H5 reports 0 at the L5 DBGMCU address, or a failed access on
            // access port 1; its DBGMCU_IDCODE is at 0x44024000 (RM0481, DEV_ID 0x484).
            ret = stlink_read_debug32(sl, 0x44024000, chip_id);
        }
    } else { /* СM3, СM4, CM7 */
        // default chipid address

        // STM32F1 (RM0008, pg1087; RM0041, pg681)
        // STM32F2 (RM0033, pg1326)
        // STM32F3 (RM0316, pg1095; RM0313, pg874)
        // STM32F7 (RM0385, pg1676; RM0410, pg1912)
        // STM32L1 (RM0038, pg861)
        // STM32L4 (RM0351, pg1840; RM0394, pg1560)
        // STM32G4 (RM0440, pg2086)
        // STM32WB (RM0434, pg1406)
        ret = stlink_read_debug32(sl, 0xE0042000, chip_id);
    }

    if(ret || !(*chip_id)) {
        if(ret == 0) { stlink_set_error(sl, STLINK_ERR_TARGET); } // read as 0
        *chip_id = 0;
        ret = ret?ret:-1;
        ELOG("Could not find chip id!\n");
    } else {
        *chip_id = (*chip_id) & 0xfff;

        // Fix chip_id for F4 rev A errata, read CPU ID, as CoreID is the same for
        // F2/F4
        if(*chip_id == 0x411 && cpu_id.part == STM32_REG_CMx_CPUID_PARTNO_CM4) {
            *chip_id = 0x413;
        }
    }

    return (ret);
}

/**
  * @brief  Private Helper Function
  *         Tell whether a Cortex CPU is reachable through the selected access
  *         port (AP).
  * @param  sl Pointer to the stlink context
  * @retval true if the CPUID register could be read and shows the ARM
  *         implementer code, false otherwise
  * @note   This is a liveness probe, NOT chip identification: we are not
  *         decoding the CPUID value to recognise a particular part. We read
  *         CPUID (0xE000ED00) *through the selected MEM-AP* and check only that
  *         it looks like a valid ARM core. Reading the wrong AP does not fail
  *         cleanly -- the MEM-AP read returns garbage (e.g. 0x00000018 on
  *         STM32H5/AP0) rather than an error -- so checking the return code
  *         alone is not enough; the ARM implementer field is what tells a real
  *         core apart from a bus fault.
  */
static bool stlink_ap_has_cpu(stlink_t *sl) {
    cortex_m3_cpuid_t cpu_id;
    return (stlink_cpu_id(sl, &cpu_id) == 0 &&
            cpu_id.implementer_id == STM32_REG_CMx_CPUID_IMPL_ARM);
}

/**
  * @brief  Private Helper Function
  *         Determine which access port (AP) exposes the CPU.
  * @param  sl Pointer to the stlink context
  * @retval None
  * @note   Most STM32 targets use the default AP0 and need no INIT_AP, so the
  *         legacy path is preserved exactly: if a valid ARM CPUID is seen we
  *         leave sl->ap = 0 and never emit INIT_AP. Some parts (e.g. STM32H5)
  *         route debug and memory access through AP1; for those the default AP
  *         shows no recognisable core, so we initialise AP1 and re-check.
  *         INIT_AP also sets the AP context used by the debug-register access
  *         path, so this must happen before any CPUID/chip-id read.
  * @note   Without stlink_backend_t::init_ap (legacy SCSI backend) or if the
  *         initialisation of AP1 fails, stlink_t::ap is not changed; if AP1
  *         shows no CPU either, stlink_t::ap is set back to 0.
  */
static void stlink_probe_ap(stlink_t *sl) {
    if (stlink_ap_has_cpu(sl)) {
        return; // CPU visible on the default AP0
    }

    if (sl->backend->init_ap == NULL) {
        return; // backend cannot select an AP (legacy SCSI)
    }

    // Some parts (e.g. STM32H5) expose the CPU only on AP1.
    if (sl->backend->init_ap(sl, 1) == 0) {
        sl->ap = 1;
        if (stlink_ap_has_cpu(sl)) {
            ILOG("CPU found on access port 1 (AP1)\n");
            return;
        }
        sl->ap = 0; // no CPU on AP1 either; restore default for the error path
    }
}

/**
  * @brief  Read and decode the device parameters, as dynamically as possible.
  * @param  sl Pointer to the stlink context
  * @retval 0 on success, also for a chip with unknown flash type or a flash
  *         page size of 0 in its description (then stlink_t::flash_size is 0
  *         and stlink_t::flash_type is not set), -1 if the chip id could not be
  *         read or is not in the chip database
  * @note   Reads the core id, selects the access port of the CPU
  *         (stlink_probe_ap()), reads the chip id, takes the parameters from
  *         the chip database and reads the flash size from the target. Flash
  *         size, SRAM size, page size and the dual bank flag are then corrected
  *         for individual chips from size registers and option bytes.
  * @note   A chip description without a flash page size is treated like an
  *         unknown flash type: the loops over the flash pages never ended and
  *         the page numbers were divided by 0.
  * @note   On access port 1 (e.g. STM32H5) a flash size of 0 or above 8 MiB is
  *         taken as unreadable: the core is reset and halted at the reset
  *         vector; if that succeeds, the size is read again and DEMCR is set
  *         to TRCENA only, which disarms the vector catch of the reset.
  * @note   A chip id that is not in the chip database is recorded as
  *         STLINK_ERR_UNSUPPORTED, a failed read by the backend (see
  *         stlink_last_error()).
  */
int32_t stlink_load_device_params(stlink_t *sl) {
    // This seems to normally work so is unnecessary info for a normal user.
    // Demoted to debug. -- REW
    DLOG("Loading device parameters....\n");
    const struct stlink_chipid_params *params = NULL;
    stlink_core_id(sl);
    uint32_t flash_size = 0;

    stlink_probe_ap(sl);

    if(stlink_chip_id(sl, &sl->chip_id)) {
        return (-1);
    }

    params = stlink_chipid_get_params(sl->chip_id);

    if(params == NULL) {
        WLOG("unknown chip id! %#x\n", sl->chip_id);
        stlink_set_error(sl, STLINK_ERR_UNSUPPORTED);
        return (-1);
    }

    if(params->flash_type == STM32_FLASH_TYPE_UNKNOWN) {
        WLOG("Invalid flash type, please check device declaration\n");
        sl->flash_size = 0;
        return (0);
    }

    // the flash functions step through the flash page by page and divide by the page size
    if(params->flash_pagesize == 0) {
        WLOG("Invalid flash page size 0, please check device declaration\n");
        sl->flash_size = 0;
        return (0);
    }

    // These are fixed...
    sl->flash_base = STM32_FLASH_BASE;
    sl->sram_base = STM32_SRAM_BASE;

    // A flash size register that cannot be read counts as 0: the flash size is unknown then (see
    // the rules for 0 below), and the other parameters of the device are set nevertheless.
    if(stlink_read_debug32(sl, (params->flash_size_reg) & ~3, &flash_size)) {
        WLOG("Failed to read the flash size register at %#010x\n", params->flash_size_reg);
        flash_size = 0;
    }

    // On AP1 targets (e.g. STM32H5) the flash-size register lives in the
    // system-flash info region. Running firmware can leave that region
    // unreadable, in which case the read returns a bogus value. Only then do we
    // fall back to halting the core at its reset vector -- which restores access
    // -- and read again; a cooperative or absent firmware is left running
    // undisturbed (so --hot-plug stays non-intrusive). The halt arms
    // DEMCR.VC_CORERESET, which lives in the debug power domain and survives
    // NRST, so disarm it afterwards to keep the board's reset button working.
    if(sl->ap != 0) {
        uint32_t size_kb = (params->flash_size_reg & 2) ? (flash_size >> 16) : flash_size;
        size_kb &= 0xffff;
        if(size_kb == 0 || size_kb > 0x2000 /* > 8 MiB */) {
            WLOG("Bogus flash size (0x%08x) on AP%d, retrying after reset-halt\n",
                 flash_size, sl->ap);
            if(!stlink_soft_reset(sl, 1 /* halt on reset */)) {
                if(stlink_read_debug32(sl, (params->flash_size_reg) & ~3, &flash_size)) {
                    flash_size = 0;
                }

                stlink_write_debug32(sl, STM32_REG_CM3_DEMCR, STM32_REG_CM3_DEMCR_TRCENA);
            }
        }
    }

    if(params->flash_size_reg & 2) {
        flash_size = flash_size >> 16;
    }

    if(params->flash_type != STM32_FLASH_TYPE_WB0) {
        flash_size = flash_size & 0xffff;
    }

    if((sl->chip_id == STM32_CHIPID_L1_MD ||
         sl->chip_id == STM32_CHIPID_F1_VL_MD_LD ||
         sl->chip_id == STM32_CHIPID_L1_MD_PLUS) &&
        (flash_size == 0)) {
        sl->flash_size = 128 * 1024;
    } else if(sl->chip_id == STM32_CHIPID_L1_CAT2) {
        sl->flash_size = (flash_size & 0xff) * 1024;
    } else if((sl->chip_id & 0xFFF) == STM32_CHIPID_L1_MD_PLUS_HD) {
        // 0 is 384k and 1 is 256k
        if(flash_size == 0) {
            sl->flash_size = 384 * 1024;
        } else {
            sl->flash_size = 256 * 1024;
        }
    } else if(params->flash_type == STM32_FLASH_TYPE_WB0) {
        sl->flash_base = STM32WB0_FLASH_BASE;
        sl->flash_size = ((flash_size & 0x1ffff) + 1) * 4;
        if(sl->chip_id == STM32_CHIPID_WL3x) {
            // RM0511, p211
            switch((flash_size >> STM32_FLASH_WB0_RAM_SIZE) & 0x01) {
            case 0: sl->sram_size = 16*1024; break;
            case 1: sl->sram_size = 32*1024; break;
            }
        } else if(sl->chip_id != STM32_CHIPID_WB05) {
            // WB06/WB07 RM0530, p149
            // WB09      RM0505, p183
            switch((flash_size >> STM32_FLASH_WB0_RAM_SIZE) & 0x03) {
            case 0: // also 32kB
            case 1: sl->sram_size = 32*1024; break;
            case 2: sl->sram_size = 48*1024; break;
            case 3: sl->sram_size = 64*1024; break;
            }
        }
    } else {
        sl->flash_size = flash_size * 1024;
    }

    sl->flash_type = params->flash_type;
    sl->flash_pgsz = params->flash_pagesize;
    // STM32WB0x/WL3x: from the RAM size code above; WB05 has no such code
    if(params->flash_type != STM32_FLASH_TYPE_WB0 || sl->chip_id == STM32_CHIPID_WB05) {
        sl->sram_size = params->sram_size;
    }
    sl->sys_base = params->bootrom_base;
    sl->sys_size = params->bootrom_size;
    sl->option_base = params->option_base;
    sl->option_size = params->option_size;
    sl->chip_flags = params->flags;
    sl->otp_base = params->otp_base;
    sl->otp_size = params->otp_size;

    // medium and low devices have the same chipid. ram size depends on flash
    // size. STM32F100xx datasheet Doc ID 16455 Table 2
    if(sl->chip_id == STM32_CHIPID_F1_VL_MD_LD && sl->flash_size < 64 * 1024) {
        sl->sram_size = 0x1000;
    }

    // F42x/F43x/F469/F479 split the flash into two banks: always with 2 MB,
    // with 1 MB only while the DB1M option bit is set
    if(sl->chip_id == STM32_CHIPID_F4_HD || sl->chip_id == STM32_CHIPID_F4_DSI) {
        uint32_t flash_optcr = 0;

        if(sl->flash_size > 0x100000 ||
            (sl->flash_size == 0x100000 &&
             !stlink_read_debug32(sl, STM32_FLASH_F4_OPTCR, &flash_optcr) &&
             (flash_optcr & (1u << STM32_FLASH_F4_OPTCR_DB1M)))) {
            sl->chip_flags |= CHIP_F_HAS_DUAL_BANK;
        } else {
            sl->chip_flags &= ~CHIP_F_HAS_DUAL_BANK;
        }
    }

    // G47x/G48x in single-bank mode have 4 KB pages; without the option register the page size
    // of the chip description stays
    if(sl->chip_id == STM32_CHIPID_G4_CAT3) {
        uint32_t flash_optr = 0;

        if(!stlink_read_debug32(sl, STM32_FLASH_Gx_OPTR, &flash_optr) &&
            !(flash_optr & (1 << STM32_FLASH_G4_OPTR_DBANK))) {
            sl->flash_pgsz <<= 1;
        }
    }

    // F76x/F77x only split the flash into two banks while the nDBANK option bit is cleared
    if(sl->chip_id == STM32_CHIPID_F76xxx && (sl->chip_flags & CHIP_F_HAS_DUAL_BANK)) {
        uint32_t flash_optcr;

        if(stlink_read_debug32(sl, STM32_FLASH_F7_OPTCR, &flash_optcr) ||
            (flash_optcr & (1u << STM32_FLASH_F7_OPTCR_NDBANK))) {
            sl->chip_flags &= ~CHIP_F_HAS_DUAL_BANK;
        }
    }

    // L4+ in single-bank mode reads the flash 128 bits wide and has 8 KB pages; without the
    // option register the page size of the chip description stays
    if(sl->chip_id == STM32_CHIPID_L4Rx || sl->chip_id == STM32_CHIPID_L4PX) {
        bool dual_bank;

        if(calculate_L4_dualbank(sl, &dual_bank) == 0 && !dual_bank) {
            sl->flash_pgsz <<= 1;
        }
    }

    // L5 in dual-bank mode has 2 KB pages: DBANK (bit 22) with 512 KB, DB256K (bit 21) with
    // 256 KB of flash (RM0438); without the option register the page size of the chip
    // description stays
    if(sl->chip_id == STM32_CHIPID_L5x2xx) {
        uint32_t flash_optr = 0;

        if(!stlink_read_debug32(sl, STM32_FLASH_L5_U3_U5_OPTR, &flash_optr) &&
            ((sl->flash_size == 512*1024 && (flash_optr & (1 << 22)) != 0) ||
             (sl->flash_size == 256*1024 && (flash_optr & (1 << 21)) != 0))) {
            sl->flash_pgsz = 0x800;
        }
    }

    // H7 devices with small flash have one bank: 128 KB on H750 (one 128 KB sector)
    // and on H7B0 (sixteen 8 KB sectors), so the flash size decides, not the sector count
    if(sl->chip_flags & CHIP_F_HAS_DUAL_BANK &&
        sl->flash_type == STM32_FLASH_TYPE_H7) {
        if(sl->flash_size <= 0x20000) {
            sl->chip_flags &= ~CHIP_F_HAS_DUAL_BANK;
        }
    }

    ILOG("%s: %u KiB SRAM, %u KiB flash in at least %u %s pages.\n",
        params->dev_type, (sl->sram_size / 1024), (sl->flash_size / 1024),
        (sl->flash_pgsz < 1024) ? sl->flash_pgsz : (sl->flash_pgsz / 1024),
        (sl->flash_pgsz < 1024) ? "byte" : "KiB");

    return (0);
}

/**
  * @brief  Connect to the target and identify it.
  * @param  sl      Pointer to the stlink context
  * @param  connect CONNECT_HOT_PLUG, CONNECT_NORMAL or CONNECT_UNDER_RESET
  * @retval 0 on success, -1 if NRST could not be released (CONNECT_UNDER_RESET),
  *         SWD mode could not be entered or the target could not be identified
  * @note   The 10 ms window in which the core is halted after NRST is released
  *         (CONNECT_UNDER_RESET) is measured as elapsed time: a precomputed
  *         deadline failed when time_ms() wrapped around in between.
  * @note   NRST is handled as in stlink_reset(): it is only driven with
  *         STLINK_F_HAS_NRST (the ST-LINK/V1 has no NRST control, stlink_hw.c);
  *         if it cannot be driven low, a warning is logged and the sequence
  *         goes on (the soft reset at its end still halts the core); if it
  *         cannot be released, the target may be held in reset and the
  *         connect fails with the category recorded by the failed command (see
  *         stlink_last_error()).
  */
int32_t stlink_target_connect(stlink_t *sl, enum connect_type connect) {
    if(connect == CONNECT_UNDER_RESET) {
        stlink_enter_swd_mode(sl);

        // Select the access port before the halt/reset sequence below. On targets
        // whose CPU is on a non-default AP (e.g. STM32H5 on AP1) every debug access
        // here would otherwise run on AP0 and silently fail -- the core would not
        // actually halt, the S_RESET_ST check would misreport "NRST not connected",
        // and the soft reset would error on AIRCR.
        stlink_probe_ap(sl);

        bool has_nrst = (sl->version.flags & STLINK_F_HAS_NRST) != 0;

        if(has_nrst && stlink_jtag_reset(sl, STLINK_DEBUG_APIV2_DRIVE_NRST_LOW)) {
            WLOG("Connect under reset: failed to drive NRST low\n");
        }

        // try to halt the core before reset
        // this is useful if the NRST pin is not connected
        sl->backend->force_debug(sl);

        // minimum reset pulse duration of 20 us (RM0008, 8.1.2 Power reset)
        usleep(20);

        if(has_nrst && stlink_jtag_reset(sl, STLINK_DEBUG_APIV2_DRIVE_NRST_HIGH)) {
            ELOG("Connect under reset failed: NRST could not be released\n");
            return (-1);
        }

        // try to halt the core after reset
        uint32_t start = time_ms();
        while ((uint32_t)(time_ms() - start) < 10) {
            sl->backend->force_debug(sl);
            usleep(100);
        }

        // check NRST connection
        uint32_t dhcsr = 0;
        stlink_read_debug32(sl, STM32_REG_DHCSR, &dhcsr);
        if((dhcsr & STM32_REG_DHCSR_S_RESET_ST) == 0) {
            WLOG("NRST is not connected\n");
        }

        // addition soft reset for halt before the first instruction
        stlink_soft_reset(sl, 1 /* halt on reset */);
    }

    if(stlink_current_mode(sl) != STLINK_DEV_DEBUG_MODE &&
          stlink_enter_swd_mode(sl)) {
        ELOG("Failed to enter SWD mode\n");
        return -1;
    }

    if(connect == CONNECT_NORMAL) {
        stlink_reset(sl, RESET_AUTO);
    }

    return stlink_load_device_params(sl);
}
