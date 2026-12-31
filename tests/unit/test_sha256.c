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
// unit tests of SHA-256 (qcommon/sha256.c). The digest, update and alignment cases run once per method; the long and
// speed cases compare the SHA instructions with the portable method. A case whose method this CPU lacks is skipped, or
// fails when KP_SHA256_EXPECT names that method (set it on a machine known to have it). Every message is in a heap
// block of exactly its length, so a read past its end shows under the address sanitizer.
//
// Partitions (what, partition, representative input, case):
//
//   digest        the published examples               "", "abc", 448 and 896 bits, a million 'a'      *_known
//                 every length to 300 bytes            the padding's own block (55, 56), 63-65, 128    *_lengths
//   updates       a message in pieces                  1, 3, 63, 64, 65, 4097 bytes; each split point  *_pieces
//   input         not aligned                          offsets 1 to 15                                 *_unaligned
//                 long, odd length                     1 MiB + 13, 8 MiB - 1 (against portable)        shani_long
//   speed         the SHA instructions                 at least twice the portable speed, 8 MiB        shani_speed
#include <stdlib.h>
#include <time.h>

#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/sha256.h"

#define LONG_BYTES	(8 * 1024 * 1024)	// the long message of shani_long and shani_speed

// the message of n bytes the cases use, in a block of exactly n bytes (one byte for none)
static unsigned char *Message (size_t n)
{
	unsigned char	*m = malloc (n ? n : 1);
	size_t			i;

	TEST_ASSERT (m != NULL);
	for (i = 0; i < n; i++)
		m[i] = (unsigned char)(i * 131 + 7 + (i >> 8));
	return m;
}

static void Digest (int method, const void *data, size_t n, unsigned char digest[SHA256_BYTES])
{
	sha256_t	c;

	TEST_ASSERT (SHA256_InitMethod (&c, method));
	SHA256_Update (&c, data, n);
	SHA256_Final (&c, digest);
}

// the reference: the portable method, one byte at a time
static void Reference (const unsigned char *data, size_t n, unsigned char digest[SHA256_BYTES])
{
	sha256_t	c;
	size_t		i;

	SHA256_InitMethod (&c, SHA256_METHOD_PORTABLE);
	for (i = 0; i < n; i++)
		SHA256_Update (&c, data + i, 1);
	SHA256_Final (&c, digest);
}

// the method can run here; otherwise the case is skipped, or fails when KP_SHA256_EXPECT names the method
static int Runs (int method)
{
	sha256_t	c;
	const char	*expect = getenv ("KP_SHA256_EXPECT");

	if (SHA256_InitMethod (&c, method))
		return 1;
	if (expect && !strcmp (expect, SHA256_MethodName (method)))
		TEST_CHECK_ (0, "KP_SHA256_EXPECT=%s, and this CPU or build lacks it", expect);
	else
		TEST_SKIP ("this CPU or build has no %s method", SHA256_MethodName (method));
	return 0;
}

