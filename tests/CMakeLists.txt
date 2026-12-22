###
# Build test executables
###

set(TESTEXEC usb sg_legacy logging progress hw aliases target_info read_mem write_mem error compat)

if (WIN32)
    set(TEST_DEPENDENCY ${STLINK_LIB_STATIC})
else ()
    set(TEST_DEPENDENCY ${STLINK_LIB_SHARED})
endif()

# These tests call library internal functions (STLINK_LOCAL), which the shared
# library does not export: link them against the static library.
set(TESTEXEC_INTERNAL logging progress hw)

# Manual tests, which need an ST-LINK and a target: built, but not run by ctest
# (without hardware they end with exit code 0 and check nothing).
set(TESTEXEC_MANUAL usb sg_legacy)

foreach (test ${TESTEXEC})
    if (test IN_LIST TESTEXEC_INTERNAL)
        set(TEST_LIB ${STLINK_LIB_STATIC})
    else ()
        set(TEST_LIB ${TEST_DEPENDENCY})
    endif()
    add_executable(test-${test} ${test}.c)
    add_dependencies(test-${test} ${TEST_LIB})
    target_link_libraries(test-${test} ${TEST_LIB} ${SSP_LIB})
    if (NOT test IN_LIST TESTEXEC_MANUAL)
        add_test(test-${test} ${CMAKE_BINARY_DIR}/bin/test-${test})
    endif()
endforeach ()

# test-aliases compares the deprecated arg_parse_freq() of the library with the
# copy the tools use instead
target_sources(test-aliases PRIVATE "${CMAKE_SOURCE_DIR}/src/st-common/cmdline.c")
target_include_directories(test-aliases PRIVATE ${CMAKE_SOURCE_DIR}/src/st-common)

# Hardware-free test of the USB enumeration: the libusb functions called by the
# library are replaced by the mock in usb_list.c with the linker option --wrap
# (GNU ld, gold, lld). This works with the static library only, and not with
# the Apple and Windows linkers. The wrapped functions are defined in shared
# libraries (libusb, C library), outside of the code link time optimization
# sees, as --wrap requires with -flto (see test-st-flash).
if (NOT WIN32 AND NOT APPLE)
    set(USB_LIST_WRAPPED_FUNCTIONS
        calloc
        libusb_init libusb_exit libusb_set_option
        libusb_get_device_list libusb_free_device_list libusb_get_device_descriptor
        libusb_get_bus_number libusb_get_device_address libusb_get_port_numbers
        libusb_open libusb_close libusb_control_transfer libusb_get_string_descriptor_ascii
        libusb_kernel_driver_active libusb_detach_kernel_driver
        libusb_get_configuration libusb_set_configuration libusb_claim_interface
        libusb_bulk_transfer libusb_clear_halt
        )
    add_executable(test-usb-list usb_list.c)
    add_dependencies(test-usb-list ${STLINK_LIB_STATIC})
    target_link_libraries(test-usb-list ${STLINK_LIB_STATIC} ${SSP_LIB})
    foreach (function ${USB_LIST_WRAPPED_FUNCTIONS})
        target_link_options(test-usb-list PRIVATE "LINKER:--wrap=${function}")
    endforeach ()
    add_test(test-usb-list ${CMAKE_BINARY_DIR}/bin/test-usb-list)

    # Hardware-free test of the memory commands of the libusb backend (repetition
    # after a WAIT status): libusb_bulk_transfer() and usleep() are replaced by the
    # mocks in usb_mem.c, in the same way.
    add_executable(test-usb-mem usb_mem.c)
    add_dependencies(test-usb-mem ${STLINK_LIB_STATIC})
    target_link_libraries(test-usb-mem ${STLINK_LIB_STATIC} ${SSP_LIB})
    target_link_options(test-usb-mem PRIVATE "LINKER:--wrap=libusb_bulk_transfer" "LINKER:--wrap=usleep")
    add_test(test-usb-mem ${CMAKE_BINARY_DIR}/bin/test-usb-mem)
endif ()

# Hardware-free test of the DAP register access (stlink_read_dap_reg(),
# stlink_write_dap_reg()): the mock in dap_reg.c emulates one ST-LINK at the
# libusb level, linked with --wrap as test-usb-list.
if (NOT WIN32 AND NOT APPLE)
    set(DAP_REG_WRAPPED_FUNCTIONS
        libusb_init libusb_exit libusb_set_option
        libusb_get_device_list libusb_free_device_list libusb_get_device_descriptor
        libusb_get_bus_number libusb_get_device_address
        libusb_open libusb_close libusb_control_transfer libusb_get_string_descriptor_ascii
        libusb_kernel_driver_active libusb_get_configuration libusb_claim_interface
        libusb_bulk_transfer
        )
    add_executable(test-dap-reg dap_reg.c)
    add_dependencies(test-dap-reg ${STLINK_LIB_STATIC})
    target_link_libraries(test-dap-reg ${STLINK_LIB_STATIC} ${SSP_LIB})
    foreach (function ${DAP_REG_WRAPPED_FUNCTIONS})
        target_link_options(test-dap-reg PRIVATE "LINKER:--wrap=${function}")
    endforeach ()
    add_test(test-dap-reg ${CMAKE_BINARY_DIR}/bin/test-dap-reg)
endif ()

