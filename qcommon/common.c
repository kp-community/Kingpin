/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// common.c -- misc functions used in client and server
#include "qcommon.h"
#include "kpassets_fs.h"
#include "kptimescale.h"
#include "kp_build.h"	// build\gen: the commit this build comes from
#include "kpidentity.h"
#include <limits.h>
#include <setjmp.h>

/* data defined in this file */
cvar_t	*deathmatch;
cvar_t	*verbose;

#define	MAXPRINTMSG	4096


int		com_argc;
char	**com_argv;		// the command line's arguments and a NULL, allocated once (COM_InitArgv)

int		realtime;

jmp_buf abortframe;		// an ERR_DROP occured, exit the entire frame


FILE	*log_stats_file;

cvar_t	*host_speeds;
cvar_t	*log_stats;
cvar_t	*developer;
cvar_t	*timescale;
cvar_t	*fixedtime;
unsigned	com_fixed_ms;		// the game time, in milliseconds, of all the frames run under fixedtime
static cvar_t	*logfile_active;	// 1 = buffer log, 2 = flush after each print
cvar_t	*showtrace;
cvar_t	*dedicated;

static FILE	*logfile;		// qconsole.log (Com_QconsoleLog)

int			server_state;

// host_speeds times
int		time_before_game;
int		time_after_game;
int		time_before_ref;
int		time_after_ref;

/*
============================================================================

CLIENT / SERVER interactions

============================================================================
*/

static int	rd_target;
static char	*rd_buffer;
static int	rd_buffersize;
static void	(*rd_flush)(int target, char *buffer);

void Com_BeginRedirect (int target, char *buffer, int buffersize, void (*flush))
{
	if (!target || !buffer || !buffersize || !flush)
		return;
	rd_target = target;
	rd_buffer = buffer;
	rd_buffersize = buffersize;
	rd_flush = flush;

	*rd_buffer = 0;
}

// sends what was printed since Com_BeginRedirect and turns the redirect off; does nothing when none is active, so Com_Error
// and Com_Quit (which do not return to the command that began it) can call it
void Com_EndRedirect (void)
{
	if (!rd_flush)
		return;

	rd_flush(rd_target, rd_buffer);

	rd_target = 0;
	rd_buffer = NULL;
	rd_buffersize = 0;
	rd_flush = NULL;
}

/*
The level of a plain Com_Printf, guessed from its text (the old prints have no level of their own):
"WARNING..." or "...: warning: ..." is a warning, "ERROR..." or "...: error: ..." an error. Quake II's own conventions mark
detail: a line starting with "..." is a sub-step of an init ("...setting mode", "...enabling GL_EXT_x") and one starting with
"-------" a section ruler ("------- sound initialization -------"); both are debug. Anything else is info.
*/
int Com_PrintLevel (const char *msg)
{
	const char	*s = msg;

	while (*s == 1 || *s == 2 || *s == ' ' || *s == '*' || *s == '\n')
		s++;
	if (!Q_strncasecmp ((char *)s, "WARNING", 7) || strstr (msg, ": warning:"))
		return LL_WARN;
	if (!Q_strncasecmp ((char *)s, "ERROR", 5) || strstr (msg, ": error:"))
		return LL_ERROR;
	if (!strncmp (s, "...", 3) || !strncmp (s, "-------", 7))
		return LL_DEBUG;
	return LL_INFO;
}

/*
=============
Com_PrintText

Every print ends here. The console and the log file are sinks of the log (kplog.c, console.c).
=============
*/
void Com_PrintText (int area, int level, int flags, char *msg)
{
	if (level >= LL_INFO && KPLog_Quiet ())
		return;		// a demo being wound back prints only warnings and errors (sv_demo.c)

	if (rd_target)
	{
		if ((strlen (msg) + strlen(rd_buffer)) > (rd_buffersize - 1))
		{
			rd_flush(rd_target, rd_buffer);
			*rd_buffer = 0;
		}
		strncat (rd_buffer, msg, rd_buffersize - 1 - strlen (rd_buffer));
		return;
	}

	KPLog_Print (area, level, flags, msg);		// the ring, the console and qconsole.log (Com_QconsoleLog)
		
	// also echo to debugging console
	if (level <= LL_INFO)
		Sys_ConsoleOutput (msg);
}