static void Known (int method)
{
	static const struct { const char *text; int repeat; const char *hex; } known[] =
	{
		{ "", 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
		{ "abc", 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
		{ "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 1,
			"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
		{ "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu", 1,
			"cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1" },
		{ "a", 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0" },
	};
	unsigned char	digest[SHA256_BYTES], *m;
	char			hex[SHA256_HEX];
	size_t			i, len, n;
	int				r;

	if (!Runs (method))
		return;
	for (i = 0; i < sizeof(known) / sizeof(known[0]); i++)
	{
		len = strlen (known[i].text);
		n = len * (size_t)known[i].repeat;
		m = malloc (n ? n : 1);
		TEST_ASSERT (m != NULL);
		for (r = 0; r < known[i].repeat; r++)
			memcpy (m + (size_t)r * len, known[i].text, len);
		Digest (method, m, n, digest);
		SHA256_DigestHex (digest, hex);
		TEST_CHECK_ (!strcmp (hex, known[i].hex), "%s: example %d", SHA256_MethodName (method), (int)i);
		free (m);
	}
}

static void Lengths (int method)
{
	unsigned char	want[SHA256_BYTES], got[SHA256_BYTES], *m;
	size_t			n;

	if (!Runs (method))
		return;
	for (n = 0; n <= 300; n++)
	{
		m = Message (n);
		Reference (m, n, want);
		Digest (method, m, n, got);
		TEST_CHECK_ (!memcmp (want, got, sizeof(want)), "%s: %d bytes", SHA256_MethodName (method), (int)n);
		free (m);
	}
}

static void Pieces (int method)
{
	static const size_t	sizes[] = { 1, 3, 63, 64, 65, 4097 };
	unsigned char		want[SHA256_BYTES], got[SHA256_BYTES], *m;
	sha256_t			c;
	size_t				i, at, take, n = 10000;

	if (!Runs (method))
		return;
	m = Message (n);
	Digest (method, m, n, want);
	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
	{
		SHA256_InitMethod (&c, method);
		for (at = 0; at < n; at += take)
		{
			take = n - at < sizes[i] ? n - at : sizes[i];
			SHA256_Update (&c, m + at, take);
		}
		SHA256_Final (&c, got);
		TEST_CHECK_ (!memcmp (want, got, sizeof(want)), "%s: pieces of %d", SHA256_MethodName (method), (int)sizes[i]);
	}
	free (m);

	n = 200;
	m = Message (n);
	Digest (method, m, n, want);
	for (at = 0; at <= n; at++)
	{
		SHA256_InitMethod (&c, method);
		SHA256_Update (&c, m, at);
		SHA256_Update (&c, m + at, n - at);
		SHA256_Final (&c, got);
		TEST_CHECK_ (!memcmp (want, got, sizeof(want)), "%s: split at %d", SHA256_MethodName (method), (int)at);
	}
	free (m);
}

static void Unaligned (int method)
{
	unsigned char	want[SHA256_BYTES], got[SHA256_BYTES], *m, *block;
	size_t			offset, n = 1000;

	if (!Runs (method))
		return;
	m = Message (n);
	Reference (m, n, want);
	for (offset = 1; offset < 16; offset++)
	{
		block = malloc (offset + n);
		TEST_ASSERT (block != NULL);
		memcpy (block + offset, m, n);
		Digest (method, block + offset, n, got);
		TEST_CHECK_ (!memcmp (want, got, sizeof(want)), "%s: offset %d", SHA256_MethodName (method), (int)offset);
		free (block);
	}
	free (m);
}

static void Long (int method)
{
	static const size_t	lengths[] = { 1024 * 1024 + 13, LONG_BYTES - 1 };
	unsigned char		want[SHA256_BYTES], got[SHA256_BYTES], *m;
	size_t				i;

	if (!Runs (method))
		return;
	for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++)
	{
		m = Message (lengths[i]);
		Digest (SHA256_METHOD_PORTABLE, m, lengths[i], want);
		Digest (method, m, lengths[i], got);
		TEST_CHECK_ (!memcmp (want, got, sizeof(want)), "%s: %d bytes", SHA256_MethodName (method), (int)lengths[i]);
		free (m);
	}
}

// the bytes a second the method hashes m at, best of three
static double Speed (int method, const unsigned char *m, size_t n)
{
	unsigned char	digest[SHA256_BYTES];
	struct timespec	t0, t1;
	double			best = 0, s;
	int				i;

	for (i = 0; i < 3; i++)
	{
		timespec_get (&t0, TIME_UTC);
		Digest (method, m, n, digest);
		timespec_get (&t1, TIME_UTC);
		s = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) * 1e-9;
		if (s > 0 && (best == 0 || n / s > best))
			best = n / s;
	}
	return best;
}

static void test_shani_speed (void)
{
	unsigned char	*m;
	double			portable, shani;

	if (!Runs (SHA256_METHOD_SHANI))
		return;
	m = Message (LONG_BYTES);
	portable = Speed (SHA256_METHOD_PORTABLE, m, LONG_BYTES);
	shani = Speed (SHA256_METHOD_SHANI, m, LONG_BYTES);
	printf ("  SHA-256 on 8 MiB: portable %.0f MB/s, shani %.0f MB/s\n", portable / 1e6, shani / 1e6);
	TEST_CHECK_ (shani >= 2 * portable, "shani %.0f MB/s is under twice portable %.0f MB/s", shani / 1e6, portable / 1e6);
	free (m);
}

static void test_portable_known (void)		{ Known (SHA256_METHOD_PORTABLE); }
static void test_portable_lengths (void)	{ Lengths (SHA256_METHOD_PORTABLE); }
static void test_portable_pieces (void)		{ Pieces (SHA256_METHOD_PORTABLE); }
static void test_portable_unaligned (void)	{ Unaligned (SHA256_METHOD_PORTABLE); }
static void test_shani_known (void)			{ Known (SHA256_METHOD_SHANI); }
static void test_shani_lengths (void)		{ Lengths (SHA256_METHOD_SHANI); }
static void test_shani_pieces (void)		{ Pieces (SHA256_METHOD_SHANI); }
static void test_shani_unaligned (void)		{ Unaligned (SHA256_METHOD_SHANI); }
static void test_shani_long (void)			{ Long (SHA256_METHOD_SHANI); }

TEST_LIST = {
	{ "portable_known", test_portable_known },
	{ "portable_lengths", test_portable_lengths },
	{ "portable_pieces", test_portable_pieces },
	{ "portable_unaligned", test_portable_unaligned },
	{ "shani_known", test_shani_known },
	{ "shani_lengths", test_shani_lengths },
	{ "shani_pieces", test_shani_pieces },
	{ "shani_unaligned", test_shani_unaligned },
	{ "shani_long", test_shani_long },
	{ "shani_speed", test_shani_speed },
	{ NULL, NULL }
};
