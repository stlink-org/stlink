/**
  ******************************************************************************
  * @file             file_io.c
  * @brief            Read target memory into files, write files and buffers into SRAM
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


/* === Private Includes === */

#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <stlink.h>

#include "common_flash.h"
#include "logging.h"
#include "map_file.h"
#include "progress.h"
#include "read_write.h"
#include "stlink_error_internal.h"


/* === Private Defines === */


/* === Private Structures === */

struct stlink_fread_worker_arg {
    int32_t fd;
};

struct stlink_fread_ihex_worker_arg {
    FILE *file;
    uint32_t addr;
    uint32_t lba;
    uint8_t buf[16];
    uint8_t buf_pos;
};

typedef bool (*save_block_fn)(void *arg, uint8_t *block, ssize_t len);


/* === Variables === */


/* === Functions === */

// largest block that stlink_read() reads and passes to its callback (as stlink_read_mem() reads it)
#define STLINK_READ_BLOCK_SIZE 0x1800U

/**
  * @brief  Private Helper Function
  *         Read a memory range of the target and pass it block by block to a
  *         callback.
  * @param  sl     Pointer to the stlink context
  * @param  addr   First address to read
  * @param  size   Number of bytes to read; 0 reads from addr to the end of the flash
  *                if addr is in the flash
  * @param  fn     Callback that receives each block
  * @param  fn_arg Argument passed to fn
  * @retval 0 on success, -1 if the range is invalid, a read fails or fn fails
  * @note   A range that starts in the flash is limited to the end of the flash,
  *         and size 0 reads up to there. Any other range (SRAM, system memory,
  *         OTP) is read with exactly size bytes; size 0 is an error there, as such
  *         a range has no defined end, and so is a range beyond the 32 bit address
  *         space.
  * @note   The blocks are read with stlink_read_mem(), which accepts any
  *         address and length and reads only the words that hold the range.
  *         Before, the length was rounded up to a multiple of 4 and read from
  *         the address of the block as given, which stlink_read_mem32()
  *         requires to be word aligned; from an unaligned address this read up
  *         to 3 bytes beyond the word that holds the last byte of the range.
  * @note   A block holds one flash page, at most STLINK_READ_BLOCK_SIZE bytes.
  *         Without a page size (stlink_t::flash_pgsz 0, e.g. a target with an
  *         unknown flash type) STLINK_READ_BLOCK_SIZE is used: a block of 0
  *         bytes never ended the loop.
  * @note   An invalid range is recorded as STLINK_ERR_PARAM, a failed callback
  *         as STLINK_ERR_FILE: the callbacks (stlink_fread_worker(),
  *         stlink_fread_ihex_worker()) write the output file (see
  *         stlink_last_error()).
  */
static int32_t stlink_read(stlink_t *sl, stm32_addr_t addr, uint32_t size, save_block_fn fn, void *fn_arg) {

    int32_t error = -1;
    uint64_t flash_end = (uint64_t) sl->flash_base + sl->flash_size;
    uint8_t block[STLINK_READ_BLOCK_SIZE];

    if(addr >= sl->flash_base && addr < flash_end) {
        // limit a range in the flash to the end of the flash
        if(size == 0 || (uint64_t) addr + size > flash_end) {
            size = (uint32_t) (flash_end - addr);
        }
    } else if(size == 0) {
        ELOG("No size given to read from %#010x outside the flash\n", addr);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    } else if((uint64_t) addr + size > ((uint64_t) UINT32_MAX + 1)) {
        ELOG("Read of %u bytes from %#010x exceeds the 32 bit address space\n", size, addr);
        stlink_set_error(sl, STLINK_ERR_PARAM);
        return (-1);
    }

    uint32_t cmp_size = (sl->flash_pgsz == 0 || sl->flash_pgsz > STLINK_READ_BLOCK_SIZE) ?
                        STLINK_READ_BLOCK_SIZE : sl->flash_pgsz;

    for(uint32_t off = 0; off < size; off += cmp_size) {
        // adjust last page size
        if(cmp_size > size - off) {
            cmp_size = size - off;
        }

        if(stlink_read_mem(sl, addr + off, block, cmp_size)) {
            ELOG("Failed to read %u bytes from %#010x\n", cmp_size, addr + off);
            goto on_error;
        }

        if(!fn(fn_arg, block, cmp_size)) {
            stlink_set_error(sl, STLINK_ERR_FILE);
            goto on_error;
        }
    }

    error = 0; // success

on_error:
    return (error);
}

