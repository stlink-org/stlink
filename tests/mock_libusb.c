/**
  ******************************************************************************
  * @file             mock_libusb.c
  * @brief            libusb mock of the hardware-free tests: a USB bus with ST-LINKs
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-22
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * Replaces the libusb functions called by the library with a mock of a USB bus
 * (linker option --wrap, see tests/CMakeLists.txt). A test puts devices on the
 * bus with mock_add(), adjusts their behaviour in struct mock_device and finds
 * the calls it caused in struct mock_calls. libusb_bulk_transfer(), the
 * transport of the ST-LINK commands, is defined by the test program.
 */


/* === Private Includes === */

#include <stdlib.h>
#include <string.h>

#include "mock_libusb.h"


/* === Private Defines === */

#define MOCK_SERIAL_INDEX 3 // index of the serial string descriptor


/* === Private Structures === */


/* === Variables === */

struct mock_device mock_bus[MOCK_MAX_DEVICES];
uint32_t mock_count = 0;
int32_t mock_init_error = 0;
ssize_t mock_list_error = 0;
int32_t mock_claim_error = 0;
int32_t calloc_fail_in = -1;
struct mock_calls calls;

static char ctx_tag; // its address is the libusb context


/* === Functions === */

/**
  * @brief  Clear the mock bus and the call counters.
  * @param  None
  * @retval None
  */
void mock_reset(void) {
    memset(mock_bus, 0, sizeof(mock_bus));
    memset(&calls, 0, sizeof(calls));
    mock_count = 0;
    mock_init_error = 0;
    mock_list_error = 0;
    calloc_fail_in = -1;
}

/**
  * @brief  Add a device to the mock bus.
  * @param  vid    USB vendor id
  * @param  pid    USB product id
  * @param  format Answer to the serial requests
  * @param  serial MOCK_SERIAL_ASCII, MOCK_SERIAL_TRUNCATED: the serial, otherwise unused
  * @retval The device, to adjust its behaviour
  * @note   Bus number 1, the address is the position on the bus plus 10, the
  *         port path is 2, position on the bus plus 1 (a hub at port 2 of the
  *         root hub).
  */
struct mock_device *mock_add(uint16_t vid, uint16_t pid, enum mock_serial format, const char *serial) {
    struct mock_device *d = &mock_bus[mock_count];

    d->vid = vid;
    d->pid = pid;
    d->bus = 1;
    d->address = (uint8_t)(10 + mock_count);
    d->ports[0] = 2;
    d->ports[1] = (uint8_t)(1 + mock_count);
    d->port_depth = 2;
    d->format = format;
    d->serial = serial;
    mock_count++;
    return (d);
}

/**
  * @brief  Private Helper Function
  *         Find the mock device of a libusb_device pointer.
  * @param  dev The pointer handed out by libusb_get_device_list()
  * @retval The device, NULL if unknown
  */
static struct mock_device *mock_of_dev(libusb_device *dev) {
    for(uint32_t i = 0; i < mock_count; i++) {
        if((libusb_device *)&mock_bus[i].dev_tag == dev) { return (&mock_bus[i]); }
    }

    return (NULL);
}

/**
  * @brief  Private Helper Function
  *         Find the mock device of a libusb_device_handle pointer.
  * @param  handle The pointer handed out by libusb_open()
  * @retval The device, NULL if unknown
  */
static struct mock_device *mock_of_handle(libusb_device_handle *handle) {
    for(uint32_t i = 0; i < mock_count; i++) {
        if((libusb_device_handle *)&mock_bus[i].handle_tag == handle) { return (&mock_bus[i]); }
    }

    return (NULL);
}

/**
  * @brief  Tell whether every libusb context, device list and handle was released.
  * @param  None
  * @retval true if all were released
  */
bool mock_released(void) {
    return (calls.init == calls.exit && calls.list == calls.list_free && calls.open == calls.close);
}

void *__real_calloc(size_t n, size_t size);