/*
=============
Com_QconsoleLog

The log's text sink: Quake II's qconsole.log (the logfile cvar), kept for old scripts; log_file is the structured log.
Every print that reaches the log, as printed, info or more severe; opened on the first one
=============
*/
static void Com_QconsoleLog (int level, const char *text)
{
	char	name[MAX_OSPATH + 16];

	if (!logfile_active->value || level > LL_INFO)
		return;
	if (!logfile)
	{
		Com_sprintf (name, sizeof(name), "%s/qconsole.log", FS_Gamedir ());
		logfile = FS_fopen (name, "w");
	}
	if (logfile)
		fprintf (logfile, "%s", text);
	if (logfile_active->value > 1)
		fflush (logfile);		// force it to save every time
}

/*
=============
Com_Printf

Both client and server can use this, and it will output
to the apropriate place.
=============
*/
void Com_Printf (char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	va_start (argptr,fmt);
	_vsnprintf (msg, sizeof(msg) - 1, fmt, argptr);
	va_end (argptr);
	msg[sizeof(msg) - 1] = 0;

	Com_PrintText (LA_CORE, Com_PrintLevel (msg), 0, msg);
}

void Com_PrintfEx (int area, int level, int flags, char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	if ((unsigned)area < LA_NUM && !KPLOG_ON (area, level) && !rd_target)
		return;
	va_start (argptr,fmt);
	_vsnprintf (msg, sizeof(msg) - 1, fmt, argptr);
	va_end (argptr);
	msg[sizeof(msg) - 1] = 0;

	Com_PrintText (area, level, flags, msg);
}


/*
================
Com_DPrintf

A Com_Printf that only shows up if the "developer" cvar is set
================
*/
/* a debug record. The console shows it with developer and verbose set (as before) or con_loglevel debug;
   log_keep (default debug) keeps it in memory, so lowering con_loglevel later shows it too. */
void Com_DPrintf (char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];
		
	if (!KPLOG_ON (LA_CORE, LL_DEBUG))
		return;
	if (rd_target && (!developer || !developer->value || !verbose || !verbose->value))
		return;			// a remote console gets them only when they used to show

	va_start (argptr,fmt);
	_vsnprintf (msg, sizeof(msg) - 1, fmt, argptr);
	va_end (argptr);
	msg[sizeof(msg) - 1] = 0;
	
	Com_PrintText (LA_CORE, LL_DEBUG, 0, msg);
}

// Com_Printf / Com_DPrintf of a file that defines KPLOG_AREA (qcommon.h)
void Com_PrintfArea (int area, char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	va_start (argptr,fmt);
	_vsnprintf (msg, sizeof(msg) - 1, fmt, argptr);
	va_end (argptr);
	msg[sizeof(msg) - 1] = 0;

	Com_PrintText (area, Com_PrintLevel (msg), 0, msg);
}

void Com_DPrintfArea (int area, char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	if ((unsigned)area >= LA_NUM)
		area = LA_CORE;
	if (!KPLOG_ON (area, LL_DEBUG))
		return;
	if (rd_target && (!developer || !developer->value || !verbose || !verbose->value))
		return;

	va_start (argptr,fmt);
	_vsnprintf (msg, sizeof(msg) - 1, fmt, argptr);
	va_end (argptr);
	msg[sizeof(msg) - 1] = 0;

	Com_PrintText (area, LL_DEBUG, 0, msg);
}


// why the client is being dropped, for its client.disconnect event (cl_main.c): set by the caller before
// Com_Error ("user", "reconnect", ...) or here ("server" for ERR_DISCONNECT, "error" for any other ERR_DROP); NULL after
const char	*com_drop_reason;
char		com_drop_msg[256];

