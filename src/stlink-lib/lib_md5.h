/*
 * WjCryptLib_Md5 (https://github.com/WaterJuice/WjCryptLib)
 * Implementation of MD5 hash function. Originally written by Alexander Peslyak.
 * Modified by WaterJuice retaining Public Domain license.
 * This is free and unencumbered software released into the public domain - June 2013 - waterjuice.org
 *
 * Taken over into stlink from WjCryptLib 2.3.0 by WaterJuice (lib/WjCryptLib_Md5.c/.h, commit e39760a,
 * 2018-03-16; public domain, see the UNLICENSE file there) and modified for stlink (fixed-width integer
 * types, code style, documentation).
 *
 * Origin of the MD5 code: https://openwall.info/wiki/people/solar/software/public-domain-source-code/md5
 * by Alexander Peslyak (Solar Designer). Its license terms, quoted from md5.c there:
 *
 *   This software was written by Alexander Peslyak in 2001.  No copyright is
 *   claimed, and the software is hereby placed in the public domain.
 *   In case this attempt to disclaim copyright and place the software in the
 *   public domain is deemed null and void, then the software is
 *   Copyright (c) 2001 Alexander Peslyak and it is hereby released to the
 *   general public under the following terms:
 *
 *   Redistribution and use in source and binary forms, with or without
 *   modification, are permitted.
 *
 *   There's ABSOLUTELY NO WARRANTY, express or implied.
 *
 *   (This is a heavily cut-down "BSD license".)
 */


#ifndef LIB_MD5_H
#define LIB_MD5_H

#include <stdint.h>
#include <stdio.h>
#include <memory.h>


#pragma once


#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/* TYPES */

/* Md5Context
 * This must be initialised using Md5Initialised.
 * Do not modify the contents of this structure directly.
 */
typedef struct {
    uint32_t lo;
    uint32_t hi;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
    uint8_t buffer[64];
    uint32_t block[16];
} Md5Context;

#define MD5_HASH_SIZE (128 / 8)

typedef struct {
    uint8_t bytes [MD5_HASH_SIZE];
} MD5_HASH;

/* PUBLIC FUNCTIONS */

/**
 * @ingroup api_internal
 * Initialises an MD5 Context.
 * Use this to initialise/reset a context.
 */
void Md5Initialise(Md5Context* Context /* [out] */);

/**
 * @ingroup api_internal
 * Adds data to the MD5 context.
 * This will process the data and update the internal state of the context.
 * Keep on calling this function until all the data has been added.
 * Then call Md5Finalise to calculate the hash.
 */
void Md5Update(Md5Context* Context /* [in out] */, void const* Buffer /* [in] */, uint32_t BufferSize /* [in] */);

/**
 * @ingroup api_internal
 * Performs the final calculation of the hash and returns the digest
 * (16 byte buffer containing 128bit hash).
 * After calling this, Md5Initialised must be used to reuse the context.
 */
void Md5Finalise(Md5Context* Context /* [in out] */, MD5_HASH* Digest /* [in] */);

/**
 * @ingroup api_internal
 * Combines Md5Initialise, Md5Update, and Md5Finalise into one function.
 * Calculates the MD5 hash of the buffer.
 */
void Md5Calculate(void const* Buffer /* [in] */, uint32_t BufferSize /* [in] */, MD5_HASH* Digest /* [in] */);

#ifdef __cplusplus
}
#endif // __cplusplus

#endif // LIB_MD5_H
