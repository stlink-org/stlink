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
 *
 * READ_REG and READ_UNSUPPORTED_REG with register indices of a client: a valid
 * index reaches the backend, an index out of range is answered with -1 and does
 * not reach it (the backend writes the value to the array element of the index).
 *
 * stlink_version() on a handle from stlink_open_remote(): the server runs in a
 * child process on a loopback socket and sends the version of its device in
 * the handshake. The remote backend has no version reply, so stlink_version()
 * fails with STLINK_ERR_UNSUPPORTED and leaves the version, the feature flags
 * and the trace frequency of the handshake unchanged.
 */


/* === Private Includes === */

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <stlink.h>
#include <stlink_backend.h>
#include <stlink_error.h>
#include <logging.h>
#include <read_write.h>
#include <remote.h>

#include "test_util.h"


/* === Private Defines === */

#define REQ_HDR_LEN   20                           // request: op, ap, arg0, arg1, payload length
#define REP_HDR_LEN   12                           // reply: status, result, payload length
#define HANDSHAKE_LEN (44 + STLINK_REMOTE_SERIAL_WIRE_LEN)
#define REG_WIRE_LEN  ((16 + 32 + 10) * 4)         // struct stlink_reg on the wire (remote.c)
#define WRITE_LEN     8                            // payload of the write requests


/* === Private Structures === */


/* === Variables === */

static uint32_t reg_reads; // calls of read_any_reg()


/* === Functions === */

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
  * @brief  Private Helper Function
  *         Backend function of the server for the JTAG debug mode.
  * @param  sl Unused
  * @retval 0
  */
