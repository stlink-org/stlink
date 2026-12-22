###
# General cmake settings
###

cmake_minimum_required(VERSION 3.21)

# Enable modern install destination normalization (fixes CMP0177 warning)
cmake_policy(SET CMP0063 NEW)
if(POLICY CMP0177)
    cmake_policy(SET CMP0177 NEW)
endif()

set(CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake/modules)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


###
# General Project Settings
###

project(stlink C)
set(PROJECT_DESCRIPTION "Open source version of the STMicroelectronics ST-LINK Tools")
include(${CMAKE_MODULE_PATH}/get_version.cmake) # Determine project version

include(GNUInstallDirs) # Define GNU standard installation directories

## Test execution with ctest, for every build type: the test executables (tests/) are built
# in all of them. add_test() generates tests only if enable_testing() has been called, which
# include(CTest) does unless BUILD_TESTING is OFF.
# (https://cmake.org/cmake/help/latest/command/add_test.html)
include(CTest)

# Check operating system
cmake_host_system_information(RESULT OS_NAME QUERY OS_NAME)
message(STATUS "Checking for OS_NAME: ${OS_NAME}")

# Threading support
# pthreads on Unix; on Windows the Win32 API is used directly, so that neither
# PThreads4W (MSVC) nor winpthread (MinGW) has to be found, linked or shipped.
if (WIN32)
    # Nothing to link here: _beginthreadex comes from the CRT, and
    # WaitForSingleObject and CloseHandle from kernel32, both of which MSVC and
    # MinGW link by default. Deliberately no find_package(Threads): with
    # THREADS_PREFER_PTHREAD_FLAG it would pick winpthread on MinGW and add
    # -pthread, restoring the libwinpthread-1.dll dependency.
    set(STLINK_THREAD_LIBRARY "")
else ()
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads REQUIRED)
    set(STLINK_THREAD_LIBRARY Threads::Threads)
endif()

# Set C build flags
if (NOT MSVC)
    include(${CMAKE_MODULE_PATH}/c_flags.cmake)
endif()
# MSVC runtime selection is left to CMAKE_MSVC_RUNTIME_LIBRARY/the toolchain.


###
# Dependencies
###

# Set source and header file variables
set(STLINK_HEADERS)
set(STLINK_SOURCES)

# Subordinate CMakeLists
# for system-specific definitions, external libraries, source and header files
add_subdirectory(src/stlink-env)
include_directories(src/stlink-env)
include_directories(${STLINK_INCLUDE_DIRS})
add_definitions(${STLINK_DEFINITIONS})
add_compile_options(${STLINK_COMPILE_OPTIONS})


###
# Main build process
###

# Set system-specific installation directory for header files
# (type STRING: a relative path given with -D would be made absolute for the type PATH)
if (WIN32)
    set(STLINK_INCLUDE_PATH ${CMAKE_INSTALL_INCLUDEDIR} CACHE STRING "Main include install directory")
else ()
    set(STLINK_INCLUDE_PATH ${CMAKE_INSTALL_INCLUDEDIR}/${PROJECT_NAME} CACHE STRING "Main include install directory")
endif()

# Define include directories to avoid absolute paths for header defines
include_directories(${LIBUSB_INCLUDE_DIR})

# Include directories containing header files
include_directories(src/stlink-lib)
include_directories(inc)                        # contains top-level header files

# Project version file
include_directories(${PROJECT_BINARY_DIR}/inc)  # contains version.h
configure_file("${PROJECT_SOURCE_DIR}/inc/version.h.in"
               "${CMAKE_BINARY_DIR}/inc/version.h")

# Define source- and headerfiles for stlink library
# Header files installed for applications, listed explicitly so that a new
# header is only installed when added here. The platform-specific ones are
# added by src/stlink-env/CMakeLists.txt.
set(STLINK_LIB_HEADERS
    "${CMAKE_SOURCE_DIR}/inc/stlink.h"
    "${CMAKE_SOURCE_DIR}/inc/stlink_api.h"
    "${CMAKE_SOURCE_DIR}/inc/stlink_backend.h"
    "${CMAKE_SOURCE_DIR}/inc/stlink_cmd.h"
    "${CMAKE_SOURCE_DIR}/inc/stlink_error.h"
    "${CMAKE_SOURCE_DIR}/inc/stm32.h"
    "${CMAKE_SOURCE_DIR}/inc/stm32_flash.h"
    "${CMAKE_SOURCE_DIR}/inc/stm32_register.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-env/libusb_settings.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/calculate.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/chipid.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/common_flash.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/flash_loader.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/helper.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/lib_md5.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/logging.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/map_file.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/md5.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/option_bytes.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/progress.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/read_write.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/remote.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/sg_legacy.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/swo_trace.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/usb.h"
    "${CMAKE_BINARY_DIR}/inc/version.h")
