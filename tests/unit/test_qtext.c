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
// unit tests of the shared string, path and tokenizer functions (game/q_shared.c and its header). The expected values are
// written here by hand, from what the code does (quirks included: they are the engine's behaviour).
//
// Partitions (function, partition, representative input, case):
//
//   COM_Parse           NULL text                      returns "", the text stays NULL             parse_null
//                       empty, white space only        "" and "  \t\n"; the text becomes NULL      parse_blank
//                       control characters             0x01 0x02 a 0x1f b: separators              parse_control_separators
//                       // comment                     alone; before a token; at the end           parse_comments
//                       "/" and "/x"                   words                                       parse_slash_words
//                       plain word length              1, 127 fit; 128 and 200 come back empty     parse_word_limit
//                       quoted token                   "", with spaces, with // inside, 'a"b'      parse_quoted
//                       quoted token, no closing quote kept to the end, the text stays on the end  parse_quoted_unterminated
//                       quoted token length            127 fits; 128 and 300 are cut to 127        parse_quoted_limit
//                       quote inside a word            ab"c is one word                            parse_quote_in_word
//                       the text pointer               just past the token, on the separator       parse_advances
//                       com_token                      holds the result, is the result             parse_com_token
//                       bytes 0x80 and over            part of a word, as in UTF-8 text            parse_high_bytes
//   COM_Parse256        NULL text                      returns "", the text stays NULL             parse256_null
//                       empty, white space, comment    the text becomes NULL                       parse256_blank_and_comments
//                       "/" and "/x"                   words                                       parse256_slash_words
//                       plain word length              255 fits; 256 and 257 come back empty       parse256_word_limit
//                       quoted token                   "", with spaces, // inside, unterminated    parse256_quoted
//                       quoted token length            256 fits; 257 and 300 are cut to 256        parse256_quoted_limit
//                       own buffer                     returns it, com_token is left as it was     parse256_own_buffer
//                       bytes 0x80 and over            part of a word, as in UTF-8 text            parse256_high_bytes
//   Q_strcasecmp        equal ignoring case            "Kingpin" "kINGPIN"                         strcasecmp_equal
//                       one a prefix of the other      "ab" "abc", both ways                       strcasecmp_prefix
//                       different                      -1 both ways (callers test only for 0)      strcasecmp_differs
//                       '_' against a letter           "_" "a" and "a" "_": -1 both ways           strcasecmp_underscore
//   Q_strncasecmp       n = 0                          different strings are equal                 strncasecmp_limit
//                       n cuts the compare             "abcd" "ABxy" with 2 and 3                  strncasecmp_limit
//                       past 'z', bytes 0x80 and over  '{' '[' and 0xe9 0xc9 differ: only A-Z fold  strncasecmp_not_letters
//   Q_stricmp           equal ignoring case            "Kingpin" "kINGPIN"                         stricmp_equal
//                       sign of the result             "a" "b" negative, "b" "a" positive          stricmp_sign
//                       one a prefix of the other      "ab" "abc"                                  stricmp_sign
//                       '_' against a letter           "_" "a" negative, "a" "_" positive          stricmp_underscore
//   Com_sprintf         fits                           "ab-5" in 16                                sprintf_fits
//                       exactly size - 1 characters    "abcde" in 6                                sprintf_exact
//                       overflows                      "abcdefgh" in 6: message, cut, terminated   sprintf_overflow
//                       size 0, negative size          nothing written, no message                 sprintf_size_zero
//   va                  fits                           "x=5"                                       va_fits
//                       longer than the buffer         2000 characters: cut to 1023                va_cut
//                       two calls in a row             one buffer, the second text wins            va_two_calls
//   kp_strlwr           empty                          ""                                          lwr_basic
//                       upper, mixed                   "ABC" "MiXed"                               lwr_basic
//                       digits, punctuation            "1_2-3"                                     lwr_basic
//                       '@' and '[', neighbours        "@AZ["                                      lwr_neighbours
//                       bytes 0x80..0xff               unchanged                                   lwr_high_bytes
//                       returns its argument, in place the same pointer                            lwr_in_place
//   COM_SkipPath        no folder, nested, trailing /  "f", "a/b/f", "a/b/"                        path_skip
//   COM_StripExtension  no extension, one, many        "abc", "a/b.c", "a.b.c"                     path_strip
//                       dot in a folder name           "a.b/c": cut at the first dot               path_strip
//   COM_FileExtension   none, one, a dot in a folder   "abc", "a.tga", "a.b/c"                     path_ext
//                       longer than 7 characters       "a.abcdefghij": cut to 7                    path_ext_cut
//   COM_FileBase        folder and extension           "maps/q2dm1.bsp"                            path_base
//                       no folder, no extension, short "name.ext", "a.b", "maps/abc", "a/.c"       path_base_edges
//                       empty input                    ""                                          path_base_edges
//   COM_FilePath        folder, none, trailing /, empty "a/b/c.txt", "file", "a/", ""              path_dir
//   COM_DefaultExtension adds when missing             "maps/q2dm1" + ".bsp"                       path_default_extension
//                       keeps when present             "q2dm1.bsp"                                 path_default_extension
//                       dot in a folder name           "a.b/c"                                     path_default_extension
//                       dot at the first position      ".c": not seen                              path_default_extension
//                       empty input                    "" gets the extension, even after a dot     path_default_extension_empty
#include <string.h>

