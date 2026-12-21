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


#include <sys/types.h>
#include "semihosting.h"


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

#ifdef UNUSED
/**
  * @brief  Read a 16 bit value in host byte order from the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the value, no alignment needed
  * @param  data Receives the value
  * @retval 0 on success, -1 if @p sl or @p data is NULL or the read fails
  * @note   stlink_read_mem() reads the aligned words that hold the value
  *         (4 bytes, 8 if it crosses a word boundary).
  * @note   A failed read is logged as an error here: stlink_read_mem() logs it at
  *         debug level only.
  */
static int32_t mem_read_u16(stlink_t *sl, uint32_t addr, uint16_t *data) {
    if(sl == NULL || data == NULL) { return (-1); }

    if(stlink_read_mem(sl, addr, (uint8_t *) data, sizeof(*data)) != 0) {
        ELOG("Failed to read %u bytes from %#010x\n", (uint32_t) sizeof(*data), addr);
        return (-1);
    }

    return (0);
}

/**
  * @brief  Read a 32 bit value in host byte order from the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  addr Target address of the value, no alignment needed
  * @param  data Receives the value
  * @retval 0 on success, -1 if @p sl or @p data is NULL or the read fails
  * @note   stlink_read_mem() reads the aligned words that hold the value
  *         (4 bytes, 8 if @p addr is not word aligned).
  * @note   A failed read is logged as an error here: stlink_read_mem() logs it at
  *         debug level only.
  */
static int32_t mem_read_u32(stlink_t *sl, uint32_t addr, uint32_t *data) {
    if(sl == NULL || data == NULL) { return (-1); }

    if(stlink_read_mem(sl, addr, (uint8_t *) data, sizeof(*data)) != 0) {
        ELOG("Failed to read %u bytes from %#010x\n", (uint32_t) sizeof(*data), addr);
        return (-1);
    }

    return (0);
}
#endif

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

int32_t do_semihosting (stlink_t *sl, uint32_t r0, uint32_t r1, uint32_t *ret) {

    if(sl == NULL || ret == NULL) { return (-1); }

    DLOG("Do semihosting R0=0x%08x R1=0x%08x\n", r0, r1);

    switch (r0) {
    case SEMIHOST_SYS_OPEN: {
        uint32_t args[3];
        uint32_t name_address;
        uint32_t mode;
        uint32_t name_len;
        char     *name;

        if(mem_read(sl, r1, args, sizeof(args)) != 0) {
            DLOG("Semihosting SYS_OPEN error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        name_address = args[0];
        mode         = args[1];
        name_len     = args[2];

        if(mode > 12) {
            /* Invalid mode */
            DLOG("Semihosting SYS_OPEN error: invalid mode %d\n", mode);
            *ret = -1;
            return (-1);
        }

        /* Add the trailing zero that is not counted in the length argument (see
         * ARM semihosting specification)
         */
        name_len += 1;

        if(name_len > MAX_BUFFER_SIZE) {
            DLOG("Semihosting SYS_OPEN error: name buffer size is too big %d\n", name_len);
            *ret = -1;
            return (-1);
        }

        name = malloc(name_len);

        if(name == NULL) {
            DLOG("Semihosting SYS_OPEN error: cannot allocate name buffer\n");
            *ret = -1;
            return (-1);
        }

        if(mem_read(sl, name_address, name, name_len) != 0) {
            free(name);
            *ret = -1;
            DLOG("Semihosting SYS_OPEN error: cannot read name from target memory\n");
            return (-1);
        }

        DLOG("Semihosting: open('%s', (SH open mode)%d, 0644)\n", name, mode);

        if (name_len == 4 && strncmp(":tt", name, 3) == 0) {
            if (mode <= 3) {
                *ret = STDIN_FILENO;
            } else if (mode >= 4 && mode <= 7) {
                *ret = STDOUT_FILENO;
            } else if (mode >= 8 && mode <= 11) {
                *ret = STDERR_FILENO;
            } else {
                DLOG("Semihosting SYS_OPEN error: invalid mode %d for :tt\n", mode);
                *ret = -1;
                saved_errno = EINVAL;
            }

            DLOG("Semihosting: return %d\n", *ret);
            free(name);
            break;
        }

        *ret = (uint32_t) open(name, open_mode_flags[mode], 0644);
        saved_errno = errno;

        DLOG("Semihosting: return %d\n", *ret);

        free(name);
        break;
    }
    case SEMIHOST_SYS_CLOSE: {
        uint32_t args[1];
        int32_t fd;

        if(mem_read(sl, r1, args, sizeof(args)) != 0) {
            DLOG("Semihosting SYS_CLOSE error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd = (int32_t) args[0];

        DLOG("Semihosting: close(%d)\n", fd);

        *ret = (uint32_t) close(fd);
        saved_errno = errno;

        DLOG("Semihosting: return %d\n", *ret);
        break;
    }
    case SEMIHOST_SYS_WRITE: {
        uint32_t args[3];
        uint32_t buffer_address;
        int32_t fd;
        uint32_t buffer_len;
        void    *buffer;

        if(mem_read(sl, r1, args, sizeof(args)) != 0) {
            DLOG("Semihosting SYS_WRITE error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd             = (int32_t) args[0];
        buffer_address = args[1];
        buffer_len     = args[2];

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

        if(mem_read(sl, r1, args, sizeof(args)) != 0) {
            DLOG("Semihosting SYS_READ error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd             = (int32_t) args[0];
        buffer_address = args[1];
        buffer_len     = args[2];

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

        read_result = read(fd, buffer, buffer_len);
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
        uint32_t name_address;
        uint32_t name_len;
        char     *name;

        if(mem_read(sl, r1, args, sizeof(args)) != 0) {
            DLOG("Semihosting SYS_REMOVE error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        name_address = args[0];
        name_len     = args[1];

        /* Add the trailing zero that is not counted in the length argument (see
         * ARM semihosting specification)
         */
        name_len += 1;

        if(name_len > MAX_BUFFER_SIZE) {
            DLOG("Semihosting SYS_REMOVE error: name buffer size is too big %d\n",
                 name_len);
            *ret = -1;
            return (-1);
        }

        name = malloc(name_len);

        if(name == NULL) {
            DLOG("Semihosting SYS_REMOVE error: cannot allocate name buffer\n");
            *ret = -1;
            return (-1);
        }

        if(mem_read(sl, name_address, name, name_len) != 0) {
            free(name);
            *ret = -1;
            DLOG("Semihosting SYS_REMOVE error: cannot read name from target memory\n");
            return (-1);
        }

        DLOG("Semihosting: unlink('%s')\n", name);
        *ret = (uint32_t) unlink(name);
        saved_errno = errno;
        DLOG("Semihosting: return %d\n", *ret);
        free(name);
        break;
    }
    case SEMIHOST_SYS_SEEK: {
        uint32_t args[2];
        int32_t fd;
        off_t offset;

        if(mem_read(sl, r1, args, sizeof(args)) != 0) {
            DLOG("Semihosting SYS_SEEK error: cannot read args from target memory\n");
            *ret = -1;
            return (-1);
        }

        fd = (int32_t) args[0];
        offset = (off_t) args[1];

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
        uint8_t c = getchar();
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
