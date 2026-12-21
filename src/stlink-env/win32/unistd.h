/**
  ******************************************************************************
  * @file             unistd.h
  * @brief            Replacement of unistd.h for Windows
  * @copyright        AShelly (Stack Overflow answer), modified for stlink
  * @date             2026-10-08
  * SPDX-License-Identifier: CC-BY-SA-3.0
  *
  * Based on the answer of AShelly (https://stackoverflow.com/users/10396/ashelly) to the Stack
  * Overflow question "Is there a replacement for unistd.h for Windows (Visual C)?",
  * https://stackoverflow.com/a/826027 (answered 2009-05-05; the revision taken over into stlink in
  * 2017 dates from 2013 or later), licensed under CC BY-SA 3.0:
  * https://creativecommons.org/licenses/by-sa/3.0/
  * Modified for stlink: include guard, ssize_t, fixed-width integer types, usleep(), getopt
  * reference, comments and code style. This modified version is licensed under CC BY-SA 3.0 as well.
  ******************************************************************************
  */


#ifndef UNISTD_H
#define UNISTD_H

/*
 * This file intended to serve as a drop-in replacement for unistd.h on Windows
 * Please add functionality as needed.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>


#if defined(_MSC_VER) && !defined(_SSIZE_T_DEFINED)
#include <basetsd.h>
typedef SSIZE_T ssize_t;
#define _SSIZE_T_DEFINED
#endif

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4820)
#endif

#include <io.h>

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <getopt.h>  // getopt_port, see src/stlink-env/getopt/README.md
#include <process.h> // for getpid() and the exec..() family
#include <direct.h>  // for _getcwd() and _chdir()

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

#define srandom srand
#define random rand

/* Values for the second argument to access. These may be OR'd together. */
#define R_OK    4 // Test for read permission
#define W_OK    2 // Test for write permission
// #define X_OK    1    // execute permission - unsupported in windows
#define F_OK    0 // Test for existence

#define access _access
#define dup2 _dup2
#define execve _execve
#define ftruncate _chsize
#define unlink _unlink
#define fileno _fileno
#define getcwd _getcwd
#define chdir _chdir
#define isatty _isatty
#define lseek _lseek

/*
 * Read, write, and close are NOT being defined here,
 * because while there are file handle specific versions for Windows, they probably don't work for sockets.
 * You need to look at your app and consider whether to call e.g. closesocket().
 */

// #define ssize_t int
// #ifndef SSIZE_MAX
// #define SSIZE_MAX ((sizeof(ssize_t) == 4) ? 2147483647 : 9223372036854775807)
// #endif

#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
// should be in some equivalent to <sys/types.h>
// typedef __int8 int8_t;
// typedef __int16 int16_t;
// typedef __int32 int32_t;
// typedef __int64 int64_t;
// typedef unsigned __int8 uint8_t;
// typedef unsigned __int16 uint16_t;
// typedef unsigned __int32 uint32_t;
// typedef unsigned __int64 uint64_t;

//#ifndef STLINK_HAVE_UNISTD_H
int32_t usleep(uint32_t waitTime);
//#endif

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // UNISTD_H