#include "acutest.h"
#include "fakes.h"

extern char com_token[];
char *COM_FileExtension (char *in);	// not in the header

typedef char *(*parse_fn) (char **);

static char	text[1024];

// text = open, n times 'x', close, then " tail" (so the pointer after the token can be checked)
static void build_text (const char *open, int n, const char *close)
{
	memset (text, 0, sizeof(text));
	strcpy (text, open);
	memset (text + strlen(text), 'x', n);
	strcat (text, close);
	strcat (text, " tail");
}

// one token of n 'x' characters (in quotes or not) comes back as `want` of them, and the text is left on " tail"
static void check_length (parse_fn parse, int quoted, int n, int want)
{
	char	*p, *token;
	int		i;

	build_text (quoted ? "\"" : "", n, quoted ? "\"" : "");
	p = text;
	token = parse (&p);
	TEST_CHECK ((int)strlen(token) == want);
	for (i = 0 ; i < want ; i++)
		if (token[i] != 'x')
			break;
	TEST_CHECK (i == want);
	TEST_CHECK (p == text + strlen(text) - 5);
}

// the tokens of src, in order; then one more call returns "" and sets the text pointer NULL
static void check_sequence (parse_fn parse, char *src, const char *want[])
{
	char	*p = src;
	int		i;

	for (i = 0 ; want[i] ; i++)
	{
		TEST_CHECK (p != NULL);
		TEST_CHECK (strcmp (parse (&p), want[i]) == 0);
		TEST_MSG ("token %d of '%s'", i, src);
	}
	TEST_CHECK (strcmp (parse (&p), "") == 0);
	TEST_CHECK (p == NULL);
}

static void check_null_text (parse_fn parse)
{
	char	*p = NULL;

	TEST_CHECK (strcmp (parse (&p), "") == 0);
	TEST_CHECK (p == NULL);
}

static void test_parse_null (void)
{
	Fake_Reset ();
	check_null_text (COM_Parse);
}

static void test_parse_blank (void)
{
	const char	*none[] = { NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "", none);
	check_sequence (COM_Parse, "  \t\n ", none);
}

static void test_parse_control_separators (void)
{
	const char	*want[] = { "a", "b", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "\x01\x02" "a\x1f" "b", want);
}

