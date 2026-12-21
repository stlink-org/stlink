/**
  ******************************************************************************
  * @file             compat.c
  * @brief            Tests of the source compatibility with v1.9.0
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Register macros installed with v1.9.0 and renamed or removed since are kept
 * as deprecated names. This test uses all of them, compares them with their
 * v1.9.0 values and reads chip description files with the flash type "L5_U5"
 * of v1.9.0, without any hardware.
 */


/* === Private Includes === */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <stlink.h>
#include <chipid.h>
#include <logging.h>
#include <stm32.h>
#include <stm32_flash.h>
#include <stm32_register.h>


/* === Private Defines === */

#define CHECK(cond)                                                         \
    do {                                                                    \
        if(!(cond)) {                                                       \
            fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond);       \
            failures++;                                                     \
        }                                                                   \
    } while (0)

#define CHIPS_DIR "test-compat-chips"

// name, value and expected value of a macro
#define MACRO(name, expected) { #name, (uint64_t) (name), (expected) }


/* === Private Structures === */

struct macro_value {
    const char *name;
    uint64_t value;
    uint64_t expected;
};

struct chip_file {
    const char *name;     // file name in CHIPS_DIR
    const char *content;  // content of the file
};

struct log_count {
    int32_t warnings;     // warnings about the flash type L5_U5
    int32_t errors;       // errors about the flash type L5_U5
};


/* === Variables === */

static int32_t failures = 0;

/* The deprecated macros of v1.9.0 with their v1.9.0 values, except where the
 * v1.9.0 value was wrong and the macro follows the corrected successor. */
static const struct macro_value macros[] = {
    // stm32.h
    MACRO(STM32H7_DBGMCU_APB1HFZ, 0x5c001054),
    MACRO(STM32H7_DBGMCU_APB1HFZ_IWDG_STOP, 18),

    // stm32_register.h
    MACRO(STM32_REG_DBGMCU_CR_L5_U5, 0xe0044004),
    MACRO(STM32_REG_DBGMCU_CR_TRACE_IOEN_L5_U5, 0x10),
    MACRO(STM32_REG_DBGMCU_CR_TRACE_CLKEN_L5_U5, 0x20),

    // stm32_flash.h
    MACRO(STM32_FLASH_Gx_SR_ERROR_MASK, 0x83fa),  // v1.9.0: 0x3fa, without OPTVERR
    MACRO(STM32_FLASH_Lx_REGS_ADDR, 0x40023c00),
    MACRO(STM32_FLASH_Lx_ACR, 0x40023c00),
    MACRO(STM32_FLASH_Lx_PECR, 0x40023c04),
    MACRO(STM32_FLASH_Lx_PDKEYR, 0x40023c08),
    MACRO(STM32_FLASH_Lx_PEKEYR, 0x40023c0c),
    MACRO(STM32_FLASH_Lx_PRGKEYR, 0x40023c10),
    MACRO(STM32_FLASH_Lx_OPTKEYR, 0x40023c14),
    MACRO(STM32_FLASH_Lx_SR, 0x40023c18),
    MACRO(STM32_FLASH_Lx_OBR, 0x40023c1c),
    MACRO(STM32_FLASH_Lx_WRPR, 0x40023c20),
    MACRO(STM32_FLASH_L5_REGS_ADDR, 0x40022000),
    MACRO(STM32_FLASH_L5_ACR, 0x40022000),
    MACRO(STM32_FLASH_L5_NSKEYR, 0x40022008),
    MACRO(STM32_FLASH_L5_OPTKEYR, 0x40022010),
    MACRO(STM32_FLASH_L5_NSSR, 0x40022020),
    MACRO(STM32_FLASH_L5_NSCR, 0x40022028),
    MACRO(STM32_FLASH_L5_ECCR, 0x40022030),
    MACRO(STM32_FLASH_L5_OPTR, 0x40022040),
    MACRO(STM32_FLASH_L5_NSCR_NSPG, 0),
    MACRO(STM32_FLASH_L5_NSCR_NSPER, 1),
    MACRO(STM32_FLASH_L5_NSCR_NSMER1, 2),
    MACRO(STM32_FLASH_L5_NSCR_NSPNB, 3),
    MACRO(STM32_FLASH_L5_NSCR_NSBKER, 11),
    MACRO(STM32_FLASH_L5_NSCR_NSMER2, 15),
    MACRO(STM32_FLASH_L5_NSCR_NSSTRT, 16),
    MACRO(STM32_FLASH_L5_NSCR_NSOPTSTRT, 17),
    MACRO(STM32_FLASH_L5_NSCR_NSEOPIE, 24),
    MACRO(STM32_FLASH_L5_NSCR_NSERRIE, 25),
    MACRO(STM32_FLASH_L5_NSCR_OBL_LAUNCH, 27),
    MACRO(STM32_FLASH_L5_NSCR_OPTLOCK, 30),
    MACRO(STM32_FLASH_L5_NSCR_NSLOCK, 31),
    MACRO(STM32_FLASH_L5_NSSR_NSEOP, 0),
    MACRO(STM32_FLASH_L5_NSSR_NSOPERR, 1),
    MACRO(STM32_FLASH_L5_NSSR_NSPROGERR, 3),
    MACRO(STM32_FLASH_L5_NSSR_NSWRPERR, 4),
    MACRO(STM32_FLASH_L5_NSSR_NSPGAERR, 5),
    MACRO(STM32_FLASH_L5_NSSR_NSSIZERR, 6),
    MACRO(STM32_FLASH_L5_NSSR_NSPGSERR, 7),
    MACRO(STM32_FLASH_L5_NSSR_OPTWERR, 13),       // v1.9.0: 12, OPTWERR is bit 13
    MACRO(STM32_FLASH_L5_NSSR_BSY, 16),
    MACRO(STM32_FLASH_L5_NSSR_ERROR_MASK, 0x20fa),
};

