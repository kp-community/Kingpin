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
// unit tests of the X.frames parser (qcommon/kpframes.c): the declaration's lines, the range lines and the two queries. The
// expected results are written by hand from the format (kp-docs, Modding > Animation), and a refusal is checked by its whole
// message. Each case parses a heap copy of exactly the text's length, so the sanitizer catches a read past its end.
//
// id     class                           cases
// FRM-01 declares nothing                declares_nothing
// FRM-02 line ends                       line_ends
// FRM-03 items and comments              items_and_comments
// FRM-04 white space                     white_space
// FRM-05 line length and words           line_length, word_count
// FRM-06 byte order marks                byte_order_marks
// FRM-07 encodings in words              encodings
// FRM-08 keywords                        keywords
// FRM-09 state syntax and names          state_names
// FRM-10 state numbers                   state_numbers
// FRM-11 adjacency and overlap           state_overlap
// FRM-12 state flags                     state_flags
// FRM-13 `states` syntax                 states_syntax
// FRM-14 `states auto` grouping          auto_runs, auto_names, auto_limits, auto_spaces
// FRM-15 blend                           blend_lines, blend_limits
// FRM-16 blendmode                       blendmode
// FRM-17 layer head                      layer_head
// FRM-18 layer placement                 layer_placement
// FRM-19 `hold`                          layer_hold
// FRM-20 `shot` triggers                 shot_triggers
// FRM-21 layer options                   layer_options
// FRM-22 event head                      event_head
// FRM-23 `event frame` position          event_frame
// FRM-24 `event clip`                    event_clip
// FRM-25 event tail                      event_tail
// FRM-26 sound name rule                 sound_names
// FRM-27 eject events                    eject_events
// FRM-28 mute                            mute_lines
// FRM-29 the recorded names              recorded_names, recorded_names_most, sound_missing
// FRM-31 use                             use_lines, use_limits, use_buffers
// FRM-32 message buffer                  message_buffer
// FRM-33 the declaration block           definition_block, definition_names, definition_hashes
// FRM-34 workspace reuse                 workspace_reuse
// FRM-35 range lines                     range_lines, range_limits, range_message_size, range_names
// FRM-36 queries                         state_of, blend_for
// FRM-37 input contract                  input_contract, use_buffers
// FRM-38 damaged text                    damaged_text
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/kpframes.h"

// ---- the harness ----

#define MSG_SIZE	256

static frm_work_t		*work;
static frm_sounds_t		snd;
static char				msg[MSG_SIZE];
static ranim_def_t		*def;			// the declaration of the last run that declared one (a block of exactly FRM_DefSize bytes)
static char				frame_names[RANIM_MAX_FRAMES * 16];
static const char		*names_arg;		// frame_names, or NULL

typedef struct
{
	const char	*path;
	const char	*text;
} used_file_t;

#define MAX_USED	8
#define MAX_READS	16

static used_file_t	used[MAX_USED];
static int			used_count;
static char			reads[MAX_READS][80];		// the paths the reader was asked for, in order
static int			read_count;
static int			read_limit_seen;			// the largest bufsize the reader was given

static void reset (void)
{
	Fake_Reset ();
	free (def);
	def = NULL;
	used_count = 0;
	read_count = 0;
	read_limit_seen = 0;
	names_arg = NULL;
	msg[0] = 0;
	memset (&snd, 0, sizeof(snd));
	if (!work)
		work = (frm_work_t *)malloc (FRM_WorkSize ());
}

static void use_file (const char *path, const char *text)
{
	used[used_count].path = path;
	used[used_count].text = text;
	used_count++;
}

static int read_used (void *ctx, const char *path, char *buf, int bufsize)
{
	int		i, n;

	(void)ctx;
	if (read_count < MAX_READS)
		snprintf (reads[read_count], sizeof(reads[0]), "%s", path);
	read_count++;
	if (bufsize > read_limit_seen)
		read_limit_seen = bufsize;
	for (i = 0; i < used_count; i++)
		if (!strcmp (used[i].path, path))
		{
			n = (int)strlen (used[i].text);
			if (n > bufsize)
				return -1;
			memcpy (buf, used[i].text, n);
			return n;
		}
	return -1;
}

// fills frame_names from a list of words, one 16-byte slot each (a longer word is cut and has no terminator): the frame count
static int names (const char *list)
{
	int		n = 0;

	memset (frame_names, 0, sizeof(frame_names));
	while (*list)
	{
		size_t	len;

		while (*list == ' ')
			list++;
		len = strcspn (list, " ");
		if (!len)
			break;
		memcpy (frame_names + n * 16, list, len < 16 ? len : 16);
		n++;
		list += len;
	}
	names_arg = frame_names;
	return n;
}

// parses text (a heap copy of exactly its length) for a model of nf frames; the declaration is kept when there is one
static int run_with (int nf, const char *text, frm_read_t reader, char *outmsg, int outsize)
{
	frm_input_t	in;
	size_t		len = strlen (text);
	char		*copy = (char *)malloc (len + 1);
	int			r;

	memcpy (copy, text, len + 1);
	in.text = copy;
	in.num_frames = nf;
	in.frame_names = names_arg;
	in.read = reader;
	in.ctx = NULL;
	free (def);
	def = NULL;
	r = FRM_Parse (work, &in, &snd, outmsg, outsize);
	free (copy);
	if (r == 1)
	{
		def = FRM_DefWrite (work, malloc (FRM_DefSize (work)));
		TEST_CHECK (def != NULL);
	}
	return r;
}

static int run (int nf, const char *text)
{
	return run_with (nf, text, used_count ? read_used : NULL, msg, MSG_SIZE);
}

static void refused_n (int nf, const char *text, const char *want)
{
	int		r = run (nf, text);

	TEST_CHECK_ (r == -1, "returned %d for '%s'", r, text);
	TEST_CHECK_ (!strcmp (msg, want), "message '%s', wanted '%s' (text '%s')", msg, want, text);
}

static void declares_n (int nf, const char *text)
{
	int		r = run (nf, text);

	TEST_CHECK_ (r == 1, "returned %d for '%s' (message '%s')", r, text, msg);
	TEST_CHECK_ (!msg[0], "message '%s' for an accepted text '%s'", msg, text);
}

static void nothing_n (int nf, const char *text)
{
	int		r = run (nf, text);

	TEST_CHECK_ (r == 0, "returned %d for '%s' (message '%s')", r, text, msg);
	TEST_CHECK_ (!msg[0] && !snd.count, "message '%s', %d sounds for a text that declares nothing", msg, snd.count);
}

#define REFUSED(nf, text, want)		refused_n (nf, text, want)
#define DECLARES(nf, text)			declares_n (nf, text)
#define NOTHING(nf, text)			nothing_n (nf, text)

// the states of the declaration as "name:first+count[,loop][,free=S]" separated by spaces
static const char *states_text (void)
{
	static char	out[2048];
	int			i, n = 0;

	out[0] = 0;
	for (i = 0; i < def->num_states; i++)
	{
		const ranim_state_t	*s = &def->states[i];

		n += snprintf (out + n, sizeof(out) - n, "%s%s:%d+%d", i ? " " : "", s->name, s->first, s->count);
		if (s->flags & RANIM_LOOP)
			n += snprintf (out + n, sizeof(out) - n, ",loop");
		if (s->flags & RANIM_FREE)
			n += snprintf (out + n, sizeof(out) - n, ",free=%g", (double)s->period);
	}
	return out;
}

#define STATES(want)	TEST_CHECK_ (def && !strcmp (states_text (), want), "states '%s', wanted '%s'", def ? states_text () : "(none)", want)

static const char *state_name (int s)
{
	return s == RANIM_ANY ? "*" : def->states[s].name;
}

// the blend lines as "from>to:seconds[:smooth]" separated by spaces
static const char *blends_text (void)
{
	static char	out[2048];
	int			i, n = 0;

	out[0] = 0;
	for (i = 0; i < def->num_blends; i++)
	{
		const ranim_blend_t	*b = &def->blends[i];

		n += snprintf (out + n, sizeof(out) - n, "%s%s>%s:%g%s", i ? " " : "", state_name (b->from), state_name (b->to), (double)b->seconds,
			b->curve == RANIM_SMOOTH ? ":smooth" : "");
	}
	return out;
}

#define BLENDS(want)	TEST_CHECK_ (def && !strcmp (blends_text (), want), "blends '%s', wanted '%s'", def ? blends_text () : "(none)", want)

// n bytes of src, without a terminator, at dst
static void put_bytes (char *dst, const char *src, size_t n)
{
	size_t	i;

	for (i = 0; i < n; i++)
		dst[i] = src[i];
}

// a text of n copies of piece
static char *repeat (const char *piece, int n)
{
	size_t	len = strlen (piece);
	char	*out = (char *)malloc (len * n + 1);
	int		i;

	for (i = 0; i < n; i++)
		memcpy (out + i * len, piece, len);
	out[len * n] = 0;
	return out;
}

// ---- the text: items, lines, comments ----

static void test_declares_nothing (void)	// FRM-01
{
	reset ();
	NOTHING (4, "");
	NOTHING (4, "   \t\r\n \n\n");
	NOTHING (4, "# only a comment\n   # and another\n#");
	NOTHING (4, ";;;\n;");
	NOTHING (4, "range 0 2 walk 0\nrange 2 2 run 0 1");
	NOTHING (4, "\0state a 0 1");
}

static void test_line_ends (void)	// FRM-02
{
	reset ();
	REFUSED (4, "\n\nfoo", "sidecar line 3: unknown keyword 'foo'");
	REFUSED (4, "state a 0 1\r\nstate b 1 1\r\nfoo\r\n", "sidecar line 3: unknown keyword 'foo'");
	REFUSED (4, "foo\rbar", "sidecar line 1: unknown keyword 'foo'");			// a lone CR is white space
	REFUSED (4, "\r\r\rfoo", "sidecar line 1: unknown keyword 'foo'");
	REFUSED (4, "state a 0 1\n\r\nfoo", "sidecar line 3: unknown keyword 'foo'");		// LF CR: an empty line, then the CR is white space
	DECLARES (4, "state a 0 1");													// no final newline
	STATES ("a:0+1");
	REFUSED (4, "state a 0 1\n\nstate a 1 1", "sidecar line 3: state 'a' is declared twice");
}

static void test_items_and_comments (void)	// FRM-03
{
	char	*pad = repeat (" ", 600);
	char	*cut = (char *)malloc (strlen (pad) + 16);

	reset ();
	REFUSED (4, "state a 0 1; foo", "sidecar line 2: unknown keyword 'foo'");		// ';' ends an item and counts a line
	REFUSED (4, "state a 0 1;;;foo", "sidecar line 4: unknown keyword 'foo'");		// so do empty items
	REFUSED (4, "# note ; foo\nbar", "sidecar line 2: unknown keyword 'bar'");		// ';' inside a comment does not
	DECLARES (4, "state a 0 1 # note; foo");
	STATES ("a:0+1");
	REFUSED (4, "# first\nfoo", "sidecar line 2: unknown keyword 'foo'");
	// a '#' past the 511 characters that are kept still starts a comment, so a later ';' does not end the item
	sprintf (cut, "%s; foo", pad);
	REFUSED (4, cut, "sidecar line 2: unknown keyword 'foo'");
	sprintf (cut, "%s#; foo", pad);
	NOTHING (4, cut);
	free (pad);
	free (cut);
}

static void test_white_space (void)	// FRM-04
{
	reset ();
	DECLARES (4, "state\ta\t0\t1\r");
	STATES ("a:0+1");
	REFUSED (4, "state\va 0 1", "sidecar line 1: unknown keyword 'state\va'");
	REFUSED (4, "state\fa 0 1", "sidecar line 1: unknown keyword 'state\fa'");
	REFUSED (4, "\xA0state a 0 1", "sidecar line 1: unknown keyword '\xA0state'");
	REFUSED (4, "\xC2\xA0state a 0 1", "sidecar line 1: unknown keyword '\xC2\xA0state'");
}

static void test_line_length (void)	// FRM-05
{
	char	*pad = repeat (" ", 500);
	char	*text = (char *)malloc (1200);

	reset ();
	// the item keeps its first 511 characters: a word that starts after them is not there
	sprintf (text, "state a 0 1%s loop", pad);
	DECLARES (4, text);
	STATES ("a:0+1");
	free (pad);
	pad = repeat (" ", 501);
	sprintf (text, "state a 0%s25", pad);					// "25" at 510 and 511: the number is cut to "2"
	DECLARES (4, text);
	STATES ("a:0+2");
	sprintf (text, "state a 0%s2", pad);					// "2" at 510, the last character that is kept
	DECLARES (4, text);
	STATES ("a:0+2");
	free (pad);
	free (text);
}

