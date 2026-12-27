/**
  ******************************************************************************
  * @file             usb_list.c
  * @brief            Hardware-free test of the USB enumeration (libusb mock)
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Puts ST-LINKs and other devices on the USB bus of the mock in mock_libusb.c
 * and checks
 *  - stlink_list_usb(): no device, several devices, other ST devices skipped,
 *    serials in both formats, unreadable serials, port paths (also one deeper
 *    than libusb allows), libusb errors, out of memory; only GET_DESCRIPTOR
 *    requests for string descriptors are sent, no interface is claimed and no
 *    ST-LINK command is sent; every handle and context is released
 *  - stlink_list_usb_free(): NULL safe, sets the list to NULL
 *  - stlink_open_usb() and stlink_probe_usb(): select the same ST-LINKs as before
 *    the common filter and serial helper were extracted; stlink_probe_usb()
 *    releases the libusb context also if the device list cannot be read
 *  - stlink_open_usb_at(): opens the ST-LINK at the given bus and address and no
 *    other device; fails cleanly (NULL, nothing left open) for a bus or address
 *    without a usable ST-LINK
 * Leaks are reported when the test is built with AddressSanitizer.
 */


/* === Private Includes === */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stlink.h>
#include <logging.h>
#include <stlink_error.h>
#include <stlink_hw.h>
#include <usb.h>

#include "mock_libusb.h"
#include "test_util.h"


/* === Private Defines === */

#define VID_OTHER         0x1d6b // vendor id of another manufacturer (Linux Foundation root hub)
#define PID_ST_VCP        0x5740 // ST virtual COM port of an STM32 application, not an ST-LINK
#define PID_ST_DFU        0xdf11 // ST DFU bootloader, not an ST-LINK


/* === Private Structures === */


/* === Variables === */


/* === Functions === */

/**
  * @brief  Mock of libusb_bulk_transfer(), the transport of the ST-LINK commands.
  * @param  handle      The handle
  * @param  endpoint    The endpoint
  * @param  data        The data
  * @param  length      Length of @p data
  * @param  transferred Receives the number of bytes transferred, 0
  * @param  timeout     Timeout in ms
  * @retval LIBUSB_ERROR_IO
  */
int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout) {
    (void)handle;
    (void)endpoint;
    (void)data;
    (void)length;
    (void)timeout;

    if(transferred != NULL) { *transferred = 0; }

    calls.bulk++;
    return (LIBUSB_ERROR_IO);
}

/**
  * @brief  Private Helper Function
  *         Put the bus used by most checks on the mock bus.
  * @param  None
  * @retval None
  * @note   In this order: a root hub, an ST-LINK/V2 with a string serial, the
  *         virtual COM port of an STM32 application with a serial of the same
  *         length, an ST-LINK/V2-1 with a binary serial, an STLINK-V3 that
  *         cannot be opened, an STLINK-V3PWR whose serial cannot be read, an
  *         STLINK-V3 without device descriptor, the DFU bootloader of ST and an
  *         ST-LINK/V2 whose serial is returned with a wrong length.
  *         The root hub has no port path, the ST-LINK/V2-1 sits behind 7 hubs
  *         (the deepest path libusb reports) and the STLINK-V3PWR behind 8 (too
  *         deep, libusb_get_port_numbers() fails).
  */
static void mock_standard_bus(void) {
    static const uint8_t binary[12] = {0x55, 0xff, 0x6b, 0x06, 0x49, 0x77, 0x56, 0x52, 0x29, 0x26, 0x18, 0x87};
    static const uint8_t deep[MOCK_PORT_DEPTH_MAX] = {1, 2, 3, 4, 5, 6, 7, 1};
    struct mock_device *d;

    mock_reset();
    mock_add(VID_OTHER, 0x0002, MOCK_SERIAL_UNREADABLE, NULL)->port_depth = 0;
    mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_32L, MOCK_SERIAL_ASCII, "0670FF484849785087085717");
    mock_add(STLINK_USB_VID_ST, PID_ST_VCP, MOCK_SERIAL_ASCII, "AAAAAAAAAAAAAAAAAAAAAAAA"); // serial of the same length
    d = mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_NUCLEO, MOCK_SERIAL_BINARY, NULL);
    memcpy(d->binary, binary, sizeof(binary));
    memcpy(d->ports, deep, STLINK_USB_PORT_PATH_MAX);
    d->port_depth = STLINK_USB_PORT_PATH_MAX;
    mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_V3S_PID, MOCK_SERIAL_ASCII,
             "003A00333033510135383538")->open_error = LIBUSB_ERROR_ACCESS;
    d = mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_V3P, MOCK_SERIAL_UNREADABLE, NULL);
    memcpy(d->ports, deep, MOCK_PORT_DEPTH_MAX);
    d->port_depth = MOCK_PORT_DEPTH_MAX;
    mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_V3E_PID, MOCK_SERIAL_ASCII,
             "001C00283132511138363431")->descriptor_error = true;
    mock_add(STLINK_USB_VID_ST, PID_ST_DFU, MOCK_SERIAL_ASCII, "BBBBBBBBBBBBBBBBBBBBBBBB");
    mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_32L, MOCK_SERIAL_TRUNCATED, "0663FF535155878281151932");
}

