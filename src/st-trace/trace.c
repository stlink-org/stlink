/**
  ******************************************************************************
  * @file             trace.c
  * @brief            Tool: st-trace
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @author           John Hall (simplerobot)
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "trace.h"
#include "stm32.h"


/**
  * @brief  Enable the trace pins in the family-specific DBGMCU_CR.
  * @param  stlink Pointer to the connected stlink context
  * @retval true  The DBGMCU_CR write succeeded
  * @retval false The DBGMCU_CR write failed
  * @note   The register moved and its layout changed across families:
  *           F/G4/L4/WB: DBGMCU at 0xE0042000, TRACE_IOEN at bit 5
  *           C5/H5:      DBGMCU at 0x44024000, TRACE_IOEN at bit 4, TRACE_EN at 5
  *           L5/U5:      DBGMCU at 0xE0044000, same layout as C5/H5
  *           H7:         DBGMCU at 0x5C001000, no TRACE_IOEN at all; needs
  *                       TRACECLKEN, D1DBGCKEN and D3DBGCKEN (verified on H753)
  *         DBG_SLEEP (bit 0) is reserved on H5, L5 and U5 and is not set there.
  */
static bool stlink_trace_configure_dbgmcu(stlink_t *stlink) {
    uint32_t common = STM32_REG_DBGMCU_CR_DBG_STOP | STM32_REG_DBGMCU_CR_DBG_STANDBY;

    if(stlink->flash_type != STM32_FLASH_TYPE_H5 && stlink->flash_type != STM32_FLASH_TYPE_L5_U5) {
        common |= STM32_REG_DBGMCU_CR_DBG_SLEEP;
    }

    switch (stlink->flash_type) {
    case STM32_FLASH_TYPE_H7:
        return (stlink_write_debug32(stlink, STM32_REG_H7_DBGMCU_CR,
                                     common | STM32_REG_H7_DBGMCU_CR_TRACECLKEN |
                                         STM32_REG_H7_DBGMCU_CR_D1DBGCKEN |
                                         STM32_REG_H7_DBGMCU_CR_D3DBGCKEN) == 0);
    case STM32_FLASH_TYPE_C5:
    case STM32_FLASH_TYPE_H5:
        return (stlink_write_debug32(stlink, STM32_REG_DBGMCU_CR_H5,
                                     common | STM32_REG_DBGMCU_CR_TRACE_IOEN_H5 |
                                         STM32_REG_DBGMCU_CR_TRACE_CLKEN_H5) == 0);
    case STM32_FLASH_TYPE_L5_U5:
        return (stlink_write_debug32(stlink, STM32_REG_DBGMCU_CR_L5_U5,
                                     common | STM32_REG_DBGMCU_CR_TRACE_IOEN_L5_U5 |
                                         STM32_REG_DBGMCU_CR_TRACE_CLKEN_L5_U5) == 0);
    default:
        return (stlink_write_debug32(stlink, STM32_REG_DBGMCU_CR,
                                     common | STM32_REG_DBGMCU_CR_TRACE_IOEN |
                                         STM32_REG_DBGMCU_CR_TRACE_MODE_ASYNC) == 0);
    }
}

/**
  * @brief  Configure the trace port (TPIU, or SWO and SWTF on H7) for
  *         asynchronous NRZ output.
  * @param  stlink          Pointer to the connected stlink context
  * @param  force           Continue even if the prescaler is out of range
  * @param  core_frequency  Core clock in Hz; 0 leaves the prescaler untouched
  * @param  trace_frequency Requested SWO frequency in Hz
  * @retval true  The trace port was configured
  * @retval false The prescaler is out of range and force is not set
  * @note   On most families this is the Cortex-M TPIU at 0xE0040000. There is
  *         no TPIU there on an H7: the CoreSight component ID registers read 0
  *         and every TPI_* write lands in nothing. The H7 keeps SWO at
  *         0x5C003000 and the SWTF funnel at 0x5C004000; both are
  *         lock-protected. Sequence verified on STM32H753.
  *         H7A3/7B0/7B3 and H72x/H73x have no SWO funnel, the two SWTF writes
  *         have no effect there.
  */
