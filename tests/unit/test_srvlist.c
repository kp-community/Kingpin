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
// unit tests of the master server's side of the server list parser (client/cl_srvlist.c): the list reply, the challenge and its
// answer, the two requests, the host and port of the master's name and the text of the saved list. The expectations are written by hand
#include <stdio.h>
#include <string.h>
#include "acutest.h"
#include "../../client/cl_srvlist.h"

// what the parser reported, in order
#define MAX_REPORTS	32

static struct
{
	int		count;
	int		line[MAX_REPORTS];
	char	msg[MAX_REPORTS][256];
} rep;

static void report (void *ctx, int line, const char *msg)
{
	(void)ctx;
	if (rep.count < MAX_REPORTS)
	{
		rep.line[rep.count] = line;
		snprintf (rep.msg[rep.count], sizeof(rep.msg[0]), "%s", msg);
	}
	rep.count++;
}

static int reported (int i, int line, const char *part)
{
	return i < rep.count && rep.line[i] == line && strstr (rep.msg[i], part) != NULL;
}

// parses a reply written as a C string (it holds no zero byte)
static int parse (const char *reply, srvl_entry_t *out, int maxout, int *total, int *final)
{
	memset (&rep, 0, sizeof(rep));
	return SRVL_MasterParseList (reply, (int)strlen (reply), out, maxout, total, final, report, NULL);
}

// ---- SRVL_MasterParseList ----

static void test_list_two_addresses (void)
{
	srvl_entry_t	e[4];
	int				n, total, final;

	n = parse ("\\ip\\1.2.3.4:31500\\ip\\5.6.7.8:31501\\final\\", e, 4, &total, &final);
	TEST_CHECK (n == 2 && total == 2 && final == 1 && rep.count == 0);
	TEST_CHECK (!strcmp (e[0].text, "1.2.3.4:31500") && !strcmp (e[1].text, "5.6.7.8:31501"));
	TEST_CHECK (e[0].line == 1 && e[1].line == 2);
}

static void test_list_start (void)
{
	srvl_entry_t	e[2];
	int				total = 7, final = 7;

	TEST_CHECK (parse ("", e, 2, &total, &final) == 0 && total == 0 && final == 0);
	TEST_CHECK (reported (0, 0, "does not start with a backslash"));
	TEST_CHECK (parse ("ip\\1.2.3.4:5\\final\\", e, 2, &total, &final) == 0 && reported (0, 0, "does not start with a backslash"));
	TEST_CHECK (parse ("\\", e, 2, &total, &final) == 0 && reported (0, 0, "does not start with a backslash"));
	TEST_CHECK (SRVL_MasterParseList (NULL, 5, e, 2, &total, &final, NULL, NULL) == 0);
	TEST_CHECK (SRVL_MasterParseList ("\\ip\\1.2.3.4:5", 13, e, 2, NULL, NULL, NULL, NULL) == 1);	// no counters wanted, no reports wanted
}

static void test_list_keys (void)
{
	srvl_entry_t	e[4];
	int				n, total, final;

	n = parse ("\\queryid\\1.1\\ip\\1.2.3.4:5\\gamename\\kingpin\\IP\\5.6.7.8:9\\final\\", e, 4, &total, &final);
	TEST_CHECK (n == 2 && total == 2 && final == 1 && rep.count == 0);
	TEST_CHECK (e[0].line == 2 && e[1].line == 4);		// the number of the key and value pair

	n = parse ("\\ip\\1.2.3.4:5\\FINAL\\\\ip\\5.6.7.8:9", e, 4, &total, &final);
	TEST_CHECK (n == 1 && final == 1);		// the end is the key final, in any case, and nothing after it is read
}

static void test_list_without_final (void)
{
	srvl_entry_t	e[4];
	int				final;

	TEST_CHECK (parse ("\\ip\\1.2.3.4:5", e, 4, NULL, &final) == 1 && final == 0);
	TEST_CHECK (parse ("\\ip\\1.2.3.4:5\\", e, 4, NULL, &final) == 1 && final == 0);
	TEST_CHECK (parse ("\\ip\\1.2.3.4:5\\ip\\5.6.7.8:9\\fin", e, 4, NULL, &final) == 2 && final == 0);
}

