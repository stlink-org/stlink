/**
  ******************************************************************************
  * @file             stlink_api.h
  * @brief            Export, visibility and deprecation macros of stlink-lib
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef STLINK_API_H
#define STLINK_API_H

/* === Public Includes === */


/* === Public Defines === */

/**
 * @addtogroup api_macros
 * @{
 */

#if defined(STLINK_DOXYGEN)

/**
 * @brief Marks a function of the public API, written in front of its declaration.
 * @note  Applied to the public API since 1.9.1: every function documented in one
 *        of the modules carries it on a line of its own, directly in front of
 *        the declaration (below STLINK_DEPRECATED, if present). Functions that
 *        are exported but not part of the public API (the internal functions,
 *        documented only with STLINK_API_DOCS_INTERNAL=ON) are not marked and
 *        keep the default visibility, so the shared library exports the same
 *        functions as before.
 * @note  GCC and Clang (ELF, Mach-O): default visibility, the function is exported
 *        from the shared library also when it is built with -fvisibility=hidden.
 * @note  Windows: __declspec(dllexport) while the shared library itself is built
 *        (CMake defines STLINK_API_EXPORTS for it). An application linking the
 *        DLL may define STLINK_USE_DLL to get __declspec(dllimport). This is
 *        opt-in, because a dllimport declaration does not link against the
 *        static library.
 * @note  Windows: the DLL still exports all functions, not only the marked ones:
 *        MSVC through WINDOWS_EXPORT_ALL_SYMBOLS, MinGW through the linker
 *        option --export-all-symbols, as with MinGW an explicit dllexport turns
 *        off the automatic export of all other functions.
 */
#define STLINK_API

/**
 * @brief Marks a library internal function: not exported from the shared library.
 * @note  GCC and Clang (ELF, Mach-O): hidden visibility. Calls from the library
 *        itself and from programs linked against the static library still work.
 * @note  No effect on Windows: the DLL exports all functions
 *        (WINDOWS_EXPORT_ALL_SYMBOLS with MSVC, linker option --export-all-symbols
 *        with MinGW).
 */
#define STLINK_LOCAL

/**
 * @brief Marks a deprecated function: using it raises a compiler warning showing @p msg.
 * @note  GCC and Clang: deprecated attribute (-Wdeprecated-declarations),
 *        MSVC: __declspec(deprecated) (warning C4996), other compilers: no effect.
 * @param msg string literal naming the replacement
 */
#define STLINK_DEPRECATED(msg)

#else

#if defined(_WIN32) || defined(__CYGWIN__)

/* PE/COFF: GCC accepts __declspec(dllexport) and __declspec(dllimport) as
 * synonyms of its dllexport and dllimport attributes, so this fits MSVC and MinGW. */
#if defined(STLINK_API_EXPORTS)
#define STLINK_API __declspec(dllexport)
#elif defined(STLINK_USE_DLL)
#define STLINK_API __declspec(dllimport)
#else
#define STLINK_API
#endif // STLINK_API_EXPORTS

#define STLINK_LOCAL // PE/COFF has no symbol visibility

#elif defined(__GNUC__)

/* ELF and Mach-O, GCC and Clang (Clang defines __GNUC__ as well) */
#define STLINK_API   __attribute__((visibility("default")))
#define STLINK_LOCAL __attribute__((visibility("hidden")))

#else

#define STLINK_API
#define STLINK_LOCAL

#endif // _WIN32 || __CYGWIN__

#if defined(_MSC_VER)
#define STLINK_DEPRECATED(msg) __declspec(deprecated(msg))
#elif defined(__GNUC__)
#define STLINK_DEPRECATED(msg) __attribute__((deprecated(msg)))
#else
#define STLINK_DEPRECATED(msg)
#endif // _MSC_VER

#endif // STLINK_DOXYGEN

/** @} */


/* === Public Structures === */


/* === Public Variables === */


/* === Public Functions === */


#endif // STLINK_API_H