/**
  * @brief  calloc() of the library and the test, fails on request.
  * @param  n    Number of elements
  * @param  size Size of an element
  * @retval The memory, NULL for the failure selected with calloc_fail_in
  */
void *__wrap_calloc(size_t n, size_t size) {
    if(calloc_fail_in == 0) {
        calloc_fail_in = -1;
        return (NULL);
    }

    if(calloc_fail_in > 0) { calloc_fail_in--; }

    return (__real_calloc(n, size));
}

/**
  * @brief  Mock of libusb_init().
  * @param  ctx Receives the context, NULL for the default context
  * @retval mock_init_error
  */
int __wrap_libusb_init(libusb_context **ctx) {
    if(mock_init_error != 0) { return (mock_init_error); }

    if(ctx != NULL) { *ctx = (libusb_context *)&ctx_tag; }

    calls.init++;
    return (0);
}

/**
  * @brief  Mock of libusb_exit().
  * @param  ctx The context
  * @retval None
  */
void __wrap_libusb_exit(libusb_context *ctx) {
    (void)ctx;
    calls.exit++;
}

/**
  * @brief  Mock of libusb_set_option().
  * @param  ctx    The context
  * @param  option The option
  * @retval 0
  */
int __wrap_libusb_set_option(libusb_context *ctx, enum libusb_option option, ...) {
    (void)ctx;
    (void)option;
    return (0);
}

/**
  * @brief  Mock of libusb_get_device_list(): the devices of the mock bus.
  * @param  ctx  The context
  * @param  list Receives the NULL terminated list
  * @retval Number of devices, or mock_list_error
  */
ssize_t __wrap_libusb_get_device_list(libusb_context *ctx, libusb_device ***list) {
    (void)ctx;

    if(mock_list_error != 0) { return (mock_list_error); }

    libusb_device **devs = __real_calloc(mock_count + 1, sizeof(libusb_device *));

    if(devs == NULL) { return (LIBUSB_ERROR_NO_MEM); }

    for(uint32_t i = 0; i < mock_count; i++) { devs[i] = (libusb_device *)&mock_bus[i].dev_tag; }

    *list = devs;
    calls.list++;
    return ((ssize_t)mock_count);
}

/**
  * @brief  Mock of libusb_free_device_list().
  * @param  list          The list
  * @param  unref_devices Whether to unref the devices
  * @retval None
  */
void __wrap_libusb_free_device_list(libusb_device **list, int unref_devices) {
    (void)unref_devices;

    if(list == NULL) { return; }

    free(list);
    calls.list_free++;
}

/**
  * @brief  Mock of libusb_get_device_descriptor().
  * @param  dev  The device
  * @param  desc Receives the descriptor
  * @retval 0, LIBUSB_ERROR_OTHER for a device with descriptor_error
  */
int __wrap_libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *desc) {
    struct mock_device *d = mock_of_dev(dev);

    memset(desc, 0, sizeof(*desc));

    if(d == NULL || d->descriptor_error) { return (LIBUSB_ERROR_OTHER); }

    desc->bLength = LIBUSB_DT_DEVICE_SIZE;
    desc->bDescriptorType = LIBUSB_DT_DEVICE;
    desc->idVendor = d->vid;
    desc->idProduct = d->pid;
    desc->iSerialNumber = MOCK_SERIAL_INDEX;
    desc->bNumConfigurations = 1;
    return (0);
}

/**
  * @brief  Mock of libusb_get_bus_number().
  * @param  dev The device
  * @retval Its bus number
  */
uint8_t __wrap_libusb_get_bus_number(libusb_device *dev) {
    struct mock_device *d = mock_of_dev(dev);
    return ((d != NULL) ? d->bus : 0);
}

/**
  * @brief  Mock of libusb_get_device_address().
  * @param  dev The device
  * @retval Its address
  */
uint8_t __wrap_libusb_get_device_address(libusb_device *dev) {
    struct mock_device *d = mock_of_dev(dev);
    return ((d != NULL) ? d->address : 0);
}

