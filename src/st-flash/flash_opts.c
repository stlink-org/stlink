/**
  ******************************************************************************
  * @file             flash_opts.c
  * @brief            Tool: st-flash - Flash Options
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


const struct flash_area_info flash_areas[] = {
    [FLASH_MAIN_MEMORY] = { .name = "main" },
    [FLASH_SYSTEM_MEMORY] = { .name = "system" },
    [FLASH_OTP] = { .name = "otp" },
    [FLASH_OPTION_BYTES] = { "option",
        stlink_read_option_bytes32, stlink_write_option_bytes32, "stlink_write_option_bytes32",
        "option bytes", NULL, "option bytes read: [path]", "option byte write <value>" },
    [FLASH_OPTION_BYTES_BOOT_ADD] = { "option_boot_add",
        stlink_read_option_bytes_boot_add32, stlink_write_option_bytes_boot_add32,
        "stlink_write_option_bytes_boot_add32", "option bytes boot address", "option bytes boot address",
        "option bytes boot_add read", "option bytes boot_add write <value>" },
    [FLASH_OPTCR] = { "optcr",
        stlink_read_option_control_register32, stlink_write_option_control_register32,
        "stlink_write_option_control_register32", "option control register", "option control register",
        "option control register read", "option control register write <value>" },
    [FLASH_OPTCR1] = { "optcr1",
        stlink_read_option_control_register1_32, stlink_write_option_control_register1_32,
        "stlink_write_option_control_register1_32", "option control register", "option control register 1",
        "option control register 1 read", "option control register 1/2 write <value>" },
    [FLASH_OPTCR2] = { "optcr2",
        stlink_read_option_control_register2_32, stlink_write_option_control_register2_32,
        "stlink_write_option_control_register2_32", "option control register", "option control register 2",
        "option control register 2 read", "option control register 1/2 write <value>" },
};

static bool starts_with(const char * str, const char * prefix) {
    uint64_t n = strlen(prefix);

    if(strlen(str) < n) { return (false); }

    return (0 == strncmp(str, prefix, n));
}

// support positive integer from 0 to UINT64_MAX
// support decimal, hexadecimal, octal, binary format like 0xff 12 1k 1M, 0b1001
// negative numbers are not supported
// return 0 if success else return -1
static int32_t get_long_integer_from_char_array (const char *const str, uint64_t *read_value) {
    uint64_t value;
    char *tail;

    if(starts_with (str, "0x") || starts_with (str, "0X")) {        // hexadecimal
        value = strtoul (str + 2, &tail, 16);
    } else if(starts_with (str, "0b") || starts_with (str, "0B")) { // binary
        value = strtoul (str + 2, &tail, 2);
    } else if(starts_with (str, "0")) {                             // octal
        value = strtoul (str + 1, &tail, 8);
    } else { // decimal
        value = strtoul (str, &tail, 10);
    }

    if(((tail[0] == 'k') || (tail[0] == 'K')) && (tail[1] == '\0')) {
        value = value * 1024;
    } else if(((tail[0] == 'm') || (tail[0] == 'M')) && (tail[1] == '\0')) {
        value = value * 1024 * 1024;
    } else if(tail[0] == '\0') {
        /* value not changed */
    } else {
        return (-1);
    }

    *read_value = value;
    return (0);
}

static int32_t invalid_args(const char *expected) {
    fprintf(stderr, "*** Error: Expected args for this command: %s\n", expected);
    return (-1);
}

static int32_t bad_arg(const char *arg) {
    fprintf(stderr, "*** Error: Invalid value for %s\n", arg);
    return (-1);
}

/**
  * @brief  Private Helper Function
  *         Convert an argument to an integer from 0 to UINT32_MAX.
  * @param  str   The argument: decimal, hexadecimal, octal or binary, e.g. 0xff, 12, 1k, 1M, 0b1001
  * @param  name  Name of the argument for the error message
  * @param  value Receives the value, unchanged on failure
  * @retval 0 on success, -1 for an invalid value (printed)
  */
