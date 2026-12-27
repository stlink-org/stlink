/**
  ******************************************************************************
  * @file             gdb-server.c
  * @brief            Tool: st-util
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @author           Peter Zotov (whitequark)
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "gdb-server.h"
#include "gdb-remote.h"
#include "memory-map.h"
#include "semihosting.h"


// Semihosting doesn't have a short option, we define a value to identify it
#define SEMIHOSTING_OPTION 128
#define SERIAL_OPTION 127
#define REMOTE_OPTION 126
#define BIND_OPTION 125

static stlink_t *connected_stlink = NULL;

#if defined(_WIN32)
#define IS_SOCK_VALID(__sock) ((__sock) != INVALID_SOCKET)
#else
#define SOCKET int
#define IS_SOCK_VALID(__sock) ((__sock) > 0)
#endif

static const char hex[] = "0123456789abcdef";

/* Longest read of an 'm' packet: the reply holds two hex digits per byte, and
 * gdb_send_packet() keeps the length of the packet (reply + 4) in an int32_t. */
#define MEM_READ_MAX_LEN (((uint32_t) INT32_MAX - 4) / 2)

typedef struct _st_state_t {
    // things from command line, bleh
    int32_t logging_level;
    int32_t listen_port;
    const char *bind_addr; // --bind=ADDR: IPv4 address the GDB server listens on
    int32_t persistent;
    enum connect_type connect_mode;
    int32_t freq;
    const char* serial; // --serial=XX
    bool semihosting;
    char* current_memory_map; // of the GDB connection, set by serve() and freed by main()
    const char* remote; // --remote=host[:port]: drive an ST-LINK on another machine
} st_state_t;


int32_t serve(stlink_t *sl, st_state_t *st);
char* make_memory_map(stlink_t *sl);

#if !defined(_WIN32)
/**
  * @brief  Private Helper Function
  *         Signal handler (SIGINT, SIGTERM): ask the main thread to end st-util.
  * @param  signum Number of the signal
  * @retval None
  * @note   No access to the ST-LINK here: the signal may interrupt a USB transfer.
  */
static void request_stop(int32_t signum) {
    gdb_stop_signal = signum;
}
#endif

#if defined(_WIN32)
/**
  * @brief  Private Helper Function
  *         Console control handler: ask the main thread to end st-util.
  * @param  fdwCtrlType Type of the control signal
  * @retval TRUE for Ctrl+C and Ctrl+Break; otherwise wait for the process to end.
  * @note   Registered with SetConsoleCtrlHandler(); only used in this file, so it is static
  *         and needs no prototype.
  */
static BOOL WINAPI CtrlHandler(DWORD fdwCtrlType) {
    gdb_stop_signal = SIGINT;

    /* closing the console, logoff, shutdown: Windows ends the process when the handler returns,
     * so leave the time to the main thread, which closes the ST-LINK and ends the process */
    if(fdwCtrlType != CTRL_C_EVENT && fdwCtrlType != CTRL_BREAK_EVENT) { Sleep(INFINITE); }

    return TRUE;
}
#endif

/**
  * @brief  Private Helper Function
  *         Parse the command line options of st-util.
  * @param  argc Number of command line arguments
  * @param  argv Command line arguments
  * @param  st   State that receives the parsed settings
  * @retval 0 in all cases; an invalid option terminates the program
  * @note   Only used in this file, so it is static and needs no prototype.
  */
static int32_t parse_options(int32_t argc, char** argv, st_state_t *st) {
    static struct option long_options[] = {
        {"help",                no_argument,       NULL, 'h'},
        {"verbose",             optional_argument, NULL, 'v'},
        {"listen_port",         required_argument, NULL, 'p'},
        {"bind",                required_argument, NULL, BIND_OPTION},
        {"multi",               optional_argument, NULL, 'm'},
        {"no-reset",            optional_argument, NULL, 'n'},
        {"hot-plug",            optional_argument, NULL, 'n'},
        {"connect-under-reset", optional_argument, NULL, 'u'},
        {"freq",                required_argument, NULL, 'F'},
        {"version",             no_argument,       NULL, 'V'},
        {"semihosting",         no_argument,       NULL, SEMIHOSTING_OPTION},
        {"serial",              required_argument, NULL, SERIAL_OPTION},
        {"remote",              required_argument, NULL, REMOTE_OPTION},
        {NULL, 0, NULL, 0}
    };

    const char * help_str = "%s - usage:\n\n"
                            "  -h, --help\t\tPrint this help\n"
                            "  -V, --version\t\tPrint the version\n"
                            "  -vXX, --verbose=XX\tSpecify a specific verbosity level (0...99)\n"
                            "  -v, --verbose\t\tSpecify generally verbose logging\n"
                            "  -p 4242, --listen_port=1234\n"
                            "\t\t\tSet the gdb server listen port. "
                            "(default port: " STRINGIFY(DEFAULT_GDB_LISTEN_PORT) ")\n"
                            "  --bind <address>\n"
                            "\t\t\tSet the IPv4 address the gdb server listens on, 0.0.0.0 for all interfaces.\n"
                            "\t\t\t(default: " DEFAULT_GDB_BIND_ADDR ")\n"
                            "  -m, --multi\n"
                            "\t\t\tSet gdb server to extended mode.\n"
                            "\t\t\tst-util will continue listening for connections after disconnect.\n"
                            "  -n, --no-reset, --hot-plug\n"
                            "\t\t\tDo not reset board on connection.\n"
                            "  -u, --connect-under-reset\n"
                            "\t\t\tConnect to the board before executing any instructions.\n"
                            "  -F 1800k, --freq=1M\n"
                            "\t\t\tSet the frequency of the SWD/JTAG interface.\n"
                            "  --semihosting\n"
                            "\t\t\tEnable semihosting support (files below the working directory).\n"
                            "  --serial <serial>\n"
                            "\t\t\tUse a specific serial number.\n"
                            "  --remote <host[:port]>\n"
                            "\t\t\tDrive an ST-LINK served by st-server on another machine.\n"
                            "\n"
    ;


    int option_index = 0;
    int32_t c;
    int32_t q;

    while ((c = getopt_long(argc, argv, "hv::p:mnuF:V", long_options, &option_index)) != -1) {
        switch (c) {
        case 0:
            break;
        case 'h':
            printf(help_str, argv[0]);
            exit(EXIT_SUCCESS);
            break;
        case 'v':
            if(optarg) {
                st->logging_level = atoi(optarg);
            } else {
                st->logging_level = DEBUG_LOG_LEVEL;
            }

            break;
        case 'p':
            if(sscanf(optarg, "%i", &q) != 1) {
                fprintf(stderr, "Invalid port %s\n", optarg);
                exit(EXIT_FAILURE);
            } else if(q < 0) {
                fprintf(stderr, "Can't use a negative port to listen on: %d\n", q);
                exit(EXIT_FAILURE);
            }

            st->listen_port = q;
            break;

        case 'm':
            st->persistent = true;
            break;
        case 'n':
            st->connect_mode = CONNECT_HOT_PLUG;
            break;
        case 'u':
            st->connect_mode = CONNECT_UNDER_RESET;
            break;
        case 'F':
            st->freq = cmdline_parse_freq(optarg);
            if(st->freq < 0) {
                fprintf(stderr, "Can't parse a frequency: %s\n", optarg);
                exit(EXIT_FAILURE);
            }
            break;
        case 'V':
            printf("v%s\n", STLINK_VERSION);
            exit(EXIT_SUCCESS);
        case SEMIHOSTING_OPTION:
            st->semihosting = true;
            break;
        case BIND_OPTION:
            st->bind_addr = optarg;
            break;
        case SERIAL_OPTION:
            printf("use serial %s\n", optarg);
            st->serial = optarg;
            break;
        case REMOTE_OPTION:
            st->remote = optarg;
            break;
        }
    }


    if(optind < argc) {
        printf("non-option ARGV-elements: ");

        while (optind < argc) { printf("%s ", argv[optind++]); }

        printf("\n");
    }

    return (0);
}

/**
  * @brief  Entry point of st-util: open the ST-LINK and serve GDB connections.
  * @param  argc Number of command line arguments
  * @param  argv Command line arguments
  * @retval 0 after the last GDB connection or on SIGTERM, 1 on SIGINT, if no ST-LINK
  *         can be opened, the target is not supported, the debug output cannot be
  *         configured, the TCP port cannot be used or (Windows) Winsock cannot be initialised
  * @note   The target description is read with the accessor functions of the
  *         library (stlink_get_chip_id(), stlink_get_core_id()).
  */