/**
  * @brief  Private Helper Function
  *         Check one entry of the list against its mock device.
  * @param  info     The entry
  * @param  d        The mock device
  * @param  stlink_v Expected generation
  * @param  serial   Expected serial, "" if it cannot be read
  * @retval None
  */
static void check_entry(const struct stlink_usb_info *info, const struct mock_device *d, uint32_t stlink_v,
                        const char *serial) {
    CHECK(info != NULL);

    if(info == NULL) { return; }

    CHECK(info->vid == d->vid);
    CHECK(info->pid == d->pid);
    CHECK(info->stlink_v == stlink_v);
    CHECK(info->name != NULL && info->name == stlink_hw_lookup(d->pid)->name);
    CHECK(info->bus == d->bus);
    CHECK(info->address == d->address);
    CHECK(strcmp(info->serial, serial) == 0);

    // a path deeper than STLINK_USB_PORT_PATH_MAX is not reported
    if(d->port_depth <= STLINK_USB_PORT_PATH_MAX) {
        CHECK(info->port_path_len == d->port_depth);
        CHECK(memcmp(info->port_path, d->ports, d->port_depth) == 0);
    } else {
        CHECK(info->port_path_len == 0);
    }
}

/**
  * @brief  Private Helper Function
  *         stlink_list_usb() with several devices on the bus.
  * @param  None
  * @retval None
  */
static void check_list_devices(void) {
    struct stlink_usb_info *list = NULL;
    struct stlink_usb_info *info;

    mock_standard_bus();
    int32_t n = stlink_list_usb(&list);

    CHECK(n == 5);
    info = list;
    check_entry(info, &mock_bus[1], 2, "0670FF484849785087085717");
    info = (info != NULL) ? info->next : NULL;
    check_entry(info, &mock_bus[3], 2, "55FF6B064977565229261887"); // port path of 7 entries
    info = (info != NULL) ? info->next : NULL;
    check_entry(info, &mock_bus[4], 3, "");  // cannot be opened
    info = (info != NULL) ? info->next : NULL;
    check_entry(info, &mock_bus[5], 3, "");  // serial cannot be read, port path too deep
    info = (info != NULL) ? info->next : NULL;
    check_entry(info, &mock_bus[8], 2, "");  // serial of a wrong length
    info = (info != NULL) ? info->next : NULL;
    CHECK(info == NULL);

    // other devices are not opened, ST-LINKs only once
    CHECK(mock_bus[0].opens == 0 && mock_bus[2].opens == 0 && mock_bus[6].opens == 0 && mock_bus[7].opens == 0);
    CHECK(mock_bus[1].opens == 1 && mock_bus[3].opens == 1 && mock_bus[4].opens == 1 && mock_bus[5].opens == 1);
    CHECK(mock_bus[8].opens == 1);

    // only the serial was read: no ST-LINK command, no interface claimed
    CHECK(calls.get_descriptor > 0);
    CHECK(calls.other_control == 0);
    CHECK(calls.claim == 0 && calls.configuration == 0 && calls.kernel_driver == 0 && calls.bulk == 0);
    CHECK(mock_released());

    stlink_list_usb_free(&list);
    CHECK(list == NULL);
}

/**
  * @brief  Private Helper Function
  *         stlink_list_usb() without ST-LINKs, with libusb errors and out of memory.
  * @param  None
  * @retval None
  */