static bool stlink_trace_configure_trace_port(stlink_t *stlink, bool force,
                                              uint32_t core_frequency,
                                              uint32_t trace_frequency) {
    if(stlink->flash_type == STM32_FLASH_TYPE_H7) {
        stlink_write_debug32(stlink, STM32_REG_H7_SWO_LAR, STM32_REG_TPI_LAR_KEY);
        if(core_frequency) {
            uint32_t prescaler = core_frequency / trace_frequency - 1;
            if(prescaler > STM32_REG_TPI_ACPR_MAX) {
                ELOG("Trace frequency prescaler %d out of range. Try setting a faster "
                     "trace frequency.\n", prescaler);
                if(!force) { return false; }
            }
            stlink_write_debug32(stlink, STM32_REG_H7_SWO_CODR, prescaler);
        }
        stlink_write_debug32(stlink, STM32_REG_H7_SWO_SPPR,
                             STM32_REG_TPI_SPPR_SWO_NRZ);
        stlink_write_debug32(stlink, STM32_REG_H7_SWTF_LAR, STM32_REG_TPI_LAR_KEY);
        stlink_write_debug32(stlink, STM32_REG_H7_SWTF_CTRL, 1); // enable slave port 0
        return true;
    }

    stlink_write_debug32(stlink, STM32_REG_TPI_CSPSR, STM32_REG_TPI_CSPSR_PORT_SIZE_1);
    if(core_frequency) {
        uint32_t prescaler = core_frequency / trace_frequency - 1;
        if(prescaler > STM32_REG_TPI_ACPR_MAX) {
            ELOG("Trace frequency prescaler %d out of range. Try setting a faster "
                 "trace frequency.\n", prescaler);
            if(!force) { return false; }
        }
        stlink_write_debug32(stlink, STM32_REG_TPI_ACPR, prescaler);
    }
    stlink_write_debug32(stlink, STM32_REG_TPI_FFCR, STM32_REG_TPI_FFCR_TRIG_IN);
    stlink_write_debug32(stlink, STM32_REG_TPI_SPPR, STM32_REG_TPI_SPPR_SWO_NRZ);
    return true;
}

/**
  * @brief  Private Helper Function
  *         Read the clock prescaler of the trace port.
  * @param  stlink Pointer to the connected stlink context
  * @retval Prescaler value, 0 if the trace port is not configured or the read failed
  * @note   The H7 has no TPIU at 0xE0040000; its prescaler is SWO_CODR. TPI_ACPR
  *         reads 0 there, which raised the missing clock warning on every H7.
  */
static uint32_t stlink_trace_read_prescaler(stlink_t *stlink) {
    uint32_t prescaler = 0;
    uint32_t prescaler_reg = (stlink->flash_type == STM32_FLASH_TYPE_H7) ?
                             STM32_REG_H7_SWO_CODR : STM32_REG_TPI_ACPR;

    stlink_read_debug32(stlink, prescaler_reg, &prescaler);
    return (prescaler);
}

/**
  * @brief  Private Helper Function
  *         Log how the firmware can set the clock prescaler of the trace port.
  * @param  stlink          Pointer to the connected stlink context
  * @param  trace_frequency Requested SWO frequency in Hz
  * @retval None
  * @note   The H7 has no TPIU at 0xE0040000; its prescaler is SWO_CODR, so the
  *         TPI->ACPR line would name a register that does not exist there.
  */
static void stlink_trace_log_prescaler_hint(stlink_t *stlink, uint32_t trace_frequency) {
    if(stlink->flash_type == STM32_FLASH_TYPE_H7) {
        WLOG("  SWO_CODR (0x%08x) = <system clock in Hz> / %u - 1;\n",
             STM32_REG_H7_SWO_CODR, trace_frequency);
    } else {
        WLOG("  TPI->ACPR = HAL_RCC_GetHCLKFreq() / %u - 1;\n", trace_frequency);
    }
}