static void test_parse_comments (void)
{
	const char	*none[] = { NULL };
	const char	*one[] = { "b", NULL };
	const char	*first[] = { "a", NULL };
	const char	*two[] = { "a", "c", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "// only a comment", none);
	check_sequence (COM_Parse, "// one\n// two\nb", one);
	check_sequence (COM_Parse, "a // at the end", first);
	check_sequence (COM_Parse, "a // x\nc", two);
}

static void test_parse_slash_words (void)
{
	const char	*one[] = { "/", NULL };
	const char	*two[] = { "/x", "/", "y", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "/", one);
	check_sequence (COM_Parse, "/x / y", two);
}

static void test_parse_word_limit (void)
{
	Fake_Reset ();
	check_length (COM_Parse, 0, 1, 1);
	check_length (COM_Parse, 0, 127, 127);
	check_length (COM_Parse, 0, 128, 0);
	check_length (COM_Parse, 0, 200, 0);
}

static void test_parse_quoted (void)
{
	const char	*empty[] = { "", "b", NULL };
	const char	*spaces[] = { "two words ", NULL };
	const char	*slashes[] = { "a//b", "c", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "\"\" b", empty);
	check_sequence (COM_Parse, "\"two words \"", spaces);
	check_sequence (COM_Parse, "\"a//b\" c", slashes);
}

static void test_parse_quoted_unterminated (void)
{
	const char	*want[] = { "abc def", NULL };
	char		src[] = "\"abc def";
	char		*p = src;

	Fake_Reset ();
	TEST_CHECK (strcmp (COM_Parse (&p), "abc def") == 0);
	TEST_CHECK (p == src + strlen(src));
	check_sequence (COM_Parse, src, want);
}

static void test_parse_quoted_limit (void)
{
	Fake_Reset ();
	check_length (COM_Parse, 1, 127, 127);
	check_length (COM_Parse, 1, 128, 127);
	check_length (COM_Parse, 1, 300, 127);
}

static void test_parse_quote_in_word (void)
{
	const char	*want[] = { "ab\"c", "d", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "ab\"c d", want);
}

static void test_parse_high_bytes (void)
{
	const char	*want[] = { "caf\xc3\xa9", "\x80x", "\xff y", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse, "caf\xc3\xa9 \x80x \"\xff y\"", want);
}

static void test_parse_advances (void)
{
	char	src[] = "ab  cd";
	char	*p = src;

	Fake_Reset ();
	COM_Parse (&p);
	TEST_CHECK (p == src + 2);
	COM_Parse (&p);
	TEST_CHECK (p == src + 6);
}

static void test_parse_com_token (void)
{
	char	src[] = "one two";
	char	*p = src;
	char	*token;

	Fake_Reset ();
	token = COM_Parse (&p);
	TEST_CHECK (token == com_token);
	TEST_CHECK (strcmp (com_token, "one") == 0);
	COM_Parse (&p);
	TEST_CHECK (strcmp (com_token, "two") == 0);
	COM_Parse (&p);
	TEST_CHECK (com_token[0] == 0);
}

static void test_parse256_null (void)
{
	Fake_Reset ();
	check_null_text (COM_Parse256);
}

static void test_parse256_blank_and_comments (void)
{
	const char	*none[] = { NULL };
	const char	*one[] = { "a", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse256, "", none);
	check_sequence (COM_Parse256, " \t\n ", none);
	check_sequence (COM_Parse256, "// only a comment", none);
	check_sequence (COM_Parse256, "// c\na // d", one);
}

static void test_parse256_word_limit (void)
{
	Fake_Reset ();
	check_length (COM_Parse256, 0, 255, 255);
	check_length (COM_Parse256, 0, 256, 0);
	check_length (COM_Parse256, 0, 257, 0);
}

static void test_parse256_quoted (void)
{
	const char	*want[] = { "", "two words", "a//b", "c d", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse256, "\"\" \"two words\" \"a//b\" \"c d", want);
}