static void check_list_errors(void) {
    struct stlink_usb_info *list;
    int32_t n;

    // no device at all
    mock_reset();
    list = (struct stlink_usb_info *)(uintptr_t)0xdeadbeef; // like an uninitialised variable
    n = stlink_list_usb(&list);
    CHECK(n == 0 && list == NULL);
    CHECK(calls.init == 1 && mock_released());

    // other devices only
    mock_reset();
    mock_add(VID_OTHER, 0x0002, MOCK_SERIAL_UNREADABLE, NULL);
    mock_add(STLINK_USB_VID_ST, PID_ST_VCP, MOCK_SERIAL_ASCII, "AAAAAAAAAAAAAAAAAAAAAAAA");
    mock_add(STLINK_USB_VID_ST, PID_ST_DFU, MOCK_SERIAL_ASCII, "BBBBBBBBBBBBBBBBBBBBBBBB");
    n = stlink_list_usb(&list);
    CHECK(n == 0 && list == NULL);
    CHECK(mock_bus[0].opens == 0 && mock_bus[1].opens == 0 && mock_bus[2].opens == 0);
    CHECK(mock_released());

    // libusb_init() fails
    mock_standard_bus();
    mock_init_error = LIBUSB_ERROR_OTHER;
    list = (struct stlink_usb_info *)(uintptr_t)0xdeadbeef;
    n = stlink_list_usb(&list);
    CHECK(n == -1 && list == NULL);
    CHECK(calls.list == 0 && mock_released());

    // libusb_get_device_list() fails
    mock_standard_bus();
    mock_list_error = LIBUSB_ERROR_NO_MEM;
    list = (struct stlink_usb_info *)(uintptr_t)0xdeadbeef;
    n = stlink_list_usb(&list);
    CHECK(n == -1 && list == NULL);
    CHECK(calls.init == 1 && mock_released());

    // out of memory for the second entry: the first one is released again
    mock_standard_bus();
    calloc_fail_in = 1;
    list = (struct stlink_usb_info *)(uintptr_t)0xdeadbeef;
    n = stlink_list_usb(&list);
    CHECK(n == -1 && list == NULL);
    CHECK(calloc_fail_in == -1);
    CHECK(mock_released());

    // no place for the list
    mock_standard_bus();
    CHECK(stlink_list_usb(NULL) == -1);
    CHECK(calls.init == 0);

    // stlink_list_usb_free() is NULL safe
    list = NULL;
    stlink_list_usb_free(&list);
    CHECK(list == NULL);
    stlink_list_usb_free(NULL);
}

/**
  * @brief  Private Helper Function
  *         stlink_open_usb() and stlink_probe_usb() select the ST-LINKs as before.
  * @param  None
  * @retval None
  * @note   libusb_claim_interface() fails (mock_claim_error), so both stop before
  *         the first ST-LINK command; the claimed device shows the selection.
  */
static void check_open_and_probe(void) {
    char serial[STLINK_SERIAL_BUFFER_SIZE];
    stlink_t *sl;

    // by serial, binary format: the serial as hex string selects the ST-LINK/V2-1
    mock_standard_bus();
    strcpy(serial, "55FF6B064977565229261887");
    sl = stlink_open_usb(UWARN, CONNECT_NORMAL, serial, 0);
    CHECK(sl == NULL);
    CHECK(mock_bus[3].claims == 1 && calls.claim == 1);
    CHECK(mock_bus[0].opens == 0 && mock_bus[2].opens == 0 && mock_bus[7].opens == 0);
    CHECK(calls.bulk == 0 && mock_released());

    // without serial: the last ST-LINK in the device list whose serial can be read
    mock_standard_bus();
    sl = stlink_open_usb(UWARN, CONNECT_NORMAL, NULL, 0);
    CHECK(sl == NULL);
    CHECK(mock_bus[3].claims == 1 && calls.claim == 1);
    CHECK(mock_bus[8].opens == 1 && mock_bus[5].opens == 1 && mock_bus[4].opens == 1); // tried, no valid serial
    CHECK(mock_bus[2].opens == 0 && mock_bus[7].opens == 0); // other ST devices not opened
    CHECK(mock_released());

    // unknown serial, or the serial of a device that is not an ST-LINK
    mock_standard_bus();
    strcpy(serial, "AAAAAAAAAAAAAAAAAAAAAAAA");
    sl = stlink_open_usb(UWARN, CONNECT_NORMAL, serial, 0);
    CHECK(sl == NULL && calls.claim == 0 && mock_bus[2].opens == 0);
    CHECK(mock_released());

    // probe: one thread per ST-LINK, other ST devices are skipped
    mock_reset();
    mock_add(STLINK_USB_VID_ST, PID_ST_VCP, MOCK_SERIAL_ASCII, "AAAAAAAAAAAAAAAAAAAAAAAA");
    mock_add(STLINK_USB_VID_ST, STLINK_USB_PID_STLINK_V2_1, MOCK_SERIAL_ASCII, "066DFF515055657867193622");
    mock_add(VID_OTHER, 0x0003, MOCK_SERIAL_UNREADABLE, NULL);
    stlink_t **devs = NULL;
    uint32_t n = stlink_probe_usb(&devs, CONNECT_NORMAL, 0);
    CHECK(n == 0);
    CHECK(mock_bus[1].claims == 1 && calls.claim == 1);
    CHECK(mock_bus[0].opens == 0 && mock_bus[2].opens == 0);
    CHECK(calls.bulk == 0 && mock_released());
    stlink_probe_usb_free(&devs, n);
    CHECK(devs == NULL);

    // probe: the device list cannot be read, the default context is released nevertheless
    mock_standard_bus();
    mock_list_error = LIBUSB_ERROR_NO_MEM;
    devs = (stlink_t **)(uintptr_t)0xdeadbeef; // like an uninitialised variable
    n = stlink_probe_usb(&devs, CONNECT_NORMAL, 0);
    CHECK(n == 0 && devs == NULL);
    CHECK(calls.init == 1 && mock_released());
}