static int32_t enter_jtag_mode(stlink_t *sl) {
    (void)sl;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         Backend function of the server for both register reads: counts the calls.
  * @param  sl    Unused
  * @param  r_idx Unused
  * @param  regp  Unused
  * @retval 0
  */
static int32_t read_any_reg(stlink_t *sl, int32_t r_idx, struct stlink_reg *regp) {
    (void)sl;
    (void)r_idx;
    (void)regp;
    reg_reads++;
    return (0);
}

/**
  * @brief  Private Helper Function
  *         READ_REG and READ_UNSUPPORTED_REG with valid and invalid register indices.
  * @param  sl Device of the server, its backend is replaced
  * @retval None
  */
static void check_reg_index(stlink_t *sl) {
    static const struct {
        uint32_t op, idx;
        bool valid;
    } reqs[] = {
        {RPC_READ_REG, 0, true},                   {RPC_READ_REG, 20, true},
        {RPC_READ_REG, 21, false},                 {RPC_READ_REG, 56, false},
        {RPC_READ_REG, 0x100, false},              {RPC_READ_REG, 0xffffffff, false},
        {RPC_READ_UNSUPPORTED_REG, 0x14, true},    {RPC_READ_UNSUPPORTED_REG, 0x21, true},
        {RPC_READ_UNSUPPORTED_REG, 0x40, true},    {RPC_READ_UNSUPPORTED_REG, 0x5f, true},
        {RPC_READ_UNSUPPORTED_REG, 0x3f, false},   {RPC_READ_UNSUPPORTED_REG, 0x60, false},
        {RPC_READ_UNSUPPORTED_REG, 0, false},      {RPC_READ_UNSUPPORTED_REG, 0xffffffff, false},
    };
    static stlink_backend_t reg_backend = { .read_reg = read_any_reg, .read_unsupported_reg = read_any_reg };

    sl->backend = &reg_backend;

    for(uint32_t i = 0; i < sizeof(reqs) / sizeof(reqs[0]); i++) {
        uint8_t hdr[REQ_HDR_LEN] = {0};
        uint8_t hs[HANDSHAKE_LEN];
        uint8_t rep[REP_HDR_LEN] = {0};
        int32_t failures_before = failures;
        int fds[2];

        if(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
            CHECK(!"socketpair");
            return;
        }

        stlink_buf_write_u32(&hdr[0], reqs[i].op);
        stlink_buf_write_u32(&hdr[8], reqs[i].idx);
        reg_reads = 0;
        CHECK(write_all(fds[1], hdr, sizeof(hdr)) == 0);
        shutdown(fds[1], SHUT_WR);
        CHECK(stlink_remote_serve(sl, fds[0]) == 0);
        CHECK(read_all(fds[1], hs, sizeof(hs)) == 0 && read_all(fds[1], rep, sizeof(rep)) == 0);
        CHECK(stlink_buf_read_u32(rep, 0) == REMOTE_REPLY_OK);
        CHECK((int32_t)stlink_buf_read_u32(rep, 4) == (reqs[i].valid ? 0 : -1));
        CHECK(stlink_buf_read_u32(rep, 8) == (reqs[i].valid ? REG_WIRE_LEN : 0));
        CHECK(reg_reads == (reqs[i].valid ? 1 : 0));

        if(failures != failures_before) {
            fprintf(stderr, "  request %u, register index %#x\n", reqs[i].op, reqs[i].idx);
        }

        close(fds[0]);
        close(fds[1]);
    }
}

/**
  * @brief  Private Helper Function
  *         stlink_version() on a handle from stlink_open_remote() fails and keeps
  *         the version of the handshake; the JTAG debug mode is entered with the
  *         backend function of the server.
  * @param  server Device of the server, it gets a backend with enter_jtag_mode only
  * @retval None
  * @note   The remote backend returned 0 without a version reply, and
  *         stlink_version() decoded the data buffer of the handle instead: the
  *         version, the feature flags and the trace frequency of the handshake
  *         were lost.
  * @note   Skipped with a message if the loopback socket cannot be set up.
  */
static void check_remote_version(stlink_t *server) {
    // what a memory read of a vector table leaves in the data buffer of the handle
    static const uint8_t mem[12] = { 0x00, 0x00, 0x02, 0x20, 0xc5, 0x01, 0x00, 0x08, 0x15, 0x02, 0x00, 0x08 };
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    int lfd = socket(AF_INET, SOCK_STREAM, 0);

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if(lfd < 0 || bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 1) != 0 ||
       getsockname(lfd, (struct sockaddr *)&addr, &addr_len) != 0) {
        printf("test-remote-serve: no loopback socket, stlink_version() on a remote handle not checked\n");

        if(lfd >= 0) { close(lfd); }

        return;
    }

    // the version of an STLINK-V3, sent in the handshake
    server->version.stlink_v = 3;
    server->version.jtag_v = 13;
    server->version.swim_v = 1;
    server->version.st_vid = 0x0483;
    server->version.stlink_pid = 0x374e;
    server->version.jtag_api = STLINK_JTAG_API_V3;
    server->version.flags = 0x07ff;
    server->max_trace_freq = 24000000;

    static stlink_backend_t jtag_backend = { .enter_jtag_mode = enter_jtag_mode };
    server->backend = &jtag_backend;

    pid_t pid = fork();

    if(pid == 0) {
        int fd = accept(lfd, NULL, NULL);

        if(fd >= 0) {
            stlink_remote_serve(server, fd);
            close(fd);
        }

        _exit(0);
    }

    stlink_t *sl = (pid > 0) ? stlink_open_remote(STLINK_LOG_ERROR, "127.0.0.1", ntohs(addr.sin_port),
                                                  CONNECT_HOT_PLUG, 0) : NULL;
    close(lfd);
    CHECK(sl != NULL);

    if(sl != NULL) {
        const stlink_version_t v = sl->version;

        CHECK(v.stlink_v == 3 && v.jtag_v == 13 && v.swim_v == 1 && v.st_vid == 0x0483 && v.stlink_pid == 0x374e);
        CHECK(v.jtag_api == STLINK_JTAG_API_V3 && v.flags == 0x07ff && sl->max_trace_freq == 24000000);

        memcpy(sl->q_buf, mem, sizeof(mem));
        stlink_clear_error(sl);
        CHECK(stlink_version(sl) == -1);
        CHECK(stlink_last_error(sl) == STLINK_ERR_UNSUPPORTED);
        CHECK(sl->version.stlink_v == v.stlink_v && sl->version.jtag_v == v.jtag_v && sl->version.swim_v == v.swim_v);
        CHECK(sl->version.st_vid == v.st_vid && sl->version.stlink_pid == v.stlink_pid);
        CHECK(sl->version.jtag_api == v.jtag_api && sl->version.flags == v.flags && sl->max_trace_freq == 24000000);
        CHECK(sl->backend->enter_jtag_mode != NULL && sl->backend->enter_jtag_mode(sl) == 0);
        stlink_close(sl);
    }

    if(pid > 0) {
        if(sl == NULL) { kill(pid, SIGKILL); } // the server still waits for its client

        waitpid(pid, NULL, 0);
    }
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
    stlink_log_set_handler(test_discard_log, NULL);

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
    check_reg_index(sl);
    check_remote_version(sl);
    free(sl);

    return (test_result("test-remote-serve", stdout));
}
