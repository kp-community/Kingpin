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
// unit tests of the master server query (client/cl_master.c): the exchange with the master runs against a scripted peer on a clock
// the test controls (fake_tcp.c), with no socket, thread or real time. The master is always m.example.com
#include <stdio.h>
#include <string.h>
#include "acutest.h"
#include "../../client/cl_master.h"
#include "../../client/cl_srvlist.h"
#include "../../client/cl_sys.h"
#include "fake_tcp.h"

#define GREETING	"\\basic\\\\secure\\TXKOAT"
#define HELLO		"\\gamename\\kingpin\\gamever\\1.22\\location\\0\\validate\\wwke+FSs\\final\\"
#define QUERY		"\\list\\\\gamename\\kingpin\\final\\"
#define LIST		"\\ip\\1.2.3.4:31500\\ip\\5.6.7.8:31501\\final\\"
#define START		1000u			// the clock at the start of a test

#define STEP(kind, delay, text)		{ kind, delay, text, (int)sizeof(text) - 1 }
#define DATA(delay, text)			STEP (FAKE_TCP_DATA, delay, text)
#define CLOSE(delay)				{ FAKE_TCP_CLOSE, delay, NULL, 0 }
#define ERROR_(delay)				{ FAKE_TCP_ERROR, delay, NULL, 0 }
#define COUNT(steps)				((int)(sizeof(steps) / sizeof((steps)[0])))

static char		err[200];
static const char	*data;
static int		len;

// the scripted exchange to the master spec, with the thread run at once; returns what CL_MasterResult did
static int exchange (const char *spec, const fake_tcp_step_t *steps, int count)
{
	Fake_TcpPeer (steps, count);
	if (!CL_MasterStart (spec, "1.22"))
		return 99;
	err[0] = 0;
	data = NULL;
	len = -1;
	return CL_MasterResult (&data, &len, err, sizeof(err));
}

static void open_test (void)
{
	Fake_TcpReset (START);
}

// the answer is read: the query is idle again
static void finish (int result)
{
	if (result == 1)
		CL_MasterDone ();
	TEST_CHECK (CL_MasterResult (&data, &len, err, sizeof(err)) == 0);
}

static void test_exchange_ok (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (20, LIST) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1);
	TEST_CHECK (len == (int)strlen (LIST) && !memcmp (data, LIST, len) && data[len] == 0);
	TEST_CHECK (fake_tcp_sentlen == (int)strlen (HELLO QUERY) && !memcmp (fake_tcp_sent, HELLO QUERY, fake_tcp_sentlen));
	TEST_CHECK (!strcmp (fake_tcp_host, "m.example.com") && fake_tcp_port == SRVL_MASTER_PORT && fake_tcp_connect_ms == 6000);
	TEST_CHECK (fake_tcp_connects == 1 && fake_tcp_closes == 1 && fake_thread_releases == 1);
	TEST_CHECK (fake_tcp_numwaits == 2 && fake_tcp_waits[0] == 6000 && fake_tcp_waits[1] == 12000);
	finish (r);
}

static void test_spec (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (0, LIST) };
	int				r;

	open_test ();
	r = exchange ("m.example.com:1234", steps, COUNT (steps));
	TEST_CHECK (r == 1 && !strcmp (fake_tcp_host, "m.example.com") && fake_tcp_port == 1234);
	finish (r);

	open_test ();
	r = exchange ("bad host", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "cl_master is not host or host:port"));
	TEST_CHECK (fake_tcp_connects == 0 && fake_thread_releases == 1);
	finish (r);

	open_test ();
	r = exchange ("m.example.com:0", steps, COUNT (steps));
	TEST_CHECK (r == -1 && fake_tcp_connects == 0);
	finish (r);
}

