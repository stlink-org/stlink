/**
  ******************************************************************************
  * @file             target_info.c
  * @brief            Accessor functions for the target description of a device handle
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Read the description of the identified target and the ST-LINK from a
 * stlink_t handle, and set the options of a handle an application may change,
 * without accessing the fields of stlink_t. Every function accepts NULL.
 */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <stlink.h>


/* === Private Defines === */


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
 * @brief  Chip id of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::chip_id; 0 if @p sl is NULL
 */
uint32_t stlink_get_chip_id(const stlink_t *sl) {
    return (sl != NULL ? sl->chip_id : 0);
}

/**
 * @brief  Id of the debug port (CPUTAPID) of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::core_id; 0 if @p sl is NULL
 */
uint32_t stlink_get_core_id(const stlink_t *sl) {
    return (sl != NULL ? sl->core_id : 0);
}

/**
 * @brief  Flash type of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::flash_type; STM32_FLASH_TYPE_UNKNOWN if @p sl is NULL
 */
enum stm32_flash_type stlink_get_flash_type(const stlink_t *sl) {
    return (sl != NULL ? sl->flash_type : STM32_FLASH_TYPE_UNKNOWN);
}

/**
 * @brief  Start address of the flash of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::flash_base; 0 if @p sl is NULL
 */
stm32_addr_t stlink_get_flash_base(const stlink_t *sl) {
    return (sl != NULL ? sl->flash_base : 0);
}

/**
 * @brief  Size of the flash of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::flash_size in bytes; 0 if @p sl is NULL
 */
uint32_t stlink_get_flash_size(const stlink_t *sl) {
    return (sl != NULL ? sl->flash_size : 0);
}

/**
 * @brief  Flash page size of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::flash_pgsz in bytes; 0 if @p sl is NULL
 */
uint32_t stlink_get_flash_pagesize(const stlink_t *sl) {
    return (sl != NULL ? sl->flash_pgsz : 0);
}

/**
 * @brief  Start address of the SRAM of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::sram_base; 0 if @p sl is NULL
 */
stm32_addr_t stlink_get_sram_base(const stlink_t *sl) {
    return (sl != NULL ? sl->sram_base : 0);
}

/**
 * @brief  Size of the SRAM of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::sram_size in bytes; 0 if @p sl is NULL
 */
uint32_t stlink_get_sram_size(const stlink_t *sl) {
    return (sl != NULL ? sl->sram_size : 0);
}

/**
 * @brief  Start address of the system memory (bootloader ROM) of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::sys_base; 0 if @p sl is NULL
 */
stm32_addr_t stlink_get_system_memory_base(const stlink_t *sl) {
    return (sl != NULL ? sl->sys_base : 0);
}

/**
 * @brief  Size of the system memory (bootloader ROM) of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::sys_size in bytes; 0 if @p sl is NULL
 */
uint32_t stlink_get_system_memory_size(const stlink_t *sl) {
    return (sl != NULL ? sl->sys_size : 0);
}

/**
 * @brief  Address of the option bytes of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::option_base; 0 if @p sl is NULL
 */
stm32_addr_t stlink_get_option_base(const stlink_t *sl) {
    return (sl != NULL ? sl->option_base : 0);
}

/**
 * @brief  Size of the option bytes of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::option_size in bytes; 0 if @p sl is NULL
 */
uint32_t stlink_get_option_size(const stlink_t *sl) {
    return (sl != NULL ? sl->option_size : 0);
}

/**
 * @brief  Start address of the OTP area of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::otp_base; 0 if @p sl is NULL
 */
stm32_addr_t stlink_get_otp_base(const stlink_t *sl) {
    return (sl != NULL ? sl->otp_base : 0);
}

/**
 * @brief  Size of the OTP area of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::otp_size in bytes; 0 if @p sl is NULL
 */
uint32_t stlink_get_otp_size(const stlink_t *sl) {
    return (sl != NULL ? sl->otp_size : 0);
}

/**
 * @brief  Additional features of the target.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::chip_flags (CHIP_F_* bits); 0 if @p sl is NULL
 */
uint32_t stlink_get_chip_flags(const stlink_t *sl) {
    return (sl != NULL ? sl->chip_flags : 0);
}

/**
 * @brief  Serial number of the ST-LINK.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::serial, valid until stlink_close(); an empty string
 *         constant if @p sl is NULL
 * @note   An empty string instead of NULL, so that the result can be printed
 *         without a check, as the tools do with stlink_t::serial today.
 */
const char *stlink_get_serial(const stlink_t *sl) {
    return (sl != NULL ? sl->serial : "");
}

/**
 * @brief  Maximum SWO trace frequency of the ST-LINK.
 * @param  sl device handle, may be NULL
 * @retval stlink_t::max_trace_freq in Hz; 0 if @p sl is NULL
 */
uint32_t stlink_get_max_trace_frequency(const stlink_t *sl) {
    return (sl != NULL ? sl->max_trace_freq : 0);
}

