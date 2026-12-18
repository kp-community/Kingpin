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
// unit tests of the info string functions (game/q_shared.c and its header). The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   Info_ValueForKey    key first, middle, last         "\a\1\b\2\c\3"                          value_positions
//                       key missing; empty string       "\a\1" for "z"; "" for "a"              value_missing
//                       key is a prefix of another      "\ab\1\a\2" for "a" is 2               value_prefix
//                       leading backslash or none       "a\1\b\2" the same as "\a\1\b\2"        value_no_leading_backslash
//                       empty value                     "\a\\b\2" a is ""                       value_empty
//                       two calls keep both results     the first pointer is still valid        value_two_buffers
//                       a third call overwrites the 1st the third pointer is the first          value_third_overwrites
//   Info_RemoveKey      present first, last, then only  the rest is kept in order               remove_positions
//                       present in the middle           "\a\1\c\3" is left                      remove_middle
//                       missing                         unchanged                               remove_missing
//                       key is a prefix of another      removes only the whole key              remove_prefix
//                       key contains '\'                ignored, unchanged                      remove_backslash_key
//   Info_SetValueForKey new key                         "" + a=1 is "\a\1"                      set_new_key
//                       replace an existing key         removed, then appended at the end       set_replace_moves_to_end
//                       empty value                     removes the key, writes nothing         set_empty_value_removes
//                       '\' in key or value             refused, message, unchanged             set_backslash_refused
//                       ';' in key; ';' in value        key refused; value written              set_semicolon
//                       '"' in key or value             refused, message, unchanged             set_quote_refused
//                       key 63 and 64 characters        63 written; 64 refused with message     set_key_length_limit
//                       value 63 and 64 characters      63 written; 64 refused with message     set_value_length_limit
//                       a refusal that follows removal  the old key is removed before the check set_refusal_after_removal
//                       total 511 accepted              strlen(new) + strlen(s) = 511           set_total_511_accepted
//                       total 512 refused               the message, unchanged (engine form)    set_total_512_refused
//                       total 513 refused               the message, unchanged                  set_total_513_refused
//                       high bit, control characters    bit 7 cleared; below 32 and 127 dropped set_characters_filtered
//   Info_Validate       contains '"'; contains ';'      false                                   validate_quote_semicolon
//                       no "skin" key                   false                                   validate_no_skin
//                       skin without '/'                false                                   validate_no_slash
//                       skin starts with '/'            false                                   validate_leading_slash
//                       last part 11, 10, 12 characters true; false; false                      validate_last_part_length
//                       two slashes, valid last part    true                                    validate_two_slashes
//
// The renderer's copy (ref_gl/q_shared.c) is tested with this file too (KP_UNIT_REF_COPY). Its Info_SetValueForKey refuses
// only above 512, so a total of 512 writes one byte past the end of the string; that check is not run on that copy.
#include "acutest.h"
#include "fakes.h"

#define SKIN_OK	"male_thug/018 016 010"

static int same (const char *a, const char *b)
{
	return !strcmp (a, b);
}

static int logged (const char *text)
{
	return strstr (fake_log, text) != NULL;
}

// `n` copies of `c`, as text
static char *fill (char *dest, char c, int n)
{
	memset (dest, c, n);
	dest[n] = 0;
	return dest;
}

// an info string of exactly `length` characters: the key "p" and a value of x
static void make_info (char *s, int length)
{
	strcpy (s, "\\p\\");
	fill (s + 3, 'x', length - 3);
}

// Info_SetValueForKey with a refusal expected: the string is unchanged and `message` is logged
static int set_refused (const char *before, char *key, char *value, const char *message)
{
	char	s[512];

	strcpy (s, before);
	Fake_Reset ();
	Info_SetValueForKey (s, key, value);
	return same (s, before) && logged (message);
}

static void test_value_positions (void)
{
	char	s[] = "\\a\\1\\b\\2\\c\\3";

	Fake_Reset ();
	TEST_CHECK (same (Info_ValueForKey (s, "a"), "1"));
	TEST_CHECK (same (Info_ValueForKey (s, "b"), "2"));
	TEST_CHECK (same (Info_ValueForKey (s, "c"), "3"));
}