/**
  * @brief  Private Helper Function
  *         Prepare the Intel HEX output of stlink_fread().
  * @param  the_arg State of the output, initialised here
  * @param  fd      File descriptor of the output file, converted to a stream
  * @param  addr    Address of the first byte
  * @retval true on success, false if fdopen() failed; @p fd is not closed then
  */
static bool stlink_fread_ihex_init(struct stlink_fread_ihex_worker_arg *the_arg,
                                   int32_t fd, stm32_addr_t addr) {
    the_arg->file = fdopen(fd, "w");
    the_arg->addr = addr;
    the_arg->lba = 0;
    the_arg->buf_pos = 0;

    return (the_arg->file != NULL);
}

/**
  * @brief  Private Helper Function
  *         Write an Extended Linear Address record (type 04) with the upper
  *         16 bits of the current address.
  * @param  the_arg State of the output
  * @retval true on success, false if the record could not be written
  * @note   Called by stlink_fread_ihex_writeline() when the upper 16 bits of
  *         the address change; stores them as the new segment (the_arg->lba).
  */
static bool stlink_fread_ihex_newsegment(struct stlink_fread_ihex_worker_arg *the_arg) {
    uint32_t addr = the_arg->addr;
    uint8_t sum = 2 + 4 + (uint8_t) ((addr & 0xFF000000) >> 24) +
                  (uint8_t) ((addr & 0x00FF0000) >> 16);

    if(17 != fprintf(the_arg->file, ":02000004%04X%02X\r\n",
                      (addr & 0xFFFF0000) >> 16, (uint8_t) (0x100 - sum))) {
        return (false);
    }

    the_arg->lba = (addr & 0xFFFF0000);
    return (true);
}

/**
  * @brief  Private Helper Function
  *         Write the buffered bytes as one data record (type 00).
  * @param  the_arg State of the output
  * @retval true on success or if no bytes are buffered, false if a record
  *         could not be written
  * @note   Called by stlink_fread_ihex_worker() and
  *         stlink_fread_ihex_finalize(). An Extended Linear Address record is
  *         written first if the segment changed. On success the address is
  *         advanced by the number of bytes and the buffer is emptied.
  */
static bool stlink_fread_ihex_writeline(struct stlink_fread_ihex_worker_arg *the_arg) {
    uint8_t count = the_arg->buf_pos;

    if(count == 0) {
        return (true);
    }

    uint32_t addr = the_arg->addr;

    if(the_arg->lba != (addr & 0xFFFF0000)) { // segment changed
        if(!stlink_fread_ihex_newsegment(the_arg)) {
            return (false);
        }
    }

    uint8_t sum = count + (uint8_t) ((addr & 0x0000FF00) >> 8) +
                  (uint8_t) (addr & 0x000000FF);

    if(9 != fprintf(the_arg->file, ":%02X%04X00", count, (addr & 0x0000FFFF))) {
        return (false);
    }

    for(uint8_t i = 0; i < count; ++i) {
        uint8_t b = the_arg->buf[i];
        sum += b;

        if(2 != fprintf(the_arg->file, "%02X", b)) {
            return (false);
        }
    }

    if(4 != fprintf(the_arg->file, "%02X\r\n", (uint8_t) (0x100 - sum))) {
        return (false);
    }

    the_arg->addr += count;
    the_arg->buf_pos = 0;

    return (true);
}

/**
  * @brief  Private Helper Function
  *         Collect a block read by stlink_read() in lines of the Intel HEX
  *         output.
  * @param  arg   Pointer to a struct stlink_fread_ihex_worker_arg
  * @param  block Data to write
  * @param  len   Number of bytes in @p block
  * @retval true on success, false if a full line could not be written
  * @note   A line holds 16 bytes (the size of the buffer). A full line is only
  *         written when the next byte arrives, so the last line stays buffered
  *         for stlink_fread_ihex_finalize().
  */