/* Chip description files as written for v1.9.0 ("L5_U5"), with the chip ids of
 * config/chips, and files that check the order of the keywords. */
static const struct chip_file chip_files[] = {
    {"L5x2xx.chip", "dev_type STM32L5x2xx\nchip_id 0x472\nflash_type L5_U5\nflash_pagesize 0x800\n"},
    {"U535_U545.chip", "dev_type STM32U535_U545\nchip_id 0x455\nflash_type L5_U5\nflash_pagesize 0x2000\n"},
    {"U575_U585.chip", "dev_type STM32U575_U585\nchip_id 0x482\nflash_type L5_U5\nflash_pagesize 0x2000\n"},
    // flash_type in front of chip_id
    {"U59x_U5Ax.chip", "dev_type STM32U59x_U5Ax\nflash_type L5_U5\nchip_id 0x481\nflash_pagesize 0x2000\n"},
    {"U5Fx_U5Gx.chip", "dev_type STM32U5Fx_U5Gx\nchip_id 0x476\nflash_type L5_U5\nflash_pagesize 0x2000\n"},
    // unknown chip id: no flash type
    {"unknown.chip", "dev_type unknown\nchip_id 0x9a5\nflash_type L5_U5\n"},
    // the last flash_type of a file counts
    {"last.chip", "dev_type last\nchip_id 0x9a6\nflash_type L5_U5\nflash_type U5\n"},
    // current names, no warning
    {"current.chip", "dev_type current\nchip_id 0x9a7\nflash_type L5\n"},
};


/* === Functions === */

/**
 * @brief  Count the messages about the flash type L5_U5.
 *         Private Helper Function
 * @param  user    struct log_count to update
 * @param  level   log level of the message
 * @param  tag     origin of the message (unused)
 * @param  message the formatted message
 * @retval None
 */
static void count_messages(void *user, int32_t level, const char *tag, const char *message) {
    struct log_count *count = (struct log_count *)user;
    (void)tag;

    if(strstr(message, "flash_type L5_U5 is deprecated") == NULL) { return; }

    if(level == STLINK_LOG_WARN) {
        count->warnings++;
    } else if(level == STLINK_LOG_ERROR) {
        count->errors++;
    }
}

/**
 * @brief  Compare the deprecated macros with their expected values.
 *         Private Helper Function
 * @retval None
 */
static void check_macros(void) {
    for(size_t i = 0; i < sizeof(macros) / sizeof(macros[0]); i++) {
        if(macros[i].value != macros[i].expected) {
            fprintf(stderr, "FAILED: %s is 0x%llx, expected 0x%llx\n", macros[i].name,
                    (unsigned long long)macros[i].value, (unsigned long long)macros[i].expected);
            failures++;
        }
    }

    // the aliases follow their successors
    CHECK(STM32H7_DBGMCU_APB1HFZ == STM32H7_DBGMCU_APB4FZ1);
    CHECK(STM32_REG_DBGMCU_CR_L5_U5 == STM32_REG_DBGMCU_CR_L5_U3_U5);
    CHECK(STM32_FLASH_Lx_REGS_ADDR == STM32_FLASH_L1_REGS_ADDR);
    CHECK(STM32_FLASH_L5_NSSR_OPTWERR == STM32_FLASH_L5_U3_U5_NSSR_OPTWERR);
    CHECK((STM32_FLASH_Gx_SR_ERROR_MASK & ~STM32_FLASH_G0_SR_ERROR_MASK) == 0);
    CHECK((STM32_FLASH_Gx_SR_ERROR_MASK & ~STM32_FLASH_G4_SR_ERROR_MASK) == 0);
    CHECK(STM32_FLASH_TYPE_L5_U5 == STM32_FLASH_TYPE_L5);
}