static void test_value_missing (void)
{
	char	s[] = "\\a\\1";
	char	empty[] = "";

	Fake_Reset ();
	TEST_CHECK (same (Info_ValueForKey (s, "z"), ""));
	TEST_CHECK (same (Info_ValueForKey (empty, "a"), ""));
}

static void test_value_prefix (void)
{
	char	s[] = "\\ab\\1\\a\\2";

	Fake_Reset ();
	TEST_CHECK (same (Info_ValueForKey (s, "a"), "2"));
	TEST_CHECK (same (Info_ValueForKey (s, "ab"), "1"));
	TEST_CHECK (same (Info_ValueForKey (s, "abc"), ""));
}

static void test_value_no_leading_backslash (void)
{
	char	s[] = "a\\1\\b\\2";

	Fake_Reset ();
	TEST_CHECK (same (Info_ValueForKey (s, "a"), "1"));
	TEST_CHECK (same (Info_ValueForKey (s, "b"), "2"));
}

static void test_value_empty (void)
{
	char	s[] = "\\a\\\\b\\2";

	Fake_Reset ();
	TEST_CHECK (same (Info_ValueForKey (s, "a"), ""));
	TEST_CHECK (same (Info_ValueForKey (s, "b"), "2"));
}

static void test_value_two_buffers (void)
{
	char	s[] = "\\a\\one\\b\\two";
	char	*first, *second;

	Fake_Reset ();
	first = Info_ValueForKey (s, "a");
	second = Info_ValueForKey (s, "b");
	TEST_CHECK (first != second);
	TEST_CHECK (same (first, "one"));
	TEST_CHECK (same (second, "two"));
}

static void test_value_third_overwrites (void)
{
	char	s[] = "\\a\\one\\b\\two\\c\\three";
	char	*first, *second, *third;

	Fake_Reset ();
	first = Info_ValueForKey (s, "a");
	second = Info_ValueForKey (s, "b");
	third = Info_ValueForKey (s, "c");
	TEST_CHECK (third == first);
	TEST_CHECK (same (first, "three"));
	TEST_CHECK (same (second, "two"));
}

static void test_remove_positions (void)
{
	char	s[] = "\\a\\1\\b\\2\\c\\3";

	Fake_Reset ();
	Info_RemoveKey (s, "a");
	TEST_CHECK (same (s, "\\b\\2\\c\\3"));
	Info_RemoveKey (s, "c");
	TEST_CHECK (same (s, "\\b\\2"));
	Info_RemoveKey (s, "b");
	TEST_CHECK (same (s, ""));
}

static void test_remove_middle (void)
{
	char	s[] = "\\a\\1\\b\\2\\c\\3";

	Fake_Reset ();
	Info_RemoveKey (s, "b");
	TEST_CHECK (same (s, "\\a\\1\\c\\3"));
}

static void test_remove_missing (void)
{
	char	s[] = "\\a\\1\\b\\2";

	Fake_Reset ();
	Info_RemoveKey (s, "z");
	TEST_CHECK (same (s, "\\a\\1\\b\\2"));
}

static void test_remove_prefix (void)
{
	char	s[] = "\\ab\\1\\a\\2";

	Fake_Reset ();
	Info_RemoveKey (s, "a");
	TEST_CHECK (same (s, "\\ab\\1"));
}

static void test_remove_backslash_key (void)
{
	char	s[] = "\\a\\1\\b\\2";

	Fake_Reset ();
	Info_RemoveKey (s, "a\\1");
	TEST_CHECK (same (s, "\\a\\1\\b\\2"));
	TEST_CHECK (fake_log[0] == 0);
}

static void test_set_new_key (void)
{
	char	s[512] = "";

	Fake_Reset ();
	Info_SetValueForKey (s, "a", "1");
	TEST_CHECK (same (s, "\\a\\1"));
	Info_SetValueForKey (s, "b", "2");
	TEST_CHECK (same (s, "\\a\\1\\b\\2"));
	TEST_CHECK (fake_log[0] == 0);
}

