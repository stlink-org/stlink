###
# Build test executables
###

if (WIN32)
    set(TEST_LIB ${STLINK_LIB_STATIC})
else ()
    set(TEST_LIB ${STLINK_LIB_SHARED})
endif()

# stlink_add_test(<name> [MANUAL] [LIB <library>] [SOURCES <file>...] [INCLUDES <directory>...] [WRAP <function>...])
# Build test-<name> from <name>.c (with '_' for '-') and SOURCES, and register it with ctest.
# LIB:    library to link; without it the test does not use the library
# WRAP:   functions replaced by the mock __wrap_<function>() of the test with the linker option --wrap
# MANUAL: the test needs an ST-LINK and a target: built, but not run by ctest (without hardware it
#         ends with exit code 0 and checks nothing)
function (stlink_add_test name)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "MANUAL" "LIB" "SOURCES;INCLUDES;WRAP")
    string(REPLACE "-" "_" source ${name})
    add_executable(test-${name} ${source}.c ${ARG_SOURCES})
    target_include_directories(test-${name} PRIVATE ${ARG_INCLUDES})
    target_link_libraries(test-${name} ${ARG_LIB})
    foreach (function ${ARG_WRAP})
        target_link_options(test-${name} PRIVATE "LINKER:--wrap=${function}")
    endforeach ()
    if (NOT ARG_MANUAL)
        add_test(NAME test-${name} COMMAND test-${name})
    endif()
endfunction ()

foreach (test usb sg_legacy)
    stlink_add_test(${test} MANUAL LIB ${TEST_LIB})
endforeach ()

# These tests call library internal functions (STLINK_LOCAL), which the shared
# library does not export: link them against the static library.
foreach (test logging progress hw)
    stlink_add_test(${test} LIB ${STLINK_LIB_STATIC})
endforeach ()

foreach (test target_info read_mem write_mem error compat)
    stlink_add_test(${test} LIB ${TEST_LIB})
endforeach ()

# test-aliases compares the deprecated arg_parse_freq() of the library with the
# copy the tools use instead
stlink_add_test(aliases LIB ${TEST_LIB}
    SOURCES "${CMAKE_SOURCE_DIR}/src/st-common/cmdline.c"
    INCLUDES "${CMAKE_SOURCE_DIR}/src/st-common")

# Hardware-free tests of the libusb backend: the libusb functions called by the
# library are replaced by the mock in mock_libusb.c, or by the one of the test,
# with the linker option --wrap (GNU ld, gold, lld). This works with the static
# library only, and not with the Apple and Windows linkers. The wrapped functions
# are defined in shared libraries (libusb, C library), outside of the code link
# time optimization sees, as --wrap requires with -flto (see test-st-flash).
if (NOT WIN32 AND NOT APPLE)
    # USB enumeration; DAP register access: stlink_read_dap_reg(), stlink_write_dap_reg()
    foreach (test usb-list dap-reg)
        stlink_add_test(${test} LIB ${STLINK_LIB_STATIC} SOURCES mock_libusb.c WRAP
            calloc
            libusb_init libusb_exit libusb_set_option
            libusb_get_device_list libusb_free_device_list libusb_get_device_descriptor
            libusb_get_bus_number libusb_get_device_address libusb_get_port_numbers
            libusb_open libusb_close libusb_control_transfer libusb_get_string_descriptor_ascii
            libusb_kernel_driver_active libusb_detach_kernel_driver
            libusb_get_configuration libusb_set_configuration libusb_claim_interface
            libusb_bulk_transfer libusb_clear_halt)
    endforeach ()
    # memory commands: repetition after a WAIT status
    stlink_add_test(usb-mem LIB ${STLINK_LIB_STATIC} WRAP libusb_bulk_transfer usleep)
    # transport: mass storage framing of the ST-LINK/V1, trace read
    stlink_add_test(usb-transport LIB ${STLINK_LIB_STATIC} WRAP libusb_bulk_transfer)
endif ()

# Hardware-free test of the request dispatch of st-server with a backend whose
# members are all NULL; the client side is a socket pair (POSIX).
if (NOT WIN32)
    stlink_add_test(remote-serve LIB ${TEST_LIB})
endif ()

# Hardware-free test of the semihosting of st-util with a mock backend
stlink_add_test(semihosting LIB ${TEST_LIB}
    SOURCES "${CMAKE_SOURCE_DIR}/src/st-util/semihosting.c"
    INCLUDES "${CMAKE_SOURCE_DIR}/src/st-util")

# st-flash's options and the functions of the tools they use
set(ST_FLASH_OPTS "${CMAKE_SOURCE_DIR}/src/st-flash/flash_opts.c" "${CMAKE_SOURCE_DIR}/src/st-common/cmdline.c")
set(ST_FLASH_INCLUDES "${CMAKE_SOURCE_DIR}/src/st-flash" "${CMAKE_SOURCE_DIR}/src/st-common")

