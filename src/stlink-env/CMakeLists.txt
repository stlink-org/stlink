###
# System-specific definitions, header files and libraries
###

# Check for system-specific additional header files and libraries
include(CheckIncludeFile)
include(CheckLibraryExists)
include(CheckSymbolExists)

set(STLINK_DEFINITIONS)      # collect all system-specific compiler definitions here
set(STLINK_COMPILE_OPTIONS)  # collect all system-specific compiler flags here

# ====================================================================================================

## Windows-specific build configuration
if (WIN32)
    message(STATUS "Configuring for Windows (Windows 10+)")

    # Compiler definitions for Windows
    list(APPEND STLINK_DEFINITIONS
        -D_WIN32_WINNT=0x0A00   # Minimum system requirement: Windows 10
        -D_WIN32=1              # Define _WIN32 for platform specific code
        -DWIN32_LEAN_AND_MEAN   # Keep windows.h from pulling in winsock.h v1, which conflicts with
                                # winsock2.h regardless of include order (libusb.h drags in windows.h
                                # ahead of remote.h/win32_socket.h in some TUs)
    )

    # Include directories containing windows-specific header files
    list(APPEND STLINK_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/win32)

    # TODO: Additional win32_socket ???
    list(APPEND STLINK_SOURCES src/stlink-env/win32/win32_socket.c)
    list(APPEND STLINK_HEADERS src/stlink-env/win32/win32_socket.h)

endif()

## Additional fixes for MSVC
if (MSVC)
    # Use string.h rather than strings.h and disable annoying warnings
    list(APPEND STLINK_DEFINITIONS
        -DHAVE_STRING_H
        -D_CRT_SECURE_NO_WARNINGS
        -D_CRT_NONSTDC_NO_WARNINGS
        )
    list(APPEND STLINK_COMPILE_OPTIONS /wd4710)
endif()

# ====================================================================================================

### pthreads
# One header, one implementation per platform, selected here rather than with
# preprocessor branches inside a single file.

list(APPEND STLINK_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/pthreads)
list(APPEND STLINK_HEADERS src/stlink-env/pthreads/stlink_threads.h)

if (WIN32)
    list(APPEND STLINK_SOURCES src/stlink-env/pthreads/stlink_threads_win32.c)
else ()
    list(APPEND STLINK_SOURCES src/stlink-env/pthreads/stlink_threads_posix.c)
endif()


### filesystem lookups
# Same arrangement as above: the executable's own location and walking a
# directory have no portable spelling.

list(APPEND STLINK_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/fs)
list(APPEND STLINK_HEADERS src/stlink-env/fs/stlink_fs.h)

if (WIN32)
    list(APPEND STLINK_SOURCES src/stlink-env/fs/stlink_fs_win32.c)
else ()
    list(APPEND STLINK_SOURCES src/stlink-env/fs/stlink_fs_posix.c)
endif()


### libusb

find_package(libusb REQUIRED)


### Stack Smashing Protection Library (SSP)

CHECK_LIBRARY_EXISTS(ssp __stack_chk_fail "" _stack_chk_fail_exists)
if (_stack_chk_fail_exists)
    if (WIN32)
        set(SSP_LIB -static ssp) # static linking
    else ()
        set(SSP_LIB ssp)
    endif()
else ()
    set(SSP_LIB "")
endif()


### Monotonic clock clock_gettime() [POSIX], used by time_ms() (Windows: GetTickCount64())
# glibc before 2.17 provides it in librt only: "Link with -lrt (only for glibc versions before
# 2.17)" (https://man7.org/linux/man-pages/man3/clock_gettime.3.html). rt is linked only if the
# C library itself does not provide the function.

set(STLINK_RT_LIBRARY "")
if (NOT WIN32)
    CHECK_SYMBOL_EXISTS(clock_gettime "time.h" STLINK_HAVE_CLOCK_GETTIME)
    if (NOT STLINK_HAVE_CLOCK_GETTIME)
        CHECK_LIBRARY_EXISTS(rt clock_gettime "" STLINK_HAVE_CLOCK_GETTIME_RT)
        if (STLINK_HAVE_CLOCK_GETTIME_RT)
            set(STLINK_RT_LIBRARY rt)
        else ()
            message(FATAL_ERROR "clock_gettime() not found, neither in the C library nor in librt.")
        endif()
    endif()
endif()


### Check for C standard library include files [POSIX]

CHECK_INCLUDE_FILE(sys/mman.h STLINK_HAVE_SYS_MMAN_H)
if (STLINK_HAVE_SYS_MMAN_H)
    list(APPEND STLINK_DEFINITIONS -DSTLINK_HAVE_SYS_MMAN_H)
else ()
    if (WIN32 OR MSVC OR MINGW)
        list(APPEND STLINK_SOURCES src/stlink-env/win32/sys_mmap.c)
        list(APPEND STLINK_HEADERS src/stlink-env/win32/sys_mmap.h)
    endif()
endif()

CHECK_INCLUDE_FILE(sys/time.h STLINK_HAVE_SYS_TIME_H)
if (STLINK_HAVE_SYS_TIME_H)
    list(APPEND STLINK_DEFINITIONS -DSTLINK_HAVE_SYS_TIME_H)
else ()
    if (WIN32 OR MSVC OR MINGW)
        list(APPEND STLINK_SOURCES src/stlink-env/win32/sys_time.c)
        list(APPEND STLINK_HEADERS src/stlink-env/win32/sys_time.h)
    endif()
endif()

CHECK_INCLUDE_FILE(unistd.h STLINK_HAVE_UNISTD_H)
if (STLINK_HAVE_UNISTD_H)
    list(APPEND STLINK_DEFINITIONS -DSTLINK_HAVE_UNISTD_H)
else ()
    if (WIN32 OR MSVC OR MINGW)
        list(APPEND STLINK_HEADERS src/stlink-env/win32/unistd.h)
    endif()
endif()


### Check for non C standard library include files [POSIX]

if (NOT WIN32)
    CHECK_INCLUDE_FILE(dirent.h STLINK_HAVE_DIRENT_H)
    if (STLINK_HAVE_DIRENT_H)
        list(APPEND STLINK_DEFINITIONS -DSTLINK_HAVE_DIRENT_H)
    else ()
        message(FATAL_ERROR "dirent.h not found! init_chipids can not be compiled for Unix/Linux.")
    endif()
else () # WIN32
    CHECK_INCLUDE_FILE(windows.h STLINK_HAVE_WINDOWS_H)
    message(STATUS "Windows platform detected. Using Windows API for init_chipids.")
    list(APPEND STLINK_DEFINITIONS -DSTLINK_HAVE_WINDOWS_H)
endif()

# ====================================================================================================

### Propagate system-specific additional definitions, sources, headers and libraries to parent scope
set(STLINK_SOURCES ${STLINK_SOURCES} PARENT_SCOPE)
set(STLINK_HEADERS ${STLINK_HEADERS} PARENT_SCOPE)
set(STLINK_DEFINITIONS ${STLINK_DEFINITIONS} PARENT_SCOPE)
set(STLINK_COMPILE_OPTIONS ${STLINK_COMPILE_OPTIONS} PARENT_SCOPE)
set(STLINK_INCLUDE_DIRS ${STLINK_INCLUDE_DIRS} PARENT_SCOPE)
set(SSP_LIB ${SSP_LIB} PARENT_SCOPE)
set(STLINK_RT_LIBRARY ${STLINK_RT_LIBRARY} PARENT_SCOPE)