static void test_word_count (void)	// FRM-05
{
	char	*many = repeat (" x", 63);
	char	*text = (char *)malloc (1200);
	char	*pad;

	reset ();
	sprintf (text, "foo%s", many);						// 64 words
	REFUSED (4, text, "sidecar line 1: unknown keyword 'foo'");
	strcat (text, " x");								// 65
	REFUSED (4, text, "sidecar line 1: too many items");
	sprintf (text, "\nfoo%s", many);
	pad = repeat (" ", 520);
	strcat (text, pad);
	strcat (text, "x");
	free (pad);
	REFUSED (4, text, "sidecar line 2: unknown keyword 'foo'");		// the 65th word is past the 511th character
	free (many);
	free (text);
}

static void test_byte_order_marks (void)	// FRM-06
{
	reset ();
	DECLARES (4, "\xEF\xBB\xBFstate a 0 1");
	STATES ("a:0+1");
	NOTHING (4, "\xEF\xBB\xBF");
	REFUSED (4, "\xEFstate a 0 1", "sidecar line 1: unknown keyword '\xEFstate'");
	REFUSED (4, "\xEF\xBB", "sidecar line 1: unknown keyword '\xEF\xBB'");
	REFUSED (4, "\xEF\xBB\xBF\xEF\xBB\xBFstate a 0 1", "sidecar line 1: unknown keyword '\xEF\xBB\xBFstate'");
	REFUSED (4, "\xFF\xFEs", "sidecar line 1: unknown keyword '\xFF\xFEs'");			// UTF-16 marks are not skipped (the zero byte after a character ends the text)
	REFUSED (4, "\xFE\xFFs", "sidecar line 1: unknown keyword '\xFE\xFFs'");
	// not at the start of a used file
	use_file ("u.frames", "\xEF\xBB\xBFstate a 0 1");
	REFUSED (4, "use u.frames", "u.frames line 1: unknown keyword '\xEF\xBB\xBFstate'");
}

static void test_encodings (void)	// FRM-07
{
	reset ();
	DECLARES (4, "state \xC3\xA9t\xC3\xA9 0 1");
	STATES ("\xC3\xA9t\xC3\xA9:0+1");
	DECLARES (4, "state caf\xE9 0 1");
	STATES ("caf\xE9:0+1");
	REFUSED (4, "\xC3\xA9vent frame 0 sound a.wav", "sidecar line 1: unknown keyword '\xC3\xA9vent'");
	REFUSED (4, "event frame 0 sound \xC3\xA9.wav", "sidecar line 1: event: '\xC3\xA9.wav' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under 64 characters)");
}

static void test_keywords (void)	// FRM-08
{
	reset ();
	DECLARES (4, "STATE a 0 1\nBlEnD a a 0.5\nBLENDMODE linear\n");
	TEST_CHECK (def && def->num_states == 1 && def->num_blends == 1 && def->blendmode == RANIM_BLEND_LINEAR);
	REFUSED (4, "state a 0 1\nfoo", "sidecar line 2: unknown keyword 'foo'");
	REFUSED (4, "skin x.tga", "sidecar line 1: the 'skin' line was removed (format version 1): write 'skin = embedded' (or 'skin = PATH', 'skin = engine') in the model's X.mdx.props");
	REFUSED (4, "SKIN", "sidecar line 1: the 'skin' line was removed (format version 1): write 'skin = embedded' (or 'skin = PATH', 'skin = engine') in the model's X.mdx.props");
	NOTHING (4, "range\nRANGE a b c d e f g h");								// any words after range: skipped unread
	DECLARES (4, "state a 0 1\nrange 99 99 x y z\nstate b 1 1");
	STATES ("a:0+1 b:1+1");
}

// ---- states ----

static void test_state_names (void)	// FRM-09
{
	char	*name31 = repeat ("n", 31);
	char	*name32 = repeat ("n", 32);
	char	*text = (char *)malloc (400);
	char	want[400];
	int		i;

	reset ();
	REFUSED (4, "state a 0", "sidecar line 1: expected 'state NAME FIRST COUNT [loop] [free SECONDS]'");
	REFUSED (4, "state", "sidecar line 1: expected 'state NAME FIRST COUNT [loop] [free SECONDS]'");
	sprintf (text, "state %s 0 1", name31);
	DECLARES (4, text);
	TEST_CHECK (!strcmp (def->states[0].name, name31));
	sprintf (text, "state %s 0 1", name32);
	sprintf (want, "sidecar line 1: '%s' is not a valid state name", name32);
	REFUSED (4, text, want);
	REFUSED (4, "state a,b 0 1", "sidecar line 1: 'a,b' is not a valid state name");
	REFUSED (4, "state , 0 1", "sidecar line 1: ',' is not a valid state name");
	REFUSED (4, "state * 0 1", "sidecar line 1: '*' is not a valid state name");
	DECLARES (4, "state a* 0 1\nstate *a 1 1\nstate ** 2 1");
	STATES ("a*:0+1 *a:1+1 **:2+1");
	REFUSED (4, "state A 0 1\nstate a 1 1", "sidecar line 2: state 'a' is declared twice");
	free (text);
	text = (char *)malloc (129 * 24);
	text[0] = 0;
	for (i = 0; i < 128; i++)
		sprintf (text + strlen (text), "state s%d %d 1\n", i, i);
	DECLARES (200, text);
	TEST_CHECK (def->num_states == 128);
	strcat (text, "state s128 128 1");
	REFUSED (200, text, "sidecar line 129: more than 128 states");
	// the count of states is checked before the name
	strcpy (strrchr (text, '\n') + 1, "state * 128 1");
	REFUSED (200, text, "sidecar line 129: more than 128 states");
	free (name31);
	free (name32);
	free (text);
}

static void test_state_numbers (void)	// FRM-10
{
	reset ();
	REFUSED (5, "state a 1.5 1", "sidecar line 1: state 'a': FIRST and COUNT must be numbers");
	REFUSED (5, "state a 0 1.5", "sidecar line 1: state 'a': FIRST and COUNT must be numbers");
	REFUSED (5, "state a 0x10 1", "sidecar line 1: state 'a': FIRST and COUNT must be numbers");
	REFUSED (5, "state a 1e2 1", "sidecar line 1: state 'a': FIRST and COUNT must be numbers");
	REFUSED (5, "state a x 1", "sidecar line 1: state 'a': FIRST and COUNT must be numbers");
	DECLARES (5, "state a +1 +2");
	STATES ("a:1+2");
	DECLARES (5, "state a -0 1");
	STATES ("a:0+1");
	REFUSED (5, "state a -1 1", "sidecar line 1: state 'a': frames -1 + 1 do not fit the model's 5 frames");
	DECLARES (5, "state a 4 1");
	STATES ("a:4+1");
	REFUSED (5, "state a 5 1", "sidecar line 1: state 'a': frames 5 + 1 do not fit the model's 5 frames");
	REFUSED (5, "state a 6 1", "sidecar line 1: state 'a': frames 6 + 1 do not fit the model's 5 frames");
	REFUSED (5, "state a 0 0", "sidecar line 1: state 'a': frames 0 + 0 do not fit the model's 5 frames");
	REFUSED (5, "state a 0 -1", "sidecar line 1: state 'a': frames 0 + -1 do not fit the model's 5 frames");
	DECLARES (5, "state a 0 5");
	STATES ("a:0+5");
	REFUSED (5, "state a 0 6", "sidecar line 1: state 'a': frames 0 + 6 do not fit the model's 5 frames");
	DECLARES (5, "state a 3 2");
	REFUSED (5, "state a 3 3", "sidecar line 1: state 'a': frames 3 + 3 do not fit the model's 5 frames");
	REFUSED (0, "state a 0 1", "sidecar line 1: state 'a': frames 0 + 1 do not fit the model's 0 frames");
	// strtol gives the largest long for a number too large for one, and a long is 32 bits on Windows and 64 on Linux
	if (sizeof(long) == 4)
		REFUSED (5, "state a 99999999999 1", "sidecar line 1: state 'a': frames 2147483647 + 1 do not fit the model's 5 frames");
	else
		REFUSED (5, "state a 99999999999 1", "sidecar line 1: state 'a': frames 99999999999 + 1 do not fit the model's 5 frames");
}

static void test_state_overlap (void)	// FRM-11
{
	reset ();
	DECLARES (6, "state a 0 2\nstate b 2 2");
	STATES ("a:0+2 b:2+2");
	REFUSED (6, "state a 0 2\nstate b 1 2", "sidecar line 2: state 'b' overlaps state 'a'");		// they share one frame
	REFUSED (6, "state a 2 2\nstate b 0 3", "sidecar line 2: state 'b' overlaps state 'a'");
	REFUSED (6, "state a 0 6\nstate b 3 1", "sidecar line 2: state 'b' overlaps state 'a'");
	DECLARES (6, "state a 4 2\nstate b 0 4");
	use_file ("u.frames", "state u 0 2");
	REFUSED (6, "use u.frames\nstate b 1 1", "sidecar line 2: state 'b' overlaps state 'u'");
	names ("a1 a2 a3 b1 b2 b3");
	REFUSED (6, "states auto\nstate c 2 2", "sidecar line 2: state 'c' overlaps state 'a'");
}