static void test_parse256_quoted_limit (void)
{
	Fake_Reset ();
	check_length (COM_Parse256, 1, 256, 256);
	check_length (COM_Parse256, 1, 257, 256);
	check_length (COM_Parse256, 1, 300, 256);
}

static void test_parse256_slash_words (void)
{
	const char	*want[] = { "/", "/x", "y", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse256, "/ /x y", want);
}

static void test_parse256_high_bytes (void)
{
	const char	*want[] = { "caf\xc3\xa9", "\x80x", "\xff y", NULL };

	Fake_Reset ();
	check_sequence (COM_Parse256, "caf\xc3\xa9 \x80x \"\xff y\"", want);
}

static void test_parse256_own_buffer (void)
{
	char	src[] = "word";
	char	*p = src;
	char	*token;

	Fake_Reset ();
	strcpy (com_token, "keep");
	token = COM_Parse256 (&p);
	TEST_CHECK (token != com_token);
	TEST_CHECK (strcmp (com_token, "keep") == 0);
	TEST_CHECK (strcmp (token, "word") == 0);
}

static void test_strcasecmp_equal (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_strcasecmp ("Kingpin", "kINGPIN") == 0);
	TEST_CHECK (Q_strcasecmp ("", "") == 0);
}

static void test_strcasecmp_prefix (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_strcasecmp ("ab", "abc") == -1);
	TEST_CHECK (Q_strcasecmp ("abc", "ab") == -1);
}

// any difference gives -1, whichever string sorts first, as in the original game: every caller tests only for 0
static void test_strcasecmp_differs (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_strcasecmp ("a", "b") == -1);
	TEST_CHECK (Q_strcasecmp ("b", "a") == -1);
}

static void test_strcasecmp_underscore (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_strcasecmp ("_", "a") == -1);
	TEST_CHECK (Q_strcasecmp ("a", "_") == -1);
}

static void test_strncasecmp_limit (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_strncasecmp ("abc", "xyz", 0) == 0);
	TEST_CHECK (Q_strncasecmp ("abcd", "ABxy", 2) == 0);
	TEST_CHECK (Q_strncasecmp ("abcd", "ABxy", 3) == -1);
	TEST_CHECK (Q_strncasecmp ("ab", "AB", 99) == 0);
}

// '{' and '[' are 32 apart, as 'a' and 'A' are, and so are 0xe9 and 0xc9 (Latin-1 e and E acute): none of them is folded
static void test_strncasecmp_not_letters (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_strncasecmp ("{", "[", 1) == -1);
	TEST_CHECK (Q_strncasecmp ("[", "{", 1) == -1);
	TEST_CHECK (Q_strncasecmp ("\xe9", "\xc9", 1) == -1);
	TEST_CHECK (Q_strncasecmp ("\xc9", "\xe9", 1) == -1);
	TEST_CHECK (Q_strncasecmp ("\xe9", "\xe9", 1) == 0);
}

#ifndef KP_UNIT_REF_COPY	// the renderer's copy has no Q_stricmp function
static void test_stricmp_equal (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_stricmp ("Kingpin", "kINGPIN") == 0);
}

static void test_stricmp_sign (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_stricmp ("a", "b") < 0);
	TEST_CHECK (Q_stricmp ("b", "a") > 0);
	TEST_CHECK (Q_stricmp ("ab", "abc") < 0);
	TEST_CHECK (Q_stricmp ("abc", "ab") > 0);
}

static void test_stricmp_underscore (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_stricmp ("_", "a") < 0);
	TEST_CHECK (Q_stricmp ("a", "_") > 0);
}
#endif

static void test_sprintf_fits (void)
{
	char	buf[16];

	Fake_Reset ();
	Com_sprintf (buf, sizeof(buf), "%s-%d", "ab", 5);
	TEST_CHECK (strcmp (buf, "ab-5") == 0);
	TEST_CHECK (fake_log[0] == 0);
}

