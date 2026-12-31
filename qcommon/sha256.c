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
// sha256.c: SHA-256 (FIPS 180-4), in plain C, and with the CPU's SHA instructions where an x86 CPU has them
#include <stdio.h>
#include <string.h>
#include "sha256.h"

#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#define SHA256_X86
#include <immintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

// GCC and Clang (clang-cl too) compile SHA, SSSE3 and SSE4.1 instructions only in a function marked for them
#if defined(__GNUC__) || defined(__clang__)
#define SHA256_TARGET_SHANI	__attribute__((target("sha,ssse3,sse4.1")))
#else
#define SHA256_TARGET_SHANI
#endif

static const uint32_t k[64] =
{
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
	0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
	0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
	0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
	0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR(x, n)	(((x) >> (n)) | ((x) << (32 - (n))))

// adds the n whole 64-byte blocks at p to the state s
static void BlocksPortable (uint32_t s[8], const unsigned char *p, size_t n)
{
	uint32_t	w[64], a, b, cc, d, e, f, g, h, t1, t2;
	int			i;

	for ( ; n ; n--, p += 64)
	{
		for (i = 0; i < 16; i++)
			w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
		for (i = 16; i < 64; i++)
			w[i] = (ROR (w[i - 2], 17) ^ ROR (w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7]
				+ (ROR (w[i - 15], 7) ^ ROR (w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];

		a = s[0]; b = s[1]; cc = s[2]; d = s[3]; e = s[4]; f = s[5]; g = s[6]; h = s[7];
		for (i = 0; i < 64; i++)
		{
			t1 = h + (ROR (e, 6) ^ ROR (e, 11) ^ ROR (e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
			t2 = (ROR (a, 2) ^ ROR (a, 13) ^ ROR (a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
			h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
		}
		s[0] += a; s[1] += b; s[2] += cc; s[3] += d; s[4] += e; s[5] += f; s[6] += g; s[7] += h;
	}
}

#ifdef SHA256_X86
// rounds 4j to 4j+3, on the four message words m
#define SHANI_ROUNDS(j, m) \
	msg = _mm_add_epi32 (m, _mm_loadu_si128 ((const __m128i *)&k[4 * (j)])); \
	cdgh = _mm_sha256rnds2_epu32 (cdgh, abef, msg); \
	abef = _mm_sha256rnds2_epu32 (abef, cdgh, _mm_shuffle_epi32 (msg, 0x0e));
// replaces m, the oldest four message words, with the next four; m1, m2 and m3 are the later ones, in order
#define SHANI_SCHEDULE(m, m1, m2, m3) \
	m = _mm_sha256msg2_epu32 (_mm_add_epi32 (_mm_sha256msg1_epu32 (m, m1), _mm_alignr_epi8 (m3, m2, 4)), m3);

// BlocksPortable with the SHA instructions, which take the state as two halves (A B E F, C D G H)
SHA256_TARGET_SHANI static void BlocksShaNi (uint32_t s[8], const unsigned char *p, size_t n)
{
	// reverses each word's bytes: the message's words are big-endian
	const __m128i	swap = _mm_setr_epi8 (3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
	__m128i			abef, cdgh, t, msg, m0, m1, m2, m3, abef0, cdgh0;

	t = _mm_shuffle_epi32 (_mm_loadu_si128 ((const __m128i *)&s[0]), 0xb1);
	cdgh = _mm_shuffle_epi32 (_mm_loadu_si128 ((const __m128i *)&s[4]), 0x1b);
	abef = _mm_alignr_epi8 (t, cdgh, 8);
	cdgh = _mm_blend_epi16 (cdgh, t, 0xf0);

	for ( ; n ; n--, p += 64)
	{
		abef0 = abef;
		cdgh0 = cdgh;
		m0 = _mm_shuffle_epi8 (_mm_loadu_si128 ((const __m128i *)p), swap);
		m1 = _mm_shuffle_epi8 (_mm_loadu_si128 ((const __m128i *)(p + 16)), swap);
		m2 = _mm_shuffle_epi8 (_mm_loadu_si128 ((const __m128i *)(p + 32)), swap);
		m3 = _mm_shuffle_epi8 (_mm_loadu_si128 ((const __m128i *)(p + 48)), swap);
		SHANI_ROUNDS (0, m0) SHANI_ROUNDS (1, m1) SHANI_ROUNDS (2, m2) SHANI_ROUNDS (3, m3)
		SHANI_SCHEDULE (m0, m1, m2, m3) SHANI_ROUNDS (4, m0)
		SHANI_SCHEDULE (m1, m2, m3, m0) SHANI_ROUNDS (5, m1)
		SHANI_SCHEDULE (m2, m3, m0, m1) SHANI_ROUNDS (6, m2)
		SHANI_SCHEDULE (m3, m0, m1, m2) SHANI_ROUNDS (7, m3)
		SHANI_SCHEDULE (m0, m1, m2, m3) SHANI_ROUNDS (8, m0)
		SHANI_SCHEDULE (m1, m2, m3, m0) SHANI_ROUNDS (9, m1)
		SHANI_SCHEDULE (m2, m3, m0, m1) SHANI_ROUNDS (10, m2)
		SHANI_SCHEDULE (m3, m0, m1, m2) SHANI_ROUNDS (11, m3)
		SHANI_SCHEDULE (m0, m1, m2, m3) SHANI_ROUNDS (12, m0)
		SHANI_SCHEDULE (m1, m2, m3, m0) SHANI_ROUNDS (13, m1)
		SHANI_SCHEDULE (m2, m3, m0, m1) SHANI_ROUNDS (14, m2)
		SHANI_SCHEDULE (m3, m0, m1, m2) SHANI_ROUNDS (15, m3)
		abef = _mm_add_epi32 (abef, abef0);
		cdgh = _mm_add_epi32 (cdgh, cdgh0);
	}

	t = _mm_shuffle_epi32 (abef, 0x1b);
	cdgh = _mm_shuffle_epi32 (cdgh, 0xb1);
	_mm_storeu_si128 ((__m128i *)&s[0], _mm_blend_epi16 (t, cdgh, 0xf0));
	_mm_storeu_si128 ((__m128i *)&s[4], _mm_alignr_epi8 (cdgh, t, 8));
}

// the CPU has the SHA instructions, and the SSSE3 and SSE4.1 ones BlocksShaNi also uses. No build turns AVX on, so the
// operating system's saving of the AVX registers is not checked.
static int CpuHasShaNi (void)
{
#ifdef _MSC_VER
	int			r[4];

	__cpuid (r, 0);
	if (r[0] < 7)
		return 0;
	__cpuidex (r, 7, 0);
	if (!(r[1] & (1 << 29)))
		return 0;
	__cpuid (r, 1);
	return (r[2] & (1 << 9)) && (r[2] & (1 << 19));
#else
	unsigned	a, b, c, d;

	if (!__get_cpuid_count (7, 0, &a, &b, &c, &d) || !(b & (1u << 29)) || !__get_cpuid (1, &a, &b, &c, &d))
		return 0;
	return (c & (1u << 9)) && (c & (1u << 19));
#endif
}
#endif

// adds the n whole 64-byte blocks at p to c's state, by c's method
static void Blocks (sha256_t *c, const unsigned char *p, size_t n)
{
#ifdef SHA256_X86
	if (c->method == SHA256_METHOD_SHANI)
	{
		BlocksShaNi (c->h, p, n);
		return;
	}
#endif
	BlocksPortable (c->h, p, n);
}

int SHA256_BestMethod (void)
{
#ifdef SHA256_X86
	if (CpuHasShaNi ())
		return SHA256_METHOD_SHANI;
#endif
	return SHA256_METHOD_PORTABLE;
}

const char *SHA256_MethodName (int method)
{
	return method == SHA256_METHOD_SHANI ? "shani" : "portable";
}

// starts a hash with a method this CPU has
static void Start (sha256_t *c, int method)
{
	static const uint32_t	iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };

	memcpy (c->h, iv, sizeof (iv));
	c->len = 0;
	c->used = 0;
	c->method = method;
}

int SHA256_InitMethod (sha256_t *c, int method)
{
	if (method != SHA256_METHOD_PORTABLE && method != SHA256_BestMethod ())
		return 0;
	Start (c, method);
	return 1;
}

void SHA256_Init (sha256_t *c)
{
	Start (c, SHA256_BestMethod ());
}

void SHA256_Update (sha256_t *c, const void *data, size_t n)
{
	const unsigned char	*p = data;
	size_t				take;

	c->len += n;
	while (n)
	{
		if (!c->used && n >= sizeof (c->buf))
		{	// whole blocks straight from the input
			take = n - n % sizeof (c->buf);
			Blocks (c, p, take / sizeof (c->buf));
			p += take;
			n -= take;
			continue;
		}
		take = sizeof (c->buf) - c->used;
		if (take > n)
			take = n;
		memcpy (c->buf + c->used, p, take);
		c->used += take;
		p += take;
		n -= take;
		if (c->used == sizeof (c->buf))
		{
			Blocks (c, c->buf, 1);
			c->used = 0;
		}
	}
}

void SHA256_Final (sha256_t *c, unsigned char digest[SHA256_BYTES])
{
	uint64_t		bits = c->len * 8;
	unsigned char	pad = 0x80, len[8];
	int				i;

	SHA256_Update (c, &pad, 1);
	pad = 0;
	while (c->used != 56)
		SHA256_Update (c, &pad, 1);
	for (i = 0; i < 8; i++)
		len[i] = (unsigned char)(bits >> (56 - 8 * i));
	SHA256_Update (c, len, sizeof (len));
	for (i = 0; i < SHA256_BYTES; i++)
		digest[i] = (unsigned char)(c->h[i / 4] >> (24 - 8 * (i % 4)));
}

void SHA256_DigestHex (const unsigned char digest[SHA256_BYTES], char *hex)
{
	int		i;

	for (i = 0; i < SHA256_BYTES; i++)
		snprintf (hex + i * 2, SHA256_HEX - i * 2, "%02x", digest[i]);
}

void SHA256_Hex (sha256_t *c, char *hex)
{
	unsigned char	digest[SHA256_BYTES];

	SHA256_Final (c, digest);
	SHA256_DigestHex (digest, hex);
}

void SHA256_Of (const void *data, size_t n, char *hex)
{
	sha256_t	c;

	SHA256_Init (&c);
	SHA256_Update (&c, data, n);
	SHA256_Hex (&c, hex);
}