// We use a global flag to allow communicating to the main thread from the
// signal handler.
static bool g_abort_trace = false;

static void abort_trace() { g_abort_trace = true; }

#if defined(_WIN32)
BOOL WINAPI CtrlHandler(DWORD fdwCtrlType) {
    (void)fdwCtrlType;
    abort_trace();
    return TRUE;
}
#endif

int32_t stlink_trace_enable(stlink_t *sl, uint32_t frequency) {
    DLOG("*** stlink_trace_enable ***\n");
    return (sl->backend->trace_enable(sl, frequency));
}

int32_t stlink_trace_disable(stlink_t *sl) {
    DLOG("*** stlink_trace_disable ***\n");
    return (sl->backend->trace_disable(sl));
}

int32_t stlink_trace_read(stlink_t *sl, uint8_t *buf, uint32_t size) {
    return (sl->backend->trace_read(sl, buf, size));
}

static void usage(void) {
    puts("st-trace - usage:");
    puts("  -h, --help            Print this help");
    puts("  -V, --version         Print this version");
    puts("  -vXX, --verbose=XX    Specify a specific verbosity level (0..99)");
    puts("  -v, --verbose         Specify a generally verbose logging");
    puts("  -cXX, --clock=XX      Specify the core frequency, optionally followed by");
    puts("                        k=kHz, m=MHz, or g=GHz (eg. --clock=180m)");
    puts("  -tXX, --trace=XX      Specify the trace frequency, optionally followed by");
    puts("                        k=kHz, m=MHz, or g=GHz (eg. --trace=2m)");
    puts("  -n, --no-reset        Do not reset board on connection");
    puts("  -sXX, --serial=XX     Use a specific serial number");
    puts("  --remote=HOST[:PORT]  Drive an ST-LINK served by st-server (best-effort on low-latency links)");
    puts("  -f, --force           Ignore most initialization errors");
}

static bool parse_frequency(char* text, uint32_t* result) {
    if(text == NULL) {
        ELOG("Invalid frequency.\n");
        return false;
    }

    char* suffix = text;
    double value = strtod(text, &suffix);

    if(value == 0.0) {
        ELOG("Invalid frequency.\n");
        return false;
    }

    double scale = 1.0;
    if(*suffix == 'k') {
        scale = 1000;
    } else if(*suffix == 'm') {
        scale = 1000000;
    } else if(*suffix == 'g') {
        scale = 1000000000;
    } else if(*suffix != '\0') {
        ELOG("Unknown frequency suffix '%s'.\n", suffix);
        return false;
    }

    value *= scale;
    if(value <= 0 || value > 0xFFFFFFFFul) {
        ELOG("Frequency is out of valid range.\n");
        return false;
    }

    *result = (uint32_t) value;
    return true;
}