static void test_state_flags (void)	// FRM-12
{
	reset ();
	DECLARES (5, "state a 0 1 loop");
	STATES ("a:0+1,loop");
	DECLARES (5, "state a 0 1 LOOP loop");
	STATES ("a:0+1,loop");
	DECLARES (5, "state a 0 1 free 0.5");
	STATES ("a:0+1,free=0.5");
	DECLARES (5, "state a 0 1 free 1 free 2 loop");
	STATES ("a:0+1,loop,free=2");
	DECLARES (5, "state a 0 1 free 0.001");
	STATES ("a:0+1,free=0.001");
	DECLARES (5, "state a 0 1 free 60");
	STATES ("a:0+1,free=60");
	REFUSED (5, "state a 0 1 free 0", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 free 0.0005", "sidecar line 1: state 'a': free period 0.0005 is below the minimum of 0.001 seconds");
	REFUSED (5, "state a 0 1 free 60.0001", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 free nan", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 free inf", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 free -1", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 free", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 free x", "sidecar line 1: state 'a': free needs seconds above 0");
	REFUSED (5, "state a 0 1 loop wiggle", "sidecar line 1: state 'a': unexpected 'wiggle'");
	REFUSED (5, "state a 0 1 free 1 wiggle", "sidecar line 1: state 'a': unexpected 'wiggle'");
}

static void test_states_syntax (void)	// FRM-13
{
	int		n;

	reset ();
	n = names ("a1 a2");
	REFUSED (n, "states", "sidecar line 1: expected 'states auto [loop]'");
	REFUSED (n, "states manual", "sidecar line 1: expected 'states auto [loop]'");
	REFUSED (n, "states auto x", "sidecar line 1: expected 'states auto [loop]'");
	REFUSED (n, "states auto loop x", "sidecar line 1: expected 'states auto [loop]'");
	DECLARES (n, "states auto");
	STATES ("a:0+2");
	DECLARES (n, "STATES AUTO LOOP");
	STATES ("a:0+2,loop");
}

static void test_auto_runs (void)	// FRM-14
{
	int		n;

	reset ();
	REFUSED (3, "states auto", "sidecar line 1: 'states auto' needs frame names, and this model has none (an original MD2 / MDX has them, a replacement does not)");
	n = names ("stand01 stand02 stand03 run01 run02 jump01");
	DECLARES (n, "states auto");
	STATES ("stand:0+3 run:3+2 jump:5+1");
	DECLARES (n, "states auto loop");
	STATES ("stand:0+3,loop run:3+2,loop jump:5+1,loop");
	n = names ("001 002 003");								// digit-only names: nothing to group
	REFUSED (n, "states auto", "sidecar line 1: 'states auto' found no frame names to group");
	n = names ("");
	REFUSED (n, "states auto", "sidecar line 1: 'states auto' found no frame names to group");
	REFUSED (0, "states auto", "sidecar line 1: 'states auto' found no frame names to group");
	n = names ("run01 run02 stand01 run03 run04");			// the same name after another run: a second state
	DECLARES (n, "states auto");
	STATES ("run:0+2 stand:2+1 run~2:3+2");
	n = names ("run01 run02 stand01 run03 run04 run05 stand02 run06");
	DECLARES (n, "states auto");
	STATES ("run:0+2 stand:2+1 run~2:3+3 stand~2:6+1 run~3:7+1");
	n = names ("Run01 run02");								// differing in case: two runs, the second named run~2
	DECLARES (n, "states auto");
	STATES ("Run:0+1 run~2:1+1");
	n = names ("a1 a2 a3 a4 b1");							// frames in a declared state cut a run
	DECLARES (n, "state x 2 1\nstates auto");
	STATES ("x:2+1 a:0+2 a~2:3+1 b:4+1");
	n = names ("a1 a2 a3 a4");
	REFUSED (n, "state x 0 4\nstates auto", "sidecar line 2: 'states auto' found no frame names to group");
	n = names ("a1 a2");
	REFUSED (n, "states auto\nstates auto", "sidecar line 2: 'states auto' found no frame names to group");
	n = names ("run8 run9 run10 x0");						// every trailing digit goes, 0 and 9 too
	DECLARES (n, "states auto");
	STATES ("run:0+3 x:3+1");
}

static void test_auto_names (void)	// FRM-14
{
	int		n;

	reset ();
	n = names ("0123456789abcdef 0123456789abcdef");			// 16 bytes, no terminator: the key is all 16
	DECLARES (n, "states auto");
	STATES ("0123456789abcdef:0+2");
	n = names ("walk_01 walk_02 stand_ 1");
	DECLARES (n, "states auto");
	STATES ("walk:0+2 stand:2+1");								// trailing underscores are taken off; "1" has an empty key
	n = names ("_1 _2 x1");
	DECLARES (n, "states auto");								// "_" is stripped to nothing: the name "state"
	STATES ("state:0+2 x:2+1");
	n = names ("a,b1 a;c1 a#d1 a*e1 a\tf1");					// separators and * become '_'
	DECLARES (n, "states auto");
	STATES ("a_b:0+1 a_c:1+1 a_d:2+1 a_e:3+1 a_f:4+1");
	n = names ("a\x01g1 caf\xE9" "1");							// control bytes become '_', bytes above 127 stay
	DECLARES (n, "states auto");
	STATES ("a_g:0+1 caf\xE9:1+1");
	n = names ("stand01 stand02 x1 x2 x3 x4");
	DECLARES (n, "state STAND 5 1\nstates auto");				// a name that is taken, in any case, is made unique
	STATES ("STAND:5+1 stand~2:0+2 x:2+3");
}

static void test_auto_limits (void)	// FRM-14
{
	char	list[RANIM_MAX_FRAMES * 10];
	int		i, n;

	reset ();
	list[0] = 0;
	for (i = 0; i < 129; i++)							// 129 runs of one frame, each its own name
		sprintf (list + strlen (list), "n%dx1 ", i);
	n = names (list);
	REFUSED (n, "states auto", "sidecar line 1: 'states auto' makes more than 128 states (the frame names have more distinct runs than that)");
	list[0] = 0;
	for (i = 0; i < 128; i++)
		sprintf (list + strlen (list), "n%dx1 ", i);
	n = names (list);
	DECLARES (n, "states auto");
	TEST_CHECK (def->num_states == 128);
	// two names taking turns, a frame each: 128 states, the last one named b~64
	list[0] = 0;
	for (i = 0; i < 128; i++)
		strcat (list, i & 1 ? "b1 " : "a1 ");
	n = names (list);
	DECLARES (n, "states auto");
	TEST_CHECK (def->num_states == 128 && !strcmp (def->states[127].name, "b~64"));
}

// ---- blends ----

static void test_blend_lines (void)	// FRM-15
{
	reset ();
	REFUSED (4, "blend a b", "sidecar line 1: expected 'blend FROM TO SECONDS [linear|smooth]'");
	REFUSED (4, "blend a b 1 smooth x", "sidecar line 1: expected 'blend FROM TO SECONDS [linear|smooth]'");
	DECLARES (4, "state a 0 1\nstate b 1 1\nblend a b 0.5\nblend * b 1 smooth\nblend a * 2 LINEAR\nblend * * 0");
	BLENDS ("a>b:0.5 *>b:1:smooth a>*:2 *>*:0");
	REFUSED (4, "state a 0 1\nblend a c 1", "sidecar line 2: blend: unknown state 'c'");
	REFUSED (4, "state a 0 1\nblend c a 1", "sidecar line 2: blend: unknown state 'c'");
	REFUSED (4, "blend a a 1\nstate a 0 1", "sidecar line 1: blend: unknown state 'a'");	// declared later
	DECLARES (4, "state a 0 1\nblend A a 1");
	BLENDS ("a>a:1");
	DECLARES (4, "state a 0 1\nblend a a 10");
	BLENDS ("a>a:10");
	REFUSED (4, "state a 0 1\nblend a a 10.0001", "sidecar line 2: blend: '10.0001' is not a time between 0 and 10 seconds");
	DECLARES (4, "state a 0 1\nblend a a -0");
	BLENDS ("a>a:-0");
	REFUSED (4, "state a 0 1\nblend a a -1", "sidecar line 2: blend: '-1' is not a time between 0 and 10 seconds");
	REFUSED (4, "state a 0 1\nblend a a nan", "sidecar line 2: blend: 'nan' is not a time between 0 and 10 seconds");
	REFUSED (4, "state a 0 1\nblend a a x", "sidecar line 2: blend: 'x' is not a time between 0 and 10 seconds");
	DECLARES (4, "state a 0 1\nblend a a 1e1");
	BLENDS ("a>a:10");
	REFUSED (4, "state a 0 1\nblend a a 1 bendy", "sidecar line 2: blend: expected linear or smooth, not 'bendy'");
	DECLARES (4, "state a 0 1\nblend a a 1\nblend a a 2");
	BLENDS ("a>a:1 a>a:2");									// the same line twice: both kept, in order
}

static void test_blend_limits (void)	// FRM-15
{
	char	*text = (char *)malloc (130 * 16 + 40);
	int		i;

	reset ();
	strcpy (text, "state a 0 1\n");
	for (i = 0; i < 128; i++)
		strcat (text, "blend * * 1\n");
	DECLARES (4, text);
	TEST_CHECK (def->num_blends == 128);
	strcat (text, "blend * * 1");
	REFUSED (4, text, "sidecar line 130: more than 128 blend lines");
	free (text);
}

static void test_blendmode (void)	// FRM-16
{
	reset ();
	DECLARES (4, "blendmode local");
	TEST_CHECK (def->blendmode == RANIM_BLEND_LOCAL);
	DECLARES (4, "blendmode LINEAR");
	TEST_CHECK (def->blendmode == RANIM_BLEND_LINEAR);
	DECLARES (4, "blendmode linear\nblendmode local");
	TEST_CHECK (def->blendmode == RANIM_BLEND_LOCAL);
	REFUSED (4, "blendmode", "sidecar line 1: expected 'blendmode local|linear'");
	REFUSED (4, "blendmode global", "sidecar line 1: expected 'blendmode local|linear'");
	REFUSED (4, "blendmode local linear", "sidecar line 1: expected 'blendmode local|linear'");
}

// ---- layers ----

#define LAYER_TEXT	"state a 0 1\nstate b 1 1\n"

static const ranim_layer_t *layer (int i)
{
	return &def->layers[i];
}

static void test_layer_head (void)	// FRM-17
{
	char	*text = (char *)malloc (17 * 40 + 100);
	char	name32[40], want[160];
	int		i;

	reset ();
	REFUSED (4, LAYER_TEXT "layer x rigid", "sidecar line 3: layer: expected 'layer NAME rigid ... hold|shot ...'");
	REFUSED (4, LAYER_TEXT "layer x", "sidecar line 3: layer: expected 'layer NAME rigid ... hold|shot ...'");
	REFUSED (4, LAYER_TEXT "layer x add hold a", "sidecar line 3: additive clip layers are not supported");
	REFUSED (4, LAYER_TEXT "layer x flex hold a", "sidecar line 3: layer 'x': expected 'rigid', not 'flex'");
	DECLARES (4, LAYER_TEXT "layer x RIGID hold a");
	TEST_CHECK (def->num_layers == 1 && !strcmp (layer (0)->name, "x") && layer (0)->payload == RANIM_RIGID);
	REFUSED (4, LAYER_TEXT "layer X rigid hold a\nlayer x rigid hold b", "sidecar line 4: layer 'x' is declared twice");
	memset (name32, 'n', 31);
	name32[31] = 0;
	sprintf (text, LAYER_TEXT "layer %s rigid hold a", name32);
	DECLARES (4, text);
	TEST_CHECK (!strcmp (layer (0)->name, name32));
	strcat (name32, "n");
	sprintf (text, LAYER_TEXT "layer %s rigid hold a", name32);
	sprintf (want, "sidecar line 3: layer name too long");
	REFUSED (4, text, want);
	// the count is checked before the name
	strcpy (text, LAYER_TEXT);
	for (i = 0; i < 16; i++)
		sprintf (text + strlen (text), "layer l%d rigid hold a\n", i);
	DECLARES (4, text);
	TEST_CHECK (def->num_layers == 16);
	strcat (text, "layer l16 rigid hold a");
	REFUSED (4, text, "sidecar line 19: more than 16 layers");
	strcpy (strrchr (text, '\n') + 1, "layer");
	REFUSED (4, text, "sidecar line 19: layer: expected 'layer NAME rigid ... hold|shot ...'");		// the short line is refused first
	free (text);
}

static void test_layer_placement (void)	// FRM-18
{
	reset ();
	DECLARES (4, LAYER_TEXT "layer x rigid offset 1 -2.5 3 angles 10 20 -30 hold a");
	TEST_CHECK (layer (0)->offset[0] == 1 && layer (0)->offset[1] == -2.5f && layer (0)->offset[2] == 3);
	TEST_CHECK (layer (0)->angles[0] == 10 && layer (0)->angles[1] == 20 && layer (0)->angles[2] == -30);
	DECLARES (4, LAYER_TEXT "layer x rigid angles 1 2 3 offset 4 5 6 hold a");			// either order
	TEST_CHECK (layer (0)->offset[2] == 6 && layer (0)->angles[2] == 3);
	DECLARES (4, LAYER_TEXT "layer x rigid offset 1 2 3 offset 4 5 6 hold a");			// the last wins
	TEST_CHECK (layer (0)->offset[0] == 4 && layer (0)->offset[2] == 6);
	DECLARES (4, LAYER_TEXT "layer x rigid OFFSET 64 -64 0 ANGLES 45 -45 0 hold a");
	TEST_CHECK (layer (0)->offset[0] == 64 && layer (0)->offset[1] == -64 && layer (0)->angles[1] == -45);
	REFUSED (4, LAYER_TEXT "layer x rigid offset 64.0001 0 0 hold a", "sidecar line 3: layer 'x': '64.0001' is not a valid offset (at most 64)");
	REFUSED (4, LAYER_TEXT "layer x rigid offset 0 -64.0001 0 hold a", "sidecar line 3: layer 'x': '-64.0001' is not a valid offset (at most 64)");
	REFUSED (4, LAYER_TEXT "layer x rigid angles 0 0 45.0001 hold a", "sidecar line 3: layer 'x': '45.0001' is not a valid angles (at most 45)");
	REFUSED (4, LAYER_TEXT "layer x rigid angles nan 0 0 hold a", "sidecar line 3: layer 'x': 'nan' is not a valid angles (at most 45)");
	REFUSED (4, LAYER_TEXT "layer x rigid offset inf 0 0 hold a", "sidecar line 3: layer 'x': 'inf' is not a valid offset (at most 64)");
	REFUSED (4, LAYER_TEXT "layer x rigid offset 1 2", "sidecar line 3: layer 'x': offset needs three numbers");
	REFUSED (4, LAYER_TEXT "layer x rigid angles 1 2", "sidecar line 3: layer 'x': angles needs three numbers");
	REFUSED (4, LAYER_TEXT "layer x rigid offset 1 2 3", "sidecar line 3: layer 'x': expected 'hold' or 'shot'");
	REFUSED (4, LAYER_TEXT "layer x rigid foo", "sidecar line 3: layer 'x': expected 'hold' or 'shot', not 'foo'");
}

static void test_layer_hold (void)	// FRM-19
{
	char	*list = (char *)malloc (400);
	char	*text = (char *)malloc (500);
	char	want[200];

	reset ();
	REFUSED (4, LAYER_TEXT "layer x rigid hold", "sidecar line 3: layer 'x': hold needs a state list");
	DECLARES (4, LAYER_TEXT "layer x rigid hold a");
	TEST_CHECK (layer (0)->control == RANIM_HOLD && layer (0)->statemask[0] == 1 && layer (0)->in == 0.1f && layer (0)->out == 0.1f);
	TEST_CHECK (layer (0)->statemask[1] == 0 && layer (0)->statemask[3] == 0 && layer (0)->curve == RANIM_LINEAR);
	DECLARES (4, LAYER_TEXT "layer x rigid HOLD A,b");
	TEST_CHECK (layer (0)->statemask[0] == 3);
	DECLARES (4, LAYER_TEXT "layer x rigid hold a,");											// a trailing comma adds nothing
	TEST_CHECK (layer (0)->statemask[0] == 1);
	REFUSED (4, LAYER_TEXT "layer x rigid hold ,a", "sidecar line 3: layer 'x': unknown state ''");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a,,b", "sidecar line 3: layer 'x': unknown state ''");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a,zz", "sidecar line 3: layer 'x': unknown state 'zz'");
	// a list is cut at 255 characters, and the unknown name at 63
	memset (list, 'a', 254);
	strcpy (list + 254, "bcd");
	sprintf (text, LAYER_TEXT "layer x rigid hold %s", list);
	memset (list, 'a', 63);
	list[63] = 0;
	sprintf (want, "sidecar line 3: layer 'x': unknown state '%s'", list);
	REFUSED (4, text, want);
	memset (list, 'a', 300);
	list[300] = 0;
	sprintf (text, LAYER_TEXT "layer x rigid hold %s", list);
	memset (list, 'a', 63);
	list[63] = 0;
	sprintf (want, "sidecar line 3: layer 'x': unknown state '%s'", list);
	REFUSED (4, text, want);
	free (list);
	free (text);
}

static void test_shot_triggers (void)	// FRM-20
{
	reset ();
	REFUSED (4, LAYER_TEXT "layer x rigid shot", "sidecar line 3: layer 'x': shot needs a trigger");
	DECLARES (4, LAYER_TEXT "layer x rigid shot enter b");
	TEST_CHECK (layer (0)->control == RANIM_SHOT && layer (0)->trigger == RANIM_ON_ENTER && layer (0)->enter_state == 1);
	TEST_CHECK (layer (0)->in == 0.02f && layer (0)->out == 0.1f && layer (0)->max_instances == 4 && layer (0)->jitter == 0);
	TEST_CHECK (layer (0)->statemask[0] == 0xFFFFFFFFu && layer (0)->statemask[3] == 0xFFFFFFFFu);
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter", "sidecar line 3: layer 'x': enter needs a known state");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter zz", "sidecar line 3: layer 'x': enter needs a known state");
	DECLARES (4, LAYER_TEXT "layer x rigid shot frame 1");
	TEST_CHECK (layer (0)->trigger == RANIM_ON_FRAME && layer (0)->num_frames == 1 && layer (0)->frames[0] == 1);
	DECLARES (8, LAYER_TEXT "layer x rigid shot frame 0 1 2 3 4 5 6 7");
	TEST_CHECK (layer (0)->num_frames == 8 && layer (0)->frames[7] == 7);
	REFUSED (9, LAYER_TEXT "layer x rigid shot frame 0 1 2 3 4 5 6 7 8", "sidecar line 3: layer 'x': at most 8 frame numbers");
	REFUSED (4, LAYER_TEXT "layer x rigid shot frame", "sidecar line 3: layer 'x': frame needs at least one number");
	REFUSED (4, LAYER_TEXT "layer x rigid shot frame 4", "sidecar line 3: layer 'x': frame 4 is outside the model's 4 frames");
	REFUSED (4, LAYER_TEXT "layer x rigid shot frame 1 -1", "sidecar line 3: layer 'x': frame -1 is outside the model's 4 frames");
	REFUSED (4, LAYER_TEXT "layer x rigid shot frame 1.5", "sidecar line 3: layer 'x': frame needs at least one number");
	DECLARES (4, LAYER_TEXT "layer x rigid shot frame 1 2 in 0.5");						// a word that is not a number ends the list
	TEST_CHECK (layer (0)->num_frames == 2 && layer (0)->in == 0.5f);
	REFUSED (4, LAYER_TEXT "layer x rigid shot muzzleflash", "sidecar line 3: layer 'x': the muzzleflash trigger is not supported");
	REFUSED (4, LAYER_TEXT "layer x rigid shot bang", "sidecar line 3: layer 'x': unknown trigger 'bang'");
}