/**
 * @brief  Create a directory.
 *         Private Helper Function
 * @param  path name of the directory
 * @retval 0 on success or if the directory exists, -1 otherwise
 */
static int32_t make_dir(const char *path) {
#if defined(_WIN32)
    int32_t ret = _mkdir(path);
#else
    int32_t ret = mkdir(path, 0755);
#endif
    return ((ret == 0 || errno == EEXIST) ? 0 : -1);
}

/**
 * @brief  Remove the chip description files and their directory.
 *         Private Helper Function
 * @retval None
 */
static void remove_chip_files(void) {
    char path[256];

    for(size_t i = 0; i < sizeof(chip_files) / sizeof(chip_files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", CHIPS_DIR, chip_files[i].name);
        remove(path);
    }

#if defined(_WIN32)
    _rmdir(CHIPS_DIR);
#else
    rmdir(CHIPS_DIR);
#endif
}

/**
 * @brief  Write the chip description files.
 *         Private Helper Function
 * @retval 0 on success, -1 otherwise
 */
static int32_t write_chip_files(void) {
    char path[256];

    if(make_dir(CHIPS_DIR) != 0) {
        fprintf(stderr, "cannot create %s\n", CHIPS_DIR);
        return (-1);
    }

    for(size_t i = 0; i < sizeof(chip_files) / sizeof(chip_files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", CHIPS_DIR, chip_files[i].name);
        FILE *f = fopen(path, "w");

        if(f == NULL) {
            fprintf(stderr, "cannot create %s\n", path);
            return (-1);
        }

        size_t len = strlen(chip_files[i].content);
        size_t written = fwrite(chip_files[i].content, 1, len, f);
        fclose(f);

        if(written != len) {
            fprintf(stderr, "cannot write %s\n", path);
            return (-1);
        }
    }

    return (0);
}

/**
 * @brief  Look up the flash type of a chip id in the chip database.
 *         Private Helper Function
 * @param  chip_id chip id
 * @retval flash type, -1 if the chip id is not in the database
 */
static int32_t flash_type_of(uint32_t chip_id) {
    struct stlink_chipid_params *params = stlink_chipid_get_params(chip_id);
    return (params != NULL ? (int32_t)params->flash_type : -1);
}

/**
 * @brief  Read chip description files with the flash type L5_U5 of v1.9.0.
 *         Private Helper Function
 * @retval None
 */
static void check_chip_files(void) {
    struct log_count count = {0, 0};

    if(write_chip_files() != 0) {
        failures++;
        remove_chip_files();
        return;
    }

    stlink_log_set_level(STLINK_LOG_WARN);
    stlink_log_set_handler(count_messages, &count);
    stlink_init_chipids(CHIPS_DIR);
    stlink_log_set_handler(NULL, NULL);

    CHECK(flash_type_of(STM32_CHIPID_L5x2xx) == STM32_FLASH_TYPE_L5);
    CHECK(flash_type_of(STM32_CHIPID_U535_U545) == STM32_FLASH_TYPE_U5);
    CHECK(flash_type_of(STM32_CHIPID_U575_U585) == STM32_FLASH_TYPE_U5);
    CHECK(flash_type_of(STM32_CHIPID_U59x_U5Ax) == STM32_FLASH_TYPE_U5);
    CHECK(flash_type_of(STM32_CHIPID_U5Fx_U5Gx) == STM32_FLASH_TYPE_U5);
    CHECK(flash_type_of(0x9a5) == STM32_FLASH_TYPE_UNKNOWN);
    CHECK(flash_type_of(0x9a6) == STM32_FLASH_TYPE_U5);
    CHECK(flash_type_of(0x9a7) == STM32_FLASH_TYPE_L5);

    // one warning per mapped file, one error for the unknown chip id
    CHECK(count.warnings == 5);
    CHECK(count.errors == 1);

    remove_chip_files();
}

/**
 * @brief  Run all checks.
 * @retval 0 if all checks passed, 1 otherwise
 */
int32_t main(void) {
    check_macros();
    check_chip_files();

    printf("%s\n", failures ? "test-compat FAILED" : "test-compat passed");
    return (failures ? 1 : 0);
}