bool parse_options(int32_t argc, char **argv, st_settings_t *settings) {
    static struct option long_options[] = {
        {"help",     no_argument,       NULL, 'h'},
        {"version",  no_argument,       NULL, 'V'},
        {"verbose",  optional_argument, NULL, 'v'},
        {"clock",    required_argument, NULL, 'c'},
        {"trace",    required_argument, NULL, 't'},
        {"no-reset", no_argument,       NULL, 'n'},
        {"serial",   required_argument, NULL, 's'},
        {"force",    no_argument,       NULL, 'f'},
        {"remote",   required_argument, NULL, REMOTE_OPTION},
        {NULL, 0, NULL, 0}
    };

    int32_t option_index = 0;
    int32_t c;
    bool error = false;

    settings->show_help = false;
    settings->show_version = false;
    settings->logging_level = DEFAULT_LOGGING_LEVEL;
    settings->core_frequency = 0;
    settings->trace_frequency = 0;
    settings->reset_board = true;
    settings->force = false;
    settings->serial_number = NULL;
    settings->remote = NULL;
    stlink_log_set_level(settings->logging_level);

    while ((c = getopt_long(argc, argv, "hVv::c:ns:f", long_options, &option_index)) != -1) {
        switch (c) {
        case 'h':
            settings->show_help = true;
            break;
        case 'V':
            settings->show_version = true;
            break;
        case 'v':
            if(optarg) {
                settings->logging_level = atoi(optarg);
            } else {
                settings->logging_level = DEBUG_LOGGING_LEVEL;
            }
            stlink_log_set_level(settings->logging_level);
            break;
        case 'c':
            if(!parse_frequency(optarg, &settings->core_frequency)) { error = true; }
            break;
        case 't':
            if(!parse_frequency(optarg, &settings->trace_frequency)) { error = true; }
            break;
        case 'n':
            settings->reset_board = false;
            break;
        case 'f':
            settings->force = true;
            break;
        case 's':
            settings->serial_number = optarg;
            break;
        case REMOTE_OPTION:
            settings->remote = optarg;
            break;
        case '?':
            error = true;
            break;
        default:
            ELOG("Unknown command line option: '%c' (0x%02x)\n", c, c);
            error = true;
            break;
        }
    }

    if(optind < argc) {
        while (optind < argc) {
            ELOG("Unknown command line argument: '%s'\n", argv[optind++]);
        }
        error = true;
    }

    if(error && !settings->force) { return false; }

    return true;
}

static stlink_t *stlink_connect(const st_settings_t *settings) {
    if(settings->remote) {
        return stlink_open_remote_str(settings->logging_level, settings->remote, CONNECT_HOT_PLUG, 0);
    }
    return stlink_open_usb(settings->logging_level, false, settings->serial_number, 0);
}

