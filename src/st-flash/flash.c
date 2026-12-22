/**
  ******************************************************************************
  * @file             flash.c
  * @brief            Tool: st-flash
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "flash.h"
#include "flash_opts.h"


static stlink_t *connected_stlink = NULL;

static void cleanup(int32_t signum) {
    (void)signum;

    if(connected_stlink) { // switch back to mass storage mode before closing
        stlink_run(connected_stlink, RUN_NORMAL);
        stlink_exit_debug_mode(connected_stlink);
        stlink_close(connected_stlink);
    }

    exit(1);
}

static void usage(void) {
    puts("usage: st-flash [options] read [file] [addr] [size]");
    puts("       st-flash [options] write <file> [addr]");
    puts("       st-flash [options] write <value>");
    puts("       st-flash [options] erase [<addr> <size>]");
    puts("       st-flash [options] reset");
    puts("");
    puts("options (a value can also be given as --option=<value>):");
    puts("  --freq <kHz>           Frequency of JTAG/SWD in kHz, or in MHz with the");
    puts("                         suffix M. Default: 1800 (ST-LINK/V2), 1000 (V3).");
    puts("  --serial <serial>      STLink device to use.");
    puts("  --remote <host[:port]> Drive an ST-LINK served by st-server.");
    puts("  --connect-under-reset  Pull reset low while connecting.");
    puts("  --hot-plug             Connect without reset.");
    puts("  --reset                Reset after the command.");
    puts("  --mass-erase           Mass erase before writing");
    puts("  --format {binary|ihex} Format of file to read or write. When writing");
    puts("                         with ihex specifying addr is not needed.");
    puts("  --flash <size>         Specify size of flash, e.g. 128k, 1M.");
    puts("  --area <area>          Area to access, one of: main(default), system,");
    puts("                         otp, option, option_boot_add, optcr, optcr1,");
    puts("                         optcr2.");
    puts("  --opt                  Skip writing empty bytes at the tail end.");
    puts("  --debug                Output extra debug information.");
    puts("  --version              Print version information.");
    puts("  --help, -h             Show this help.");
    puts("");
    puts("examples:");
    puts("  st-flash --area=option read [file]");
    puts("  st-flash --area=option write 0xXXXXXXXX");
    puts("  st-flash --area=option_boot_add read");
    puts("  st-flash --area=option_boot_add write 0xXXXXXXXX");
    puts("  st-flash --area=optcr read");
    puts("  st-flash --area=optcr write 0xXXXXXXXX");
    puts("  st-flash --area=optcr1 read");
    puts("  st-flash --area=optcr1 write 0xXXXXXXXX");
    puts("  st-flash --area=optcr2 read");
    puts("  st-flash --area=optcr2 write 0xXXXXXXXX");
    puts("  st-flash --area=otp read <file>");
    puts("  st-flash --area=otp write <file> 0xXXXXXXXX");
}

/*
 * TrustZone (STM32L5/U5): an address in the secure flash alias (0x0c000000) selects
 * the secure flash registers and secure transfers for the flash operation.
 */
static int32_t enable_secure_flash_if(stlink_t *sl, const struct flash_opts *o, stm32_addr_t addr) {
    if(!stlink_is_secure_flash_addr(sl, addr)) { return (0); }

    if(o->remote) {
        printf("Access to the secure flash alias is not supported via st-server\n");
        return (-1);
    }

    return (stlink_flash_secure_enable(sl));
}

/**
  * @brief  Private Helper Function
  *         Reject Intel HEX data whose data records leave gaps in the range that
  *         stlink_parse_ihex() returned.
  * @param  path Intel HEX file
  * @param  mem  Image of the file from stlink_parse_ihex(), gaps filled with @p fill
  * @param  size Number of bytes in @p mem
  * @param  fill Value of the gap bytes in @p mem
  * @param  area Target area for the message, e.g. "the OTP area"
  * @retval 0 without gaps, -1 with gaps or if the file cannot be parsed again (printed)
  * @note   For areas whose bytes must not be written with the fill value: the OTP
  *         area (the fill value uses up OTP memory) and the option bytes (it sets
  *         options, e.g. the read protection level, the file does not contain).
  * @note   stlink_parse_ihex() fills the gaps and does not report them. The file
  *         is parsed again with the complementary fill value: a byte of a data
  *         record has the same value in both images, a gap byte differs.
  */