// the master a result is about is the one the fetch was started for
static void test_spec_getter (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (0, LIST) };
	int				r;

	open_test ();
	r = exchange ("m.example.com:1234", steps, COUNT (steps));
	TEST_CHECK (r == 1 && !strcmp (CL_MasterSpec (), "m.example.com:1234"));
	finish (r);

	open_test ();
	r = exchange ("other.example.com", NULL, 0);
	TEST_CHECK (r == -1 && !strcmp (CL_MasterSpec (), "other.example.com"));
	finish (r);
}

static void test_connect_results (void)
{
	static const struct
	{
		int			result;
		const char	*text;
	} t[] = {
		{ SYS_TCP_NOHOST, "cannot resolve the master's name" },
		{ SYS_TCP_NOSOCKET, "cannot open a TCP socket" },
		{ SYS_TCP_TIMEOUT, "the master did not answer (connect timed out)" },
		{ SYS_TCP_FAILED, "cannot connect to the master" },
		{ 99, "cannot connect to the master" },
	};
	int		i, r;

	for (i = 0 ; i < (int)(sizeof(t) / sizeof(t[0])) ; i++)
	{
		open_test ();
		Fake_TcpConnect (t[i].result, 250);
		r = exchange ("m.example.com", NULL, 0);
		TEST_CHECK (r == -1 && !strcmp (err, t[i].text));
		TEST_CHECK (fake_tcp_connects == 1 && fake_tcp_closes == 0 && fake_tcp_numwaits == 0 && fake_tick == START + 250);
		TEST_MSG ("result %d: %s", t[i].result, err);
		finish (r);
	}
}

static void test_no_greeting (void)
{
	fake_tcp_step_t	closed[] = { CLOSE (30) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", NULL, 0);		// silence
	TEST_CHECK (r == -1 && !strcmp (err, "the master sent no greeting"));
	TEST_CHECK (fake_tcp_numwaits == 1 && fake_tcp_waits[0] == 6000 && fake_tick == START + 6000 && fake_tcp_closes == 1);
	finish (r);

	open_test ();
	r = exchange ("m.example.com", closed, COUNT (closed));
	TEST_CHECK (r == -1 && !strcmp (err, "the master sent no greeting") && fake_tcp_closes == 1 && fake_tcp_sentlen == 0);
	finish (r);
}

// the greeting has 6 seconds in all: a master that sends a byte every 5 seconds is given up on after the second wait
static void test_greeting_deadline (void)
{
	fake_tcp_step_t	steps[] = { DATA (5000, "\\"), DATA (5000, "b"), DATA (5000, "a"), DATA (5000, "s") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "the master's greeting has no challenge (unknown protocol)"));
	TEST_CHECK (fake_tcp_numwaits == 2 && fake_tcp_waits[0] == 6000 && fake_tcp_waits[1] == 1000);
	TEST_CHECK (fake_tick == START + 6000 && fake_tcp_closes == 1 && fake_tcp_sentlen == 0);
	finish (r);
}

// the 6 seconds are used up by the time the first bytes arrive: the reader gives up without another wait
static void test_greeting_time_used_up (void)
{
	fake_tcp_step_t	steps[] = { DATA (6000, "\\basic\\"), DATA (10, "\\secure\\TXKOAT") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "the master's greeting has no challenge (unknown protocol)"));
	TEST_CHECK (fake_tcp_numwaits == 1 && fake_tcp_waits[0] == 6000 && fake_tick == START + 6000);
	TEST_CHECK (fake_tcp_recvs == 1 && fake_tcp_sentlen == 0 && fake_tcp_closes == 1);
	finish (r);
}

// a greeting that fills the buffer of 255 bytes has no challenge in it: the reader stops reading
static void test_greeting_fills_the_buffer (void)
{
	static char		big[300];
	fake_tcp_step_t	steps[2];
	int				r;

	memset (big, 'x', sizeof(big));
	steps[0].kind = FAKE_TCP_DATA;
	steps[0].delay_ms = 0;
	steps[0].data = big;
	steps[0].len = (int)sizeof(big);
	steps[1].kind = FAKE_TCP_DATA;
	steps[1].delay_ms = 10;
	steps[1].data = "\\secure\\TXKOAT";
	steps[1].len = (int)strlen ("\\secure\\TXKOAT");
	open_test ();
	r = exchange ("m.example.com", steps, 2);
	TEST_CHECK (r == -1 && !strcmp (err, "the master's greeting has no challenge (unknown protocol)"));
	TEST_CHECK (fake_tcp_numwaits == 1 && fake_tcp_recvs == 1 && fake_tcp_sentlen == 0 && fake_tcp_closes == 1);
	finish (r);
}