/**
  * @brief  Mock of libusb_get_port_numbers().
  * @param  dev              The device
  * @param  port_numbers     Receives the port numbers from the root hub
  * @param  port_numbers_len Size of @p port_numbers
  * @retval Number of port numbers, LIBUSB_ERROR_OVERFLOW if @p port_numbers is
  *         too small (as documented for libusb), LIBUSB_ERROR_NOT_FOUND for an
  *         unknown device
  */
int __wrap_libusb_get_port_numbers(libusb_device *dev, uint8_t *port_numbers, int port_numbers_len) {
    struct mock_device *d = mock_of_dev(dev);

    if(d == NULL) { return (LIBUSB_ERROR_NOT_FOUND); }

    if(d->port_depth > port_numbers_len) { return (LIBUSB_ERROR_OVERFLOW); }

    memcpy(port_numbers, d->ports, d->port_depth);
    return ((int)d->port_depth);
}

/**
  * @brief  Mock of libusb_open().
  * @param  dev    The device
  * @param  handle Receives the handle
  * @retval 0, or the open_error of the device
  */
int __wrap_libusb_open(libusb_device *dev, libusb_device_handle **handle) {
    struct mock_device *d = mock_of_dev(dev);

    if(d == NULL) { return (LIBUSB_ERROR_NO_DEVICE); }

    d->opens++;

    if(d->open_error != 0) { return (d->open_error); }

    *handle = (libusb_device_handle *)&d->handle_tag;
    calls.open++;
    return (0);
}

/**
  * @brief  Mock of libusb_close().
  * @param  handle The handle
  * @retval None
  */
void __wrap_libusb_close(libusb_device_handle *handle) {
    if(mock_of_handle(handle) != NULL) { calls.close++; }
}

/**
  * @brief  Mock of libusb_control_transfer(), called by libusb_get_string_descriptor().
  * @param  handle       The handle
  * @param  request_type bmRequestType
  * @param  request      bRequest
  * @param  value        wValue
  * @param  w_index      wIndex
  * @param  data         Buffer of the data stage
  * @param  length       wLength
  * @param  timeout      Timeout in ms
  * @retval Number of bytes returned, or a libusb error
  * @note   Answers GET_DESCRIPTOR requests for string descriptors only; every
  *         other request is counted in calls.other_control and fails.
  */
int __wrap_libusb_control_transfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request,
                                   uint16_t value, uint16_t w_index, unsigned char *data, uint16_t length,
                                   unsigned int timeout) {
    struct mock_device *d = mock_of_handle(handle);
    uint8_t reply[64];
    uint32_t len;

    (void)w_index;
    (void)timeout;

    if(d == NULL || request_type != (LIBUSB_ENDPOINT_IN | LIBUSB_REQUEST_TYPE_STANDARD | LIBUSB_RECIPIENT_DEVICE) ||
       request != LIBUSB_REQUEST_GET_DESCRIPTOR || (value >> 8) != LIBUSB_DT_STRING) {
        calls.other_control++;
        return (LIBUSB_ERROR_PIPE);
    }

    calls.get_descriptor++;

    if((value & 0xff) == 0) {
        // string descriptor zero: the supported language, US English
        reply[0] = 4;
        reply[1] = LIBUSB_DT_STRING;
        reply[2] = 0x09;
        reply[3] = 0x04;
        len = 4;
    } else if((value & 0xff) == MOCK_SERIAL_INDEX &&
              (d->format == MOCK_SERIAL_ASCII || d->format == MOCK_SERIAL_TRUNCATED)) {
        len = 2 + 2 * (uint32_t)strlen(d->serial);
        reply[0] = (uint8_t)len;
        reply[1] = LIBUSB_DT_STRING;

        for(uint32_t i = 0; d->serial[i] != '\0'; i++) {
            reply[2 + 2 * i] = (uint8_t)d->serial[i];
            reply[3 + 2 * i] = 0;
        }
    } else if((value & 0xff) == MOCK_SERIAL_INDEX && d->format == MOCK_SERIAL_BINARY) {
        len = 2 + 2 * sizeof(d->binary);
        reply[0] = (uint8_t)len;
        reply[1] = LIBUSB_DT_STRING;

        for(uint32_t i = 0; i < sizeof(d->binary); i++) {
            reply[2 + 2 * i] = d->binary[i];
            reply[3 + 2 * i] = 0;
        }
    } else {
        return (LIBUSB_ERROR_PIPE); // stall: unreadable serial
    }

    if(len > length) { len = length; } // the device sends at most wLength bytes

    memcpy(data, reply, len);
    return ((int)len);
}