static void test_list_cap (void)
{
	srvl_entry_t	e[2];
	int				n, total;

	n = parse ("\\ip\\1.1.1.1:1\\ip\\2.2.2.2:2\\ip\\3.3.3.3:3\\final\\", e, 2, &total, NULL);
	TEST_CHECK (n == 2 && total == 3);
	TEST_CHECK (!strcmp (e[1].text, "2.2.2.2:2"));
	n = parse ("\\ip\\1.1.1.1:1\\final\\", e, 0, &total, NULL);
	TEST_CHECK (n == 0 && total == 1);
}

static void test_list_repeat (void)
{
	srvl_entry_t	e[4];
	int				n, total;

	n = parse ("\\ip\\1.2.3.4:5\\ip\\1.2.3.4:5\\ip\\1.2.3.4:6\\final\\", e, 4, &total, NULL);
	TEST_CHECK (n == 2 && total == 2 && rep.count == 1);
	TEST_CHECK (reported (0, 2, "repeated address"));
}

static void test_list_empty_value (void)
{
	srvl_entry_t	e[4];
	int				n;

	n = parse ("\\ip\\\\ip\\1.2.3.4:5\\final\\", e, 4, NULL, NULL);
	TEST_CHECK (n == 1 && rep.count == 1 && reported (0, 1, "address missing or too long"));
	n = parse ("\\ip", e, 4, NULL, NULL);
	TEST_CHECK (n == 0 && reported (0, 1, "address missing or too long"));
}

static void test_list_long_value (void)
{
	srvl_entry_t	e[2];
	char			reply[256], big[128];
	int				n;

	// a value of 72 characters or more is more than an entry holds, whatever it is
	memset (big, '1', sizeof(big));
	big[100] = 0;
	snprintf (reply, sizeof(reply), "\\ip\\%s\\ip\\1.2.3.4:5\\final\\", big);
	n = parse (reply, e, 2, NULL, NULL);
	TEST_CHECK (n == 1 && rep.count == 1 && reported (0, 1, "address missing or too long"));
	TEST_CHECK (!strcmp (e[0].text, "1.2.3.4:5"));
	big[72] = 0;
	snprintf (reply, sizeof(reply), "\\ip\\%s\\final\\", big);
	TEST_CHECK (parse (reply, e, 2, NULL, NULL) == 0 && reported (0, 1, "address missing or too long"));
}

