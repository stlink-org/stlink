/**
  ******************************************************************************
  * @file             gdb-remote.c
  * @brief            Tool: st-util
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @author           Peter Zotov (whitequark)
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "gdb-remote.h"
#include <errno.h>


static const char hex[] = "0123456789abcdef";

#define STOP_POLL_MS 100 // longest time until a signal is noticed while waiting for GDB

/* Signal that asks st-util to end, 0 for none. Set by the signal handler, which does nothing else:
 * the ST-LINK may only be accessed by the main thread, between two USB transfers. */
volatile sig_atomic_t gdb_stop_signal = 0;

/**
  * @brief  Wait until a socket is readable or st-util is asked to end.
  * @param  fd Listening socket or socket of the GDB connection
  * @retval 0 if the socket is readable (data, connection request, end of the connection),
  *         -2 if st-util is asked to end (gdb_stop_signal) or on a socket error
  * @note   The time limit of poll() is needed: a signal that arrives just before a blocking call does
  *         not interrupt it, and on Windows no blocking call is interrupted.
  */
int32_t gdb_wait_readable(int32_t fd) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;

    while (!gdb_stop_signal) {
        errno = 0;
        int32_t ready = poll(&pfd, 1, STOP_POLL_MS);

        if(ready > 0) { return (pfd.revents & (POLLIN | POLLHUP) ? 0 : -2); }

        if(ready < 0 && errno != EINTR) { return (-2); }
    }

    return (-2);
}

/**
  * @brief  Send one packet of the GDB remote protocol and wait for its acknowledgement.
  * @param  fd   Socket of the GDB connection
  * @param  data Packet data, NUL terminated
  * @retval 0 on success, -2 on a socket or allocation error
  * @note   The packet is sent again until GDB acknowledges it with '+'.
  */
int32_t gdb_send_packet(int32_t fd, const char* data) {
    uint32_t data_length = (uint32_t) strlen(data);
    int32_t length = data_length + 4;
    char* packet = malloc(length); // '$' data (hex) '#' cksum (hex)

    if(packet == NULL) {
        return (-2);
    }

    memset(packet, 0, length);

    packet[0] = '$';

    uint8_t cksum = 0;

    for(uint32_t i = 0; i < data_length; i++) {
        packet[i + 1] = data[i];
        cksum += data[i];
    }

    packet[length - 3] = '#';
    packet[length - 2] = hex[cksum >> 4];
    packet[length - 1] = hex[cksum & 0xf];

    while (1) {
        if(write(fd, packet, length) != length) {
            free(packet);
            return (-2);
        }

        char ack;

        if(gdb_wait_readable(fd) || read(fd, &ack, 1) != 1) {
            free(packet);
            return (-2);
        }

        if(ack == '+') {
            free(packet);
            return (0);
        }
    }
}

#define ALLOC_STEP 1024

/**
  * @brief  Receive one packet of the GDB remote protocol and acknowledge it.
  * @param  fd     Socket of the GDB connection
  * @param  buffer Receives the packet data without '$', '#' and checksum,
  *                NUL terminated, allocated with malloc()
  * @retval Length of the packet data, -2 on a socket or allocation error
  * @note   A packet with a wrong checksum is answered with '-' and received
  *         again; the checksum is computed anew for each attempt.
  */
int32_t gdb_recv_packet(int32_t fd, char** buffer) {
    uint32_t packet_size = ALLOC_STEP + 1, packet_idx = 0;
    uint8_t cksum = 0;
    char recv_cksum[3] = {0};
    char* packet_buffer = malloc(packet_size);
    uint32_t state;

    if(packet_buffer == NULL) {
        return (-2);
    }

start:
    state = 0;
    packet_idx = 0;
    cksum = 0; // a resent packet is summed up from the beginning
    /*
     * 0: waiting $
     * 1: data, waiting #
     * 2: cksum 1
     * 3: cksum 2
     * 4: fin
     */

    char c;

    while (state != 4) {
        if(gdb_wait_readable(fd) || read(fd, &c, 1) != 1) {
            free(packet_buffer);
            return (-2);
        }

        switch (state) {
        case 0:

            if(c != '$') { /* ignore */
            } else {
                state = 1;
            }

            break;

        case 1:

            if(c == '#') {
                state = 2;
            } else {
                packet_buffer[packet_idx++] = c;
                cksum += c;

                if(packet_idx == packet_size) {
                    packet_size += ALLOC_STEP;
                    void* p = realloc(packet_buffer, packet_size);

                    if(p != NULL) {
                        packet_buffer = p;
                    } else {
                        free(packet_buffer);
                        return (-2);
                    }
                }
            }

            break;

        case 2:
            recv_cksum[0] = c;
            state = 3;
            break;

        case 3:
            recv_cksum[1] = c;
            state = 4;
            break;
        }
    }

    uint8_t recv_cksum_int = strtoul(recv_cksum, NULL, 16);

    if(recv_cksum_int != cksum) {
        char nack = '-';

        if(write(fd, &nack, 1) != 1) {
            free(packet_buffer);
            return (-2);
        }

        goto start;
    } else {
        char ack = '+';

        if(write(fd, &ack, 1) != 1) {
            free(packet_buffer);
            return (-2);
        }
    }

    packet_buffer[packet_idx] = 0;
    *buffer = packet_buffer;

    return (packet_idx);
}

/*
 * Here we skip any characters which are not \x03, GDB interrupt.
 * As we use the mode with ACK, in a (very unlikely) situation of a packet lost
 * because of this skipping, it will be resent anyway.
 */
int32_t gdb_check_for_interrupt(int32_t fd) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;

    errno = 0;
    int32_t ready = poll(&pfd, 1, 0);

    if(ready < 0 && errno != EINTR) { return (-2); }

    if(ready > 0) {
        if(!(pfd.revents & (POLLIN | POLLHUP))) { return (-2); }

        char c;

        if(read(fd, &c, 1) != 1) {
            return (-2);
        }

        if(c == '\x03') {
            return (1); // ^C
        }
    }

    return (0);
}