static bool stlink_fread_ihex_worker(void *arg, uint8_t *block, ssize_t len) {
    struct stlink_fread_ihex_worker_arg *the_arg =
        (struct stlink_fread_ihex_worker_arg *)arg;

    for(ssize_t i = 0; i < len; ++i) {
        if(the_arg->buf_pos == sizeof(the_arg->buf)) { // line is full
            if(!stlink_fread_ihex_writeline(the_arg)) {
                return (false);
            }
        }

        the_arg->buf[the_arg->buf_pos++] = block[i];
    }

    return (true);
}

/**
  * @brief  Private Helper Function
  *         Complete the Intel HEX output: write the buffered bytes and the End
  *         Of File record (type 01), then close the stream.
  * @param  the_arg State of the output
  * @retval true on success, false if a record could not be written or
  *         fclose() failed
  * @note   No Start Linear Address record is written (see the FIXME in the
  *         code). The stream is closed in any case: after a failed write the
  *         function returned before fclose(), and the stream and its file
  *         descriptor were leaked.
  */
static bool stlink_fread_ihex_finalize(struct stlink_fread_ihex_worker_arg *the_arg) {
    // FIXME: do we need the Start Linear Address?

    bool written = stlink_fread_ihex_writeline(the_arg) &&
                   (13 == fprintf(the_arg->file, ":00000001FF\r\n")); // EoF
    bool closed = (0 == fclose(the_arg->file));

    return (written && closed);
}

/**
  * @brief  Private Helper Function
  *         Write a block read by stlink_read() to a raw binary file.
  * @param  arg   Pointer to a struct stlink_fread_worker_arg with the file descriptor
  * @param  block Data to write
  * @param  len   Number of bytes to write
  * @retval true on success, false if not all bytes could be written
  */
static bool stlink_fread_worker(void *arg, uint8_t *block, ssize_t len) {
    struct stlink_fread_worker_arg *the_arg = (struct stlink_fread_worker_arg *)arg;

    if(write(the_arg->fd, block, len) != len) {
        ELOG("write() != len\n");
        return (false);
    } else {
        return (true);
    }
}

/**
  * @brief  Write a buffer into SRAM, verify it and start it.
  * @param  sl     Pointer to the stlink context
  * @param  data   Data to write
  * @param  length Number of bytes
  * @param  addr   Destination address in SRAM, word aligned
  * @retval 0 on success, -1 if the range is not inside the SRAM, @p addr is
  *         unaligned, a write to the target failed or the SRAM does not read
  *         back as written (check_file(), as in stlink_fwrite_sram())
  * @note   The results of stlink_write_mem32() and stlink_write_mem8() were
  *         ignored, so a broken transfer was reported as success. The function
  *         now stops at the first failed block, and the core is not started
  *         then.
  * @note   A range outside the SRAM or an unaligned @p addr is recorded as
  *         STLINK_ERR_PARAM (see stlink_last_error()).
  */
