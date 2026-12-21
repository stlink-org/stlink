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
 * Replaces the libusb functions called by the library with a mock of a USB bus
 * (linker option --wrap, see tests/CMakeLists.txt) and checks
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


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define MOCK_MAX_DEVICES 10   // devices on the mock bus
#define MOCK_SERIAL_INDEX 3   // index of the serial string descriptor

#define MOCK_PORT_DEPTH_MAX 8   // port numbers a mock device can have, one more than libusb allows

#define VID_OTHER         0x1d6b // vendor id of another manufacturer (Linux Foundation root hub)
#define PID_ST_VCP        0x5740 // ST virtual COM port of an STM32 application, not an ST-LINK
#define PID_ST_DFU        0xdf11 // ST DFU bootloader, not an ST-LINK


/* === Private Structures === */

/** How a mock device answers the requests for its serial number */
enum mock_serial {
    MOCK_SERIAL_ASCII,     ///< 24 character string descriptor (descriptor length 50)
    MOCK_SERIAL_BINARY,    ///< 12 binary bytes (descriptor length 26) of some ST-LINK firmware
    MOCK_SERIAL_TRUNCATED, ///< 24 character string descriptor, but the ASCII request returns 10 characters
    MOCK_SERIAL_UNREADABLE ///< the GET_DESCRIPTOR request fails
};

/** A device on the mock bus */
struct mock_device {
    uint16_t vid;              ///< USB vendor id
    uint16_t pid;              ///< USB product id
    uint8_t bus;               ///< bus number
    uint8_t address;           ///< address on the bus
    uint8_t ports[MOCK_PORT_DEPTH_MAX]; ///< port numbers from the root hub
    uint8_t port_depth;        ///< number of entries in ports
    int32_t open_error;        ///< result of libusb_open(), 0 to succeed
    bool descriptor_error;     ///< libusb_get_device_descriptor() fails
    enum mock_serial format;   ///< answer to the serial requests
    const char *serial;        ///< MOCK_SERIAL_ASCII, MOCK_SERIAL_TRUNCATED: the serial
    uint8_t binary[12];        ///< MOCK_SERIAL_BINARY: the serial bytes
    char dev_tag;              ///< its address is the libusb_device pointer
    char handle_tag;           ///< its address is the libusb_device_handle pointer
    uint32_t opens;            ///< calls of libusb_open()
    uint32_t claims;           ///< calls of libusb_claim_interface()
};

/** Calls of the mocked libusb functions */
struct mock_calls {
    uint32_t init;             ///< successful libusb_init()
    uint32_t exit;             ///< libusb_exit()
    uint32_t list;             ///< successful libusb_get_device_list()
    uint32_t list_free;        ///< libusb_free_device_list()
    uint32_t open;             ///< successful libusb_open()
    uint32_t close;            ///< libusb_close()
    uint32_t get_descriptor;   ///< GET_DESCRIPTOR requests for string descriptors
    uint32_t other_control;    ///< any other control request
    uint32_t claim;            ///< libusb_claim_interface()
    uint32_t configuration;    ///< libusb_get_configuration() and libusb_set_configuration()
    uint32_t kernel_driver;    ///< libusb_kernel_driver_active() and libusb_detach_kernel_driver()
    uint32_t bulk;             ///< libusb_bulk_transfer() and libusb_clear_halt(), i.e. ST-LINK commands
};


/* === Variables === */

static int32_t failures = 0;

static struct mock_device mock_bus[MOCK_MAX_DEVICES]; // devices in the order of the device list
static uint32_t mock_count = 0;                       // devices on the bus
static int32_t mock_init_error = 0;                   // result of libusb_init()
static ssize_t mock_list_error = 0;                   // result of libusb_get_device_list(), 0 to succeed
static int32_t calloc_fail_in = -1;                   // calloc() calls until one fails, -1 for none
static struct mock_calls calls;
static char ctx_tag;                                  // its address is the libusb context


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Clear the mock bus and the call counters.
  * @param  None
  * @retval None
  */
static void mock_reset(void) {
    memset(mock_bus, 0, sizeof(mock_bus));
    memset(&calls, 0, sizeof(calls));
    mock_count = 0;
    mock_init_error = 0;
    mock_list_error = 0;
    calloc_fail_in = -1;
}

/**
  * @brief  Private Helper Function
  *         Add a device to the mock bus.
  * @param  vid    USB vendor id
  * @param  pid    USB product id
  * @param  format Answer to the serial requests
  * @param  serial MOCK_SERIAL_ASCII, MOCK_SERIAL_TRUNCATED: the serial, otherwise unused
  * @retval The device, to adjust its behaviour
  * @note   Bus number 1, the address is the position on the bus plus 10, the
  *         port path is 2, position on the bus plus 1 (a hub at port 2 of the
  *         root hub).
  */
