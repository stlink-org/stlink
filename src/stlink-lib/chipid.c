/**
  ******************************************************************************
  * @file             chipid.c
  * @brief            Chip-ID parametres
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "chipid.h"

#include <errno.h>
#include <stddef.h>

#include <stlink_fs.h>

#include "logging.h"


/* A keyword of a chip description file with a numeric value: the name of the keyword is the name of the field */
struct chip_number {
    const char *keyword; // keyword in the file
    size_t offset;       // offset of the uint32_t field in struct stlink_chipid_params
    const char *label;   // name of the value in the error message
};

#define CHIP_NUMBER(field, label) { #field, offsetof(struct stlink_chipid_params, field), label }

static const struct chip_number chip_numbers[] = {
    CHIP_NUMBER(chip_id, "chip-id"),
    CHIP_NUMBER(flash_size_reg, "flash size reg"),
    CHIP_NUMBER(flash_pagesize, "flash page size"),
    CHIP_NUMBER(sram_size, "SRAM size"),
    CHIP_NUMBER(bootrom_base, "BootROM base"),
    CHIP_NUMBER(bootrom_size, "BootROM size"),
    CHIP_NUMBER(option_base, "option base"),
    CHIP_NUMBER(option_size, "option size"),
    CHIP_NUMBER(otp_base, "OTP base"),
    CHIP_NUMBER(otp_size, "OTP size"),
};

/* Values of the keyword flash_type; any other value, also the deprecated "L5_U5", gives STM32_FLASH_TYPE_UNKNOWN */
static const struct {
    const char *name;
    enum stm32_flash_type flash_type;
} chip_flash_types[] = {
    { "C0", STM32_FLASH_TYPE_C0 },             { "F0_F1_F3", STM32_FLASH_TYPE_F0_F1_F3 },
    { "F1_XL", STM32_FLASH_TYPE_F1_XL },       { "F2_F4", STM32_FLASH_TYPE_F2_F4 },
    { "F7", STM32_FLASH_TYPE_F7 },             { "G0", STM32_FLASH_TYPE_G0 },
    { "G4", STM32_FLASH_TYPE_G4 },             { "H7", STM32_FLASH_TYPE_H7 },
    { "L0_L1", STM32_FLASH_TYPE_L0_L1 },       { "L4", STM32_FLASH_TYPE_L4 },
    { "L5", STM32_FLASH_TYPE_L5 },             { "U3", STM32_FLASH_TYPE_U3 },
    { "U5", STM32_FLASH_TYPE_U5 },             { "WB_WL", STM32_FLASH_TYPE_WB_WL },
    { "WB0", STM32_FLASH_TYPE_WB0 },           { "H5", STM32_FLASH_TYPE_H5 },
    { "C5", STM32_FLASH_TYPE_C5 },
};

static struct stlink_chipid_params *devicelist;

void dump_a_chip(struct stlink_chipid_params *dev) {
    DLOG("# Device Type: %s\n", dev->dev_type);
    DLOG("# Reference Manual: RM%s\n", dev->ref_manual_id);
    DLOG("#\n");
    DLOG("chip_id 0x%x\n", dev->chip_id);
    DLOG("flash_type %d\n", dev->flash_type);
    DLOG("flash_size_reg 0x%x\n", dev->flash_size_reg);
    DLOG("flash_pagesize 0x%x\n", dev->flash_pagesize);
    DLOG("sram_size 0x%x\n", dev->sram_size);
    DLOG("bootrom_base 0x%x\n", dev->bootrom_base);
    DLOG("bootrom_size 0x%x\n", dev->bootrom_size);
    DLOG("option_base 0x%x\n", dev->option_base);
    DLOG("option_size 0x%x\n", dev->option_size);
    DLOG("flags %d\n\n", dev->flags);
    DLOG("otp_base %d\n\n", dev->otp_base);
    DLOG("otp_size %d\n\n", dev->otp_size);
}

struct stlink_chipid_params *stlink_chipid_get_params(uint32_t chip_id) {
    struct stlink_chipid_params *params = NULL;
    for(params = devicelist; params != NULL; params = params->next) {
        if(params->chip_id == chip_id) {
            DLOG("detected chip_id parameters\n\n");
            dump_a_chip(params);
            break;
        }
    }