static int32_t get_integer_arg(const char *str, const char *name, uint32_t *value) {
    uint64_t v;

    if(get_long_integer_from_char_array(str, &v) != 0) { return (bad_arg(name)); }

    if(v > UINT32_MAX) {
        fprintf(stderr, "*** Error: Integer greater than UINT32_MAX, cannot convert to int32_t\n");
        return (bad_arg(name));
    }

    *value = (uint32_t) v;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Get the value of an option given as "--name VALUE" or "--name=VALUE".
  * @param  ac   Number of arguments, one less after "--name VALUE"
  * @param  av   Arguments, av[0] is checked; one further after "--name VALUE"
  * @param  name Name of the option, e.g. "--serial"
  * @retval The value, NULL if av[0] is another argument or the value is missing
  */
static const char *opt_value(int32_t *ac, char ***av, const char *name) {
    const char *arg = (*av)[0];
    size_t len = strlen(name);

    if(strncmp(arg, name, len) != 0) { return (NULL); }

    if(arg[len] == '=') { return (&arg[len + 1]); }

    if(arg[len] != '\0' || *ac < 2) { return (NULL); }

    (*ac)--;
    (*av)++;
    return ((*av)[0]);
}

/**
  * @brief  Parse the command line of st-flash.
  * @param  o  Receives the options
  * @param  ac Number of arguments, without the program name
  * @param  av Arguments
  * @retval 0 on success, 1 for --help, -1 for an invalid command line
  * @note   --version prints the version and ends the program. An option whose value is missing
  *         is no option for opt_value() and, as it is no command either, an error.
  */
int32_t flash_get_opts(struct flash_opts* o, int32_t ac, char** av) {

    // defaults
    memset(o, 0, sizeof(*o));
    o->log_level = STND_LOG_LEVEL;

    // options
    const char *value;

    while (ac >= 1) {
        if(strcmp(av[0], "--version") == 0) {
            printf("v%s\n", STLINK_VERSION);
            exit(EXIT_SUCCESS);
        } else if(strcmp(av[0], "--help") == 0 || strcmp(av[0], "-h") == 0) {
            return 1;
        } else if(strcmp(av[0], "--debug") == 0) {
            o->log_level = DEBUG_LOG_LEVEL;
        } else if(strcmp(av[0], "--opt") == 0) {
            o->opt = ENABLE_OPT;
        } else if(strcmp(av[0], "--mass-erase") == 0) {
            o->mass_erase = ENABLE_OPT;
        } else if(strcmp(av[0], "--reset") == 0) {
            o->reset = 1;
        } else if((value = opt_value(&ac, &av, "--serial")) != NULL) {
            // up to the end of the argument, at most STLINK_SERIAL_LENGTH characters
            snprintf((char *) o->serial, sizeof(o->serial), "%s", value);
        } else if((value = opt_value(&ac, &av, "--area")) != NULL) {
            size_t i = 0;

            while (i < STLINK_ARRAY_SIZE(flash_areas) && strcmp(value, flash_areas[i].name) != 0) { i++; }

            if(i == STLINK_ARRAY_SIZE(flash_areas)) { return (-1); }

            o->area = (enum flash_area) i;
        } else if((value = opt_value(&ac, &av, "--freq")) != NULL) {
            o->freq = cmdline_parse_freq(value);

            if(o->freq < 0) { return (-1); }
        } else if((value = opt_value(&ac, &av, "--format")) != NULL) {
            if(strcmp(value, "binary") == 0) {
                o->format = FLASH_FORMAT_BINARY;
            } else if(strcmp(value, "ihex") == 0) {
                o->format = FLASH_FORMAT_IHEX;
            } else {
                return (bad_arg("format"));
            }
        } else if((value = opt_value(&ac, &av, "--flash")) != NULL) {
            if(get_integer_arg(value, "--flash", &o->flash_size)) { return (-1); }
        } else if((value = opt_value(&ac, &av, "--remote")) != NULL) {
            o->remote = value;
        } else if(strcmp(av[0], "--connect-under-reset") == 0) {
            o->connect = CONNECT_UNDER_RESET;
        } else if(strcmp(av[0], "--hot-plug") == 0) {
            o->connect = CONNECT_HOT_PLUG;
            o->hot_plug = ENABLE_OPT;
        } else {
            break; // non-option found

        }

        ac--;
        av++;
    }

    // command and (optional) device name
    while (ac >= 1) {
        if(strcmp(av[0], "erase") == 0) {
            if(o->cmd != FLASH_CMD_NONE) { return (-1); }
            o->cmd = FLASH_CMD_ERASE;
        } else if(strcmp(av[0], "read") == 0) {
            if(o->cmd != FLASH_CMD_NONE) { return (-1); }

            o->cmd = FLASH_CMD_READ;
        } else if(strcmp(av[0], "write") == 0) {
            if(o->cmd != FLASH_CMD_NONE) { return (-1); }

            o->cmd = FLASH_CMD_WRITE;
        } else if(strcmp(av[0], "reset") == 0) {
            if(o->cmd != FLASH_CMD_NONE) { return (-1); }

            o->cmd = CMD_RESET;
        } else {
            break;
        }

        ac--;
        av++;
    }

    const struct flash_area_info *area = &flash_areas[o->area];

    switch (o->cmd) {
    case FLASH_CMD_NONE: // no command found
        return (-1);

    case FLASH_CMD_ERASE: // no more arguments expected
        if(ac != 0 && ac != 2) { return (-1); }

        if(ac == 2 && (get_integer_arg(av[0], "addr", &o->addr) || get_integer_arg(av[1], "size", &o->size))) {
            return (-1);
        }

        break;

    case FLASH_CMD_READ: // expect filename, addr and size
        if((o->area == FLASH_MAIN_MEMORY) || (o->area == FLASH_SYSTEM_MEMORY)) {
            if(ac != 3) { return invalid_args("read <path> <addr> <size>"); }

            o->filename = av[0];

            if(get_integer_arg(av[1], "addr", &o->addr) || get_integer_arg(av[2], "size", &o->size)) { return (-1); }
        } else if(o->area == FLASH_OTP) {
            if(ac != 1) { return invalid_args("otp read: [path]"); }

            o->filename = av[0];
        } else { // no size: the option areas are read as one 32 bit value, the option bytes also to a file
            if(ac > (o->area == FLASH_OPTION_BYTES ? 1 : 0)) { return invalid_args(area->read_args); }

            if(ac > 0) { o->filename = av[0]; }
        }

        break;

    case FLASH_CMD_WRITE:
        // TODO: should be boot add 0 and boot add 1 uint32
        if(area->write32 != NULL) { // expect the value of the option area
            if(ac != 1) { return invalid_args(area->write_args); }

            return (get_integer_arg(av[0], "val", &o->val));
        } else if(o->format == FLASH_FORMAT_BINARY) { // expect filename and addr
            if(ac != 2) { return invalid_args("write <path> <addr>"); }

            o->filename = av[0];
            return (get_integer_arg(av[1], "addr", &o->addr));
        } else { // Intel HEX: expect filename
            if(ac != 1) { return (invalid_args("write <path>")); }

            o->filename = av[0];
        }

        break;

    default: break;
    }

    return (0);
}