static struct mock_device *mock_add(uint16_t vid, uint16_t pid, enum mock_serial format, const char *serial) {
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
  * @brief  Private Helper Function
  *         Tell whether every libusb context, device list and handle was released.
  * @param  None
  * @retval true if all were released
  */
static bool mock_released(void) {
    return (calls.init == calls.exit && calls.list == calls.list_free && calls.open == calls.close);
}

void *__real_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size);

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

int __wrap_libusb_init(libusb_context **ctx);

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

void __wrap_libusb_exit(libusb_context *ctx);

/**
  * @brief  Mock of libusb_exit().
  * @param  ctx The context
  * @retval None
  */
void __wrap_libusb_exit(libusb_context *ctx) {
    (void)ctx;
    calls.exit++;
}

int __wrap_libusb_set_option(libusb_context *ctx, enum libusb_option option, ...);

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

ssize_t __wrap_libusb_get_device_list(libusb_context *ctx, libusb_device ***list);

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

void __wrap_libusb_free_device_list(libusb_device **list, int unref_devices);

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

int __wrap_libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *desc);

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

uint8_t __wrap_libusb_get_bus_number(libusb_device *dev);

/**
  * @brief  Mock of libusb_get_bus_number().
  * @param  dev The device
  * @retval Its bus number
  */
uint8_t __wrap_libusb_get_bus_number(libusb_device *dev) {
    struct mock_device *d = mock_of_dev(dev);
    return ((d != NULL) ? d->bus : 0);
}

uint8_t __wrap_libusb_get_device_address(libusb_device *dev);

/**
  * @brief  Mock of libusb_get_device_address().
  * @param  dev The device
  * @retval Its address
  */
uint8_t __wrap_libusb_get_device_address(libusb_device *dev) {
    struct mock_device *d = mock_of_dev(dev);
    return ((d != NULL) ? d->address : 0);
}

int __wrap_libusb_get_port_numbers(libusb_device *dev, uint8_t *port_numbers, int port_numbers_len);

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

int __wrap_libusb_open(libusb_device *dev, libusb_device_handle **handle);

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

void __wrap_libusb_close(libusb_device_handle *handle);

/**
  * @brief  Mock of libusb_close().
  * @param  handle The handle
  * @retval None
  */
void __wrap_libusb_close(libusb_device_handle *handle) {
    if(mock_of_handle(handle) != NULL) { calls.close++; }
}

int __wrap_libusb_control_transfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request,
                                   uint16_t value, uint16_t w_index, unsigned char *data, uint16_t length,
                                   unsigned int timeout);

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

int __wrap_libusb_get_string_descriptor_ascii(libusb_device_handle *handle, uint8_t desc_index,
                                              unsigned char *data, int length);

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

int __wrap_libusb_kernel_driver_active(libusb_device_handle *handle, int interface_number);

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

int __wrap_libusb_detach_kernel_driver(libusb_device_handle *handle, int interface_number);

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

int __wrap_libusb_get_configuration(libusb_device_handle *handle, int *config);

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

int __wrap_libusb_set_configuration(libusb_device_handle *handle, int configuration);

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

int __wrap_libusb_claim_interface(libusb_device_handle *handle, int interface_number);

/**
  * @brief  Mock of libusb_claim_interface(): records the device and fails.
  * @param  handle           The handle
  * @param  interface_number The interface
  * @retval LIBUSB_ERROR_BUSY, so that stlink_open_usb() stops before the first command
  */
int __wrap_libusb_claim_interface(libusb_device_handle *handle, int interface_number) {
    struct mock_device *d = mock_of_handle(handle);

    (void)interface_number;

    if(d != NULL) { d->claims++; }

    calls.claim++;
    return (LIBUSB_ERROR_BUSY);
}

int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout);

/**
  * @brief  Mock of libusb_bulk_transfer(), the transport of the ST-LINK commands.
  * @param  handle      The handle
  * @param  endpoint    The endpoint
  * @param  data        The data
  * @param  length      Length of @p data
  * @param  transferred Receives the number of bytes transferred, 0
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

int __wrap_libusb_clear_halt(libusb_device_handle *handle, unsigned char endpoint);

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
  * @note   The mock lets libusb_claim_interface() fail, so both stop before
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

    check_list_devices();
    check_list_errors();
    check_open_and_probe();
    check_open_at();

    if(failures != 0) {
        fprintf(stderr, "test-usb-list: %d check(s) failed\n", failures);
        return (1);
    }

    printf("test-usb-list: all checks passed\n");
    return (0);
}