/**
  * @brief  Private Helper Function
  *         stlink_open_usb_at() opens the ST-LINK at the given bus and address.
  * @param  None
  * @retval None
  * @note   As in check_open_and_probe(), libusb_claim_interface() fails, so the
  *         open stops before the first ST-LINK command and returns NULL; the
  *         claimed device shows the selection.
  */
static void check_open_at(void) {
    stlink_t *sl;
    uint32_t opens;

    // the first ST-LINK/V2 of the bus, although another one with the same product
    // id comes later in the device list (the search by serial starts at its end)
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, mock_bus[1].bus, mock_bus[1].address, 0);
    CHECK(sl == NULL);
    CHECK(mock_bus[1].claims == 1 && calls.claim == 1);
    opens = 0;

    for(uint32_t i = 0; i < mock_count; i++) {
        if(i != 1) { opens += mock_bus[i].opens; }
    }

    CHECK(opens == 0 && mock_bus[1].opens == 1); // no other device opened
    CHECK(calls.bulk == 0 && calls.other_control == 0 && mock_released());

    // the ST-LINK/V2-1 with a binary serial
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, mock_bus[3].address, 0);
    CHECK(sl == NULL);
    CHECK(mock_bus[3].claims == 1 && calls.claim == 1);
    CHECK(mock_bus[1].opens == 0 && mock_bus[8].opens == 0);
    CHECK(mock_released());

    // nothing at this address: NULL, no device opened, everything released
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, 99, 0);
    CHECK(sl == NULL);
    CHECK(stlink_last_error(sl) == STLINK_ERR_PARAM);
    CHECK(calls.open == 0 && calls.claim == 0 && calls.get_descriptor == 0);
    CHECK(calls.init == 1 && calls.list == 1 && mock_released());

    // address of an ST-LINK, but on another bus
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 2, mock_bus[1].address, 0);
    CHECK(sl == NULL && calls.open == 0 && calls.claim == 0 && mock_released());

    // a device of ST that is not an ST-LINK (virtual COM port) is not opened
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, mock_bus[2].address, 0);
    CHECK(sl == NULL && mock_bus[2].opens == 0 && calls.claim == 0 && mock_released());

    // an ST-LINK that cannot be opened (access rights)
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, mock_bus[4].address, 0);
    CHECK(sl == NULL && mock_bus[4].opens == 1 && calls.claim == 0 && mock_released());

    // an ST-LINK whose serial cannot be read: closed again, not claimed
    mock_standard_bus();
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, mock_bus[5].address, 0);
    CHECK(sl == NULL && mock_bus[5].opens == 1 && calls.claim == 0 && mock_released());

    // libusb_init() fails
    mock_standard_bus();
    mock_init_error = LIBUSB_ERROR_OTHER;
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, mock_bus[1].address, 0);
    CHECK(sl == NULL && calls.list == 0 && calls.open == 0 && mock_released());

    // out of memory for the handle
    mock_standard_bus();
    calloc_fail_in = 0;
    sl = stlink_open_usb_at(UWARN, CONNECT_NORMAL, 1, mock_bus[1].address, 0);
    CHECK(sl == NULL && calloc_fail_in == -1 && calls.init == 0 && mock_released());
}

/**
  * @brief  Run the checks.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int32_t main(void) {
    stlink_log_set_level(STLINK_LOG_ERROR);
    mock_claim_error = LIBUSB_ERROR_BUSY; // an open stops before the first ST-LINK command

    check_list_devices();
    check_list_errors();
    check_open_and_probe();
    check_open_at();

    return (test_result("test-usb-list", stdout));
}
