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
/*
 * kplog.c: the logging framework (new in this engine, not in the original game). See kplog.h.
 *
 * Records live in a ring (16384 headers, 1 MB of text). The console draws from it, the file sink formats each record as
 * one logfmt line into a 64 KB buffer that goes to disk at the end of the frame (at once for warnings and errors), and
 * a crash report writes the ring out. Text arrives as Com_Printf fragments; a record is made at each newline.
 *
 * The log file (last-run.log by default) is in Sys_LogDir, beside crash/. It holds one run: the file of the run before
 * is kept as last-run.prev.log, and the new one says how that run ended (log.prev).
 */
#include "qcommon.h"
#include "kplog.h"
#include "kplog_os.h"
#include "sha256.h"
#include <ctype.h>
#include <inttypes.h>

unsigned char	kplog_max[LA_NUM];
const char		*kplog_area_names[LA_NUM] = { "core", "fs", "net", "server", "client", "game", "sound", "input", "video", "render", "model", "map", "perf" };
const char		*kplog_level_names[LL_NUM] = { "off", "error", "warn", "info", "debug", "trace" };

static unsigned char	lv_keep[LA_NUM], lv_con[LA_NUM], lv_file[LA_NUM];
static cvar_t	*log_file, *log_level, *log_keep, *log_flush, *log_private, *con_loglevel;
static int		log_inited;

double KPLog_Time (void)
{
	return log_inited ? KPLog_OsClock () : 0;
}

// ---------------------------------------------------------------------------------------------------------------------

static int		log_frame;
static unsigned	log_count[LL_NUM];	// records made per level (KPLog_Count)
static kplog_consink_t	log_consink;

// ---------------------------------------------------------------------------------------------------------------------
// the ring

#define RING_RECS	16384			// a power of two
#define RING_TEXT	(1 << 20)		// a power of two
#define MAX_LINE	4096

// the console: info, but the perf windows (every perf_window seconds) only in the file and the ring
#define CON_LOGLEVEL_DEFAULT	"info,perf=warn"

#define MAX_LOGPATH			1024			// the log file's full path
#define FILE_ORDINARY_MAX	(1 << 20)		// a log file takes records below warn up to this size (then one log.full line),
#define FILE_TOTAL_MAX		(4 << 20)		// warnings up to this one, and errors always

typedef struct
{
	double			t;
	int				frame, realtime;
	unsigned		off;			// text_next when the text was written
	unsigned short	len;
	unsigned char	level, area, flags;
} rec_t;

static rec_t	ring_recs[RING_RECS];
static unsigned	rec_next;
static char		ring_text[RING_TEXT];
static unsigned	text_next;

// the line being assembled from fragments
static char		pend[MAX_LINE];
static int		pend_len, pend_active, pend_area, pend_level, pend_flags;

// the file sink
static kplog_file_t	*file_h;
static char		file_name[MAX_LOGPATH];
static char		file_buf[65536];
static int		file_len;
static int		file_size, file_full;		// bytes written to the file; whether log.full was written

// the last record written to the file, and how often it came again since (written as log.repeats when another comes)
static char		last_text[MAX_LINE];
static int		last_level, last_area, last_flags, last_frame, last_repeats;
static double	last_t;

unsigned KPLog_Count (int level)
{
	return (unsigned)level < LL_NUM ? log_count[level] : 0;
}

int KPLog_FrameCount (void)
{
	return log_frame;
}

static int RecValid (unsigned seq)
{
	rec_t	*r;

	if (rec_next - seq > RING_RECS || seq == rec_next)
		return 0;
	r = &ring_recs[seq & (RING_RECS - 1)];
	return text_next - r->off <= RING_TEXT;
}

unsigned KPLog_First (void)
{
	unsigned	seq;

	KPLog_OsLock ();
	seq = rec_next > RING_RECS ? rec_next - RING_RECS : 0;
	while (seq != rec_next && !RecValid (seq))
		seq++;
	KPLog_OsUnlock ();
	return seq;
}

unsigned KPLog_Next (void)
{
	return rec_next;
}

static void CopyOut (unsigned off, int len, char *buf)
{
	int		i, p;

	p = off & (RING_TEXT - 1);
	if (p + len <= RING_TEXT)
		memcpy (buf, ring_text + p, len);
	else
	{
		i = RING_TEXT - p;
		memcpy (buf, ring_text + p, i);
		memcpy (buf + i, ring_text, len - i);
	}
	buf[len] = 0;
}

int KPLog_Record (unsigned seq, logrecord_t *out, char *buf, int bufsize)
{
	rec_t	*r;
	int		len;

	KPLog_OsLock ();
	if (!RecValid (seq))
	{
		KPLog_OsUnlock ();
		return 0;
	}
	r = &ring_recs[seq & (RING_RECS - 1)];
	len = r->len < bufsize - 1 ? r->len : bufsize - 1;
	CopyOut (r->off, len, buf);
	out->seq = seq;
	out->t = r->t;
	out->frame = r->frame;
	out->realtime = r->realtime;
	out->level = r->level;
	out->area = r->area;
	out->flags = r->flags;
	out->len = len;
	out->text = buf;
	KPLog_OsUnlock ();
	return 1;
}

// ---------------------------------------------------------------------------------------------------------------------
// formatting