static void test_layer_options (void)	// FRM-21
{
	reset ();
	DECLARES (4, LAYER_TEXT "layer x rigid hold a smooth in 0 out 10 LINEAR");
	TEST_CHECK (layer (0)->curve == RANIM_LINEAR && layer (0)->in == 0 && layer (0)->out == 10);
	DECLARES (4, LAYER_TEXT "layer x rigid hold a in 1 in 2 SMOOTH");					// the last of a repeated option wins
	TEST_CHECK (layer (0)->in == 2 && layer (0)->curve == RANIM_SMOOTH);
	REFUSED (4, LAYER_TEXT "layer x rigid hold a in 10.1", "sidecar line 3: layer 'x': in needs seconds between 0 and 10");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a out", "sidecar line 3: layer 'x': out needs seconds between 0 and 10");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a out fast", "sidecar line 3: layer 'x': out needs seconds between 0 and 10");
	DECLARES (4, LAYER_TEXT "layer x rigid hold a in 0 out 0");							// a hold may have no fade
	DECLARES (4, LAYER_TEXT "layer x rigid shot enter a jitter 0 max 1 smooth");
	TEST_CHECK (layer (0)->jitter == 0 && layer (0)->max_instances == 1 && layer (0)->curve == RANIM_SMOOTH);
	DECLARES (4, LAYER_TEXT "layer x rigid shot enter a jitter 1 MAX 8");
	TEST_CHECK (layer (0)->jitter == 1 && layer (0)->max_instances == 8);
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a jitter 1.1", "sidecar line 3: layer 'x': jitter needs a number between 0 and 1");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a jitter", "sidecar line 3: layer 'x': jitter needs a number between 0 and 1");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a max 0", "sidecar line 3: layer 'x': max needs a number between 1 and 8");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a max 9", "sidecar line 3: layer 'x': max needs a number between 1 and 8");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a max 2.5", "sidecar line 3: layer 'x': max needs a number between 1 and 8");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a max", "sidecar line 3: layer 'x': max needs a number between 1 and 8");
	DECLARES (4, LAYER_TEXT "layer x rigid shot enter a while b");						// `while` replaces the default of every state
	TEST_CHECK (layer (0)->statemask[0] == 2 && layer (0)->statemask[1] == 0);
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a while", "sidecar line 3: layer 'x': while needs a state list");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a while zz", "sidecar line 3: layer 'x': unknown state 'zz'");
	// the shot options on a hold are unexpected words
	REFUSED (4, LAYER_TEXT "layer x rigid hold a jitter 0.5", "sidecar line 3: layer 'x': unexpected 'jitter'");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a max 2", "sidecar line 3: layer 'x': unexpected 'max'");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a while b", "sidecar line 3: layer 'x': unexpected 'while'");
	REFUSED (4, LAYER_TEXT "layer x rigid hold a wiggle", "sidecar line 3: layer 'x': unexpected 'wiggle'");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a wiggle", "sidecar line 3: layer 'x': unexpected 'wiggle'");
	REFUSED (4, LAYER_TEXT "layer x rigid shot enter a in 0 out 0", "sidecar line 3: layer 'x': in + out must be above 0");
	DECLARES (4, LAYER_TEXT "layer x rigid shot enter a in 0 out 0.5");
}

// ---- events ----

static const ranim_event_t *event (int i)
{
	return &def->events[i];
}

static void test_event_head (void)	// FRM-22
{
	char	*text = repeat ("event frame 0 eject\n", 64);
	char	*more = (char *)malloc (strlen (text) + 40);
	const char	*usage = "sidecar line 1: expected 'event frame POS sound NAME [volume DB]' or 'event clip CLIP SECONDS sound NAME [volume DB]' (or 'eject' in place of the sound)";

	reset ();
	REFUSED (4, "event", usage);
	REFUSED (4, "event frame", usage);
	REFUSED (4, "event clip walk", usage);
	REFUSED (4, "event other 1 sound a.wav", usage);
	DECLARES (4, text);
	TEST_CHECK (def->num_events == 64);
	sprintf (more, "%sevent frame 0 eject", text);
	REFUSED (4, more, "sidecar line 65: more than 64 events");
	sprintf (more, "%sevent", text);									// the count comes first
	REFUSED (4, more, "sidecar line 65: more than 64 events");
	free (text);
	free (more);
}

static void test_event_frame (void)	// FRM-23
{
	reset ();
	DECLARES (5, "event frame 0 eject\nevent frame 2 eject\nevent frame 2.5 eject\nevent frame 4.999 eject\nevent FRAME -0 eject");
	TEST_CHECK (event (0)->pos == 0 && event (1)->pos == 2 && event (2)->pos == 2.5f && event (3)->pos == 4.999f && event (4)->pos == 0);
	TEST_CHECK (event (0)->line == 1 && event (4)->line == 5 && event (0)->seconds == 0 && !event (0)->clip[0]);
	DECLARES (5, "event frame 4.99999999 eject");
	TEST_CHECK (event (0)->pos == 5.0f);												// below 5, so accepted; as a float it becomes 5
	DECLARES (5, "event frame 0x1p1 eject");
	TEST_CHECK (event (0)->pos == 2.0f);
	REFUSED (5, "event frame 5 eject", "sidecar line 1: event frame: position 5 is outside the model's 5 frames (0 to below 5)");
	REFUSED (5, "event frame -0.5 eject", "sidecar line 1: event frame: position -0.5 is outside the model's 5 frames (0 to below 5)");
	REFUSED (5, "event frame inf eject", "sidecar line 1: event frame: position inf is outside the model's 5 frames (0 to below 5)");
	REFUSED (5, "event frame nan eject", "sidecar line 1: event frame: 'nan' is not a position (a frame number, decimals allowed)");
	REFUSED (5, "event frame x eject", "sidecar line 1: event frame: 'x' is not a position (a frame number, decimals allowed)");
}

static void test_event_clip (void)	// FRM-24
{
	char	name[40], text[100], want[160];

	reset ();
	DECLARES (5, "event clip walk 1.5 eject\nevent clip walk 0 eject\nevent clip walk 3600 eject");
	TEST_CHECK (!strcmp (event (0)->clip, "walk") && event (0)->seconds == 1.5f && event (0)->pos == -1);
	TEST_CHECK (event (1)->seconds == 0 && event (2)->seconds == 3600);
	memset (name, 'c', 31);
	name[31] = 0;
	sprintf (text, "event clip %s 1 eject", name);
	DECLARES (5, text);
	TEST_CHECK (!strcmp (event (0)->clip, name));
	strcat (name, "c");
	sprintf (text, "event clip %s 1 eject", name);
	REFUSED (5, text, "sidecar line 1: event clip: the clip name is too long");
	REFUSED (5, "event clip walk 3600.1 eject", "sidecar line 1: event clip: '3600.1' is not a time in seconds (0 or more)");
	REFUSED (5, "event clip walk -1 eject", "sidecar line 1: event clip: '-1' is not a time in seconds (0 or more)");
	REFUSED (5, "event clip walk nan eject", "sidecar line 1: event clip: 'nan' is not a time in seconds (0 or more)");
	REFUSED (5, "event clip walk x eject", "sidecar line 1: event clip: 'x' is not a time in seconds (0 or more)");
	sprintf (want, "sidecar line 1: expected 'event frame POS sound NAME [volume DB]' or 'event clip CLIP SECONDS sound NAME [volume DB]' (or 'eject' in place of the sound)");
	REFUSED (5, "event clip walk", want);
}