static void test_no_challenge (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, "\\basic\\"), CLOSE (10) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "the master's greeting has no challenge (unknown protocol)"));
	TEST_CHECK (fake_tcp_closes == 1 && fake_tcp_sentlen == 0);
	finish (r);
}

static void test_greeting_split (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, "\\basic\\\\secu"), DATA (10, "re\\TXKOAT"), DATA (10, LIST) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && !memcmp (fake_tcp_sent, HELLO QUERY, fake_tcp_sentlen) && fake_tcp_sentlen == (int)strlen (HELLO QUERY));
	finish (r);
}

// the challenge arrives in two reads: it is answered whole, not by its first letters
static void test_challenge_split (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, "\\basic\\\\secure\\TXK"), DATA (10, "OAT"), DATA (10, LIST) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen (LIST));
	TEST_CHECK (fake_tcp_sentlen == (int)strlen (HELLO QUERY) && !memcmp (fake_tcp_sent, HELLO QUERY, fake_tcp_sentlen));
	finish (r);
}

// the master closes after the first letters of a challenge: there is no challenge to answer
static void test_challenge_short_close (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, "\\basic\\\\secure\\TXK"), CLOSE (10) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "the master's greeting has no challenge (unknown protocol)"));
	TEST_CHECK (fake_tcp_sentlen == 0 && fake_tcp_closes == 1);
	finish (r);
}

static void test_greeting_with_more_after_the_challenge (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING "\\final\\"), DATA (10, LIST) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && fake_tcp_sentlen == (int)strlen (HELLO QUERY) && !memcmp (fake_tcp_sent, HELLO QUERY, fake_tcp_sentlen));
	finish (r);
}

static void test_sends (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (10, LIST) };
	int				r, hello = (int)strlen (HELLO);

	// the peer takes three bytes a call: everything still arrives, in order
	open_test ();
	Fake_TcpSendLimit (3, -1);
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && fake_tcp_sentlen == (int)strlen (HELLO QUERY) && !memcmp (fake_tcp_sent, HELLO QUERY, fake_tcp_sentlen));
	finish (r);

	// the connection fails in the first request, and in the second
	open_test ();
	Fake_TcpSendLimit (0, 5);
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "cannot send the list request to the master") && fake_tcp_sentlen == 5 && fake_tcp_closes == 1);
	finish (r);

	open_test ();
	Fake_TcpSendLimit (0, hello + 4);
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == -1 && !strcmp (err, "cannot send the list request to the master") && fake_tcp_sentlen == hello + 4 && fake_tcp_closes == 1);
	finish (r);
}

static void test_reply_chunks (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (10, "\\ip\\1.2.3.4:315"), DATA (10, "00\\ip\\5.6.7.8:3"), DATA (10, "1501\\final\\") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen (LIST) && !memcmp (data, LIST, len));
	TEST_CHECK (fake_tcp_numwaits == 4 && fake_tcp_closes == 1);
	finish (r);
}

// the end mark is found after a zero byte, and the reader does not wait for more
static void test_reply_zero_byte (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (10, "\\ip\\1.2.3.4:5\\" "\0" "x\\final\\") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)sizeof("\\ip\\1.2.3.4:5\\" "\0" "x\\final\\") - 1);
	TEST_CHECK (len > 0 && !memcmp (data, "\\ip\\1.2.3.4:5\\" "\0" "x\\final\\", len));
	TEST_CHECK (fake_tcp_numwaits == 2 && fake_tick == START + 10);
	finish (r);
}