/*
=============
Com_Error

Both client and server can use this, and it will
do the apropriate things.
=============
*/
void Com_Error (int code, char *fmt, ...)
{
	va_list		argptr1;
	static char		msg[MAXPRINTMSG];
	static	qboolean	recursive;

	if (recursive)
		Sys_Error ("recursive error after: %s", msg);
	recursive = true;

	Com_EndRedirect ();		// the error leaves the command that began a redirect; later output is not its reply

	Sys_AllowTaskSwitch ();

	va_start (argptr1,fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr1);
	va_end (argptr1);
	
	// no record here of its own: ERR_DROP's banner below is an error record (its text starts with ERROR after
	// the stars), ERR_FATAL's is the crash report line (Sys_CrashReport), and a disconnect is not a problem.
	// The client's disconnect event (client.disconnect, cl_main.c) reads why from com_drop_reason / com_drop_msg.
	Com_sprintf (com_drop_msg, sizeof(com_drop_msg), "%s", msg);
	{
		int	n = (int)strlen (com_drop_msg);

		while (n > 0 && (com_drop_msg[n - 1] == '\n' || com_drop_msg[n - 1] == ' '))
			com_drop_msg[--n] = 0;		// "Server disconnected\n"
	}

	if (code == ERR_DISCONNECT)
	{
		if (!com_drop_reason)
			com_drop_reason = "server";
		CL_Drop ();
		com_drop_reason = NULL;
		recursive = false;
		longjmp (abortframe, -1);
	}
	else if (code == ERR_DROP)
	{
		// a drop the user asked for (the disconnect command unwinds through here) is not an error
		if (com_drop_reason)
			Com_DPrintf ("********************\nERROR: %s\n********************\n", msg);
		else
		{
			com_drop_reason = "error";
			Com_Printf ("********************\nERROR: %s\n********************\n", msg);
		}
		SV_Shutdown (va("Server crashed: %s\n", msg), false);
		CL_Drop ();
		com_drop_reason = NULL;
		recursive = false;
		longjmp (abortframe, -1);
	}
	else
	{
		SV_Shutdown (va("Server fatal crashed: %s\n", msg), false);
		CL_Shutdown ();
	}

	if (logfile)
	{
		fclose (logfile);
		logfile = NULL;
	}

	Sys_CrashReport (msg, NULL);	// the log ring to crash/ (sys_crash.c)

	Sys_Error ("%s", msg);
}


/*
=============
Com_Quit

Both client and server can use this, and it will
do the apropriate things.
=============
*/
void Com_Quit (void)
{
	int		scope;

	Com_EndRedirect ();		// quit by rcon: the reply goes out and the shutdown output reaches the console and logs
	CL_LagDump ("quit");
	FS_SourcesOpen (0);		// the quit has begun: no reassembly
	KP_ModulesShutdown ();	// downstream modules, while the server and the client still run
	FS_SourcesDrop ();		// the asset sources' list, and the folders and paks modules mounted, are closed (the loader thread still runs)
	SV_Shutdown ("Server quit\n", false);
	CL_Shutdown ();

	if (logfile)
	{
		fclose (logfile);
		logfile = NULL;
	}

	KPLOG (LA_CORE, LL_INFO, "quit", "frames=%d seconds=%.1f", KPLog_FrameCount (), KPLog_Time ());
	KPLog_Shutdown ();
	for (scope = 0; scope < LO_NUM; scope++)
		KPLog_OnceClear ((logonce_t)scope);

	Sys_Quit ();
}


/*
==================
Com_ServerState
==================
*/
int Com_ServerState (void)
{
	return server_state;
}

/*
==================
Com_VersionNumber

This release's major * 100 + minor, from KP_RELEASE: 122 for "1.22.x". The userinfo "ver" is this
number; the version cvar, the GameSpy gamever and the server's wrong-protocol reply are Com_VersionString, "1.22".
==================
*/
int Com_VersionNumber (void)
{
	const char	*dot = strchr (KP_RELEASE, '.');

	return atoi (KP_RELEASE) * 100 + (dot ? atoi (dot + 1) : 0);
}

// the release as players see it: KP_RELEASE, and a downstream build's version suffix after a space (kpidentity.h)
const char *Com_ReleaseText (void)
{
	return KP_RELEASE KP_ID_RELEASE_TAIL;
}

const char *Com_VersionString (void)
{
	static char	s[16];

	Com_sprintf (s, sizeof(s), "%i.%02i", Com_VersionNumber () / 100, Com_VersionNumber () % 100);
	return s;
}

/*
==================
Com_SetServerState
==================
*/
void Com_SetServerState (int state)
{
	server_state = state;
}



//============================================================================


/*
================
COM_CheckParm

Returns the position (1 to argc-1) in the program's argument list
where the given parameter apears, or 0 if not present
================
*/
int COM_CheckParm (char *parm)
{
	int		i;
	
	for (i=1 ; i<com_argc ; i++)
	{
		if (!strcmp (parm,com_argv[i]))
			return i;
	}
		
	return 0;
}