# Internal header files, not installed
set(STLINK_LIB_PRIVATE_HEADERS
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/common_flash_internal.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/stlink_error_internal.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/stlink_hw.h"
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/target_internal.h")
list(APPEND STLINK_HEADERS ${STLINK_LIB_HEADERS} ${STLINK_LIB_PRIVATE_HEADERS})

file(GLOB STLINK_LIB_SOURCES
    "${CMAKE_SOURCE_DIR}/src/stlink-lib/*.c")
list(APPEND STLINK_SOURCES ${STLINK_LIB_SOURCES})

# Install library header files, except the internal ones
set(STLINK_INSTALL_HEADERS ${STLINK_HEADERS})
list(REMOVE_ITEM STLINK_INSTALL_HEADERS ${STLINK_LIB_PRIVATE_HEADERS})
install(FILES ${STLINK_INSTALL_HEADERS} DESTINATION ${STLINK_INCLUDE_PATH})

if (MSVC)
    # libusb_settings.h and unistd.h (both installed above) include these,
    # so downstream consumers of stlink-static.lib need them too - v1.8.0
    # shipped them, the vcpkg switch stopped bundling them (issue #2).
    install(FILES "${LIBUSB_INCLUDE_DIR}/libusb.h" DESTINATION "${STLINK_INCLUDE_PATH}/libusb-1.0")
    install(FILES src/stlink-env/getopt/getopt.h DESTINATION ${STLINK_INCLUDE_PATH})
endif()


###
# Shared library
###

# Set library name
set(STLINK_LIB_SHARED ${PROJECT_NAME}-shared)

add_library(${STLINK_LIB_SHARED} SHARED ${STLINK_HEADERS} ${STLINK_SOURCES})

set(STLINK_SHARED_VERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH})
message(STATUS "STLINK_LIB_SHARED: ${STLINK_LIB_SHARED}")
message(STATUS "VERSION: ${STLINK_SHARED_VERSION}")

set_target_properties(${STLINK_LIB_SHARED} PROPERTIES
                        SOVERSION ${PROJECT_VERSION_MAJOR}
                        VERSION ${STLINK_SHARED_VERSION}
                        OUTPUT_NAME ${PROJECT_NAME}
                        DEFINE_SYMBOL STLINK_API_EXPORTS # selects dllexport in stlink_api.h
                        )

# Header files of the installed library, for the exported target (see stlinkTargets.cmake)
target_include_directories(${STLINK_LIB_SHARED} INTERFACE $<INSTALL_INTERFACE:${STLINK_INCLUDE_PATH}>)

