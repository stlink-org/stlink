/**
  ******************************************************************************
  * @file             semihosting.c
  * @brief            Tool: st-util
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @author           Fabien-Chouteau (Fabien-Chouteau)
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include <stdbool.h>
#include <sys/types.h>
#include "semihosting.h"

#if !defined(_WIN32)
#include "gdb-remote.h"

#define STDIN_POLL_MS 100 // check for a stop even if the signal arrived just before poll()

/**
  * @brief  Read standard input, checking for a stop while waiting for data.
  * @param  buffer Receives the input bytes
  * @param  len    Maximum number of bytes to read
  * @retval Number of bytes read, 0 at EOF or for an empty request, -1 on error (EINTR on stop)
  * @note   Use read() for both SYS_READC and SYS_READ. poll() cannot see bytes buffered by getchar().
  */
static ssize_t read_stdin(void *buffer, size_t len) {
    struct pollfd input = { .fd = STDIN_FILENO, .events = POLLIN };
    int32_t ready = 0;

    if(len == 0) { return (0); }

    /* Do not wait for readiness on nonblocking stdin. Let read() return EAGAIN. */
    const int flags = fcntl(STDIN_FILENO, F_GETFL);
    if(flags == -1) { return (-1); }

    while (!gdb_stop_signal) {
        if(ready > 0 || (flags & O_NONBLOCK) != 0) { return (read(STDIN_FILENO, buffer, len)); }
        ready = poll(&input, 1, STDIN_POLL_MS);
        if(ready < 0 && errno != EINTR) { return (-1); }
    }

    errno = EINTR;
    return (-1);
}
#endif


/**
  * @brief  Read one byte from the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the byte, no alignment needed
  * @param  data Receives the byte
  * @retval 0 on success, -1 if @p sl or @p data is NULL or the read fails
  * @note   stlink_read_mem() reads the aligned word that holds the byte.
  * @note   A failed read is logged as an error here: stlink_read_mem() logs it at
  *         debug level only.
  */