/**
 * @brief  State of the core, as last read by stlink_status().
 * @param  sl device handle, may be NULL
 * @retval stlink_t::core_stat; TARGET_UNKNOWN if @p sl is NULL
 */
enum target_state stlink_get_core_state(const stlink_t *sl) {
    return (sl != NULL ? sl->core_stat : TARGET_UNKNOWN);
}

/**
 * @brief  Copy the version and features of the ST-LINK.
 * @param  sl      device handle, may be NULL
 * @param  version receives a copy of stlink_t::version; all fields 0 if @p sl
 *                 is NULL; may be NULL
 * @retval 0 on success, -1 if @p sl or @p version is NULL
 * @note   A copy instead of a pointer into the handle, so that the result
 *         does not depend on the layout of stlink_t.
 */
int32_t stlink_get_version(const stlink_t *sl, stlink_version_t *version) {
    if(version == NULL) {
        return (-1);
    }

    if(sl == NULL) {
        memset(version, 0, sizeof(*version));
        return (-1);
    }

    *version = sl->version;
    return (0);
}

/**
 * @brief  Set the verbosity of the debug output of a device.
 * @param  sl      device handle, may be NULL
 * @param  verbose new value of stlink_t::verbose
 * @retval 0 on success, -1 if @p sl is NULL
 */
int32_t stlink_set_verbose(stlink_t *sl, int32_t verbose) {
    if(sl == NULL) {
        return (-1);
    }

    sl->verbose = verbose;
    return (0);
}

/**
 * @brief  Skip trailing erased bytes when writing the flash, or write them.
 * @param  sl     device handle, may be NULL
 * @param  enable true to skip them (st-flash --opt), false to write all bytes
 * @retval 0 on success, -1 if @p sl is NULL
 */
int32_t stlink_set_skip_erased_tail(stlink_t *sl, bool enable) {
    if(sl == NULL) {
        return (-1);
    }

    sl->opt = enable ? 1 : 0;
    return (0);
}

/**
 * @brief  Override the flash size of the target.
 * @param  sl         device handle, may be NULL
 * @param  flash_size new value of stlink_t::flash_size in bytes
 * @retval 0 on success, -1 if @p sl is NULL, @p flash_size is 0 or the flash
 *         would end beyond 0xffffffff at one of its base addresses;
 *         stlink_t::flash_size is unchanged then
 * @note   0 is rejected because it marks a target whose flash is unknown (see
 *         stlink_load_device_params()). The library calculates the end of the
 *         flash in 32 bit (flash_base + flash_size, e.g. in
 *         stlink_check_address_range_validity() and stlink_flashloader_write()),
 *         so a larger size would make these range checks wrap around.
 * @note   Every base address the library uses for the flash of the target is
 *         checked: stlink_t::flash_base and, on STM32L5/U3/U5, the secure alias
 *         STM32_FLASH_SECURE_BASE, which stlink_flash_secure_enable() sets as
 *         flash base and stlink_is_secure_flash_addr() adds the size to. Only
 *         the current base was checked, so st-flash --flash=0xF4000000 was
 *         accepted and the end of the secure alias wrapped around to 0.
 */
int32_t stlink_set_flash_size(stlink_t *sl, uint32_t flash_size) {
    uint64_t base;

    if(sl == NULL || flash_size == 0) {
        return (-1);
    }

    base = sl->flash_base;

    if((sl->flash_type == STM32_FLASH_TYPE_L5 || sl->flash_type == STM32_FLASH_TYPE_U3 ||
        sl->flash_type == STM32_FLASH_TYPE_U5) && STM32_FLASH_SECURE_BASE > base) {
        base = STM32_FLASH_SECURE_BASE;
    }

    if(base + flash_size > UINT32_MAX) {
        return (-1);
    }

    sl->flash_size = flash_size;
    return (0);
}

/**
 * @brief  Set the flash page size of the target.
 * @param  sl       device handle, may be NULL
 * @param  pagesize new value of stlink_t::flash_pgsz in bytes
 * @retval 0 on success, -1 if @p sl is NULL, @p pagesize is 0 or
 *         stlink_t::flash_base + @p pagesize exceeds 0xffffffff;
 *         stlink_t::flash_pgsz is unchanged then
 * @note   The library divides by the page size (e.g. calculate_L4_page(),
 *         calculate_H7_sectornum(), the page number of the flash erase), so 0
 *         is rejected. It also adds it to addresses and offsets in 32 bit (e.g.
 *         the page loop of stlink_flashloader_write()); a page that does not
 *         fit into the 32 bit address space from stlink_t::flash_base would
 *         make that arithmetic wrap around. Same limit as stlink_set_flash_size().
 */
int32_t stlink_set_flash_pagesize(stlink_t *sl, uint32_t pagesize) {
    if(sl == NULL || pagesize == 0 ||
        (uint64_t) sl->flash_base + pagesize > UINT32_MAX) {
        return (-1);
    }

    sl->flash_pgsz = pagesize;
    return (0);
}