# Hardware-free test of the transport of the libusb backend (mass storage
# framing of the ST-LINK/V1, trace read): libusb_bulk_transfer() is replaced by
# the mock in usb_transport.c, linked with --wrap as test-usb-list.
if (NOT WIN32 AND NOT APPLE)
    add_executable(test-usb-transport usb_transport.c)
    add_dependencies(test-usb-transport ${STLINK_LIB_STATIC})
    target_link_libraries(test-usb-transport ${STLINK_LIB_STATIC} ${SSP_LIB})
    target_link_options(test-usb-transport PRIVATE "LINKER:--wrap=libusb_bulk_transfer")
    add_test(test-usb-transport ${CMAKE_BINARY_DIR}/bin/test-usb-transport)
endif ()

# Hardware-free test of the request dispatch of st-server with a backend whose
# members are all NULL; the client side is a socket pair (POSIX).
if (NOT WIN32)
    add_executable(test-remote-serve remote_serve.c)
    add_dependencies(test-remote-serve ${TEST_DEPENDENCY})
    target_link_libraries(test-remote-serve ${TEST_DEPENDENCY} ${SSP_LIB})
    add_test(test-remote-serve ${CMAKE_BINARY_DIR}/bin/test-remote-serve)
endif ()

# Hardware-free test of the semihosting of st-util with a mock backend
add_executable(test-semihosting semihosting.c "${CMAKE_SOURCE_DIR}/src/st-util/semihosting.c")
target_include_directories(test-semihosting PRIVATE ${CMAKE_SOURCE_DIR}/src/st-util)
add_dependencies(test-semihosting ${TEST_DEPENDENCY})
target_link_libraries(test-semihosting ${TEST_DEPENDENCY} ${SSP_LIB})
add_test(test-semihosting ${CMAKE_BINARY_DIR}/bin/test-semihosting)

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
    add_executable(test-st-flash st_flash.c
        "${CMAKE_SOURCE_DIR}/src/st-flash/flash.c" "${CMAKE_SOURCE_DIR}/src/st-flash/flash_opts.c"
        "${CMAKE_SOURCE_DIR}/src/st-common/cmdline.c")
    set_source_files_properties("${CMAKE_SOURCE_DIR}/src/st-flash/flash.c" PROPERTIES
        COMPILE_DEFINITIONS main=st_flash_main
        COMPILE_OPTIONS -Wno-missing-prototypes)
    target_include_directories(test-st-flash PRIVATE ${CMAKE_SOURCE_DIR}/src/st-flash ${CMAKE_SOURCE_DIR}/src/st-common)
    add_dependencies(test-st-flash ${STLINK_LIB_SHARED})
    target_link_libraries(test-st-flash ${STLINK_LIB_SHARED} ${SSP_LIB})
    target_link_options(test-st-flash PRIVATE "LINKER:--wrap=stlink_open_usb")
    # the chip descriptions of the source tree, for the checks that use them
    target_compile_definitions(test-st-flash PRIVATE TEST_CHIPS_DIR="${CMAKE_SOURCE_DIR}/config/chips")
    add_test(test-st-flash ${CMAKE_BINARY_DIR}/bin/test-st-flash)
endif ()

add_executable(test-flash flash.c "${CMAKE_SOURCE_DIR}/src/st-flash/flash_opts.c"
                          "${CMAKE_SOURCE_DIR}/src/st-common/cmdline.c")
target_include_directories(test-flash PRIVATE ${CMAKE_SOURCE_DIR}/src/st-flash ${CMAKE_SOURCE_DIR}/src/st-common)
add_dependencies(test-flash ${TEST_DEPENDENCY})
target_link_libraries(test-flash ${TEST_DEPENDENCY} ${SSP_LIB})
add_test(test-flash ${CMAKE_BINARY_DIR}/bin/test-flash)

# getopt_long() of src/stlink-env/getopt, which the Windows builds of st-util, st-trace and
# st-server use; the test does not use the library and runs on every platform.
add_executable(test-getopt getopt.c "${CMAKE_SOURCE_DIR}/src/stlink-env/getopt/getopt.c")
target_include_directories(test-getopt PRIVATE ${CMAKE_SOURCE_DIR}/src/stlink-env/getopt)
add_test(test-getopt ${CMAKE_BINARY_DIR}/bin/test-getopt)

# Hardware-free test of the option --version of the tools: the version is printed without opening
# an ST-LINK and without loading the chip description files, so the output starts with it and holds
# no error or warning (the exit code is not checked, as an output pattern is given).
foreach (tool st-info st-flash st-util st-trace st-server)
    add_test(NAME test-${tool}-version COMMAND ${tool} --version)
    set_tests_properties(test-${tool}-version PROPERTIES
        PASS_REGULAR_EXPRESSION "^v[0-9]+\\.[0-9]+\\.[0-9]+"
        FAIL_REGULAR_EXPRESSION "ERROR|WARN|unrecognized")
endforeach ()

# Hardware-free tests of the frequency options of st-server and st-trace: the value is parsed
# before an ST-LINK is opened, so an invalid value ends the tool with a message of the parser
# (st-server --freq took any text and multiplied the number by 1000, st-trace did not know -t).
add_test(NAME test-st-server-freq COMMAND st-server --freq=1x)
set_tests_properties(test-st-server-freq PROPERTIES PASS_REGULAR_EXPRESSION "Invalid frequency: 1x")
add_test(NAME test-st-trace-freq COMMAND st-trace -t 1x)
set_tests_properties(test-st-trace-freq PROPERTIES PASS_REGULAR_EXPRESSION "Unknown frequency suffix 'x'")
