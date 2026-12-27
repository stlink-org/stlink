/**
  ******************************************************************************
  * @file             mock_libusb.h
  * @brief            libusb mock of the hardware-free tests: a USB bus with ST-LINKs
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-22
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

#ifndef MOCK_LIBUSB_H
#define MOCK_LIBUSB_H

/* === Public Includes === */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <usb.h>


/* === Public Defines === */

#define MOCK_MAX_DEVICES    10 // devices on the mock bus
#define MOCK_PORT_DEPTH_MAX 8  // port numbers a mock device can have, one more than libusb allows


/* === Public Structures === */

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
    uint32_t bulk;             ///< libusb_clear_halt(), and libusb_bulk_transfer() if the test program counts it
};


/* === Public Variables === */

extern struct mock_device mock_bus[MOCK_MAX_DEVICES]; // devices in the order of the device list
extern uint32_t mock_count;                           // devices on the bus
extern int32_t mock_init_error;                       // result of libusb_init()
extern ssize_t mock_list_error;                       // result of libusb_get_device_list(), 0 to succeed
extern int32_t mock_claim_error;                      // result of libusb_claim_interface(), kept by mock_reset()
extern int32_t calloc_fail_in;                        // calloc() calls until one fails, -1 for none
extern struct mock_calls calls;                       // calls of the mocked functions


/* === Public Functions === */

void mock_reset(void);
struct mock_device *mock_add(uint16_t vid, uint16_t pid, enum mock_serial format, const char *serial);
bool mock_released(void);

/* --- Functions called in place of the wrapped ones (linker option --wrap) --- */

void *__wrap_calloc(size_t n, size_t size);
int __wrap_libusb_init(libusb_context **ctx);
void __wrap_libusb_exit(libusb_context *ctx);
int __wrap_libusb_set_option(libusb_context *ctx, enum libusb_option option, ...);
ssize_t __wrap_libusb_get_device_list(libusb_context *ctx, libusb_device ***list);
void __wrap_libusb_free_device_list(libusb_device **list, int unref_devices);
int __wrap_libusb_get_device_descriptor(libusb_device *dev, struct libusb_device_descriptor *desc);
uint8_t __wrap_libusb_get_bus_number(libusb_device *dev);
uint8_t __wrap_libusb_get_device_address(libusb_device *dev);
int __wrap_libusb_get_port_numbers(libusb_device *dev, uint8_t *port_numbers, int port_numbers_len);
int __wrap_libusb_open(libusb_device *dev, libusb_device_handle **handle);
void __wrap_libusb_close(libusb_device_handle *handle);
int __wrap_libusb_control_transfer(libusb_device_handle *handle, uint8_t request_type, uint8_t request,
                                   uint16_t value, uint16_t w_index, unsigned char *data, uint16_t length,
                                   unsigned int timeout);
int __wrap_libusb_get_string_descriptor_ascii(libusb_device_handle *handle, uint8_t desc_index,
                                              unsigned char *data, int length);
int __wrap_libusb_kernel_driver_active(libusb_device_handle *handle, int interface_number);
int __wrap_libusb_detach_kernel_driver(libusb_device_handle *handle, int interface_number);
int __wrap_libusb_get_configuration(libusb_device_handle *handle, int *config);
int __wrap_libusb_set_configuration(libusb_device_handle *handle, int configuration);
int __wrap_libusb_claim_interface(libusb_device_handle *handle, int interface_number);
int __wrap_libusb_clear_halt(libusb_device_handle *handle, unsigned char endpoint);

/* The ST-LINK side of the commands: defined by each test program */
int __wrap_libusb_bulk_transfer(libusb_device_handle *handle, unsigned char endpoint, unsigned char *data,
                                int length, int *transferred, unsigned int timeout);

#endif // MOCK_LIBUSB_H