int32_t main(int32_t argc, char** argv) {
    stlink_t *sl = NULL;
    st_state_t state;
    memset(&state, 0, sizeof(state));

    // set defaults ...
    state.logging_level = UINFO;
    state.listen_port = DEFAULT_GDB_LISTEN_PORT;
    state.bind_addr = DEFAULT_GDB_BIND_ADDR;
    state.connect_mode = CONNECT_NORMAL; // by default, reset board
    parse_options(argc, argv, &state);
    stlink_log_set_level(state.logging_level);

    printf("st-util %s\n", STLINK_VERSION);

    stlink_init_chipids(NULL);

#if defined(_WIN32)
    SetConsoleCtrlHandler((PHANDLER_ROUTINE) CtrlHandler, TRUE);
#else
    signal(SIGPIPE, SIG_IGN); // GDB closing the connection during a reply must not kill st-util

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = request_stop;
    /* Do not restart an interrupted system call. With --remote, restart an interrupted
     * recv() so the exchange with st-server stays in sync. */
    sa.sa_flags = (state.remote != NULL) ? SA_RESTART : 0;
    if(sigaction(SIGINT, &sa, NULL) || sigaction(SIGTERM, &sa, NULL)) {
        perror("sigaction");
        return (1);
    }
#endif

    sl = cmdline_open(state.logging_level, state.remote, state.serial, state.connect_mode, state.freq);
    if(sl == NULL) { return (1); }

    if(stlink_get_chip_id(sl) == STM32_CHIPID_UNKNOWN) {
        ELOG("Unsupported Target (Chip ID is %#010x, Core ID is %#010x).\n",
             stlink_get_chip_id(sl), stlink_get_core_id(sl));
        stlink_close(sl);
        return (1);
    }

    if(stlink_set_verbose(sl, 0)) {
        ELOG("Failed to set the debug output of the device\n");
        stlink_close(sl);
        return (1);
    }

    connected_stlink = sl;

    DLOG("Chip ID is %#010x, Core ID is %#08x.\n", stlink_get_chip_id(sl), stlink_get_core_id(sl));

#if defined(_WIN32)
    WSADATA wsadata;

    if(WSAStartup(MAKEWORD(2, 2), &wsadata) != 0) { // no WSACleanup(): it belongs to a successful WSAStartup()
        ELOG("WSAStartup() failed\n");
        stlink_exit_debug_mode(sl);
        stlink_close(sl);
        return (1);
    }
#endif

    int32_t ret; // result of the last serve()

    do { // don't go beserk if serve() returns with error
        ret = gdb_stop_signal ? 0 : serve(sl, &state);

        if(ret) { usleep (1 * 1000); }

        free(state.current_memory_map); // of the connection that has ended
        state.current_memory_map = NULL;
        sl = connected_stlink;      // in case serve() changed the connection
        stlink_run(sl, RUN_NORMAL); // continue
    } while (state.persistent && ret > 0 && !gdb_stop_signal);

    const int32_t signum = gdb_stop_signal;
    if(signum) { printf("Receive signal %i. Exiting...\n", signum); }

#if defined(_WIN32)
    WSACleanup();
#endif

    // switch back to mass storage mode before closing
    stlink_exit_debug_mode(sl);
    stlink_close(sl);

    if(signum) { return (signum == SIGTERM ? 0 : 1); } // SIGTERM: asked to end gracefully

    return (ret < 0 ? 1 : 0);
}

static const char* const target_description =
    "<?xml version=\"1.0\"?>"
    "<!DOCTYPE target SYSTEM \"gdb-target.dtd\">"
    "<target version=\"1.0\">"
    "   <architecture>arm</architecture>"
    "   <osabi>none</osabi>"
    "   <feature name=\"org.gnu.gdb.arm.m-profile\">"
    "       <reg name=\"r0\" bitsize=\"32\"/>"
    "       <reg name=\"r1\" bitsize=\"32\"/>"
    "       <reg name=\"r2\" bitsize=\"32\"/>"
    "       <reg name=\"r3\" bitsize=\"32\"/>"
    "       <reg name=\"r4\" bitsize=\"32\"/>"
    "       <reg name=\"r5\" bitsize=\"32\"/>"
    "       <reg name=\"r6\" bitsize=\"32\"/>"
    "       <reg name=\"r7\" bitsize=\"32\"/>"
    "       <reg name=\"r8\" bitsize=\"32\"/>"
    "       <reg name=\"r9\" bitsize=\"32\"/>"
    "       <reg name=\"r10\" bitsize=\"32\"/>"
    "       <reg name=\"r11\" bitsize=\"32\"/>"
    "       <reg name=\"r12\" bitsize=\"32\"/>"
    "       <reg name=\"sp\" bitsize=\"32\" type=\"data_ptr\"/>"
    "       <reg name=\"lr\" bitsize=\"32\"/>"
    "       <reg name=\"pc\" bitsize=\"32\" type=\"code_ptr\"/>"
    "       <reg name=\"xpsr\" bitsize=\"32\" regnum=\"25\"/>"
    "       <reg name=\"control\" bitsize=\"8\" regnum=\"28\" type=\"int\" group=\"general\" />"
    "       <reg name=\"faultmask\" bitsize=\"8\" regnum=\"29\" type=\"int\" group=\"general\" />"
    "       <reg name=\"basepri\" bitsize=\"8\" regnum=\"30\" type=\"int\" group=\"general\" />"
    "       <reg name=\"primask\" bitsize=\"8\" regnum=\"31\" type=\"int\" group=\"general\" />"
    "       <reg name=\"s0\" bitsize=\"32\" regnum=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s1\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s2\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s3\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s4\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s5\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s6\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s7\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s8\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s9\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s10\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s11\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s12\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s13\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s14\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s15\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s16\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s17\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s18\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s19\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s20\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s21\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s22\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s23\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s24\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s25\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s26\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s27\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s28\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s29\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s30\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"s31\" bitsize=\"32\" type=\"float\" group=\"float\" />"
    "       <reg name=\"fpscr\" bitsize=\"32\" type=\"int\" group=\"float\" />"
    "   </feature>"
    // GDB uses msp and psp to unwind an exception frame from the stack that was
    // active before the exception only if they are part of the m-system feature.
    "   <feature name=\"org.gnu.gdb.arm.m-system\">"
    "       <reg name=\"msp\" bitsize=\"32\" regnum=\"26\" type=\"data_ptr\" group=\"general\" />"
    "       <reg name=\"psp\" bitsize=\"32\" regnum=\"27\" type=\"data_ptr\" group=\"general\" />"
    "   </feature>"
    "</target>";

#define MEMORY_MAP_SIZE 4096 // buffer of make_memory_map(); the longest map has less than 2000 characters

/**
  * @brief  Private Helper Function
  *         Append a region to a gdb memory map.
  * @param  map    Memory map, a string in a buffer of MEMORY_MAP_SIZE bytes
  * @param  type   "ram" or "rom"
  * @param  start  Start address of the region
  * @param  length Length of the region in bytes
  * @retval None
  */
static void add_region(char *map, const char *type, uint32_t start, uint32_t length) {
    size_t used = strlen(map);

    snprintf(map + used, MEMORY_MAP_SIZE - used,
             "  <memory type=\"%s\" start=\"0x%08x\" length=\"0x%x\"/>", type, start, length);
}

/**
  * @brief  Private Helper Function
  *         Append the regions of memory_map_regions[] of the connected chip that start
  *         in an address range.
  * @param  sl    Pointer to the stlink context
  * @param  map   Memory map, a string in a buffer of MEMORY_MAP_SIZE bytes
  * @param  first First address of the range
  * @param  last  Last address of the range
  * @retval Number of regions appended
  */
static uint32_t add_regions(stlink_t *sl, char *map, uint32_t first, uint32_t last) {
    uint32_t count = 0;

    for(size_t i = 0; i < sizeof(memory_map_regions) / sizeof(memory_map_regions[0]); i++) {
        const struct memory_map_region *region = &memory_map_regions[i];

        if(region->chip_id == stlink_get_chip_id(sl) && region->start >= first && region->start <= last) {
            add_region(map, region->type, region->start,
                       region->length ? region->length : stlink_get_flash_size(sl));
            count++;
        }
    }

    return (count);
}

/**
  * @brief  Private Helper Function
  *         Append a range of the flash memory as regions to a gdb memory map.
  * @param  sl     Pointer to the stlink context
  * @param  map    Memory map, a string in a buffer of MEMORY_MAP_SIZE bytes
  * @param  addr   Start address of the range
  * @param  length Length of the range in bytes
  * @retval None
  * @note   The block sizes come from stlink_calculate_pagesize(), so the regions
  *         follow the flash size and the bank mode of the connected chip instead
  *         of a fixed layout. Neighbouring blocks of equal size form one region.
  * @note   stlink_calculate_pagesize() stores the size of the last block in
  *         stlink_t::flash_pgsz; the previous value is restored with
  *         stlink_set_flash_pagesize().
  */
static void add_flash_regions(stlink_t *sl, char *map, uint32_t addr, uint32_t length) {
    uint32_t pgsz = stlink_get_flash_pagesize(sl); // stlink_calculate_pagesize() overwrites it
    uint32_t end = addr + length;
    uint32_t used = (uint32_t) strlen(map);

    while (addr < end) {
        uint32_t start = addr;
        uint32_t blocksize = stlink_calculate_pagesize(sl, addr);

        if(blocksize == 0) { break; } // unknown layout, do not loop forever

        do {
            addr += blocksize;
        } while (addr < end && stlink_calculate_pagesize(sl, addr) == blocksize);

        if(addr > end) { addr = end; }

        int32_t len = snprintf(map + used, MEMORY_MAP_SIZE - used,
                               "  <memory type=\"flash\" start=\"0x%08x\" length=\"0x%x\">"
                               "    <property name=\"blocksize\">0x%x</property>"
                               "  </memory>",
                               start, addr - start, blocksize);

        if(len < 0 || (uint32_t) len >= MEMORY_MAP_SIZE - used) {
            map[used] = '\0'; // drop the entry that did not fit
            break;
        }

        used += (uint32_t) len;
    }

    // restore; unchanged if no block was calculated (e.g. flash size 0)
    if(stlink_get_flash_pagesize(sl) != pgsz && stlink_set_flash_pagesize(sl, pgsz) != 0) {
        WLOG("Could not restore the flash page size 0x%x\n", pgsz);
    }
}

/**
  * @brief  Build the gdb memory map of the connected chip.
  * @param  sl Pointer to the stlink context
  * @retval Memory map as XML string, allocated with malloc() and freed by main()
  *         when the GDB connection has ended; NULL if out of memory
  * @note   Flash, SRAM and system memory come from the device parameters, read
  *         with the accessor functions of the library, the option bytes as well
  *         if they are a memory address below the SRAM and not a register. All
  *         other regions of a chip are listed in memory_map_regions[]. The order
  *         of the regions is the one of the former map templates.
  * @note   The flash regions follow the sector layout, the flash size and the
  *         bank mode of the connected chip (add_flash_regions()). STM32H74x/H75x
  *         and STM32H7A3/H7B3 with two banks of less than 1 MiB have bank 2 at
  *         STM32_H7_FLASH_BANK2_BASE, not behind bank 1.
  */
