/**
  ******************************************************************************
  * @file             win32_socket.h
  * @brief            Socket functions and poll() for Windows (Winsock)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-10-08
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#if defined(_WIN32)

#ifndef WIN32_SOCKET_H
#define WIN32_SOCKET_H

#include <stdint.h>

#define _USE_W32_SOCKETS 1

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4255 4668 4820)
#endif

#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>

#if defined(_MSC_VER)
#pragma comment(lib, "ws2_32.lib")
#endif

#include <unistd.h>

#if defined(_MSC_VER)
#pragma warning(pop)
#endif


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/*
 * winsock doesn't feature poll(), so there is a version implemented in terms of select() in win32_socket.c.
 * struct pollfd and the POLL* flags are those of winsock2.h (Windows Vista and later).
 * A poll() macro is defined to call the version in win32_socket.c.
 */
#define poll(x, y, z)     win32_poll(x, y, z)

/*
 * These wrappers do nothing special except set the global errno variable if an error occurs
 * (winsock doesn't do this by default).
 * They set errno to unix-like values (i.e. WSAEWOULDBLOCK is mapped to EAGAIN),
 * so code outside of this file "shouldn't" have to worry about winsock specific error handling.
 * read(), write() and close() stand for the socket functions in every file that includes this header;
 * such a file cannot use them on file descriptors.
 */
#define socket(x, y, z)   win32_socket(x, y, z)
#define connect(x, y, z)  win32_connect(x, y, z)
#define accept(x, y, z)   win32_accept(x, y, z)
#define shutdown(x, y)    win32_shutdown(x, y)
#define read(x, y, z)     win32_read_socket(x, y, z)
#define write(x, y, z)    win32_write_socket(x, y, z)
#define close(x)          win32_close_socket(x)

/* Winsock uses int32_t instead of the usual socklen_t */
typedef int32_t socklen_t;

int32_t win32_poll(struct pollfd *, uint32_t, int32_t);
SOCKET  win32_socket(int32_t, int32_t, int32_t);
int32_t win32_connect(SOCKET, const struct sockaddr*, socklen_t);
SOCKET  win32_accept(SOCKET, struct sockaddr*, socklen_t *);
int32_t win32_shutdown(SOCKET, int32_t);
int32_t win32_close_socket(SOCKET fd);

#define strtok_r(x, y, z) win32_strtok_r(x, y, z)
#define strsep(x,y)       win32_strsep(x,y)

char *win32_strtok_r(char *s, const char *delim, char **lasts);
char *win32_strsep(char **stringp, const char *delim);

ssize_t win32_read_socket(SOCKET fd, void *buf, int32_t n);
ssize_t win32_write_socket(SOCKET fd, void *buf, int32_t n);

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // WIN32_SOCKET_H

#endif // defined(_WIN32)