# Hardware-free test of st-flash and the flash and file functions: st-flash's
# main() is compiled as st_flash_main(), stlink_open_usb() is replaced by the
# mock target in st_flash.c with the linker option --wrap (GNU ld, gold, lld).
# The wrapped call is made by flash.c, not by the library, so the test links
# the shared library like st-flash: with link time optimization (-flto, e.g.
# from dpkg-buildflags) the definition of a wrapped function must not be in
# the LTO intermediate code, as LTO does not know about --wrap
# (https://sourceware.org/bugzilla/show_bug.cgi?id=31956#c7; up to binutils
# 2.42 the link fails: undefined reference to __wrap_stlink_open_usb).
# The test forks and uses /proc and /dev/full: Linux only.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    stlink_add_test(st-flash LIB ${STLINK_LIB_SHARED} WRAP stlink_open_usb
        SOURCES "${CMAKE_SOURCE_DIR}/src/st-flash/flash.c" ${ST_FLASH_OPTS}
        INCLUDES ${ST_FLASH_INCLUDES})
    set_source_files_properties("${CMAKE_SOURCE_DIR}/src/st-flash/flash.c" PROPERTIES
        COMPILE_DEFINITIONS main=st_flash_main
        COMPILE_OPTIONS -Wno-missing-prototypes)
    # the chip descriptions of the source tree, for the checks that use them
    target_compile_definitions(test-st-flash PRIVATE TEST_CHIPS_DIR="${CMAKE_SOURCE_DIR}/config/chips")
endif ()

stlink_add_test(flash LIB ${TEST_LIB} SOURCES ${ST_FLASH_OPTS} INCLUDES ${ST_FLASH_INCLUDES})

# Hardware-free test of the GDB server of st-util: main() is compiled as st_util_main(), the
# functions of the library that need a real target are replaced by the mock in gdb_server.c.
# --wrap and the shared library as for test-st-flash; the test forks: Linux only.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    stlink_add_test(gdb-server LIB ${STLINK_LIB_SHARED}
        WRAP stlink_open_usb stlink_target_connect stlink_reset stlink_erase_flash_page
            stlink_flashloader_start stlink_flashloader_write stlink_flashloader_stop
        SOURCES "${CMAKE_SOURCE_DIR}/src/st-util/gdb-server.c" "${CMAKE_SOURCE_DIR}/src/st-util/gdb-remote.c"
            "${CMAKE_SOURCE_DIR}/src/st-util/semihosting.c" "${CMAKE_SOURCE_DIR}/src/st-common/cmdline.c"
        INCLUDES "${CMAKE_SOURCE_DIR}/src/st-util" "${CMAKE_SOURCE_DIR}/src/st-common")
    set_source_files_properties("${CMAKE_SOURCE_DIR}/src/st-util/gdb-server.c" PROPERTIES
        COMPILE_DEFINITIONS main=st_util_main
        COMPILE_OPTIONS -Wno-missing-prototypes)
endif ()

# getopt_long() of src/stlink-env/getopt, which the Windows builds of st-util, st-trace and
# st-server use; the test does not use the library and runs on every platform.
stlink_add_test(getopt
    SOURCES "${CMAKE_SOURCE_DIR}/src/stlink-env/getopt/getopt.c"
    INCLUDES "${CMAKE_SOURCE_DIR}/src/stlink-env/getopt")

# Hardware-free test of the option --version of the tools: the version is printed without opening
# an ST-LINK and without loading the chip description files, so the output starts with it and holds
# no error or warning (the exit code is not checked, as an output pattern is given).
foreach (tool st-info st-flash st-util st-trace st-server)
    add_test(NAME test-${tool}-version COMMAND ${tool} --version)
    set_tests_properties(test-${tool}-version PROPERTIES
        PASS_REGULAR_EXPRESSION "^v[0-9]+\\.[0-9]+\\.[0-9]+"
        FAIL_REGULAR_EXPRESSION "ERROR|WARN|unrecognized")
endforeach ()

# st-info sets its log level before it reads the chip description files: no debug output (the
# address of the st-server is not in use, so that no ST-LINK is accessed)
add_test(NAME test-st-info-log COMMAND st-info --serial --remote=127.0.0.1:1)
set_tests_properties(test-st-info-log PROPERTIES
    PASS_REGULAR_EXPRESSION "cannot connect to st-server"
    FAIL_REGULAR_EXPRESSION "DEBUG")

# Hardware-free tests of the frequency options of st-server and st-trace: the value is parsed
# before an ST-LINK is opened, so an invalid value ends the tool with a message of the parser
# (st-server --freq took any text and multiplied the number by 1000, st-trace did not know -t).
add_test(NAME test-st-server-freq COMMAND st-server --freq=1x)
set_tests_properties(test-st-server-freq PROPERTIES PASS_REGULAR_EXPRESSION "Invalid frequency: 1x")
add_test(NAME test-st-trace-freq COMMAND st-trace -t 1x)
set_tests_properties(test-st-trace-freq PROPERTIES PASS_REGULAR_EXPRESSION "Unknown frequency suffix 'x'")
