# c_flags.cmake
# Configure C compiler flags
#

include(CheckCCompilerFlag)

function(add_cflag_if_supported flag)
    string(REPLACE "-" "_" flagclean ${flag})
    string(REPLACE "=" "_" flagclean ${flagclean})
    string(REPLACE "+" "_" flagclean ${flagclean})
    string(REPLACE "," "_" flagclean ${flagclean})
    string(TOUPPER ${flagclean} flagclean)

    check_c_compiler_flag(${flag} C_SUPPORTS${flagclean})

    if (C_SUPPORTS${flagclean})
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${flag}" PARENT_SCOPE)
    endif()
endfunction()

add_cflag_if_supported("-Wall")
add_cflag_if_supported("-Wextra")
add_cflag_if_supported("-Wshadow")
add_cflag_if_supported("-Wundef")
add_cflag_if_supported("-Wformat")
add_cflag_if_supported("-Wformat-security")
add_cflag_if_supported("-Wmaybe-uninitialized")
add_cflag_if_supported("-Wmissing-variable-declarations")
add_cflag_if_supported("-Wimplicit-function-declaration")
add_cflag_if_supported("-Wshorten-64-to-32")

# -O only if CMAKE_C_FLAGS (initialized from the CFLAGS environment variable, e.g. -O2 of
# dpkg-buildflags) has no optimization level yet; a later -O would override it.
string(REGEX MATCH "(^|[ \t])-O[^ \t]*([ \t]|$)" STLINK_OPTIMIZATION_GIVEN "${CMAKE_C_FLAGS}")
if (NOT STLINK_OPTIMIZATION_GIVEN)
    add_cflag_if_supported("-O")
endif()

# _FORTIFY_SOURCE: a definition or undefinition already given in CMAKE_C_FLAGS (initialized from the
# CFLAGS environment variable; debhelper appends the CPPFLAGS of dpkg-buildflags to it) is kept,
# a second -D_FORTIFY_SOURCE would redefine it.
string(REGEX MATCH "(^|[ \t])-[DU][ \t]*_FORTIFY_SOURCE([= \t]|$)" STLINK_FORTIFY_SOURCE_GIVEN "${CMAKE_C_FLAGS}")
if (NOT STLINK_FORTIFY_SOURCE_GIVEN)
    add_cflag_if_supported("-D_FORTIFY_SOURCE=2")
endif()

add_cflag_if_supported("-fstrict-aliasing")


# OpenBSD:
# The system headers suck, so we need to disable redundant declaration check.
# /usr/include/unistd.h:429: warning: redundant redeclaration of 'truncate'
# /usr/include/sys/types.h:218: warning: previous declaration of 'truncate' was here

if (NOT CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
    add_cflag_if_supported("-Wredundant-decls")
endif()


# UNIX-based systems:

if (NOT WIN32)
    add_cflag_if_supported("-fPIC") # Generate Position Independent Code
endif()


# Debugging mode: -ggdb in Debug builds, -Werror in all others. Generator expressions, decided per
# configuration: CMAKE_BUILD_TYPE is empty in multi-config generators (Visual Studio, Ninja
# Multi-Config), where an if() on it gave every configuration -Werror and none -ggdb.

check_c_compiler_flag(-ggdb C_SUPPORTS_GGDB)
if (C_SUPPORTS_GGDB)
    add_compile_options($<$<CONFIG:Debug>:-ggdb>)
endif()

check_c_compiler_flag(-Werror C_SUPPORTS_WERROR)
if (C_SUPPORTS_WERROR)
    add_compile_options($<$<NOT:$<CONFIG:Debug>>:-Werror>)
endif()