// Text is put together by hand into a buffer of fixed size, which cuts what does not fit. The crash report is made from
// the same functions as the log file, and from a signal handler, which may not call the printf family (or anything that
// takes a lock or allocates), so none of them is used here, and the numbers are written as printf writes them.
typedef struct
{
	char	*s;
	int		len;
	int		size;		// the characters s can take, not counting the terminator that EndBuf puts after them
} fmtbuf_t;

static void PutChar (fmtbuf_t *b, int c)
{
	if (b->len < b->size)
		b->s[b->len++] = (char)c;
}

static void PutStr (fmtbuf_t *b, const char *s)
{
	while (*s)
		PutChar (b, *s++);
}

// v as %llu
static void PutUInt (fmtbuf_t *b, unsigned long long v)
{
	char	digits[24];
	int		n = 0;

	do
		digits[n++] = (char)('0' + v % 10);
	while (v /= 10);
	while (n)
		PutChar (b, digits[--n]);
}

// v as %d
static void PutInt (fmtbuf_t *b, int v)
{
	if (v < 0)
		PutChar (b, '-');
	PutUInt (b, v < 0 ? 0ULL - (unsigned long long)(long long)v : (unsigned long long)v);
}

// t as %.3f for a time of this log (0 to 2^31 seconds). In that range t is exactly m / 2^p with p from 22 to 63, which
// gives the thousandths exactly: rounded to the nearest, and to the even one where exactly halfway (0.0625 is 0.062)
static void PutTime (fmtbuf_t *b, double t)
{
	uint64_t	bits, m, rest, half, whole = 0;
	int			p, ms = 0;

	if (t >= 1.0 / 2048 && t < 2147483648.0)		// below, 0.000
	{
		memcpy (&bits, &t, sizeof(bits));
		m = (bits & (((uint64_t)1 << 52) - 1)) | (uint64_t)1 << 52;
		p = 1075 - (int)(bits >> 52);
		whole = m >> p;
		rest = (m & (((uint64_t)1 << p) - 1)) * 1000;		// fits: m has 53 bits
		ms = (int)(rest >> p);
		rest &= ((uint64_t)1 << p) - 1;
		half = (uint64_t)1 << (p - 1);
		if (rest > half || (rest == half && (ms & 1)))
			ms++;
		if (ms == 1000)
		{
			ms = 0;
			whole++;
		}
	}
	PutUInt (b, whole);
	PutChar (b, '.');
	PutChar (b, '0' + ms / 100);
	PutChar (b, '0' + ms / 10 % 10);
	PutChar (b, '0' + ms % 10);
}

static const char *EndBuf (fmtbuf_t *b)
{
	b->s[b->len] = 0;
	return b->s;
}

static int CopyText (char *buf, int size, const char *text);

// s quoted for logfmt when it needs it (space, quote, '=', control or top-bit characters, empty), in b (size characters)
static void Quote (char *b, int size, const char *s)
{
	char				*o;
	const unsigned char	*p;
	int					need;

	need = !*s;
	for (p = (const unsigned char *)s ; *p && !need ; p++)
		if (*p <= ' ' || *p == '"' || *p == '=' || *p == '\\' || *p >= 127)
			need = 1;
	if (!need)
	{
		CopyText (b, size, s);
		return;
	}
	o = b;
	*o++ = '"';
	for (p = (const unsigned char *)s ; *p && o < b + size - 6 ; p++)
	{
		unsigned c = *p & 0x7f;		// the console's coloured characters are plain text in a file

		if (c == '"' || c == '\\')
		{
			*o++ = '\\';
			*o++ = (char)c;
		}
		else if (c == '\n')
		{
			*o++ = '\\';
			*o++ = 'n';
		}
		else if (c == '\t')
		{
			*o++ = '\\';
			*o++ = 't';
		}
		else if (c < ' ' || c == 127)
		{
			*o++ = '\\';
			*o++ = 'x';
			*o++ = "0123456789abcdef"[c >> 4];
			*o++ = "0123456789abcdef"[c & 15];
		}
		else
			*o++ = (char)c;
	}
	*o++ = '"';
	*o = 0;
}

// s quoted for logfmt when it needs it; 8 rotating buffers
const char *KPLog_Q (const char *s)
{
	static char		bufs[8][1024];
	static int		which;
	char			*b = bufs[which++ & 7];

	Quote (b, sizeof(bufs[0]), s);
	return b;
}

// one record as one file line (with the newline); returns its length
static int FormatLine (double t, int frame, int level, int area, int flags, const char *text, char *out, int outsize)
{
	fmtbuf_t	b = { out, 0, outsize - 2 };		// the newline is the last character
	char		quoted[1024];

	PutStr (&b, "t=");
	PutTime (&b, t);
	PutStr (&b, " f=");
	PutInt (&b, frame);
	PutStr (&b, " lvl=");
	PutStr (&b, kplog_level_names[level]);
	PutStr (&b, " area=");
	PutStr (&b, kplog_area_names[area]);
	PutChar (&b, ' ');
	if (flags & LF_EVENT)
	{
		PutStr (&b, "ev=");
		PutStr (&b, text);
	}
	else
	{
		Quote (quoted, sizeof(quoted), text);
		PutStr (&b, "ev=print");
		PutStr (&b, (flags & LF_CHAT) ? " chat=1" : "");
		PutStr (&b, " msg=");
		PutStr (&b, quoted);
	}
	b.s[b.len++] = '\n';		// there is room: the text stopped two characters short of the end
	b.s[b.len] = 0;
	return b.len;
}