# Windows: STLINK_API marks only the public API with __declspec(dllexport), but the
# DLL keeps exporting all functions as before, including the internal ones exported
# by earlier releases.
# MSVC: WINDOWS_EXPORT_ALL_SYMBOLS passes a module definition (.def) file with all
# global symbols of the object files to the linker; other compilers/OSes ignore it.
# (https://cmake.org/cmake/help/latest/prop_tgt/WINDOWS_EXPORT_ALL_SYMBOLS.html)
set_target_properties(${STLINK_LIB_SHARED} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
# MinGW/Cygwin (GNU ld): explicitly exported symbols turn off the automatic export of
# all other global symbols, --export-all-symbols keeps it.
# (https://sourceware.org/binutils/docs/ld/Options.html)
if (MINGW OR CYGWIN)
    target_link_options(${STLINK_LIB_SHARED} PRIVATE "-Wl,--export-all-symbols")
endif()

# Link shared library using modern imported target
if (WIN32)
    target_link_libraries(${STLINK_LIB_SHARED} 
        libusb::libusb
        ${STLINK_THREAD_LIBRARY}
        ${SSP_LIB}
        wsock32
        ws2_32
    )
else ()
    target_link_libraries(${STLINK_LIB_SHARED}
        libusb::libusb
        ${STLINK_THREAD_LIBRARY}
        ${STLINK_RT_LIBRARY}
        ${SSP_LIB}
    )
endif()

# Installation rules for shared library (DLL vs. SO)
if (MSVC)
    # For MSVC:
    # shared libraries (.dll) go to `bin`
    # their Import Libraries (aka: ImpLibs; .lib files) go to `lib`
    install(TARGETS ${STLINK_LIB_SHARED} EXPORT stlinkTargets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            )
else()
    # For non-MSVC:
    # shared libraries go to `lib`
    # Archive destination is set to `lib` as failsafe
    install(TARGETS ${STLINK_LIB_SHARED} EXPORT stlinkTargets
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            )
endif()


###
# Static library
###

# Set library name
set(STLINK_LIB_STATIC ${PROJECT_NAME}-static)
set(STLINK_LIB_STATIC_OUTPUT_NAME ${PROJECT_NAME})
if (MSVC)
    set(STLINK_LIB_STATIC_OUTPUT_NAME ${PROJECT_NAME}-static)
endif()

add_library(${STLINK_LIB_STATIC} STATIC ${STLINK_HEADERS} ${STLINK_SOURCES})

set(STLINK_STATIC_VERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH})
message(STATUS "STLINK_LIB_STATIC: ${STLINK_LIB_STATIC}")
message(STATUS "VERSION: ${STLINK_STATIC_VERSION}")

set_target_properties(${STLINK_LIB_STATIC} PROPERTIES
                        SOVERSION ${PROJECT_VERSION_MAJOR}
                        VERSION ${STLINK_STATIC_VERSION}
                        OUTPUT_NAME ${STLINK_LIB_STATIC_OUTPUT_NAME}
                        )

# Header files of the installed library, for the exported target (see stlinkTargets.cmake)
target_include_directories(${STLINK_LIB_STATIC} INTERFACE $<INSTALL_INTERFACE:${STLINK_INCLUDE_PATH}>)

# Link static library using modern imported target
if (WIN32)
    target_link_libraries(${STLINK_LIB_STATIC}
        libusb::libusb
        ${STLINK_THREAD_LIBRARY}
        ${SSP_LIB}
        wsock32
        ws2_32
    )
else ()
    target_link_libraries(${STLINK_LIB_STATIC}
        libusb::libusb
        ${STLINK_THREAD_LIBRARY}
        ${STLINK_RT_LIBRARY}
        ${SSP_LIB}
    )
endif()

install(TARGETS ${STLINK_LIB_STATIC} EXPORT stlinkTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})


###
# Package configuration files
###

## pkg-config (stlink.pc)
# includedir is the directory holding stlink.h. libusb-1.0 is a private requirement:
# the installed headers include libusb.h, but applications need not link libusb.
# Libs.private lists the other link dependencies of the static library: the thread library
# (CMAKE_THREAD_LIBS_INIT of FindThreads, empty where the C library provides the threads) and rt
# where clock_gettime() needs it (STLINK_RT_LIBRARY); on Windows SSP_LIB, wsock32 and ws2_32
# (Winsock: remote.c, win32_socket.c) as the static library links them (see above).
# prefix:
# - Windows: relative to ${pcfiledir}, the directory pkg-config found the file in, if the file is
#   installed below the prefix; the binary packages (ZIP) can be unpacked anywhere.
# - otherwise: the installation prefix of the install step ($<INSTALL_PREFIX> in install(CODE)),
#   so that it also holds for `cmake --install --prefix`; DESTDIR is not part of it. A relative
#   --prefix is made absolute, the root directory is the empty prefix. The file is configured in
#   two steps: everything but prefix now, prefix at install time. An installation moved as a
#   whole needs `pkg-config --define-prefix`.
# Install directories given as relative paths are below ${prefix}, absolute ones are used verbatim.
set(STLINK_PC_LIBDIR ${CMAKE_INSTALL_LIBDIR})
set(STLINK_PC_INCLUDEDIR ${STLINK_INCLUDE_PATH})
foreach(STLINK_PC_VAR STLINK_PC_LIBDIR STLINK_PC_INCLUDEDIR)
    if (NOT IS_ABSOLUTE "${${STLINK_PC_VAR}}")
        set(${STLINK_PC_VAR} "\${prefix}/${${STLINK_PC_VAR}}") # relative to the installation prefix
    endif()
