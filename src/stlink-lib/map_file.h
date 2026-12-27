/**
  ******************************************************************************
  * @file             map_file.h
  * @brief            File mapping
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-07-27
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */


#ifndef MAP_FILE_H
#define MAP_FILE_H

/** @cond STLINK_INTERNAL */
#ifndef O_BINARY
#define O_BINARY 0
#endif // O_BINARY
/** @endcond */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Not needed here: kept for source compatibility, v1.9.0 made the declarations of
 * <sys/mman.h> (mmap(), PROT_*, MAP_*) available through this header. Without
 * STLINK_HAVE_SYS_MMAN_H the replacement of v1.9.0 is used on Windows, which has
 * no <sys/mman.h>. */
#if defined(STLINK_HAVE_SYS_MMAN_H) || !defined(_WIN32)
    #include <sys/mman.h> // use system-header
#else
    #include <sys_mmap.h> // implemented fallback
#endif // STLINK_HAVE_SYS_MMAN_H || !_WIN32

#include <unistd.h>

#include <fcntl.h>
#include <sys/stat.h>

#include "stlink.h"


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/**
 * @addtogroup api_sram_file
 * @{
 */

/** A file mapped into memory (read only), see stlink_map_file() */
typedef struct mapped_file {
    uint8_t *base; ///< start of the file contents
    uint32_t len;  ///< size of the file in bytes
} mapped_file_t;

/** Initializer for an unmapped mapped_file_t */
#define MAPPED_FILE_INITIALIZER                                                \
  { NULL, 0 }

/** @} */

/** @cond STLINK_INTERNAL */
/**
 * Compare a mapped file with the target memory.
 * Reads in chunks of at most one flash page (max. 6 KiB) with stlink_read_mem().
 * @ingroup api_internal
 * @param sl   device handle
 * @param mf   the file
 * @param addr address of the first byte to compare, no alignment needed
 * @return     0 if the memory matches, -1 at the first difference or if the
 *             target memory cannot be read
 */
int32_t check_file(stlink_t *sl, mapped_file_t *mf, stm32_addr_t addr);
/** @endcond */

/**
 * @addtogroup api_sram_file
 * @{
 */

/**
 * @brief  Map a file into memory for reading.
 * @param  mf   receives the mapping; release it with stlink_unmap_file()
 * @param  path the file, at most 1 GiB on 32 bit systems
 * @retval 0 on success, -1 on error (logged)
 */
STLINK_API
int32_t stlink_map_file(mapped_file_t *mf, const char *path);

/**
 * @brief  Release a mapping created by stlink_map_file().
 * @param  mf the mapping, invalid afterwards
 */
STLINK_API
void stlink_unmap_file(mapped_file_t *mf);

/** @} */

/**
 * @brief  Map a file into memory for reading.
 * @deprecated Use stlink_map_file().
 * @ingroup api_legacy
 * @param  mf   receives the mapping; release it with stlink_unmap_file()
 * @param  path the file
 * @retval 0 on success, -1 on error (logged)
 */
STLINK_DEPRECATED("use stlink_map_file()")
STLINK_API
int32_t map_file(mapped_file_t *mf, const char *path);

/**
 * @brief  Release a mapping created by stlink_map_file().
 * @deprecated Use stlink_unmap_file().
 * @ingroup api_legacy
 * @param  mf the mapping, invalid afterwards
 */
STLINK_DEPRECATED("use stlink_unmap_file()")
STLINK_API
void unmap_file(mapped_file_t *mf);

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // MAP_FILE_H