// ---------------------------------------------------------------------------------------------------------------------
// privacy (log_private 1, the default): what the log file and a crash report get has the home folder as ~, the user name
// as <user>, the values of password cvars and the word after a word that names a password as ***, internet addresses
// without their last part, rcon and say commands without their arguments, and no chat. The ring and the console
// keep the text as it was printed.

#define PRIV_SECRETS	8

static char		priv_home[MAX_LOGPATH], priv_user[64];
static cvar_t	*priv_vars[PRIV_SECRETS];			// the cvars named *password* (PrivacyFrame)
static char		priv_secret[PRIV_SECRETS][256];		// their values, copied on the main thread
static int		priv_numvars;
static int		priv_on = 1;						// log_private, copied on the main thread
static const char	*priv_commands[] = { "rcon", "say", "say_team" };	// commands written without their arguments

static int IsSep (int c)
{
	return c == '/' || c == '\\';
}

static int IsDigit (int c)
{
	return c >= '0' && c <= '9';
}

static int Lower (int c)
{
	return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

// a path component ends at a slash, a quote, a space or the end of the text
static int ComponentEnd (int c)
{
	return !c || IsSep (c) || c == '"' || c == ' ';
}

// the length of the path pat at s, 0 when it is not there: letters match in either case, either slash matches either,
// and a doubled backslash (as a quoted logfmt value writes one) matches one
static int PathAt (const char *s, const char *pat)
{
	const char	*p = s;

	for ( ; *pat ; pat++)
	{
		if (IsSep (*pat) && IsSep (*p))
			p += (p[0] == '\\' && p[1] == '\\') ? 2 : 1;
		else if (*p && Lower (*p) == Lower (*pat))
			p++;
		else
			return 0;
	}
	return (int)(p - s);
}

// the first place word is in s, letters in either case; NULL when it is not there
static const char *FindWord (const char *s, const char *word)
{
	int		len = (int)strlen (word);

	for ( ; *s ; s++)
		if (!Q_strncasecmp ((char *)s, (char *)word, len))
			return s;
	return NULL;
}

// text into buf (size characters), cut if it is longer; returns the length copied
static int CopyText (char *buf, int size, const char *text)
{
	buf[0] = 0;
	strncat (buf, text, size - 1);
	return (int)strlen (buf);
}

// puts rep in place of the len characters at s in text (*n long, in a buffer of size characters); returns the end of rep
static char *Splice (char *text, int *n, int size, char *s, int len, const char *rep)
{
	int		at = (int)(s - text), r = (int)strlen (rep), tail = *n - at - len;

	if (at + r + tail > size - 1)
		tail = size - 1 - at - r;
	if (tail < 0)
	{
		r += tail;
		tail = 0;
	}
	memmove (s + r, s + len, tail);
	strncpy (s, rep, r);
	*n = at + r + tail;
	text[*n] = 0;
	return s + r;
}

// the IPv4 address at s (not part of a longer run of digits and dots) and its four parts; its length, 0 when there is none
static int AddressAt (const char *s, int *part)
{
	const char	*p = s;
	int			i, digits;

	for (i = 0 ; i < 4 ; i++)
	{
		if (i && *p++ != '.')
			return 0;
		part[i] = 0;
		for (digits = 0 ; digits < 4 && IsDigit (*p) ; digits++)
			part[i] = part[i] * 10 + *p++ - '0';
		if (!digits || digits > 3 || part[i] > 255)
			return 0;
	}
	if (IsDigit (*p) || (*p == '.' && IsDigit (p[1])))
		return 0;
	return (int)(p - s);
}

// an address that can tell who someone is: not this host, a private or shared network, link-local, multicast or reserved
static int AddressPublic (const int *a)
{
	return !(a[0] == 0 || a[0] == 10 || a[0] == 127 || a[0] >= 224
		|| (a[0] == 100 && a[1] >= 64 && a[1] < 128)
		|| (a[0] == 169 && a[1] == 254)
		|| (a[0] == 172 && a[1] >= 16 && a[1] < 32)
		|| (a[0] == 192 && a[1] == 168));
}

static void PrivacyInit (void)
{
	const char	*home = KPLog_OsHome (), *user = KPLog_OsUser ();
	int			n;

	if (home)
	{
		Com_sprintf (priv_home, sizeof(priv_home), "%s", home);
		for (n = (int)strlen (priv_home) ; n > 0 && IsSep (priv_home[n - 1]) ; )
			priv_home[--n] = 0;
		if (n <= 3)
			priv_home[0] = 0;		// "/" or "C:\" is not a home folder to hide
	}
	if (user && strlen (user) >= 2)
		Com_sprintf (priv_user, sizeof(priv_user), "%s", user);
}

// on the main thread: log_private and the values of the password cvars, which other threads and a crash report cannot
// read from the cvars themselves. The cvars are looked for again every 64 frames.
static void PrivacyFrame (void)
{
	cvar_t	*var;
	int		i, on;

	on = log_private->value != 0;
	if (on != priv_on)
	{
		KPLog_OsLock ();
		priv_on = on;
		KPLog_OsUnlock ();
	}
	if (!(log_frame & 63))
	{
		KPLog_OsLock ();
		priv_numvars = 0;
		for (var = cvar_vars ; var && priv_numvars < PRIV_SECRETS ; var = var->next)
			if (FindWord (var->name, "password"))
				priv_vars[priv_numvars++] = var;
		KPLog_OsUnlock ();
	}
	for (i = 0 ; i < priv_numvars ; i++)
		if (strncmp (priv_secret[i], priv_vars[i]->string, sizeof(priv_secret[i]) - 1))
		{
			KPLog_OsLock ();
			CopyText (priv_secret[i], sizeof(priv_secret[i]), priv_vars[i]->string);
			KPLog_OsUnlock ();
		}
}

// the home folder as ~ and the user name, as a folder name, as <user>
static void HidePaths (char *buf, int *n, int size)
{
	char	*s;
	int		len;

	if (priv_home[0])
		for (s = buf ; *s ; )
		{
			len = PathAt (s, priv_home);
			if (len && ComponentEnd (s[len]))
				s = Splice (buf, n, size, s, len, "~");
			else
				s++;
		}

	len = (int)strlen (priv_user);
	if (len && *n)
		for (s = buf + 1 ; *s ; )
		{
			if (IsSep (s[-1]) && !Q_strncasecmp (s, priv_user, len) && ComponentEnd (s[len]))
				s = Splice (buf, n, size, s, len, "<user>");
			else
				s++;
		}
}

// the values of the password cvars, and a value given after the name of a password (a command line, a typed command, a
// cvar not made yet), as ***
static void HideSecrets (char *buf, int *n, int size)
{
	char	*s;
	int		i, len, quoted;

	for (i = 0 ; i < priv_numvars ; i++)
	{
		len = (int)strlen (priv_secret[i]);
		if (len < 3)
			continue;
		for (s = strstr (buf, priv_secret[i]) ; s ; s = strstr (s, priv_secret[i]))
			s = Splice (buf, n, size, s, len, "***");
	}

	for (s = buf ; (s = (char *)FindWord (s, "password")) != NULL ; )
	{
		while (*s && *s != ' ' && *s != '"')
			s++;
		if (*s == '"')
			s++;
		while (*s == ' ')
			s++;
		quoted = *s == '"' || (s[0] == '\\' && s[1] == '"');
		if (quoted)
			s += 1 + (*s == '\\');
		for (len = 0 ; s[len] && s[len] != '"' && (quoted || s[len] != ' ') ; len++)
			;
		if (quoted && len && s[len - 1] == '\\')
			len--;
		if (len)
			s = Splice (buf, n, size, s, len, "***");
	}
}

// rcon, say and say_team at the start of a record (as the console echoes a typed command, after "]", or as a server prints
// a remote rcon) without their arguments
static void HideCommand (char *buf, int *n)
{
	char	*s = buf;
	int		i, len;

	if (s[0] == ']')
		s += 1 + IsSep (s[1]);
	for (i = 0 ; i < (int)(sizeof(priv_commands) / sizeof(priv_commands[0])) ; i++)
	{
		len = (int)strlen (priv_commands[i]);
		if (!Q_strncasecmp (s, (char *)priv_commands[i], len) && (!s[len] || s[len] == ' '))
		{
			s[len] = 0;
			*n = (int)(s + len - buf);
			return;
		}
	}
}

// the last part of a public internet address as x
static void HideAddresses (char *buf, int *n, int size)
{
	char	*s, *cut;
	int		len, part[4];

	for (s = buf ; *s ; )
	{
		if ((s == buf || (!IsDigit (s[-1]) && s[-1] != '.'))
			&& (len = AddressAt (s, part)) != 0 && AddressPublic (part))
		{
			cut = s + len;
			while (cut[-1] != '.')
				cut--;
			s = Splice (buf, n, size, cut, (int)(s + len - cut), "x");
		}
		else
			s++;
	}
}

// the text a record has in the log file and in a crash report: text itself when log_private is 0, else its private parts
// taken out into buf; NULL when the record is left out
static const char *FileText (int flags, const char *text, char *buf, int size)
{
	int		n;

	if (!priv_on)
		return text;
	if (flags & LF_CHAT)
		return NULL;
	n = CopyText (buf, size, text);
	HidePaths (buf, &n, size);
	HideSecrets (buf, &n, size);
	HideCommand (buf, &n);
	HideAddresses (buf, &n, size);
	return buf;
}

// ---------------------------------------------------------------------------------------------------------------------
// the file sink

static void FileWriteRaw (const char *s, int len)
{
	if (file_h)
		KPLog_OsFileWrite (file_h, s, len);
}

void KPLog_Flush (void)
{
	if (file_len)
	{
		FileWriteRaw (file_buf, file_len);
		file_len = 0;
	}
}

static void FileAppend (const char *s, int len)
{
	if (!file_h)
		return;
	if (file_len + len > (int)sizeof(file_buf))
		KPLog_Flush ();
	if (len > (int)sizeof(file_buf))
	{
		FileWriteRaw (s, len);
		return;
	}
	memcpy (file_buf + file_len, s, len);
	file_len += len;
}

// one line in the file: the record through the privacy filter, counted against the size limits
static void FileLine (double t, int frame, int level, int area, int flags, const char *text)
{
	char	line[MAX_LINE + 256], buf[MAX_LINE];
	int		n;

	text = FileText (flags, text, buf, sizeof(buf));
	if (!text)
		return;
	n = FormatLine (t, frame, level, area, flags, text, line, sizeof(line));
	file_size += n;
	FileAppend (line, n);
}

// a line of the file sink's own (log.start, log.full, log.end): written whatever the levels and the size limits say
static void FileControl (const char *event, const char *fmt, ...)
{
	va_list	args;
	char	text[MAX_LINE];
	int		n;

	n = _snprintf (text, sizeof(text), "%s ", event);
	va_start (args, fmt);
	_vsnprintf (text + n, sizeof(text) - n, fmt, args);
	va_end (args);
	text[sizeof(text) - 1] = 0;
	FileLine (KPLog_Time (), log_frame, LL_INFO, LA_CORE, LF_EVENT, text);
}

// whether the size limits leave room for a record of that level
static int FileRoom (int level)
{
	if (level <= LL_ERROR)
		return 1;
	if (file_size >= FILE_TOTAL_MAX)
		return 0;
	if (level <= LL_WARN || file_size < FILE_ORDINARY_MAX)
		return 1;
	if (!file_full)
	{
		char		text[64];
		fmtbuf_t	b = { text, 0, sizeof(text) - 1 };

		file_full = 1;
		PutStr (&b, "log.full bytes=");
		PutInt (&b, file_size);
		PutStr (&b, " kept=warn");
		FileLine (KPLog_Time (), log_frame, LL_INFO, LA_CORE, LF_EVENT, EndBuf (&b));
	}
	return 0;
}

// how often the last record came again since it was written
static void FileRepeats (void)
{
	char		text[64];
	fmtbuf_t	b = { text, 0, sizeof(text) - 1 };

	if (!last_repeats)
		return;
	if (FileRoom (last_level))
	{
		PutStr (&b, "log.repeats repeats=");
		PutInt (&b, last_repeats);
		FileLine (last_t, last_frame, last_level, last_area, last_flags | LF_EVENT, EndBuf (&b));
	}
	last_repeats = 0;
}

static void FileRecord (double t, int frame, int level, int area, int flags, const char *text)
{
	if (!file_h || (level > lv_file[area] && !(flags & LF_HEADER)))
		return;
	if (!(flags & LF_EVENT) && !text[0])
		return;		// the console's spacing lines say nothing in a file
	if (level == last_level && area == last_area && flags == last_flags && !strcmp (text, last_text))
	{
		last_repeats++;
		last_t = t;
		last_frame = frame;
		return;
	}
	FileRepeats ();
	CopyText (last_text, sizeof(last_text), text);
	last_level = level;
	last_area = area;
	last_flags = flags;
	if (!FileRoom (level))
		return;
	FileLine (t, frame, level, area, flags, text);
	if (level <= LL_WARN || (log_flush && log_flush->value))
		KPLog_Flush ();
}

// ---------------------------------------------------------------------------------------------------------------------
// records

static void Commit (int area, int level, int flags, const char *text, int len)
{
	rec_t		*r;
	unsigned	p;
	int			i;

	if (len > 65535)
		len = 65535;
	r = &ring_recs[rec_next & (RING_RECS - 1)];
	r->t = KPLog_Time ();
	r->frame = log_frame;
	r->realtime = Sys_Milliseconds ();
	r->off = text_next;
	r->len = (unsigned short)len;
	r->level = (unsigned char)level;
	r->area = (unsigned char)area;
	r->flags = (unsigned char)flags;
	p = text_next & (RING_TEXT - 1);
	if (p + len <= RING_TEXT)
		memcpy (ring_text + p, text, len);
	else
	{
		i = RING_TEXT - p;
		memcpy (ring_text + p, text, i);
		memcpy (ring_text, text + i, len - i);
	}
	text_next += len;
	rec_next++;
	log_count[level]++;
	FileRecord (r->t, r->frame, level, area, flags, text);
}

// kplog_max covers the console's levels too (Recompute), so one test says whether any sink wants it
static int Wanted (int area, int level, int flags)
{
	if ((unsigned)area >= LA_NUM)
		return 0;
	return level <= kplog_max[area];
}

void KPLog_Print (int area, int level, int flags, const char *text)
{
	const char	*s;
	int			wanted;

	if (!log_inited)
		KPLog_Init ();
	if ((unsigned)area >= LA_NUM)
		area = LA_CORE;
	s = text;
	if (*s == 1 || *s == 2)
	{
		flags |= LF_ALT;		// the console draws every line of the print in the alternate characters
		s++;
	}
	KPLog_OsLock ();
	while (*s)
	{
		const char	*e;
		int			n;

		if (!pend_active)
		{
			pend_active = 1;
			pend_area = area;
			pend_level = level;
			pend_flags = flags & ~LF_EVENT;
			pend_len = 0;
		}
		else if (level < pend_level && level <= LL_WARN)
			pend_level = level;		// a later fragment can make the line a warning or error, never lift detail to info

		wanted = Wanted (pend_area, pend_level, pend_flags);
		for (e = s ; *e && *e != '\n' && *e != '\r' ; e++)
			;
		if (*e)
			e++;		// the fragment includes its newline or carriage return
		n = (int)(e - s);
		if (wanted)
		{
			if (log_consink && KPLog_ConsoleWants (pend_area, pend_level, pend_flags))
			{
				char	frag[MAX_LINE];
				int		k = n < MAX_LINE - 1 ? n : MAX_LINE - 1;

				memcpy (frag, s, k);
				frag[k] = 0;
				log_consink (pend_area, pend_level, pend_flags, frag, rec_next);
			}
			if (e[-1] != '\n' && e[-1] != '\r')
			{
				int k = n < MAX_LINE - 1 - pend_len ? n : MAX_LINE - 1 - pend_len;
				memcpy (pend + pend_len, s, k);
				pend_len += k;
			}
			else
			{
				int k = n - 1 < MAX_LINE - 1 - pend_len ? n - 1 : MAX_LINE - 1 - pend_len;
				memcpy (pend + pend_len, s, k);
				pend_len += k;
			}
		}
		if (e[-1] == '\n')
		{
			pend[pend_len] = 0;
			if (wanted && pend_level <= kplog_max[pend_area])
				Commit (pend_area, pend_level, pend_flags, pend, pend_len);
			pend_active = 0;
		}
		else if (e[-1] == '\r')
			pend_active = 0;		// the line is overwritten on screen (a progress line); it makes no record
		s = e;
	}
	KPLog_OsUnlock ();
}

void KPLog_Printf (int area, int level, const char *fmt, ...)
{
	va_list	args;
	char	msg[MAX_LINE];

	if (!log_inited)
		KPLog_Init ();
	if ((unsigned)area >= LA_NUM)
		area = LA_CORE;
	if (level > kplog_max[area])
		return;
	va_start (args, fmt);
	_vsnprintf (msg, sizeof(msg) - 1, fmt, args);
	va_end (args);
	msg[sizeof(msg) - 1] = 0;
	KPLog_Print (area, level, 0, msg);
}

static void EventFlagsV (int area, int level, int flags, const char *event, const char *fmt, va_list args)
{
	char	msg[MAX_LINE];
	int		n;

	if (!log_inited)
		KPLog_Init ();
	if ((unsigned)area >= LA_NUM)
		area = LA_CORE;
	flags |= LF_EVENT;
	if (!(flags & LF_HEADER) && !Wanted (area, level, flags))
		return;
	n = _snprintf (msg, sizeof(msg) - 2, "%s%s", event, (fmt && fmt[0]) ? " " : "");
	if (n < 0)
		n = sizeof(msg) - 2;
	if (fmt && fmt[0])
	{
		int k = _vsnprintf (msg + n, sizeof(msg) - 2 - n, fmt, args);
		n = k < 0 ? (int)sizeof(msg) - 2 : n + k;
	}
	msg[n] = 0;
	KPLog_OsLock ();
	if (log_consink && KPLog_ConsoleWants (area, level, flags))
	{
		msg[n] = '\n';
		msg[n + 1] = 0;
		log_consink (area, level, flags, msg, rec_next);
		msg[n] = 0;
	}
	if (level <= kplog_max[area] || (flags & LF_HEADER))
		Commit (area, level, flags, msg, n);
	KPLog_OsUnlock ();
}

void KPLog_EventV (int area, int level, const char *event, const char *fmt, va_list args)
{
	EventFlagsV (area, level, 0, event, fmt, args);
}

// a fact about the run, kept whatever log_keep says and always written to the log file, at debug on the console
void KPLog_Header (const char *event, const char *fmt, ...)
{
	va_list	args;

	va_start (args, fmt);
	EventFlagsV (LA_CORE, LL_DEBUG, LF_HEADER, event, fmt, args);
	va_end (args);
}

void KPLog_Event (int area, int level, const char *event, const char *fmt, ...)
{
	va_list	args;

	va_start (args, fmt);
	KPLog_EventV (area, level, event, fmt, args);
	va_end (args);
}

// ---------------------------------------------------------------------------------------------------------------------
// levels

// "info", "debug,render=trace,net=off", "*=warn,game=info": items apply left to right from "all off"; a bare level is every area
int KPLog_ParseSpec (const char *spec, unsigned char *levels)
{
	char	item[64], *eq;
	int		i, j, a, l, len;
	const char	*p;

	memset (levels, LL_OFF, LA_NUM);
	for (p = spec ; *p ; )
	{
		while (*p == ',' || *p == ' ' || *p == ';')
			p++;
		for (len = 0 ; p[len] && p[len] != ',' && p[len] != ' ' && p[len] != ';' ; len++)
			;
		if (!len)
			break;
		if (len >= (int)sizeof(item))
			return 0;
		memcpy (item, p, len);
		item[len] = 0;
		p += len;

		eq = strchr (item, '=');
		if (eq)
			*eq++ = 0;
		l = -1;
		for (j = 0 ; j < LL_NUM ; j++)
			if (!Q_stricmp (eq ? eq : item, (char *)kplog_level_names[j]))
				l = j;
		if (l < 0 && (eq ? eq : item)[0] >= '0' && (eq ? eq : item)[0] <= '5' && !(eq ? eq : item)[1])
			l = (eq ? eq : item)[0] - '0';
		if (l < 0)
			return 0;
		if (!eq || !strcmp (item, "*"))
		{
			memset (levels, l, LA_NUM);
			continue;
		}
		a = -1;
		for (i = 0 ; i < LA_NUM ; i++)
			if (!Q_stricmp (item, (char *)kplog_area_names[i]))
				a = i;
		if (a < 0)
			return 0;
		levels[a] = (unsigned char)l;
	}
	return 1;
}

int KPLog_ConsoleWants (int area, int level, int flags)
{
	if ((unsigned)area >= LA_NUM)
		return 0;
	if (area == LA_GAME && level <= LL_INFO)
		return 1;		// what the game says to the player (chat, obituaries, pickups) always reaches the console
	return level <= lv_con[area];
}

static void Recompute (void)
{
	int		i;

	for (i = 0 ; i < LA_NUM ; i++)
	{
		unsigned char m = lv_keep[i];

		if (lv_con[i] > m)
			m = lv_con[i];
		if (file_h && lv_file[i] > m)
			m = lv_file[i];
		kplog_max[i] = m;
	}
	if (kplog_max[LA_GAME] < LL_INFO)
		kplog_max[LA_GAME] = LL_INFO;	// the console always shows these (KPLog_ConsoleWants), so the ring keeps them
}

static void ParseCvar (cvar_t *var, unsigned char *levels, const char *fallback)
{
	if (!KPLog_ParseSpec (var->string, levels))
	{
		KPLog_ParseSpec (fallback, levels);
		Com_Printf ("WARNING: %s \"%s\": expected levels like \"info,render=debug,net=off\" (levels off error warn info debug trace;"
			" areas core fs net server client game sound input video render model map perf); using \"%s\"\n", var->name, var->string, fallback);
	}
}

static void ConsoleLevels (void)
{
	int		i;

	ParseCvar (con_loglevel, lv_con, CON_LOGLEVEL_DEFAULT);
	// Com_DPrintf's old switch: developer and verbose show the debug records
	if (developer && developer->value && verbose && verbose->value)
		for (i = 0 ; i < LA_NUM ; i++)
			if (lv_con[i] < LL_DEBUG)
				lv_con[i] = LL_DEBUG;
}

// ---------------------------------------------------------------------------------------------------------------------
// facts about the machine (into the ring at startup, so every log and every crash report has them)

// the SHA-256 of a file as 64 hex digits, or "unknown" when it cannot be read
static void Sha256File (const char *path, char *hex)
{
	sha256_t		c;
	FILE			*f = fopen (path, "rb");
	unsigned char	buf[65536];
	size_t			got;

	strcpy (hex, "unknown");
	if (!f)
		return;
	SHA256_Init (&c);
	do
	{
		got = fread (buf, 1, sizeof(buf), f);
		SHA256_Update (&c, buf, got);
	} while (got == sizeof(buf));
	if (!ferror (f))
		SHA256_Hex (&c, hex);
	fclose (f);
}

void KPLog_ModuleEvent (const char *what, const char *path, uintptr_t base)
{
	char	hex[SHA256_HEX];

	Sha256File (path, hex);
	KPLog_Header ("module", "name=%s base=0x%08" PRIxPTR " sha256=%s path=%s", what, base, hex, KPLog_Q (path));
}

// ---------------------------------------------------------------------------------------------------------------------
// setup

void KPLog_Init (void)
{
	if (log_inited)
		return;
	KPLog_OsLockInit ();
	KPLog_OsClockStart ();
	log_inited = 1;
	// until the cvars exist: keep debug in the ring, show info on the console, no file
	memset (lv_keep, LL_DEBUG, LA_NUM);
	memset (lv_con, LL_INFO, LA_NUM);
	lv_con[LA_PERF] = LL_WARN;		// as CON_LOGLEVEL_DEFAULT
	memset (lv_file, LL_OFF, LA_NUM);
	Recompute ();
	PrivacyInit ();
	KPLog_OsFacts ();
}

static void FileClose (void)
{
	if (!file_h)
		return;
	FileRepeats ();
	FileControl ("log.end", "bytes=%d", file_size);
	KPLog_Flush ();
	KPLog_OsFileClose (file_h);
	file_h = NULL;
	file_name[0] = 0;
}

// how the run that wrote the log file at path ended, from the file's last lines: "quit" (the log was closed), "crash" (a
// crash or a fatal error), "unknown" (killed, hung, or the power went); NULL when there is no such file
static const char *FileEnd (const char *path)
{
	FILE	*f;
	char	tail[4096];
	long	size;
	size_t	n;

	f = fopen (path, "rb");
	if (!f)
		return NULL;
	fseek (f, 0, SEEK_END);
	size = ftell (f);
	fseek (f, size > (long)sizeof(tail) - 1 ? size - ((long)sizeof(tail) - 1) : 0, SEEK_SET);
	n = fread (tail, 1, sizeof(tail) - 1, f);
	fclose (f);
	tail[n] = 0;
	if (strstr (tail, " area=core ev=crash ") || strstr (tail, " area=core ev=fatal ")
		|| strstr (tail, " area=core ev=sys.error "))
		return "crash";
	if (strstr (tail, " area=core ev=log.end "))
		return "quit";
	return "unknown";
}

// opens log_file, a file name ending in .log, in Sys_LogDir, and writes the ring into it, so the log has the startup
// lines. The file starts empty: the one already there is kept with ".prev" before ".log" (last-run.prev.log)
static void FileOpen (void)
{
	char		path[MAX_LOGPATH], prev[MAX_LOGPATH + 8], text[MAX_LINE];
	const char	*name = log_file->string, *end;
	int			len = (int)strlen (name);
	unsigned	seq;
	logrecord_t	r;
	kplog_file_t	*f;

	if (!len)
		return;
	if (len < 5 || Q_stricmp ((char *)name + len - 4, ".log") || strpbrk (name, "/\\:") || strstr (name, ".."))
	{
		Com_Printf ("WARNING: log_file \"%s\": expected a file name ending in .log, without a folder\n", name);
		return;
	}
	Com_sprintf (path, sizeof(path), "%s/%s", Sys_LogDir (), name);
	Com_sprintf (prev, sizeof(prev), "%s/%.*s.prev.log", Sys_LogDir (), len - 4, name);
	FS_CreatePath (path);

	end = FileEnd (path);
	if (end && !KPLog_OsFileRename (path, prev))
	{
		Com_Printf ("WARNING: log_file: %s is in use by another program\n", path);
		return;
	}
	f = KPLog_OsFileCreate (path);
	if (!f)
	{
		Com_Printf ("WARNING: log_file: cannot open %s (error %u)\n", path, KPLog_OsLastError ());
		return;
	}
	PrivacyFrame ();

	KPLog_OsLock ();
	file_h = f;
	Com_sprintf (file_name, sizeof(file_name), "%s", path);
	file_size = file_full = 0;
	last_text[0] = 0;
	last_level = last_area = last_flags = last_repeats = 0;
	Recompute ();
	FileControl ("log.start", "file=%s log_level=%s log_keep=%s log_private=%s replay_from=%u", KPLog_Q (path),
		KPLog_Q (log_level->string), KPLog_Q (log_keep->string), KPLog_Q (log_private->string), KPLog_First ());
	for (seq = KPLog_First () ; seq != rec_next ; seq++)
		if (KPLog_Record (seq, &r, text, sizeof(text)))
			FileRecord (r.t, r.frame, r.level, r.area, r.flags, r.text);
	KPLog_Header ("log.prev", "end=%s", end ? end : "none");
	KPLog_Flush ();
	KPLog_OsUnlock ();
}

void KPLog_InitCvars (void)
{
	log_file = Cvar_Get ("log_file", "last-run.log", 0);
	log_level = Cvar_Get ("log_level", "info", 0);
	log_keep = Cvar_Get ("log_keep", "debug", 0);
	log_flush = Cvar_Get ("log_flush", "0", 0);
	log_private = Cvar_Get ("log_private", "1", 0);
	con_loglevel = Cvar_Get ("con_loglevel", CON_LOGLEVEL_DEFAULT, 0);	// not archived: a saved level would outlive a changed default

	ParseCvar (log_level, lv_file, "info");
	ParseCvar (log_keep, lv_keep, "debug");
	ConsoleLevels ();
	log_file->modified = log_level->modified = log_keep->modified = con_loglevel->modified = false;
	FileOpen ();
	Recompute ();
}

// end of a host frame: cvar changes, then the file buffer goes to disk
void KPLog_Frame (void)
{
	static float	dev_was = -1, verbose_was = -1;
	int				con_changed = 0;

	log_frame++;
	if (!log_file)
		return;
	PrivacyFrame ();
	if (log_level->modified)
	{
		log_level->modified = false;
		ParseCvar (log_level, lv_file, "info");
	}
	if (log_keep->modified)
	{
		log_keep->modified = false;
		ParseCvar (log_keep, lv_keep, "debug");
	}
	if (log_file->modified)
	{
		log_file->modified = false;
		KPLog_OsLock ();
		FileClose ();
		KPLog_OsUnlock ();
		FileOpen ();
	}
	if (con_loglevel->modified || (developer && developer->value != dev_was) || (verbose && verbose->value != verbose_was))
	{
		con_loglevel->modified = false;
		dev_was = developer ? developer->value : 0;
		verbose_was = verbose ? verbose->value : 0;
		ConsoleLevels ();
		con_changed = 1;
	}
	Recompute ();
	if (con_changed)
		Con_LogLevelsChanged ();
	if (file_len)
	{
		KPLog_OsLock ();
		KPLog_Flush ();
		KPLog_OsUnlock ();
	}
}

void KPLog_Shutdown (void)
{
	if (!log_inited)
		return;
	KPLog_OsLock ();
	FileClose ();
	KPLog_OsUnlock ();
}

void KPLog_SetConsoleSink (kplog_consink_t sink)
{
	log_consink = sink;
}

// ---------------------------------------------------------------------------------------------------------------------
// crash reports (sys_crash.c, and on Unix the signal handler of sys_signal.c). Nothing here takes the lock: the crash
// may have happened while it was held, and the process ends after the report. A thread that logs at the same moment
// can tear a line of the report; it cannot stop the report from being written.

void KPLog_DumpRing (kplog_file_t *file)
{
	char		line[MAX_LINE + 256], text[MAX_LINE], buf[MAX_LINE];
	const char	*shown;
	unsigned	seq, first;
	rec_t		*r;
	int			n, len;

	first = rec_next > RING_RECS ? rec_next - RING_RECS : 0;
	for (seq = first ; seq != rec_next ; seq++)
	{
		if (!RecValid (seq))
			continue;
		r = &ring_recs[seq & (RING_RECS - 1)];
		len = r->len < MAX_LINE - 1 ? r->len : MAX_LINE - 1;
		CopyOut (r->off, len, text);
		shown = FileText (r->flags, text, buf, sizeof(buf));
		if (!shown)
			continue;
		n = FormatLine (r->t, r->frame, r->level, r->area, r->flags, shown, line, sizeof(line));
		KPLog_OsFileWrite (file, line, n);
	}
}

void KPLog_CrashLine (const char *text)
{
	if (!log_inited)
		return;
	Commit (LA_CORE, LL_ERROR, LF_EVENT, text, (int)strlen (text));
	KPLog_Flush ();
}

const char *KPLog_FileName (void)
{
	return file_name;
}