int COM_Argc (void)
{
	return com_argc;
}

char *COM_Argv (int arg)
{
	if (arg < 0 || arg >= com_argc || !com_argv[arg])
		return "";
	return com_argv[arg];
}

void COM_ClearArgv (int arg)
{
	if (arg < 0 || arg >= com_argc || !com_argv[arg])
		return;
	com_argv[arg] = "";
}


/*
================
COM_InitArgv
================
*/
void COM_InitArgv (int argc, char **argv)
{
	int		i;

	com_argv = malloc (((size_t)argc + 1) * sizeof(*com_argv));
	if (!com_argv)
		Sys_Error ("no memory for the %i command line arguments", argc);
	com_argc = argc;
	for (i=0 ; i<argc ; i++)
	{
		if (!argv[i])
			com_argv[i] = "";
		else if (strlen(argv[i]) >= MAX_TOKEN_CHARS)
			// the original game (and Quake II) replaced it by "" silently, so a long basedir or cddir was dropped without a word
			Sys_Error ("command line argument %i is too long (%i characters, the limit is %i): %.40s... Shorten it (a long folder name for basedir or cddir, a long path in +exec).",
				i, (int)strlen (argv[i]), MAX_TOKEN_CHARS - 1, argv[i]);
		else
			com_argv[i] = argv[i];
	}
	com_argv[argc] = NULL;
}




/// just for debugging
int	memsearch (byte *start, int count, int search)
{
	int		i;
	
	for (i=0 ; i<count ; i++)
		if (start[i] == search)
			return i;
	return -1;
}


char *CopyString (char *in)
{
	char	*out;
	
	out = Z_Malloc (strlen(in)+1);
	strcpy (out, in);
	return out;
}



void Info_Print (char *s)
{
	char	key[512];
	char	value[512];
	char	*o;
	int		l;

	if (*s == '\\')
		s++;
	while (*s)
	{
		o = key;
		while (*s && *s != '\\')
			*o++ = *s++;

		l = o - key;
		if (l < 20)
		{
			memset (o, ' ', 20-l);
			key[20] = 0;
		}
		else
			*o = 0;
		Com_Printf ("%s", key);

		if (!*s)
		{
			Com_Printf ("MISSING VALUE\n");
			return;
		}

		o = value;
		s++;
		while (*s && *s != '\\')
			*o++ = *s++;
		*o = 0;

		if (*s)
			s++;
		Com_Printf ("%s\n", value);
	}
}


/*
==============================================================================

						ZONE MEMORY ALLOCATION

just cleared malloc with counters now...

==============================================================================
*/

#define	Z_MAGIC		0x1d1d

/* spare bytes after each block: the original game DLL's spawn command writes a
   few bytes past the block it allocates (e.g. 'spawn cast_punk' copies 10 bytes
   into 5); the slack keeps that inside our allocation */
#define	Z_SLACK		32


typedef struct zhead_s
{
	struct zhead_s	*prev, *next;
	short	magic;
	short	tag;			// for group free
	int		size;
} zhead_t;

zhead_t		z_chain;
int		z_count, z_bytes;

/*
========================
Z_Free
========================
*/
void Z_Free (void *ptr)
{
	zhead_t	*z;

	z = ((zhead_t *)ptr) - 1;

	if (z->magic != Z_MAGIC)
		Com_Error (ERR_FATAL, "Z_Free: bad magic");

	z->prev->next = z->next;
	z->next->prev = z->prev;

	z_count--;
	z_bytes -= z->size;
	free (z);
}


/*
========================
Z_Stats_f
========================
*/
void Z_Stats_f (void)
{
	Com_Printf ("%i bytes in %i blocks\n", z_bytes, z_count);
}

/*
========================
Z_FreeTags
========================
*/
void Z_FreeTags (int tag)
{
	zhead_t	*z, *next;

	for (z=z_chain.next ; z != &z_chain ; z=next)
	{
		next = z->next;
		if (z->tag == tag)
			Z_Free ((void *)(z+1));
	}
}