static void test_sprintf_exact (void)
{
	char	buf[6];

	Fake_Reset ();
	Com_sprintf (buf, sizeof(buf), "%s", "abcde");
	TEST_CHECK (strcmp (buf, "abcde") == 0);
	TEST_CHECK (fake_log[0] == 0);
}

static void test_sprintf_overflow (void)
{
	char	buf[8];

	Fake_Reset ();
	memset (buf, 'Z', sizeof(buf));
	Com_sprintf (buf, 6, "%s", "abcdefgh");
	TEST_CHECK (strcmp (buf, "abcde") == 0);
	TEST_CHECK (buf[6] == 'Z' && buf[7] == 'Z');
	TEST_CHECK (strcmp (fake_log, "Com_sprintf: overflow of 8 in 6\n") == 0);
}

static void test_sprintf_size_zero (void)
{
	char	buf[4];

	Fake_Reset ();
	memset (buf, 'Z', sizeof(buf));
	Com_sprintf (buf, 0, "%s", "abc");
	Com_sprintf (buf, -3, "%s", "abc");
	TEST_CHECK (memcmp (buf, "ZZZZ", 4) == 0);
	TEST_CHECK (fake_log[0] == 0);
}

static void test_va_fits (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (va ("%s=%d", "x", 5), "x=5") == 0);
}

static void test_va_cut (void)
{
	static char	big[2001];

	Fake_Reset ();
	memset (big, 'q', sizeof(big) - 1);
	TEST_CHECK (strlen (va ("%s", big)) == 1023);
}

static void test_va_two_calls (void)
{
	char	*first, *second;

	Fake_Reset ();
	first = va ("one");
	second = va ("two");
	TEST_CHECK (first == second);
	TEST_CHECK (strcmp (first, "two") == 0);
}

// lower-cases a copy of `in` and checks the result and that the call returned its argument
static void check_lwr (const char *in, const char *want)
{
	char	buf[64];

	strcpy (buf, in);
	TEST_CHECK (kp_strlwr (buf) == buf);
	TEST_CHECK (strcmp (buf, want) == 0);
	TEST_MSG ("'%s' gave '%s'", in, buf);
}

static void test_lwr_basic (void)
{
	Fake_Reset ();
	check_lwr ("", "");
	check_lwr ("ABC", "abc");
	check_lwr ("MiXed", "mixed");
	check_lwr ("1_2-3 .", "1_2-3 .");
}

static void test_lwr_neighbours (void)
{
	Fake_Reset ();
	check_lwr ("@AZ[", "@az[");
	check_lwr ("`az{", "`az{");
}

static void test_lwr_high_bytes (void)
{
	char	buf[129], copy[129];
	int		i;

	Fake_Reset ();
	for (i = 0 ; i < 128 ; i++)
		buf[i] = (char)(0x80 + i);
	buf[128] = 0;
	memcpy (copy, buf, sizeof(buf));
	kp_strlwr (buf);
	TEST_CHECK (memcmp (buf, copy, sizeof(buf)) == 0);
}

static void test_lwr_in_place (void)
{
	char	buf[] = "ABC";
	char	*r;

	Fake_Reset ();
	r = kp_strlwr (buf);
	TEST_CHECK (r == buf);
	TEST_CHECK (strcmp (buf, "abc") == 0);
}

static void test_path_skip (void)
{
	char	nested[] = "a/b/f.txt";
	char	bare[] = "f";
	char	slash[] = "a/b/";
	char	rooted[] = "/x";
	char	back[] = "a\\b";

	Fake_Reset ();
	TEST_CHECK (COM_SkipPath (bare) == bare);
	TEST_CHECK (COM_SkipPath (nested) == nested + 4);
	TEST_CHECK (COM_SkipPath (slash) == slash + 4);
	TEST_CHECK (COM_SkipPath (rooted) == rooted + 1);
	TEST_CHECK (COM_SkipPath (back) == back);
}