static bool enable_trace(stlink_t *stlink, const st_settings_t *settings, uint32_t trace_frequency) {

    if(stlink_force_debug(stlink)) {
        ELOG("Unable to debug device\n");
        if(!settings->force) { return false; }
    }
    if(settings->reset_board && stlink_reset(stlink, RESET_SOFT_AND_HALT)) {
        ELOG("Unable to reset device\n");
        if(!settings->force) { return false; }
    }

    stlink_write_debug32(stlink, STM32_REG_DHCSR,
                         STM32_REG_DHCSR_DBGKEY | STM32_REG_DHCSR_C_DEBUGEN |
                             STM32_REG_DHCSR_C_HALT);
    stlink_write_debug32(stlink, STM32_REG_DEMCR, STM32_REG_DEMCR_TRCENA);
    stlink_write_debug32(stlink, STM32_REG_CM3_FP_CTRL,
                         STM32_REG_CM3_FP_CTRL_KEY);
    stlink_write_debug32(stlink, STM32_REG_DWT_FUNCTION0, 0);
    stlink_write_debug32(stlink, STM32_REG_DWT_FUNCTION1, 0);
    stlink_write_debug32(stlink, STM32_REG_DWT_FUNCTION2, 0);
    stlink_write_debug32(stlink, STM32_REG_DWT_FUNCTION3, 0);
    stlink_write_debug32(stlink, STM32_REG_DWT_CTRL, 0);

    uint32_t dbg_cr_reg;
    uint32_t dbg_cr_val = STM32_REG_DBGMCU_CR_DBG_STOP | STM32_REG_DBGMCU_CR_DBG_STANDBY |
                          STM32_REG_DBGMCU_CR_TRACE_MODE_ASYNC;

    switch (stlink->chip_id) {
    case STM32_CHIPID_H5xx:
    case STM32_CHIPID_H52_H53xx:
        dbg_cr_reg = STM32_REG_DBGMCU_CR_H5;
        dbg_cr_val |= STM32_REG_DBGMCU_CR_TRACE_IOEN_H5 | STM32_REG_DBGMCU_CR_TRACE_CLKEN_H5;
        break;
    case STM32_CHIPID_L5x2xx:
    case STM32_CHIPID_U356_U366:
    case STM32_CHIPID_U375_U385:
    case STM32_CHIPID_U3B5_U3C5:
    case STM32_CHIPID_U535_U545:
    case STM32_CHIPID_U575_U585:
    case STM32_CHIPID_U59x_U5Ax:
    case STM32_CHIPID_U5Fx_U5Gx:
        dbg_cr_reg = STM32_REG_DBGMCU_CR_L5_U3_U5;
        dbg_cr_val |=
            STM32_REG_DBGMCU_CR_TRACE_CLKEN_L5_U3_U5 | STM32_REG_DBGMCU_CR_TRACE_IOEN_L5_U3_U5;
        break;
    default:
        dbg_cr_reg = STM32_REG_DBGMCU_CR;
        dbg_cr_val |= STM32_REG_DBGMCU_CR_TRACE_IOEN | STM32_REG_DBGMCU_CR_DBG_SLEEP;
        break;
    }

    stlink_write_debug32(stlink, dbg_cr_reg, dbg_cr_val);

    if(stlink_trace_enable(stlink, trace_frequency)) {
        ELOG("Unable to turn on tracing in stlink\n");
        if(!settings->force) { return false; }
    }

    if(!stlink_trace_configure_trace_port(stlink, settings->force,
                                          settings->core_frequency,
                                          trace_frequency)) {
        ELOG("Unable to configure trace port\n");
        if(!settings->force) { return false; }
    }
    stlink_write_debug32(stlink, STM32_REG_ITM_LAR, STM32_REG_ITM_LAR_KEY);
    stlink_write_debug32(stlink, STM32_REG_ITM_TCC, 0x00000400); // Set sync counter
    stlink_write_debug32(stlink, STM32_REG_ITM_TCR,
                         STM32_REG_ITM_TCR_TRACE_BUS_ID_1 |
                            STM32_REG_ITM_TCR_TS_ENA |
                            STM32_REG_ITM_TCR_ITM_ENA);
    stlink_write_debug32(stlink, STM32_REG_ITM_TER,
                         STM32_REG_ITM_TER_PORTS_ALL);
    stlink_write_debug32(stlink, STM32_REG_ITM_TPR,
                         STM32_REG_ITM_TPR_PORTS_ALL);
    stlink_write_debug32(stlink, STM32_REG_DWT_CTRL,
                         4 * STM32_REG_DWT_CTRL_NUM_COMP |
                             STM32_REG_DWT_CTRL_CYC_TAP |
                             0xF * STM32_REG_DWT_CTRL_POST_INIT |
                             0xF * STM32_REG_DWT_CTRL_POST_PRESET |
                             STM32_REG_DWT_CTRL_CYCCNT_ENA);
    stlink_write_debug32(stlink, STM32_REG_DEMCR, STM32_REG_DEMCR_TRCENA);

    uint32_t prescaler = stlink_trace_read_prescaler(stlink);
    if(prescaler) {
        uint32_t system_clock_speed = (prescaler + 1) * trace_frequency;
        ILOG("Trace Port Interface configured to expect a %d Hz system clock.\n",
             system_clock_speed);
    } else {
        WLOG("Trace Port Interface not configured.  Specify the system clock with "
             "a --clock=XX command\n");
        WLOG("line option or set it in your device's clock initialization routine, "
             "such as with:\n");
        stlink_trace_log_prescaler_hint(stlink, trace_frequency);
    }
    ILOG("Trace frequency set to %d Hz.\n", trace_frequency);

    return true;
}

