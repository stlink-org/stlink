/**
  ******************************************************************************
  * @file             getopt.c
  * @brief            Tests of getopt_long() of the bundled getopt_port without any hardware
  * @copyright        Copyright (c) 2026 stlink-org. All rights reserved.
  * @date             2026-12-21
  * SPDX-License-Identifier: BSD-3-Clause
  *
  * This file is licensed under the BSD 3-Clause License.
  * See the LICENSE file in the project root for full license information.
  ******************************************************************************
  */

/*
 * The Windows builds of st-util, st-trace and st-server use the getopt_long() of
 * src/stlink-env/getopt. This test links that implementation on every platform and
 * checks the matching of long options: an exact match takes precedence over
 * abbreviations (getopt_port commit 1515ad2), a unique abbreviation is accepted,
 * an ambiguous abbreviation and an unknown option are rejected, and arguments
 * given with '=' are returned in optarg.
 */


/* === Private Includes === */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "getopt.h"


/* === Private Defines === */

#define CHECK(cond) \
    do { if(!(cond)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond); failures++; } } while (0)


/* === Private Structures === */


/* === Variables === */

static int32_t failures = 0;

/* Command line of parse_one(); static, as optarg points into it after the call */
static char test_argv0[] = "test-getopt";
static char test_argv1[64];
static char *test_argv[] = {test_argv0, test_argv1, NULL};

/* "error" is a prefix of "error_always" (the case of getopt_port commit 1515ad2) */
static const struct option test_options[] = {
    {"error",        optional_argument, NULL, 'e'},
    {"error_always", optional_argument, NULL, 'a'},
    {"verbose",      no_argument,       NULL, 'v'},
    {NULL,           0,                 NULL, 0}
};


/* === Functions === */

/**
  * @brief  Private Helper Function
  *         Parses one command line argument with getopt_long() after resetting the parser state.
  * @param  arg       Argument to parse (argv[1]); argv[0] is a fixed program name
  * @param  longindex Receives the index of the matched option in test_options, -1 if none matched
  * @retval Return value of the first getopt_long() call
  * @note   optind is reset to 1 so that every call starts a new command line.
  */
static int32_t parse_one(const char *arg, int *longindex) {
    snprintf(test_argv1, sizeof(test_argv1), "%s", arg);
    optind = 1;
    *longindex = -1;
    return (getopt_long(2, test_argv, "e::a::v", test_options, longindex));
}

/**
  * @brief  Runs the getopt_long() checks.
  * @param  None
  * @retval 0 if all checks passed, 1 otherwise
  */
int main(void) {
    int longindex;

    /* Exact match of an option name that is a prefix of another option name */
    CHECK(parse_one("--error", &longindex) == 'e');
    CHECK(longindex == 0);
    CHECK(optarg == NULL);
    CHECK(optind == 2);

    /* Exact match with an argument */
    CHECK(parse_one("--error=3", &longindex) == 'e');
    CHECK(longindex == 0);
    CHECK(optarg != NULL && strcmp(optarg, "3") == 0);

    /* Exact match of the longer option name */
    CHECK(parse_one("--error_always", &longindex) == 'a');
    CHECK(longindex == 1);

    /* Unique abbreviation, with and without an argument */
    CHECK(parse_one("--error_a", &longindex) == 'a');
    CHECK(longindex == 1);
    CHECK(parse_one("--error_al=x", &longindex) == 'a');
    CHECK(optarg != NULL && strcmp(optarg, "x") == 0);
    CHECK(parse_one("--verb", &longindex) == 'v');
    CHECK(longindex == 2);

    /* Ambiguous abbreviation: "err" matches "error" and "error_always" */
    CHECK(parse_one("--err", &longindex) == '?');
    CHECK(longindex == -1);

    /* Unknown option and argument to an option without argument */
    CHECK(parse_one("--errors", &longindex) == '?');
    CHECK(parse_one("--verbose=1", &longindex) == '?');

    if(failures) {
        fprintf(stderr, "test-getopt: %d check(s) failed\n", (int)failures);
        return (1);
    }

    printf("test-getopt: all checks passed\n");
    return (0);
}