// COM_StripExtension of `in`, as a string
static const char *stripped (char *in)
{
	static char	out[64];

	COM_StripExtension (in, out);
	return out;
}

static void test_path_strip (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (stripped ("abc"), "abc") == 0);
	TEST_CHECK (strcmp (stripped ("a/b.c"), "a/b") == 0);
	TEST_CHECK (strcmp (stripped ("a.b.c"), "a") == 0);
	TEST_CHECK (strcmp (stripped ("a.b/c"), "a") == 0);
	TEST_CHECK (strcmp (stripped (".hidden"), "") == 0);
	TEST_CHECK (strcmp (stripped (""), "") == 0);
}

static void test_path_ext (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (COM_FileExtension ("abc"), "") == 0);
	TEST_CHECK (strcmp (COM_FileExtension ("a.tga"), "tga") == 0);
	TEST_CHECK (strcmp (COM_FileExtension ("a."), "") == 0);
	TEST_CHECK (strcmp (COM_FileExtension ("a.b.c"), "b.c") == 0);
	TEST_CHECK (strcmp (COM_FileExtension ("a.b/c"), "b/c") == 0);
}

static void test_path_ext_cut (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (COM_FileExtension ("a.1234567"), "1234567") == 0);
	TEST_CHECK (strcmp (COM_FileExtension ("a.abcdefghij"), "abcdefg") == 0);
}

// COM_FileBase of `in`, as a string
static const char *base_of (char *in)
{
	static char	out[64];

	memset (out, 'Z', sizeof(out) - 1);
	COM_FileBase (in, out);
	return out;
}

static void test_path_base (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (base_of ("maps/q2dm1.bsp"), "q2dm1") == 0);
	TEST_CHECK (strcmp (base_of ("a/b/model.mdx"), "model") == 0);
	TEST_CHECK (strcmp (base_of ("maps/a.b.c"), "a.b") == 0);
}

// a name with no folder, a name with no extension (the whole name is the base), a base of one character or none
static void test_path_base_edges (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (base_of ("name.ext"), "name") == 0);
	TEST_CHECK (strcmp (base_of ("ab.c"), "ab") == 0);
	TEST_CHECK (strcmp (base_of ("a.b"), "a") == 0);
	TEST_CHECK (strcmp (base_of ("maps/abc"), "abc") == 0);
	TEST_CHECK (strcmp (base_of ("a/b.c"), "b") == 0);
	TEST_CHECK (strcmp (base_of ("a/.c"), "") == 0);
	TEST_CHECK (strcmp (base_of ("a.b/c"), "c") == 0);
	TEST_CHECK (strcmp (base_of (""), "") == 0);
}

// COM_FilePath of `in`, as a string
static const char *dir_of (char *in)
{
	static char	out[64];

	memset (out, 'Z', sizeof(out) - 1);
	COM_FilePath (in, out);
	return out;
}

static void test_path_dir (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (dir_of ("a/b/c.txt"), "a/b") == 0);
	TEST_CHECK (strcmp (dir_of ("a/b"), "a") == 0);
	TEST_CHECK (strcmp (dir_of ("a/"), "a") == 0);
	TEST_CHECK (strcmp (dir_of ("file"), "") == 0);
	TEST_CHECK (strcmp (dir_of ("/x"), "") == 0);
	TEST_CHECK (strcmp (dir_of (""), "") == 0);
}

// COM_DefaultExtension of `path` with ".x", as a string
static const char *defaulted (const char *path)
{
	static char	buf[64];

	strcpy (buf, path);
	COM_DefaultExtension (buf, ".x");
	return buf;
}