static trace_state update_trace_idle(st_trace_t *trace, uint8_t c) {
    // Handle a trace byte when we are in the idle state.

    if(TRACE_OP_IS_TARGET_SOURCE(c)) { return TRACE_STATE_TARGET_SOURCE; }

    if(TRACE_OP_IS_SOURCE(c)) {
        uint8_t size = TRACE_OP_GET_SOURCE_SIZE(c);
        if(TRACE_OP_IS_SW_SOURCE(c)) {
            uint8_t addr = TRACE_OP_GET_SW_SOURCE_ADDR(c);
            if(!(trace->unknown_sources & (1 << addr))) {
                WLOG("Unsupported source 0x%x size %d\n", addr, size);
            }
            trace->unknown_sources |= (1 << addr);
        }
        if(size == 1) { return TRACE_STATE_SKIP_1; }
        if(size == 2) { return TRACE_STATE_SKIP_2; }
        if(size == 3) { return TRACE_STATE_SKIP_4; }
    }

    if(TRACE_OP_IS_LOCAL_TIME(c) || TRACE_OP_IS_GLOBAL_TIME(c)) {
        trace->count_time_packets++;
        return TRACE_OP_GET_CONTINUATION(c) ? TRACE_STATE_SKIP_FRAME : TRACE_STATE_IDLE;
    }

    if(TRACE_OP_IS_EXTENSION(c)) {
        return TRACE_OP_GET_CONTINUATION(c) ? TRACE_STATE_SKIP_FRAME : TRACE_STATE_IDLE;
    }

    if(TRACE_OP_IS_OVERFLOW(c)) { trace->count_hw_overflow++; }

    if(!(trace->unknown_opcodes[c / 8] & (1 << c % 8))) {
        WLOG("Unknown opcode 0x%02x\n", c);
    }
    trace->unknown_opcodes[c / 8] |= (1 << c % 8);

    trace->count_error++;
    return TRACE_OP_GET_CONTINUATION(c) ? TRACE_STATE_SKIP_FRAME : TRACE_STATE_IDLE;
}

static trace_state update_trace(st_trace_t *trace, uint8_t c) {
    trace->count_raw_bytes++;

    // Parse the input using a state machine.

    if(trace->state == TRACE_STATE_UNKNOWN) {
        if(TRACE_OP_IS_TARGET_SOURCE(c) || TRACE_OP_IS_LOCAL_TIME(c) || TRACE_OP_IS_GLOBAL_TIME(c)) {
            trace->state = TRACE_STATE_IDLE;
        }
    }

    switch (trace->state) {
    case TRACE_STATE_IDLE:
        return update_trace_idle(trace, c);

    case TRACE_STATE_TARGET_SOURCE:
        putchar(c);
        if(c == '\n') { fflush(stdout); }
        trace->count_target_data++;
        return TRACE_STATE_IDLE;

    case TRACE_STATE_SKIP_FRAME:
        return TRACE_OP_GET_CONTINUATION(c) ? TRACE_STATE_SKIP_FRAME : TRACE_STATE_IDLE;

    case TRACE_STATE_SKIP_4:
        return TRACE_STATE_SKIP_3;

    case TRACE_STATE_SKIP_3:
        return TRACE_STATE_SKIP_2;

    case TRACE_STATE_SKIP_2:
        return TRACE_STATE_SKIP_1;

    case TRACE_STATE_SKIP_1:
        return TRACE_STATE_IDLE;

    case TRACE_STATE_UNKNOWN:
        return TRACE_STATE_UNKNOWN;

    default:
        ELOG("Invalid state %d.  This should never happen\n", trace->state);
        return TRACE_STATE_IDLE;
    }
}

static bool read_trace(stlink_t *stlink, st_trace_t *trace) {
    uint8_t buffer[STLINK_V3_TRACE_BUF_LEN];
    int32_t length = stlink_trace_read(stlink, buffer, sizeof(buffer));

    if(length < 0) {
        ELOG("Error reading trace (%d)\n", length);
        return false;
    }

    if(length == 0) {
        usleep(100);
        return true;
    }

    if(length == sizeof(buffer)) {
        if(trace->count_sw_overflow++) {
            DLOG("Buffer overflow.\n");
        } else {
            WLOG("Buffer overflow.  Try using a slower trace frequency.\n");
        }
        trace->state = TRACE_STATE_UNKNOWN;
    }

    for(int32_t i = 0; i < length; i++) {
        trace->state = update_trace(trace, buffer[i]);
    }

    return true;
}