/*
========================
Z_TagMalloc
========================
*/
void *Z_TagMalloc (int size, int tag)
{
	zhead_t	*z;
	
	size = size + sizeof(zhead_t) + Z_SLACK;
	z = malloc(size);
	if (!z)
		Com_Error (ERR_FATAL, "Z_Malloc: failed on allocation of %i bytes",size);
	memset (z, 0, size);
	z_count++;
	z_bytes += size;
	z->magic = Z_MAGIC;
	z->tag = tag;
	z->size = size;

	z->next = z_chain.next;
	z->prev = &z_chain;
	z_chain.next->prev = z;
	z_chain.next = z;

	return (void *)(z+1);
}

/*
========================
Z_Malloc
========================
*/
void *Z_Malloc (int size)
{
	return Z_TagMalloc (size, 0);
}

/* Quake II 3.19 has a 1024-byte chktbl[] here for COM_BlockSequenceCRCByte; Kingpin's COM_BlockSequenceCRCByte below uses
   bytedirs instead, so it is gone. */

//============================================================================


/*
====================
COM_BlockSequenceCRCByte

For proxy protecting

// THIS IS MASSIVELY BROKEN!  CHALLENGE MAY BE NEGATIVE
// DON'T USE THIS FUNCTION!!!!!

====================
*/
byte	COM_BlockSequenceCRCByte (byte *base, int length, int sequence, int challenge)
{
	int		checksum;
	byte	buf[68];
	byte	*p;
	float temp;
	unsigned	dir;

	dir = sequence;
	temp = bytedirs[(dir/3) % NUMVERTEXNORMALS][dir % 3];
	temp = LittleFloat(temp);
	p = ((byte *)&temp);

	if (length > 60)
		length = 60;
	memcpy (buf, base, length);

	buf[length] = (sequence & 0xff) ^ p[0];
	buf[length+1] = p[1];
	buf[length+2] = ((sequence>>8) & 0xff) ^ p[2];
	buf[length+3] = p[3];

	dir = (unsigned)sequence + (unsigned)challenge;
	temp = bytedirs[(dir/3) % NUMVERTEXNORMALS][dir % 3];
	temp = LittleFloat(temp);
	p = ((byte *)&temp);

	buf[length+4] = (sequence & 0xff) ^ p[3];
	buf[length+5] = (challenge & 0xff) ^ p[2];
	buf[length+6] = ((sequence>>8) & 0xff) ^ p[1];
	buf[length+7] = ((challenge >> 7) & 0xff) ^ p[0];

	length += 8;

	checksum = LittleLong(Com_BlockChecksum (buf, length));

	checksum &= 0xff;

	return checksum;
}

//========================================================

float	frand(void)
{
	return Q_rand() * (1.0 / Q_RAND_MAX);
}

float	crand(void)
{
	return Q_rand() * (2.0 / Q_RAND_MAX) - 1;
}

/*
=============
Com_Error_f

Just throw a fatal error to
test error shutdown procedures
=============
*/
void Com_Error_f (void)
{
	Com_Error (ERR_FATAL, "%s", Cmd_Argv(1));
}

/*
=============
Com_Crash_f

Writes through a null pointer, to test the crash reports. Both the pointer and what it points to are volatile:
a compiler that sees the pointer can only be null may otherwise drop the write (GCC 13 does)
=============
*/
static void Com_Crash_f (void)
{
	volatile int *volatile	where = NULL;

	*where = 1;		// NOLINT(clang-analyzer-core.NullDereference)
}


/*
============================================================================

The log's settings. The log (kplog.c, kpperf.c) knows no cvars: its cvars are kept here, and a change of one of them, of
developer or verbose, or of a password cvar gives the log its settings again

============================================================================
*/

static cvar_t	*log_file, *log_level, *log_keep, *log_flush, *log_private, *con_loglevel, *run_id, *log_max_mb;
static cvar_t	*perf_window, *perf_hitch_ms;
static cvar_t	*mapname;		// the map the perf window's report names ("" before the server's first map)
static const char	*log_dir;	// the log file's folder (Sys_LogDir), made by Com_LogInit

// a cvar whose value the log file and crash reports write as ***: one with "password" in its name, in either case
static qboolean Com_IsPasswordCvar (const char *name)
{
	return Q_stristr (name, "password") != NULL;
}

// log_max_mb's text as a whole number; 0, which the log warns about, if the text is not one or does not fit an int
static int Com_LogMaxMb (const char *s)
{
	char		*end;
	long long	v;

	if (!s[0] || (s[0] != '-' && (s[0] < '0' || s[0] > '9')))
		return 0;
	v = strtoll (s, &end, 10);
	if (*end || v < INT_MIN || v > INT_MAX)
		return 0;
	return (int)v;
}