static void test_set_replace_moves_to_end (void)
{
	char	s[512] = "\\a\\1\\b\\2\\c\\3";

	Fake_Reset ();
	Info_SetValueForKey (s, "a", "9");
	TEST_CHECK (same (s, "\\b\\2\\c\\3\\a\\9"));
}

static void test_set_empty_value_removes (void)
{
	char	s[512] = "\\a\\1\\b\\2";

	Fake_Reset ();
	Info_SetValueForKey (s, "a", "");
	TEST_CHECK (same (s, "\\b\\2"));
	Info_SetValueForKey (s, "zz", "");
	TEST_CHECK (same (s, "\\b\\2"));
	TEST_CHECK (fake_log[0] == 0);
}

static void test_set_backslash_refused (void)
{
	TEST_CHECK (set_refused ("\\a\\1", "k\\x", "v", "Can't use keys or values with a \\"));
	TEST_CHECK (set_refused ("\\a\\1", "k", "v\\x", "Can't use keys or values with a \\"));
}

static void test_set_semicolon (void)
{
	char	s[512] = "";

	TEST_CHECK (set_refused ("\\a\\1", "k;", "v", "semicolon"));
	Fake_Reset ();
	Info_SetValueForKey (s, "k", "v;w");
	TEST_CHECK (same (s, "\\k\\v;w"));
}

static void test_set_quote_refused (void)
{
	TEST_CHECK (set_refused ("\\a\\1", "k\"", "v", "Can't use keys or values with a \""));
	TEST_CHECK (set_refused ("\\a\\1", "k", "v\"", "Can't use keys or values with a \""));
}

static void test_set_key_length_limit (void)
{
	char	s[512] = "";
	char	key[80];

	Fake_Reset ();
	Info_SetValueForKey (s, fill (key, 'k', 63), "v");
	TEST_CHECK (s[0] == '\\' && strlen (s) == 1 + 63 + 1 + 1);
	TEST_CHECK (fake_log[0] == 0);
	TEST_CHECK (set_refused ("\\a\\1", fill (key, 'k', 64), "v", "Keys and values must be < 64 characters.\n"));
}

static void test_set_value_length_limit (void)
{
	char	s[512] = "";
	char	value[80];

	Fake_Reset ();
	Info_SetValueForKey (s, "k", fill (value, 'v', 63));
	TEST_CHECK (strlen (s) == 1 + 1 + 1 + 63);
	TEST_CHECK (fake_log[0] == 0);
	TEST_CHECK (set_refused ("\\a\\1", "k", fill (value, 'v', 64), "Keys and values must be < 64 characters.\n"));
}

// the old key is removed before the length check, so a refusal for length still loses it
static void test_set_refusal_after_removal (void)
{
	char	s[512];
	char	value[16];
	char	filler[512];

	make_info (filler, 506);
	strcpy (s, filler);
	strcat (s, "\\k\\1");
	Fake_Reset ();
	Info_SetValueForKey (s, "k", fill (value, 'v', 5));
	TEST_CHECK (logged ("Info string length exceeded"));
	TEST_CHECK (same (s, filler));
}

static void test_set_total_511_accepted (void)
{
	char	s[512];

	make_info (s, 507);
	Fake_Reset ();
	Info_SetValueForKey (s, "k", "v");
	TEST_CHECK (strlen (s) == 511);
	TEST_CHECK (same (s + 507, "\\k\\v"));
	TEST_CHECK (fake_log[0] == 0);
}

// the renderer's copy accepts this one and writes a byte past the end of the string
#ifndef KP_UNIT_REF_COPY	// differs until Info_SetValueForKey converges
static void test_set_total_512_refused (void)
{
	char	s[512];

	make_info (s, 508);
	TEST_CHECK (set_refused (s, "k", "v", "Info string length exceeded\n"));
}
#endif

static void test_set_total_513_refused (void)
{
	char	s[512];

	make_info (s, 509);
	TEST_CHECK (set_refused (s, "k", "v", "Info string length exceeded\n"));
}