static void test_event_tail (void)	// FRM-25
{
	const char	*after = "sidecar line 1: event: expected 'sound NAME' after the position (or 'eject')";

	reset ();
	REFUSED (5, "event frame 0", after);
	REFUSED (5, "event frame 0 sound", after);
	REFUSED (5, "event frame 0 noise a.wav", after);
	REFUSED (5, "event clip c 1", after);
	DECLARES (5, "event frame 0 SOUND a.wav");
	TEST_CHECK (!strcmp (event (0)->sound, "a.wav") && event (0)->volume == 1.0f && event (0)->kind == RANIM_EV_SOUND);
	DECLARES (5, "event frame 0 sound a.wav volume 0\nevent frame 0 sound a.wav volume -0\nevent frame 0 sound a.wav volume 6\nevent frame 0 sound a.wav volume -60");
	TEST_CHECK (event (0)->volume == 1.0f && event (1)->volume == 1.0f);
	TEST_CHECK (event (2)->volume > 1.99526f && event (2)->volume < 1.99527f);
	TEST_CHECK (event (3)->volume > 0.00099999f && event (3)->volume < 0.0010001f);
	DECLARES (5, "event frame 0 sound a.wav volume -20");
	TEST_CHECK (event (0)->volume > 0.09999f && event (0)->volume < 0.10001f);
	REFUSED (5, "event frame 0 sound a.wav volume", "sidecar line 1: event: volume needs a number of dB between -60 and 6");
	REFUSED (5, "event frame 0 sound a.wav volume -60.1", "sidecar line 1: event: '-60.1' is not a volume between -60 and 6 dB");
	REFUSED (5, "event frame 0 sound a.wav volume 6.1", "sidecar line 1: event: '6.1' is not a volume between -60 and 6 dB");
	REFUSED (5, "event frame 0 sound a.wav volume nan", "sidecar line 1: event: 'nan' is not a volume between -60 and 6 dB");
	REFUSED (5, "event frame 0 sound a.wav volume loud", "sidecar line 1: event: 'loud' is not a volume between -60 and 6 dB");
	REFUSED (5, "event frame 0 sound a.wav loud", "sidecar line 1: event: expected 'volume DB' (-60 to 6) after the sound, not 'loud'");
	REFUSED (5, "event frame 0 sound a.wav volume 0 x", "sidecar line 1: event: unexpected 'x'");
}

// the refusal of a name that is not a sound name; the reason after "LABEL line N: " is cut at 159 bytes
static void not_a_sound (const char *name, char *want)
{
	char	part[400];

	snprintf (part, sizeof(part), "event: '%s' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under 64 characters)", name);
	sprintf (want, "sidecar line 1: %.159s", part);
}

static void test_sound_names (void)	// FRM-26
{
	char	name[100], text[200], want[400];
	static const char	*bad[] = {"..", "a..b.wav", "/a.wav", "\\a.wav", "c:a.wav", "a:.wav", "a\"b.wav", "a*b.wav", "a?b.wav", "a<b.wav", "a>b.wav",
		"a|b.wav", "a\001b.wav", "a\177b.wav", "a\xE9.wav", ".wav", ".ogg", "a.mp3", "a", "a.wa", "a.wavx", "sub/a.wav.x"};
	int		i;

	reset ();
	memset (name, 'a', 59);
	strcpy (name + 59, ".wav");								// 63 bytes
	sprintf (text, "event frame 0 sound %s", name);
	DECLARES (5, text);
	TEST_CHECK (!strcmp (event (0)->sound, name));
	strcpy (name + 60, ".wav");								// 64 bytes
	sprintf (text, "event frame 0 sound %s", name);
	not_a_sound (name, want);
	REFUSED (5, text, want);
	for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++)
	{
		sprintf (text, "event frame 0 sound %s", bad[i]);
		not_a_sound (bad[i], want);
		REFUSED (5, text, want);
		TEST_CHECK_ (!snd.count, "'%s' recorded", bad[i]);
	}
	DECLARES (5, "event frame 0 sound a.wav\nevent frame 0 sound A.WAV\nevent frame 0 sound sub/dir/b.ogg\nevent frame 0 sound a.b.Ogg");
	REFUSED (5, "event frame 0 sound gen/a#.wav", "sidecar line 1: event: 'gen/a' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under 64 characters)");
}

static void test_eject_events (void)	// FRM-27
{
	reset ();
	DECLARES (5, "event frame 1 eject\nevent clip c 0.5 EJECT");
	TEST_CHECK (event (0)->kind == RANIM_EV_EJECT && event (0)->volume == 0 && !event (0)->sound[0] && !event (0)->file[0]);
	TEST_CHECK (event (1)->kind == RANIM_EV_EJECT && event (1)->pos == -1 && !strcmp (event (1)->clip, "c"));
	REFUSED (5, "event frame 1 eject now", "sidecar line 1: event eject: unexpected 'now' (an eject event takes no sound and no volume)");
	REFUSED (5, "event frame 1 eject volume -3", "sidecar line 1: event eject: unexpected 'volume' (an eject event takes no sound and no volume)");
	REFUSED (5, "event frame 1 eject sound a.wav", "sidecar line 1: event eject: unexpected 'sound' (an eject event takes no sound and no volume)");
	// the file an eject event was written in
	use_file ("one.frames", "event frame 0 eject\nuse two.frames\nevent frame 1 eject");
	use_file ("two.frames", "event frame 2 eject");
	DECLARES (5, "event frame 3 eject\nuse one.frames\nevent frame 4 eject");
	TEST_CHECK (def->num_events == 5);
	TEST_CHECK (!event (0)->file[0] && !strcmp (event (1)->file, "one.frames") && !strcmp (event (2)->file, "two.frames"));
	TEST_CHECK (!strcmp (event (3)->file, "one.frames") && !event (4)->file[0]);
	TEST_CHECK (event (0)->pos == 3 && event (1)->pos == 0 && event (2)->pos == 2 && event (3)->pos == 1 && event (4)->pos == 4);
	// an eject event does not count as a sound event
	REFUSED (5, "mute sound a.wav\nevent frame 0 eject", "sidecar line 1: 'mute sound' needs at least one 'event' in the same declaration (the events replace the muted sound)");
}

static void test_mute_lines (void)	// FRM-28
{
	const char	*mute_event = "sidecar line 3: 'mute sound' needs at least one 'event' in the same declaration (the events replace the muted sound)";
	char		*text = repeat ("mute sound m.wav\n", 8);
	char		*more = (char *)malloc (strlen (text) + 100);

	reset ();
	REFUSED (5, "mute", "sidecar line 1: expected 'mute sound NAME'");
	REFUSED (5, "mute sound", "sidecar line 1: expected 'mute sound NAME'");
	REFUSED (5, "mute x y.wav", "sidecar line 1: expected 'mute sound NAME'");
	REFUSED (5, "mute sound a.wav b", "sidecar line 1: expected 'mute sound NAME'");
	REFUSED (5, "mute sound bad", "sidecar line 1: mute sound: 'bad' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under 64 characters)");
	REFUSED (5, "\n\nmute sound a.wav\nmute sound b.wav", mute_event);							// the message is for the first mute line
	DECLARES (5, "mute SOUND a.wav\nevent frame 0 sound b.wav");									// a mute before its event
	TEST_CHECK (def->num_mutes == 1 && !strcmp (def->mutes[0].sound, "a.wav") && def->num_events == 1);
	DECLARES (5, "event frame 0 sound b.wav\n" "mute sound a.wav");
	sprintf (more, "event frame 0 sound b.wav\n%s", text);
	DECLARES (5, more);
	TEST_CHECK (def->num_mutes == 8);
	strcat (more, "mute sound n.wav");
	REFUSED (5, more, "sidecar line 10: more than 8 mute lines");
	sprintf (more, "%smute", text);
	REFUSED (5, more, "sidecar line 9: expected 'mute sound NAME'");
	free (text);
	free (more);
}

static void test_recorded_names (void)	// FRM-29
{
	reset ();
	use_file ("u.frames", "event frame 1 sound b.wav\nmute sound c.wav");
	DECLARES (5, "event frame 0 sound a.wav\nuse u.frames\nmute sound d.wav");
	TEST_CHECK (snd.count == 4);
	TEST_CHECK (!strcmp (snd.list[0].name, "a.wav") && !strcmp (snd.list[0].label, "sidecar") && snd.list[0].line == 1 && !snd.list[0].mute);
	TEST_CHECK (!strcmp (snd.list[1].name, "b.wav") && !strcmp (snd.list[1].label, "u.frames") && snd.list[1].line == 1 && !snd.list[1].mute);
	TEST_CHECK (!strcmp (snd.list[2].name, "c.wav") && !strcmp (snd.list[2].label, "u.frames") && snd.list[2].line == 2 && snd.list[2].mute);
	TEST_CHECK (!strcmp (snd.list[3].name, "d.wav") && !strcmp (snd.list[3].label, "sidecar") && snd.list[3].line == 3 && snd.list[3].mute);
	// a name is recorded even when its line then fails; nothing after the failing line is
	REFUSED (5, "event frame 0 sound a.wav volume 99\nevent frame 0 sound b.wav", "sidecar line 1: event: '99' is not a volume between -60 and 6 dB");
	TEST_CHECK (snd.count == 1 && !strcmp (snd.list[0].name, "a.wav"));
	REFUSED (5, "foo\nevent frame 0 sound a.wav", "sidecar line 1: unknown keyword 'foo'");
	TEST_CHECK (snd.count == 0);
	REFUSED (5, "event frame 0 sound a.wav\nevent frame 0 sound bad\nevent frame 0 sound b.wav", "sidecar line 2: event: 'bad' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under 64 characters)");
	TEST_CHECK (snd.count == 1);
}

// the most a text can name: 64 events and 8 mutes
static void test_recorded_names_most (void)	// FRM-29
{
	char	*ev = repeat ("event frame 0 sound a.wav\n", 64);
	char	*mu = repeat ("mute sound m.wav\n", 8);
	char	*many = (char *)malloc (strlen (ev) + strlen (mu) + 1);

	reset ();
	sprintf (many, "%s%s", ev, mu);
	DECLARES (5, many);
	TEST_CHECK (snd.count == 72 && snd.list[63].line == 64 && snd.list[71].mute && snd.list[71].line == 72);
	free (ev);
	free (mu);
	free (many);
}

// ---- use ----

static void test_use_lines (void)	// FRM-31
{
	reset ();
	use_file ("u.frames", "state u 1 1");
	REFUSED (5, "use", "sidecar line 1: expected 'use PATH'");
	REFUSED (5, "use a b", "sidecar line 1: expected 'use PATH'");
	REFUSED (5, "use nope.frames", "sidecar line 1: cannot read 'nope.frames'");
	TEST_CHECK (read_count == 1 && !strcmp (reads[0], "nope.frames"));
	// the used file's lines take the place of the `use` line
	DECLARES (5, "state a 0 1\nUSE u.frames\nstate c 2 1");
	STATES ("a:0+1 u:1+1 c:2+1");
	REFUSED (5, "state a 0 1\nuse u.frames\nstate u 2 1", "sidecar line 3: state 'u' is declared twice");
	// an error inside: the used file's label and its own line numbers
	use_file ("bad.frames", "state b 3 1\n\nfoo");
	REFUSED (5, "use bad.frames", "bad.frames line 3: unknown keyword 'foo'");
	use_file ("rng.frames", "range 0 2 walk 0\nstate r 3 1");
	DECLARES (5, "use rng.frames");
	STATES ("r:3+1");
	// a used file with nothing in it still declares: the `use` line is part of the declaration
	use_file ("empty.frames", "");
	DECLARES (5, "use empty.frames");
	TEST_CHECK (def->num_states == 0 && def->num_blends == 0);
	use_file ("comment.frames", "# nothing\n");
	DECLARES (5, "use comment.frames");
	// a file that uses itself runs into the depth limit
	use_file ("self.frames", "use self.frames");
	REFUSED (5, "use self.frames", "self.frames line 1: use nested more than 4 deep");
	TEST_CHECK (read_count >= 4);
}

static void test_use_limits (void)	// FRM-31
{
	char	path[80], text[100], want[200];

	reset ();
	use_file ("a.frames", "use b.frames");
	use_file ("b.frames", "use c.frames");
	use_file ("c.frames", "use d.frames");
	use_file ("d.frames", "state d 0 1");
	DECLARES (5, "use a.frames");														// four nested files: accepted
	STATES ("d:0+1");
	used[3].text = "use e.frames";
	use_file ("e.frames", "state e 0 1");
	REFUSED (5, "use a.frames", "d.frames line 1: use nested more than 4 deep");		// the fifth is not read
	memset (path, 'p', 63);
	path[63] = 0;
	use_file (path, "state p 0 1");
	sprintf (text, "use %s", path);
	DECLARES (5, text);
	read_count = 0;
	path[63] = 'p';
	path[64] = 0;
	sprintf (text, "use %s", path);
	sprintf (want, "sidecar line 1: use: the path is 64 characters or more");
	REFUSED (5, text, want);
	TEST_CHECK (read_count == 0);
	// without a reader
	used_count = 0;
	REFUSED (5, "use u.frames", "sidecar line 1: use is not available here");
}

