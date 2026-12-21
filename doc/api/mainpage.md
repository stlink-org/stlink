# stlink-lib API {#mainpage}

stlink-lib is the library behind the stlink tools (st-flash, st-info, st-util,
st-trace, st-server and stlink-gui). It talks to ST-LINK/V1, V2, V2-1 and V3
debug probes via libusb (or via st-server over TCP) and programs and debugs
STM32 targets through them.

> **Status:** the library interface is being prepared for use by other applications.
> It is not stable yet: functions, types and headers may change between
> releases.

## Modules

| Module | Content |
|---|---|
| @ref api_device | list, open, probe and close devices (USB, remote) |
| @ref api_adapter | version, mode, SWD clock and target voltage of the ST-LINK |
| @ref api_target | connect, identify, halt, run, step and reset the target |
| @ref api_target_info | target description and options of a handle (accessors of stlink_t) |
| @ref api_memory | memory, core register and DAP register access |
| @ref api_flash | erase, program and verify flash and OTP memory |
| @ref api_sram_file | files, Intel HEX, SRAM download |
| @ref api_option_bytes | option bytes and option control registers |
| @ref api_trace | SWO trace: target configuration and capture |
| @ref api_chipid | chip database from the `*.chip` files |
| @ref api_logging | log messages, log handler and log level |
| @ref api_progress | progress handler |
| @ref api_error | category of the last error of a device handle |
| @ref api_util | helpers |
| @ref api_version | version of the library at run time |
| @ref api_macros | export and deprecation macros |
| @ref api_backend | the backend interface (stlink_backend_t) |
| @ref api_legacy | deprecated functions and names |

## Example

Program a binary file into the flash of the first ST-LINK found:

```c
#include <stlink.h>
#include <chipid.h>
#include <common_flash.h>
#include <logging.h>
#include <usb.h>

int main(void) {
    stlink_log_set_level(STLINK_LOG_WARN);  // log level of the application (default: debug)
    stlink_init_chipids(NULL);              // load the chip database before opening a device

    stlink_t *sl = stlink_open_usb(UWARN, CONNECT_NORMAL, NULL, 0);
    if(sl == NULL) { return 1; }            // no ST-LINK found

    int32_t err = -1;
    if(stlink_get_flash_size(sl) != 0 &&    // target identified
       stlink_force_debug(sl) == 0) {       // halt the core
        err = stlink_fwrite_flash(sl, "firmware.bin", stlink_get_flash_base(sl), SECTION_ERASE);
        stlink_reset(sl, RESET_AUTO);
    }

    stlink_exit_debug_mode(sl);             // detach cleanly
    stlink_close(sl);
    return err ? 1 : 0;
}
```

Build against the installed library with pkg-config (`stlink.pc`; for linking the static library,
`--static` adds libusb-1.0 and, where the library was linked with them, the thread library and
librt, on Windows `-static -lssp` and the Winsock libraries wsock32 and ws2_32):

```sh
cc example.c $(pkg-config --cflags --libs stlink)
```

or with CMake (package `stlink`, imported targets `stlink::stlink-shared` and
`stlink::stlink-static`):

```cmake
find_package(stlink CONFIG REQUIRED)
target_link_libraries(example PRIVATE stlink::stlink-shared)
```

Both give the include directory of the installed headers (the `stlink` subdirectory of the
include directory, except on Windows) and the libusb headers, which `usb.h` needs.

## Conventions

- **Public API:** the functions documented in the modules above are marked
  with STLINK_API in the headers (since 1.9.1, see @ref api_macros). The
  shared library exports further functions for compatibility with earlier
  releases; they are not part of the API.
- **Names:** the functions of the public API start with `stlink_`. The names
  without this prefix of earlier versions (e.g. init_chipids(), map_file(),
  ugly_log()) are still exported, but deprecated: see @ref api_legacy.
- **Return values:** functions returning `int32_t` return 0 on success and
  -1 (or another non-zero value) on failure, unless documented otherwise.
  The reason of a failure is logged (see @ref api_logging).
- **Error categories:** the return values stay as they are in this version.
  In addition, stlink_last_error() (header `stlink_error.h`) gives the category
  of the last error the library detected on a handle (USB or st-server
  communication, failed target access, timeout, flash error, not supported,
  invalid parameter, file); call stlink_clear_error() before the operation.
  Error codes in the return values themselves are planned for version 2.0.0.
- **Handles:** a stlink_t handle comes from stlink_open_usb(),
  stlink_open_usb_at(), stlink_open_remote(), stlink_open_remote_str() or
  stlink_probe_usb() and is released with stlink_close(). Applications read the target description
  (flash base and size, page size, SRAM, chip id, ...) with the functions of
  @ref api_target_info, e.g. stlink_get_flash_size(), and set the verbosity,
  skipping of trailing erased bytes, the flash size and the flash page size with
  stlink_set_verbose(), stlink_set_skip_erased_tail(), stlink_set_flash_size()
  and stlink_set_flash_pagesize(). New code should
  not access the fields of stlink_t directly: this still works for
  compatibility, but a future major version may make stlink_t opaque. Other
  fields must not be changed.
- **Data buffer:** stlink_read_mem32(), stlink_write_mem32() and
  stlink_write_mem8() transfer their data through stlink_t::q_buf.
  stlink_read_mem() reads into a buffer of the application,
  stlink_write_mem() writes from one; both take any address and length and
  overwrite stlink_t::q_buf as well.
- **Side effects:** the stlink_mwrite_* and stlink_fwrite_* functions start
  the target at the reset vector of the written image when they are done.
- **Threads:** a handle must not be used by more than one thread at a time.
  Different handles can be used in parallel (stlink_probe_usb() does so
  itself). The chip database (stlink_init_chipids()) and the logging configuration
  are process wide: set them up once, before opening devices.
- **Output:** the library does not print to stdout or stderr when the
  application has set a log handler (stlink_log_set_handler()) and a progress
  handler for each device (stlink_set_progress_handler()). Exceptions: libusb
  messages on FreeBSD and the deprecated md5_calculate() and stlink_checksum().
- **Errors on the target:** the USB backend checks whether memory reads and
  writes succeeded on the target (except with an ST-LINK/V1) and repeats an
  access the target answered with WAIT, see stlink_read_mem32().

## Generating this documentation

```sh
cmake -DSTLINK_GENERATE_API_DOCS=ON ..
cmake --build . --target doc-api
```

The HTML pages are written to `doc/api/html` in the build directory.
`-DSTLINK_API_DOCS_INTERNAL=ON` adds the functions that are not part of the
public API ("Internal functions"), for working on the library itself.