    return (params);
}

void stlink_register_chipid(struct stlink_chipid_params *params) {
    if(params == NULL) { return; }
 
    // linking an entry a second time would close the list to a loop
    for(struct stlink_chipid_params *entry = devicelist; entry != NULL; entry = entry->next) {
        if(entry == params) { return; }
    }
 
    params->next = devicelist;
    devicelist = params;
}

/**
  * @brief  Private Helper Function
  *         Map the flash type "L5_U5" of a chip description file to the flash type of the device.
  * @param  fname   path of the chip description file, for the log messages
  * @param  chip_id chip id read from the file
  * @retval STM32_FLASH_TYPE_L5 for the STM32L5, STM32_FLASH_TYPE_U5 for the STM32U5,
  *         STM32_FLASH_TYPE_UNKNOWN for any other chip id
  * @note   "L5_U5" is the flash type that STM32L5 and STM32U5 share in the chip files of
  *         v1.9.0. It is accepted for the chip ids of these files, with a warning that
  *         the value is deprecated.
  */
static enum stm32_flash_type map_flash_type_l5_u5(const char *fname, uint32_t chip_id) {
    switch (chip_id) {
    case STM32_CHIPID_L5x2xx:
        WLOG("%s: flash_type L5_U5 is deprecated, use L5\n", fname);
        return (STM32_FLASH_TYPE_L5);
    case STM32_CHIPID_U535_U545:
    case STM32_CHIPID_U575_U585:
    case STM32_CHIPID_U59x_U5Ax:
    case STM32_CHIPID_U5Fx_U5Gx:
        WLOG("%s: flash_type L5_U5 is deprecated, use U5\n", fname);
        return (STM32_FLASH_TYPE_U5);
    default:
        ELOG("%s: flash_type L5_U5 is deprecated and not known for chip id %#x, use L5 or U5\n",
             fname, chip_id);
        return (STM32_FLASH_TYPE_UNKNOWN);
    }
}

/**
  * @brief  Parse a chip description file and add the device to the chip database.
  * @param  fname path of the file
  * @retval None
  */
void process_chipfile(char *fname) {
    FILE *fp;
    char *p, buf[256];
    char word[64], value[64];
    struct stlink_chipid_params *ts;
    int32_t nc;
    bool flash_type_l5_u5 = false; // the chip id may follow flash_type in the file

    fp = fopen(fname, "r");

    if(!fp) {
        ELOG("%s: %s\n", fname, strerror(errno));
        return;
    }

    ts = calloc(1, sizeof(struct stlink_chipid_params));

    if(!ts) {
        ELOG("%s: out of memory\n", fname);
        fclose(fp);
        return;
    }

    while (fgets(buf, sizeof(buf), fp) != NULL) {
        const struct chip_number *number = NULL;

        if(strncmp(buf, "#", strlen("#")) == 0) {
            continue; // ignore comments
        }

        if((strncmp(buf, "\n", strlen("\n")) == 0) ||
            (strncmp(buf, " ", strlen(" ")) == 0)) {
            continue; // ignore empty lines
        }

        if(sscanf(buf, "%63s %63s", word, value) != 2) {
            WLOG("Failed to read keyword or value in %s\n", fname);
            continue;
        }

        buf[strlen(buf) - 1] = 0; // chomp newline

        for(size_t i = 0; i < STLINK_ARRAY_SIZE(chip_numbers); i++) {
            if(strcmp(word, chip_numbers[i].keyword) == 0) { number = &chip_numbers[i]; }
        }

        if(number != NULL) {
            if(sscanf(value, "%i", (uint32_t *) ((char *) ts + number->offset)) < 1) {
                ELOG("Failed to parse %s in %s\n", number->label, fname);
            }
        } else if(strcmp(word, "dev_type") == 0) {
            sscanf(buf, "%*s %n", &nc);
            free(ts->dev_type); // of an earlier line with this keyword
            ts->dev_type = strdup(buf + nc);
        } else if(strcmp(word, "ref_manual_id") == 0) {
            sscanf(buf, "%*s %n", &nc);
            free(ts->ref_manual_id);
            ts->ref_manual_id = strdup(buf + nc);
        } else if(strcmp(word, "flash_type") == 0) {
            // deprecated (v1.9.0) "L5_U5": mapped to L5 or U5 once the whole file is read
            flash_type_l5_u5 = (strcmp(value, "L5_U5") == 0);
            ts->flash_type = STM32_FLASH_TYPE_UNKNOWN;

            for(size_t i = 0; i < STLINK_ARRAY_SIZE(chip_flash_types); i++) {
                if(strcmp(value, chip_flash_types[i].name) == 0) { ts->flash_type = chip_flash_types[i].flash_type; }
            }
        } else if(strcmp(word, "flags") == 0) {
            p = strtok(buf, " \t\n");

            while ((p = strtok(NULL, " \t\n"))) {
                if(strcmp(p, "none") == 0) {
                    // NOP
                } else if(strcmp(p, "dualbank") == 0) {
                    ts->flags |= CHIP_F_HAS_DUAL_BANK;
                } else if(strcmp(p, "swo") == 0) {
                    ts->flags |= CHIP_F_HAS_SWO_TRACING;
                } else {
                    WLOG("Unknown flags word in %s: '%s'\n", fname, p);
                }
            }

            /* A numeric value replaces the flags. Accept it only if the whole word is a
             * number: "dualbank" starts with a hex digit. */
            char *end = NULL;
            unsigned long numeric_flags = strtoul(value, &end, 16);
            if((end != value) && (*end == '\0')) { ts->flags = (uint32_t) numeric_flags; }
        } else {
            WLOG("Unknown keyword in %s: %s\n", fname, word);
        }
    }
    fclose(fp);

    if(flash_type_l5_u5) { ts->flash_type = map_flash_type_l5_u5(fname, ts->chip_id); }

    stlink_register_chipid(ts);
}


