/**
  ******************************************************************************
  * @file             map_file.c
  * @brief            File mapping
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#include "map_file.h"

#ifdef STLINK_HAVE_SYS_MMAN_H
    #include <sys/mman.h> // use system-header
#else
    #include <sys_mmap.h> // implemented fallback
#endif

#include "logging.h"
#include "read_write.h"


#ifndef O_BINARY
#define O_BINARY 0
#endif

// 1 GB max file size
#ifndef MAX_FILE_SIZE
#define MAX_FILE_SIZE (1U<<30)
#endif

/* Limit the block size to compare to 0x1800 as anything larger will stall the
 * STLINK2 Maybe STLINK V1 needs smaller value!
 */

/**
  * @brief  Compare a mapped file with the target memory.
  * @param  sl   Pointer to the stlink context
  * @param  mf   The mapped file
  * @param  addr Address of the first byte to compare
  * @retval 0 if the memory matches, -1 at the first difference or if the target
  *         memory could not be read
  * @note   The result of stlink_read_mem32() was ignored. After a failed read
  *         the buffer still held earlier data, e.g. the last block written to
  *         the target, so the comparison could report a match.
  * @note   The file is compared in blocks of one flash page, at most 0x1800
  *         bytes; without a page size (stlink_t::flash_pgsz 0) in blocks of
  *         0x1800 bytes, as a block of 0 bytes never ended the loop.
  * @note   The blocks are read with stlink_read_mem(), which accepts any
  *         address and length and reads only the words that hold the block.
  *         Before, the length was rounded up to a multiple of 4 and read from
  *         the address of the block as given, which stlink_read_mem32()
  *         requires to be word aligned; from an unaligned address this read up
  *         to 3 bytes beyond the word that holds the last byte of the block.
  */
int32_t check_file(stlink_t *sl, mapped_file_t *mf, stm32_addr_t addr) {
    uint32_t off;
    uint32_t n_cmp = sl->flash_pgsz;
    uint8_t block[0x1800];

    if(n_cmp == 0 || n_cmp > sizeof(block)) {
        n_cmp = sizeof(block);
    }

    for(off = 0; off < mf->len; off += n_cmp) {
        uint32_t cmp_size = n_cmp; // adjust last page size

        if((off + n_cmp) > mf->len) {
            cmp_size = mf->len - off;
        }

        if(stlink_read_mem(sl, addr + off, block, cmp_size)) {
            ELOG("Failed to read target memory at %#010x for verification\n", addr + off);
            return (-1);
        }

        if(memcmp(block, mf->base + off, cmp_size)) {
            return (-1);
        }
    }

    return (0);
}

/**
 * @brief  Map a file into memory for reading.
 * @param  mf   receives the mapping; release it with stlink_unmap_file()
 * @param  path the file, at most 1 GiB on 32 bit systems
 * @retval 0 on success, -1 on error (logged)
 */
int32_t stlink_map_file(mapped_file_t *mf, const char *path) {
    int32_t error = -1;
    struct stat st;

    const int32_t fd = open(path, O_RDONLY | O_BINARY);

    if(fd == -1) {
        ELOG("open(%s) == -1\n", path);
        return (-1);
    }

    if(fstat(fd, &st) == -1) {
        ELOG("fstat(%s) == -1\n", path);
        goto on_error;
    }

    if(sizeof(st.st_size) != sizeof(size_t)) {
        // on 32 bit systems, check if there is an overflow
        if(st.st_size > (off_t) MAX_FILE_SIZE  /*1 GB*/ ) {
            // limit file size to 1 GB
            ELOG("mmap() uint32_t overflow for file %s\n", path);
            goto on_error;
        }
    }

    mf->base =
        (uint8_t *)mmap(NULL, (size_t) (st.st_size), PROT_READ, MAP_SHARED, fd, 0);

    if(mf->base == MAP_FAILED) {
        ELOG("mmap() == MAP_FAILED for file %s\n", path);
        goto on_error;
    }

    mf->len = (uint32_t) st.st_size;
    error = 0; // success

on_error:
    close(fd);
    return (error);
}

/**
 * @brief  Release a mapping created by stlink_map_file().
 * @param  mf the mapping, invalid afterwards
 * @retval None
 */
void stlink_unmap_file(mapped_file_t *mf) {
    munmap((void *)mf->base, mf->len);
    mf->base = (unsigned char *)MAP_FAILED;
    mf->len = 0;
}

/**
 * @brief  Map a file into memory for reading (deprecated name).
 * @param  mf   receives the mapping
 * @param  path the file
 * @retval 0 on success, -1 on error (logged)
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_map_file().
 */
int32_t map_file(mapped_file_t *mf, const char *path) {
    return (stlink_map_file(mf, path));
}

/**
 * @brief  Release a mapping created by stlink_map_file() (deprecated name).
 * @param  mf the mapping, invalid afterwards
 * @retval None
 * @note   Kept for binary and source compatibility with v1.9.0, see stlink_unmap_file().
 */
void unmap_file(mapped_file_t *mf) {
    stlink_unmap_file(mf);
}