static int32_t mem_read_u8(stlink_t *sl, uint32_t addr, uint8_t *data) {
    if(sl == NULL || data == NULL) { return (-1); }

    if(stlink_read_mem(sl, addr, data, sizeof(*data)) != 0) {
        ELOG("Failed to read 1 byte from %#010x\n", addr);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Read a buffer from the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the first byte, no alignment needed
  * @param  data Receives @p len bytes
  * @param  len  Number of bytes
  * @retval 0 on success, -1 if @p sl or @p data is NULL or the read fails
  * @note   stlink_read_mem() reads the aligned words that hold the buffer, in
  *         blocks of at most 1 KiB; @p len 0 does not access the target.
  * @note   @p len has the width of the length of stlink_read_mem(): the callers
  *         pass up to MAX_BUFFER_SIZE bytes (more than 64 KiB), which a 16 bit
  *         length truncated, so the rest of the buffer was not read.
  * @note   A failed read is logged as an error here: stlink_read_mem() logs it at
  *         debug level only.
  */
static int32_t mem_read(stlink_t *sl, uint32_t addr, void *data, uint32_t len) {
    if(sl == NULL || data == NULL) { return (-1); }

    if(stlink_read_mem(sl, addr, (uint8_t *) data, len) != 0) {
        ELOG("Failed to read %u bytes from %#010x\n", len, addr);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Write a buffer to the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the first byte, no alignment needed
  * @param  data The @p len bytes to write
  * @param  len  Number of bytes
  * @retval 0 on success, -1 if @p sl or @p data is NULL or the write fails
  * @note   stlink_write_mem() writes only the bytes of the buffer (whole words with
  *         32 bit accesses, up to 3 bytes at the start and at the end with 8 bit
  *         accesses), in blocks of at most 1 KiB, and stops at the first failed
  *         transfer; @p len 0 does not access the target.
  * @note   A failed write is logged as an error here: stlink_write_mem() logs it
  *         at debug level only.
  */
static int32_t mem_write(stlink_t *sl, uint32_t addr, const void *data, uint32_t len) {
    if(sl == NULL || data == NULL) { return (-1); }

    if(stlink_write_mem(sl, addr, (const uint8_t *) data, len) != 0) {
        ELOG("Failed to write %u bytes to %#010x\n", len, addr);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Private Helper Function
  *         Read the arguments of a semihosting call from the target memory.
  * @param  sl    Pointer to the stlink context
  * @param  addr  Target address of the first argument (R1 of the call)
  * @param  args  Receives the arguments
  * @param  count Number of arguments
  * @retval 0 on success, -1 if the read fails (see mem_read())
  * @note   The arguments are little endian 32 bit words in the target memory, whatever the byte
  *         order of the host is.
  */
static int32_t read_args(stlink_t *sl, uint32_t addr, uint32_t *args, uint32_t count) {
    if(mem_read(sl, addr, args, count * sizeof(*args)) != 0) { return (-1); }

    for(uint32_t i = 0; i < count; i++) { args[i] = stlink_buf_read_u32((uint8_t *) &args[i], 0); }

    return (0);
}

/* For the SYS_WRITE0 call, we don't know the size of the null-terminated buffer
 * in the target memory. Instead of reading one byte at a time, we read by
 * chunks of WRITE0_BUFFER_SIZE bytes.
 */
#define WRITE0_BUFFER_SIZE 64

/* Define a maximum size for buffers transmitted by semihosting (the name of
 * SYS_OPEN and SYS_REMOVE, the data of SYS_WRITE and SYS_READ). There is no
 * limit in the ARM specification but this is a safety net: the target decides
 * the size of the buffer allocated on the host.
 * mem_read() and mem_write() transfer the buffer with stlink_read_mem() and
 * stlink_write_mem(), which split any length into blocks of their own, so the
 * limit no longer depends on stlink_t::q_buf. It used to: mem_write() copied
 * the buffer into q_buf behind the alignment offset of the target address (up
 * to 3 bytes), hence the 4 bytes less than Q_BUF_LEN. The value is kept, so
 * that the accepted sizes do not change.
 */
#define MAX_BUFFER_SIZE (Q_BUF_LEN - 4)

/**
  * @brief  Private Helper Function
  *         Read the file name of SYS_OPEN or SYS_REMOVE from the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  call Name of the semihosting call, for the log
  * @param  addr Target address of the name
  * @param  len  Length of the name as given by the target, without the trailing zero (see ARM
  *              semihosting specification)
  * @retval The name, allocated with malloc(); NULL if it is longer than MAX_BUFFER_SIZE with
  *         the trailing zero, cannot be allocated or cannot be read (logged at debug level)
  * @note   The byte behind the name is set to zero whatever the target memory holds there, so
  *         that the name is a string; a length of 0xffffffff is rejected as too long.
  */
static char *read_name(stlink_t *sl, const char *call, uint32_t addr, uint32_t len) {
    char *name;

    if(len >= MAX_BUFFER_SIZE) {
        DLOG("Semihosting %s error: name buffer size is too big %d\n", call, len + 1);
        return (NULL);
    }

    name = malloc(len + 1);

    if(name == NULL) {
        DLOG("Semihosting %s error: cannot allocate name buffer\n", call);
    } else if(mem_read(sl, addr, name, len + 1) != 0) {
        DLOG("Semihosting %s error: cannot read name from target memory\n", call);
        free(name);
        name = NULL;
    } else {
        name[len] = '\0';
    }

    return (name);
}

/* Flags for Open syscall */

#ifndef O_BINARY
#define O_BINARY 0
#endif

static int32_t open_mode_flags[12] = {
    O_RDONLY,
    O_RDONLY | O_BINARY,
    O_RDWR,
    O_RDWR   | O_BINARY,
    O_WRONLY | O_CREAT | O_TRUNC,
    O_WRONLY | O_CREAT | O_TRUNC  | O_BINARY,
    O_RDWR   | O_CREAT | O_TRUNC,
    O_RDWR   | O_CREAT | O_TRUNC  | O_BINARY,
    O_WRONLY | O_CREAT | O_APPEND,
    O_WRONLY | O_CREAT | O_APPEND | O_BINARY,
    O_RDWR   | O_CREAT | O_APPEND,
    O_RDWR   | O_CREAT | O_APPEND | O_BINARY
};

static int32_t saved_errno = 0;

/* --- Host files the target may access --- */

// file descriptors opened by SYS_OPEN; a file with a descriptor from HANDLE_MAX on is not opened
#define HANDLE_MAX 256
static bool handle_open[HANDLE_MAX];

/**
  * @brief  Private Helper Function
  *         Tell whether a file name of the target stays inside the working
  *         directory of st-util.
  * @param  name File name
  * @retval false for an absolute name (also with a drive letter) and for a name
  *         with a component "..", true otherwise
  * @note   The rules are the same on every host, so '\\' separates components as
  *         well. Symbolic links are followed: the target cannot create any.
  */
static bool is_local_name(const char *name) {
    if(name[0] == '/' || name[0] == '\\' || (name[0] != '\0' && name[1] == ':')) { return (false); }

    while(*name != '\0') {
        size_t len = strcspn(name, "/\\");

        if(len == 2 && name[0] == '.' && name[1] == '.') { return (false); }

        name += len;
        name += (*name != '\0') ? 1 : 0;
    }

    return (true);
}

/**
  * @brief  Private Helper Function
  *         Tell whether a handle is one of the console streams of ":tt".
  * @param  fd Handle passed by the target
  * @retval true for stdin, stdout and stderr
  */
static bool is_console(int32_t fd) {
    return (fd == STDIN_FILENO || fd == STDOUT_FILENO || fd == STDERR_FILENO);
}

/**
  * @brief  Private Helper Function
  *         Tell whether the target may use a handle.
  * @param  fd Handle passed by the target
  * @retval true for the console streams and the files opened by SYS_OPEN; false
  *         otherwise, saved_errno is set to EBADF then
  * @note   The other descriptors of st-util belong to the GDB connection and the
  *         USB device.
  */
static bool is_handle(int32_t fd) {
    if(is_console(fd) || (fd >= 0 && fd < HANDLE_MAX && handle_open[fd])) { return (true); }

    DLOG("Semihosting: handle %d is not open\n", fd);
    saved_errno = EBADF;
    return (false);
}

/**
  * @brief  Execute a semihosting call of the target on the host.
  * @param  sl  Pointer to the stlink context
  * @param  r0  Number of the call (SEMIHOST_SYS_...)
  * @param  r1  Argument of the call: a value or the target address of the arguments
  * @param  ret Receives the result for R0 of the target
  * @retval 0 if the call was executed, also if it failed on the host (@p ret, SYS_ERRNO)
  * @retval -1 for a call that is not supported, invalid arguments and a failed access
  *         to the target memory
  * @note   The target reaches the console and the files in the working directory of
  *         st-util only: SYS_OPEN and SYS_REMOVE refuse other names (EACCES, logged as
  *         a warning), the calls with a handle refuse a handle that SYS_OPEN did not
  *         return (EBADF). SYS_CLOSE of a console stream succeeds without closing it.
  */
int32_t do_semihosting (stlink_t *sl, uint32_t r0, uint32_t r1, uint32_t *ret) {

    if(sl == NULL || ret == NULL) { return (-1); }

    DLOG("Do semihosting R0=0x%08x R1=0x%08x\n", r0, r1);

    switch (r0) {
    case SEMIHOST_SYS_OPEN: {
        uint32_t args[3];
        uint32_t mode;
        uint32_t name_len;
        char     *name;

        if(read_args(sl, r1, args, STLINK_ARRAY_SIZE(args)) != 0) {
            DLOG("Semihosting SYS_OPEN error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        mode     = args[1];
        name_len = args[2];

        if(mode >= STLINK_ARRAY_SIZE(open_mode_flags)) {
            /* Invalid mode */
            DLOG("Semihosting SYS_OPEN error: invalid mode %d\n", mode);
            *ret = -1;
            return (-1);
        }

        name = read_name(sl, "SYS_OPEN", args[0], name_len);

        if(name == NULL) {
            *ret = -1;
            return (-1);
        }

        DLOG("Semihosting: open('%s', (SH open mode)%d, 0644)\n", name, mode);

        if (name_len == 3 && strncmp(":tt", name, 3) == 0) {
            if (mode <= 3) {
                *ret = STDIN_FILENO;
            } else if (mode <= 7) {
                *ret = STDOUT_FILENO;
            } else { // 8 to 11, other modes are rejected above
                *ret = STDERR_FILENO;
            }

            DLOG("Semihosting: return %d\n", *ret);
            free(name);
            break;
        }

        if(!is_local_name(name)) {
            WLOG("Semihosting: open of '%s' refused, only files below the working directory are allowed\n", name);
            saved_errno = EACCES;
            *ret = -1;
            free(name);
            break;
        }

        int32_t fd = open(name, open_mode_flags[mode], 0644);
        saved_errno = errno;

        if(fd >= HANDLE_MAX) {
            close(fd);
            fd = -1;
            saved_errno = EMFILE;
        } else if(fd >= 0) {
            handle_open[fd] = true;
        }

        *ret = (uint32_t) fd;
        DLOG("Semihosting: return %d\n", *ret);

        free(name);
        break;
    }
    case SEMIHOST_SYS_CLOSE: {
        uint32_t args[1];
        int32_t fd;

        if(read_args(sl, r1, args, STLINK_ARRAY_SIZE(args)) != 0) {
            DLOG("Semihosting SYS_CLOSE error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd = (int32_t) args[0];

        DLOG("Semihosting: close(%d)\n", fd);

        if(is_console(fd)) {
            *ret = 0;
        } else if(is_handle(fd)) {
            handle_open[fd] = false;
            *ret = (uint32_t) close(fd);
            saved_errno = errno;
        } else {
            *ret = -1;
        }

        DLOG("Semihosting: return %d\n", *ret);
        break;
    }
    case SEMIHOST_SYS_WRITE: {
        uint32_t args[3];
        uint32_t buffer_address;
        int32_t fd;
        uint32_t buffer_len;
        void    *buffer;

        if(read_args(sl, r1, args, STLINK_ARRAY_SIZE(args)) != 0) {
            DLOG("Semihosting SYS_WRITE error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd             = (int32_t) args[0];
        buffer_address = args[1];
        buffer_len     = args[2];

        if(!is_handle(fd)) {
            *ret = buffer_len; // nothing written
            break;
        }

        if(buffer_len > MAX_BUFFER_SIZE) {
            DLOG("Semihosting SYS_WRITE error: buffer size is too big %d\n",
                 buffer_len);
            *ret = buffer_len;
            return (-1);
        }

        buffer = malloc(buffer_len);

        if(buffer == NULL) {
            DLOG("Semihosting SYS_WRITE error: cannot allocate buffer\n");
            *ret = buffer_len;
            return (-1);
        }

        if(mem_read(sl, buffer_address, buffer, buffer_len) != 0) {
            DLOG("Semihosting SYS_WRITE error: cannot read buffer from target memory\n");
            free(buffer);
            *ret = buffer_len;
            return (-1);
        }

        DLOG("Semihosting: write(%d, target_addr:0x%08x, %u)\n", fd, buffer_address, buffer_len);

        *ret = (uint32_t) write(fd, buffer, buffer_len);
        saved_errno = errno;

        if(*ret == (uint32_t)-1) {
            *ret = buffer_len;
        } else {
            *ret -= buffer_len;
        }

        DLOG("Semihosting: return %d\n", *ret);
        free(buffer);
        break;
    }
    case SEMIHOST_SYS_READ: {
        uint32_t args[3];
        uint32_t buffer_address;
        int32_t fd;
        uint32_t buffer_len;
        void    *buffer;
        ssize_t read_result;

        if(read_args(sl, r1, args, STLINK_ARRAY_SIZE(args)) != 0) {
            DLOG("Semihosting SYS_READ error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd             = (int32_t) args[0];
        buffer_address = args[1];
        buffer_len     = args[2];

        if(!is_handle(fd)) {
            *ret = buffer_len; // nothing read
            break;
        }

        if(buffer_len > MAX_BUFFER_SIZE) {
            DLOG("Semihosting SYS_READ error: buffer size is too big %d\n", buffer_len);
            *ret = buffer_len;
            return (-1);
        }

        buffer = malloc(buffer_len);

        if(buffer == NULL) {
            DLOG("Semihosting SYS_READ error: cannot allocatebuffer\n");
            *ret = buffer_len;
            return (-1);
        }

        DLOG("Semihosting: read(%d, target_addr:0x%08x, %u)\n", fd, buffer_address,
             buffer_len);

#if defined(_WIN32)
        read_result = read(fd, buffer, buffer_len);
#else
        read_result = fd == STDIN_FILENO ? read_stdin(buffer, buffer_len) : read(fd, buffer, buffer_len);
#endif
        saved_errno = errno;

        if(read_result == -1) {
            *ret = buffer_len;
        } else {
            if(mem_write(sl, buffer_address, buffer, (uint32_t) read_result) != 0) { // read_result <= buffer_len
                DLOG("Semihosting SYS_READ error: cannot write buffer to target memory\n");
                free(buffer);
                *ret = buffer_len;
                return (-1);
            } else {
                *ret = buffer_len - (uint32_t) read_result;
            }
        }

        DLOG("Semihosting: return %d\n", *ret);
        free(buffer);
        break;
    }
    case SEMIHOST_SYS_ERRNO: {
        *ret = (uint32_t) saved_errno;
        DLOG("Semihosting: Errno return %d\n", *ret);
        break;
    }
    case SEMIHOST_SYS_REMOVE: {
        uint32_t args[2];
        char     *name;

        if(read_args(sl, r1, args, STLINK_ARRAY_SIZE(args)) != 0) {
            DLOG("Semihosting SYS_REMOVE error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        name = read_name(sl, "SYS_REMOVE", args[0], args[1]);

        if(name == NULL) {
            *ret = -1;
            return (-1);
        }

        DLOG("Semihosting: unlink('%s')\n", name);

        if(is_local_name(name)) {
            *ret = (uint32_t) unlink(name);
            saved_errno = errno;
        } else {
            WLOG("Semihosting: remove of '%s' refused, only files below the working directory are allowed\n", name);
            *ret = -1;
            saved_errno = EACCES;
        }

        DLOG("Semihosting: return %d\n", *ret);
        free(name);
        break;
    }
    case SEMIHOST_SYS_SEEK: {
        uint32_t args[2];
        int32_t fd;
        off_t offset;

        if(read_args(sl, r1, args, STLINK_ARRAY_SIZE(args)) != 0) {
            DLOG("Semihosting SYS_SEEK error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd = (int32_t) args[0];
        offset = (off_t) args[1];

        if(!is_handle(fd)) {
            *ret = -1;
            break;
        }

        DLOG("Semihosting: lseek(%d, %d, SEEK_SET)\n", fd, (int32_t) offset);
        *ret = (uint32_t) lseek(fd, offset, SEEK_SET);
        saved_errno = errno;

        if(*ret != (uint32_t)-1) { *ret = 0; /* Success */ }

        DLOG("Semihosting: return %d\n", *ret);
        break;
    }
    case SEMIHOST_SYS_WRITEC: {
        uint8_t c;

        if(mem_read_u8(sl, r1, &c) == 0) {
            fprintf(stderr, "%c", c);
        } else {
            DLOG("Semihosting WRITEC: cannot read target memory at 0x%08x\n", r1);
        }

        break;
    }
    case SEMIHOST_SYS_READC: {
#if defined(_WIN32)
        uint8_t c = getchar();
#else
        uint8_t c;
        ssize_t result = read_stdin(&c, 1);
        if(result < 0) { saved_errno = errno; }
        if(result != 1) { c = (uint8_t) EOF; }
#endif
        *ret = c;
        break;
    }
    case SEMIHOST_SYS_WRITE0: {
        uint8_t buf[WRITE0_BUFFER_SIZE];

        while (true) {
            if(mem_read(sl, r1, buf, WRITE0_BUFFER_SIZE) != 0) {
                DLOG("Semihosting WRITE0: cannot read target memory at 0x%08x\n", r1);
                return (-1);
            }

            for(int32_t i = 0; i < WRITE0_BUFFER_SIZE; i++) {
                if(buf[i] == 0) { return (0); }

                fprintf(stderr, "%c", buf[i]);
            }

            r1 += WRITE0_BUFFER_SIZE;
        }

        break;
    }
    default:
        fprintf(stderr, "semihosting: unsupported call %#x\n", r0);
        return (-1);
    }
    return (0);
}
