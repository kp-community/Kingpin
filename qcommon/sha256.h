/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
// sha256.h: SHA-256 (FIPS 180-4), one implementation for the engine, the renderer and the tests
#ifndef SHA256_H
#define SHA256_H

#include <stddef.h>
#include <stdint.h>

#define SHA256_BYTES	32		// the digest
#define SHA256_HEX		65		// its 64 lower-case hex digits and a terminator

// the ways a hash is computed; every one gives the same digest
#define SHA256_METHOD_PORTABLE	0	// plain C, on every CPU
#define SHA256_METHOD_SHANI		1	// the CPU's SHA instructions (x86 SHA-NI)

typedef struct
{
	uint32_t		h[8];
	unsigned char	buf[64];
	uint64_t		len;
	size_t			used;
	int				method;		// SHA256_METHOD_*
} sha256_t;

void	SHA256_Init (sha256_t *c);	// starts a hash with the fastest method this CPU has
// starts a hash with the given method; returns 0, and starts nothing, when this CPU or build lacks it
int		SHA256_InitMethod (sha256_t *c, int method);
int		SHA256_BestMethod (void);	// the fastest method this CPU has
const char	*SHA256_MethodName (int method);	// the method's name for logs: "portable" or "shani"
void	SHA256_Update (sha256_t *c, const void *data, size_t n);
void	SHA256_Final (sha256_t *c, unsigned char digest[SHA256_BYTES]);	// the digest of what was added; c is used up
void	SHA256_DigestHex (const unsigned char digest[SHA256_BYTES], char *hex);	// a digest as hex (SHA256_HEX bytes)
void	SHA256_Hex (sha256_t *c, char *hex);	// SHA256_Final as hex
void	SHA256_Of (const void *data, size_t n, char *hex);

#endif