// a reader that gives more than it was asked for
static int read_too_much (void *ctx, const char *path, char *buf, int bufsize)
{
	(void)ctx;
	(void)path;
	(void)buf;
	return bufsize + 1;
}

// a reader that gives a full buffer of one comment line and then a state
static int read_full (void *ctx, const char *path, char *buf, int bufsize)
{
	const char	*tail = "\nstate z 1 1";
	int			n = bufsize - (int)strlen (tail);

	(void)ctx;
	(void)path;
	read_limit_seen = bufsize;
	memset (buf, '#', n);
	put_bytes (buf + n, tail, strlen (tail));
	return bufsize;
}

static void test_use_buffers (void)	// FRM-31, FRM-37
{
	reset ();
	TEST_CHECK (run_with (5, "use big.frames", read_full, msg, MSG_SIZE) == 1);
	TEST_CHECK (read_limit_seen == FRM_MAX_TEXT);
	STATES ("z:1+1");
	TEST_CHECK (run_with (5, "use big.frames", read_too_much, msg, MSG_SIZE) == -1);
	TEST_CHECK (!strcmp (msg, "sidecar line 1: cannot read 'big.frames'"));
}

// ---- messages, the block, reuse ----

static void test_message_buffer (void)	// FRM-32
{
	char	tiny[64], want[400], label[80], text[400], part[400], zs[120], inner[200];
	int		r;

	reset ();
	memset (tiny, 'X', sizeof(tiny));
	r = run_with (4, "foo", NULL, tiny, 0);
	TEST_CHECK (r == -1 && tiny[0] == 'X');							// nothing is written
	r = run_with (4, "foo", NULL, tiny, 1);
	TEST_CHECK (r == -1 && tiny[0] == 0);
	r = run_with (4, "foo", NULL, tiny, 20);
	TEST_CHECK (r == -1 && !strcmp (tiny, "sidecar line 1: unk"));
	r = run_with (4, "foo", NULL, tiny, sizeof(tiny));
	TEST_CHECK (r == -1 && !strcmp (tiny, "sidecar line 1: unknown keyword 'foo'"));
	// a label of 63 bytes with a message that is cut at 159 bytes
	memset (label, 'l', 63);
	label[63] = 0;
	memset (zs, 'z', 108);
	zs[108] = 0;
	sprintf (inner, "event frame 0 sound %s", zs);
	use_file (label, inner);
	sprintf (text, "use %s", label);
	snprintf (part, sizeof(part), "event: '%s' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under 64 characters)", zs);
	snprintf (want, sizeof(want), "%s line 1: %.159s", label, part);
	REFUSED (5, text, want);
	TEST_CHECK (strlen (msg) == 63 + 9 + 159);
}

// the bytes of a name field after its terminator are all zero
static int only_zeros_after (const char *field, size_t size)
{
	size_t	i;

	for (i = strlen (field) + 1; i < size; i++)
		if (field[i])
			return 0;
	return 1;
}

static void test_definition_block (void)	// FRM-33
{
	char	*a, *b;
	size_t	size, at;

	reset ();
	memset (work, 0x5A, FRM_WorkSize ());													// a workspace full of leftover bytes
	DECLARES (5, "state a 0 2 loop\nstate b 2 3 free 1\nblend a b 0.5\nblend * * 1 smooth\nblendmode linear\n"
		"layer x rigid offset 1 2 3 hold a\nevent frame 0 sound a.wav volume -6\nmute sound m.wav");
	size = sizeof(ranim_def_t) + 2 * sizeof(ranim_state_t) + 2 * sizeof(ranim_blend_t) + sizeof(ranim_layer_t) + sizeof(ranim_event_t) + sizeof(ranim_mute_t);
	TEST_CHECK (FRM_DefSize (work) == size);
	TEST_CHECK (def->num_states == 2 && def->num_blends == 2 && def->num_layers == 1 && def->num_events == 1 && def->num_mutes == 1);
	TEST_CHECK (def->max_samples == 0 && !def->eject[0] && def->blendmode == RANIM_BLEND_LINEAR && def->hash);
	// the bytes after each name are zero
	TEST_CHECK (only_zeros_after (def->states[1].name, sizeof(def->states[1].name)) && only_zeros_after (def->layers[0].name, sizeof(def->layers[0].name)));
	TEST_CHECK (only_zeros_after (def->events[0].sound, sizeof(def->events[0].sound)) && only_zeros_after (def->mutes[0].sound, sizeof(def->mutes[0].sound)));
	at = sizeof(ranim_def_t);
	TEST_CHECK ((const char *)def->states == (const char *)def + at);
	at += 2 * sizeof(ranim_state_t);
	TEST_CHECK ((const char *)def->blends == (const char *)def + at);
	at += 2 * sizeof(ranim_blend_t);
	TEST_CHECK ((const char *)def->layers == (const char *)def + at);
	at += sizeof(ranim_layer_t);
	TEST_CHECK ((const char *)def->events == (const char *)def + at);
	at += sizeof(ranim_event_t);
	TEST_CHECK ((const char *)def->mutes == (const char *)def + at && at + sizeof(ranim_mute_t) == size);
	// every byte is written: the same block whatever the memory held
	a = (char *)malloc (size);
	b = (char *)malloc (size);
	memset (a, 0x00, size);
	memset (b, 0xFF, size);
	FRM_DefWrite (work, a);
	FRM_DefWrite (work, b);
	TEST_CHECK (!memcmp (a + sizeof(ranim_def_t), b + sizeof(ranim_def_t), size - sizeof(ranim_def_t)));
	TEST_CHECK (((ranim_def_t *)a)->hash == ((ranim_def_t *)b)->hash && ((ranim_def_t *)a)->max_samples == 0 && ((ranim_def_t *)b)->max_samples == 0);
	TEST_CHECK (!((ranim_def_t *)b)->eject[0] && !((ranim_def_t *)b)->eject[sizeof(((ranim_def_t *)b)->eject) - 1]);
	free (a);
	free (b);
}

// parses text over a workspace filled with the byte fill: a copy of the declaration's arrays (the caller frees it)
static char *arrays_after (int fill, int nf, const char *text, size_t *size)
{
	char	*copy;

	memset (work, fill, FRM_WorkSize ());
	DECLARES (nf, text);
	*size = FRM_DefSize (work) - sizeof(ranim_def_t);
	copy = (char *)malloc (*size);
	memcpy (copy, (const char *)def + sizeof(ranim_def_t), *size);
	return copy;
}

// over a workspace full of leftover bytes, every name field is followed by zeros and each eject event names the file it
// was written in
static void test_definition_names (void)	// FRM-33
{
	static const char	*text = "state fire 5 3 loop\nstates auto\nlayer lean rigid hold fire\nevent frame 0 sound gen/a.wav\n"
		"event clip shoot 0.5 sound gen/b.wav volume -6\nevent frame 1 eject\nuse u.frames\nevent clip c 0 eject";
	char	*a, *b;
	size_t	size_a, size_b;
	int		n, i;

	reset ();
	use_file ("u.frames", "event frame 2 eject\nmute sound gen/c.wav");
	n = names ("walk01 walk02 idle01 idle02 walk03 x1 x2 x3");
	a = arrays_after (0x5A, n, text, &size_a);
	b = arrays_after (0xA5, n, text, &size_b);
	TEST_CHECK (size_a == size_b && !memcmp (a, b, size_a));
	STATES ("fire:5+3,loop walk:0+2 idle:2+2 walk~2:4+1");
	for (i = 0; i < def->num_states; i++)
		TEST_CHECK_ (only_zeros_after (def->states[i].name, sizeof(def->states[i].name)), "state %d", i);
	TEST_CHECK (only_zeros_after (def->layers[0].name, sizeof(def->layers[0].name)));
	TEST_CHECK (def->num_events == 5 && def->num_mutes == 1);
	for (i = 0; i < def->num_events; i++)
	{
		TEST_CHECK_ (only_zeros_after (event (i)->sound, sizeof(event (i)->sound)), "event %d sound", i);
		TEST_CHECK_ (only_zeros_after (event (i)->clip, sizeof(event (i)->clip)), "event %d clip", i);
		TEST_CHECK_ (only_zeros_after (event (i)->file, sizeof(event (i)->file)), "event %d file", i);
	}
	TEST_CHECK (!strcmp (event (1)->clip, "shoot") && !strcmp (event (1)->sound, "gen/b.wav"));
	TEST_CHECK (!event (2)->file[0] && !strcmp (event (3)->file, "u.frames") && !event (4)->file[0]);
	TEST_CHECK (only_zeros_after (def->mutes[0].sound, sizeof(def->mutes[0].sound)) && !strcmp (def->mutes[0].sound, "gen/c.wav"));
	free (a);
	free (b);
	// the mute line's number does not come from the leftover bytes
	memset (work, 0x5A, FRM_WorkSize ());
	REFUSED (5, "\n\nmute sound a.wav", "sidecar line 3: 'mute sound' needs at least one 'event' in the same declaration (the events replace the muted sound)");
}

// ---- the range lines ----

static frm_range_t	ranges[FRM_MAX_RANGES + 1];
static int			range_count;

static int ranges_with (const char *text, char *outmsg, int outsize)
{
	size_t	len = strlen (text);
	char	*copy = (char *)malloc (len + 1);
	int		r;

	memcpy (copy, text, len + 1);
	memset (ranges, 0, sizeof(ranges));
	if (outsize > 0)
		outmsg[0] = 0;
	r = FRM_ParseRanges (copy, ranges, &range_count, outmsg, outsize);
	free (copy);
	return r;
}

static int ranges_of (const char *text, char *outmsg)
{
	return ranges_with (text, outmsg, MSG_SIZE);
}

static void ranges_refused (const char *text, const char *want)
{
	int		r = ranges_of (text, msg);

	TEST_CHECK_ (r == 0, "returned %d for '%s'", r, text);
	TEST_CHECK_ (!strcmp (msg, want), "message '%s', wanted '%s' (text '%s')", msg, want, text);
}

static void ranges_ok (const char *text, int count)
{
	int		r = ranges_of (text, msg);

	TEST_CHECK_ (r == 1 && range_count == count, "returned %d with %d ranges for '%s' (message '%s')", r, range_count, text, msg);
}

#define RANGE_USAGE	"frame mapping line 1: expected 'range FIRST COUNT CLIP START [END]'"
#define RANGE_BAD	"frame mapping line 1: a number is not valid"

static void test_range_lines (void)	// FRM-35
{
	reset ();
	ranges_ok ("", 0);
	ranges_ok ("# nothing\n;;\n", 0);
	ranges_ok ("range 0 2 walk 0", 1);
	TEST_CHECK (ranges[0].first == 0 && ranges[0].count == 2 && !strcmp (ranges[0].clip, "walk") && ranges[0].t0 == 0 && ranges[0].t1 == 0.1f);
	ranges_ok ("RANGE 3 5 run 1.5 4\nrange 8 1 idle 2 -; range 9 1 x 0 1 ignored", 3);
	TEST_CHECK (ranges[0].first == 3 && ranges[0].count == 5 && ranges[0].t0 == 1.5f && ranges[0].t1 == 4);
	TEST_CHECK (ranges[1].t0 == 2 && ranges[1].t1 == 2 && ranges[2].t1 == 1);
	ranges_ok ("range 0 3 a 1 0.5", 1);														// the end may be before the start
	TEST_CHECK (ranges[0].t1 == 0.5f);
	ranges_refused ("range 0 2 walk", RANGE_USAGE);
	ranges_refused ("range 0 2", RANGE_USAGE);
	ranges_refused ("range 0 2 walk 0 1 2 3", RANGE_USAGE);
	ranges_refused ("jump 0 2 walk 0", RANGE_USAGE);
	ranges_refused ("\n\nrange", "frame mapping line 3: expected 'range FIRST COUNT CLIP START [END]'");
	// the first two numbers
	ranges_ok ("range 0 1024 a 0\nrange 1024 1 a 0", 2);
	ranges_refused ("range -1 2 a 0", "frame mapping line 1: frames -1 + 2 out of range");
	ranges_refused ("range 0 0 a 0", "frame mapping line 1: frames 0 + 0 out of range");
	ranges_refused ("range 1025 1 a 0", "frame mapping line 1: frames 1025 + 1 out of range");
	ranges_refused ("range 0 1025 a 0", "frame mapping line 1: frames 0 + 1025 out of range");
	ranges_refused ("range x 1 a 0", RANGE_BAD);
	ranges_refused ("range 0 1.5 a 0", RANGE_BAD);
	ranges_refused ("range 1.5 1 a 0", RANGE_BAD);
	ranges_refused ("range 0 x a 0", RANGE_BAD);
	// START and END
	ranges_ok ("range 0 1 a 999999\nrange 0 1 a 0 999999\nrange 0 1 a 0 0", 3);
	ranges_refused ("range 0 1 a -1", RANGE_BAD);
	ranges_refused ("range 0 1 a 1e6", RANGE_BAD);
	ranges_refused ("range 0 1 a nan", RANGE_BAD);
	ranges_refused ("range 0 1 a x", RANGE_BAD);
	ranges_refused ("range 0 1 a 1x", RANGE_BAD);
	ranges_refused ("range 0 1 a 0 1x", RANGE_BAD);
	ranges_refused ("range 0 1 a 0 -1", RANGE_BAD);
	ranges_refused ("range 0 1 a 0 1e6", RANGE_BAD);
	ranges_refused ("range 0 1 a 0 nan", RANGE_BAD);
	// the failing line is counted
	ranges_refused ("range 0 1 a 0\nrange x 1 a 0", "frame mapping line 2: a number is not valid");
	TEST_CHECK (range_count == 2);
}