// an address that does not fit an entry is refused, and nothing is written past the entry (the canary after it is the proof)
static void test_list_long_address (void)
{
	static const int	sizes[] = { 64, 71 };
	int					i, j;

	for (i = 0 ; i < 2 ; i++)
	{
		struct
		{
			srvl_entry_t	e[1];
			char			after[16];
		}		out;
		char	reply[256], addr[96];
		int		n;

		memset (&out, 0, sizeof(out));
		memset (out.after, 0x5A, sizeof(out.after));
		snprintf (addr, sizeof(addr), "%.*s:31500", sizes[i] - 6, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
		TEST_CHECK ((int)strlen (addr) == sizes[i]);
		snprintf (reply, sizeof(reply), "\\ip\\%s\\final\\", addr);
		n = parse (reply, out.e, 1, NULL, NULL);
		TEST_CHECK (n == 0 && rep.count == 1 && reported (0, 1, "address missing or too long"));
		for (j = 0 ; j < (int)sizeof(out.after) ; j++)
			TEST_CHECK (out.after[j] == 0x5A);
		TEST_MSG ("%d characters", sizes[i]);
	}
}

// the list holds IPv4 addresses with a port: a host name would be looked up when the list is searched
static void test_list_ipv4_only (void)
{
	srvl_entry_t	e[4];
	char			reply[256];
	int				n;

	snprintf (reply, sizeof(reply), "\\ip\\ok.example.com:31500\\ip\\1.2.3.4:31500\\ip\\1a.example:5\\ip\\%.*s:5\\final\\", 63 - 2, "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnop");
	n = parse (reply, e, 4, NULL, NULL);
	TEST_CHECK (n == 1 && !strcmp (e[0].text, "1.2.3.4:31500") && e[0].line == 2);
	TEST_CHECK (rep.count == 3);
	TEST_CHECK (reported (0, 1, "a host name, not an IPv4 address"));
	TEST_CHECK (reported (1, 3, "a host name, not an IPv4 address"));
	TEST_CHECK (reported (2, 4, "a host name, not an IPv4 address"));
}

static void test_list_key_too_long (void)
{
	srvl_entry_t	e[2];
	int				n;

	n = parse ("\\ip\\1.2.3.4:5\\abcdefghijklmnopqrstuvwx\\1\\ip\\5.6.7.8:9\\final\\", e, 2, NULL, NULL);
	TEST_CHECK (n == 1 && rep.count == 1 && reported (0, 2, "key too long"));
}

// the shapes of an IPv4 address and a port, one entry each
static void test_list_ipv4_shapes (void)
{
	static const struct
	{
		const char	*addr;
		const char	*why;		// NULL: valid
	} t[] = {
		{ "0.0.0.0:1", NULL },
		{ "255.255.255.255:65535", NULL },
		{ "1.2.3.4:31500", NULL },
		{ "1.2.3:5", "not a valid IPv4 address" },
		{ "1.2.3.4.5:5", "not a valid IPv4 address" },
		{ "256.1.1.1:5", "not a valid IPv4 address" },
		{ "1.2.3.1000:5", "not a valid IPv4 address" },
		{ "1..2.3:5", "empty part in the host name" },
		{ ".1.2.3:5", "empty part in the host name" },
		{ "1.2.3.4.:5", "empty part in the host name" },
		{ "::1:5", "more than one ':'" },
		{ ":5", "no host before the ':'" },
		{ "1.2.3.4", "no port" },
		{ "1.2.3.4:", "empty port after the ':'" },
		{ "1.2.3.4:0", "out of range" },
		{ "1.2.3.4:65536", "out of range" },
		{ "1.2.3.4:123456", "out of range" },
		{ "1.2.3.4:5x", "the port is not a number" },
		{ "1.2.3.4:-5", "the port is not a number" },
		{ "1.2.3.4 :5", "not an address" },
		{ "1.2.3.4:5\xC3\xA9", "the port is not a number" },
	};
	int		i;

	for (i = 0 ; i < (int)(sizeof(t) / sizeof(t[0])) ; i++)
	{
		srvl_entry_t	e[1];
		char			reply[128];
		int				n;

		snprintf (reply, sizeof(reply), "\\ip\\%s\\final\\", t[i].addr);
		n = parse (reply, e, 1, NULL, NULL);
		if (!t[i].why)
			TEST_CHECK (n == 1 && rep.count == 0 && !strcmp (e[0].text, t[i].addr));
		else
			TEST_CHECK (n == 0 && rep.count == 1 && reported (0, 1, t[i].why));
		TEST_MSG ("%s", t[i].addr);
	}
}

static void test_list_zero_byte (void)
{
	static const char	reply[] = "\\ip\\1.2.3.4:5\\ip\\5.6.7.\0" "8:9\\ip\\9.9.9.9:9\\final\\";
	srvl_entry_t		e[4];
	int					n;

	// the length is the reply's, not the text's: a zero byte ends the address it is in
	memset (&rep, 0, sizeof(rep));
	n = SRVL_MasterParseList (reply, (int)sizeof(reply) - 1, e, 4, NULL, NULL, report, NULL);
	TEST_CHECK (n == 2 && rep.count == 1 && reported (0, 2, "empty part in the host name"));
	TEST_CHECK (!strcmp (e[1].text, "9.9.9.9:9"));
}

static void test_list_line_numbers (void)
{
	srvl_entry_t	e[4];
	int				n;

	n = parse ("\\ip\\1.1.1.1:1\\queryid\\1.1\\ip\\bad\\ip\\2.2.2.2:2\\final\\", e, 4, NULL, NULL);
	TEST_CHECK (n == 2 && e[0].line == 1 && e[1].line == 4 && reported (0, 3, "no port"));
}

// ---- SRVL_MasterChallenge ----

static int challenge (const char *greeting, char *out, int outsize)
{
	return SRVL_MasterChallenge (greeting, (int)strlen (greeting), out, outsize);
}

static void test_challenge_found (void)
{
	char	ch[16];

	TEST_CHECK (challenge ("\\basic\\\\secure\\TXKOAT", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXKOAT"));
	TEST_CHECK (challenge ("\\basic\\\\secure\\TXKOAT\\final\\", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXKOAT"));
	TEST_CHECK (challenge ("\\basic\\\\SECURE\\abcdef", ch, sizeof(ch)) == 1 && !strcmp (ch, "abcdef"));
	TEST_CHECK (challenge ("xx\\secure\\Ab1Cd2\\more", ch, sizeof(ch)) == 1 && !strcmp (ch, "Ab1Cd2"));
}

static void test_challenge_absent (void)
{
	char	ch[16];

	TEST_CHECK (!challenge ("", ch, sizeof(ch)));
	TEST_CHECK (!challenge ("\\basic\\", ch, sizeof(ch)));
	TEST_CHECK (!challenge ("\\basic\\\\secure\\", ch, sizeof(ch)));
	TEST_CHECK (!challenge ("\\basic\\\\secure\\\\final\\", ch, sizeof(ch)));
	TEST_CHECK (!challenge ("\\basic\\\\other\\TXKOAT", ch, sizeof(ch)));
	TEST_CHECK (!SRVL_MasterChallenge (NULL, 20, ch, sizeof(ch)));
}

static void test_challenge_stops_at_a_non_letter (void)
{
	char	ch[16];

	TEST_CHECK (challenge ("\\secure\\TXK-OAT", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXK"));
	TEST_CHECK (challenge ("\\secure\\TXK OAT", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXK"));
}

// letters that run to the end of the data may be the start of a longer challenge: they are the challenge once there are six, or
// once something follows them
static void test_challenge_at_the_end (void)
{
	char	ch[16];

	TEST_CHECK (!challenge ("\\basic\\\\secure\\TXK", ch, sizeof(ch)));
	TEST_CHECK (!challenge ("\\basic\\\\secure\\TXKOA", ch, sizeof(ch)));
	TEST_CHECK (challenge ("\\basic\\\\secure\\TXKOAT", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXKOAT"));
	TEST_CHECK (challenge ("\\basic\\\\secure\\TXK\\", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXK"));
	TEST_CHECK (challenge ("\\basic\\\\secure\\TXKOA\\", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXKOA"));
}

static void test_challenge_room (void)
{
	char	ch[4];

	TEST_CHECK (challenge ("\\secure\\TXKOAT\\", ch, sizeof(ch)) == 1 && !strcmp (ch, "TXK"));		// what fits
	{
		char	big[80];

		TEST_CHECK (challenge ("\\secure\\" "0123456789012345678901234567890123456789012345678901234567890123456789\\", big, sizeof(big)) == 1 && strlen (big) == 65);
	}
}

// ---- SRVL_GSSecKey ----

static void test_seckey_observed (void)
{
	char	val[16];

	TEST_CHECK (SRVL_GSSecKey (val, sizeof(val), "TXKOAT", "QFWxY2") == 8 && !strcmp (val, "wwke+FSs"));
	TEST_CHECK (SRVL_GSSecKey (val, sizeof(val), "ABCDEFG", "QFWxY2") == 12 && strlen (val) == 12);
}

static void test_seckey_refused (void)
{
	char	val[16];

	TEST_CHECK (SRVL_GSSecKey (val, 8, "TXKOAT", "QFWxY2") == 0 && !val[0]);		// room for 7 and a terminator, 9 needed
	TEST_CHECK (SRVL_GSSecKey (val, 9, "TXKOAT", "QFWxY2") == 8);
	TEST_CHECK (SRVL_GSSecKey (val, sizeof(val), "", "QFWxY2") == 0);
	TEST_CHECK (SRVL_GSSecKey (val, sizeof(val), "TXKOAT", "") == 0);
}

static void test_seckey_lengths (void)
{
	char	big[128], ch[80];

	memset (ch, 'k', sizeof(ch));
	ch[65] = 0;
	TEST_CHECK (SRVL_GSSecKey (big, sizeof(big), ch, "QFWxY2") == 88);
	ch[65] = 'k';
	ch[66] = 0;
	TEST_CHECK (SRVL_GSSecKey (big, sizeof(big), ch, "QFWxY2") == 0);
}

// ---- the requests ----

static void test_hello_and_query (void)
{
	char	out[200];
	int		n;

	n = SRVL_MasterHello (out, sizeof(out), "kingpin", "1.22", "wwke+FSs");
	TEST_CHECK (n == (int)strlen (out) && !strcmp (out, "\\gamename\\kingpin\\gamever\\1.22\\location\\0\\validate\\wwke+FSs\\final\\"));
	TEST_CHECK (SRVL_MasterHello (out, n + 1, "kingpin", "1.22", "wwke+FSs") == n);
	TEST_CHECK (SRVL_MasterHello (out, n, "kingpin", "1.22", "wwke+FSs") == -1);

	n = SRVL_MasterListQuery (out, sizeof(out), "kingpin");
	TEST_CHECK (n == (int)strlen (out) && !strcmp (out, "\\list\\\\gamename\\kingpin\\final\\"));
	TEST_CHECK (SRVL_MasterListQuery (out, n + 1, "kingpin") == n);
	TEST_CHECK (SRVL_MasterListQuery (out, n, "kingpin") == -1);
}

// ---- SRVL_SplitHostPort ----

static void test_split_host_port (void)
{
	char	host[32];
	int		port;

	TEST_CHECK (SRVL_SplitHostPort ("m.example.com", host, sizeof(host), &port, 28900) && !strcmp (host, "m.example.com") && port == 28900);
	TEST_CHECK (SRVL_SplitHostPort ("m.example.com:123", host, sizeof(host), &port, 28900) && !strcmp (host, "m.example.com") && port == 123);
	TEST_CHECK (SRVL_SplitHostPort ("1.2.3.4:65535", host, sizeof(host), &port, 28900) && !strcmp (host, "1.2.3.4") && port == 65535);
	TEST_CHECK (SRVL_SplitHostPort ("a_b-c.d", host, sizeof(host), &port, 7) && port == 7);
}

static void test_split_host_port_refused (void)
{
	char	host[16];
	int		port;

	TEST_CHECK (!SRVL_SplitHostPort ("", host, sizeof(host), &port, 28900) && port == 28900);
	TEST_CHECK (!SRVL_SplitHostPort (NULL, host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort (":5", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("host:", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("host:0", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("host:65536", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("host:123456", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("host:12a", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("ho st", host, sizeof(host), &port, 28900));
	TEST_CHECK (!SRVL_SplitHostPort ("0123456789abcdef", host, sizeof(host), &port, 28900));		// 16 characters, 16 bytes of room
	TEST_CHECK (SRVL_SplitHostPort ("0123456789abcde", host, sizeof(host), &port, 28900));
}

// ---- SRVL_FormatList ----

static void test_format_list (void)
{
	srvl_entry_t	e[2];
	char			out[512];
	int				n, full;

	snprintf (e[0].text, sizeof(e[0].text), "1.2.3.4:5");
	snprintf (e[1].text, sizeof(e[1].text), "5.6.7.8:9");
	n = SRVL_FormatList (out, sizeof(out), e, 2, "m.example.com");
	TEST_CHECK (n == (int)strlen (out));
	TEST_CHECK (strstr (out, "// servers.txt: the live server list from m.example.com, written") == out);
	TEST_CHECK (strstr (out, "1.2.3.4:5\n5.6.7.8:9\n") != NULL && !strcmp (out + n - 20, "1.2.3.4:5\n5.6.7.8:9\n"));
	full = n;
	TEST_CHECK (SRVL_FormatList (out, full + 1, e, 2, "m.example.com") == full);
	TEST_CHECK (SRVL_FormatList (out, full, e, 2, "m.example.com") == -1);
	n = SRVL_FormatList (out, sizeof(out), e, 0, "m.example.com");
	TEST_CHECK (n == full - 20 && out[n - 1] == '\n');
}

TEST_LIST = {
	{ "list_two_addresses", test_list_two_addresses },
	{ "list_start", test_list_start },
	{ "list_keys", test_list_keys },
	{ "list_without_final", test_list_without_final },
	{ "list_cap", test_list_cap },
	{ "list_repeat", test_list_repeat },
	{ "list_empty_value", test_list_empty_value },
	{ "list_long_value", test_list_long_value },
	{ "list_long_address", test_list_long_address },
	{ "list_ipv4_only", test_list_ipv4_only },
	{ "list_key_too_long", test_list_key_too_long },
	{ "list_ipv4_shapes", test_list_ipv4_shapes },
	{ "list_zero_byte", test_list_zero_byte },
	{ "list_line_numbers", test_list_line_numbers },
	{ "challenge_found", test_challenge_found },
	{ "challenge_absent", test_challenge_absent },
	{ "challenge_stops_at_a_non_letter", test_challenge_stops_at_a_non_letter },
	{ "challenge_at_the_end", test_challenge_at_the_end },
	{ "challenge_room", test_challenge_room },
	{ "seckey_observed", test_seckey_observed },
	{ "seckey_refused", test_seckey_refused },
	{ "seckey_lengths", test_seckey_lengths },
	{ "hello_and_query", test_hello_and_query },
	{ "split_host_port", test_split_host_port },
	{ "split_host_port_refused", test_split_host_port_refused },
	{ "format_list", test_format_list },
	{ NULL, NULL }
};