static void test_path_default_extension (void)
{
	Fake_Reset ();
	TEST_CHECK (strcmp (defaulted ("maps/q2dm1"), "maps/q2dm1.x") == 0);
	TEST_CHECK (strcmp (defaulted ("q2dm1.bsp"), "q2dm1.bsp") == 0);
	TEST_CHECK (strcmp (defaulted ("maps/q2dm1.bsp"), "maps/q2dm1.bsp") == 0);
	TEST_CHECK (strcmp (defaulted ("a.b/c"), "a.b/c.x") == 0);
	TEST_CHECK (strcmp (defaulted ("a"), "a.x") == 0);
	TEST_CHECK (strcmp (defaulted (".c"), ".c.x") == 0);
}

// an empty path gets the extension; the byte before it, a dot here, is not read as the path's own
static void test_path_default_extension_empty (void)
{
	char	buf[8] = ".";
	char	*path = buf + 1;

	Fake_Reset ();
	TEST_CHECK (strcmp (defaulted (""), ".x") == 0);
	COM_DefaultExtension (path, ".x");
	TEST_CHECK (strcmp (path, ".x") == 0);
}

TEST_LIST = {
	{ "parse_null", test_parse_null },
	{ "parse_blank", test_parse_blank },
	{ "parse_control_separators", test_parse_control_separators },
	{ "parse_comments", test_parse_comments },
	{ "parse_slash_words", test_parse_slash_words },
	{ "parse_word_limit", test_parse_word_limit },
	{ "parse_quoted", test_parse_quoted },
	{ "parse_quoted_unterminated", test_parse_quoted_unterminated },
	{ "parse_quoted_limit", test_parse_quoted_limit },
	{ "parse_quote_in_word", test_parse_quote_in_word },
	{ "parse_high_bytes", test_parse_high_bytes },
	{ "parse_advances", test_parse_advances },
	{ "parse_com_token", test_parse_com_token },
	{ "parse256_null", test_parse256_null },
	{ "parse256_blank_and_comments", test_parse256_blank_and_comments },
	{ "parse256_word_limit", test_parse256_word_limit },
	{ "parse256_quoted", test_parse256_quoted },
	{ "parse256_quoted_limit", test_parse256_quoted_limit },
	{ "parse256_slash_words", test_parse256_slash_words },
	{ "parse256_own_buffer", test_parse256_own_buffer },
	{ "parse256_high_bytes", test_parse256_high_bytes },
	{ "strcasecmp_equal", test_strcasecmp_equal },
	{ "strcasecmp_prefix", test_strcasecmp_prefix },
	{ "strcasecmp_differs", test_strcasecmp_differs },
	{ "strcasecmp_underscore", test_strcasecmp_underscore },
	{ "strncasecmp_limit", test_strncasecmp_limit },
	{ "strncasecmp_not_letters", test_strncasecmp_not_letters },
#ifndef KP_UNIT_REF_COPY
	{ "stricmp_equal", test_stricmp_equal },
	{ "stricmp_sign", test_stricmp_sign },
	{ "stricmp_underscore", test_stricmp_underscore },
#endif
	{ "sprintf_fits", test_sprintf_fits },
	{ "sprintf_exact", test_sprintf_exact },
	{ "sprintf_overflow", test_sprintf_overflow },
	{ "sprintf_size_zero", test_sprintf_size_zero },
	{ "va_fits", test_va_fits },
	{ "va_cut", test_va_cut },
	{ "va_two_calls", test_va_two_calls },
	{ "lwr_basic", test_lwr_basic },
	{ "lwr_neighbours", test_lwr_neighbours },
	{ "lwr_high_bytes", test_lwr_high_bytes },
	{ "lwr_in_place", test_lwr_in_place },
	{ "path_skip", test_path_skip },
	{ "path_strip", test_path_strip },
	{ "path_ext", test_path_ext },
	{ "path_ext_cut", test_path_ext_cut },
	{ "path_base", test_path_base },
	{ "path_base_edges", test_path_base_edges },
	{ "path_dir", test_path_dir },
	{ "path_default_extension", test_path_default_extension },
	{ "path_default_extension_empty", test_path_default_extension_empty },
	{ NULL, NULL }
};