// the end mark in two reads, also with only its last byte in the second
static void test_reply_final_split (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (10, "\\ip\\1.2.3.4:5\\fin"), DATA (10, "al\\") };
	fake_tcp_step_t	last[] = { DATA (0, GREETING), DATA (10, "\\ip\\1.2.3.4:5\\final"), DATA (10, "\\") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen ("\\ip\\1.2.3.4:5\\final\\") && fake_tcp_numwaits == 3 && fake_tick == START + 20);
	finish (r);

	open_test ();
	r = exchange ("m.example.com", last, COUNT (last));
	TEST_CHECK (r == 1 && len == (int)strlen ("\\ip\\1.2.3.4:5\\final\\") && fake_tcp_numwaits == 3 && fake_tick == START + 20);
	finish (r);
}

static void test_reply_close (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (10, "\\ip\\1.2.3.4:31500\\ip\\5.6.7.8"), CLOSE (10) };
	fake_tcp_step_t	empty[] = { DATA (0, GREETING), CLOSE (10) };
	int				r;

	// a reply the master closed without the end mark is the reply
	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen ("\\ip\\1.2.3.4:31500\\ip\\5.6.7.8") && fake_tcp_closes == 1);
	finish (r);

	open_test ();
	r = exchange ("m.example.com", empty, COUNT (empty));
	TEST_CHECK (r == -1 && strstr (err, "closed the connection without a list") != NULL && fake_tcp_closes == 1);
	finish (r);
}

static void test_reply_full (void)
{
	static char		big[70000];
	fake_tcp_step_t	steps[2];
	int				r;

	memset (big, 'x', sizeof(big));
	big[0] = '\\';
	steps[0].kind = FAKE_TCP_DATA;
	steps[0].delay_ms = 0;
	steps[0].data = GREETING;
	steps[0].len = (int)strlen (GREETING);
	steps[1].kind = FAKE_TCP_DATA;
	steps[1].delay_ms = 10;
	steps[1].data = big;
	steps[1].len = (int)sizeof(big);
	open_test ();
	r = exchange ("m.example.com", steps, 2);
	TEST_CHECK (r == 1 && len == SRVL_MASTER_MAXREPLY && data[len] == 0 && fake_tcp_closes == 1);
	finish (r);
}

static void test_reply_deadline (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (100, "\\ip\\1.2.3.4:31500") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen ("\\ip\\1.2.3.4:31500"));		// what came before the time ran out
	TEST_CHECK (fake_tcp_numwaits == 3 && fake_tcp_waits[0] == 6000 && fake_tcp_waits[1] == 12000 && fake_tcp_waits[2] == 11900);
	TEST_CHECK (fake_tick == START + 12000);
	finish (r);
}

// the 12 seconds are used up by the time the first bytes of the reply arrive: what came is the reply, and no other wait follows
static void test_reply_time_used_up (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (12000, "\\ip\\1.2.3.4:31500"), DATA (10, "\\ip\\5.6.7.8:31501\\final\\") };
	int				r;

	open_test ();
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen ("\\ip\\1.2.3.4:31500"));
	TEST_CHECK (fake_tcp_numwaits == 2 && fake_tcp_waits[1] == 12000 && fake_tick == START + 12000 && fake_tcp_closes == 1);
	finish (r);
}

static void test_reply_error (void)
{
	fake_tcp_step_t	later[] = { DATA (0, GREETING), DATA (10, "\\ip\\1.2.3.4:31500"), ERROR_ (10) };
	fake_tcp_step_t	first[] = { DATA (0, GREETING), ERROR_ (10) };
	int				r;

	open_test ();
	r = exchange ("m.example.com", later, COUNT (later));
	TEST_CHECK (r == 1 && len == (int)strlen ("\\ip\\1.2.3.4:31500") && fake_tcp_closes == 1);
	finish (r);

	open_test ();
	r = exchange ("m.example.com", first, COUNT (first));
	TEST_CHECK (r == -1 && strstr (err, "closed the connection without a list") != NULL && fake_tcp_closes == 1);
	finish (r);
}