/**
  * @brief  Mock of libusb_get_string_descriptor_ascii().
  * @param  handle     The handle
  * @param  desc_index Index of the string descriptor
  * @param  data       Receives the NUL terminated string
  * @param  length     Size of @p data
  * @retval Length of the string, or a libusb error
  */
int __wrap_libusb_get_string_descriptor_ascii(libusb_device_handle *handle, uint8_t desc_index,
                                              unsigned char *data, int length) {
    struct mock_device *d = mock_of_handle(handle);

    if(d == NULL || desc_index != MOCK_SERIAL_INDEX ||
       (d->format != MOCK_SERIAL_ASCII && d->format != MOCK_SERIAL_TRUNCATED) ||
       length <= (int)strlen(d->serial)) {
        return (LIBUSB_ERROR_PIPE);
    }

    size_t len = (d->format == MOCK_SERIAL_TRUNCATED) ? 10 : strlen(d->serial);

    calls.get_descriptor++;
    memcpy(data, d->serial, len);
    data[len] = '\0';
    return ((int)len);
}

/**
  * @brief  Mock of libusb_kernel_driver_active().
  * @param  handle           The handle
  * @param  interface_number The interface
  * @retval 0, no kernel driver
  */
int __wrap_libusb_kernel_driver_active(libusb_device_handle *handle, int interface_number) {
    (void)handle;
    (void)interface_number;
    calls.kernel_driver++;
    return (0);
}

/**
  * @brief  Mock of libusb_detach_kernel_driver().
  * @param  handle           The handle
  * @param  interface_number The interface
  * @retval 0
  */
int __wrap_libusb_detach_kernel_driver(libusb_device_handle *handle, int interface_number) {
    (void)handle;
    (void)interface_number;
    calls.kernel_driver++;
    return (0);
}

/**
  * @brief  Mock of libusb_get_configuration().
  * @param  handle The handle
  * @param  config Receives the configuration, 1
  * @retval 0
  */
int __wrap_libusb_get_configuration(libusb_device_handle *handle, int *config) {
    (void)handle;
    *config = 1;
    calls.configuration++;
    return (0);
}

/**
  * @brief  Mock of libusb_set_configuration().
  * @param  handle        The handle
  * @param  configuration The configuration
  * @retval 0
  */
int __wrap_libusb_set_configuration(libusb_device_handle *handle, int configuration) {
    (void)handle;
    (void)configuration;
    calls.configuration++;
    return (0);
}

/**
  * @brief  Mock of libusb_claim_interface(): records the device.
  * @param  handle           The handle
  * @param  interface_number The interface
  * @retval mock_claim_error
  */
int __wrap_libusb_claim_interface(libusb_device_handle *handle, int interface_number) {
    struct mock_device *d = mock_of_handle(handle);

    (void)interface_number;

    if(d != NULL) { d->claims++; }

    calls.claim++;
    return (mock_claim_error);
}

/**
  * @brief  Mock of libusb_clear_halt().
  * @param  handle   The handle
  * @param  endpoint The endpoint
  * @retval 0
  */
int __wrap_libusb_clear_halt(libusb_device_handle *handle, unsigned char endpoint) {
    (void)handle;
    (void)endpoint;
    calls.bulk++;
    return (0);
}