static void test_range_limits (void)	// FRM-35
{
	char	name[48], text[200];
	char	*many = repeat ("range 0 1 a 0\n", FRM_MAX_RANGES);
	char	*more = (char *)malloc (strlen (many) + 40);
	char	*pad;
	static const char *others[] = {"use u", "state a 0 1", "states auto", "blend a a 1", "blendmode linear", "layer a rigid hold a", "event frame 0 eject", "mute sound a.wav",
		"skin x"};
	int		i;

	reset ();
	memset (name, 'c', 31);
	name[31] = 0;
	sprintf (text, "range 0 1 %s 0", name);
	ranges_ok (text, 1);
	TEST_CHECK (!strcmp (ranges[0].clip, name));
	sprintf (text, "range 0 1 %s 0", "ccccccccccccccccccccccccccccccccccccccccc");
	ranges_ok (text, 1);
	TEST_CHECK (!strcmp (ranges[0].clip, name));											// the clip name is cut to 31 bytes
	ranges_ok (many, FRM_MAX_RANGES);
	sprintf (more, "%srange 0 1 a 0", many);
	ranges_refused (more, "frame mapping: too many ranges");
	TEST_CHECK (range_count == FRM_MAX_RANGES);
	for (i = 0; i < (int)(sizeof(others) / sizeof(others[0])); i++)
	{
		sprintf (text, "%s\nrange 0 1 a 0", others[i]);
		ranges_ok (text, 1);																// the declaration's lines are skipped unread
		sprintf (text, "%s with words that mean nothing", others[i]);
		ranges_ok (text, 0);
	}
	ranges_refused ("rangex 0 1 a 0", RANGE_USAGE);
	ranges_ok ("range 0 1 a 0; # range x\nrange 1 1 b 0", 2);
	pad = repeat (" x", 64);
	sprintf (more, "range 0 1 a 0%s", pad);
	ranges_refused (more, "frame mapping line 1: too many items");
	free (pad);
	ranges_refused ("\xEF\xBB\xBFrange 0 1 a 0", RANGE_USAGE);								// a byte order mark is not skipped here
	free (many);
	free (more);
}

// ranges written over leftover bytes: each clip name is followed by zeros
static void test_range_names (void)	// FRM-35
{
	static const char	*text = "range 0 1 a 0\nrange 1 2 ccccccccccccccccccccccccccccccccccccccc 0\nrange 3 1 bb 0";
	int					i;

	reset ();
	memset (ranges, 0x5A, sizeof(ranges));
	TEST_CHECK (FRM_ParseRanges (text, ranges, &range_count, msg, MSG_SIZE) == 1 && range_count == 3);
	for (i = 0; i < range_count; i++)
		TEST_CHECK_ (only_zeros_after (ranges[i].clip, sizeof(ranges[i].clip)), "range %d", i);
	TEST_CHECK (!strcmp (ranges[2].clip, "bb") && strlen (ranges[1].clip) == 31);
}

// ---- the queries ----

static void test_state_of (void)	// FRM-36
{
	reset ();
	DECLARES (6, "state a 0 2\nstate b 3 2");
	TEST_CHECK (FRM_StateOf (NULL, 0) == -1);
	TEST_CHECK (FRM_StateOf (def, -1) == -1 && FRM_StateOf (def, 0) == 0 && FRM_StateOf (def, 1) == 0 && FRM_StateOf (def, 2) == -1);
	TEST_CHECK (FRM_StateOf (def, 3) == 1 && FRM_StateOf (def, 4) == 1 && FRM_StateOf (def, 5) == -1 && FRM_StateOf (def, 1000) == -1);
	DECLARES (6, "blend * * 1");
	TEST_CHECK (FRM_StateOf (def, 0) == -1);
}

static void test_blend_for (void)	// FRM-36
{
	float	sec;
	int		curve;

	reset ();
	DECLARES (4, "state a 0 1\nstate b 1 1");
	FRM_BlendFor (def, 0, 1, &sec, &curve);
	TEST_CHECK (sec == 0.1f && curve == RANIM_LINEAR);									// no blend lines: a tenth of a second, linear
	DECLARES (4, "state a 0 1\nstate b 1 1\nblend * * 0.3\nblend a * 0.4 smooth\nblend * b 0.5\nblend a b 0.6");
	FRM_BlendFor (def, 0, 1, &sec, &curve);
	TEST_CHECK (sec == 0.6f && curve == RANIM_LINEAR);									// both named
	FRM_BlendFor (def, 0, 0, &sec, &curve);
	TEST_CHECK (sec == 0.4f && curve == RANIM_SMOOTH);									// from named
	FRM_BlendFor (def, 1, 1, &sec, &curve);
	TEST_CHECK (sec == 0.5f && curve == RANIM_LINEAR);									// to named
	FRM_BlendFor (def, 1, 0, &sec, &curve);
	TEST_CHECK (sec == 0.3f);															// neither
	FRM_BlendFor (def, -1, 1, &sec, &curve);
	TEST_CHECK (sec == 0.5f);															// from no state: only the lines from *
	FRM_BlendFor (def, -1, 0, &sec, &curve);
	TEST_CHECK (sec == 0.3f);
	DECLARES (4, "state a 0 1\nblend * * 1\nblend * * 2 smooth");
	FRM_BlendFor (def, 0, 0, &sec, &curve);
	TEST_CHECK (sec == 2 && curve == RANIM_SMOOTH);										// of equals, the later
}

static void test_input_contract (void)	// FRM-37
{
	reset ();
	DECLARES (1, "state a 0 1");
	REFUSED (1, "state a 1 1", "sidecar line 1: state 'a': frames 1 + 1 do not fit the model's 1 frames");
	DECLARES (RANIM_MAX_FRAMES, "state a 1023 1\nevent frame 1023.5 eject");
	REFUSED (RANIM_MAX_FRAMES, "state a 1024 1", "sidecar line 1: state 'a': frames 1024 + 1 do not fit the model's 1024 frames");
	TEST_CHECK (run_with (5, "use z.frames", read_full, msg, MSG_SIZE) == 1);
	NOTHING (0, "");
	REFUSED (0, "event frame 0 eject", "sidecar line 1: event frame: position 0 is outside the model's 0 frames (0 to below 0)");
	names ("a1 a2");
	DECLARES (2, "states auto");
	names_arg = NULL;
	run_with (2, "states auto", NULL, msg, MSG_SIZE);
	TEST_CHECK (!strcmp (msg, "sidecar line 1: 'states auto' needs frame names, and this model has none (an original MD2 / MDX has them, a replacement does not)"));
}

// ---- damaged text ----

static unsigned	rng_state;