static void check_for_configuration_error(stlink_t *stlink, st_trace_t *trace, uint32_t trace_frequency) {
    // Only check configuration one time after the first 10 seconds of running.
    time_t elapsed_time_s = time(NULL) - trace->start_time;
    if(trace->configuration_checked || elapsed_time_s < 10) {
        return;
    }
    trace->configuration_checked = true;

    // Simple huristic to determine if we are configured poorly.
    bool error_no_data = (trace->count_raw_bytes < 100);
    bool error_low_data =
        (trace->count_time_packets < 10 && trace->count_target_data < 1000);
    bool error_bad_data = (trace->count_error > 1 || trace->unknown_sources > 0);
    bool error_dropped_data = (trace->count_sw_overflow > 0);

    if(!error_no_data && !error_low_data && !error_bad_data && !error_dropped_data) {
        return;
    }

    WLOG("****\n");
    WLOG("We do not appear to be retrieving data from the stlink correctly.\n");

    if(error_dropped_data) {
        WLOG("Try setting a slower trace frequency with the --trace=%d command "
             "line option.\n",
             trace_frequency / 2);
    }

    if(error_no_data || error_low_data || error_bad_data) {
        uint32_t prescaler = stlink_trace_read_prescaler(stlink);
        if(prescaler) {
            uint32_t system_clock_speed = (prescaler + 1) * trace_frequency;
            WLOG("Verify the system clock is running at %d Hz.\n", system_clock_speed);
        }
        WLOG("Try specifying the system clock with the --clock=XX command line "
             "option.\n");
        WLOG("Try setting the trace speed in your device's clock initialization "
             "routine:\n");
        stlink_trace_log_prescaler_hint(stlink, trace_frequency);
    }

    WLOG("Diagnostic Information:\n");
    WLOG("Raw Bytes: %d\n", trace->count_raw_bytes);
    WLOG("Target Data: %d\n", trace->count_target_data);
    WLOG("Time Packets: %d\n", trace->count_time_packets);
    WLOG("Hardware Overflow Count: %d\n", trace->count_hw_overflow);
    WLOG("Software Overflow Count: %d\n", trace->count_sw_overflow);
    WLOG("Errors: %d\n", trace->count_error);

    char buffer[1024];
    memset(buffer, 0, sizeof(buffer));
    uint32_t offset = 0;
    for(uint32_t i = 0; i <= 0xFF; i++) {
        if(trace->unknown_opcodes[i / 8] & (1 << i % 8)) {
            uint32_t n = snprintf(buffer + offset, sizeof(buffer) - offset, "%02x, ", i);
            if(n >= sizeof(buffer) - offset) { break; }
            offset += n;
        }
    }
    WLOG("Unknown Opcodes: %s\n", buffer);

    memset(buffer, 0, sizeof(buffer));
    offset = 0;
    for(uint32_t i = 0; i < 32; i++) {
        if(trace->unknown_sources & (1 << i)) {
            uint32_t n = snprintf(buffer + offset, sizeof(buffer) - offset, "%d, ", i);
            if(n >= sizeof(buffer) - offset) { break; }
            offset += n;
        }
    }
    WLOG("Unknown Sources: %s\n", buffer);

    WLOG("Chip ID: 0x%04x\n", stlink->chip_id);
    WLOG("****\n");
}

