/**
  ******************************************************************************
  * @file             remote_serve.c
  * @brief            Hardware-free test of the request dispatch of st-server
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * stlink_remote_serve() with a backend of the application whose members are all
 * NULL (stlink_backend.h is installed, so such a backend is possible). The
 * requests of a client are written in advance into one end of a socket pair,
 * then stlink_remote_serve() runs on the other end until the client has
 * disconnected, and the replies are checked: every request for a backend
 * function is answered with the result -1 and the regular payload length, and
 * the server does not crash.
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/socket.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <logging.h>
#include <read_write.h>
#include <remote.h>


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define REQ_HDR_LEN   20                           // request: op, ap, arg0, arg1, payload length
#define REP_HDR_LEN   12                           // reply: status, result, payload length
#define HANDSHAKE_LEN (44 + STLINK_REMOTE_SERIAL_WIRE_LEN)
#define REG_WIRE_LEN  ((16 + 32 + 10) * 4)         // struct stlink_reg on the wire (remote.c)
#define WRITE_LEN     8                            // payload of the write requests


/* === Private Structures === */


/* === Variables === */

static int32_t failures = 0;


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Discard the log messages of the library.
  * @param  user    Unused
  * @param  level   Unused
  * @param  tag     Unused
  * @param  message Unused
  * @retval None
  */
static void discard_log(void *user, int32_t level, const char *tag, const char *message) {
    (void)user;
    (void)level;
    (void)tag;
    (void)message;
}

/**
  * @brief  Private Helper Function
  *         Payload length of a request and of its reply when the backend function fails.
  * @param  op        The request
  * @param  req_len   Receives the payload length of the request
  * @param  reply_len Receives the payload length of the reply
  * @retval None
  * @note   CORE_ID, STATUS_REMOTE and READ_DEBUG32 always carry the 4 byte
  *         value, the other requests carry no payload in a reply with the
  *         result -1.
  */
static void payload_of(uint32_t op, uint32_t *req_len, uint32_t *reply_len) {
    *req_len = 0;
    *reply_len = 0;

    if(op == RPC_WRITE_MEM32 || op == RPC_WRITE_MEM8) { *req_len = WRITE_LEN; }

    if(op == RPC_WRITE_UNSUPPORTED_REG) { *req_len = REG_WIRE_LEN; }

    if(op == RPC_CORE_ID || op == RPC_STATUS_REMOTE || op == RPC_READ_DEBUG32) { *reply_len = 4; }
}

/**
  * @brief  Private Helper Function
  *         Write all bytes to a socket.
  * @param  fd  The socket
  * @param  buf The bytes
  * @param  len Number of bytes
  * @retval 0 on success, -1 on error
  */
static int32_t write_all(int32_t fd, const uint8_t *buf, uint32_t len) {
    while(len > 0) {
        ssize_t n = send(fd, buf, len, 0);

        if(n <= 0) { return (-1); }

        buf += n;
        len -= (uint32_t)n;
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Read exactly len bytes from a socket.
  * @param  fd  The socket
  * @param  buf Receives the bytes
  * @param  len Number of bytes
  * @retval 0 on success, -1 on error or end of the stream
  */
static int32_t read_all(int32_t fd, uint8_t *buf, uint32_t len) {
    while(len > 0) {
        ssize_t n = recv(fd, buf, len, 0);

        if(n <= 0) { return (-1); }

        buf += n;
        len -= (uint32_t)n;
    }

    return (0);
}

/**
  * @brief  Run the checks.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    static stlink_backend_t empty_backend; // all members NULL
    static uint8_t payload[REG_WIRE_LEN];
    uint8_t hdr[REQ_HDR_LEN];
    int fds[2];

    stlink_log_set_level(STLINK_LOG_ERROR);
    stlink_log_set_handler(discard_log, NULL);

    stlink_t *sl = calloc(1, sizeof(stlink_t));

    if(sl == NULL || socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        fprintf(stderr, "test setup failed\n");
        return (1);
    }

    sl->backend = &empty_backend;

    // the requests of the client: every backend function, then CLOSE
    for(uint32_t op = RPC_EXIT_DEBUG; op <= RPC_CLOSE; op++) {
        uint32_t req_len, reply_len;

        payload_of(op, &req_len, &reply_len);
        stlink_buf_write_u32(&hdr[0], op);
        stlink_buf_write_u32(&hdr[4], 0);       // ap
        stlink_buf_write_u32(&hdr[8], 16);      // arg0: address, register index or size, valid for all
        stlink_buf_write_u32(&hdr[12], (req_len == WRITE_LEN) ? WRITE_LEN : 4); // arg1: length of a write
        stlink_buf_write_u32(&hdr[16], req_len);

        if(write_all(fds[1], hdr, sizeof(hdr)) != 0 || write_all(fds[1], payload, req_len) != 0) {
            fprintf(stderr, "cannot send request %u\n", op);
            return (1);
        }
    }

    shutdown(fds[1], SHUT_WR);

    // the server answers all requests and returns after CLOSE
    CHECK(stlink_remote_serve(sl, fds[0]) == 0);
    close(fds[0]);

    uint8_t hs[HANDSHAKE_LEN];
    CHECK(read_all(fds[1], hs, sizeof(hs)) == 0 && stlink_buf_read_u32(hs, 0) == STLINK_REMOTE_MAGIC);

    for(uint32_t op = RPC_EXIT_DEBUG; op <= RPC_CLOSE; op++) {
        uint8_t rep[REP_HDR_LEN];
        uint32_t req_len, reply_len;

        payload_of(op, &req_len, &reply_len);

        if(read_all(fds[1], rep, sizeof(rep)) != 0) {
            fprintf(stderr, "FAILED: no reply to request %u\n", op);
            failures++;
            break;
        }

        uint32_t status = stlink_buf_read_u32(rep, 0);
        int32_t ret = (int32_t)stlink_buf_read_u32(rep, 4);
        uint32_t plen = stlink_buf_read_u32(rep, 8);

        if(plen > sizeof(payload) || (plen > 0 && read_all(fds[1], payload, plen) != 0)) {
            fprintf(stderr, "FAILED: request %u: payload of %u bytes\n", op, plen);
            failures++;
            break;
        }

        if(status != REMOTE_REPLY_OK || ret != ((op == RPC_CLOSE) ? 0 : -1) || plen != reply_len) {
            fprintf(stderr, "FAILED: request %u: status %u, result %d, payload %u\n", op, status, ret, plen);
            failures++;
        }
    }

    close(fds[1]);
    free(sl);

    if(failures != 0) {
        fprintf(stderr, "test-remote-serve: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-remote-serve: all checks passed\n");
    return (0);
}