/* Where to look beside the executable, in order. */
static const char *const chips_rel_dirs[] = {
    "../share/stlink/config/chips",
    "chips",
};

/**
 * @brief  Load the chip database from the chip description files (*.chip).
 * @param  dir_to_scan directory with chip description files, or NULL or "" to search the default locations
 * @retval None
 */
void stlink_init_chipids(const char *dir_to_scan) {
    char exe[1024];
    const char *from_env;

    // the entries of an earlier call are not released: the application may still hold pointers to them
    devicelist = NULL;

    /* The caller named a directory, very likely to test it. Falling back to the
     * usual places would hide their mistake, so nothing else is tried. */
    if((dir_to_scan != NULL) && (*dir_to_scan != '\0')) {
        if(!search_for_chips(dir_to_scan)) { ELOG("No chip description file in %s\n", dir_to_scan); }

        return;
    }

#ifdef STLINK_CHIPS_SRC_DIR
    /* A debug build is for working on the code, not for installing, so it reads
     * the checkout. The macro is only defined for that configuration. */
    if(search_for_chips(STLINK_CHIPS_SRC_DIR)) { return; }
#endif

    from_env = getenv("STLINK_CHIPS_DIR");

    if((from_env != NULL) && (*from_env != '\0') && search_for_chips(from_env)) { return; }

    if(stlink_exe_dir(exe, sizeof(exe))) {
        for(size_t i = 0; i < STLINK_ARRAY_SIZE(chips_rel_dirs); i++) {
            char path[1024];

            if(snprintf(path, sizeof(path), "%s/%s", exe, chips_rel_dirs[i]) >= (int)sizeof(path)) { continue; }

            if(search_for_chips(path)) { return; }
        }
    }

    ELOG("Can't find any chip description file. Set STLINK_CHIPS_DIR, or log at debug level "
         "(st-flash --debug, st-util -v) to see every path that was tried.\n");
}

/**
 * @brief  Load the chip database from the chip description files (deprecated name).
 * @param  dir_to_scan directory with chip description files, or NULL or "" to search the default locations
 * @retval None
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_init_chipids().
 *         A pointer to a qualified type has the same representation (C11 6.2.5p28),
 *         so the const of the parameter does not change the binary interface.
 */
void init_chipids(const char *dir_to_scan) {
    stlink_init_chipids(dir_to_scan);
}