static void Com_LogConfigure (void)
{
	kplog_config_t	cfg;
	cvar_t			*var;

	memset (&cfg, 0, sizeof(cfg));
	cfg.dir = log_dir;
	cfg.file = log_file->string;
	cfg.levels[LS_KEEP] = log_keep->string;
	cfg.levels[LS_CONSOLE] = con_loglevel->string;
	cfg.levels[LS_FILE] = log_level->string;
	cfg.console_least = developer->value && verbose->value ? LL_DEBUG : LL_OFF;	// Com_DPrintf's old switch
	cfg.flush = log_flush->value != 0;
	cfg.privacy = log_private->string;
	cfg.run = run_id->string;
	cfg.max_mb = Com_LogMaxMb (log_max_mb->string);
	for (var = cvar_vars ; var && cfg.numsecrets < KPLOG_SECRETS ; var = var->next)
		if (Com_IsPasswordCvar (var->name))
			cfg.secrets[cfg.numsecrets++] = var->string;
	KPLog_Configure (&cfg);
}

// the cvar change hook: a setting of the log changed. Nothing KPLog_Configure calls sets a cvar (its warnings are prints,
// which reach the console, qconsole.log and the terminal), so it never runs inside itself and cfg's strings stay valid
static void Com_LogCvarChanged (cvar_t *var)
{
	if (var == log_file || var == log_level || var == log_keep || var == log_flush || var == log_private || var == log_max_mb
		|| var == con_loglevel || var == developer || var == verbose || Com_IsPasswordCvar (var->name))
		Com_LogConfigure ();
}

// after the configs ran: the log's folder and cvars, then the log's settings, which may open the log file
static void Com_LogInit (void)
{
	char	path[KPLOG_MAX_PATH];

	log_dir = Sys_LogDir ();
	Com_sprintf (path, sizeof(path), "%s/x", log_dir);
	FS_CreatePath (path);		// makes the folders before the last part: the log folder and its parents
	log_file = Cvar_Get ("log_file", "last-run.log", 0);
	log_level = Cvar_Get ("log_level", LOG_LEVEL_DEFAULT, 0);
	log_keep = Cvar_Get ("log_keep", LOG_KEEP_DEFAULT, 0);
	log_flush = Cvar_Get ("log_flush", "0", 0);
	log_private = Cvar_Get ("log_private", "1", 0);
	con_loglevel = Cvar_Get ("con_loglevel", CON_LOGLEVEL_DEFAULT, 0);	// not archived: a saved level would outlive a changed default
	run_id = Cvar_Get ("run_id", "", CVAR_NOSET);		// names a test run, to match the logs of its programs
	log_max_mb = Cvar_Get ("log_max_mb", va ("%d", LOG_MAX_MB_DEFAULT), 0);
	perf_window = Cvar_Get ("perf_window", "10", 0);
	perf_hitch_ms = Cvar_Get ("perf_hitch_ms", "50", 0);
	mapname = Cvar_Get ("mapname", "", 0);		// the server sets it, with its flags, at each map

	Com_LogConfigure ();
	Cvar_SetChangeHook (Com_LogCvarChanged);	// from here on, a change of a setting takes effect at once
}

