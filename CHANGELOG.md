# stlink Changelog

# v1.9.1

Release date: 2026-12-31

Updated system requirements:
- C-Standard: C17 (ISO/IEC 9899:2018)
- `cmake` >= 3.21.0
- `libusb` >= 1.0.24
- `libgtk-4-dev` >= 4.6

Features:

- STM32U59x_U5Ax: Write to secure region flash with st-flash ([#1450](https://github.com/stlink-org/stlink/pull/1450), commit [#84fd394](https://github.com/stlink-org/stlink/commit/84fd394c500e9df8203ea7a25d23e63ebc39cb59))
- [stlink-lib] Programmatically managed logging and progress reporting: log handler and log level for the application (including libusb messages), progress handler per device ([#1474](https://github.com/stlink-org/stlink/issues/1474))
- [stlink-lib] `stlink_md5_calculate()` and `stlink_checksum_calculate()` return the MD5 digest and checksum of a mapped file instead of printing them ([#1474](https://github.com/stlink-org/stlink/issues/1474))
- [stlink-lib] The `STLINK_F_*` feature flags are set according to the hardware generation and firmware version of the ST-LINK; new flags `STLINK_F_HAS_TARGET_VOLTAGE` and `STLINK_F_HAS_NRST` ([#1474](https://github.com/stlink-org/stlink/issues/1474))
- [doc] API documentation of stlink-lib, generated with Doxygen (`-DSTLINK_GENERATE_API_DOCS=ON`) ([#1474](https://github.com/stlink-org/stlink/issues/1474), commits [#b7a27bd](https://github.com/stlink-org/stlink/commit/b7a27bda980d7ace513d6fcef70c6060bb82f9cb), [#6d4d4b3](https://github.com/stlink-org/stlink/commit/6d4d4b3cad7375ee52f01d427993128e618c1289))
- [st-flash] Access to the option control registers FLASH_OPTCR1 of STM32F42x/F43x/F469/F479 (`--area=optcr1`) and FLASH_OPTCR2 of STM32F72x/F73x (`--area=optcr2`) ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#19e59b3](https://github.com/stlink-org/stlink/commit/19e59b308a5fb87ff06017e44700e5bfb220371a), [#898bc10](https://github.com/stlink-org/stlink/commit/898bc10e78eaa0b529329b8e072bc29be015fd4c))
- [stlink-lib] STM32H5/C5: option bytes can be read and written (FLASH_OPTSR_PRG with OPTSTRT); a value that changes PRODUCT_STATE (H5) or RDP_LEVEL (C5) is refused ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#898bc10](https://github.com/stlink-org/stlink/commit/898bc10e78eaa0b529329b8e072bc29be015fd4c), [#9bedf36](https://github.com/stlink-org/stlink/commit/9bedf3621ea687f1f9a333447223483842561333))
- [stlink-lib] New header `stlink_api.h` with the macros `STLINK_API`, `STLINK_LOCAL` and `STLINK_DEPRECATED()`; the functions of the public API are marked with `STLINK_API`, the shared library exports the same symbols as before (MinGW: linked with `--export-all-symbols`) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Accessor functions for the target description of a device handle (`stlink_get_flash_size()`, `stlink_get_chip_id()`, `stlink_get_version()`, ...) and the setters `stlink_set_verbose()`, `stlink_set_skip_erased_tail()`, `stlink_set_flash_size()`; applications no longer need to access the fields of `stlink_t` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New `stlink_read_mem()` reads target memory of any length from any address into a buffer of the application ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New `stlink_list_usb()`/`stlink_list_usb_free()` list the connected ST-LINKs (serial, VID/PID, generation, variant, bus/address) without connecting to them or their targets ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] SWO trace API in `swo_trace.h`: `stlink_trace_enable()`, `stlink_trace_disable()` and `stlink_trace_read()` are exported again (as up to v1.7.0); new `stlink_trace_configure_dbgmcu()`, `stlink_trace_configure_port()` and `stlink_trace_read_prescaler()` configure the target per family (DBGMCU, TPIU, SWO/SWTF on STM32H7) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_` prefixed names for all public functions: `stlink_log_message()`, `stlink_log_vmessage()`, `stlink_init_chipids()`, `stlink_map_file()`, `stlink_unmap_file()`, `stlink_buf_read_u32()`/`stlink_buf_write_u32()`; typedef `stlink_log_level_t` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New `stlink_lib_version()` returns the version of the library at run time ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New header `stlink_error.h`: `stlink_last_error()`, `stlink_clear_error()` and `stlink_error_string()` report the category of the last error of a handle (USB/st-server, target access, timeout, flash, not supported, parameter, file); the return values of the functions are unchanged ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] pkg-config file `stlink.pc` and CMake package (`find_package(stlink)`, targets `stlink::stlink-shared`/`stlink::stlink-static`) are installed ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New `stlink_register_chipid()` adds devices to the chip database without chip description files ([#1523](https://github.com/stlink-org/stlink/issues/1523), commit [#9041b69](https://github.com/stlink-org/stlink/commit/9041b691a903fccbd6fc29ab33347b2c66ad90d7))
- Added support for STM32H5E4/H5E5/H5F4/H5F5 (DEV_ID 0x47A) with 8 KB sectors and up to 256 sectors per bank ([#1529](https://github.com/stlink-org/stlink/pull/1529))
- Added support for STM32U3 series and SRAM flash loaders for STM32L5, STM32U3 and STM32U5 (burst programming on U3/U5) ([#1532](https://github.com/stlink-org/stlink/pull/1532))
- [stlink-lib] New `stlink_write_mem()` writes a buffer of any length to any address of the target memory ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New `stlink_open_usb_at()` opens the ST-LINK at a USB bus and address as listed by `stlink_list_usb()`; `struct stlink_usb_info` contains the USB port path; new setter `stlink_set_flash_pagesize()` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] New `stlink_read_dap_reg()`/`stlink_write_dap_reg()` access debug port and access port registers directly (USB backend, ST-LINK/V2 from J24 and STLINK-V3) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-server] New option `--version` (`-V`) as with the other tools ([#1519](https://github.com/stlink-org/stlink/issues/1519))

Updates & changes:

- [general] CI: Linux builds and tests also on Ubuntu 26.04 with GCC 15 and Clang 20, 21 and 22
- [stlink-gui] Migrated from GTK3 to GTK4 (>= 4.6)
- [stlink-lib] Logging: no direct output of the library to stdout/stderr, the open functions no longer override the log level, lines of parallel probes no longer mix, spdlog wrapper removed; the tools set their log level right after parsing the options ([#1474](https://github.com/stlink-org/stlink/issues/1474))
- [stlink-lib] ST-LINK hardware variants consolidated in `stlink_hw.c` (internal), with a consistent classification of the USB product ids; udev rules aligned ([#1474](https://github.com/stlink-org/stlink/issues/1474))
  - Firmware dependent functions are only used where supported: 512 byte 8 bit writes from STLINK-V3 J6, target voltage from ST-LINK/V2 J13, access port initialisation from ST-LINK/V2 J28
- [st-server] Remote protocol version 1.9.1: st-server and the tools must be of the same release ([#1474](https://github.com/stlink-org/stlink/issues/1474))
- [general] Coding conventions applied to the whole code base ([#1474](https://github.com/stlink-org/stlink/issues/1474))
- [general] The MSVC build script also creates the binary package ([#1516](https://github.com/stlink-org/stlink/pull/1516))
- [debian] Packaging updated to the Debian package 1.9.0-1: debhelper compat 14, Standards-Version 4.7.4, install path of the configs, symbols file (commit [#ab07acf](https://github.com/stlink-org/stlink/commit/ab07acf8ab4d738b3749be9db59545cdd92eed8b))
- [stlink-lib] Binary compatibility with v1.9.0 (`libstlink.so.1`) restored: layout of `flash_loader_t`, signatures of `calculate_F4_sectornum()`/`calculate_F7_sectornum()` (now documented as deprecated) and the export of `_parse_version()`; `STM32_FLASH_TYPE_L5_U5` is a deprecated alias of `STM32_FLASH_TYPE_L5`, STM32U5 devices report `STM32_FLASH_TYPE_U5` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Deprecated with a compiler warning: `md5_calculate()`, `stlink_checksum()`, `ugly_init()`, `stlink_v1_open()` (use `stlink_open_usb()`), `ugly_log()`, `init_chipids()`, `map_file()`, `unmap_file()`, `arg_parse_freq()` (command line parsing, the tools have their own copy), `stlink_run_at()`, `read_uint16()`, `write_uint16()`, `read_uint32()` and `write_uint32()` ([#1474](https://github.com/stlink-org/stlink/issues/1474), [#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Internal functions added since v1.9.0 (`stlink_hw_*`, `stlink_progress_*` except `stlink_set_progress_handler()`, `stlink_log_open_level()`, `stlink_log_unfiltered()`, `calculate_L4_dualbank()`, `calculate_L4_device_page()`, `get_stm32l5_u3_u5_flash_*()`, `is_flash_waiting_for_data_write()`, `calculate_F4/F7_device_sectornum()`, `stlink_buf_read_u16()`/`stlink_buf_write_u16()`) are not exported from the shared library ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Installed headers compile on their own and from C++ (`extern "C"`) and include each other with quotes; `helper.h` and `map_file.h` no longer need build macros; installed headers are listed explicitly ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Timeouts use a monotonic clock and stay correct when `time_ms()` wraps around ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `common_legacy.c` split into `adapter.c`, `target.c`, `device.c`, `ihex.c` and `file_io.c`; functions and exported symbols unchanged; the log messages of these functions carry the new file name as tag, e.g. `WARN device.c: unknown chip id!` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-trace] Uses the trace API of the library ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [tools] st-flash, st-info, st-util, st-trace and stlink-gui use the accessor functions, the setters and `stlink_read_mem()` instead of the fields of `stlink_t` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] Hardware-free tests (mocked target or libusb) for the new API, the USB backend, st-flash, the GDB server and the semihosting of st-util, the request dispatch of st-server, getopt and the options `--version` and `--freq` of the tools; `ctest` runs in every build type; `test-usb` and `test-sg_legacy` need an ST-LINK and are built, but no longer run by `ctest` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] `.git-blame-ignore-revs` for whitespace-only commits; CONTRIBUTING: hint for `git blame`, lines of at most 120 characters ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] getopt: SPDX license identifier; debian/copyright: clause 3 of the license named "Intel Corporation" ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [doc] Contribution guidelines: forks are created from and kept up to date with the `testing` branch ([#1522](https://github.com/stlink-org/stlink/pull/1522))
- [stlink-lib] The ST-LINK status codes 0x08, 0x09 and 0x42 are named in the log; a failed SWD entry without an answering target is reported with hints (power, VCC sense, wiring) ([#1528](https://github.com/stlink-org/stlink/pull/1528))
- [stlink-lib] STM32L5 and STM32U5 are separate flash types; DMA stop and restore fixed for STM32U5, voltage scaling only on STM32L5; watchdog stop in debug mode and access to the option control registers for L5/U3/U5 ([#1532](https://github.com/stlink-org/stlink/pull/1532))
- [stlink-lib] Source compatibility with v1.9.0: renamed register macros are kept as deprecated aliases, chip files with `flash_type L5_U5` are read again, `helper.h`/`map_file.h` include `<sys/time.h>`/`<sys/mman.h>` again; `logging_spdlog_wr.h` is not installed (`spdlogLog()` was never part of the library) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_read_mem()`/`stlink_write_mem()` do not cross 1 KiB boundaries in one transfer (MEM-AP TAR auto-increment); a WAIT status of the target is retried up to 8 times with increasing delay, as in OpenOCD; `stlink_read_mem()` logs failed reads at debug level, the callers report them ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_last_error()`: a handle returned by the open functions starts without error; failed calls keep the category of their own failure; more failures are categorised (register index, unknown chip id, target without ARM CPUID, trace, access port init, file write) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `init_chipids()`/`stlink_init_chipids()` take a `const char *` (binary compatible) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] GDB memory writes and semihosting use `stlink_write_mem()`/`stlink_read_mem()`: only the bytes of the range are written, nothing after a failed transfer, no length limit of 0xffff bytes ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] `stlink.pc` is written at install time with the prefix of the install step (`cmake --install --prefix`), on Windows relative to `${pcfiledir}`; `Libs.private` lists the libraries of the static library (threads, rt, Winsock); `stlinkConfig.cmake` finds libusb also without pkg-config ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] Install: the shared library only on Windows also into `bin`, GUI data and man pages below the install prefix (`CMAKE_INSTALL_DATADIR`, `CMAKE_INSTALL_MANDIR`); `-O` and `_FORTIFY_SOURCE` only if `CFLAGS` set none; librt only where `clock_gettime()` needs it; MinGW cross build reuses the libusb build ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [debian] Upstream `stlink.pc` and CMake package files used; `${shlibs:Depends}`/`${misc:Depends}`; the package is built without the general `-Werror`; debian/copyright: license text as in LICENSE.md, stanzas for getopt, `unistd.h` (CC BY-SA 3.0) and lib_md5 with their authors; `cmake` >= 3.21 as build dependency ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [doc] Tutorial, man pages (new: st-trace(1)), build instructions, version support and flash loader documentation follow the code; API documentation without Doxygen warnings, with pkg-config and find_package examples; origin of getopt documented ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [tools] Usage texts of st-flash, st-info and st-server corrected to what the parsers accept (`--remote`, `erase` without arguments, no size for `write`, short options of st-server) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] CI: package name `libusb-1.0-0-dev`; the workflows run with read-only permissions, the CodeQL job may upload its results ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] CPack packages: the DEB package depends on the run-time libraries (dpkg-shlibdeps) instead of build tools, suggests no build packages and has no postinst script calling `depmod`, which failed where kmod is not installed; the RPM package carries the package description ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] The gdb memory map is built from the device parameters and one table of chip specific regions instead of nine templates ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Flash code: one register table per flash type, shared sequences for erase, programming and option bytes ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] libusb backend simplified: one command frame, one SWD clock table ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Watchdog registers and chip description parser simplified ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [tools] One function opens the ST-LINK in all tools ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] One function for each group of gdb packets ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] Build system simplified: man pages without the pandocology module, header lists defined once, one CI job for Linux and macOS ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] CPack packages: the changelogs of the DEB and RPM package are derived from CHANGELOG.md ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] Tests: common helpers, one libusb mock and one CMake function for all test programs ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] Windows socket layer: unused fallback definitions removed ([#1519](https://github.com/stlink-org/stlink/issues/1519))

Fixes:

- [stlink-lib] Watchdogs are frozen during debug through the correct DBGMCU freeze registers on STM32F0/C0, F3/G4, C5/H5, L5/U5, H7 (WWDG1) and WL3x ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#d2db168](https://github.com/stlink-org/stlink/commit/d2db168b72e3c3f460a4abf99b7703bcb4b4162f), [#d66dc18](https://github.com/stlink-org/stlink/commit/d66dc185b5e7f2049a3feb5fa8b56e87772e544d))
- [st-trace] Trace port configuration per family: SWO and SWTF funnel on STM32H7 (no TPIU at 0xE0040000), correct DBGMCU_CR addresses for H7, C5/H5 and L5/U5, DBG_SLEEP no longer set on H5/L5/U5, prescaler read from SWO_CODR on H7 ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#d2db168](https://github.com/stlink-org/stlink/commit/d2db168b72e3c3f460a4abf99b7703bcb4b4162f), [#d66dc18](https://github.com/stlink-org/stlink/commit/d66dc185b5e7f2049a3feb5fa8b56e87772e544d), [#19e59b3](https://github.com/stlink-org/stlink/commit/19e59b308a5fb87ff06017e44700e5bfb220371a))
- [stlink-lib] Corrected register constants (L1 DMAEN mask, L4 CR_OPBITS and OPTR DBANK, H5 OPTKEYR, L5 NSSR OPTWERR, WB/WL DMAEN masks) and chip data (dev_type, ref_manual_id, option_base, dualbank and swo flags) ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#d2db168](https://github.com/stlink-org/stlink/commit/d2db168b72e3c3f460a4abf99b7703bcb4b4162f), [#d66dc18](https://github.com/stlink-org/stlink/commit/d66dc185b5e7f2049a3feb5fa8b56e87772e544d), [#19e59b3](https://github.com/stlink-org/stlink/commit/19e59b308a5fb87ff06017e44700e5bfb220371a))
- [stlink-lib] DMA clocks are gated through the correct RCC registers on STM32H5/U5, the L5 DMA mask includes DMAMUX1EN ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#d66dc18](https://github.com/stlink-org/stlink/commit/d66dc185b5e7f2049a3feb5fa8b56e87772e544d), [#19e59b3](https://github.com/stlink-org/stlink/commit/19e59b308a5fb87ff06017e44700e5bfb220371a))
- [stlink-lib] Flash error masks per chip with one helper for clearing and checking; on STM32H7 only programming and erase errors fail the check, CRCRDERR is cleared on chip id 0x450 ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#d66dc18](https://github.com/stlink-org/stlink/commit/d66dc185b5e7f2049a3feb5fa8b56e87772e544d), [#898bc10](https://github.com/stlink-org/stlink/commit/898bc10e78eaa0b529329b8e072bc29be015fd4c), [#9bedf36](https://github.com/stlink-org/stlink/commit/9bedf3621ea687f1f9a333447223483842561333))
- [stlink-lib] Flash erase: STM32H7A3/H7B0/H7B3 with the SSN field and 8 KB sectors; mass erase covers bank 2 of dual-bank F4 and F76x/F77x; dual-bank sector layout of F76x/F77x when nDBANK is cleared; L4/L4+ bank mode by device and flash size with 8 KB pages in single-bank mode; NSBKER stays cleared on L5 in single-bank mode ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#d66dc18](https://github.com/stlink-org/stlink/commit/d66dc185b5e7f2049a3feb5fa8b56e87772e544d), [#c5685d2](https://github.com/stlink-org/stlink/commit/c5685d2d71c0952489916724b9f4133cfde6f8e1))
- [stlink-lib] STM32L1: OPTVERRUSR is checked on Cat.3 to Cat.6 devices only; `lock_flash_option()` and `is_flash_option_locked()` check their register reads ([#1513](https://github.com/stlink-org/stlink/issues/1513), commits [#19e59b3](https://github.com/stlink-org/stlink/commit/19e59b308a5fb87ff06017e44700e5bfb220371a), [#898bc10](https://github.com/stlink-org/stlink/commit/898bc10e78eaa0b529329b8e072bc29be015fd4c))
- [st-util] Flash regions of STM32F7 and F42x/F43x are built from the sector layout ([#1513](https://github.com/stlink-org/stlink/issues/1513), commit [#19e59b3](https://github.com/stlink-org/stlink/commit/19e59b308a5fb87ff06017e44700e5bfb220371a))
- [st-trace] Wrong DBGMCU register address used for STM32L5/U5/H5 ([#1518](https://github.com/stlink-org/stlink/pull/1518))
- [st-server] Requests for backend functions the local backend does not implement (e.g. JTAG mode with the libusb backend) are answered with an error instead of crashing st-server ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_set_swdclk()` and the special register functions return -1 instead of calling a NULL pointer if the backend does not implement them (legacy ST-LINK/V1 backend); the same applies to the trace functions ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_parse_ihex()`: files with a single data byte are accepted, data records of length 0 no longer cause an out-of-bounds write, records beyond 4 GiB are rejected ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_fread()`: only reads in the flash are limited to the end of the flash, SRAM and system memory are read with the given size; no padding bytes in the file; read errors are reported; size 0 outside the flash is an error ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Flash write: no read past the end of the data buffer for odd lengths or a partial last word (STM32L0/L1); the bytes behind the image up to the end of the last programming unit are programmed with the erased value instead of stale SRAM or buffer content (STM32F0/F1/F3, F2/F4/F7, L4, H7); the page alignment check is no longer skipped for odd lengths ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] OTP write: a range ending exactly at the end of the OTP area is accepted ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Writing the OTP area or the option bytes no longer starts the core with a program counter taken from the written data; a flash image is started only after a successful write, and not if its reset vector cannot be read ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-flash] `--format ihex` writes the parsed data to the OTP area and the option bytes instead of the text of the file; the target is reset after writing them ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] USB backend: memory reads and 8 bit writes check the status of the access on the target (GETLASTRWSTATUS/GETLASTRWSTATUS2); a bus or access port fault is reported as an error, also for register reads on STM32H5 (AP1) and secure addresses; STM32H5 chip id detection adapted ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_verify_write_flash()`, `stlink_mwrite_sram()`, `stlink_fwrite_sram()`, `check_file()` and `stlink_fcheck_flash()` report failed target transfers ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_probe_usb()` sets the device array to NULL on libusb errors; `stlink_probe_usb_free()` no longer leaks the array when no ST-LINK was found ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_reset()` returns -1 if NRST cannot be released or the reset type is unknown, failed register accesses during resets are logged; `stlink_run()` only corrects the Thumb bit after a successful xPSR read ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32G0: no spurious "Flash base use default L0 address" warning on every debug entry ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-gui] Failed memory reads are detected ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-flash] `--flash` is rejected if the flash would end beyond the 32 bit address space ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] F4 sector number calculation for F413 and F423 ([#1521](https://github.com/stlink-org/stlink/pull/1521))
- [stlink-lib] F2/F4: sector erase above 512 KB of single-bank devices and in bank 2 of dual-bank devices ([#1521](https://github.com/stlink-org/stlink/pull/1521), commit [#2f609b8](https://github.com/stlink-org/stlink/commit/2f609b81fb78106fa7f660594925950844818294))
- [general] The RPM package no longer claims the /lib directories; the installation failed where /lib is a symlink (e.g. AlmaLinux 10) ([#1524](https://github.com/stlink-org/stlink/issues/1524), commit [#82ad892](https://github.com/stlink-org/stlink/commit/82ad892d71e909f74a579cb7f980fa902dd0e0ce))
- [st-flash] [st-util] The flash loader faulted on firmware that forbids execution from SRAM: the target is reset and the core halted at the reset vector before writing (st-flash: unless `--hot-plug` or `--connect-under-reset` is given); man pages updated ([#1530](https://github.com/stlink-org/stlink/issues/1530), commits [#465e0ae](https://github.com/stlink-org/stlink/commit/465e0aea31d65f62c903c3e92eb2acb115db4e0c), [#2cd8129](https://github.com/stlink-org/stlink/commit/2cd81297be79a19a9303a0bb60e26361692e5864))
- [st-util] GDB unwinds exception frames from the process stack (msp/psp described in the m-system feature) ([#1530](https://github.com/stlink-org/stlink/issues/1530), commit [#2cd8129](https://github.com/stlink-org/stlink/commit/2cd81297be79a19a9303a0bb60e26361692e5864))
- [stlink-lib] Only ST-LINK devices are opened, other ST USB devices are skipped ([#1531](https://github.com/stlink-org/stlink/issues/1531), commit [#17289dd](https://github.com/stlink-org/stlink/commit/17289ddd293301ea473e054a5db4df388b31a579))
- [stlink-lib] Undefined behaviour in the definition of `STM32_REG_DHCSR_DBGKEY` (shift into the sign bit of `int`) ([#1533](https://github.com/stlink-org/stlink/pull/1533))
- [stlink-lib] Watchdog stop bits on STM32F1 are kept when the trace is configured (DBGMCU_CR read-modify-write); watchdog freeze registers checked against the reference manuals ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Option bytes: the range is checked per family before the flash is unlocked (no read beyond the data, no shifted value in the option register, no overrun for lengths not a multiple of 4); STM32L5/U3/U5 `--area=optcr` wrote a wrong FLASH_OPTR value (bytes shifted by 4/8/12 bits, TZEN could be set); STM32U0 option bytes are read from FLASH_OPTR; L5/U3 set the voltage range also with an unlocked flash, U3/U5 do not start with data waiting in the write buffer ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Flash: a page size of 0 no longer causes endless loops or divisions by zero; `stlink_flash_loader_run()` reports a failed register write, start or read of the remaining count; unaligned ranges are read and compared without bytes outside the range; `stlink_set_flash_size()` also checks the secure flash alias of L5/U3/U5; `stlink_mwrite_flash()` handles the OTP area like `stlink_fwrite_flash()` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] ST-LINK/V1 (libusb backend): reply length, signature and status of the status block are checked; `stlink_probe_usb()` releases the libusb context on errors; `stlink_target_connect()` with connect under reset drives NRST only where supported and fails if NRST cannot be released; `stlink_trace_configure_port()` reports failed writes; st-server answers requests for any missing backend function with an error ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-flash] Intel HEX data with gaps is rejected for the OTP area and the option bytes instead of writing 0xff; `--opt` applies to Intel HEX files; exit code: a failed reset (`erase`, `--reset`) or a failed write of an option register is an error; one reset with `--reset reset`; SRAM read without size ends at the end of SRAM; the core is resumed at the end only if it is halted ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Malformed GDB packets are answered with an error instead of crashing st-util or using bytes of an earlier packet; GDB reads ('m') return the full range; qXfer reads use the requested offset and escape the data; register replies of 8 bit registers have 2 hex digits; a packet resent after a checksum error is accepted; semihosting reads above 64 KiB are not truncated ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-info] [st-trace] [stlink-gui] `st-info --descr` closes the ST-LINK for an unknown chip id; `st-trace --version` prints no error about the chip files; stlink-gui writes at the address entered in the flash dialog, reports failed exports and does not show the previous file after a failed load ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] The tests that replace functions with `--wrap` build with link time optimization (Debian/Ubuntu default flags); Windows headers declare C linkage for C++ ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-gui] A file is loaded into a buffer of its own, which replaces the previous one at the end (CodeQL `cpp/use-after-free`); binary files of more than `G_MAXINT` - 1024 bytes are rejected; the memory view no longer reads behind a buffer whose size is no multiple of 4 ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-server] `--freq` is parsed as in the other tools (kHz, suffix `k` or `M`) and an invalid value is rejected; the value was multiplied by 1000, so the highest frequency was always selected ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Semihosting: SYS_OPEN rejects mode 12 (read behind the table of the open flags); the memory map and the replies to `monitor reset`/`monitor jtag_reset` are no longer leaked; failed allocations are answered with an error reply (vFlashErase, vFlashWrite, qXfer, `g`, `p`) or skipped (query packets) instead of a NULL pointer access ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] gdb memory map: SRAM sizes of STM32L43x/L44x/L45x/L46x, no CCM RAM for F446/F411, flash regions of F4 follow the flash size and the sector layout (F401/F410/F411/F412/F413/F446/F469), ITCM RAM of H7 as RAM, bank 2 of H74x/H75x with 1 MiB at 0x08100000, AXI SRAM size of H72x/H73x, system memory and option byte sizes of F72x/F73x, flash base of WB05/WB06/WB07/WB09/WL3x, option byte addresses of F4, G0, G4, L0, L1, L4 and WB; the map of the F7 no longer depends on the core id ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-trace] `-t` is accepted as `--trace`; the ST-LINK is closed on the error paths behind the open; undefined shift `1 << 31` fixed ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-flash] `--flash <size>` is accepted as `--flash=<size>`; `--area=option read` takes no size argument and fails if the file cannot be opened or written (the exit code was 0); a failed write of Intel HEX data names the function that failed ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_open_usb()` compares the serial as a string: an argument shorter than a serial number is not read beyond its end; st-flash, st-trace and st-server pass `--serial` in a buffer of `STLINK_SERIAL_BUFFER_SIZE` bytes ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32C0/U0: page erase writes the page number with the 7 bit field of C051/C071/C091/C092/U0; above page 15 the page (number modulo 16) was erased instead ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32F7: FLASH_OPTCR1 is not written if FLASH_OPTCR cannot be read (an uninitialised value was programmed with the start bit set); failed reads of flash control, status and option registers no longer lead to writes of undefined values, the option byte functions return an error ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] A flash controller that stays busy ends programming, erase and option byte functions with a timeout error instead of continuing (also option bytes of STM32H7 and word programming of STM32L0/L1, which waited without limit); a mass erase ends if the status cannot be read ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32WB/WL/L5/U3/U5: option byte programming is not started after a flash error of a word; STM32H7: a failed block write ends the flash write; `stlink_write_flash()` and `stlink_write_otp()` end the programming after a failed start or write; `stlink_mwrite_sram()` verifies the written data ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32U5 flash loader: the regular (non-burst) path programmed twice the requested number of bytes ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Flash loader selection: a device of the chip id lists gets its loader independent of the core id; the core id only selects the loader of devices that are in none of the lists ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32F76x/F77x: the option byte word is read at 0x1FFF0000 (RDP, USER) instead of the reserved word at 0x1FFF001C; STM32L5 with 256 KB of flash in dual-bank mode has 2 KB pages; FLASH_OPTR of STM32L5 and G47x/G48x is only evaluated if it could be read ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Chip data: option bytes (FLASH_OPTCR) of STM32F401xB/C, F410, F412 and F413/F423; system memory of STM32F72x/F73x and F76x/F77x, option byte area of F72x/F73x, SRAM size of F46x/F47x; `sram_size` of F405/F407 and F42x/F43x is the SRAM at 0x20000000 (128 KiB, 192 KiB) without the CCM RAM, which affects `st-info --sram` and the address check of SRAM writes ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-server] Windows: Winsock is initialised before the listening socket is created (st-server ended with "socket() failed"); client sockets are closed with `closesocket()` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Windows: `stlink_open_remote()` initialises Winsock for the lifetime of the handle, so `--remote` of st-flash, st-info, st-trace and st-util connects ("cannot connect to st-server"); the socket is closed with `closesocket()` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Windows: st-util ends with an error if Winsock cannot be initialised, instead of calling `WSACleanup()` and returning 0 ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] A relative `STLINK_INCLUDE_PATH` given with `-D` is installed below the prefix; it was converted to an absolute path relative to the working directory, also in `stlink.pc` and the CMake package ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Chip data of STM32WB05/WB06/WB07/WB09/WL3x: system memory is 6 KiB at 0x10000000 instead of 16 KiB at address 0 (GDB ignored the memory map of st-util for these devices because of overlapping regions); STM32WB05: the SRAM size is taken from the chip description (24 KiB), it was 0 ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] gdb memory map: RAM regions of STM32H7A3/H7B0/H7B3 (ITCM, AXI, AHB, SRD and backup SRAM) and bank 2 at 0x08100000 for dual-bank devices with less than 2 MiB of flash; backup SRAM and D2 SRAM on the AXI bus of STM32H74x/H75x; option bytes of STM32WLEx and STM32C0 at 0x1FFF7800, of STM32U0 at 0x1FFF7000 ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] Chip data: system memory size of STM32C051 (12 KiB), C071 (28 KiB) and C091/C092 (16 KiB) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] vFlashErase checks a block against the flash base of the device, so that the flash of STM32WB0x/WL3x at 0x10040000 can be programmed; a block whose end address exceeds 32 bit is rejected ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] An STLINK-V3 that reports no SWD frequency: setting the SWD clock fails with `STLINK_ERR_UNSUPPORTED` instead of sending a value read from before the frequency list ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] `stlink_version()` on a handle from `stlink_open_remote()` fails with `STLINK_ERR_UNSUPPORTED` instead of overwriting the version and feature flags of the handshake with stale data ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-info] `--probe` no longer prints the debug log of the library to stderr; it uses the log level of the other st-info commands ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] No erase or programming if the flash cannot be unlocked or a flash register cannot be read; before, an undefined value was written or the wrong bank was erased, and success could be reported ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32F1 XL density: the programming bit (PG) of bank 2 is cleared after programming ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32L0/L1: correct programming if the flash loader cannot be written to the SRAM ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] The flash loader is finished after an error as well; no undefined register values if the registers cannot be read; no crash if the ST-LINK cannot be opened again after `k` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Semihosting: the file name of `SYS_OPEN` and `SYS_REMOVE` ends at the length given by the target ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Replies are sent without delay (TCP_NODELAY): on Linux each reply took about 40 ms longer than necessary, a single step in GDB several times that ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Breakpoints: a semihosting call at the address of a removed breakpoint is run again, a breakpoint of GDB at a semihosting call in the upper halfword of a word is recognized on Cortex-M7/M33, no breakpoint stays set in the target if two in one word are removed ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] A core register that cannot be written is reported to GDB instead of `OK`; st-util ends with exit code 1 if the TCP port is in use (`--multi`: endless error messages before) ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-util] Hardware breakpoints and watchpoints the core cannot cover are answered with an error: breakpoint unit version 1 outside of the code region, watchpoints with a length other than a power of two or a misaligned address ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] Correct byte order on big endian hosts (e.g. s390x): registers of the GDB packets and semihosting of st-util, `stlink_write_option_bytes32()`, option bytes of STM32C0/U0 and F0/F1/F3, OTP area of STM32WB0, `st-flash --area=option read` to a file, memory view of stlink-gui ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-gui] The UI file is found relative to the program, also in the DEB and RPM package and after `cmake --install --prefix` ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] STM32WB06/WB07/WB09: a mass erase refused by the flash controller is reported as an error ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-trace] Exit code 7 instead of 0 if the trace data cannot be read ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-lib] A mass erase ends with an error if the flash controller is still busy after 300 s; it waited without end ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-flash] STM32G4: `st-flash write` accepts the address of the option bytes in the reference manual (0x1FFF7800) in addition to 0x1FFFF800 ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [st-info] [stlink-gui] No debug message about the chip description files on stderr with every call ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [stlink-gui] A binary file that is shorter than reported is no longer filled up with old data ([#1519](https://github.com/stlink-org/stlink/issues/1519))
- [general] `tests/write_mem.c` builds with 32 bit MinGW and `-Werror` ([#1519](https://github.com/stlink-org/stlink/issues/1519))


# v1.9.0

Release date: 2026-10-04

This release drops support for some older operating systems. Check project README for details.

Updated system requirements:
- C-Standard: C17 (ISO/IEC 9899:2018)
- `cmake` >= 3.21.0
- `libusb` >= 1.0.24
- `libgtk-3-dev` >= 3.24.30

Features:

- Show all info during full erase ([#1363](https://github.com/stlink-org/stlink/pull/1363), commit [#6a6718b](https://github.com/stlink-org/stlink/commit/6a6718b3342b6c5e282a4e33325b9f97908a0692))
- Support for STM32H5 series (erase, read and write) ([#1384](https://github.com/stlink-org/stlink/pull/13824), [#1407](https://github.com/stlink-org/stlink/pull/1407), [#1492](https://github.com/stlink-org/stlink/pull/1492))
- Support for STM32C5 series (erase, read and write) ([#1505](https://github.com/stlink-org/stlink/pull/1505))
- Added support for STLINK-V3PWR ([#1388](https://github.com/stlink-org/stlink/pull/1388), [#1389](https://github.com/stlink-org/stlink/pull/1389))
- Dynamic SRAM size for F4 memory map ([#1390](https://github.com/stlink-org/stlink/pull/1390))
- Modifications to allow building of toolset in OpenBSD ([#1392](https://github.com/stlink-org/stlink/pull/1392))
- --mass-erase for st-flash write commands ([#1397](https://github.com/stlink-org/stlink/pull/1397))
- Support for setting option bytes to STM32L41x_L42x (according to RM0394) ([#1405](https://github.com/stlink-org/stlink/pull/1405), [#1412](https://github.com/stlink-org/stlink/pull/1412), [#1413](https://github.com/stlink-org/stlink/pull/1413))
- Improvements for stlink-gui ([#1411](https://github.com/stlink-org/stlink/pull/1411))
- [STM32U575/585]: Added support for OTP bytes ([#1419](https://github.com/stlink-org/stlink/pull/1419))
- [STM32Gx]: Added erase support for multi-bank products ([#1420](https://github.com/stlink-org/stlink/pull/1420))
- libusb-cmake as libusb provider and added support for MSVC ([#1424](https://github.com/stlink-org/stlink/pull/1424), [#1440](https://github.com/stlink-org/stlink/pull/1440))
- Added support for STM32U073 ([#1436](https://github.com/stlink-org/stlink/pull/1436), commit [#11e357a](https://github.com/stlink-org/stlink/commit/11e357ae2a34c5f5911c0051fa513659b9bbd7fa))
- Added support for STM32L4Q5CG ([#1438](https://github.com/stlink-org/stlink/pull/1438), [#1439](https://github.com/stlink-org/stlink/pull/1439))
- Make SYS_OPEN in semihosting recognize ":tt" ([#1447](https://github.com/stlink-org/stlink/pull/1447))
- Implementation of flash erase in stlink-gui ([#1452](https://github.com/stlink-org/stlink/pull/1452), [#1486](https://github.com/stlink-org/stlink/pull/1486))
- [STM32G4]: Erase pages on flash bank 2 ([#1456](https://github.com/stlink-org/stlink/pull/1456), [#1457](https://github.com/stlink-org/stlink/pull/1457))
- STM32 flash type implementation for WB05, WB06/07, WB09, WL3x ([#1466](https://github.com/stlink-org/stlink/pull/1466))
- Make st-info --probe run probes in parallel ([#1483](https://github.com/stlink-org/stlink/pull/1483))
- Added voltage printout and query for st-info ([#1487](https://github.com/stlink-org/stlink/pull/1487))
- Added st-server (and remote backend) to support remote control of an STLINK programmer ([#1496](https://github.com/stlink-org/stlink/pull/1496))
- Added suport for STM32H533 and trace support for H5/U5/L5 (commit [#6a1d365](https://github.com/stlink-org/stlink/commit/6a1d36530b7ec0004498fb80c947c46e6c537134)) [special credits to Piotr Wasilewski (klonyyy)]

Updates & changes:

- [stlink-lib] Clarified warning message for data alignment ([#1371](https://github.com/stlink-org/stlink/pull/1371), commit [#40ee5f4](https://github.com/stlink-org/stlink/commit/40ee5f4bd1151cec65f291f0166429b061c6e5c0))
- Rewrite commandline usage text for st-flash tool ([#1372](https://github.com/stlink-org/stlink/pull/1372), commit [#95862cc](https://github.com/stlink-org/stlink/commit/95862cc687203ca20e328804f149959c51da2947))
- Debian 11 x64 doesn't work with v1.8.0 because of incompatible glibc ([#1376](https://github.com/stlink-org/stlink/pull/1376), commit [#ece34ef](https://github.com/stlink-org/stlink/commit/ece34efbce579ca7d367c58f903ffa6dc7bd96e6))
- [STM32L4R5ZI]: gdb-multiarch uses wrong osabi ([#1386](https://github.com/stlink-org/stlink/pull/1386), [#1387](https://github.com/stlink-org/stlink/pull/1387), [#1394](https://github.com/stlink-org/stlink/pull/1394))
- [doc] STM32H573 reports chipid 0x000 ([#1398](https://github.com/stlink-org/stlink/pull/1398), commit [#3655871](https://github.com/stlink-org/stlink/commit/3655871f8dd97294bbee191c1c7341c8a129af2f))
- Corrected and unified GitHub-Actions C/C++ CI workflow ([#1446](https://github.com/stlink-org/stlink/pull/1446), [#1449](https://github.com/stlink-org/stlink/pull/1449))
- [doc] Updated README.md ([#1453](https://github.com/stlink-org/stlink/pull/1453))
- [doc] Corrected libusb package name in installation instructions ([#1455](https://github.com/stlink-org/stlink/pull/1455))
- [st-util] Use remote backend when reconnecting to st-server ([#1498](https://github.com/stlink-org/stlink/pull/1498))
- [stlink-lib] Separate request and response buffers for register access in remote backend ([#1499](https://github.com/stlink-org/stlink/pull/1499))
- Explicit typing for main header files ([#1502](https://github.com/stlink-org/stlink/pull/1502))
- Disable halting debug and disarm fault catches on detach after a reset ([#1503](https://github.com/stlink-org/stlink/pull/1503))
- Use vcpkg with MSVC and added Windows MSVC job to CI ([#1507](https://github.com/stlink-org/stlink/pull/1507), [#1508](https://github.com/stlink-org/stlink/pull/1508))

Fixes:

- Can't build stlink 1.8.0 for Fedora ([#1365](https://github.com/stlink-org/stlink/pull/1365), [#1444](https://github.com/stlink-org/stlink/pull/1444), commit [#6a6718b](https://github.com/stlink-org/stlink/commit/6a6718b3342b6c5e282a4e33325b9f97908a0692))
- Fixed include path for header file poll.h ([#1370](https://github.com/stlink-org/stlink/pull/1370), commit [#710e1d3](https://github.com/stlink-org/stlink/commit/710e1d3c3b72187769fcc6a4878c73e35ce03f9b))
- Cmake minimal version mismatch ([#1374](https://github.com/stlink-org/stlink/pull/1374), [#1375](https://github.com/stlink-org/stlink/pull/1375), commit [#1ee7f6b](https://github.com/stlink-org/stlink/commit/1ee7f6b6c05e305112bb070ae571ebbe26c55946))
- Added a graceful way to terminate st-util ([#1395](https://github.com/stlink-org/stlink/pull/1395), [#1396](https://github.com/stlink-org/stlink/pull/1396))
- [st-trace] Bug in function static bool read_trace( ) ([#1400](https://github.com/stlink-org/stlink/pull/1400), commit [#32ce4bf](https://github.com/stlink-org/stlink/commit/32ce4bf88a816fb6a9841a33e6c5f6b593a9b927))
- Fixed STM32H7 FLASH_OPTCR unlock sequence ([#1401](https://github.com/stlink-org/stlink/pull/1401), [#1416](https://github.com/stlink-org/stlink/pull/1416))
- Restored support for STM32G4 Cat4 device STM32G491 ([#1403](https://github.com/stlink-org/stlink/pull/1403), [#1414](https://github.com/stlink-org/stlink/pull/1414))
- Target reset is less reliable on testing branch ([#1409](https://github.com/stlink-org/stlink/pull/1409), commit [#733893a](https://github.com/stlink-org/stlink/commit/733893a50b1cc9323765a62c456c129ed6807886))
- Fixed STM32H7 option byte programming ([#1417](https://github.com/stlink-org/stlink/pull/1417))
- Latest release stlink-1.8.0-win32 doesn't run ([#1364](https://github.com/stlink-org/stlink/pull/1364), [#1410](https://github.com/stlink-org/stlink/pull/1410), commit [#e493109](https://github.com/stlink-org/stlink/commit/e4931097f887d8a048d1d188388b82ced918cf08))
- Fixed STLINK-V3 programmer lock up when no target connected ([#1399](https://github.com/stlink-org/stlink/pull/1399), [#1467](https://github.com/stlink-org/stlink/pull/1467))
- Make path to .chip files relative to installation directory on Windows ([#1421](https://github.com/stlink-org/stlink/pull/1421))
- Re-add support for STM32F411xC/xE option bytes read/write ([#1422](https://github.com/stlink-org/stlink/pull/1422))
- Replaced deprecated cmd to fix package uninstall ([#1426](https://github.com/stlink-org/stlink/pull/1426))
- Fixed compilation error -Wshorten-64-to-32 in stlink-lib/usb.c ([#1427](https://github.com/stlink-org/stlink/pull/1427))
- st-util cannot parse -V and -F options and --freq option results in a segmentation fault ([#1428](https://github.com/stlink-org/stlink/pull/1428), [#1429](https://github.com/stlink-org/stlink/pull/1429))
- st-util: $--freq parameter case sensitive in 1.8.0 but not on previous versions ([#1445](https://github.com/stlink-org/stlink/pull/1445), commit [#7900006](https://github.com/stlink-org/stlink/commit/7900006619ce22cb900151120f9aeebe022cd3ec))
- [STM32F205]: st-flash broken due to introduced bug in stlink-lib/usb.c ([#1451](https://github.com/stlink-org/stlink/pull/1451), commit [#9446bf5](https://github.com/stlink-org/stlink/commit/9446bf570d23f2c1329abd313ae81197b4df4210))
- Compilation: Multiple 64 bit to 32 bit narrowing problems in source code ([#1463](https://github.com/stlink-org/stlink/pull/1463), commit [#54d6de5](https://github.com/stlink-org/stlink/commit/54d6de5ae20cbdec1da49ab97c05406612276ebb))
- Fixed STLINK-V3 programmer lock up when no target connected ([#1467](https://github.com/stlink-org/stlink/pull/1467), commit [#1894b70](https://github.com/stlink-org/stlink/commit/1894b700dee05a031958371ff593bf53d30a93ca))
- Fixed Win32 gettimeofday implementation ([#1468](https://github.com/stlink-org/stlink/pull/1468), commit [#db953ea](https://github.com/stlink-org/stlink/commit/db953eaf0b7b49e84ee3c556e3e4b974b3ebbb38))
- Fixes for MinGW cross compilation on Linux to generate Windows binaries and MSVC compatibility ([#1472](https://github.com/stlink-org/stlink/pull/1472), [#1478](https://github.com/stlink-org/stlink/pull/1478), [#1497](https://github.com/stlink-org/stlink/pull/1497), [#1501](https://github.com/stlink-org/stlink/pull/1501), [#1504](https://github.com/stlink-org/stlink/pull/1504))
- [STM32G0]: st-flash failures ([#1473](https://github.com/stlink-org/stlink/pull/1473), [#1491](https://github.com/stlink-org/stlink/pull/1491), [#1506](https://github.com/stlink-org/stlink/pull/1506))
- [STM32L4R5ZIT6]: STM will halt unless flashed even number of times ([#1482](https://github.com/stlink-org/stlink/pull/1482), commit [#eff714f](https://github.com/stlink-org/stlink/commit/eff714f235c3c361171a89a5b4b6c7602f9d406f))
- Calling NVIC_SystemReset post flashing with st-flash causes STM32 MCU to hang ([#1489](https://github.com/stlink-org/stlink/pull/1489), [#1500](https://github.com/stlink-org/stlink/pull/1500))
- Use bounded strlcpy/snprintf in gdb-server.c ([#1495](https://github.com/stlink-org/stlink/pull/1495))
- `st-info --probe` intermittently misses connected adapters ([#1509](https://github.com/stlink-org/stlink/pull/1509), [#1511](https://github.com/stlink-org/stlink/pull/1511))
- [STM32H7]: Flash errors can never be cleared ([#1512](https://github.com/stlink-org/stlink/pull/1512), commit [#62d8d55](https://github.com/stlink-org/stlink/commit/62d8d550adbe1e283ab606f41481a7231fd6dfd6))
- Fix: Added missing sys/types.h include in semihosting.c ([#1514](https://github.com/stlink-org/stlink/pull/1514))


# v1.8.0

Release date: 2024-02-01

This release drops support for some older operating systems. Check project README for details.
Removed Travis CI integration as it is no longer functional.

Updated system requirements:
- C-Standard: C11 (ISO/IEC 9899:2011)
- `cmake` >= 3.13.0
- `libusb` >= 1.0.22
- `libgtk-dev` >= 3.22.30

Features:

- Support for writing option bytes on STM32F0/F1/F3 ([#346](https://github.com/stlink-org/stlink/pull/346), [#458](https://github.com/stlink-org/stlink/pull/458), [#808](https://github.com/stlink-org/stlink/pull/808), [#1084](https://github.com/stlink-org/stlink/pull/1084), [#1112](https://github.com/stlink-org/stlink/pull/1112))
- Initial support for STM32 L5 & U5 devices and minor changes ([#1005](https://github.com/stlink-org/stlink/pull/1005), [#1096](https://github.com/stlink-org/stlink/pull/1096), [#1247](https://github.com/stlink-org/stlink/pull/1247), [#1300](https://github.com/stlink-org/stlink/pull/1300), [#1301](https://github.com/stlink-org/stlink/pull/1301))
- Added chip-IDs for STM32G0B0/G0B1/G0C1/G050/G051/G061 ([#1140](https://github.com/stlink-org/stlink/pull/1140), [#1359](https://github.com/stlink-org/stlink/pull/1359))
- Added option byte info for STM32F411XX ([#1141](https://github.com/stlink-org/stlink/pull/1141))
- Expanded and revised list of chips ([#1145](https://github.com/stlink-org/stlink/pull/1145), [#1164](https://github.com/stlink-org/stlink/pull/1164))
- STM32H72X/3X: Added full access to all device memory ([#1158](https://github.com/stlink-org/stlink/pull/1158), [#1159](https://github.com/stlink-org/stlink/pull/1159))
- Added support for STM32WLEx ([#1173](https://github.com/stlink-org/stlink/pull/1173), [#1273](https://github.com/stlink-org/stlink/pull/1273))
- Added support for STLINK-V3 devices with no MSD ([#1185](https://github.com/stlink-org/stlink/pull/1185))
- Updated gdb-server.c to allow external memory access on STM32H73xx ([#1196](https://github.com/stlink-org/stlink/pull/1196), [#1197](https://github.com/stlink-org/stlink/pull/1197))
- Erase addr size / section of the flash memory with st-flash ([#1213](https://github.com/stlink-org/stlink/pull/1213))
- Added support for STM32L4Q5 ([#1224](https://github.com/stlink-org/stlink/pull/1224), [#1295](https://github.com/stlink-org/stlink/pull/1295))
- Added writing and reading for STM32WL option bytes ([#1226](https://github.com/stlink-org/stlink/pull/1226), [#1227](https://github.com/stlink-org/stlink/pull/1227))
- Added parametres option_base, option_size for F401xD_xE ([#1235](https://github.com/stlink-org/stlink/pull/1235))
- Added support for option bytes to F1xx_XLD (GD32F30x) ([#1250](https://github.com/stlink-org/stlink/pull/1250))
- Added option byte address for L4Rx devices ([#1254](https://github.com/stlink-org/stlink/pull/1254))
- Added udev-rule rule for the STLink v3 MINIE programmer ([#1274](https://github.com/stlink-org/stlink/pull/1274), [#1281](https://github.com/stlink-org/stlink/pull/1281), [#1358](https://github.com/stlink-org/stlink/pull/1358))
- Added support for STM32C0x1 devices ([#1329](https://github.com/stlink-org/stlink/pull/1329), [#1354](https://github.com/stlink-org/stlink/pull/1354))
- First Implementation of the OTP Read/Write function ([#1352](https://github.com/stlink-org/stlink/pull/1352), [#1353](https://github.com/stlink-org/stlink/pull/1353))

Updates & changes:

- [refactoring] Moved chip-specific parameters into separate files ([#237](https://github.com/stlink-org/stlink/pull/237), [#1129](https://github.com/stlink-org/stlink/pull/1129))
- [refactoring] General maintenance for code structure ([#903](https://github.com/stlink-org/stlink/pull/903), [#1090](https://github.com/stlink-org/stlink/pull/1090), [#1199](https://github.com/stlink-org/stlink/pull/1199), [#1212](https://github.com/stlink-org/stlink/pull/1212), [#1216](https://github.com/stlink-org/stlink/pull/1216), [#1228](https://github.com/stlink-org/stlink/pull/1228))
- Added instructions for bug-reports and feature-requests to contribution guidelines ([#906](https://github.com/stlink-org/stlink/pull/906))
- Added travis CI configuration for macOS 10.14 to maintain capability for 32-bit compilation (commit [#f5ada94](https://github.com/stlink-org/stlink/commit/f5ada9474cdb87ff37de0d4eb9e75622b5870646))
- [refactoring] Clean code with unified variable type ([#909](https://github.com/stlink-org/stlink/pull/909), commit [#5e85fd0](https://github.com/stlink-org/stlink/commit/5e85fd063908f89499180c28fe5e9ba74868b272))
- Updated description of chip id 0x0457 to L01x/L02x ([#1143](https://github.com/stlink-org/stlink/pull/1143), [#1144](https://github.com/stlink-org/stlink/pull/1144))
- [doc] Human-readable flash_type in chip-id files ([#1155](https://github.com/stlink-org/stlink/pull/1155), commit [#1745bf5](https://github.com/stlink-org/stlink/commit/1745bf5193c4d3186d4f6fde59cc86e9bad6e61b))
- Dropped execute bits from source code files ([#1167](https://github.com/stlink-org/stlink/pull/1167))
- Use proper Markdown headers for supported MCUs ([#1168](https://github.com/stlink-org/stlink/pull/1168))
- Ability to flash F7 devices when in dual-bank mode ([#1174](https://github.com/stlink-org/stlink/pull/1174))
- Removed redundant array ([#1178](https://github.com/stlink-org/stlink/pull/1178))
- Updated chip config files from the library structs ([#1181](https://github.com/stlink-org/stlink/pull/1181))
- [doc] Corrected file path in tutorial ([#1186](https://github.com/stlink-org/stlink/pull/1186))
- Improved chipid checks and printouts ([#1188](https://github.com/stlink-org/stlink/pull/1188))
- [refactoring] Sourcefile 'common.c' ([#1218](https://github.com/stlink-org/stlink/pull/1218), [#1220](https://github.com/stlink-org/stlink/pull/1220))
- [STM32H735]: Set hardware breakpoints for external bus ([#1219](https://github.com/stlink-org/stlink/pull/1219))
- Set C standard through cmake variables ([#1221](https://github.com/stlink-org/stlink/pull/1221))
- [doc] Added make install to the macOS compiling instructions ([#1259](https://github.com/stlink-org/stlink/pull/1259))
- [doc] Linux Install from code Documentation improvement ([#1263](https://github.com/stlink-org/stlink/pull/1263), commit [#43498de](https://github.com/stlink-org/stlink/commit/43498dedf651260ef34197e512d35e3ad7142401))
- End of support for macOS ([#1269](https://github.com/stlink-org/stlink/pull/1269), [#1296](https://github.com/stlink-org/stlink/pull/1296), commit [#61ff09e](https://github.com/stlink-org/stlink/commit/61ff09e5274d46a46ae58bc4ffe44fe90a887ea6))
- [doc] Added device ID for GD32F303VET6 ([#1288](https://github.com/stlink-org/stlink/pull/1288))
- [doc] Fixed broken links ([#1312](https://github.com/stlink-org/stlink/pull/1312))
- [doc] Updated package source link for Arch Linux ([#1318](https://github.com/stlink-org/stlink/pull/1318))
- CMake: Avoid hard-wired /usr/local/share ([#1325](https://github.com/stlink-org/stlink/pull/1325))
- [doc] Provide access to the UART via virtual com port ([#1334](https://github.com/stlink-org/stlink/pull/1334), commit [#32e8dcc](https://github.com/stlink-org/stlink/commit/32e8dcc8b5dbed7b6412e7838ea1b2c41f0247fd))

Fixes:

- Fixed some flashing issues on STM32L0 ([#681](https://github.com/stlink-org/stlink/pull/681), [#1203](https://github.com/stlink-org/stlink/pull/1203), [#1225](https://github.com/stlink-org/stlink/pull/1225), [#1253](https://github.com/stlink-org/stlink/pull/1253), [#1289](https://github.com/stlink-org/stlink/pull/1289), [#1330](https://github.com/stlink-org/stlink/pull/1330))
- cmake: Install shared libraries in proper directories ([#1098](https://github.com/stlink-org/stlink/pull/1098), [#1138](https://github.com/stlink-org/stlink/pull/1138), [#1154](https://github.com/stlink-org/stlink/pull/1154))
- cmake: Install shared libraries in proper directories ([#1142](https://github.com/stlink-org/stlink/pull/1142))
- Fixed clearance of the H7 dual bank flag ([#1146](https://github.com/stlink-org/stlink/pull/1146), [#1147](https://github.com/stlink-org/stlink/pull/1147), [#1342](https://github.com/stlink-org/stlink/pull/1342))
- Fix for 'libusb_devices were leaked' when no ST-LINK programmer was found ([#1150](https://github.com/stlink-org/stlink/pull/1150))
- Set of fixes and improvements ([#1153](https://github.com/stlink-org/stlink/pull/1153), [#1154](https://github.com/stlink-org/stlink/pull/1154))
- Removed limit check for WRITEMEM_32BIT ([#1157](https://github.com/stlink-org/stlink/pull/1157))
- Fixed get_stm32l0_flash_base address for STM32L152RE ([#1161](https://github.com/stlink-org/stlink/pull/1161), [#1162](https://github.com/stlink-org/stlink/pull/1162))
- Fixed segfault if chip was not found in chip config files ([#1138](https://github.com/stlink-org/stlink/pull/1138), [#1163](https://github.com/stlink-org/stlink/pull/1163), [#1165](https://github.com/stlink-org/stlink/pull/1165), [#1166](https://github.com/stlink-org/stlink/pull/1166), [#1170](https://github.com/stlink-org/stlink/pull/1170))
- Fixed parsing hex numbers in chip config files ([#1156](https://github.com/stlink-org/stlink/pull/1156), commit [#1d301a5](https://github.com/stlink-org/stlink/commit/1d301a5498433900250fe2a8c0e10dfb7f44d7a4))
- Fixed parsing hex numbers in chip config files ([#1169](https://github.com/stlink-org/stlink/pull/1169))
- Corrected flash_pagesize to use hex format ([#1172](https://github.com/stlink-org/stlink/pull/1172))
- Fixed compilation for MSVC ([#1176](https://github.com/stlink-org/stlink/pull/1176))
- Fixed few warnings for msvc about type conversion with possible lost data ([#1179](https://github.com/stlink-org/stlink/pull/1179))
- st-flash and other utilities search for chip files in the wrong directory ([#1180](https://github.com/stlink-org/stlink/pull/1180), commit [#c8fc656](https://github.com/stlink-org/stlink/commit/c8fc6561fead79ad49c09d82bab864745086792c))
- Fixed broken build on 32 bit systems ([#985](https://github.com/stlink-org/stlink/pull/985), [#1175](https://github.com/stlink-org/stlink/pull/1175), commit [#c8fc656](https://github.com/stlink-org/stlink/commit/c8fc6561fead79ad49c09d82bab864745086792c))
- Define 'SSIZE_MAX' if not defined ([#1183](https://github.com/stlink-org/stlink/pull/1183))
- [STM32G031G8]: BOOT_LOCK is not possible to change on option bytes address 0x1FFF7870 ([#1194](https://github.com/stlink-org/stlink/pull/1194))
- Fixed compliation for OpenBSD 7.0 ([#1202](https://github.com/stlink-org/stlink/pull/1202))
- Included 'SSIZE_MAX' from 'limits.h' in 'src/common.c' ([#1207](https://github.com/stlink-org/stlink/pull/1207))
- Fix for libusb_kernel_driver_active & error handling for st.st_size () ([#1210](https://github.com/stlink-org/stlink/pull/1210), [#1211](https://github.com/stlink-org/stlink/pull/1211), [#1214](https://github.com/stlink-org/stlink/pull/1214))
- General fixes and improvements ([#1240](https://github.com/stlink-org/stlink/pull/1240), [#1242](https://github.com/stlink-org/stlink/pull/1242), [#1290](https://github.com/stlink-org/stlink/pull/1290), [#1291](https://github.com/stlink-org/stlink/pull/1291), [#1295](https://github.com/stlink-org/stlink/pull/1295))
- Fixes for project compilation ([#1241](https://github.com/stlink-org/stlink/pull/1241), [#1271](https://github.com/stlink-org/stlink/pull/1271), [#1283](https://github.com/stlink-org/stlink/pull/1283), [#1286](https://github.com/stlink-org/stlink/pull/1286),commit [#f93adb9](https://github.com/stlink-org/stlink/commit/f93adb92f2e4ecf05a9361cb723c98693586929d))
- st-trace: Fixed clock issues ([#1248](https://github.com/stlink-org/stlink/pull/1248), [#1251](https://github.com/stlink-org/stlink/pull/1251), [#1252](https://github.com/stlink-org/stlink/pull/1252))
- Fixed compilation with gcc-12 ([#1257](https://github.com/stlink-org/stlink/pull/1257), [#1267](https://github.com/stlink-org/stlink/pull/1267))
- Fixed flash regs addr for STM32L152RET6 in common_flash.c ([#1265](https://github.com/stlink-org/stlink/pull/1265))
- Fixed flash, dbgmcu and rcc registers for STM32L1 ([#1266](https://github.com/stlink-org/stlink/pull/1266))
- Fixed incorrect SRAM size for L496x and L4A6x ([#1268](https://github.com/stlink-org/stlink/pull/1268), commit [#ff81148](https://github.com/stlink-org/stlink/commit/ff8114895a9fc32cae6a9374e58eac6256d68183))
- Fixed st-trace reconnect on Windows ([#1272](https://github.com/stlink-org/stlink/pull/1272), [#1292](https://github.com/stlink-org/stlink/pull/1292))
- [compilation] Corrected path to stlink/chips subdirectory ([#1276](https://github.com/stlink-org/stlink/pull/1276), [#1279](https://github.com/stlink-org/stlink/pull/1279))
- [compilation] Fixed GUI compilation failure on OpenBSD i386 ([#1284](https://github.com/stlink-org/stlink/pull/1284))
- [STM32U5x5]: Last bytes are not written (flashed) when len(<binary>)%16 <= 8 ([#1303](https://github.com/stlink-org/stlink/pull/1303), [#1315](https://github.com/stlink-org/stlink/pull/1315))
- [STM32WLE]: Erase flash fails on second page ([#1305](https://github.com/stlink-org/stlink/pull/1305), commit [#7dcb130](https://github.com/stlink-org/stlink/commit/7dcb1302d8b91b2217c4ce50cb255aa8e78ab001))
- Fixed unbounded write and check return values of sscanf ([#1306](https://github.com/stlink-org/stlink/pull/1306))
- Added null check for return value of stlink_chipid_get_params() ([#1307](https://github.com/stlink-org/stlink/pull/1307))
- Fixed warning in a few *.cmake files ([#1309](https://github.com/stlink-org/stlink/pull/1309))
- Fixed support for STM32U5 chips ([#1320](https://github.com/stlink-org/stlink/pull/1320), [#1355](https://github.com/stlink-org/stlink/pull/1355))
- [STM32G0B1]: Erase fails starting page 64 ([#1321](https://github.com/stlink-org/stlink/pull/1321))
- Notification "unknown option -- u" in tool st-util ([#1326](https://github.com/stlink-org/stlink/pull/1326), [#1327](https://github.com/stlink-org/stlink/pull/1327))
- Do not crash when the STLink chip returns a voltage factor of zero ([#1343](https://github.com/stlink-org/stlink/pull/1343))
- stlink-gui: failed to allocate 139988352155568 bytes ([#1356](https://github.com/stlink-org/stlink/pull/1356))
- [STM32U575RGT6]: Verification failed at offset 43008 ([#1362](https://github.com/stlink-org/stlink/pull/1362), commit [#0145bae](https://github.com/stlink-org/stlink/commit/0145baeb2e3bac31bf9d3cbd0dab38d70618d46b))
- Use real F4 sector sizes for STM32F410/F413 erase ([#1494](https://github.com/stlink-org/stlink/pull/1494))


# v1.7.0

Release date: 2021-04-25

This release drops support for the STLINK/V1 programmer on macOS 10.13.

Features:

- Extended set of cmd line arguments for st-info and st-util ([#332](https://github.com/stlink-org/stlink/pull/332), [#990](https://github.com/stlink-org/stlink/pull/990), [#1091](https://github.com/stlink-org/stlink/pull/1091), [#1114](https://github.com/stlink-org/stlink/pull/1114))
- Extended support for STM32H7 & rework of software reset ([#532](https://github.com/stlink-org/stlink/pull/532), [#801](https://github.com/stlink-org/stlink/pull/801), [#868](https://github.com/stlink-org/stlink/pull/868), [#1008](https://github.com/stlink-org/stlink/pull/1008), [#1059](https://github.com/stlink-org/stlink/pull/1059), [#1063](https://github.com/stlink-org/stlink/pull/1063), [#1071](https://github.com/stlink-org/stlink/pull/1071))
- Added support for STM32H742/743/753 ([#671](https://github.com/stlink-org/stlink/pull/671), [#793](https://github.com/stlink-org/stlink/pull/793), [#823](https://github.com/stlink-org/stlink/pull/823), [#998](https://github.com/stlink-org/stlink/pull/998), [#1052](https://github.com/stlink-org/stlink/pull/1052), [#1184](https://github.com/stlink-org/stlink/pull/1184), [#1324](https://github.com/stlink-org/stlink/pull/1324))
- Official support for STLINK-V3 programmers (commit [#5e0a502](https://github.com/stlink-org/stlink/commit/5e0a502df812495bfa96fa9116a19f1306152b17), [#820](https://github.com/stlink-org/stlink/pull/820), [#1022](https://github.com/stlink-org/stlink/pull/1022), [#1025](https://github.com/stlink-org/stlink/pull/1025))
- Added preliminary support for STM32L5x2 ([#904](https://github.com/stlink-org/stlink/pull/904), [#999](https://github.com/stlink-org/stlink/pull/999))
- Option bytes on the STM32F767 ZIT6 Nucleo-144 ([#968](https://github.com/stlink-org/stlink/pull/968), [#997](https://github.com/stlink-org/stlink/pull/997))
- Use SetConsoleCtrlHandler for Windows ([#1021](https://github.com/stlink-org/stlink/pull/1021))
- Increase STM32L0 `option_size` to 20 ([#1046](https://github.com/stlink-org/stlink/pull/1046))
- `st-util`: Add specialized memory map for STM32H7 devices ([#1060](https://github.com/stlink-org/stlink/pull/1060))
- Support for STM32F4 option bytes ([#1062](https://github.com/stlink-org/stlink/pull/1062))
- Link for WIN32 & APPLE with stlink-static ([#1069](https://github.com/stlink-org/stlink/pull/1069))
- ITM functionality for STLink/V2 and STM32Fxx chipsets ([#136](https://github.com/stlink-org/stlink/pull/136), [#179](https://github.com/stlink-org/stlink/pull/179), [#815](https://github.com/stlink-org/stlink/pull/815), [#1072](https://github.com/stlink-org/stlink/pull/1072))
- Included ITM functionality for building with MSVC ([#1080](https://github.com/stlink-org/stlink/pull/1080))
- Update for CI integration (commit [#0eebc9a](https://github.com/stlink-org/stlink/commit/0eebc9a74506e84d5c460ec325ae98064a81885e), [#1118](https://github.com/stlink-org/stlink/pull/1118))

Updates & changes:

- [doc] Added tutorial section on unknown chip id error (commit [#229c721](https://github.com/stlink-org/stlink/commit/229c721189587760db5509c59b3c02e93e7035c8), [#107](https://github.com/stlink-org/stlink/pull/107), [#568](https://github.com/stlink-org/stlink/pull/568))
- [doc] Updated documentation on target resetting ([#261](https://github.com/stlink-org/stlink/pull/261), [#533](https://github.com/stlink-org/stlink/pull/533), [#1107](https://github.com/stlink-org/stlink/pull/1107))
- [doc] Added note on `(gdb) run` command (commit [#03793d4](https://github.com/stlink-org/stlink/commit/03793d42b6078344a9ef8ad55f1d5d0fc19e486e), [#267](https://github.com/stlink-org/stlink/pull/267))
- [doc] `st-flash --reset` parameter (one solution for #356) ([#642](https://github.com/stlink-org/stlink/pull/642))
- [refactoring] General maintenance ([#864](https://github.com/stlink-org/stlink/pull/864). [#978](https://github.com/stlink-org/stlink/pull/978))
- Imported debian pkg-settings ([#986](https://github.com/stlink-org/stlink/pull/986))
- Add support for FreeBSD's `libusb` reimplementation ([#992](https://github.com/stlink-org/stlink/pull/992), [#993](https://github.com/stlink-org/stlink/pull/993))
- [doc] Added explanation about STM32F103 fake chips (commit [#a66557a](https://github.com/stlink-org/stlink/commit/a66557a102d48e69feb0a9746e8e42c4baf31fe2), [#1024](https://github.com/stlink-org/stlink/pull/1024))
- [doc] Added example for output of `st-info --probe` ([#1007](https://github.com/stlink-org/stlink/pull/1007), [#1049](https://github.com/stlink-org/stlink/pull/1049))
- [refactoring] Correctly handle endianness without reference to host platform ([#1081](https://github.com/stlink-org/stlink/pull/1081))
- Check format string for log messages ([#1093](https://github.com/stlink-org/stlink/pull/1093))
- Removed abort() from stlink-lib ([#1116](https://github.com/stlink-org/stlink/pull/1116))

Fixes:

- Improvements and fixes of the flash loaders, unification of the reset function ([#244](https://github.com/stlink-org/stlink/pull/244), [#382](https://github.com/stlink-org/stlink/pull/382), [#705](https://github.com/stlink-org/stlink/pull/705), [#724](https://github.com/stlink-org/stlink/pull/724), [#980](https://github.com/stlink-org/stlink/pull/980), [#995](https://github.com/stlink-org/stlink/pull/995), [#1008](https://github.com/stlink-org/stlink/pull/1008), [#1115](https://github.com/stlink-org/stlink/pull/1115), [#1117](https://github.com/stlink-org/stlink/pull/1117), [#1122](https://github.com/stlink-org/stlink/pull/1122), [#1124](https://github.com/stlink-org/stlink/pull/1124))
- Flash loader rework ([#356](https://github.com/stlink-org/stlink/pull/356), [#556](https://github.com/stlink-org/stlink/pull/556), [#593](https://github.com/stlink-org/stlink/pull/593), [#597](https://github.com/stlink-org/stlink/pull/597), [#607](https://github.com/stlink-org/stlink/pull/607), [#612](https://github.com/stlink-org/stlink/pull/612), [#638](https://github.com/stlink-org/stlink/pull/638), [#661](https://github.com/stlink-org/stlink/pull/661), [#690](https://github.com/stlink-org/stlink/pull/690), [#724](https://github.com/stlink-org/stlink/pull/724), [#807](https://github.com/stlink-org/stlink/pull/807), [#817](https://github.com/stlink-org/stlink/pull/817), [#818](https://github.com/stlink-org/stlink/pull/818), [#854](https://github.com/stlink-org/stlink/pull/854), [#868](https://github.com/stlink-org/stlink/pull/868), [#967](https://github.com/stlink-org/stlink/pull/967), [#979](https://github.com/stlink-org/stlink/pull/979), [#1008](https://github.com/stlink-org/stlink/pull/1008), [#1043](https://github.com/stlink-org/stlink/pull/1043), [#1054](https://github.com/stlink-org/stlink/pull/1054), [#1092](https://github.com/stlink-org/stlink/pull/1092), [#1105](https://github.com/stlink-org/stlink/pull/1105), [#1113](https://github.com/stlink-org/stlink/pull/1113))
- Fixed old DFU serial number for STLINK programmers ([#417](https://github.com/stlink-org/stlink/pull/417), [#494](https://github.com/stlink-org/stlink/pull/494), [#1106](https://github.com/stlink-org/stlink/pull/1106), [#1121](https://github.com/stlink-org/stlink/pull/1121))
- Improvements for Chip_ID read ([#620](https://github.com/stlink-org/stlink/pull/620), [#1008](https://github.com/stlink-org/stlink/pull/1008), [#1120](https://github.com/stlink-org/stlink/pull/1120))
- Use vl flashloader for all STM32F1 series ([#724](https://github.com/stlink-org/stlink/pull/724), [#769](https://github.com/stlink-org/stlink/pull/769), [#1041](https://github.com/stlink-org/stlink/pull/1041), [#1044](https://github.com/stlink-org/stlink/pull/1044))
- [regression] Changed timeout on flash write ([#787](https://github.com/stlink-org/stlink/pull/787), [#981](https://github.com/stlink-org/stlink/pull/981), [#987](https://github.com/stlink-org/stlink/pull/987))
- cmake compile failure with external `CMAKE_MODULE_PATH` set ([#962](https://github.com/stlink-org/stlink/pull/962))
- doc/man: Fixed installation directory ([#970](https://github.com/stlink-org/stlink/pull/970))
- Fixed installation path for desktop-file and icons ([#972](https://github.com/stlink-org/stlink/pull/972))
- Fix for static linking of `libssp` ([#973](https://github.com/stlink-org/stlink/pull/973), [#974](https://github.com/stlink-org/stlink/pull/974))
- [regression] Fixed wrong formatting for library install path ([#978](https://github.com/stlink-org/stlink/pull/978), [#1089](https://github.com/stlink-org/stlink/pull/1089), [#1277](https://github.com/stlink-org/stlink/pull/1277))
- Fixed installation of header files needed for compiling with `libstlink.so.1.6.1` (commit [#31b1fa1](https://github.com/stlink-org/stlink/commit/31b1fa16201521e2aaf464576f2f169981abede0), [#982](https://github.com/stlink-org/stlink/pull/982))
- Fixed `connect under reset` for `st-flash` and `st-util` ([#983](https://github.com/stlink-org/stlink/pull/983))
- Fix for `mmap() size_t overflow` in `st-flash` ([#988](https://github.com/stlink-org/stlink/pull/988), [#989](https://github.com/stlink-org/stlink/pull/989))
- [regression] `stlink-gui` installation issue on Ubuntu-18.04 ([#1001](https://github.com/stlink-org/stlink/pull/1001), [#1004](https://github.com/stlink-org/stlink/pull/1004), [#1006](https://github.com/stlink-org/stlink/pull/1006))
- `st-util`: wrong register values passed to `gdb` (STLink/V2) ([#1002](https://github.com/stlink-org/stlink/pull/1002), [#1011](https://github.com/stlink-org/stlink/pull/1011), [#1026](https://github.com/stlink-org/stlink/pull/1026), [#1027](https://github.com/stlink-org/stlink/pull/1027), [#1038](https://github.com/stlink-org/stlink/pull/1038), [#1064](https://github.com/stlink-org/stlink/pull/1064), [#1065](https://github.com/stlink-org/stlink/pull/1065))
- GDB: Fixed problems with target description ([#1013](https://github.com/stlink-org/stlink/pull/1013), [#1088](https://github.com/stlink-org/stlink/pull/1088), [#1109](https://github.com/stlink-org/stlink/pull/1109))
- [doc] Fixed wrong path for `rules.d` folder ([#1020](https://github.com/stlink-org/stlink/pull/1020))
- Fixed support for STLINK/V1 programmer ([#1045](https://github.com/stlink-org/stlink/pull/1045), [#1105](https://github.com/stlink-org/stlink/pull/1105))
- st-util v1.6.1 does not recognize option --freq (commit [#e576768](https://github.com/stlink-org/stlink/commit/e5767681f14de9851aa970a9299930ca68b2ed92), [#1055](https://github.com/stlink-org/stlink/pull/1055))
- Fixed `gettimeofday` for MSVC ([#1074](https://github.com/stlink-org/stlink/pull/1074))
- Bugfixes for compilation with clang ([#1076](https://github.com/stlink-org/stlink/pull/1076), [#1078](https://github.com/stlink-org/stlink/pull/1078))
- Fixed compilation with GCC 11 ([#1077](https://github.com/stlink-org/stlink/pull/1077))
- [regression] Flash_loader: increased wait rounds for slow boards ([#1085](https://github.com/stlink-org/stlink/pull/1085))
- Fixed support for writing option bytes ([#1102](https://github.com/stlink-org/stlink/pull/1102), [#1128](https://github.com/stlink-org/stlink/pull/1128))
- [doc] Corrected spelling mistake in bug report template ([#1103](https://github.com/stlink-org/stlink/pull/1103))
- Fixed STM32WB55 reading DEBUG IDCODE from the wrong address ([#1100](https://github.com/stlink-org/stlink/pull/1100), [#1101](https://github.com/stlink-org/stlink/pull/1101))
- Applied missing changes to tests ([#1119](https://github.com/stlink-org/stlink/pull/1119))
- Fixed reading of chip ID on Cortex-M0+ core ([#1017](https://github.com/stlink-org/stlink/pull/1017), [#1125](https://github.com/stlink-org/stlink/pull/1125), [#1126](https://github.com/stlink-org/stlink/pull/1126), [#1133](https://github.com/stlink-org/stlink/pull/1133))


# v1.6.1

Release date: 2020-06-01

This release drops support for some older operating systems. Check project README for details.

Features:

- Basic compatibility for STLink/V3 programmer ([#271](https://github.com/stlink-org/stlink/pull/271), [#863](https://github.com/stlink-org/stlink/pull/863), [#954](https://github.com/stlink-org/stlink/pull/954), [#1023](https://github.com/stlink-org/stlink/pull/1023))
  - Added support for JTAG command API v2 & distinguish protocol versions v1 and v2
  - Compatibility with the STLink/V3 firmware which dropped support for the previous API v1
  - As of firmware version J11 the STLink/V1 programmer supports API v2 commands as well
- Display programmer serial when no target is connected ([#432](https://github.com/stlink-org/stlink/pull/432), [#933](https://github.com/stlink-org/stlink/pull/933), [#943](https://github.com/stlink-org/stlink/pull/943))
- Added `connect under reset` to `stlink_open_usb( )` ([#577](https://github.com/stlink-org/stlink/pull/577), [#963](https://github.com/stlink-org/stlink/pull/963))
- Support for STM32L1, SM32L4 option bytes write ([#596](https://github.com/stlink-org/stlink/pull/596), [#844](https://github.com/stlink-org/stlink/pull/844), [#847](https://github.com/stlink-org/stlink/pull/847))
- Added `CMAKEFLAGS` and install target ([#804](https://github.com/stlink-org/stlink/pull/804), [#935](https://github.com/stlink-org/stlink/pull/935))
- Support for STM32G4 ([#822](https://github.com/stlink-org/stlink/pull/822))
- Added aliased SRAM2 region in the L496 memory map ([#824](https://github.com/stlink-org/stlink/pull/824))
- Improved support for STM32G0 ([#825](https://github.com/stlink-org/stlink/pull/825), [#850](https://github.com/stlink-org/stlink/pull/850), [#856](https://github.com/stlink-org/stlink/pull/856), [#857](https://github.com/stlink-org/stlink/pull/857))
- Added postinst script with `depmod -a` for `make package` ([#845](https://github.com/stlink-org/stlink/pull/845), [#931](https://github.com/stlink-org/stlink/pull/931))
- Calculate checksums for flash operations ([#862](https://github.com/stlink-org/stlink/pull/862), [#924](https://github.com/stlink-org/stlink/pull/924))
- Adjust the JTAG/SWD frequency via cmdline option ([#893](https://github.com/stlink-org/stlink/pull/893), [#953](https://github.com/stlink-org/stlink/pull/953))
- Added usb PID and udev rules for STLink/V2.1 found on Nucleo-L432KC and Nucleo-L552ze boards ([#900](https://github.com/stlink-org/stlink/pull/900))
- STM32G0/G4 improvements ([#910](https://github.com/stlink-org/stlink/pull/910))
  - Enable mass erase with a flash programming check
  - Handle G4 Cat3 devices with configurable dual bank flash by using a helper

Updates & changes:

- [doc] Updated compiling instructions ([#113](https://github.com/stlink-org/stlink/pull/113), commit [#10ae529](https://github.com/stlink-org/stlink/commit/10ae5294cd03aacfc07312010f026d3cb12ea56c))
- Defined `libusb` version compatibility for supported systems via `LIBUSB_API_VERSION` ([#211](https://github.com/stlink-org/stlink/pull/211), [#782](https://github.com/stlink-org/stlink/pull/782), [#895](https://github.com/stlink-org/stlink/pull/895))
- Improved argument parsing for CLI tools ([#378](https://github.com/stlink-org/stlink/pull/378), [#922](https://github.com/stlink-org/stlink/pull/922))
- [doc] Updated tutorial: macOS STLink/V1 detection ([#574](https://github.com/stlink-org/stlink/pull/574), [#587](https://github.com/stlink-org/stlink/pull/587))
- Enhanced error log with file path for `map_file()` ([#650](https://github.com/stlink-org/stlink/pull/650), [#879](https://github.com/stlink-org/stlink/pull/879), [#921](https://github.com/stlink-org/stlink/pull/921))
- Enhanced output for error msg `addr not a multiple of pagesize, not supported` ([#663](https://github.com/stlink-org/stlink/pull/663), [#945](https://github.com/stlink-org/stlink/pull/945))
- Updated STLink/V1 driver for macOS ([#735](https://github.com/stlink-org/stlink/pull/735), [#964](https://github.com/stlink-org/stlink/pull/964))
- Package distribution: Provide Windows binaries via Debian-based cross-build ([#738](https://github.com/stlink-org/stlink/pull/738), [#795](https://github.com/stlink-org/stlink/pull/795), [#798](https://github.com/stlink-org/stlink/pull/798), [#870](https://github.com/stlink-org/stlink/pull/870), [#955](https://github.com/stlink-org/stlink/pull/955))
  - [refactoring] Update, corrections & cleanup for build settings (see #955 for details)
  - New `cpack` package-config for DEB and RPM build
  - Update for travis build configuration: builds for `clang -m32`, `clang-9`, MinGW-cross on linux
  - Updated steps for release preparation
  - Project contributors now listed in separate file
  - Test files & gui now use shared `stlink-library`
- [doc] Verify correct udev configuration for device access ([#764](https://github.com/stlink-org/stlink/pull/764))
- Added more error info to `WLOGs` during probe ([#883](https://github.com/stlink-org/stlink/pull/883))
- [doc] Added missing documentation for stlink-gui ([#884](https://github.com/stlink-org/stlink/pull/884))
- Added check for `libssp` during compilation ([#885](https://github.com/stlink-org/stlink/pull/885))
- Silenced unnecessary messages ([#886](https://github.com/stlink-org/stlink/pull/886))
- [doc] Defined `libusb` & `cmake` version compatibility ([#896](https://github.com/stlink-org/stlink/pull/896), [#897](https://github.com/stlink-org/stlink/pull/897), [#899](https://github.com/stlink-org/stlink/pull/899), commit [#27aa888](https://github.com/stlink-org/stlink/commit/27aa88821197d3ffe82baff4e971c3488ec39899))
- Update for STM32G471/473/474/483/484 devices ([#901](https://github.com/stlink-org/stlink/pull/901))
- [doc] `st-flash --flash=n[k][m]` command line option to override device model ([#902](https://github.com/stlink-org/stlink/pull/902))
- [refactoring] Improved cmake build process ([#912](https://github.com/stlink-org/stlink/pull/912))
  - Set up a `libusb` log level accordingly to verbosity ([#894](https://github.com/stlink-org/stlink/pull/894)
  - [compatibility] Updated `libusb` to v1.0.23 ([#895](https://github.com/stlink-org/stlink/pull/895)
  - Updated compiling doc & version support ([#896](https://github.com/stlink-org/stlink/pull/896), [#897](https://github.com/stlink-org/stlink/pull/897), [#899](https://github.com/stlink-org/stlink/pull/899))
  - Version requirements & pkg-maintainer
  - Fixed install paths in build script
  - Updated C-flag `-std=gnu99` to `gnu11`)
  - Added `cmake` uninstall target ([#619](https://github.com/stlink-org/stlink/pull/619), [#907](https://github.com/stlink-org/stlink/pull/907))
  - Integrated module `GNUInstallDirs.cmake` ([#557](https://github.com/stlink-org/stlink/pull/557))
  - [doc] Defined version compatibility and installation instructions for macOS
  - [refactoring] `libusb` detection
  - Deprecated old `appveyor-mingw` script
- [refactoring] BSD-License-compliant rewrite of flashloader source files ([#915](https://github.com/stlink-org/stlink/pull/915), [#932](https://github.com/stlink-org/stlink/pull/932))
- [refactoring] Overall option code rework ([#927](https://github.com/stlink-org/stlink/pull/927))
- [refactoring] Build settings / GUI-Build on UNIX-based systems if `GTK3` is detected ([#929](https://github.com/stlink-org/stlink/pull/929))
- [refactoring] Reconfiguration of package build process ([#931](https://github.com/stlink-org/stlink/pull/931), [#936](https://github.com/stlink-org/stlink/pull/936), [#940](https://github.com/stlink-org/stlink/pull/940), commit [#9b19f92](https://github.com/stlink-org/stlink/commit/9b19f9225460472af9d98959b7217d0a840ee972))
- [refactoring] `st-util`: Removed now useless v1/v2 STLink version stuff ([#934](https://github.com/stlink-org/stlink/pull/934))
- [refactoring] Cleanup for option bytes and flash settings ([#941](https://github.com/stlink-org/stlink/pull/941))
- Added compilation guideline for MSVC toolchain ([#942](https://github.com/stlink-org/stlink/pull/942))
- [refactoring] Cleanup of `cmake` build process ([#944](https://github.com/stlink-org/stlink/pull/944), [#946](https://github.com/stlink-org/stlink/pull/946), [#947](https://github.com/stlink-org/stlink/pull/947))
  - `libusb` package extraction no longer requires `7zip` as an external unarchiver

Fixes:

- Fixed wait-loop for `flash_loader_run()` ([#290](https://github.com/stlink-org/stlink/pull/290))
- Better argument parsing for CLI tools: `stlink_open_usb` can address v1, v2, v3 ([#378](https://github.com/stlink-org/stlink/pull/378), [#922](https://github.com/stlink-org/stlink/pull/922))
- Clear the PG bit before setting the `PER` bit ([#579](https://github.com/stlink-org/stlink/pull/579), [#876](https://github.com/stlink-org/stlink/pull/876))
- Fixed compilation issues with int length on 32-bit platforms ([#629](https://github.com/stlink-org/stlink/pull/629), [#908](https://github.com/stlink-org/stlink/pull/908))
- Fixed `st-info --probe` mechanism ([#679](https://github.com/stlink-org/stlink/pull/679), [#918](https://github.com/stlink-org/stlink/pull/918))
- [regression] Fixed sign-compare (`size != rep_len`) in `usb.c` ([#772](https://github.com/stlink-org/stlink/pull/772), [#869](https://github.com/stlink-org/stlink/pull/869), [#872](https://github.com/stlink-org/stlink/pull/872), [#891](https://github.com/stlink-org/stlink/pull/891))
- Fixed dead loop after an unexpected unplug ([#780](https://github.com/stlink-org/stlink/pull/780), [#812](https://github.com/stlink-org/stlink/pull/812), [#913](https://github.com/stlink-org/stlink/pull/913))
- Avoid re-define of `O_BINARY` on Windows ([#788](https://github.com/stlink-org/stlink/pull/788))
- Fixed stlink lock-up when not connected to a device via JTAG / SWD ([#835](https://github.com/stlink-org/stlink/pull/835), [#943](https://github.com/stlink-org/stlink/pull/943))
- Fixed `st-flash` manpage read example ([#858](https://github.com/stlink-org/stlink/pull/858))
- Fixed stlink support with no mass storage ([#861](https://github.com/stlink-org/stlink/pull/861))
- Make `version.cmake` more error-resistant ([#872](https://github.com/stlink-org/stlink/pull/872))
- Error return in failed probe ([#887](https://github.com/stlink-org/stlink/pull/887), [#890](https://github.com/stlink-org/stlink/pull/890))
- Fixed broken build on 32-bit systems ([#919](https://github.com/stlink-org/stlink/pull/919), [#920](https://github.com/stlink-org/stlink/pull/920))
- `st-flash`: Minor usage fix and make cmdline parsing more user friendly ([#925](https://github.com/stlink-org/stlink/pull/925))
- [regression] Restored functionality of make test builds ([#926](https://github.com/stlink-org/stlink/pull/926), [#929](https://github.com/stlink-org/stlink/pull/929))
- Fixed compilation error due to uninitialized cpuid ([#937](https://github.com/stlink-org/stlink/pull/937), [#938](https://github.com/stlink-org/stlink/pull/938))
- Fixes for STM32F0 flashloader ([#958](https://github.com/stlink-org/stlink/pull/958), [#959](https://github.com/stlink-org/stlink/pull/959))
- Set static link for `libssp` (stack-smashing protection) ([#960](https://github.com/stlink-org/stlink/pull/960), [#961](https://github.com/stlink-org/stlink/pull/961))
- Fixed udev rules installing to wrong directory ([#966](https://github.com/stlink-org/stlink/pull/966))
- Fixed formatting for options display in `st-flash` & `st-info` (commits [#c783d0e](https://github.com/stlink-org/stlink/commit/c783d0e777ccc83a7a8be26a4f4d3414e0478560) and [#562cd24](https://github.com/stlink-org/stlink/commit/562cd2496e696dbd22950925866aac662d81ee5f))


# v1.6.0

Release date: 2020-02-20

Major changes and added features:

- Initial support for STM32L41X ([#754](https://github.com/stlink-org/stlink/pull/754), [#799](https://github.com/stlink-org/stlink/pull/799))
- Verified support for CKS32F103C8T6 and related CKS devices with Core-ID 0x2ba01477 ([#756](https://github.com/stlink-org/stlink/pull/756), [#757](https://github.com/stlink-org/stlink/pull/757), [#805](https://github.com/stlink-org/stlink/pull/805), [#834](https://github.com/stlink-org/stlink/pull/834), Regression-Fixes: [#761](https://github.com/stlink-org/stlink/pull/761), [#766](https://github.com/stlink-org/stlink/pull/766))
- Added preliminary support for some STM32G0 chips ([#759](https://github.com/stlink-org/stlink/pull/759), [#760](https://github.com/stlink-org/stlink/pull/760), [#797](https://github.com/stlink-org/stlink/pull/797))
- Added support for mass erasing second bank on `STM32F10x_XL` ([#767](https://github.com/stlink-org/stlink/pull/767), [#768](https://github.com/stlink-org/stlink/pull/768))
- Added call to clear `PG` bit after writing to flash ([#773](https://github.com/stlink-org/stlink/pull/773))
- Added support to write option bytes for the STM32G0 ([#778](https://github.com/stlink-org/stlink/pull/778))
- Added support for STM32WB55 chips ([#786](https://github.com/stlink-org/stlink/pull/786), [#810](https://github.com/stlink-org/stlink/pull/810), [#816](https://github.com/stlink-org/stlink/pull/816))
- Added `STLink V3SET` VID:PIDs to the udev rules ([#789](https://github.com/stlink-org/stlink/pull/789))
- Support for `STM32+Audio` v2-1 firmware ([#790](https://github.com/stlink-org/stlink/pull/790))
- Build for Windows under Debian/Ubuntu ([#802](https://github.com/stlink-org/stlink/pull/802))
- Allow for 64 bytes serials ([#809](https://github.com/stlink-org/stlink/pull/809))
- Added full support for STLINK CHIP ID L4RX ([#814](https://github.com/stlink-org/stlink/pull/814), [#839](https://github.com/stlink-org/stlink/pull/839))
- Added support for the STLink/V2.1 when flashed with no mass storage (PID 0x3752) ([#819](https://github.com/stlink-org/stlink/pull/819), [#861](https://github.com/stlink-org/stlink/pull/861))
- Added support for writing option bytes on STM32L0xx ([#830](https://github.com/stlink-org/stlink/pull/830))
- Added support to read and write option bytes for STM32F2 series ([#836](https://github.com/stlink-org/stlink/pull/836), [#837](https://github.com/stlink-org/stlink/pull/837))
- Added support to read and write option bytes for STM32F446 ([#843](https://github.com/stlink-org/stlink/pull/843))

Updates and fixes:

- Fixed an issue with versioning stuck at 1.4.0 for versions cloned with git ([#563](https://github.com/stlink-org/stlink/pull/563), [#762](https://github.com/stlink-org/stlink/pull/762), [#772](https://github.com/stlink-org/stlink/pull/772))
- Fixed `unkown chip id`, piped output and `st-util -v` ([#665](https://github.com/stlink-org/stlink/pull/665), [#763](https://github.com/stlink-org/stlink/pull/763))
- Updated STM32F3xx chip ID that covers a few different devices ([#685](https://github.com/stlink-org/stlink/pull/685), [#758](https://github.com/stlink-org/stlink/pull/758))
- Made udev rules and modprobe conf installation optional ([#741](https://github.com/stlink-org/stlink/pull/741))
- Fixed case when `__FILE__` doesn't contain either `/` nor `\\` ([#745](https://github.com/stlink-org/stlink/pull/745))
- Fixed double dash issue in doc/man ([#746](https://github.com/stlink-org/stlink/pull/746), [#747](https://github.com/stlink-org/stlink/pull/747))
- Compiling documentation: package is called `libusb-1.0-0-dev` on Debian ([#748](https://github.com/stlink-org/stlink/pull/748))
- Only do bank calculation on STM32L4 devices with dual banked flash / Added chip-ID 0x464 for STM32L41xxx/L42xxx devices ([#751](https://github.com/stlink-org/stlink/pull/751))
- Added `O_BINARY` option to open file ([#753](https://github.com/stlink-org/stlink/pull/753))
- Fixed versioning when compiling from the checked out git-repo ([#762](https://github.com/stlink-org/stlink/pull/762), [#772](https://github.com/stlink-org/stlink/pull/772))
- win32: move usleep definition to `unistd.h` ([#765](https://github.com/stlink-org/stlink/pull/765))
- Fixed relative path to the UI files needed by `stlink-gui-local` (GUI) ([#770](https://github.com/stlink-org/stlink/pull/770), [#771](https://github.com/stlink-org/stlink/pull/771))
- Added howto for sending `NRST` signal through GDB ([#774](https://github.com/stlink-org/stlink/pull/774), [#776](https://github.com/stlink-org/stlink/pull/776), [#779](https://github.com/stlink-org/stlink/pull/779))
- Fixed package name `devscripts` in doc/compiling.md ([#775](https://github.com/stlink-org/stlink/pull/775))
- Fixed few potential memory/resource leaks ([#803](https://github.com/stlink-org/stlink/pull/803), [#831](https://github.com/stlink-org/stlink/pull/831))
- Updated Linux source repositories in README.md: Debian and Ubuntu ([#821](https://github.com/stlink-org/stlink/pull/821), [#835](https://github.com/stlink-org/stlink/pull/835), [#859](https://github.com/stlink-org/stlink/pull/859))
- Do not issue JTAG reset on STLink/V1 ([#828](https://github.com/stlink-org/stlink/pull/828))
- Fixed flash size of STM32 Discovery VL ([#829](https://github.com/stlink-org/stlink/pull/829))
- Updated documentation on software structure ([#851](https://github.com/stlink-org/stlink/pull/851))

General project updates:

- Updated `README.md`, `CHANGELOG.md` and issue templates (Nightwalker-87)
- Fixed travis build config file (Nightwalker-87)
- Added `CODE_OF_CONDUCT` (Nightwalker-87)
- Archived page from github project wiki to doc/wiki_old.md (Nightwalker-87)


# v1.5.1

Release date: 2018-09-13

Major changes and added features:

- Added reset through `AIRCR` ([#254](https://github.com/stlink-org/stlink/pull/254), [#540](https://github.com/stlink-org/stlink/pull/540), [#712](https://github.com/stlink-org/stlink/pull/712))
- Added creation of icons for `.desktop` file ([#684](https://github.com/stlink-org/stlink/pull/684), [#708](https://github.com/stlink-org/stlink/pull/708))
- Added desktop file for linux ([#688](https://github.com/stlink-org/stlink/pull/688))
- Added button to export STM32 flash memory to a file ([#691](https://github.com/stlink-org/stlink/pull/691))
- Updated `libusb` to 1.0.22 ([#695](https://github.com/stlink-org/stlink/pull/695)) - (related Bugs: [#438](https://github.com/stlink-org/stlink/pull/438), [#632](https://github.com/stlink-org/stlink/pull/632))
- Added icons for stlink GUI ([#697](https://github.com/stlink-org/stlink/pull/697))
- Added support for STM32L4R9 target ([#694](https://github.com/stlink-org/stlink/pull/694), [#699](https://github.com/stlink-org/stlink/pull/699))
- Added memory map for STM32F411RE target ([#709](https://github.com/stlink-org/stlink/pull/709))
- Implemented intel hex support for `GTK` GUI ([#713](https://github.com/stlink-org/stlink/pull/713), [#718](https://github.com/stlink-org/stlink/pull/718))

Updates and fixes:

- Fixed missing flash_loader for STM32L0x ([#269](https://github.com/stlink-org/stlink/pull/269), [#274](https://github.com/stlink-org/stlink/pull/274), [#654](https://github.com/stlink-org/stlink/pull/654), [#675](https://github.com/stlink-org/stlink/pull/675))
- Fix for stlink library calls `exit()` or `_exit()` ([#634](https://github.com/stlink-org/stlink/pull/634), [#696](https://github.com/stlink-org/stlink/pull/696))
- Added semihosting parameter documentation in doc/man ([#674](https://github.com/stlink-org/stlink/pull/674))
- Fixed reference to non-exisiting `st-term` tool in doc/man ([#676](https://github.com/stlink-org/stlink/pull/676))
- Fixed serial number size mismatch with `stlink_open_usb()` ([#680](https://github.com/stlink-org/stlink/pull/680))
- Debian packaging, `cmake` and `README.md` fixes ([#682](https://github.com/stlink-org/stlink/pull/682), [#683](https://github.com/stlink-org/stlink/pull/683))
- Disabled static library installation by default ([#702](https://github.com/stlink-org/stlink/pull/702))
- Fix for `libusb` deprecation ([#703](https://github.com/stlink-org/stlink/pull/703), [#704](https://github.com/stlink-org/stlink/pull/704))
- Renamed `STLINK_CHIPID_STM32_L4R9` to `STLINK_CHIPID_STM32_L4Rx` ([#706](https://github.com/stlink-org/stlink/pull/706))
- [regression] stlink installation under Linux (Debian 9) is broken since #695 ([#700](https://github.com/stlink-org/stlink/pull/700), [#701](https://github.com/stlink-org/stlink/pull/701), [#707](https://github.com/stlink-org/stlink/pull/707))
- Fixed flash memory map for STM32F72xxx target ([#711](https://github.com/stlink-org/stlink/pull/711))
- Proper flash page size calculation for STM32F412xx target ([#721](https://github.com/stlink-org/stlink/pull/721))
- Return correct value on `EOF` for semihosting `SYS_READ` ([#726](https://github.com/stlink-org/stlink/pull/726), [#727](https://github.com/stlink-org/stlink/pull/727), [#728](https://github.com/stlink-org/stlink/pull/728), [#729](https://github.com/stlink-org/stlink/pull/729), [#730](https://github.com/stlink-org/stlink/pull/730), [#731](https://github.com/stlink-org/stlink/pull/731), [#732](https://github.com/stlink-org/stlink/pull/732))
- FreeBSD defines `LIBUSB_API_VERSION` instead of `LIBUSBX_API_VERSION` ([#733](https://github.com/stlink-org/stlink/pull/733))


# v1.5.0

Release date: 2018-02-16

Major changes and added features:

- Added support of STM32L496xx/4A6xx devices ([#615](https://github.com/stlink-org/stlink/pull/615), [#657](https://github.com/stlink-org/stlink/pull/657))
- Added unknown chip dummy to obtain the serial of the STlink by a call to `st-info --probe` ([#641](https://github.com/stlink-org/stlink/pull/641))
- Added support for STM32F72xx (chip-ID: 0x452) devices (commit [#1969148](https://github.com/stlink-org/stlink/commit/19691485359afef1a256964afcbb8dcf4b733209))

Updates and fixes:

- Fixed verification of flash error for STM32L496x device ([#617](https://github.com/stlink-org/stlink/pull/617), [#618](https://github.com/stlink-org/stlink/pull/618))
- Updated Linux source repositories in README.md: Gentoo, Fedora and RedHat/CentOS ([#622](https://github.com/stlink-org/stlink/pull/622), [#635](https://github.com/stlink-org/stlink/pull/635))
- Updated changelog in debian package ([#630](https://github.com/stlink-org/stlink/pull/630))
- Added `LIB_INSTALL_DIR` to correct libs install on 64-bit systems ([#633](https://github.com/stlink-org/stlink/pull/633), [#636](https://github.com/stlink-org/stlink/pull/636))
- Fixed write for microcontroller with RAM size less or equal to 32K ([#637](https://github.com/stlink-org/stlink/pull/637))
- Fixed memory map for STM32L496xx boards ([#639](https://github.com/stlink-org/stlink/pull/639))
- Fixed `__FILE__` base name extraction ([#624](https://github.com/stlink-org/stlink/pull/624), [#628](https://github.com/stlink-org/stlink/pull/628), [#648](https://github.com/stlink-org/stlink/pull/648))
- Added debian/triggers to run `ldconfig` ([#664](https://github.com/stlink-org/stlink/pull/664))
- Fixed build on Fedora with GCC 8 ([#666](https://github.com/stlink-org/stlink/pull/666), [#667](https://github.com/stlink-org/stlink/pull/667), [#668](https://github.com/stlink-org/stlink/pull/668))


# v1.4.0

Release date: 2017-07-01

Major changes and added features:

- Allow building of debian package with CPack ([#554](https://github.com/stlink-org/stlink/pull/554), commit [#5b69f25](https://github.com/stlink-org/stlink/commit/5b69f25198a1a8f34e2ee48d1ad20f79447e3d55))
- Added support for STM32L011 target ([#564](https://github.com/stlink-org/stlink/pull/564), [#565](https://github.com/stlink-org/stlink/pull/565), [#572](https://github.com/stlink-org/stlink/pull/572))
- Added support for flashing second bank on STM32F10x_XL ([#592](https://github.com/stlink-org/stlink/pull/592))
- Initial support to compile with Microsoft Visual Studio 2017 ([#602](https://github.com/stlink-org/stlink/pull/602))
- Added support for STM32L452 target ([#603](https://github.com/stlink-org/stlink/pull/603), [#608](https://github.com/stlink-org/stlink/pull/608))

Updates and fixes:

- Added `--flash=n[k][m]` command line option to override device model ([#305](https://github.com/stlink-org/stlink/pull/305), [#516](https://github.com/stlink-org/stlink/pull/516), [#576](https://github.com/stlink-org/stlink/pull/576))
- Updated `libusb` to 1.0.21 for Windows ([#562](https://github.com/stlink-org/stlink/pull/562))
- Fixed low-voltage flashing on STM32F7 devices ([#566](https://github.com/stlink-org/stlink/pull/566), [#567](https://github.com/stlink-org/stlink/pull/567))
- Fixed building with mingw64 ([#569](https://github.com/stlink-org/stlink/pull/569), [#573](https://github.com/stlink-org/stlink/pull/573), [#578](https://github.com/stlink-org/stlink/pull/578), [#582](https://github.com/stlink-org/stlink/pull/582), [#584](https://github.com/stlink-org/stlink/pull/584), [#610](https://github.com/stlink-org/stlink/pull/610), [#846](https://github.com/stlink-org/stlink/pull/846))
- Fixed possible memory leak ([#570](https://github.com/stlink-org/stlink/pull/570), [#571](https://github.com/stlink-org/stlink/pull/571))
- Fixed installation path for shared objects ([#581](https://github.com/stlink-org/stlink/pull/581))
- Fixed a few `-Wformat` warnings ([#582](https://github.com/stlink-org/stlink/pull/582))
- Removed unused defines in `mingw.h` ([#583](https://github.com/stlink-org/stlink/pull/583))
- Skip `GTK` detection when cross-compiling ([#588](https://github.com/stlink-org/stlink/pull/588))
- Fixed compilation with GCC 7 ([#590](https://github.com/stlink-org/stlink/pull/590), [#591](https://github.com/stlink-org/stlink/pull/591))
- Fixed flashing to `F0 device` targets ([#594](https://github.com/stlink-org/stlink/pull/594), [#595](https://github.com/stlink-org/stlink/pull/595))
- Fixed wrong counting when flashing ([#605](https://github.com/stlink-org/stlink/pull/605))


# v1.3.1

Release date: 2017-02-25

Major changes and added features:

- Added support for Semihosting `SYS_READC` ([#546](https://github.com/stlink-org/stlink/pull/546))
- Added support for STM32F413 ([#549](https://github.com/stlink-org/stlink/pull/549), [#550](https://github.com/stlink-org/stlink/pull/550), [#758](https://github.com/stlink-org/stlink/pull/758))
- Added preliminary support for STM32L011 to see it after probe (chip-ID 0x457) ([#558](https://github.com/stlink-org/stlink/pull/558), [#598](https://github.com/stlink-org/stlink/pull/598))

Updates and fixes:

- `cmake/CPackConfig.cmake`: Fixup OSX zip filename
- Updated source repositories in README.md: Windows, macOS, Alpine Linux
- Compilation fixes ([#547](https://github.com/stlink-org/stlink/pull/547), [#551](https://github.com/stlink-org/stlink/pull/551), [#552](https://github.com/stlink-org/stlink/pull/552))
- Stripped full paths to source files in log ([#548](https://github.com/stlink-org/stlink/pull/548))
- Fixed incorrect release folder name in docs ([#560](https://github.com/stlink-org/stlink/pull/560))
- Fixed compilation when path includes spaces ([#561](https://github.com/stlink-org/stlink/pull/561))


# v1.3.0

Release date: 2017-01-28

Major changes and added features:

- Deprecation of autotools (`autoconf`, `automake`) and fixed build with MinGW ([#83](https://github.com/stlink-org/stlink/pull/83), [#431](https://github.com/stlink-org/stlink/pull/431), [#434](https://github.com/stlink-org/stlink/pull/434), [#465](https://github.com/stlink-org/stlink/pull/465))
- Added intel hex file reading for `st-flash` ([#110](https://github.com/stlink-org/stlink/pull/110), [#157](https://github.com/stlink-org/stlink/pull/157), [#457](https://github.com/stlink-org/stlink/pull/547), [#459](https://github.com/stlink-org/stlink/pull/549))
- Added support for ARM semihosting to `st-util` ([#147](https://github.com/stlink-org/stlink/pull/147), [#227](https://github.com/stlink-org/stlink/pull/227), [#454](https://github.com/stlink-org/stlink/pull/454), [#455](https://github.com/stlink-org/stlink/pull/455))
- Added manpages (generated with `pandoc` from Markdown) ([#208](https://github.com/stlink-org/stlink/pull/208), [#464](https://github.com/stlink-org/stlink/pull/464), [#466](https://github.com/stlink-org/stlink/pull/466), [#467](https://github.com/stlink-org/stlink/pull/467))
- Removal of undocumented `st-term` utility, which is now replaced by `st-util` ARM semihosting feature ([#228](https://github.com/stlink-org/stlink/pull/228), [#507](https://github.com/stlink-org/stlink/pull/507), commit [#3fd0f09](https://github.com/stlink-org/stlink/commit/3fd0f099782506532198473b24f643a3f68d5ff9))
- Support serial numbers argument for `st-util` and `st-flash` to probe and control multiple connected programmers ([#318](https://github.com/stlink-org/stlink/pull/318), [#398](https://github.com/stlink-org/stlink/pull/398), [#541](https://github.com/stlink-org/stlink/pull/541))
- Added 'k' (kill) command to gdb-server, which resets the connection ([#358](https://github.com/stlink-org/stlink/pull/358), [#525](https://github.com/stlink-org/stlink/pull/525), [#527](https://github.com/stlink-org/stlink/pull/527), [#528](https://github.com/stlink-org/stlink/pull/528))
- Merge `st-probe` tool into `st-info` ([#398](https://github.com/stlink-org/stlink/pull/398))
- Added support for native debian packaging ([#444](https://github.com/stlink-org/stlink/pull/444), [#472](https://github.com/stlink-org/stlink/pull/472), [#473](https://github.com/stlink-org/stlink/pull/473), [#482](https://github.com/stlink-org/stlink/pull/482), [#483](https://github.com/stlink-org/stlink/pull/483), [#484](https://github.com/stlink-org/stlink/pull/484), [#485](https://github.com/stlink-org/stlink/pull/485))
- Rewritten commandline parsing for `st-flash` ([#459](https://github.com/stlink-org/stlink/pull/459))
- Added `--reset` command to `st-flash` ([#505](https://github.com/stlink-org/stlink/pull/505))

Chip support added for:

- STM32F401XE: Added memory map for device ([#460](https://github.com/stlink-org/stlink/pull/460))
- STM32F410RBTx ([#418](https://github.com/stlink-org/stlink/pull/418))
- STM32F412 ([#537](https://github.com/stlink-org/stlink/pull/537), [#538](https://github.com/stlink-org/stlink/pull/538))
- STM32F7xx ([#324](https://github.com/stlink-org/stlink/pull/324), [#326](https://github.com/stlink-org/stlink/pull/326), [#327](https://github.com/stlink-org/stlink/pull/327), [#337](https://github.com/stlink-org/stlink/pull/337))
- STM32F7x7x ([#433](https://github.com/stlink-org/stlink/pull/433), [#435](https://github.com/stlink-org/stlink/pull/435), [#436](https://github.com/stlink-org/stlink/pull/436), [#509](https://github.com/stlink-org/stlink/pull/509))
- STM32L0xx Cat2 devices (chip-ID: 0x425) ([#414](https://github.com/stlink-org/stlink/pull/414))
- STM32L0xx Cat5 devices (chip-ID: 0x447) ([#387](https://github.com/stlink-org/stlink/pull/387), [#406](https://github.com/stlink-org/stlink/pull/406))
- STM32L4xx ([#321](https://github.com/stlink-org/stlink/pull/321))
- STM32L432 ([#500](https://github.com/stlink-org/stlink/pull/500), [#501](https://github.com/stlink-org/stlink/pull/501))

Updates and fixes:

- Do a JTAG reset prior to reading CPU information when processor is in deep sleep ([#291](https://github.com/stlink-org/stlink/pull/291), [#428](https://github.com/stlink-org/stlink/pull/428), [#430](https://github.com/stlink-org/stlink/pull/430), [#451](https://github.com/stlink-org/stlink/pull/451))
- Fixed `unaligned addr or size` when trying to write a program in RAM ([#323](https://github.com/stlink-org/stlink/pull/323))
- Fixed flashing on `STM32_F3_SMALL` ([#325](https://github.com/stlink-org/stlink/pull/325))
- Fixed STM32L-problem with flash loader ([#390](https://github.com/stlink-org/stlink/pull/390), [#407](https://github.com/stlink-org/stlink/pull/407), [#408](https://github.com/stlink-org/stlink/pull/408))
- Don't read the target voltage on startup, because it crashes STM32F100 ([#423](https://github.com/stlink-org/stlink/pull/423), [#424](https://github.com/stlink-org/stlink/pull/424))
- Added a useful error message instead of `[!] send_recv` ([#425](https://github.com/stlink-org/stlink/pull/425), [#426](https://github.com/stlink-org/stlink/pull/426))
- Fixed STM32F030 erase error ([#442](https://github.com/stlink-org/stlink/pull/442))
- Fixed memory map for STM32F7xx ([#453](https://github.com/stlink-org/stlink/pull/453), [#456](https://github.com/stlink-org/stlink/pull/456))
- Redesign of `st-flash` commandline options parsing ([#459](https://github.com/stlink-org/stlink/pull/459))
- Set `SWDCLK` and fixed `jtag_reset` bug ([#462](https://github.com/stlink-org/stlink/pull/462), [#475](https://github.com/stlink-org/stlink/pull/475), [#534](https://github.com/stlink-org/stlink/pull/534))
- doc/compiling.md: Add note about installation and `ldconfig` ([#478](https://github.com/stlink-org/stlink/pull/478), commit [#be66bbf](https://github.com/stlink-org/stlink/commit/be66bbf200c718904514b044ba84d64a36456218))
- Fixed Release target to generate the man-pages with `pandoc` ([#479](https://github.com/stlink-org/stlink/pull/479))
- Fixed Cygwin build ([#487](https://github.com/stlink-org/stlink/pull/487), ([#506](https://github.com/stlink-org/stlink/pull/506))
- Reset flash mass erase (MER) bit after mass erase for safety ([#489](https://github.com/stlink-org/stlink/pull/489))
- Wrong extract command in `FindLibUSB.cmake` ([#510](https://github.com/stlink-org/stlink/pull/510), [#511](https://github.com/stlink-org/stlink/pull/511))
- Fixed compilation error on Ubuntu 16.10 ([#514](https://github.com/stlink-org/stlink/pull/514), [#525](https://github.com/stlink-org/stlink/pull/525))


# v1.2.0

Release date: 2016-05-16

Features added:

- Added multiple stlink probing (`st-info --probe`, `st-info --hla-serial`) with printing serial in hex and OpenOCD `hla_serial` format (Jerry Jacobs)
- Added stlink usb probe API functions (Jerry Jacobs)
- Added parameter to specify one stlink v2 of many (Georg von Zengen)

Updates and fixes:

- Refactoring/fixes of flash loader (Maxime Coquelin)
- Synchronized cache for STM32F7 (Tristan Gingold)
- Allow flashing of STM32L4 down to 1.71 V (Greg Meiste)
- Fix on STM32L4 to clear flash mass erase flags on CR (Bruno Dal Bo)
- Proper writing of page 0 of second bank for STM32L476xe (Tobias Badertscher)
- Trace the read data in `stlink_read_debug32` and not the address of the variable (Tobias Badertscher)
- Mac OS X El Capitan platform support confirmation (Nikolay)
- Do not send a `NULL` at end of packets to `gdb` (Tristan Gingold)
- Correctly compute flash write size for partial pages (Dave Vandervies)
- `_stlink_usb_reset` use hardreset (mlundinse)
- Make sure MCU is halted before running RAM based flashloaders (mlundinse)
- Could not flash `STM32_F3_SMALL` (Max Chen)
- STM32F4 8-bit support for 1.8v operation (Andy Isaacson)
- Fixed STM32F2xx memory map (Nicolas Schodet)
- Memory map for STM32F42xxx and STM32F43xxx devices (Craig Lilley)
- Stm32l0x flash loader (Robin Kreis)
- Modified determination of erased byte pattern when flashing ([#193](https://github.com/stlink-org/stlink/pull/193), [#377](https://github.com/stlink-org/stlink/pull/377))
- Use libusb synchronous api ([#194](https://github.com/stlink-org/stlink/pull/194), [#225](https://github.com/stlink-org/stlink/pull/225), [#374](https://github.com/stlink-org/stlink/pull/374))
- Fixed segfault when programmer is already busy and `NULL` pointers are in the list ([#256](https://github.com/stlink-org/stlink/pull/256), [#394](https://github.com/stlink-org/stlink/pull/394))
- Fixed gdb-server: Cortex M0 chips have no `FP_CTRL` register for breakpoints ([#266](https://github.com/stlink-org/stlink/pull/266), [#273](https://github.com/stlink-org/stlink/pull/273), [#341](https://github.com/stlink-org/stlink/pull/341))
- Fixed issue where "unknown chip id!" was seen every other time ([#352](https://github.com/stlink-org/stlink/pull/352), [#367](https://github.com/stlink-org/stlink/pull/367), [#381](https://github.com/stlink-org/stlink/pull/381))
- Send F4 memory-map and features for STM32F429 ([#188](https://github.com/stlink-org/stlink/pull/188), [#196](https://github.com/stlink-org/stlink/pull/196), [#250](https://github.com/stlink-org/stlink/pull/250), [#251](https://github.com/stlink-org/stlink/pull/251)) (Release v1.1.0)
- Added AHB3 Peripherals definition for STM32F4 ([#218](https://github.com/stlink-org/stlink/pull/218), [#288](https://github.com/stlink-org/stlink/pull/288)) (Release v1.1.0)
- Reset: st-flash does not work when CPU is in sleep mode ([#62](https://github.com/stlink-org/stlink/pull/62)) (Release v1.0.0)
- Ensure USB device search succeeds if the matched device is at index 0 ([#126](https://github.com/stlink-org/stlink/pull/126), [#151](https://github.com/stlink-org/stlink/pull/151)) (Release v1.0.0)
- Corrected flash size register address for STM32F2 devices ([#278](https://github.com/stlink-org/stlink/pull/278)) (Release v1.0.0)

Chip support added for:

- STM32L053R8 (Jean-Luc Béchennec)
- STM32F7 Support (mlundinse)
- Added STM32L4 to CHIPID #defines and devices[], flash driver and loader (Dave Vandervies)
- Basic support for STM32F446 (Pavel Kirienko)
- STM32F303 High Density
- STM32F469/STM32F479 ([#345](https://github.com/stlink-org/stlink/pull/345), [#555](https://github.com/stlink-org/stlink/pull/555)) (Release v1.2.0)
- STM32L1xx Cat.2 devices (Nicolas Schodet)
- STM32L1xx (chip-ID 0x427) ([#152](https://github.com/stlink-org/stlink/pull/152), [#163](https://github.com/stlink-org/stlink/pull/163), [#165](https://github.com/stlink-org/stlink/pull/165)) (Release v1.0.0)
- Added `SIGINT` handler for stlink cleanup ([#31](https://github.com/stlink-org/stlink/pull/31), [#135](https://github.com/stlink-org/stlink/pull/135)) (Release v1.0.0)

Board support added for:

- Nucleo-F303RE (Kyle Manna)
- Nucleo-F411RE (texane)

Build system:

- Travis: Initial support for Travis continues integration on Linux & Mac OS X (Jerry Jacobs)
- CMake: Document in README.md and add extra strict compiler flags (Jerry Jacobs)
- CMake: First stab at a `cmake` build (Josh Bialkowski)
