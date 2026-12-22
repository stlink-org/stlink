###
# Build test executables
###

set(TESTEXEC usb sg_legacy logging progress hw aliases target_info read_mem error)

if (WIN32)
    set(TEST_DEPENDENCY ${STLINK_LIB_STATIC})
else ()
    set(TEST_DEPENDENCY ${STLINK_LIB_SHARED})
endif()

# These tests call library internal functions (STLINK_LOCAL), which the shared
# library does not export: link them against the static library.
set(TESTEXEC_INTERNAL logging progress hw)

foreach (test ${TESTEXEC})
    if (test IN_LIST TESTEXEC_INTERNAL)
        set(TEST_LIB ${STLINK_LIB_STATIC})
    else ()
        set(TEST_LIB ${TEST_DEPENDENCY})
    endif()
    add_executable(test-${test} ${test}.c)
    add_dependencies(test-${test} ${TEST_LIB})
    target_link_libraries(test-${test} ${TEST_LIB} ${SSP_LIB})
    add_test(test-${test} ${CMAKE_BINARY_DIR}/bin/test-${test})
endforeach ()

# Hardware-free test of the USB enumeration: the libusb functions called by the
# library are replaced by the mock in usb_list.c with the linker option --wrap
# (GNU ld, gold, lld). This works with the static library only, and not with
# the Apple and Windows linkers.
if (NOT WIN32 AND NOT APPLE)
    set(USB_LIST_WRAPPED_FUNCTIONS
        calloc
        libusb_init libusb_exit libusb_set_option
        libusb_get_device_list libusb_free_device_list libusb_get_device_descriptor
        libusb_get_bus_number libusb_get_device_address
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
endif ()

add_executable(test-flash flash.c "${CMAKE_SOURCE_DIR}/src/st-flash/flash_opts.c")
target_include_directories(test-flash PRIVATE ${CMAKE_SOURCE_DIR}/src/st-flash)
add_dependencies(test-flash ${TEST_DEPENDENCY})
target_link_libraries(test-flash ${TEST_DEPENDENCY} ${SSP_LIB})
add_test(test-flash ${CMAKE_BINARY_DIR}/bin/test-flash)