int32_t stlink_mwrite_sram(stlink_t *sl, uint8_t *data, uint32_t length, stm32_addr_t addr) {
    // write the file in sram at addr

    int32_t error = -1;
    uint32_t off;
    uint32_t len;
    mapped_file_t mf = {data, length}; // the buffer, for check_file()

    // check addr range is inside the sram
    if(addr < sl->sram_base) {
        ELOG("addr too low\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    } else if((addr + length) < addr) {
        ELOG("addr overruns\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    } else if((addr + length) > (sl->sram_base + sl->sram_size)) {
        ELOG("addr too high\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    } else if(addr & 3) {
        ELOG("unaligned addr\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    }

    len = length;

    if(len & 3) {
        len -= len & 3;
    }

    // do the copy by 1kB blocks
    for(off = 0; off < len; off += 1024) {
        uint32_t size = 1024;

        if((off + size) > len) {
            size = len - off; // len and off are multiples of 4, so is size
        }

        memcpy(sl->q_buf, data + off, size);

        if(stlink_write_mem32(sl, addr + off, (uint16_t) size)) {
            ELOG("Failed to write SRAM at %#010x\n", addr + off);
            goto on_error;
        }
    }

    if(length > len) {
        memcpy(sl->q_buf, data + len, length - len);
        if(stlink_write_mem8(sl, addr + len, (uint16_t) (length - len))) {
            ELOG("Failed to write SRAM at %#010x\n", addr + len);
            goto on_error;
        }
    }

    // check the data has been written
    if(check_file(sl, &mf, addr) == -1) {
        ELOG("check_file() == -1\n");
        goto on_error;
    }

    error = 0; // success
    stlink_fwrite_finalize(sl, addr);

on_error:
    return (error);
}

/**
  * @brief  Write a binary file into SRAM, verify it and start it.
  * @param  sl   Pointer to the stlink context
  * @param  path Binary file to write
  * @param  addr Destination address in SRAM, word aligned
  * @retval 0 on success, -1 on error (range, mapping, transfer, verification)
  * @note   The results of stlink_write_mem32() and stlink_write_mem8() were
  *         ignored. The verification could not catch this in every case:
  *         after a failed read check_file() compared stale buffer contents.
  *         The function now stops at the first failed block, and the core is
  *         not started then.
  * @note   A file that cannot be mapped is recorded as STLINK_ERR_FILE, a
  *         range outside the SRAM or an unaligned @p addr as STLINK_ERR_PARAM
  *         (see stlink_last_error()).
  */
int32_t stlink_fwrite_sram(stlink_t *sl, const char *path, stm32_addr_t addr) {
    // write the file in sram at addr

    int32_t error = -1;
    uint32_t off;
    uint32_t len;
    mapped_file_t mf = MAPPED_FILE_INITIALIZER;

    if(stlink_map_file(&mf, path) == -1) {
        ELOG("stlink_map_file() == -1\n");
        stlink_set_error(sl, STLINK_ERR_FILE);
        return (-1);
    }

    stlink_progress_file(sl, path, &mf);

    // check if addr range is inside the SRAM
    if(addr < sl->sram_base) {
        ELOG("addr too low\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    } else if((addr + mf.len) < addr) {
        ELOG("addr overruns\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    } else if((addr + mf.len) > (sl->sram_base + sl->sram_size)) {
        ELOG("addr too high\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    } else if(addr & 3) {
        ELOG("unaligned addr\n");
        stlink_set_error(sl, STLINK_ERR_PARAM);
        goto on_error;
    }

    len = mf.len;

    if(len & 3) {
        len -= len & 3;
    }

    // do the copy by 1kB blocks
    for(off = 0; off < len; off += 1024) {
        uint32_t size = 1024;

        if((off + size) > len) {
            size = len - off; // len and off are multiples of 4, so is size
        }

        memcpy(sl->q_buf, mf.base + off, size);

        if(stlink_write_mem32(sl, addr + off, (uint16_t) size)) {
            ELOG("Failed to write SRAM at %#010x\n", addr + off);
            goto on_error;
        }
    }

    if(mf.len > len) {
        memcpy(sl->q_buf, mf.base + len, mf.len - len);
        if(stlink_write_mem8(sl, addr + len, (uint16_t) (mf.len - len))) {
            ELOG("Failed to write SRAM at %#010x\n", addr + len);
            goto on_error;
        }
    }

    // check the file has been written
    if(check_file(sl, &mf, addr) == -1) {
        ELOG("check_file() == -1\n");
        goto on_error;
    }

    error = 0; // success
    stlink_fwrite_finalize(sl, addr);

on_error:
    stlink_unmap_file(&mf);
    return (error);
}

/**
  * @brief  Copy a data block into the buffer of a running flash loader.
  * @param  sl          Pointer to the stlink context
  * @param  fl          Flash loader, see stlink_flashloader_start()
  * @param  buf         Data, @p size bytes
  * @param  size        Number of bytes in @p buf
  * @param  padded_size Number of bytes to write, at least @p size
  * @retval 0 on success, -1 on error
  * @note   The bytes from @p size to @p padded_size are filled with the erased
  *         value of the flash (stlink_get_erased_pattern()), so a loader that
  *         programs them leaves the flash behind the data erased.
  */
int32_t stlink_write_buffer_to_sram(stlink_t *sl, flash_loader_t *fl, const uint8_t *buf, uint16_t size, uint16_t padded_size) {
    // write the buffer right after the loader, and pad the end with the erased value if padded_size is larger than size
    int32_t ret = 0;
    uint16_t data_remaining = size;
    uint8_t erased_pattern = stlink_get_erased_pattern(sl);

    if (padded_size < size) {
        padded_size = size;
    }

    uint16_t word_chunk = padded_size & ~0x3;
    uint16_t byte_chunk = padded_size & 0x3;

    if(word_chunk) {
        uint16_t data_cnt = word_chunk > data_remaining ? data_remaining : word_chunk;
        memcpy(sl->q_buf, buf, data_cnt);
        memset(sl->q_buf + data_cnt, erased_pattern, word_chunk - data_cnt);
        ret = stlink_write_mem32(sl, fl->buf_addr, word_chunk);
        data_remaining -= data_cnt;
    }

    if(byte_chunk && !ret) {
        uint16_t data_cnt = byte_chunk > data_remaining ? data_remaining : byte_chunk;
        memcpy(sl->q_buf, buf + word_chunk, data_cnt);
        memset(sl->q_buf + data_cnt, erased_pattern, byte_chunk - data_cnt);
        ret = stlink_write_mem8(sl, (fl->buf_addr) + word_chunk, byte_chunk);
    }

    return (ret);
}

// O_BINARY only exists where open() distinguishes text and binary files (e.g. Windows)
#ifndef O_BINARY
#define O_BINARY 0
#endif

/**
  * @brief  Read target memory into a raw binary or Intel HEX file.
  * @param  sl      Pointer to the stlink context
  * @param  path    File to write, an existing file is overwritten
  * @param  is_ihex Write Intel HEX instead of raw binary
  * @param  addr    First address to read
  * @param  size    Number of bytes; 0 reads from addr to the end of the flash if
  *                 addr is in the flash
  * @retval 0 on success, -1 on a file error, an invalid range or a failed read
  * @note   The range rules are those of stlink_read(). If the file descriptor
  *         cannot be converted to a stream for the Intel HEX output, it is closed
  *         here, as no stream owns it.
  * @note   A file that cannot be opened or written, or an Intel HEX file that
  *         cannot be completed and closed, is recorded as STLINK_ERR_FILE (see
  *         stlink_last_error()).
  */
int32_t stlink_fread(stlink_t *sl, const char *path, bool is_ihex, stm32_addr_t addr, uint32_t size) {
    // read size bytes from addr to file
    ILOG("read from address %#010x size %u\n", addr, size);

    int32_t error;
    int32_t fd = open(path, O_RDWR | O_TRUNC | O_CREAT | O_BINARY, 00700);

    if(fd == -1) {
        ELOG("open(%s) == -1\n", path);
        stlink_set_error(sl, STLINK_ERR_FILE);
        return (-1);
    }

    if(is_ihex) {
        struct stlink_fread_ihex_worker_arg arg;

        if(stlink_fread_ihex_init(&arg, fd, addr)) {
            error = stlink_read(sl, addr, size, &stlink_fread_ihex_worker, &arg);

            if(!stlink_fread_ihex_finalize(&arg)) {
                stlink_set_error(sl, STLINK_ERR_FILE);
                error = -1;
            }
        } else {
            ELOG("fdopen(%s) failed\n", path);
            stlink_set_error(sl, STLINK_ERR_FILE);
            close(fd);
            error = -1;
        }
    } else {
        struct stlink_fread_worker_arg arg = {fd};
        error = stlink_read(sl, addr, size, &stlink_fread_worker, &arg);
        close(fd);
    }

    return (error);
}