/*
=================
Qcommon_Init
=================
*/
void Qcommon_Init (int argc, char **argv)
{
	char	*s;

	if (setjmp (abortframe) )
		Sys_Error ("Error during initialization");

	z_chain.next = z_chain.prev = &z_chain;

	KPLog_Init ();		// the log ring and clock, before anything prints

	// prepare enough of the subsystems to handle
	// cvar and command buffer management
	COM_InitArgv (argc, argv);

	Swap_Init ();
	Cbuf_Init ();

	Cmd_Init ();
	Cvar_Init ();

	Key_Init ();

	// we need to add the early commands twice, because
	// a basedir or cddir needs to be set before execing
	// config files, but we want other parms to override
	// the settings of the config files
	Cbuf_AddEarlyCommands (false);
	Cbuf_Execute ();

	// read before the config files run, so only the command line can turn it on
	if (Cvar_Get ("sys_testcrash", "0", CVAR_NOSET)->value)
		Cmd_AddCommand ("crash", Com_Crash_f);

	FS_InitFilesystem ();

	KP_ModulesStartup ();	// downstream modules: their commands and cvars exist before the config files run
	FS_AssembleStartup ("startup");	// the asset sources: a module's source can supply its defaults file

	Cbuf_AddText ("exec default.cfg\n");
	KP_ModulesDefaults ();	// the downstream modules' defaults files, before the player's config.cfg
	Cbuf_AddText ("exec config.cfg\n");

	Cbuf_AddEarlyCommands (true);
	Cbuf_Execute ();
	FS_AssembleStartup ("config");	// again, with the player's settings in: before the server and the client load anything
	FS_SourcesOpen (1);		// a module may now ask for the list to be assembled again

	//
	// init commands and vars
	//
    Cmd_AddCommand ("z_stats", Z_Stats_f);
    Cmd_AddCommand ("error", Com_Error_f);

	host_speeds = Cvar_Get ("host_speeds", "0", 0);
	log_stats = Cvar_Get ("log_stats", "0", 0);
	developer = Cvar_Get ("developer", "0", 0);
	verbose = Cvar_Get ("verbose", "0", 0);
	timescale = Cvar_Get ("timescale", "1", 0);
	fixedtime = Cvar_Get ("fixedtime", "0", 0);
	logfile_active = Cvar_Get ("logfile", "0", 0);
	KPLog_SetTextSink (Com_QconsoleLog);
	Com_LogInit ();		// the log's cvars and settings (the configs and +set have run)
	showtrace = Cvar_Get ("showtrace", "0", 0);
#ifdef DEDICATED_ONLY
	dedicated = Cvar_Get ("dedicated", "1", CVAR_NOSET);
#else
	dedicated = Cvar_Get ("dedicated", "0", CVAR_NOSET);
#endif
	deathmatch = Cvar_Get ("deathmatch", "0", CVAR_LATCH);

	s = va("%s %s %s %s", Com_VersionString (), CPUSTRING, "Sep  5 1999", BUILDSTRING);
	Cvar_Get ("version", s, CVAR_SERVERINFO|CVAR_NOSET);
	Com_Printf ("%sKingpin release %s+%s (version %s)\n", KP_ID_NAME_PREFIX, Com_ReleaseText (), KP_BUILD_REVISION, s);


	if (dedicated->value)
		Cmd_AddCommand ("quit", Com_Quit);

	Sys_Init ();

	NET_Init ();
	Netchan_Init ();

	SV_Init ();
	CL_Init ();

	// add + commands from command line
	if (!Cbuf_AddLateCommands ())
	{	// if the user didn't give any commands, run default action
		if (dedicated->value)
			Cbuf_AddText ("dedicated_start\n");
		else if (Cvar_VariableValue ("con_start"))
			SCR_EndLoadingPlaque ();
		else
			Cbuf_AddText ("d1\n");
		Cbuf_Execute ();
	}
	else
	{	// the user asked for something explicit
		// so drop the loading plaque
		SCR_EndLoadingPlaque ();
	}

	// startup is one wide event: how long it took and what it came up with
	Com_DPrintf ("====== Kingpin Initialized ======\n\n");
	if (KPLOG_ON (LA_CORE, LL_INFO))
	{
		char		fields[2048];

		CL_LogFields (fields, sizeof(fields));
		KPLOG (LA_CORE, LL_INFO, "startup", "release=%s build=%s ms=%d game=%s dedicated=%d %s warnings=%u errors=%u", KP_RELEASE, KP_BUILD_REVISION, (int)(KPLog_Time () * 1000.0 + 0.5),
			KPLog_Q (fs_gamedirvar && fs_gamedirvar->string[0] ? fs_gamedirvar->string : "main"), dedicated->value ? 1 : 0, fields,
			KPLog_Count (LL_WARN), KPLog_Count (LL_ERROR));
	}
}

/*
=================
Qcommon_Frame
=================
*/
// After a longjmp to abortframe, Qcommon_Frame returns without reading a local. GCC cannot see that and warns that
// the ones set after the setjmp may be clobbered; for other compilers they are volatile, as C asks for such locals.
#ifdef _MSC_VER
#define FRAME_LOCAL
#else
#define FRAME_LOCAL	volatile
#endif