static unsigned rng (void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

static void check_states (int nf)
{
	int		i, j;

	for (i = 0; i < def->num_states; i++)
	{
		const ranim_state_t	*s = &def->states[i];

		TEST_CHECK (memchr (s->name, 0, sizeof(s->name)) && s->name[0] && s->first >= 0 && s->count >= 1 && s->first + s->count <= nf);
		for (j = 0; j < i; j++)
			TEST_CHECK (s->first >= def->states[j].first + def->states[j].count || def->states[j].first >= s->first + s->count);
	}
	for (i = 0; i < def->num_blends; i++)
		TEST_CHECK (def->blends[i].from >= -1 && def->blends[i].from < def->num_states && def->blends[i].to >= -1 && def->blends[i].to < def->num_states);
}

static void check_layers (int nf)
{
	int		i, j;

	for (i = 0; i < def->num_layers; i++)
	{
		const ranim_layer_t	*L = &def->layers[i];

		TEST_CHECK (memchr (L->name, 0, sizeof(L->name)) && L->num_frames >= 0 && L->num_frames <= 8 && L->max_instances >= 1 && L->max_instances <= RANIM_MAX_INST);
		for (j = 0; j < L->num_frames; j++)
			TEST_CHECK (L->frames[j] >= 0 && L->frames[j] < nf);
	}
}

static void check_events (int nf)
{
	int		i;

	for (i = 0; i < def->num_events; i++)
	{
		const ranim_event_t	*e = &def->events[i];

		TEST_CHECK (memchr (e->sound, 0, sizeof(e->sound)) && memchr (e->clip, 0, sizeof(e->clip)) && memchr (e->file, 0, sizeof(e->file)));
		TEST_CHECK (e->pos == -1 || (e->pos >= 0 && e->pos <= nf));
	}
	for (i = 0; i < def->num_mutes; i++)
		TEST_CHECK (memchr (def->mutes[i].sound, 0, sizeof(def->mutes[i].sound)));
}

// every count of the declaration is within its limit, and its frames and states are in range
static void check_def (int nf)
{
	TEST_CHECK (def->num_states >= 0 && def->num_states <= RANIM_MAX_STATES && def->num_blends >= 0 && def->num_blends <= RANIM_MAX_BLENDS);
	TEST_CHECK (def->num_layers >= 0 && def->num_layers <= RANIM_MAX_LAYERS && def->num_events >= 0 && def->num_events <= RANIM_MAX_EVENTS);
	TEST_CHECK (def->num_mutes >= 0 && def->num_mutes <= RANIM_MAX_MUTES && def->hash);
	check_states (nf);
	check_layers (nf);
	check_events (nf);
}

static unsigned	last_hash;

// parses any text twice: both runs must agree, and a declaration must pass check_def
static void damaged_one (int nf, const char *text)
{
	char	first[MSG_SIZE];
	int		r1, r2;

	r1 = run (nf, text);
	strcpy (first, msg);
	if (r1 == 1)
	{
		check_def (nf);
		last_hash = def->hash;
	}
	TEST_CHECK_ (r1 >= -1 && r1 <= 1, "returned %d", r1);
	TEST_CHECK_ ((r1 == -1) == (first[0] != 0), "message '%s' for %d", first, r1);
	r2 = run (nf, text);
	TEST_CHECK_ (r1 == r2 && !strcmp (first, msg) && (r1 != 1 || def->hash == last_hash), "'%s' gave two answers", text);
}

static const char *valid_texts[] =
{
	"state stand 0 3 loop\nstate run 3 2 free 0.5\nblend stand run 0.2 smooth\nblend * * 0.1\nblendmode linear\n",
	"state a 0 2\nstate b 2 2\nlayer x rigid offset 1 2 3 angles 4 5 6 hold a,b in 0.1 out 0.2 smooth\nlayer y rigid shot enter b jitter 0.5 max 2 while a in 0.1 out 0.1\n",
	"state a 0 4\nlayer s rigid shot frame 0 1 2 in 0.1\nevent frame 1.5 sound a.wav volume -6\nevent clip walk 0.5 eject\nmute sound m.wav\n",
	"use u.frames\nstate c 3 1 # note; more\nrange 0 1 x 0\nevent frame 3 sound b.ogg\n",
	"states auto loop\nblend run1 stand1 0.3\n",
};

#define EDIT_MAX	600

// swaps two characters of the text
static void edit_swap (char *edit, int len)
{
	int		a = rng () % len, b = rng () % len;
	char	c = edit[a];

	edit[a] = edit[b];
	edit[b] = c;
}

// replaces the first number after a random place with another
static void edit_number (char *edit)
{
	static const char	*numbers[] = {"-1", "0", "1", "1e9", "nan", "64", "65", "1024", "99999999999", "0.5", "x"};
	const char	*num = numbers[rng () % (sizeof(numbers) / sizeof(numbers[0]))];
	char		*p = edit + rng () % strlen (edit), *end;

	while (*p && !(*p >= '0' && *p <= '9'))
		p++;
	if (!*p)
		return;
	end = p;
	while (*end >= '0' && *end <= '9')
		end++;
	memmove (p + strlen (num), end, strlen (end) + 1);
	put_bytes (p, num, strlen (num));
}

// repeats the text before the first newline after a random place, right after that newline
static void edit_line (char *edit)
{
	char	*p = strchr (edit + rng () % strlen (edit), '\n');

	if (!p || strlen (edit) + (size_t)(p - edit) >= EDIT_MAX - 1)
		return;
	memmove (p + 1 + (p - edit), p, strlen (p) + 1);
	memcpy (p + 1, edit, p - edit);
}

// every truncation of a text, and every byte of it set to each of five values
static void damage_bytes (int nf, const char *src)
{
	static const unsigned char	bytes[] = {0x00, 0x0A, 0x3B, 0x23, 0xFF};
	char	text[EDIT_MAX];
	int		i, k, n = (int)strlen (src);

	for (i = 0; i <= n; i++)
	{
		memcpy (text, src, i);
		text[i] = 0;
		damaged_one (nf, text);
	}
	for (i = 0; i < n; i++)
		for (k = 0; k < 5; k++)
		{
			memcpy (text, src, n + 1);
			text[i] = (char)bytes[k];
			damaged_one (nf, text);
		}
}

static void test_damaged_text (void)	// FRM-38
{
	char	edit[EDIT_MAX];
	int		t, i, nf = 6;

	reset ();
	use_file ("u.frames", "state u 0 1\nevent frame 0 sound a.wav\n");
	names ("stand1 stand2 run1 run2 run3 jump1");
	for (t = 0; t < 5; t++)
	{
		damaged_one (nf, valid_texts[t]);
		damage_bytes (nf, valid_texts[t]);
	}
	rng_state = 0x2545F491u;
	for (i = 0; i < 20000; i++)
	{
		const char	*src = valid_texts[rng () % 5];

		strcpy (edit, src);
		switch (rng () % 3)
		{
		case 0:
			edit_swap (edit, (int)strlen (src));
			break;
		case 1:
			edit_number (edit);
			break;
		default:
			edit_line (edit);
			break;
		}
		damaged_one (nf, edit);
	}
}

static void test_workspace_reuse (void)	// FRM-34
{
	frm_work_t	*fresh;
	frm_input_t	in;
	frm_sounds_t	s2;
	char		msg2[MSG_SIZE];
	char		*a, *b;
	size_t		size;
	int			r;
	static const char	*big = "state a 0 2 loop\nstate b 2 2\nblend a b 1\nlayer x rigid hold a\nevent frame 0 sound a.wav\nmute sound m.wav\nblendmode linear";
	static const char	*tiny = "state z 0 1";

	reset ();
	TEST_CHECK (run (4, big) == 1);
	TEST_CHECK (run (4, "foo") == -1 && !strcmp (msg, "sidecar line 1: unknown keyword 'foo'"));
	TEST_CHECK (run (4, tiny) == 1);										// no state kept from the two before
	STATES ("z:0+1");
	TEST_CHECK (def->num_blends == 0 && def->num_layers == 0 && def->num_events == 0 && def->num_mutes == 0 && def->blendmode == RANIM_BLEND_LOCAL);
	TEST_CHECK (snd.count == 0);
	a = (char *)malloc (FRM_DefSize (work));
	FRM_DefWrite (work, a);
	size = FRM_DefSize (work);
	fresh = (frm_work_t *)malloc (FRM_WorkSize ());
	memset (fresh, 0x5A, FRM_WorkSize ());
	in.text = tiny;
	in.num_frames = 4;
	in.frame_names = NULL;
	in.read = NULL;
	in.ctx = NULL;
	r = FRM_Parse (fresh, &in, &s2, msg2, sizeof(msg2));
	TEST_CHECK (r == 1 && FRM_DefSize (fresh) == size);
	b = (char *)malloc (size);
	FRM_DefWrite (fresh, b);
	TEST_CHECK (!memcmp (a + sizeof(ranim_def_t), b + sizeof(ranim_def_t), size - sizeof(ranim_def_t)));
	TEST_CHECK (((ranim_def_t *)a)->hash == ((ranim_def_t *)b)->hash);
	free (a);
	free (b);
	free (fresh);
}

static void test_range_message_size (void)	// FRM-35
{
	char	tiny[8];
	char	*many = repeat ("range 0 1 a 0\n", FRM_MAX_RANGES);
	char	*more = (char *)malloc (strlen (many) + 40);

	reset ();
	memset (tiny, 'X', sizeof(tiny));
	TEST_CHECK (ranges_with ("range x 1 a 0", tiny, 0) == 0 && tiny[0] == 'X');			// no room: nothing is written
	TEST_CHECK (ranges_with ("range", tiny, 0) == 0 && tiny[0] == 'X');
	TEST_CHECK (ranges_with ("foo bar", tiny, 0) == 0 && tiny[0] == 'X');
	TEST_CHECK (ranges_with ("range x 1 a 0", tiny, sizeof(tiny)) == 0 && !strcmp (tiny, "frame m"));
	sprintf (more, "%srange 0 1 a 0", many);
	TEST_CHECK (ranges_with (more, tiny, 0) == 0 && range_count == FRM_MAX_RANGES);
	memset (tiny, 'X', sizeof(tiny));
	TEST_CHECK (ranges_with ("range 0 0 a 0", tiny, 0) == 0 && tiny[0] == 'X');
	free (many);
	free (more);
}

static void test_sound_missing (void)	// FRM-29
{
	frm_sound_t	s;
	char		out[100];

	reset ();
	memset (&s, 0, sizeof(s));
	strcpy (s.label, "sidecar");
	strcpy (s.name, "gen/a.wav");
	s.line = 3;
	FRM_SoundMissing (&s, out, sizeof(out));
	TEST_CHECK_ (!strcmp (out, "sidecar line 3: event: sound/gen/a.wav does not exist"), "'%s'", out);
	s.mute = 1;
	strcpy (s.label, "u.frames");
	FRM_SoundMissing (&s, out, sizeof(out));
	TEST_CHECK_ (!strcmp (out, "u.frames line 3: mute sound: sound/gen/a.wav does not exist"), "'%s'", out);
	memset (out, 'X', sizeof(out));
	FRM_SoundMissing (&s, out, 0);
	TEST_CHECK (out[0] == 'X');
	FRM_SoundMissing (&s, out, 20);
	TEST_CHECK_ (!strcmp (out, "u.frames line 3: mu"), "'%s'", out);
	// the name a text gives is the one reported
	use_file ("u.frames", "event frame 0 sound gen/b.ogg");
	DECLARES (5, "mute sound gen/a.wav\nuse u.frames");
	FRM_SoundMissing (&snd.list[1], out, sizeof(out));
	TEST_CHECK_ (!strcmp (out, "u.frames line 1: event: sound/gen/b.ogg does not exist"), "'%s'", out);
	FRM_SoundMissing (&snd.list[0], out, sizeof(out));
	TEST_CHECK_ (!strcmp (out, "sidecar line 1: mute sound: sound/gen/a.wav does not exist"), "'%s'", out);
}

// frame names that hold a space
static void test_auto_spaces (void)	// FRM-14
{
	reset ();
	memset (frame_names, 0, sizeof(frame_names));
	put_bytes (frame_names, "a b1", 4);
	put_bytes (frame_names + 16, "a b2", 4);
	put_bytes (frame_names + 32, "x  1", 4);
	put_bytes (frame_names + 48, "y_ _2", 5);
	names_arg = frame_names;
	DECLARES (4, "states auto");
	STATES ("a_b:0+2 x:2+1 y:3+1");														// a space inside becomes '_', trailing ones and underscores go
}

// pinned hashes, one per declaration, so a change to how the hash is made is caught; the last text's hash is 0, stored as 1
static void test_definition_hashes (void)	// FRM-33
{
	static const struct
	{
		int				nf;
		const char		*text;
		unsigned		hash;
	} want[] =
	{
		{8, "state a 0 1\n", 1112329917u},
		{8, "state idle 0 4 loop\nstate walk 4 4 free 0.25\n", 1757895571u},
		{8, "# generated: states, blends and a rigid layer\nstate idle 0 4 loop\nstate walk 4 4 loop\nblend * * 0.2 smooth\nblend idle walk 0.3\n"
			"layer lean rigid offset 0 0 4 angles 0 10 0 hold walk in 0.1 out 0.2 smooth\n", 2625421114u},
		{47, "# Tommy gun, Weapon_Generic (ent, 3, 29, 40, 46)\nstate draw    0  4\nstate fire    4  2  free 0.1\nstate reload  6  24\n"
			"state idle    30 11 loop\nstate putaway 41 6\nblend idle fire 0.05\nblend fire idle 0.25 smooth\n"
			"layer settle rigid offset -1 0 0                    hold fire in 0.08 out 0.30 smooth\n"
			"layer judder rigid offset -0.12 0 0.03 angles -0.35 0 0   shot frame 4 5 in 0.015 out 0.085 jitter 0.35 while fire\n", 4058502672u},
		{8, "blendmode linear\nstate a 0 1\n", 4062220204u},
		{8, "event frame 1 sound gen/a.wav\nmute sound gen/b.wav\n", 1268118805u},
		{8, "state ex1drg 0 1\n", 604477703u},
		{8, "state ex1drf 0 1\n", 1u},				// the hash of the bytes is 0
	};
	int		i;

	reset ();
	for (i = 0; i < (int)(sizeof(want) / sizeof(want[0])); i++)
	{
		DECLARES (want[i].nf, want[i].text);
		TEST_CHECK_ (def->hash == want[i].hash, "hash %u, wanted %u for '%s'", def->hash, want[i].hash, want[i].text);
	}
}

TEST_LIST = {
	{ "declares_nothing", test_declares_nothing },
	{ "line_ends", test_line_ends },
	{ "items_and_comments", test_items_and_comments },
	{ "white_space", test_white_space },
	{ "line_length", test_line_length },
	{ "word_count", test_word_count },
	{ "byte_order_marks", test_byte_order_marks },
	{ "encodings", test_encodings },
	{ "keywords", test_keywords },
	{ "state_names", test_state_names },
	{ "state_numbers", test_state_numbers },
	{ "state_overlap", test_state_overlap },
	{ "state_flags", test_state_flags },
	{ "states_syntax", test_states_syntax },
	{ "auto_runs", test_auto_runs },
	{ "auto_names", test_auto_names },
	{ "auto_limits", test_auto_limits },
	{ "blend_lines", test_blend_lines },
	{ "blend_limits", test_blend_limits },
	{ "blendmode", test_blendmode },
	{ "layer_head", test_layer_head },
	{ "layer_placement", test_layer_placement },
	{ "layer_hold", test_layer_hold },
	{ "shot_triggers", test_shot_triggers },
	{ "layer_options", test_layer_options },
	{ "event_head", test_event_head },
	{ "event_frame", test_event_frame },
	{ "event_clip", test_event_clip },
	{ "event_tail", test_event_tail },
	{ "sound_names", test_sound_names },
	{ "eject_events", test_eject_events },
	{ "mute_lines", test_mute_lines },
	{ "recorded_names", test_recorded_names },
	{ "recorded_names_most", test_recorded_names_most },
	{ "use_lines", test_use_lines },
	{ "use_limits", test_use_limits },
	{ "use_buffers", test_use_buffers },
	{ "message_buffer", test_message_buffer },
	{ "definition_block", test_definition_block },
	{ "definition_names", test_definition_names },
	{ "workspace_reuse", test_workspace_reuse },
	{ "range_lines", test_range_lines },
	{ "range_limits", test_range_limits },
	{ "range_names", test_range_names },
	{ "state_of", test_state_of },
	{ "blend_for", test_blend_for },
	{ "input_contract", test_input_contract },
	{ "damaged_text", test_damaged_text },
	{ "sound_missing", test_sound_missing },
	{ "auto_spaces", test_auto_spaces },
	{ "definition_hashes", test_definition_hashes },
	{ "range_message_size", test_range_message_size },
	{ NULL, NULL }
};