char* make_memory_map(stlink_t *sl) {
    char* map = malloc(MEMORY_MAP_SIZE);
    const uint32_t chip_id = stlink_get_chip_id(sl);
    const stm32_addr_t flash_base = stlink_get_flash_base(sl);
    const uint32_t flash_size = stlink_get_flash_size(sl);
    const stm32_addr_t sram_base = stlink_get_sram_base(sl);
    const stm32_addr_t option_base = stlink_get_option_base(sl);

    if(map == NULL) { return (NULL); }

    snprintf(map, MEMORY_MAP_SIZE,
             "<?xml version=\"1.0\"?>"
             "<!DOCTYPE memory-map PUBLIC \"+//IDN gnu.org//DTD GDB Memory Map V1.0//EN\""
             "     \"http://sourceware.org/gdb/gdb-memory-map.dtd\">"
             "<memory-map>");

    // address 0: the region of the table, otherwise code = sram, bootrom or flash; flash is bigger
    if(add_regions(sl, map, 0, 0) == 0) { add_region(map, "rom", 0, flash_size); }

    add_regions(sl, map, 1, MEMORY_MAP_SYSTEM - 1);              // flash alias, CCM RAM, SRAM2
    add_region(map, "ram", sram_base, stlink_get_sram_size(sl)); // SRAM
    add_regions(sl, map, sram_base + 1, 0x3fffffff);             // further RAM

    if((chip_id == STM32_CHIPID_H74xxx || chip_id == STM32_CHIPID_H7Ax) &&
        (stlink_get_chip_flags(sl) & CHIP_F_HAS_DUAL_BANK) && flash_base + flash_size / 2 < STM32_H7_FLASH_BANK2_BASE) {
        add_flash_regions(sl, map, flash_base, flash_size / 2); // bank 2 does not follow bank 1
        add_flash_regions(sl, map, STM32_H7_FLASH_BANK2_BASE, flash_size / 2);
    } else {
        add_flash_regions(sl, map, flash_base, flash_size);
    }

    add_region(map, "ram", 0x40000000, 0x1fffffff); // peripheral regs
    add_regions(sl, map, 0x60000000, 0xdfffffff);   // external memory
    add_region(map, "ram", 0xe0000000, 0x1fffffff); // cortex regs
    add_region(map, "rom", stlink_get_system_memory_base(sl), stlink_get_system_memory_size(sl)); // bootrom

    // OTP area and option bytes of the table, otherwise the option bytes of the device parameters
    if(add_regions(sl, map, MEMORY_MAP_SYSTEM, sram_base - 1) == 0 && option_base != 0 && option_base < sram_base) {
        add_region(map, "rom", option_base, stlink_get_option_size(sl));
    }

    snprintf(map + strlen(map), MEMORY_MAP_SIZE - strlen(map), "</memory-map>");
    return (map);
}

#define DATA_WATCH_NUM 4

enum watchfun { WATCHDISABLED = 0, WATCHREAD = 5, WATCHWRITE = 6, WATCHACCESS = 7 };

struct code_hw_watchpoint {
    stm32_addr_t addr;
    uint8_t mask;
    enum watchfun fun;
};

static struct code_hw_watchpoint data_watches[DATA_WATCH_NUM];

static void init_data_watchpoints(stlink_t *sl) {
    uint32_t data;
    DLOG("init watchpoints\n");

    // set TRCENA in debug command to turn on DWT unit
    stlink_read_debug32(sl, STM32_REG_CM3_DEMCR, &data);
    data |= STM32_REG_CM3_DEMCR_TRCENA;
    stlink_write_debug32(sl, STM32_REG_CM3_DEMCR, data);

    // make sure all watchpoints are cleared
    for(int32_t i = 0; i < DATA_WATCH_NUM; i++) {
        data_watches[i].fun = WATCHDISABLED;
        stlink_write_debug32(sl, STM32_REG_CM3_DWT_FUNn(i), 0);
    }
}

/**
  * @brief  Private Helper Function
  *         Set a watchpoint.
  * @param  sl   Pointer to the stlink context
  * @param  wf   Accesses to stop at
  * @param  addr First address
  * @param  len  Number of bytes
  * @retval 0 on success, -1 if no comparator is free or if none can cover the range
  * @note   A comparator covers 2^n bytes from a multiple of 2^n (DDI0403E, DWT_MASKn).
  */
static int32_t add_data_watchpoint(stlink_t *sl, enum watchfun wf, stm32_addr_t addr, uint32_t len) {
    int32_t i = 0;
    uint32_t mask, dummy;

    // computer mask
    // find a free watchpoint
    // configure

    mask = -1;
    i = len;

    while (i) {
        i >>= 1;
        mask++;
    }

    if((mask != (uint32_t)-1) && (mask < 16) && (len == 1U << mask) && ((addr & (len - 1)) == 0)) {
        for(i = 0; i < DATA_WATCH_NUM; i++) {
            // is this an empty slot ?
            if(data_watches[i].fun == WATCHDISABLED) {
                DLOG("insert watchpoint %d addr %x wf %u mask %u len %d\n", i, addr, wf, mask, len);

                data_watches[i].fun = wf;
                data_watches[i].addr = addr;
                data_watches[i].mask = mask;

                // insert comparator address
                stlink_write_debug32(sl, STM32_REG_CM3_DWT_COMPn(i), addr);

                // insert mask
                stlink_write_debug32(sl, STM32_REG_CM3_DWT_MASKn(i), mask);

                // insert function
                stlink_write_debug32(sl, STM32_REG_CM3_DWT_FUNn(i), wf);

                // just to make sure the matched bit is clear !
                stlink_read_debug32(sl,  STM32_REG_CM3_DWT_FUNn(i), &dummy);
                return (0);
            }
        }
    }

    DLOG("failure: add watchpoints addr %x wf %u len %u\n", addr, wf, len);
    return (-1);
}

static int32_t delete_data_watchpoint(stlink_t *sl, stm32_addr_t addr) {
    int32_t i;

    for(i = 0; i < DATA_WATCH_NUM; i++) {
        if((data_watches[i].addr == addr) && (data_watches[i].fun != WATCHDISABLED)) {
            DLOG("delete watchpoint %d addr %x\n", i, addr);

            data_watches[i].fun = WATCHDISABLED;
            stlink_write_debug32(sl, STM32_REG_CM3_DWT_FUNn(i), 0);

            return (0);
        }
    }

    DLOG("failure: delete watchpoint addr %x\n", addr);

    return (-1);
}

static int32_t code_break_num;
static int32_t code_break_rev;
#define CODE_BREAK_NUM_MAX 15
#define CODE_BREAK_LOW     0x01
#define CODE_BREAK_HIGH    0x02
#define CODE_BREAK_REMAP   0x04
#define CODE_BREAK_REV_V1  0x00
#define CODE_BREAK_REV_V2  0x01

struct code_hw_breakpoint {
    stm32_addr_t addr;
    int32_t type;
};

static struct code_hw_breakpoint code_breaks[CODE_BREAK_NUM_MAX];

/**
  * @brief  Enable the flash patch and breakpoint unit and clear all hardware breakpoints.
  * @param  sl Pointer to the stlink context
  * @retval None
  * @note   The number of comparators and the revision of the unit are taken
  *         from FP_CTRL. The values are passed as parameters of
  *         stlink_write_debug32() and stlink_read_debug32(); stlink_t::q_buf is
  *         not used.
  */
static void init_code_breakpoints(stlink_t *sl) {
    uint32_t val;
    stlink_write_debug32(sl, STM32_REG_CM3_FP_CTRL, 0x03 /* KEY | ENABLE */);
    stlink_read_debug32(sl, STM32_REG_CM3_FP_CTRL, &val);
    code_break_num = ((val >> 4) & 0xf);
    code_break_rev = ((val >> 28) & 0xf);

    ILOG("Found %i hw breakpoint registers\n", code_break_num);

    stlink_read_debug32(sl, STM32_REG_CM3_CPUID, &val);
    if(((val>>4) & 0xFFF) == 0xC27) {
        // Cortex-M7 can have locked to write FP_* registers
        // IHI0029D, p. 48, Lock Access Register
        stlink_write_debug32(sl, STM32_REG_CM7_FP_LAR, STM32_REG_CM7_FP_LAR_KEY);
    }

    for(int32_t i = 0; i < code_break_num; i++) {
        code_breaks[i].type = 0;
        stlink_write_debug32(sl, STM32_REG_CM3_FP_COMPn(i), 0);
    }
}

/**
  * @brief  Private Helper Function
  *         Get the entry of code_breaks[] for an instruction.
  * @param  addr Address of the instruction
  * @retval Address of the comparator and type of the breakpoint
  * @note   A comparator of version 1 covers a word: one bit of the type for each halfword.
  */
static struct code_hw_breakpoint code_breakpoint(stm32_addr_t addr) {
    if(code_break_rev == CODE_BREAK_REV_V1) {
        return ((struct code_hw_breakpoint) { addr & ~3U, (addr & 0x2) ? CODE_BREAK_HIGH : CODE_BREAK_LOW });
    }

    return ((struct code_hw_breakpoint) { addr, CODE_BREAK_REMAP });
}

/**
  * @brief  Private Helper Function
  *         Tell whether GDB has set a breakpoint at an address.
  * @param  addr Address of the instruction
  * @retval 1 if a breakpoint is set, 0 otherwise
  */