void Qcommon_Frame (FRAME_LOCAL int msec)
{
	char	*s;
	FRAME_LOCAL int	time_before, time_between;
	int		time_after;
	static double	perf_t0, perf_t1;	// (kpperf.c); static: set after the setjmp
	static ts_clock_t	ts_clock;			// the timescale clock (kptimescale.c)
	FRAME_LOCAL int	ts_skip = 0;
	float	ts_scale;						// timescale (0: none) and a demo's playback speed (sv_demo.c)

	if (setjmp (abortframe) )
	{
		Cbuf_Abort ();
		FS_SourcesReset ();	// no asset source lookup or assembly is running
		CL_DrawingReset ();	// no frame or HUD layer is being drawn
		return;			// an ERR_DROP was thrown
	}

	Perf_FrameStart (perf_window->value, perf_hitch_ms->value, mapname->string);	// the last frame's time into the perf window (kpperf.c)
	CL_LagFrameBegin (msec);

	if ( log_stats->modified )
	{
		log_stats->modified = false;
		if ( log_stats->value )
		{
			if ( log_stats_file )
			{
				fclose( log_stats_file );
				log_stats_file = 0;
			}
			log_stats_file = FS_fopen( "stats.log", "w" );
			if ( log_stats_file )
				fprintf( log_stats_file, "entities,dlights,parts,frame time\n" );
		}
		else
		{
			if ( log_stats_file )
			{
				fclose( log_stats_file );
				log_stats_file = 0;
			}
		}
	}

	ts_scale = (timescale->value ? timescale->value : 1) * CL_DemoTimeScale ();
	if (fixedtime->value)
	{
		msec = fixedtime->value;
		com_fixed_ms += msec;
		TS_Reset (&ts_clock);
	}
	else if (ts_scale != 1)
	{
		// the fraction is carried (kptimescale.c), so slow motion runs at exactly timescale whatever the frame rate;
		// Quake II's msec *= timescale (at least 1) ran any timescale below 0.12 at 0.12 at 120 fps. 0: this frame is held back.
		msec = TS_Scale (&ts_clock, msec, ts_scale);
		ts_skip = !msec;
	}
	else
	{
		TS_Reset (&ts_clock);
		// timescale 0 or 1: the time as it is. Quake II made it at least 1 ms here, when its main loop never passed
		// less. With precise pacing a frame may see 0 ms pass (over 1000 frames a second, sys_win.c); each of those
		// counted as 1, and the server, the client's clock and the commands all ran that much too fast (3 times at
		// 3000 frames a second).
	}

	if (showtrace->value)
	{
		Com_Printf ("%4i traces  %4i points\n", c_traces, c_pointcontents);
		c_traces = 0;
		c_brush_traces = 0;
		c_pointcontents = 0;
	}

	do
	{
		s = Sys_ConsoleInput ();
		if (s)
			Cbuf_AddText (va("%s\n",s));
	} while (s);
	Cbuf_Execute ();

	if (ts_skip)
		return;			// timescale: less than one game millisecond so far (kptimescale.c)

	if (host_speeds->value)
		time_before = Sys_Milliseconds ();
	if (perf_on)
		perf_t0 = KPLog_Time ();		// the perf window's parts (kpperf.c)

	SV_Frame (msec);
	CL_LagMarkSv ();

	if (host_speeds->value)
		time_between = Sys_Milliseconds ();
	if (perf_on)
		perf_t1 = KPLog_Time ();

	CL_Frame (msec);
	CL_LagFrameEnd ();
	if (perf_on)
		Perf_FrameParts (perf_t1 - perf_t0, KPLog_Time () - perf_t1);

	if (host_speeds->value)
		time_after = Sys_Milliseconds ();		


	if (host_speeds->value)
	{
		int			all, rf, sv, cl, gm;

		all = time_after - time_before;
		sv = time_between - time_before;
		cl = time_after - time_between;
		gm = time_after_game - time_before_game;
		rf = time_after_ref - time_before_ref;
		sv -= gm;
		cl -= rf;
		if (all > 0)
			Com_Printf ("all:%3i sv:%3i gm:%3i cl:%3i rf:%3i\n", all, sv, gm, cl, rf);
	}

	KPLog_Frame ();		// the frame count, the log file buffer to disk
}

/*
=================
Qcommon_Shutdown
=================
*/
void Qcommon_Shutdown (void)
{
}