int32_t main(int32_t argc, char **argv) {
#if defined(_WIN32)
    SetConsoleCtrlHandler((PHANDLER_ROUTINE)CtrlHandler, TRUE);
#else
    signal(SIGINT, &abort_trace);
    signal(SIGTERM, &abort_trace);
    signal(SIGSEGV, &abort_trace);
    signal(SIGPIPE, &abort_trace);
#endif

    st_settings_t settings;
    if(!parse_options(argc, argv, &settings)) {
        usage();
        return APP_RESULT_INVALID_PARAMS;
    }
    init_chipids(NULL);

    DLOG("show_help = %s\n", settings.show_help ? "true" : "false");
    DLOG("show_version = %s\n", settings.show_version ? "true" : "false");
    DLOG("logging_level = %d\n", settings.logging_level);
    DLOG("core_frequency = %d Hz\n", settings.core_frequency);
    DLOG("trace_frequency = %d Hz\n", settings.trace_frequency);
    DLOG("reset_board = %s\n", settings.reset_board ? "true" : "false");
    DLOG("force = %s\n", settings.force ? "true" : "false");
    DLOG("serial_number = %s\n",
         settings.serial_number ? settings.serial_number : "any");

    if(settings.show_help) {
        usage();
        return APP_RESULT_SUCCESS;
    }

    if(settings.show_version) {
        printf("v%s\n", STLINK_VERSION);
        return APP_RESULT_SUCCESS;
    }

    stlink_t *stlink = stlink_connect(&settings);
    if(!stlink) {
        ELOG("Unable to locate an stlink\n");
        return APP_RESULT_STLINK_NOT_FOUND;
    }

    stlink->verbose = settings.logging_level;

    if(stlink->chip_id == STM32_CHIPID_UNKNOWN) {
        ELOG("Your stlink is not connected to a device\n");
        if(!settings.force) { return APP_RESULT_STLINK_MISSING_DEVICE; }
    }

    if(!(stlink->version.flags & STLINK_F_HAS_TRACE)) {
        ELOG("Your stlink does not support tracing\n");
        if(!settings.force) { return APP_RESULT_STLINK_UNSUPPORTED_LINK; }
    }

    if(!(stlink->chip_flags & CHIP_F_HAS_SWO_TRACING)) {
        const struct stlink_chipid_params *params = stlink_chipid_get_params(stlink->chip_id);
        ELOG("We do not support SWO output for device '%s'\n", params ? params->dev_type : "");
        if(!settings.force) { return APP_RESULT_STLINK_UNSUPPORTED_DEVICE; }
    }

    uint32_t trace_frequency = settings.trace_frequency;
    if(!trace_frequency) { trace_frequency = STLINK_DEFAULT_TRACE_FREQUENCY; }
    uint32_t max_trace_freq = stlink->max_trace_freq;
    uint32_t min_trace_freq = 0;

    if(settings.core_frequency != 0) {
        if(max_trace_freq > settings.core_frequency / 5) { max_trace_freq = settings.core_frequency / 5; }
        min_trace_freq = settings.core_frequency / (STM32_REG_TPI_ACPR_MAX + 1);
    }
    if(trace_frequency > max_trace_freq || trace_frequency < min_trace_freq) {
        ELOG("Invalid trace frequency %d (min %d max %d)\n", trace_frequency, min_trace_freq,
            max_trace_freq);
        if(!settings.force) { return APP_RESULT_UNSUPPORTED_TRACE_FREQUENCY; }
    }

    if(!enable_trace(stlink, &settings, trace_frequency)) {
        ELOG("Unable to enable trace mode\n");
        if(!settings.force) { return APP_RESULT_STLINK_STATE_ERROR; }
    }

    ILOG("Reading Trace\n");
    st_trace_t trace;
    memset(&trace, 0, sizeof(trace));
    trace.start_time = time(NULL);

    if(stlink_run(stlink, RUN_NORMAL)) {
        ELOG("Unable to run device\n");
        if(!settings.force) { return APP_RESULT_STLINK_STATE_ERROR; }
    }

    while (!g_abort_trace && read_trace(stlink, &trace)) {
        check_for_configuration_error(stlink, &trace, trace_frequency);
    }

    stlink_trace_disable(stlink);
    stlink_close(stlink);

    return APP_RESULT_SUCCESS;
}