static void test_set_characters_filtered (void)
{
	char	s[512] = "";

	Fake_Reset ();
	Info_SetValueForKey (s, "a", "x\x01y\x7f" "z");	// controls and DEL are dropped
	TEST_CHECK (same (s, "\\a\\xyz"));
	Info_SetValueForKey (s, "b", "p\xe9q\x80r\xa0s");	// bit 7 is cleared: 0xe9 is 'i', 0x80 is dropped, 0xa0 is a space
	TEST_CHECK (same (s, "\\a\\xyz\\b\\piqr s"));
}

static void test_validate_quote_semicolon (void)
{
	char	quote[] = "\\skin\\" SKIN_OK "\\n\\a\"b";
	char	semi[] = "\\skin\\" SKIN_OK "\\n\\a;b";

	Fake_Reset ();
	TEST_CHECK (!Info_Validate (quote));
	TEST_CHECK (!Info_Validate (semi));
}

static void test_validate_no_skin (void)
{
	char	s[] = "\\name\\player";
	char	empty[] = "";

	Fake_Reset ();
	TEST_CHECK (!Info_Validate (s));
	TEST_CHECK (!Info_Validate (empty));
}

static void test_validate_no_slash (void)
{
	char	s[] = "\\skin\\male_thug_018 016 010";

	Fake_Reset ();
	TEST_CHECK (!Info_Validate (s));
}

static void test_validate_leading_slash (void)
{
	char	s[] = "\\skin\\/018 016 010";

	Fake_Reset ();
	TEST_CHECK (!Info_Validate (s));
}

static void test_validate_last_part_length (void)
{
	char	ok[] = "\\skin\\" SKIN_OK;
	char	ten[] = "\\skin\\male_thug/018 016 01";
	char	twelve[] = "\\skin\\male_thug/018 016 0101";

	Fake_Reset ();
	TEST_CHECK (Info_Validate (ok));
	TEST_CHECK (!Info_Validate (ten));
	TEST_CHECK (!Info_Validate (twelve));
}

static void test_validate_two_slashes (void)
{
	char	s[] = "\\skin\\male/thug/018 016 010";

	Fake_Reset ();
	TEST_CHECK (Info_Validate (s));
}

TEST_LIST = {
	{ "value_positions", test_value_positions },
	{ "value_missing", test_value_missing },
	{ "value_prefix", test_value_prefix },
	{ "value_no_leading_backslash", test_value_no_leading_backslash },
	{ "value_empty", test_value_empty },
	{ "value_two_buffers", test_value_two_buffers },
	{ "value_third_overwrites", test_value_third_overwrites },
	{ "remove_positions", test_remove_positions },
	{ "remove_middle", test_remove_middle },
	{ "remove_missing", test_remove_missing },
	{ "remove_prefix", test_remove_prefix },
	{ "remove_backslash_key", test_remove_backslash_key },
	{ "set_new_key", test_set_new_key },
	{ "set_replace_moves_to_end", test_set_replace_moves_to_end },
	{ "set_empty_value_removes", test_set_empty_value_removes },
	{ "set_backslash_refused", test_set_backslash_refused },
	{ "set_semicolon", test_set_semicolon },
	{ "set_quote_refused", test_set_quote_refused },
	{ "set_key_length_limit", test_set_key_length_limit },
	{ "set_value_length_limit", test_set_value_length_limit },
	{ "set_refusal_after_removal", test_set_refusal_after_removal },
	{ "set_total_511_accepted", test_set_total_511_accepted },
#ifndef KP_UNIT_REF_COPY	// differs until Info_SetValueForKey converges
	{ "set_total_512_refused", test_set_total_512_refused },
#endif
	{ "set_total_513_refused", test_set_total_513_refused },
	{ "set_characters_filtered", test_set_characters_filtered },
	{ "validate_quote_semicolon", test_validate_quote_semicolon },
	{ "validate_no_skin", test_validate_no_skin },
	{ "validate_no_slash", test_validate_no_slash },
	{ "validate_leading_slash", test_validate_leading_slash },
	{ "validate_last_part_length", test_validate_last_part_length },
	{ "validate_two_slashes", test_validate_two_slashes },
	{ NULL, NULL }
};