static int32_t has_breakpoint(stm32_addr_t addr) {
    const struct code_hw_breakpoint wanted = code_breakpoint(addr);

    for(int32_t i = 0; i < code_break_num; i++) {
        if(code_breaks[i].addr == wanted.addr && (code_breaks[i].type & wanted.type)) { return (1); }
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Set or remove a hardware breakpoint.
  * @param  sl   Pointer to the stlink context
  * @param  addr Address of the instruction
  * @param  set  1 to set, 0 to remove the breakpoint
  * @retval 0 on success (also if there is no breakpoint to remove), -1 if the address is odd or
  *         outside of the code region (below 0x20000000) version 1 is limited to, or if all
  *         comparators are in use
  */
static int32_t update_code_breakpoint(stlink_t *sl, stm32_addr_t addr, int32_t set) {
    const struct code_hw_breakpoint wanted = code_breakpoint(addr);
    uint32_t mask;
    int32_t id = -1;

    if((addr & 1) || (code_break_rev == CODE_BREAK_REV_V1 && addr >= 0x20000000)) {
        ELOG("update_code_breakpoint: no breakpoint possible at address %08x\n", addr);
        return (-1);
    }

    for(int32_t i = 0; i < code_break_num; i++) {
        if(code_breaks[i].type != 0 && code_breaks[i].addr == wanted.addr) {
            id = i;
            break;
        }

        if(set && id == -1 && code_breaks[i].type == 0) { id = i; } // the first free one
    }

    if(id == -1) {
        if(set) {
            return (-1); // free slot not found
        } else {
            return (0); // breakpoint is already removed
        }
    }

    struct code_hw_breakpoint* bp = &code_breaks[id];
    bp->addr = wanted.addr;
    if(set) {
        bp->type |= wanted.type;
    } else {
        bp->type &= ~wanted.type;
    }

    // DDI0403E, p. 759, FP_COMPn register description
    mask = ((uint32_t) (bp->type & 0x03) << 30) | bp->addr | 1;

    if(bp->type == 0) {
        DLOG("clearing hw break %d\n", id);
        stlink_write_debug32(sl, STM32_REG_CM3_FP_COMPn(id), 0);
    } else {
        DLOG("setting hw break %d at %08x (%d)\n", id, bp->addr, bp->type);
        DLOG("reg %08x \n", mask);
        stlink_write_debug32(sl, STM32_REG_CM3_FP_COMPn(id), mask);
    }

    return (0);
}


struct flash_block {
    stm32_addr_t addr;
    uint32_t length;
    uint8_t*     data;

    struct flash_block* next;
};

static struct flash_block* flash_root;

/**
  * @brief  Add an erased block of the flash to the list of blocks to program (vFlashErase).
  * @param  addr   Start address of the block, must be page aligned
  * @param  length Length of the block, a multiple of the page size
  * @param  sl     Pointer to the stlink context
  * @retval 0 on success, -1 if the block is outside the flash or not page aligned,
  *         the page size is unknown or the block cannot be allocated
  * @note   Base address and size of the flash are read with stlink_get_flash_base()
  *         and stlink_get_flash_size(), the page size at @p addr with
  *         stlink_calculate_pagesize(). A page size of 0 is rejected
  *         before the alignment check divides by it. The bounds are compared as
  *         offsets, so that a block whose end address exceeds 32 bit is rejected.
  */
static int32_t flash_add_block(stm32_addr_t addr, uint32_t length, stlink_t *sl) {
    const stm32_addr_t flash_base = stlink_get_flash_base(sl);
    const uint32_t flash_size = stlink_get_flash_size(sl);

    if(addr < flash_base || addr - flash_base > flash_size || length > flash_size - (addr - flash_base)) {
        ELOG("flash_add_block: incorrect bounds\n");
        return (-1);
    }

    const uint32_t pagesize = stlink_calculate_pagesize(sl, addr);

    if(pagesize == 0) {
        ELOG("flash_add_block: flash page size unknown\n");
        return (-1);
    }

    if(addr % pagesize != 0 || length % pagesize != 0) {
        ELOG("flash_add_block: unaligned block\n");
        return (-1);
    }

    struct flash_block* new = malloc(sizeof(struct flash_block));
    uint8_t* data = malloc(length > 0 ? length : 1);

    if(new == NULL || data == NULL) {
        ELOG("flash_add_block: out of memory\n");
        free(data);
        free(new);
        return (-1);
    }

    new->next   = flash_root;
    new->addr   = addr;
    new->length = length;
    new->data   = data;
    memset(new->data, stlink_get_erased_pattern(sl), length);

    flash_root = new;
    return (0);
}

static int32_t flash_populate(stm32_addr_t addr, uint8_t* data, uint32_t length) {
    uint32_t fit_blocks = 0, fit_length = 0;

    for(struct flash_block* fb = flash_root; fb; fb = fb->next) {
        /*
         * Block: ------X------Y--------
         * Data:            a-----b
         *                a--b
         *            a-----------b
         * Block intersects with data, if:
         *  a < Y && b > x
         */

        uint32_t X = fb->addr, Y = fb->addr + fb->length;
        uint32_t a = addr, b = addr + length;

        if(a < Y && b > X) {
            // from start of the block
            uint32_t start = (a > X ? a : X) - X;
            uint32_t end   = (b > Y ? Y : b) - X;

            memcpy(fb->data + start, data, end - start);

            fit_blocks++;
            fit_length += end - start;
        }
    }

    if(fit_blocks == 0) {
        ELOG("Unfit data block %08x -> %04x\n", addr, length);
        return (-1);
    }

    if(fit_length != length) {
        WLOG("data block %08x -> %04x truncated to %04x\n", addr, length, fit_length);
        WLOG("(this is not an error, just a GDB glitch)\n");
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Erase and program the blocks collected by vFlashErase and vFlashWrite (vFlashDone).
  * @param  sl Pointer to the stlink context
  * @param  st State of st-util (connection mode)
  * @retval 0 on success, -1 if the reset, the erase or the programming fails
  *         or st-util is asked to end
  * @note   The blocks are released in any case. stlink_flashloader_stop() is called after a failed
  *         start or write as well: it locks the flash and restores the DMA and the interrupts.
  */
static int32_t flash_go(stlink_t *sl, st_state_t *st) {
    int32_t error = -1;
    int32_t ret;
    uint32_t pagesize; // of the page that is erased or written
    flash_loader_t fl;

    stlink_target_connect(sl, st->connect_mode);

    /* The flash loader runs from SRAM. The firmware that was running on the target
     * may have set up the MPU to forbid execution from SRAM, which makes the loader
     * fault. With the default connection mode, reset the target and halt the core
     * before its first instruction. */
    if(st->connect_mode == CONNECT_NORMAL) {
        if(stlink_reset(sl, RESET_SOFT_AND_HALT)) {
            ELOG("Failed to reset and halt the core\n");
            goto error;
        }
    } else {
        stlink_force_debug(sl);
    }

    for(struct flash_block* fb = flash_root; fb; fb = fb->next) {
        ILOG("flash_erase: block %08x -> %04x\n", fb->addr, fb->length);

        for(stm32_addr_t page = fb->addr; page < fb->addr + fb->length; page += pagesize) {
            if(gdb_stop_signal) {
                WLOG("Stopped by a signal, the flash is not completely programmed\n");
                goto error;
            }

            pagesize = stlink_calculate_pagesize(sl, page);

            ILOG("flash_erase: page %08x\n", page);
            ret = stlink_erase_flash_page(sl, page);
            if(ret) { goto error; }
        }
    }

    ret = stlink_flashloader_start(sl, &fl);
    if(ret) {
        stlink_flashloader_stop(sl, &fl);
        goto error;
    }

    for(struct flash_block* fb = flash_root; fb; fb = fb->next) {
        ILOG("flash_do: block %08x -> %04x\n", fb->addr, fb->length);

        for(stm32_addr_t page = fb->addr; page < fb->addr + fb->length; page += pagesize) {
            if(gdb_stop_signal) {
                stlink_flashloader_stop(sl, &fl);
                WLOG("Stopped by a signal, the flash is not completely programmed\n");
                goto error;
            }

            uint32_t length = fb->length - (page - fb->addr);

            pagesize = stlink_calculate_pagesize(sl, page);

            ILOG("flash_do: page %08x\n", page);
            uint32_t len = (length > pagesize) ? pagesize : length;
            ret = stlink_flashloader_write(sl, &fl, page, fb->data + (page - fb->addr), len);
            if(ret) {
                stlink_flashloader_stop(sl, &fl);
                goto error;
            }
        }
    }

    stlink_flashloader_stop(sl, &fl);
    stlink_reset(sl, RESET_SOFT_AND_HALT);
    error = 0;

error:

    for(struct flash_block* fb = flash_root, *next; fb; fb = next) {
        next = fb->next;
        free(fb->data);
        free(fb);
    }

    flash_root = NULL;
    return (error);
}

struct cache_level_desc {
    uint32_t nsets;
    uint32_t nways;
    uint32_t log2_nways;
    uint32_t width;
};

struct cache_desc_t {
    uint32_t used;

    // minimal line size in bytes
    uint32_t dminline;
    uint32_t iminline;

    // last level of unification (uniprocessor)
    uint32_t louu;

    struct cache_level_desc icache[7];
    struct cache_level_desc dcache[7];
};

static struct cache_desc_t cache_desc;

// return the smallest R so that V <= (1 << R); not performance critical
static uint32_t ceil_log2(uint32_t v) {
    uint32_t res;

    for(res = 0; (1U << res) < v; res++) {}

    return (res);
}

static void read_cache_level_desc(stlink_t *sl, struct cache_level_desc *desc) {
    uint32_t ccsidr;
    uint32_t log2_nsets;

    stlink_read_debug32(sl, STM32_REG_CM7_CCSIDR, &ccsidr);
    desc->nsets = ((ccsidr >> 13) & 0x3fff) + 1;
    desc->nways = ((ccsidr >> 3) & 0x1ff) + 1;
    desc->log2_nways = ceil_log2 (desc->nways);
    log2_nsets = ceil_log2 (desc->nsets);
    desc->width = 4 + (ccsidr & 7) + log2_nsets;
    ILOG("%08x LineSize: %u, ways: %u, sets: %u (width: %u)\n",
         ccsidr, 4 << (ccsidr & 7), desc->nways, desc->nsets, desc->width);
}

static void init_cache (stlink_t *sl) {
    uint32_t clidr;
    uint32_t ccr;
    uint32_t ctr;
    int32_t i;

    // Check have cache
    stlink_read_debug32(sl, STM32_REG_CM7_CTR, &ctr);
    if((ctr >> 29) != 0x04) {
        cache_desc.used = 0;
        return;
    } else {
        cache_desc.used = 1;
    }
    cache_desc.dminline = 4 << ((ctr >> 16) & 0x0f);
    cache_desc.iminline = 4 << (ctr & 0x0f);

    stlink_read_debug32(sl, STM32_REG_CM7_CLIDR, &clidr);
    cache_desc.louu = (clidr >> 27) & 7;

    stlink_read_debug32(sl, STM32_REG_CM7_CCR, &ccr);
    ILOG("Chip clidr: %08x, I-Cache: %s, D-Cache: %s\n",
         clidr, ccr & STM32_REG_CM7_CCR_IC ? "on" : "off", ccr & STM32_REG_CM7_CCR_DC ? "on" : "off");
    ILOG(" cache: LoUU: %u, LoC: %u, LoUIS: %u\n",
         (clidr >> 27) & 7, (clidr >> 24) & 7, (clidr >> 21) & 7);
    ILOG(" cache: ctr: %08x, DminLine: %u bytes, IminLine: %u bytes\n", ctr,
         cache_desc.dminline, cache_desc.iminline);

    for(i = 0; i < 7; i++) {
        uint32_t ct = (clidr >> (3 * i)) & 0x07;
        cache_desc.dcache[i].width = 0;
        cache_desc.icache[i].width = 0;

        if(ct == 2 || ct == 3 || ct == 4) { // data
            stlink_write_debug32(sl, STM32_REG_CM7_CSSELR, i << 1);
            ILOG("D-Cache L%d: ", i);
            read_cache_level_desc(sl, &cache_desc.dcache[i]);
        }

        if(ct == 1 || ct == 3) { // instruction
            stlink_write_debug32(sl, STM32_REG_CM7_CSSELR, (i << 1) | 1);
            ILOG("I-Cache L%d: ", i);
            read_cache_level_desc(sl, &cache_desc.icache[i]);
        }
    }
}

static void cache_flush(stlink_t *sl, uint32_t ccr) {
    int32_t level;

    if(ccr & STM32_REG_CM7_CCR_DC) {
        for(level = cache_desc.louu - 1; level >= 0; level--) {
            struct cache_level_desc *desc = &cache_desc.dcache[level];
            uint32_t addr;
            uint32_t max_addr = 1 << desc->width;
            uint32_t way_sh = 32 - desc->log2_nways;

            // D-cache clean by set-ways.
            for(addr = (level << 1); addr < max_addr; addr += cache_desc.dminline) {
                uint32_t way;

                for(way = 0; way < desc->nways; way++) {
                    stlink_write_debug32(sl, STM32_REG_CM7_DCCSW, addr | (way << way_sh));
                }
            }
        }
    }

    // invalidate all I-cache to oPU
    if(ccr & STM32_REG_CM7_CCR_IC) {
        stlink_write_debug32(sl, STM32_REG_CM7_ICIALLU, 0);
    }
}

static int32_t cache_modified;

static void cache_sync(stlink_t *sl) {
    uint32_t ccr;

    if(!cache_desc.used) { return; }

    if(!cache_modified) { return; }

    cache_modified = 0;
    stlink_read_debug32(sl, STM32_REG_CM7_CCR, &ccr);
    if(ccr & (STM32_REG_CM7_CCR_IC | STM32_REG_CM7_CCR_DC)) { cache_flush(sl, ccr); }
}

static uint32_t unhexify(const char *in, char *out, uint32_t out_count) {
    uint32_t i;
    uint32_t c;

    for(i = 0; i < out_count; i++) {
        if(sscanf(in + (2 * i), "%02x", &c) != 1) { return (i); }

        out[i] = (char)c;
    }

    return (i);
}

/**
  * @brief  Private Helper Function
  *         Parse a hexadecimal number of a GDB packet.
  * @param  s     Start of the number, NULL if the field is missing
  * @param  value Receives the number
  * @retval Pointer to the first character behind the number; NULL if @p s is
  *         NULL, does not start with a hex digit or the number does not fit
  *         into 32 bit
  * @note   The caller checks the character behind the number (separator or end
  *         of the packet). strtoull() detects a number wider than 32 bit on
  *         all platforms, unsigned long has 32 bit on Windows.
  */
static char *parse_hex(char *s, uint32_t *value) {
    char *end;
    unsigned long long v;

    if(s == NULL || !isxdigit((unsigned char) *s)) { return (NULL); }

    v = strtoull(s, &end, 16);

    if(v > UINT32_MAX) { return (NULL); }

    *value = (uint32_t) v;
    return (end);
}

/**
  * @brief  Private Helper Function
  *         Parse the fields "addr,length" of a GDB packet.
  * @param  s      Start of the address, NULL if the fields are missing
  * @param  addr   Receives the address
  * @param  length Receives the length
  * @retval Pointer to the first character behind the length; NULL if a field
  *         or the comma is missing or a field is invalid (see parse_hex())
  * @note   Used for the 'm', 'M', 'Z', 'z', 'vFlashErase' and 'qXfer' packets.
  */
static char *parse_addr_length(char *s, uint32_t *addr, uint32_t *length) {
    char *end = parse_hex(s, addr);

    if(end == NULL || *end != ',') { return (NULL); }

    return (parse_hex(end + 1, length));
}

/**
  * @brief  Private Helper Function
  *         Encode data for a reply as binary data of the GDB remote protocol.
  * @param  out Receives the encoded data and a terminating NUL; room for
  *             2 * @p len + 1 characters
  * @param  in  Data to encode, without NUL characters
  * @param  len Number of characters of @p in
  * @retval None
  * @note   '#', '$', '}' and, in replies, '*' are sent as '}' followed by the
  *         character XOR 0x20 (GDB manual, "Binary Data"); gdbserver escapes the
  *         same characters (needs_escaping() in gdbsupport/rsp-low.cc).
  */
static void binary_escape(char *out, const char *in, uint32_t len) {
    for(uint32_t i = 0; i < len; i++) {
        char c = in[i];

        if(c == '#' || c == '$' || c == '}' || c == '*') {
            *out++ = '}';
            c ^= 0x20;
        }

        *out++ = c;
    }

    *out = '\0';
}

/**
  * @brief  Private Helper Function
  *         Reply to a qXfer packet: a part of the memory map or of the target description.
  * @param  st     State of st-util (memory map of the connection)
  * @param  params "object:read:annex:offset,length" of the packet; it is split into its fields
  * @param  bare   The packet is "qXfer" without ':', which is no qXfer request
  * @param  buf    Receives the buffer of a data reply, which the caller frees
  * @retval The reply: the data ("m...", in @p buf), "l" at the end of the data, "E00" (a field is
  *         missing, offset or length invalid, offset beyond the end of the data, out of memory)
  *         or "" for an object that is not supported, as gdbserver
  * @note   The data are escaped as binary data.
  */
static const char *handle_qxfer(st_state_t *st, char *params, bool bare, char **buf) {
    uint32_t addr = 0, length = 0;
    // strsep() leaves params NULL and returns NULL for the following fields if a ':' is missing
    char *type = strsep(&params, ":");
    char *op = strsep(&params, ":");
    char *annex = strsep(&params, ":");
    char *end = parse_addr_length(params, &addr, &length);
    const char *data = NULL;

    if(op != NULL && !strcmp(op, "read")) {
        if(!strcmp(type, "memory-map")) {
            data = st->current_memory_map;
        } else if(!strcmp(type, "features")) {
            data = target_description;
        }
    }

    if(!bare && (op == NULL || (data != NULL && (end == NULL || *end != '\0')))) {
        return ("E00"); // malformed
    } else if(data == NULL) {
        return ("");
    }

    DLOG("Xfer: type:%s;op:%s;annex:%s;addr:%d;length:%d\n", type, op, annex, addr, length);

    uint32_t data_length = (uint32_t) strlen(data);

    if(addr > data_length) { return ("E00"); }

    if(length > data_length - addr) { length = data_length - addr; }

    if(length == 0) { return ("l"); }

    *buf = calloc(1, 2 * (size_t) length + 2); // each byte may need an escape

    if(*buf == NULL) { return ("E00"); }

    (*buf)[0] = 'm';
    binary_escape(*buf + 1, data + addr, length);
    return (*buf);
}

/**
  * @brief  Private Helper Function
  *         Run a monitor command (qRcmd packet).
  * @param  sl     Pointer to the stlink context
  * @param  st     State of st-util (semihosting setting)
  * @param  packet The packet "qRcmd,XX...", the command as hex digits
  * @retval The reply: "OK", "E00" if the command failed, "" for an unknown command; NULL (no
  *         reply) if the buffer for the command cannot be allocated
  */
static const char *handle_rcmd(stlink_t *sl, st_state_t *st, const char *packet) {
    const char *comma = strchr(packet, ','); // Rcmd uses the wrong separator
    const char *params = comma ? comma + 1 : "";
    uint32_t alloc_size = ((uint32_t) strlen(params) / 2) + 1;
    char *cmd = malloc(alloc_size);
    const char *reply = "";
    bool failed = false;

    if(cmd == NULL) {
        DLOG("Rcmd unhexify allocation error\n");
        return (NULL);
    }

    cmd[unhexify(params, cmd, alloc_size - 1)] = 0;

    DLOG("unhexified Rcmd: '%s'\n", cmd);

    if(!strncmp(cmd, "resume", 6)) { // resume
        DLOG("Rcmd: resume\n");
        cache_sync(sl);

        if(stlink_run(sl, RUN_NORMAL)) {
            DLOG("Rcmd: resume failed\n");
            reply = "E00";
        } else {
            reply = "OK";
        }
    } else if(!strncmp(cmd, "halt", 4)) { // halt
        if(stlink_force_debug(sl)) {
            DLOG("Rcmd: halt failed\n");
            reply = "E00";
        } else {
            reply = "OK";
            DLOG("Rcmd: halt\n");
        }
    } else if(!strncmp(cmd, "jtag_reset", 10)) { // jtag_reset
        if(stlink_reset(sl, RESET_HARD)) {
            DLOG("Rcmd: jtag_reset failed with jtag_reset\n");
            failed = true;
        }

        if(stlink_force_debug(sl)) {
            DLOG("Rcmd: jtag_reset failed with force_debug\n");
            failed = true;
        }

        if(!failed) { DLOG("Rcmd: jtag_reset\n"); }

        reply = failed ? "E00" : "OK";
    } else if(!strncmp(cmd, "reset", 5)) { // reset
        if(stlink_force_debug(sl)) {
            DLOG("Rcmd: reset failed with force_debug\n");
            failed = true;
        }

        if(stlink_reset(sl, RESET_SOFT_AND_HALT)) {
            DLOG("Rcmd: reset failed with reset\n");
            failed = true;
        }

        init_code_breakpoints(sl);
        init_data_watchpoints(sl);

        if(!failed) { DLOG("Rcmd: reset\n"); }

        reply = failed ? "E00" : "OK";
    } else if(!strncmp(cmd, "semihosting ", 12)) {
        DLOG("Rcmd: got semihosting cmd '%s'", cmd);
        char *arg = cmd + 12;

        while (isspace((unsigned char) *arg)) { arg++; } // skip whitespaces

        if(!strncmp(arg, "enable", 6) || !strncmp(arg, "1", 1)) {
            st->semihosting = true;
            reply = "OK";
        } else if(!strncmp(arg, "disable", 7) || !strncmp(arg, "0", 1)) {
            st->semihosting = false;
            reply = "OK";
        } else {
            DLOG("Rcmd: unknown semihosting arg: '%s'\n", arg);
        }
    } else {
        DLOG("Rcmd: %s\n", cmd);
    }

    free(cmd);
    return (reply);
}

/**
  * @brief  Private Helper Function
  *         Reply to a query ('q' packet): qSupported, qXfer and qRcmd.
  * @param  sl     Pointer to the stlink context
  * @param  st     State of st-util
  * @param  packet The packet "qName" or "qName:params"
  * @param  buf    Receives the buffer of a qXfer data reply, which the caller frees
  * @retval The reply, "" for a query that is not supported, NULL for no reply (see handle_rcmd())
  */
static const char *handle_query(stlink_t *sl, st_state_t *st, char *packet, char **buf) {
    const char *name = &packet[1];
    size_t name_len = strcspn(name, ":");
    char *params = &packet[1 + name_len]; // the ':' or the end of the packet
    bool bare = (*params == '\0');

    if(name[0] == 'P' || name[0] == 'C' || name[0] == 'L') { return (""); }

    if(!bare) { params++; }

    DLOG("query: %.*s;%s\n", (int) name_len, name, params);

    if(name_len == 9 && !strncmp(name, "Supported", 9)) {
        return ("PacketSize=3fff;qXfer:memory-map:read+;qXfer:features:read+");
    } else if(name_len == 4 && !strncmp(name, "Xfer", 4)) {
        return (handle_qxfer(st, params, bare, buf));
    } else if(!strncmp(name, "Rcmd", 4)) { // "Rcmd,XX...": no ':' behind the name
        return (handle_rcmd(sl, st, packet));
    }

    return ("");
}

/**
  * @brief  Private Helper Function
  *         Reply to a 'v' packet: vFlashErase, vFlashWrite, vFlashDone and vKill.
  * @param  sl       Pointer to the stlink context
  * @param  st       State of st-util (connection mode for vFlashDone)
  * @param  packet   The packet; it is split at the first ':' or ';'
  * @param  length   Length of the packet, the data of vFlashWrite are binary
  * @param  attached Cleared by vKill
  * @retval The reply: "OK", "E00" (malformed packet, block or data not accepted, out of memory),
  *         "E08" (vFlashDone failed) or "" for a packet that is not supported
  */
static const char *handle_v(stlink_t *sl, st_state_t *st, char *packet, uint32_t length, uint32_t *attached) {
    char *params = NULL;
    char *cmdName = strtok_r(packet, ":;", &params) + 1; // vCommand -> Command
    uint32_t addr = 0;

    if(!strcmp(cmdName, "FlashErase")) {
        uint32_t erase_length = 0;
        // "vFlashErase:addr,length"; params is NULL or empty if the fields are missing
        char *end = parse_addr_length(params, &addr, &erase_length);

        DLOG("FlashErase: addr:%08x,len:%04x\n", addr, erase_length);

        return ((end == NULL || *end != '\0' || flash_add_block(addr, erase_length, sl) < 0) ? "E00" : "OK");
    } else if(!strcmp(cmdName, "FlashWrite")) {
        // "vFlashWrite:addr:XX..."; NULL if the address is missing or invalid
        char *data = parse_hex(params, &addr);

        if(data == NULL || *data != ':') { return ("E00"); } // malformed: address or ':' missing

        data++;
        uint32_t data_length = length - (uint32_t) (data - packet);

        // Length of decoded data cannot be more than encoded, as escapes are removed.
        // Additional byte is reserved for alignment fix.
        uint8_t *decoded = calloc(1, data_length + 1);
        uint32_t dec_index = 0;
        bool escape_error = false;

        if(decoded == NULL) { return ("E00"); } // out of memory

        for(uint32_t i = 0; i < data_length; i++) {
            if(data[i] == 0x7d) {
                if(i + 1 == data_length) { // '}' as last byte: the escaped byte is missing
                    escape_error = true;
                    break;
                }

                i++;
                decoded[dec_index++] = data[i] ^ 0x20;
            } else {
                decoded[dec_index++] = data[i];
            }
        }

        // fix alignment
        if(dec_index % 2 != 0) { dec_index++; }

        DLOG("binary packet %d -> %d\n", data_length, dec_index);

        escape_error = escape_error || flash_populate(addr, decoded, dec_index) < 0;
        free(decoded);
        return (escape_error ? "E00" : "OK");
    } else if(!strcmp(cmdName, "FlashDone")) {
        return (flash_go(sl, st) ? "E08" : "OK");
    } else if(!strcmp(cmdName, "Kill")) {
        *attached = 0;
        return ("OK");
    }

    return ("");
}

/**
  * @brief  Private Helper Function
  *         Run the semihosting call the halted core has stopped at, if it has.
  * @param  sl Pointer to the stlink context
  * @retval true if the core has stopped at the BKPT instruction of a semihosting call: the call
  *         is done and the core runs again; false if the core stays halted (another reason of
  *         the halt, a breakpoint of GDB at the instruction, registers or instruction not readable)
  * @note   The instruction at PC is read with stlink_read_mem(), which logs a failed read at
  *         debug level only, so it is logged as an error here.
  */
static bool semihosting_call(stlink_t *sl) {
    struct stlink_reg reg;
    uint8_t insn[2];

    if(stlink_read_all_regs(sl, &reg)) {
        DLOG("Semihost: read_all_regs failed\n");
        return (false); // reg holds no values
    }

    const stm32_addr_t pc = reg.r[15];

    if(stlink_read_mem(sl, pc, insn, sizeof(insn)) != 0) {
        ELOG("Failed to read %u bytes from %#010x\n", (uint32_t) sizeof(insn), pc);
        DLOG("Semihost: cannot read instructions at: 0x%08x\n", pc);
        return (false);
    }

    if(insn[0] != 0xAB || insn[1] != 0xBE || has_breakpoint(pc)) { return (false); } // BKPT 0xAB, little endian

    if(gdb_stop_signal) { return (false); }
    if(do_semihosting(sl, reg.r[0], reg.r[1], &reg.r[0])) { DLOG("Semihost: do_semihosting failed\n"); }

    // write return value
    if(stlink_write_reg(sl, reg.r[0], 0)) { DLOG("Semihost: write_reg failed for return value\n"); }

    // jump over the break instruction
    if(stlink_write_reg(sl, reg.r[15] + 2, 15)) { DLOG("Semihost: write_reg failed for jumping over break\n"); }

    // continue execution
    cache_sync(sl);

    if(stlink_run(sl, RUN_NORMAL)) { DLOG("Semihost: continue execution failed with stlink_run\n"); }

    return (true);
}

/**
  * @brief  Private Helper Function
  *         Resume the core ('c' packet) and wait until it halts or GDB sends an interrupt.
  * @param  sl     Pointer to the stlink context
  * @param  st     State of st-util (semihosting setting)
  * @param  client Socket of the GDB connection
  * @retval The reply "S05" (TRAP), NULL if the connection is lost or a stop is requested
  * @note   With semihosting enabled, a core that halts at a semihosting call is resumed after
  *         the call (semihosting_call()).
  */
static const char *handle_continue(stlink_t *sl, st_state_t *st, SOCKET client) {
    cache_sync(sl);

    if(stlink_run(sl, RUN_NORMAL)) { DLOG("Semihost: run failed\n"); }

    while (1) {
        if(gdb_stop_signal) { return (NULL); }

        int32_t status = gdb_check_for_interrupt(client);

        if(status < 0) {
            if(!gdb_stop_signal) { ELOG("cannot check for int: %d\n", status); }
            return (NULL);
        }

        if(status == 1) {
            stlink_force_debug(sl);
            break;
        }

        if(stlink_status(sl)) { DLOG("Semihost: status failed\n"); }

        if(stlink_get_core_state(sl) == TARGET_HALTED && (!st->semihosting || !semihosting_call(sl))) { break; }

        usleep(100000);
    }

    return ("S05");
}

/**
  * @brief  Private Helper Function
  *         Reverse the bytes of a register value: the packets hold a register as the hex digits
  *         of its bytes in the order of the target (little endian).
  * @param  value Value
  * @retval Value with the bytes in reverse order
  */
static uint32_t swap_bytes(uint32_t value) {
    return ((value << 24) | ((value & 0xff00) << 8) | ((value >> 8) & 0xff00) | (value >> 24));
}

#define REGS_REPLY_SIZE (16 * 8 + 1) // reply to 'g': r0 to r15 with 8 hex digits each

/**
  * @brief  Private Helper Function
  *         Read the core registers r0 to r15 ('g' packet).
  * @param  sl    Pointer to the stlink context
  * @param  reply Receives the reply, a buffer of REGS_REPLY_SIZE characters
  * @retval @p reply
  * @note   The registers are zero if they cannot be read.
  */
static const char *handle_read_registers(stlink_t *sl, char *reply) {
    struct stlink_reg regp;

    memset(&regp, 0, sizeof(regp));

    if(stlink_read_all_regs(sl, &regp)) { DLOG("g packet: read_all_regs failed\n"); }

    for(int32_t i = 0; i < 16; i++) {
        snprintf(&reply[i * 8], 9, "%08x", swap_bytes(regp.r[i]));
    }

    return (reply);
}

/**
  * @brief  Private Helper Function
  *         Read one register ('p' packet).
  * @param  sl     Pointer to the stlink context
  * @param  packet The packet "p n", the register number as given by target_description
  * @param  reply  Receives the value, a buffer of at least 9 characters
  * @retval @p reply, or "E00" for a malformed packet or an unknown register
  * @note   The reply has two hex digits per byte of the register as given by
  *         target_description (control, faultmask, basepri, primask: 8 bit); GDB copies it
  *         into a buffer of that size. The register is zero if it cannot be read.
  */
static const char *handle_read_register(stlink_t *sl, char *packet, char *reply) {
    struct stlink_reg regp;
    uint32_t id = 0;
    char *end = parse_hex(&packet[1], &id);
    uint32_t value = 0;
    bool reg_8bit = false;
    bool known = true;
    int32_t ret = 1;

    memset(&regp, 0, sizeof(regp));

    if(end == NULL || *end != '\0') {
        known = false; // malformed: register number missing or invalid
    } else if(id < 16) {
        ret = stlink_read_reg(sl, id, &regp);
        value = swap_bytes(regp.r[id]);
    } else if(id == 0x19) {
        ret = stlink_read_reg(sl, 16, &regp);
        value = swap_bytes(regp.xpsr);
    } else if(id == 0x1A) {
        ret = stlink_read_reg(sl, 17, &regp);
        value = swap_bytes(regp.main_sp);
    } else if(id == 0x1B) {
        ret = stlink_read_reg(sl, 18, &regp);
        value = swap_bytes(regp.process_sp);
    } else if(id >= 0x1C && id <= 0x1F) {
        ret = stlink_read_unsupported_reg(sl, id, &regp);
        const uint8_t special[] = { regp.control, regp.faultmask, regp.basepri, regp.primask };
        value = special[id - 0x1C];
        reg_8bit = true;
    } else if(id >= 0x20 && id < 0x40) {
        ret = stlink_read_unsupported_reg(sl, id, &regp);
        value = swap_bytes(regp.s[id - 0x20]);
    } else if(id == 0x40) {
        ret = stlink_read_unsupported_reg(sl, id, &regp);
        value = swap_bytes(regp.fpscr);
    } else {
        known = false;
    }

    if(ret) { DLOG("p packet: could not read register with id %u\n", id); }

    if(!known) { return ("E00"); }

    if(reg_8bit) {
        snprintf(reply, 3, "%02x", value);
    } else {
        snprintf(reply, 9, "%08x", value);
    }

    return (reply);
}

/**
  * @brief  Private Helper Function
  *         Write one register ('P' packet).
  * @param  sl     Pointer to the stlink context
  * @param  packet The packet "P n...=r...", the register number as given by target_description
  * @retval The reply: "OK", or "E00" for a malformed packet, an unknown register or a failed write
  * @note   A failed write of control to fpscr (0x1C to 0x40) is only logged: an ST-LINK/V1 cannot
  *         write them, and GDB writes all registers back after a function call ("print f()").
  */
static const char *handle_write_register(stlink_t *sl, char *packet) {
    struct stlink_reg regp;
    uint32_t reg = 0, value = 0;
    // NULL if a field or the '=' is missing
    char *s_value = parse_hex(&packet[1], &reg);
    char *end = (s_value != NULL && *s_value == '=') ? parse_hex(s_value + 1, &value) : NULL;
    int32_t ret = 1;

    if(end == NULL || *end != '\0') { return ("E00"); } // malformed: register number or value missing or invalid

    if(reg < 16) {
        ret = stlink_write_reg(sl, swap_bytes(value), reg);
    } else if(reg >= 0x19 && reg <= 0x1B) { // xpsr, msp, psp: registers 16 to 18 of the ST-LINK
        ret = stlink_write_reg(sl, swap_bytes(value), reg - 0x19 + 16);
    } else if(reg >= 0x1C && reg <= 0x40) { // control, faultmask, basepri, primask, s0 to s31, fpscr
        if(stlink_write_unsupported_reg(sl, swap_bytes(value), reg, &regp)) {
            DLOG("P packet: stlink_write_unsupported_reg failed with reg %u\n", reg);
        }

        return ("OK");
    }

    if(ret) { DLOG("P packet: could not write register with id %u\n", reg); }

    return (ret ? "E00" : "OK");
}

/**
  * @brief  Private Helper Function
  *         Write the core registers r0 to r15 ('G' packet).
  * @param  sl     Pointer to the stlink context
  * @param  packet The packet "G XX...": 8 hex digits per register, the layout of the reply to 'g'
  * @retval The reply: "OK", or "E00" for a packet that is too short or a failed write
  */
static const char *handle_write_registers(stlink_t *sl, const char *packet) {
    if(strlen(&packet[1]) < 16 * 8) { return ("E00"); } // malformed: would read beyond the end of the packet

    for(int32_t i = 0; i < 16; i++) {
        char str[9] = {0};
        memcpy(str, &packet[1 + i * 8], 8);
        uint32_t reg = (uint32_t) strtoul(str, NULL, 16);

        if(stlink_write_reg(sl, swap_bytes(reg), i)) {
            DLOG("G packet: could not write register with id %d\n", i);
            return ("E00");
        }
    }

    return ("OK");
}

/**
  * @brief  Private Helper Function
  *         Read target memory ('m' packet).
  * @param  sl     Pointer to the stlink context
  * @param  packet The packet "m addr,length"
  * @param  buf    Receives the buffer of the reply, which the caller frees
  * @retval The reply: the data as hex digits (in @p buf), or "E00" for a malformed packet, memory
  *         that is not readable or if out of memory, see
  *         https://sourceware.org/gdb/current/onlinedocs/gdb.html/Standard-Replies.html
  * @note   stlink_read_mem() takes any address and length, reads in blocks of its own and logs a
  *         failed read at debug level only: GDB reads unreadable addresses in normal use (e.g.
  *         above the initial stack pointer). All requested bytes are read, or none.
  */
static const char *handle_read_memory(stlink_t *sl, char *packet, char **buf) {
    stm32_addr_t start = 0;
    uint32_t count = 0;
    // NULL if a field or the comma is missing
    char *end = parse_addr_length(&packet[1], &start, &count);
    uint8_t *data = NULL;
    char *reply = NULL;

    if(end != NULL && *end == '\0' && count <= MEM_READ_MAX_LEN) { data = malloc(count > 0 ? count : 1); }

    if(data != NULL && stlink_read_mem(sl, start, data, count) == 0) { reply = calloc(1, count * 2 + 1); }

    if(reply != NULL) {
        for(uint32_t i = 0; i < count; i++) {
            reply[i * 2 + 0] = hex[data[i] >> 4];
            reply[i * 2 + 1] = hex[data[i] & 0xf];
        }
    }

    free(data);
    *buf = reply;
    return (reply != NULL ? reply : "E00");
}

/**
  * @brief  Private Helper Function
  *         Write target memory ('M' packet).
  * @param  sl     Pointer to the stlink context
  * @param  packet The packet "M addr,length:XX..."
  * @retval The reply: "OK", or "E00" for a malformed packet (also data that do not match the
  *         length), a failed transfer or if out of memory
  * @note   stlink_write_mem() takes any address and length, writes whole words with 32 bit and
  *         the bytes around them with 8 bit accesses, in blocks of at most 1 KiB, and stops at
  *         the first failed transfer. The buffer has half the length of the data field of the
  *         received packet, so no other limit of the length is needed.
  */
static const char *handle_write_memory(stlink_t *sl, char *packet) {
    stm32_addr_t start = 0;
    uint32_t count = 0;
    // NULL if a field or the comma is missing
    char *hexdata = parse_addr_length(&packet[1], &start, &count);
    const char *reply = "OK";

    // two hex digits per byte: shorter data would be read beyond the end of the packet
    if(hexdata == NULL || *hexdata != ':' || strlen(hexdata + 1) % 2 != 0 || strlen(hexdata + 1) / 2 != count) {
        return ("E00");
    }

    hexdata++;
    uint8_t *data = malloc(count > 0 ? count : 1);

    if(data != NULL) {
        for(uint32_t i = 0; i < count; i++) {
            char hextmp[3] = { hexdata[i * 2], hexdata[i * 2 + 1], 0 };
            data[i] = (uint8_t) strtoul(hextmp, NULL, 16);
        }
    }

    if(data == NULL || stlink_write_mem(sl, start, data, count) != 0) { reply = "E00"; }

    if(count > 0) { cache_modified = 1; } // also after a failed write: a part may have been written

    free(data);
    return (reply);
}

/**
  * @brief  Private Helper Function
  *         Insert or remove a hardware breakpoint or a watchpoint ('Z' and 'z' packets).
  * @param  sl     Pointer to the stlink context
  * @param  packet The packet "Z type,addr,kind[;cond_list][;cmds:...]" (the optional lists are
  *                ignored) or "z type,addr,kind"
  * @retval The reply: "OK", "E00" (malformed packet, no free comparator, a range or an
  *         address that no comparator can cover, no such watchpoint) or
  *         "" for a type that is not supported
  * @note   Type 1 is a hardware breakpoint, the types 2, 3 and 4 are a write, read and access
  *         watchpoint. A breakpoint that cannot be removed is not reported.
  */
static const char *handle_breakpoint(stlink_t *sl, char *packet) {
    static const enum watchfun watch[] = { WATCHWRITE, WATCHREAD, WATCHACCESS };
    const bool insert = (packet[0] == 'Z');
    const char type = packet[1];
    stm32_addr_t addr = 0, len = 0; // len (kind) is not used for removing
    // NULL if a field or a comma is missing
    char *end = (type != '\0' && packet[2] == ',') ? parse_addr_length(&packet[3], &addr, &len) : NULL;
    bool ok = end != NULL && (*end == '\0' || (insert && *end == ';'));

    if(type == '1') {
        ok = ok && (update_code_breakpoint(sl, addr, insert) >= 0 || !insert);
    } else if(type >= '2' && type <= '4') {
        ok = ok && (insert ? add_data_watchpoint(sl, watch[type - '2'], addr, len)
                           : delete_data_watchpoint(sl, addr)) >= 0;
    } else {
        return ("");
    }

    return (ok ? "OK" : "E00");
}

/**
  * @brief  Private Helper Function
  *         Kill request ('k' packet): let the core run and open the ST-LINK again.
  * @param  sl Pointer to the stlink context, which is closed
  * @param  st State of st-util (command line settings)
  * @retval The new stlink context
  * @note   The program ends if the ST-LINK cannot be opened again or the target is unknown.
  */
static stlink_t *handle_kill(stlink_t *sl, st_state_t *st) {
    if(stlink_run(sl, RUN_NORMAL)) { DLOG("Kill: stlink_run failed\n"); }

    if(stlink_exit_debug_mode(sl)) { DLOG("Kill: stlink_exit_debug_mode failed\n"); }

    stlink_close(sl);

    sl = cmdline_open(st->logging_level, st->remote, st->serial, st->connect_mode, st->freq);
    connected_stlink = sl;

    if(sl == NULL || stlink_get_chip_id(sl) == STM32_CHIPID_UNKNOWN) {
        if(sl) {
            stlink_run(sl, RUN_NORMAL);
            stlink_exit_debug_mode(sl);
            stlink_close(sl);
        }
        exit(1);
    }

    if(stlink_force_debug(sl)) { DLOG("Kill: stlink_force_debug failed\n"); }

    init_cache(sl);
    init_code_breakpoints(sl);
    init_data_watchpoints(sl);
    return (sl);
}

/**
  * @brief  Wait for a GDB connection and process its packets until the connection ends.
  * @param  sl Pointer to the stlink context
  * @param  st State of st-util (command line settings, memory map)
  * @retval 1 when st-util is asked to end, a connection cannot be accepted, GDB closes
  *         the connection, a reply cannot be sent or a critical target error occurs
  * @retval -1 if the address is invalid or the TCP port cannot be used, e.g. it is in use
  * @note   Each group of packets has a handler (handle_query() etc.), which returns the
  *         reply: a constant string, the buffer for the registers or a buffer that the
  *         handler allocates and this function frees. NULL means no reply.
  * @note   A malformed packet (a field or separator missing, a number that is
  *         not hexadecimal or wider than 32 bit, 'M' data that do not match the
  *         length, an escape character at the end of 'vFlashWrite' data) and a
  *         qXfer offset beyond the end of the data are answered with the error
  *         reply "E00" and do not access the target. Unsupported packets get the
  *         empty reply.
  * @note   A buffer that cannot be allocated ends the packet with the error
  *         reply "E00" (qXfer, vFlashErase, vFlashWrite, 'm', 'M') or without a
  *         reply (command of qRcmd); a reply that cannot be sent ends the connection.
  * @note   The log message "Listening at *" is kept, whatever the address is: IDE
  *         extensions (e.g. cortex-debug) wait for this text.
  */
int32_t serve(stlink_t *sl, st_state_t *st) {
    SOCKET sock = socket(AF_INET, SOCK_STREAM, 0);

    if(!IS_SOCK_VALID(sock)) {
        perror("socket");
        return (-1);
    }

    uint32_t val = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (char *)&val, sizeof(val));

    struct sockaddr_in serv_addr;
    memset(&serv_addr, 0, sizeof(struct sockaddr_in));
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(st->listen_port);

    if(inet_pton(AF_INET, st->bind_addr, &serv_addr.sin_addr) != 1) {
        ELOG("Invalid address to listen on: %s\n", st->bind_addr);
        close(sock);
        return (-1);
    }

    if(bind(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        perror("bind");
        close(sock);
        return (-1);
    }

    if(listen(sock, 5) < 0) {
        perror("listen");
        close(sock);
        return (-1);
    }

    ILOG("Listening at *:%d (address %s)...\n", st->listen_port, st->bind_addr);

    if(gdb_wait_readable(sock)) {
        if(!gdb_stop_signal) { perror("poll"); }
        close(sock);
        return (1);
    }

    SOCKET client = accept(sock, NULL, NULL);

    if(!IS_SOCK_VALID(client)) {
        if(!gdb_stop_signal) { perror("accept"); }
        close(sock);
        return (1);
    }

    close(sock);

    // '+' and the reply are two small segments: do not wait for the TCP acknowledgement in between
    setsockopt(client, IPPROTO_TCP, TCP_NODELAY, (char *)&val, sizeof(val));

    uint32_t chip_id = stlink_get_chip_id(sl);

    stlink_target_connect(sl, st->connect_mode);
    stlink_force_debug(sl);

    if(stlink_get_chip_id(sl) != chip_id) {
        WLOG("Target has changed!\n");
    }

    init_code_breakpoints(sl);
    init_data_watchpoints(sl);

    init_cache(sl);

    st->current_memory_map = make_memory_map(sl);

    ILOG("GDB connected.\n");

    /*
     * To allow resetting the chip from GDB it is required to emulate attaching
     * and detaching to target.
     */
    uint32_t attached = 1;
    // if a critical error is detected, break from the loop
    bool critical_error = false;

    while (!critical_error && !gdb_stop_signal) {
        char *packet;
        char *buf = NULL;            // reply that a handler has allocated
        char regs[REGS_REPLY_SIZE];  // reply to 'g' and 'p'
        const char *reply = "";      // unsupported packet
        int32_t length = gdb_recv_packet(client, &packet);

        if(length < 0) {
            if(!gdb_stop_signal) { ELOG("cannot recv: %d\n", length); }
            break;
        }

        DLOG("recv: %s\n", packet);

        switch (packet[0]) {
        case 'q':
            reply = handle_query(sl, st, packet, &buf);
            break;
        case 'v':
            reply = handle_v(sl, st, packet, (uint32_t) length, &attached);
            break;
        case 'c':
            reply = handle_continue(sl, st, client);
            critical_error = (reply == NULL);
            break;
        case 's':
            cache_sync(sl);

            if(stlink_step(sl)) {
                // ... having a problem sending step packet
                ELOG("Step: cannot send step request\n");
                reply = "E00";
                critical_error = true; // absolutely critical
            } else {
                reply = "S05"; // TRAP
            }

            break;
        case '?':
            reply = attached ? "S05" /* TRAP */ : "OK"; // stub shall reply OK if not attached
            break;
        case 'g':
            reply = handle_read_registers(sl, regs);
            break;
        case 'p':
            reply = handle_read_register(sl, packet, regs);
            break;
        case 'P':
            reply = handle_write_register(sl, packet);
            break;
        case 'G':
            reply = handle_write_registers(sl, packet);
            break;
        case 'm':
            reply = handle_read_memory(sl, packet, &buf);
            break;
        case 'M':
            reply = handle_write_memory(sl, packet);
            break;
        case 'Z':
        case 'z':
            reply = handle_breakpoint(sl, packet);
            break;
        case '!':
            // enter extended mode which allows restarting. We do support that always.
            // also, set to persistent mode to allow GDB disconnect.
            st->persistent = 1;
            reply = "OK";
            break;
        case 'R':
            // reset the core.
            if(stlink_reset(sl, RESET_SOFT_AND_HALT)) { DLOG("R packet : stlink_reset failed\n"); }

            init_code_breakpoints(sl);
            init_data_watchpoints(sl);
            attached = 1;
            reply = "OK";
            break;
        case 'k':
            // kill request - reset the connection itself
            sl = handle_kill(sl, st);
            reply = NULL; // no response
            break;
        }

        if(reply && !gdb_stop_signal) {
            DLOG("send: %s\n", reply);

            int32_t result = gdb_send_packet(client, reply);

            if(result != 0) {
                if(!gdb_stop_signal) { ELOG("cannot send: %d\n", result); }
                critical_error = true;
            }
        }

        free(buf);
        free(packet);
    }

    close(client);
    return (1);
}