static int32_t ihex_reject_gaps(const char *path, const uint8_t *mem, uint32_t size, uint8_t fill,
                                const char *area) {
    uint8_t *mem2 = NULL;
    uint32_t size2 = 0;
    uint32_t begin2 = 0;
    int32_t gaps;

    if(stlink_parse_ihex(path, (uint8_t) ~fill, &mem2, &size2, &begin2)) {
        printf("Cannot parse %s as Intel-HEX file\n", path);
        return (-1);
    }

    gaps = (size2 != size || memcmp(mem, mem2, size) != 0);
    free(mem2);

    if(gaps) {
        printf("The data records of %s leave gaps, not written to %s\n", path, area);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Entry point of st-flash: read, write or erase the target memory, or reset it.
  * @param  ac Number of command line arguments
  * @param  av Command line arguments
  * @retval 0 on success, -1 on error
  * @note   Writing the OTP area or a file into the option bytes does not start the core
  *         (no image), so the target is reset afterwards, as after an erase. --reset then
  *         adds no second reset, also not after an erase or the reset command (they reset
  *         the target twice). A failed reset ends st-flash with an error, also the reset
  *         of --reset (the exit code was 0 after an erase and with --reset).
  * @note   Intel HEX data for the OTP area and the option bytes is written as a binary
  *         file is: with --opt the trailing erased bytes are skipped in the OTP area
  *         (stlink_mwrite_flash()), the option bytes are always written completely. A
  *         file whose data records leave gaps is rejected: the gaps were written with
  *         the erased value, which uses up OTP memory and sets options (e.g. the read
  *         protection level) the file does not contain.
  * @note   At the end the core is resumed only if it is halted. A written image runs
  *         already, and so does the core after a reset without a vector catch; stlink_run()
  *         would read xPSR through DCRSR, which is only accessible in Debug state (ARMv7-M
  *         Architecture Reference Manual, DCRSR). `st-flash reset` resumed the core twice,
  *         the second time while it was running.
  * @note   Without a size, a read in the SRAM ends at the end of the SRAM; from an
  *         address above the SRAM base it read the size of the SRAM beyond its end.
  * @note   The target description is read with the accessor functions of the library
  *         (stlink_get_flash_base() etc.). --flash is set with stlink_set_flash_size(),
  *         which rejects a size that makes the flash end beyond the 32 bit address
  *         space; st-flash then ends with an error instead of working with range checks
  *         that wrap around.
  */
int32_t main(int32_t ac, char** av) {
    stlink_t* sl = NULL;
    struct flash_opts o;
    int32_t err = -1;
    uint8_t * mem = NULL;
    int32_t getopt_ret;
    bool reset_done = false; // set when a command has reset the target already

    o.size = 0;

    getopt_ret = flash_get_opts(&o, ac - 1, av + 1);
    if(getopt_ret  == -1) {
        printf("invalid command line\n");
        usage();
        return (-1);
    } else if(getopt_ret == 1) {
        usage();
        return 0;
    }

    stlink_log_set_level(o.log_level);

    printf("st-flash %s\n", STLINK_VERSION);
    stlink_init_chipids(NULL);

    if(o.remote) {
        sl = stlink_open_remote_str(o.log_level, o.remote, o.connect, o.freq);
    } else {
        sl = stlink_open_usb(o.log_level, o.connect, (char *)o.serial, o.freq);
    }

    if(sl == NULL) { return (-1); }

    if(stlink_get_flash_type(sl) == STM32_FLASH_TYPE_UNKNOWN) {
        printf("Failed to connect to target\n");
        fprintf(stderr, "Failed to parse flash type or unrecognized flash type\n");
        goto on_error;
    }

    if( o.flash_size != 0u && o.flash_size != stlink_get_flash_size(sl) ) {
        // rejected if the flash would end beyond the 32 bit address space
        if(stlink_set_flash_size(sl, o.flash_size)) {
            printf("Failed to force flash size: --flash=0x%08X exceeds the address space\n", o.flash_size);
            goto on_error;
        }

        printf("Forcing flash size: --flash=0x%08X\n", stlink_get_flash_size(sl));
    }

    if(stlink_set_verbose(sl, o.log_level) || stlink_set_skip_erased_tail(sl, o.opt != 0)) {
        printf("Failed to set the options of the device\n");
        goto on_error;
    }

    const enum erase_type_t erase_type = o.mass_erase ? MASS_ERASE : SECTION_ERASE;

    connected_stlink = sl;
    signal(SIGINT, &cleanup);
    signal(SIGTERM, &cleanup);
    signal(SIGSEGV, &cleanup);

    // core must be halted to use RAM based flashloaders
    if(stlink_force_debug(sl)) {
        printf("Failed to halt the core\n");
        goto on_error;
    }

    /* A write runs the flash loader from SRAM. The firmware that was running on the target
     * may have set up the MPU to forbid execution from SRAM, which makes the loader fault.
     * Unless a connection mode was requested, reset the target and halt the core before
     * its first instruction. */
    if(o.cmd == FLASH_CMD_WRITE && !o.hot_plug && o.connect != CONNECT_UNDER_RESET &&
       stlink_reset(sl, RESET_SOFT_AND_HALT)) {
        printf("Failed to reset and halt the core\n");
        goto on_error;
    }

    if(stlink_status(sl)) {
        printf("Failed to get Core's status\n");
        goto on_error;
    }

    if(o.cmd == FLASH_CMD_WRITE) {
        uint32_t size = 0;

        if(erase_type == MASS_ERASE) {
            err = stlink_erase_flash_mass(sl);
            if(err == -1) {
                printf("stlink_erase_flash_mass() == -1\n");
                goto on_error;
            }
        }

        // write
        if(o.format == FLASH_FORMAT_IHEX) {
            err = stlink_parse_ihex(o.filename, stlink_get_erased_pattern(sl), &mem, &size, &o.addr);

            if(err == -1) {
                printf("Cannot parse %s as Intel-HEX file\n", o.filename);
                goto on_error;
            }
        }

        if(enable_secure_flash_if(sl, &o, o.addr)) {
            err = -1;
            goto on_error;
        }

        // after enable_secure_flash_if(): the secure alias changes the flash base
        const stm32_addr_t flash_base = stlink_get_flash_base(sl);
        const uint32_t flash_size = stlink_get_flash_size(sl);
        const stm32_addr_t sram_base = stlink_get_sram_base(sl);
        const uint32_t sram_size = stlink_get_sram_size(sl);
        const stm32_addr_t option_base = stlink_get_option_base(sl);
        const uint32_t option_size = stlink_get_option_size(sl);

        if((o.addr >= flash_base) && (o.addr < flash_base + flash_size)) {
            if(o.format == FLASH_FORMAT_IHEX) {
                err = stlink_mwrite_flash(sl, mem, size, o.addr, erase_type);
            } else {
                err = stlink_fwrite_flash(sl, o.filename, o.addr, erase_type);
            }

            if(err == -1) {
                printf("%s() == -1\n",
                       (o.format == FLASH_FORMAT_IHEX) ? "stlink_mwrite_flash" : "stlink_fwrite_flash");
                goto on_error;
            }
        } else if((o.addr >= sram_base) && (o.addr < sram_base + sram_size)) {
            if(o.format == FLASH_FORMAT_IHEX) {
                err = stlink_mwrite_sram(sl, mem, size, o.addr);
            } else {
                err = stlink_fwrite_sram(sl, o.filename, o.addr);
            }

            if(err == -1) {
                printf("%s() == -1\n",
                       (o.format == FLASH_FORMAT_IHEX) ? "stlink_mwrite_sram" : "stlink_fwrite_sram");
                goto on_error;
            }
        } else if((o.addr >= option_base) && (o.addr < option_base + option_size)) {
            if(o.format == FLASH_FORMAT_IHEX) {
                // as a binary file: no gaps filled with the erased value (--opt does not apply)
                if(ihex_reject_gaps(o.filename, mem, size, stlink_get_erased_pattern(sl), "the option bytes")) {
                    err = -1;
                    goto on_error;
                }

                err = stlink_write_option_bytes(sl, o.addr, mem, size);
            } else {
                err = stlink_fwrite_option_bytes(sl, o.filename, o.addr);
            }

            if(err == -1) {
                printf("%s() == -1\n",
                       (o.format == FLASH_FORMAT_IHEX) ? "stlink_write_option_bytes" : "stlink_fwrite_option_bytes");
                goto on_error;
            }

            /* The option bytes hold no image to start. Reset as after an erase: this starts
             * the firmware and loads the new option bytes on devices that load them at reset
             * only. The reset of --reset below is skipped. */
            if(stlink_reset(sl, RESET_AUTO)) {
                err = -1;
                printf("Failed to reset device\n");
                goto on_error;
            }
            reset_done = true;
        } else if(o.area == FLASH_OPTION_BYTES) {
            if(o.val == 0) {
                printf("attempting to set option byte to 0, abort.\n");
                goto on_error;
            }

            err = stlink_write_option_bytes32(sl, o.val);

            if(err == -1) {
                printf("stlink_write_option_bytes32() == -1\n");
                goto on_error;
            }
        } else if(o.area == FLASH_OPTCR) {
            DLOG("@@@@ Write %d (%0#10x) to option control register\n", o.val, o.val);

            err = stlink_write_option_control_register32(sl, o.val);

            if(err == -1) {
                printf("stlink_write_option_control_register32() == -1\n");
                goto on_error;
            }
        } else if(o.area == FLASH_OPTCR1) {
            DLOG("@@@@ Write %d (%0#10x) to option control register 1\n", o.val, o.val);

            err = stlink_write_option_control_register1_32(sl, o.val);

            if(err == -1) {
                printf("stlink_write_option_control_register1_32() == -1\n");
                goto on_error;
            }
        } else if(o.area == FLASH_OPTCR2) {
            DLOG("@@@@ Write %d (%0#10x) to option control register 2\n", o.val, o.val);

            err = stlink_write_option_control_register2_32(sl, o.val);

            if(err == -1) {
                printf("stlink_write_option_control_register2_32() == -1\n");
                goto on_error;
            }
        } else if(o.area == FLASH_OPTION_BYTES_BOOT_ADD) {
            DLOG("@@@@ Write %d (%0#10x) to option bytes boot address\n", o.val, o.val);

            err = stlink_write_option_bytes_boot_add32(sl, o.val);

            if(err == -1) {
                printf("stlink_write_option_bytes_boot_add32() == -1\n");
                goto on_error;
            }
        } else if(o.area == FLASH_OTP) {
            if(stlink_get_otp_base(sl) == 0) {
                err = -1;
                printf("OTP Write NOT implemented\n");
                goto on_error;
            }
            if(o.format == FLASH_FORMAT_IHEX) {
                // as a binary file: no gaps filled with the erased value, --opt applied
                if(ihex_reject_gaps(o.filename, mem, size, stlink_get_erased_pattern(sl), "the OTP area")) {
                    err = -1;
                    goto on_error;
                }

                err = stlink_mwrite_flash(sl, mem, size, o.addr, NO_ERASE);
            } else {
                err = stlink_fwrite_flash(sl, o.filename,  o.addr, NO_ERASE);
            }

            if(err == -1) {
                printf("%s() == -1\n",
                       (o.format == FLASH_FORMAT_IHEX) ? "stlink_mwrite_flash" : "stlink_fwrite_flash");
                goto on_error;
            }

            /* OTP data holds no image to start, the core stays halted (in the flash loader on
             * devices that use one). Reset as after an erase to start the firmware. The reset
             * of --reset below is skipped. */
            if(stlink_reset(sl, RESET_AUTO)) {
                err = -1;
                printf("Failed to reset device\n");
                goto on_error;
            }
            reset_done = true;
        } else {
            err = -1;
            printf("Unknown memory region\n");
            goto on_error;
        }

    } else if(o.cmd == FLASH_CMD_ERASE) {

        // erase
        if((erase_type == MASS_ERASE) || (o.size == 0 || o.addr == 0)) {
            err = stlink_erase_flash_mass(sl);
            if(err == -1) {
                printf("stlink_erase_flash_mass() == -1\n");
                goto on_error;
            }
            printf("Mass erase completed successfully.\n");
        } else {
            if(enable_secure_flash_if(sl, &o, o.addr)) {
                err = -1;
                goto on_error;
            }

            err = stlink_erase_flash_section(sl, o.addr, o.size, false);
            if(err == -1) {
                printf("stlink_erase_flash_section() == -1\n");
                goto on_error;
            }
            printf("Section erase completed successfully.\n");
        }

        // reset after erase; the reset of --reset below is skipped
        if(stlink_reset(sl, RESET_AUTO)) {
            err = -1;
            printf("Failed to reset device\n");
            goto on_error;
        }
        reset_done = true;

    } else if(o.cmd == CMD_RESET) {

        // reset; the core is resumed below if it is halted, the reset of --reset below is skipped
        if(stlink_reset(sl, RESET_AUTO)) {
            printf("Failed to reset device\n");
            goto on_error;
        }
        reset_done = true;

    } else {

        // read
        if((o.area == FLASH_MAIN_MEMORY) || (o.area == FLASH_SYSTEM_MEMORY)) {
            if(enable_secure_flash_if(sl, &o, o.addr)) {
                err = -1;
                goto on_error;
            }

            // after enable_secure_flash_if(): the secure alias changes the flash base
            const stm32_addr_t flash_base = stlink_get_flash_base(sl);
            const uint32_t flash_size = stlink_get_flash_size(sl);
            const stm32_addr_t sram_base = stlink_get_sram_base(sl);
            const uint32_t sram_size = stlink_get_sram_size(sl);

            if((o.size == 0) && (o.addr >= flash_base) && (o.addr < flash_base + flash_size)) {
                o.size = flash_size;
            } else if((o.size == 0) && (o.addr >= sram_base) && (o.addr < sram_base + sram_size)) {
                o.size = sram_base + sram_size - o.addr; // up to the end of the SRAM
            }
            err = stlink_fread(sl, o.filename, o.format == FLASH_FORMAT_IHEX, o.addr, o.size);

            if(err == -1) {
                printf("could not read main memory (%d)\n", err);
                goto on_error;
            }
        } else if(o.area == FLASH_OPTION_BYTES) {
            uint32_t remaining_option_length = stlink_get_option_size(sl) / 4;
            DLOG("@@@@ Read %u (%#x) option bytes from %#10x\n",
                remaining_option_length,
                remaining_option_length,
                stlink_get_option_base(sl));

            uint32_t option_byte = 0;
            err = stlink_read_option_bytes32(sl, &option_byte);
            if(err == -1) {
                printf("could not read option bytes (%d)\n", err);
                goto on_error;
            } else if(NULL != o.filename) {
                int32_t fd = open(o.filename, O_RDWR | O_TRUNC | O_CREAT | O_BINARY, 00700);
                if(fd == -1) {
                    fprintf(stderr, "open(%s) == -1\n", o.filename);
                    err = -1; // 0 from the read above
                    goto on_error;
                }
                err = (write(fd, &option_byte, 4) == 4) ? 0 : -1; // fewer bytes: the file is incomplete
                close(fd);
                if(err == -1) {
                    printf("could not write buffer to file (%d)\n", err);
                    goto on_error;
                }
            } else {
                printf("%08x\n", option_byte);
            }
        } else if(o.area == FLASH_OPTION_BYTES_BOOT_ADD) {
            uint32_t option_byte = 0;
            err = stlink_read_option_bytes_boot_add32(sl, &option_byte);
            if(err == -1) {
                printf("could not read option bytes boot address (%d)\n", err);
                goto on_error;
            } else {
                printf("%08x\n",option_byte);
            }
        } else if(o.area == FLASH_OPTCR) {
            uint32_t option_byte = 0;
            err = stlink_read_option_control_register32(sl, &option_byte);
            if(err == -1) {
                printf("could not read option control register (%d)\n", err);
                goto on_error;
            } else {
                printf("%08x\n",option_byte);
            }
        } else if(o.area == FLASH_OPTCR1) {
            uint32_t option_byte = 0;
            err = stlink_read_option_control_register1_32(sl, &option_byte);
            if(err == -1) {
                printf("could not read option control register (%d)\n", err);
                goto on_error;
            } else {
                printf("%08x\n",option_byte);
            }
        } else if(o.area == FLASH_OPTCR2) {
            uint32_t option_byte = 0;
            err = stlink_read_option_control_register2_32(sl, &option_byte);
            if(err == -1) {
                printf("could not read option control register (%d)\n", err);
                goto on_error;
            } else {
                printf("%08x\n",option_byte);
            }
        } else if(o.area == FLASH_OTP) {
            if(stlink_get_otp_base(sl) == 0) {
                err = -1;
                printf("OTP Read NOT implemented\n");
                goto on_error;
            }
            err = stlink_fread(sl, o.filename, 0, stlink_get_otp_base(sl), stlink_get_otp_size(sl));
            if(err == -1) {
                printf("could not read OTP area (%d)\n", err);
                goto on_error;
            }
        }
    }

    // the target is reset once: a command that reset it already is not reset again for --reset
    if(o.reset && !reset_done && stlink_reset(sl, RESET_AUTO)) {
        err = -1;
        printf("Failed to reset device\n");
        goto on_error;
    }

    /* Resume a halted core: after a read, or at the reset vector by a vector catch. A running
     * core is left alone, stlink_run() would read xPSR, which needs the core halted. */
    if(stlink_is_core_halted(sl)) { stlink_run(sl, RUN_NORMAL); }

    err = 0; // success

on_error:
    stlink_exit_debug_mode(sl);
    stlink_close(sl);
    free(mem);

    return (err);
}
