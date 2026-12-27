/**
  ******************************************************************************
  * @file             test_util.h
  * @brief            Common helpers of the test programs
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-22
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

#ifndef TEST_UTIL_H
#define TEST_UTIL_H

/* === Public Includes === */

#include <stdint.h>
#include <stdio.h>


/* === Public Defines === */

/** Report a condition that does not hold and count it in failures; the test goes on */
#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)


/* === Public Structures === */


/* === Public Variables === */

static int32_t failures = 0; // failed checks of the test program


/* === Public Functions === */

/**
  * @brief  Log handler that discards the messages of the library, for tests that
  *         provoke errors.
  * @param  user    Not used
  * @param  level   Not used
  * @param  tag     Not used
  * @param  message Not used
  * @retval None
  */
static inline void test_discard_log(void *user, int32_t level, const char *tag, const char *message) {
    (void)user;
    (void)level;
    (void)tag;
    (void)message;
}

/**
  * @brief  Print the result line of a test program.
  * @param  name Name of the test
  * @param  out  Stream of the result line: stdout, unless the test closed it
  * @retval 0 if all checks passed, 1 otherwise: the exit code of the test program
  */
static inline int32_t test_result(const char *name, FILE *out) {
    if(failures != 0) {
        fprintf(out, "%s: %d check(s) failed\n", name, (int)failures);
        return (1);
    }

    fprintf(out, "%s: all checks passed\n", name);
    return (0);
}

#endif // TEST_UTIL_H