endforeach()
set(STLINK_PC_LIBS_PRIVATE ${CMAKE_THREAD_LIBS_INIT})
if (STLINK_RT_LIBRARY)
    list(APPEND STLINK_PC_LIBS_PRIVATE "-l${STLINK_RT_LIBRARY}")
endif()
if (WIN32)
    foreach(STLINK_PC_LIB ${SSP_LIB} wsock32 ws2_32)
        if (NOT STLINK_PC_LIB MATCHES "^-") # library names only: -static of SSP_LIB would make the
            list(APPEND STLINK_PC_LIBS_PRIVATE "-l${STLINK_PC_LIB}") # whole application link static
        endif()
    endforeach()
endif()
set(STLINK_PC_LIBS_PRIVATE_FIELD "") # the field is left out if empty
if (STLINK_PC_LIBS_PRIVATE)
    list(JOIN STLINK_PC_LIBS_PRIVATE " " STLINK_PC_LIBS_PRIVATE)
    set(STLINK_PC_LIBS_PRIVATE_FIELD "\nLibs.private: ${STLINK_PC_LIBS_PRIVATE}")
endif()
set(STLINK_PC_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
set(STLINK_PC_PREFIX "@STLINK_PC_PREFIX@") # set at install time
if (WIN32 AND NOT IS_ABSOLUTE "${STLINK_PC_INSTALL_DIR}")
    # One ".." per directory level, e.g. "../.." for lib/pkgconfig
    cmake_path(SET STLINK_PC_PREFIX_PATH NORMALIZE "${CMAKE_INSTALL_PREFIX}")
    cmake_path(ABSOLUTE_PATH STLINK_PC_INSTALL_DIR BASE_DIRECTORY "${STLINK_PC_PREFIX_PATH}" NORMALIZE
               OUTPUT_VARIABLE STLINK_PC_INSTALL_PATH)
    cmake_path(IS_PREFIX STLINK_PC_PREFIX_PATH "${STLINK_PC_INSTALL_PATH}" STLINK_PC_BELOW_PREFIX)
    if (STLINK_PC_BELOW_PREFIX)
        cmake_path(RELATIVE_PATH STLINK_PC_PREFIX_PATH BASE_DIRECTORY "${STLINK_PC_INSTALL_PATH}"
                   OUTPUT_VARIABLE STLINK_PC_PREFIX)
        string(REGEX REPLACE "/$" "" STLINK_PC_PREFIX "${STLINK_PC_PREFIX}")
        set(STLINK_PC_PREFIX "\${pcfiledir}/${STLINK_PC_PREFIX}")
    endif()
endif()
configure_file("${CMAKE_SOURCE_DIR}/cmake/pkgconfig/stlink.pc.in"
               "${CMAKE_BINARY_DIR}/cmake/pkgconfig/stlink.pc.in" @ONLY)
install(CODE "
    set(STLINK_PC_PREFIX \"$<INSTALL_PREFIX>\")
    if (NOT STLINK_PC_PREFIX STREQUAL \"\" AND NOT IS_ABSOLUTE \"\${STLINK_PC_PREFIX}\")
        cmake_path(ABSOLUTE_PATH STLINK_PC_PREFIX) # relative to the working directory
    endif()
    cmake_path(NORMAL_PATH STLINK_PC_PREFIX)
    string(REGEX REPLACE \"/+$\" \"\" STLINK_PC_PREFIX \"\${STLINK_PC_PREFIX}\")
    configure_file(\"${CMAKE_BINARY_DIR}/cmake/pkgconfig/stlink.pc.in\"
                   \"${CMAKE_BINARY_DIR}/cmake/pkgconfig/stlink.pc\" @ONLY)
")
install(FILES "${CMAKE_BINARY_DIR}/cmake/pkgconfig/stlink.pc"
        DESTINATION ${STLINK_PC_INSTALL_DIR})

## CMake (find_package(stlink CONFIG))
# Imported targets stlink::stlink-shared and stlink::stlink-static. The major
# version is the SOVERSION, so only versions with the same major are compatible.
include(CMakePackageConfigHelpers)
set(STLINK_CMAKE_CONFIG_PATH ${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME})
install(EXPORT stlinkTargets
        NAMESPACE stlink::
        DESTINATION ${STLINK_CMAKE_CONFIG_PATH})
configure_package_config_file("${CMAKE_SOURCE_DIR}/cmake/stlinkConfig.cmake.in"
                              "${CMAKE_BINARY_DIR}/cmake/stlinkConfig.cmake"
                              INSTALL_DESTINATION ${STLINK_CMAKE_CONFIG_PATH})
write_basic_package_version_file("${CMAKE_BINARY_DIR}/cmake/stlinkConfigVersion.cmake"
                                 VERSION ${STLINK_SHARED_VERSION}
                                 COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_BINARY_DIR}/cmake/stlinkConfig.cmake"
              "${CMAKE_BINARY_DIR}/cmake/stlinkConfigVersion.cmake"
              "${CMAKE_SOURCE_DIR}/cmake/modules/Findlibusb.cmake" # libusb::libusb, see stlinkConfig.cmake.in
        DESTINATION ${STLINK_CMAKE_CONFIG_PATH})


###
# Build toolset executables
###

# Set source files for tools
# src/st-common: helpers shared by several tools, which are not part of the
# library; compiled into each tool that uses them, like getopt below
set(ST-INFO_SOURCES src/st-info/info.c src/st-common/cmdline.c)
set(ST-TRACE_SOURCES src/st-trace/trace.c)
set(ST-SERVER_SOURCES src/st-server/server.c src/st-common/cmdline.c)

set(ST-FLASH_SOURCES
    src/st-flash/flash.c
    src/st-flash/flash_opts.c
    src/st-common/cmdline.c
    )

set(ST-UTIL_SOURCES
    src/st-util/gdb-remote.c
    src/st-util/gdb-server.c
    src/st-util/semihosting.c
    src/st-common/cmdline.c
    )

if (WIN32 OR MSVC OR MINGW)
    # Add getopt to sources
    include_directories(src/stlink-env/getopt)
    list(APPEND ST-UTIL_SOURCES src/stlink-env/getopt/getopt.c)
    list(APPEND ST-TRACE_SOURCES src/stlink-env/getopt/getopt.c)
    list(APPEND ST-SERVER_SOURCES src/stlink-env/getopt/getopt.c)
endif()

# Create tool executables
add_executable(st-info ${ST-INFO_SOURCES})
add_executable(st-trace ${ST-TRACE_SOURCES})
add_executable(st-server ${ST-SERVER_SOURCES})
add_executable(st-flash ${ST-FLASH_SOURCES})
add_executable(st-util ${ST-UTIL_SOURCES})

# Include directories containing header files
target_include_directories(st-info PRIVATE src/st-info)
target_include_directories(st-trace PRIVATE src/st-trace)
target_include_directories(st-server PRIVATE src/st-server)
target_include_directories(st-flash PRIVATE src/st-flash)
target_include_directories(st-util PRIVATE src/st-util)
target_include_directories(st-info PRIVATE src/st-common)  # shared helpers of the tools
target_include_directories(st-server PRIVATE src/st-common)
target_include_directories(st-flash PRIVATE src/st-common)
target_include_directories(st-util PRIVATE src/st-common)

# Platform-specific library linking
if (WIN32)
    set(STLINK_LIB_TO_LINK ${STLINK_LIB_STATIC})
else ()
    set(STLINK_LIB_TO_LINK ${STLINK_LIB_SHARED})
endif()

message(STATUS "STLINK_LIB_TO_LINK: ${STLINK_LIB_TO_LINK}")

target_link_libraries(st-info PRIVATE ${STLINK_LIB_TO_LINK})
target_link_libraries(st-trace PRIVATE ${STLINK_LIB_TO_LINK})
target_link_libraries(st-server PRIVATE ${STLINK_LIB_TO_LINK})
target_link_libraries(st-flash PRIVATE ${STLINK_LIB_TO_LINK})
target_link_libraries(st-util PRIVATE ${STLINK_LIB_TO_LINK})

# Install tools
install(TARGETS st-info       RUNTIME_DEPENDENCY_SET stlink_deps DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS st-trace      RUNTIME_DEPENDENCY_SET stlink_deps DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS st-server     RUNTIME_DEPENDENCY_SET stlink_deps DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS st-flash      RUNTIME_DEPENDENCY_SET stlink_deps DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS st-util       RUNTIME_DEPENDENCY_SET stlink_deps DESTINATION ${CMAKE_INSTALL_BINDIR})
if (WIN32)
    # Windows: adds the dependencies of the DLL to stlink_deps (installed for MSVC below) and
    # installs the DLL and its import library to bin as well. Elsewhere the shared library is
    # installed to lib only (see "Shared library" above).
    install(TARGETS stlink-shared RUNTIME_DEPENDENCY_SET stlink_deps DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()


if (MSVC)
    # vcpkg links libusb as a DLL on Windows; without this, an installed exe imports libusb-1.0.dll
    # that was never installed and fails to start.
    #
    # Resolution does not rely solely on VCPKG_APPLOCAL_DEPS having already copied the DLL next
    # to the exe at build time (that in turn relies on applocal.ps1 finding dumpbin/objdump
    # on PATH, which is not guaranteed outside a VS developer shell, e.g. plain Ninja builds);
    # the vcpkg triplet's own bin directory is searched directly as a second source.
    # Anything still unresolved is reported instead of aborting the install.

    install(RUNTIME_DEPENDENCY_SET stlink_deps
        PRE_EXCLUDE_REGEXES "api-ms-" "ext-ms-"
        POST_EXCLUDE_REGEXES ".*[Ss][Yy][Ss][Tt][Ee][Mm]32.*"
        DIRECTORIES "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}$<$<CONFIG:Debug>:/debug>/bin"
        UNRESOLVED_DEPENDENCIES_VAR stlink_unresolved_deps
        DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
    install(CODE "
        if(stlink_unresolved_deps)
            message(WARNING \"cmake --install: unresolved runtime dependencies, not installed: \${stlink_unresolved_deps}\")
        endif()
    ")
endif()


###
# Device configuration (Linux only)
###

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    ## Install modprobe.d conf files to /etc/modprobe.d/ (explicitly hardcoded)
    set(STLINK_MODPROBED_DIR "/etc/modprobe.d" CACHE PATH "modprobe.d directory")
    install(FILES ${CMAKE_SOURCE_DIR}/config/modprobe.d/stlink_v1.conf DESTINATION ${STLINK_MODPROBED_DIR})

    ## Install udev rules files to /lib/udev/rules.d/ (explicitly hardcoded)
    set(STLINK_UDEV_RULES_DIR "/lib/udev/rules.d" CACHE PATH "udev rules directory")
    file(GLOB RULES_FILES ${CMAKE_SOURCE_DIR}/config/udev/rules.d/*.rules)
    install(FILES ${RULES_FILES} DESTINATION ${STLINK_UDEV_RULES_DIR})
endif()


###
# Additional build tasks
###

# MCU chip configuration files
add_compile_definitions( $<$<CONFIG:Debug>:STLINK_CHIPS_SRC_DIR="${CMAKE_SOURCE_DIR}/config/chips"> )
file(GLOB CHIP_FILES ${CMAKE_SOURCE_DIR}/config/chips/*.chip)
install(FILES ${CHIP_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/config/chips)

# Documentation / manpages
option(STLINK_GENERATE_MANPAGES "Generate manpages with pandoc" OFF)
add_subdirectory(doc/man)         # contains subordinate CMakeLists to generate manpages

# Documentation / API (doc-api target)
option(STLINK_GENERATE_API_DOCS "Generate the stlink-lib API documentation with Doxygen" OFF)
option(STLINK_API_DOCS_INTERNAL "Include the internal functions in the API documentation" OFF)
add_subdirectory(doc/api)         # contains subordinate CMakeLists to generate the API documentation

# Optional build components
add_subdirectory(src/stlink-gui)  # contains subordinate CMakeLists to build GUI
add_subdirectory(cmake/packaging) # contains subordinate CMakeLists to build packages
add_subdirectory(tests)           # contains subordinate CMakeLists to build test executables


###
# Uninstall target
###

if (NOT TARGET uninstall)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake_uninstall.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/cmake/cmake_uninstall.cmake"
        IMMEDIATE @ONLY
        )
    add_custom_target(
        uninstall COMMAND ${CMAKE_COMMAND}
        -P ${CMAKE_CURRENT_BINARY_DIR}/cmake/cmake_uninstall.cmake
        )
endif()