static void test_clock_wrap (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (5000, LIST) };
	int				r;

	Fake_TcpReset (0xFFFFF000u);
	r = exchange ("m.example.com", steps, COUNT (steps));
	TEST_CHECK (r == 1 && len == (int)strlen (LIST));
	TEST_CHECK (fake_tick == 0xFFFFF000u + 5000u);		// past the wrap of the clock
	finish (r);
}

static void test_thread_defer (void)
{
	fake_tcp_step_t	steps[] = { DATA (0, GREETING), DATA (10, LIST) };

	open_test ();
	Fake_Threads (FAKE_THREAD_DEFER);
	Fake_TcpPeer (steps, COUNT (steps));
	TEST_CHECK (CL_MasterStart ("m.example.com", "1.22") == 1);
	TEST_CHECK (CL_MasterResult (&data, &len, err, sizeof(err)) == 0 && fake_tcp_connects == 0);		// running
	TEST_CHECK (CL_MasterStart ("m.example.com", "1.22") == 0);											// one at a time
	TEST_CHECK (fake_thread_releases == 1);
	Fake_RunThread ();
	TEST_CHECK (CL_MasterResult (&data, &len, err, sizeof(err)) == 1 && len == (int)strlen (LIST));
	CL_MasterDone ();
	TEST_CHECK (CL_MasterResult (&data, &len, err, sizeof(err)) == 0);
}

static void test_thread_fail (void)
{
	int		r;

	open_test ();
	Fake_Threads (FAKE_THREAD_FAIL);
	r = exchange ("m.example.com", NULL, 0);
	TEST_CHECK (r == -1 && !strcmp (err, "cannot start the master query thread"));
	TEST_CHECK (fake_tcp_connects == 0 && fake_thread_releases == 0);
	finish (r);
}

static void test_err_small (void)
{
	char	tiny[8];
	int		r;

	open_test ();
	Fake_TcpConnect (SYS_TCP_NOHOST, 0);
	Fake_TcpPeer (NULL, 0);
	CL_MasterStart ("m.example.com", "1.22");
	memset (tiny, 'z', sizeof(tiny));
	r = CL_MasterResult (&data, &len, tiny, sizeof(tiny));
	TEST_CHECK (r == -1 && strlen (tiny) == 7 && !memcmp (tiny, "cannot ", 7));
}

TEST_LIST = {
	{ "exchange_ok", test_exchange_ok },
	{ "spec", test_spec },
	{ "spec_getter", test_spec_getter },
	{ "connect_results", test_connect_results },
	{ "no_greeting", test_no_greeting },
	{ "greeting_deadline", test_greeting_deadline },
	{ "greeting_time_used_up", test_greeting_time_used_up },
	{ "greeting_fills_the_buffer", test_greeting_fills_the_buffer },
	{ "no_challenge", test_no_challenge },
	{ "greeting_split", test_greeting_split },
	{ "challenge_split", test_challenge_split },
	{ "challenge_short_close", test_challenge_short_close },
	{ "greeting_with_more_after_the_challenge", test_greeting_with_more_after_the_challenge },
	{ "sends", test_sends },
	{ "reply_chunks", test_reply_chunks },
	{ "reply_zero_byte", test_reply_zero_byte },
	{ "reply_final_split", test_reply_final_split },
	{ "reply_close", test_reply_close },
	{ "reply_full", test_reply_full },
	{ "reply_deadline", test_reply_deadline },
	{ "reply_time_used_up", test_reply_time_used_up },
	{ "reply_error", test_reply_error },
	{ "clock_wrap", test_clock_wrap },
	{ "thread_defer", test_thread_defer },
	{ "thread_fail", test_thread_fail },
	{ "err_small", test_err_small },
	{ NULL, NULL }
};
