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
#include "kptimescale.h"
#include "kp_build.h"	// build\gen: the commit this build comes from
#include <setjmp.h>

/* data defined in this file */
cvar_t	*deathmatch;
cvar_t	*verbose;

#define	MAXPRINTMSG	4096

#define MAX_NUM_ARGVS	50


int		com_argc;
char	*com_argv[MAX_NUM_ARGVS+1];

int		realtime;

jmp_buf abortframe;		// an ERR_DROP occured, exit the entire frame


FILE	*log_stats_file;

cvar_t	*host_speeds;
cvar_t	*log_stats;
cvar_t	*developer;
cvar_t	*timescale;
cvar_t	*fixedtime;
cvar_t	*logfile_active;	// 1 = buffer log, 2 = flush after each print
cvar_t	*showtrace;
cvar_t	*dedicated;

FILE	*logfile;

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
	if (level >= LL_INFO && SV_DemoRewinding ())
		return;		// a demo being wound back prints only warnings and errors (cl_demoplay.c)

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

	KPLog_Print (area, level, flags, msg);
		
	// also echo to debugging console
	if (level <= LL_INFO)
		Sys_ConsoleOutput (msg);

	// logfile (Quake II's qconsole.log, kept for old scripts; log_file is the structured log)
	if (logfile_active && logfile_active->value && level <= LL_INFO)
	{
		char	name[MAX_OSPATH + 16];
		
		if (!logfile)
		{
			Com_sprintf (name, sizeof(name), "%s/qconsole.log", FS_Gamedir ());
			logfile = FS_fopen (name, "w");
		}
		if (logfile)
			fprintf (logfile, "%s", msg);
		if (logfile_active->value > 1)
			fflush (logfile);		// force it to save every time
	}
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

#ifdef _WIN32
	// give Alt+Tab back while the error is shown (win32/win_focus.c)
	if (win_allowalttab && !win_allowalttab->value)
		WIN_EnableAltTab ();
#endif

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
	Com_EndRedirect ();		// quit by rcon: the reply goes out and the shutdown output reaches the console and logs
	CL_LagDump ("quit");
	SV_Shutdown ("Server quit\n", false);
	CL_Shutdown ();

	if (logfile)
	{
		fclose (logfile);
		logfile = NULL;
	}

	KPLOG (LA_CORE, LL_INFO, "quit", "frames=%d seconds=%.1f", KPLog_FrameCount (), KPLog_Time ());
	KPLog_Shutdown ();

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


/*
==============================================================================

			MESSAGE IO FUNCTIONS

Handles byte ordering and avoids alignment errors
==============================================================================
*/

vec3_t	bytedirs[NUMVERTEXNORMALS] =
{
#include "../client/anorms.h"
};

//
// writing functions
//

void MSG_WriteChar (sizebuf_t *sb, int c)
{
	byte	*buf;
	
#ifdef PARANOID
	if (c < -128 || c > 127)
		Com_Error (ERR_FATAL, "MSG_WriteChar: range error");
#endif

	buf = SZ_GetSpace (sb, 1);
	buf[0] = c;
}

void MSG_WriteByte (sizebuf_t *sb, int c)
{
	byte	*buf;
	
#ifdef PARANOID
	if (c < 0 || c > 255)
		Com_Error (ERR_FATAL, "MSG_WriteByte: range error");
#endif

	buf = SZ_GetSpace (sb, 1);
	buf[0] = c;
}

void MSG_WriteShort (sizebuf_t *sb, int c)
{
	byte	*buf;
	
#ifdef PARANOID
	if (c < ((short)0x8000) || c > (short)0x7fff)
		Com_Error (ERR_FATAL, "MSG_WriteShort: range error");
#endif

	buf = SZ_GetSpace (sb, 2);
	buf[0] = c&0xff;
	buf[1] = c>>8;
}

void MSG_WriteLong (sizebuf_t *sb, int c)
{
	byte	*buf;
	
	buf = SZ_GetSpace (sb, 4);
	buf[0] = c&0xff;
	buf[1] = (c>>8)&0xff;
	buf[2] = (c>>16)&0xff;
	buf[3] = c>>24;
}

void MSG_WriteFloat (sizebuf_t *sb, float f)
{
	union
	{
		float	f;
		int	l;
	} dat;
	
	
	dat.f = f;
	dat.l = LittleLong (dat.l);
	
	SZ_Write (sb, &dat.l, 4);
}

void MSG_WriteString (sizebuf_t *sb, char *s)
{
	if (!s)
		SZ_Write (sb, "", 1);
	else
		SZ_Write (sb, s, strlen(s)+1);
}

void MSG_WriteCoord (sizebuf_t *sb, float f)
{
	MSG_WriteShort (sb, (int)(f*8));
}

void MSG_WritePos (sizebuf_t *sb, vec3_t pos)
{
	MSG_WriteShort (sb, (int)(pos[0]*8));
	MSG_WriteShort (sb, (int)(pos[1]*8));
	MSG_WriteShort (sb, (int)(pos[2]*8));
}

void MSG_WriteAngle (sizebuf_t *sb, float f)
{
	MSG_WriteByte (sb, AngleToInt(f*256/360) & 255);
}

void MSG_WriteAngle16 (sizebuf_t *sb, float f)
{
	MSG_WriteShort (sb, ANGLE2SHORT(f));
}


void MSG_WriteDeltaUsercmd (sizebuf_t *buf, usercmd_t *from, usercmd_t *cmd)
{
	int		bits;

//
// send the movement message
//
	bits = 0;
	if (cmd->angles[0] != from->angles[0])
		bits |= CM_ANGLE1;
	if (cmd->angles[1] != from->angles[1])
		bits |= CM_ANGLE2;
	if (cmd->angles[2] != from->angles[2])
		bits |= CM_ANGLE3;
	if (cmd->forwardmove != from->forwardmove)
		bits |= CM_FORWARD;
	if (cmd->sidemove != from->sidemove)
		bits |= CM_SIDE;
	if (cmd->upmove != from->upmove)
		bits |= CM_UP;
	if (cmd->buttons != from->buttons)
		bits |= CM_BUTTONS;
	if (cmd->impulse != from->impulse)
		bits |= CM_IMPULSE;

    MSG_WriteByte (buf, bits);

	if (bits & CM_ANGLE1)
		MSG_WriteShort (buf, cmd->angles[0]);
	if (bits & CM_ANGLE2)
		MSG_WriteShort (buf, cmd->angles[1]);
	if (bits & CM_ANGLE3)
		MSG_WriteShort (buf, cmd->angles[2]);
	
	if (bits & CM_FORWARD)
		MSG_WriteShort (buf, cmd->forwardmove);
	if (bits & CM_SIDE)
	  	MSG_WriteShort (buf, cmd->sidemove);
	if (bits & CM_UP)
		MSG_WriteShort (buf, cmd->upmove);

 	if (bits & CM_BUTTONS)
	  	MSG_WriteByte (buf, cmd->buttons);
 	if (bits & CM_IMPULSE)
	    MSG_WriteByte (buf, cmd->impulse);

    MSG_WriteByte (buf, cmd->msec);
	MSG_WriteByte (buf, cmd->lightlevel);
}


void MSG_WriteDir (sizebuf_t *sb, vec3_t dir)
{
	int		i, best;
	float	d, bestd;
	
	if (!dir)
	{
		MSG_WriteByte (sb, 0);
		return;
	}

	bestd = 0;
	best = 0;
	for (i=0 ; i<NUMVERTEXNORMALS ; i++)
	{
		d = DotProduct (dir, bytedirs[i]);
		if (d > bestd)
		{
			bestd = d;
			best = i;
		}
	}
	MSG_WriteByte (sb, best);
}


void MSG_ReadDir (sizebuf_t *sb, vec3_t dir)
{
	int		b;

	b = MSG_ReadByte (sb);
	if (b < 0 || b >= NUMVERTEXNORMALS)
		Com_Error (ERR_DROP, "MSF_ReadDir: out of range");
	VectorCopy (bytedirs[b], dir);
}


/*
==================
MSG_ModelPartChanges

What a delta of one model part carries: 1 modelindex, 2 invisible_objects,
4 skinnum. Only these fields are sent, so only they count as a change; the
rest of a model_part_t and its padding never reach the wire. Zero means
there is nothing to send for the part.
==================
*/
int MSG_ModelPartChanges (const model_part_t *from, const model_part_t *to)
{
	int		b;

	b = 0;
	if (to->modelindex != from->modelindex)
		b |= 1;
	if (to->invisible_objects != from->invisible_objects)
		b |= 2;
	if (memcmp (to->skinnum, from->skinnum, MAX_MODELPART_OBJECTS))
		b |= 4;
	return b;
}


/*
==================
MSG_ModelLightingBits

What an entity's lighting is on the wire: up to three light indexes (+1) in
10 bit fields. Only these are sent, so only they count as a change; the other
fields of a model_lighting_t (the client fills them from its own light table)
and its padding never reach the wire.
==================
*/
static int MSG_ModelLightingBits (const model_lighting_t *lighting)
{
	int		n, bits;

	bits = 0;
	for (n=0 ; n<lighting->num_dir_lights ; n++)
		bits += (lighting->light_indexes[n] + 1) << (n*10);
	return bits;
}


/*
==================
MSG_WriteDeltaEntity

Writes part of a packetentities message.
Can delta from either a baseline or a previous packet_entity
==================
*/
void MSG_WriteDeltaEntity (entity_state_t *from, entity_state_t *to, sizebuf_t *msg, qboolean force, qboolean newentity, int closeorigin, int version)
{
	int				partmasko1, im, j, skinmask5o, lightbitsj;
	int				b;
	int	bits1;
	int				partbits[MAX_MODEL_PARTS];

	if (!to->number)
		Com_Error (ERR_FATAL, "Unset entity number");
	if (to->number >= MAX_EDICTS)
		Com_Error (ERR_FATAL, "Entity number >= MAX_EDICTS");

// send an update
	bits1 = 0;

	if (to->number >= 256)
		bits1 |= U_NUMBER16;		// number8 is implicit otherwise

	if (to->origin[0] != from->origin[0])
		bits1 |= U_ORIGIN1;
	if (to->origin[1] != from->origin[1])
		bits1 |= U_ORIGIN2;
	if (to->origin[2] != from->origin[2])
		bits1 |= U_ORIGIN3;

	// Kingpin: a small step is sent as three bytes (see U_ORIGIN_BYTE)
	if (closeorigin && (bits1 & (U_ORIGIN1|U_ORIGIN2|U_ORIGIN3)) && VectorDistance (to->origin, from->origin) < 32)
		bits1 |= U_ORIGIN_BYTE;

	if ( to->angles[0] != from->angles[0] )
		bits1 |= U_ANGLE1;		
	if ( to->angles[1] != from->angles[1] )
		bits1 |= U_ANGLE2;
	if ( to->angles[2] != from->angles[2] )
		bits1 |= U_ANGLE3;
		
	if ( to->skinnum != from->skinnum )
	{
		if ((unsigned)to->skinnum < 256)
			bits1 |= U_SKIN8;
		else if ((unsigned)to->skinnum < 0x10000)
			bits1 |= U_SKIN16;
		else
			bits1 |= (U_SKIN8|U_SKIN16);
	}
		
	if ( to->frame != from->frame )
	{
		if (to->frame < 256)
			bits1 |= U_FRAME8;
		else
			bits1 |= U_FRAME16;
	}

	if ( to->effects != from->effects )
	{
		if (to->effects < 256)
			bits1 |= U_EFFECTS8;
		else if (to->effects < 0x8000)
			bits1 |= U_EFFECTS16;
		else
			bits1 |= U_EFFECTS16|U_EFFECTS8;
	}

	if ( to->renderfx != from->renderfx )
	{
		if (to->renderfx < 256)
			bits1 |= U_RENDERFX8;
		else if (0x8000 > to->renderfx)
			bits1 |= U_RENDERFX16;
		else
			bits1 |= U_RENDERFX8|U_RENDERFX16;
	}
	
	// renderfx2 travels with renderfx (the reader fills both from the same bits)
	if ( to->renderfx2 != from->renderfx2 )
	{
		if (to->renderfx2 < 256)
			bits1 |= U_RENDERFX8;
		else if (to->renderfx2 < 0x8000)
			bits1 |= U_RENDERFX16;
		else
			bits1 |= U_RENDERFX8|U_RENDERFX16;
	}

	if ( to->solid != from->solid )
		bits1 |= U_SOLID;

	// event is not delta compressed, just 0 compressed
	if ( to->event  )
		bits1 |= U_EVENT;
	
	if ( to->modelindex != from->modelindex )
		bits1 |= U_MODEL;
	partmasko1 = 0;
	if (!(to->modelindex == 255 && version >= 0x72))
	{
		if ( to->num_parts != from->num_parts)
			bits1 |= U_NUMPARTS;
		for (im=0 ; im<MAX_MODEL_PARTS ; im++)
		{
			partbits[im] = MSG_ModelPartChanges (&from->model_parts[im], &to->model_parts[im]);
			if (partbits[im])
				partmasko1 |= 1<<im;
		}
		if (partmasko1)
			bits1 |= U_MODELPARTS;
	}
	else
	{
		// the custom player model: the weapon part (model_parts[3]) is sent as a single byte
		if ( to->model_parts[3].modelindex == 255 ||
			(from->model_parts[3].modelindex == 255 && to->model_parts[3].modelindex != from->model_parts[3].modelindex))
			bits1 |= U_MODEL3;
	}

	if ( to->sound != from->sound )
	{
		if (to->sound > 255)
			bits1 |= U_SOUND16;
		else
			bits1 |= U_SOUND;
	}

	if (newentity || (to->renderfx & RF_BEAM))
		bits1 |= U_OLDORIGIN;

	//
	// write the message
	//
	lightbitsj = MSG_ModelLightingBits (&to->model_lighting);
	if (lightbitsj != MSG_ModelLightingBits (&from->model_lighting))
		bits1 |= U_MODELLIGHTING;

	if (to->scale != from->scale)
		bits1 |= U_SCALE;

	//
	// write the message
	//
	if (!bits1 && !force)
		return;
	{
		if (bits1 & 0xff000000)
			bits1 |= U_MOREBITS3 | U_MOREBITS2 | U_MOREBITS1;
	else if (bits1 & 0x00ff0000)
			bits1 |= U_MOREBITS2 | U_MOREBITS1;
	else if (bits1 & 0x0000ff00)
			bits1 |= U_MOREBITS1;

	MSG_WriteByte (msg,	bits1&255 );

	if (bits1 & 0xff000000)
	{
		MSG_WriteByte (msg,	(bits1>>8)&255 );
		MSG_WriteByte (msg,	(bits1>>16)&255 );
		MSG_WriteByte (msg,	(bits1>>24)&255 );
	}
	else if (bits1 & 0x00ff0000)
	{
		MSG_WriteByte (msg,	(bits1>>8)&255 );
		MSG_WriteByte (msg,	(bits1>>16)&255 );
	}
	else if (bits1 & 0x0000ff00)
	{
		MSG_WriteByte (msg,	(bits1>>8)&255 );
	}

	//----------

	if (bits1 & U_NUMBER16)
		MSG_WriteShort (msg, to->number);
	else
		MSG_WriteByte (msg,	to->number);

	if (bits1 & U_MODEL)
		MSG_WriteByte (msg,	to->modelindex);
	if (bits1 & U_NUMPARTS)
		MSG_WriteByte (msg,	to->num_parts);
	if (bits1 & U_MODELPARTS)
		{
			// one mask byte of the parts that changed, then per part a mask of what changed
			MSG_WriteByte (msg, partmasko1);
	
			for (im=0 ; im<MAX_MODEL_PARTS ; im++)
			{
				if (!(partmasko1 & (1<<im))) continue;
				b = partbits[im];
					MSG_WriteByte (msg, b);
	
					if (b & 1)
						MSG_WriteByte (msg, to->model_parts[im].modelindex);
					if (b & 2)
						MSG_WriteByte (msg, to->model_parts[im].invisible_objects);
					if (b & 4)
					{
						skinmask5o = 0;
						for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
						{
							if (to->model_parts[im].skinnum[j] != from->model_parts[im].skinnum[j])
								skinmask5o |= 1<<j;
						}
						MSG_WriteByte (msg, skinmask5o);
						for (j=0 ; MAX_MODELPART_OBJECTS>j ; j++)
						{
							if ((skinmask5o & (1<<j)))
								MSG_WriteByte (msg, to->model_parts[im].skinnum[j]);
						}
					}
			}
		}
	
		if (bits1 & U_MODEL3)
		MSG_WriteByte (msg,	to->model_parts[3].modelindex);
	if (bits1 & U_FRAME8)
		MSG_WriteByte (msg, to->frame);
	if (bits1 & U_FRAME16)
		MSG_WriteShort (msg, to->frame);

	if ((bits1 & U_SKIN8) && (bits1 & U_SKIN16))		//used for laser colors
		MSG_WriteLong (msg, to->skinnum);
	else if (bits1 & U_SKIN8)
		MSG_WriteByte (msg, to->skinnum);
	else if (U_SKIN16 & bits1)
		MSG_WriteShort (msg, to->skinnum);


	if ( (bits1 & (U_EFFECTS8|U_EFFECTS16)) == (U_EFFECTS8|U_EFFECTS16) )
		MSG_WriteLong (msg, to->effects);
	else if (bits1 & U_EFFECTS8)
		MSG_WriteByte (msg, to->effects);
	else if (bits1 & U_EFFECTS16)
		MSG_WriteShort (msg, to->effects);

	if ( (bits1 & (U_RENDERFX8|U_RENDERFX16)) == (U_RENDERFX8|U_RENDERFX16) )
		MSG_WriteLong (msg, to->renderfx);
	else if (bits1 & U_RENDERFX8)
		MSG_WriteByte (msg, to->renderfx);
	else if (bits1 & U_RENDERFX16)
		MSG_WriteShort (msg, to->renderfx);

	if ( (U_RENDERFX8|U_RENDERFX16) == (bits1 & (U_RENDERFX8|U_RENDERFX16)) )
			MSG_WriteLong (msg, to->renderfx2);
		else if (bits1 & U_RENDERFX8)
			MSG_WriteByte (msg, to->renderfx2);
		else if (bits1 & U_RENDERFX16)
			MSG_WriteShort (msg, to->renderfx2);
	
		if (bits1 & U_ORIGIN_BYTE)
		{
			// the difference to the old origin in quarter units, biased by 128
			if (U_ORIGIN1 & bits1)
				MSG_WriteByte (msg, (int)((to->origin[0] - from->origin[0]) * 4.0 + 128.0f));
			if (bits1 & U_ORIGIN2)
				MSG_WriteByte (msg, (int)((to->origin[1] - from->origin[1]) * 4.0 + 128.0f));
			if (bits1 & U_ORIGIN3)
				MSG_WriteByte (msg, (int)((to->origin[2] - from->origin[2]) * 4.0 + 128.0));
		}
		else
		{
			if (bits1 & U_ORIGIN1)
		MSG_WriteCoord (msg, to->origin[0]);		
	if (bits1 & U_ORIGIN2)
		MSG_WriteCoord (msg, to->origin[1]);
	if (bits1 & U_ORIGIN3)
		MSG_WriteCoord (msg, to->origin[2]);
		}
	
		if (bits1 & U_ANGLE1)
		MSG_WriteAngle(msg, to->angles[0]);
	if (bits1 & U_ANGLE2)
		MSG_WriteAngle(msg, to->angles[1]);
	if (bits1 & U_ANGLE3)
		MSG_WriteAngle(msg, to->angles[2]);

	if (bits1 & U_OLDORIGIN)
	{
		MSG_WriteCoord (msg, to->old_origin[0]);
		MSG_WriteCoord (msg, to->old_origin[1]);
		MSG_WriteCoord (msg, to->old_origin[2]);
	}

	if (bits1 & U_SOUND)
		MSG_WriteByte (msg, to->sound);
	if (bits1 & U_SOUND16)
		MSG_WriteShort (msg, to->sound);

	if (bits1 & U_EVENT)
		MSG_WriteByte (msg, to->event);
	if (bits1 & U_SOLID)
		MSG_WriteShort (msg, to->solid);

	if (bits1 & U_SCALE)
		MSG_WriteByte (msg, (int)((to->scale + 1.0) * 127.0f));

	if (bits1 & U_MODELLIGHTING)
		MSG_WriteLong (msg, lightbitsj);
	}
}


//============================================================

//
// reading functions
//

void MSG_BeginReading (sizebuf_t *msg)
{
	msg->readcount = 0;
}

// returns -1 if no more characters are available
int MSG_ReadChar (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->readcount+1 > msg_read->cursize)
		c = -1;
	else
		c = (signed char)msg_read->data[msg_read->readcount];
	msg_read->readcount++;
	
	return c;
}

int MSG_ReadByte (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->readcount+1 > msg_read->cursize)
		c = -1;
	else
		c = (unsigned char)msg_read->data[msg_read->readcount];
	msg_read->readcount++;
	
	return c;
}

int MSG_ReadShort (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->readcount+2 > msg_read->cursize)
		c = -1;
	else		
		c = (short)(msg_read->data[msg_read->readcount]
		+ (msg_read->data[msg_read->readcount+1]<<8));
	
	msg_read->readcount += 2;
	
	return c;
}

int MSG_ReadLong (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->readcount+4 > msg_read->cursize)
		c = -1;
	else
		c = msg_read->data[msg_read->readcount]
		+ (msg_read->data[msg_read->readcount+1]<<8)
		+ (msg_read->data[msg_read->readcount+2]<<16)
		+ (msg_read->data[msg_read->readcount+3]<<24);
	
	msg_read->readcount += 4;
	
	return c;
}

float MSG_ReadFloat (sizebuf_t *msg_read)
{
	union
	{
		byte	b[4];
		float	f;
		int	l;
	} dat;
	
	if (msg_read->readcount+4 > msg_read->cursize)
		dat.f = -1;
	else
	{
		dat.b[0] =	msg_read->data[msg_read->readcount];
		dat.b[1] =	msg_read->data[msg_read->readcount+1];
		dat.b[2] =	msg_read->data[msg_read->readcount+2];
		dat.b[3] =	msg_read->data[msg_read->readcount+3];
	}
	msg_read->readcount += 4;
	
	dat.l = LittleLong (dat.l);

	return dat.f;	
}

char *MSG_ReadString (sizebuf_t *msg_read)
{
	static char	string[2048];
	int		l,c;
	
	l = 0;
	do
	{
		c = MSG_ReadChar (msg_read);
		if (c == -1 || c == 0)
			break;
		string[l] = c;
		l++;
	} while (l < sizeof(string)-1);
	
	string[l] = 0;
	
	return string;
}

char *MSG_ReadStringLine (sizebuf_t *msg_read)
{
	static char	string[2048];
	int		l,c;
	
	l = 0;
	do
	{
		c = MSG_ReadChar (msg_read);
		if (c == -1 || c == 0 || c == '\n')
			break;
		string[l] = c;
		l++;
	} while (l < sizeof(string)-1);
	
	string[l] = 0;
	
	return string;
}

float MSG_ReadCoord (sizebuf_t *msg_read)
{
	return MSG_ReadShort(msg_read) * (1.0/8);
}

void MSG_ReadPos (sizebuf_t *msg_read, vec3_t pos)
{
	pos[0] = MSG_ReadShort(msg_read) * (1.0/8);
	pos[1] = MSG_ReadShort(msg_read) * (1.0/8);
	pos[2] = MSG_ReadShort(msg_read) * (1.0/8);
}

float MSG_ReadAngle (sizebuf_t *msg_read)
{
	return MSG_ReadChar(msg_read) * (360.0/256);
}

float MSG_ReadAngle16 (sizebuf_t *msg_read)
{
	return SHORT2ANGLE(MSG_ReadShort(msg_read));
}

void MSG_ReadDeltaUsercmd (sizebuf_t *msg_read, usercmd_t *from, usercmd_t *move)
{
	int bits;

	memcpy (move, from, sizeof(*move));

	bits = MSG_ReadByte (msg_read);
		
// read current angles
	if (bits & CM_ANGLE1)
		move->angles[0] = MSG_ReadShort (msg_read);
	if (bits & CM_ANGLE2)
		move->angles[1] = MSG_ReadShort (msg_read);
	if (bits & CM_ANGLE3)
		move->angles[2] = MSG_ReadShort (msg_read);
		
// read movement
	if (bits & CM_FORWARD)
		move->forwardmove = MSG_ReadShort (msg_read);
	if (bits & CM_SIDE)
		move->sidemove = MSG_ReadShort (msg_read);
	if (bits & CM_UP)
		move->upmove = MSG_ReadShort (msg_read);
	
// read buttons
	if (bits & CM_BUTTONS)
		move->buttons = MSG_ReadByte (msg_read);

	if (bits & CM_IMPULSE)
		move->impulse = MSG_ReadByte (msg_read);

// read time to run command
	move->msec = MSG_ReadByte (msg_read);

// read the light level
	move->lightlevel = MSG_ReadByte (msg_read);
}


void MSG_ReadData (sizebuf_t *msg_read, void *data, int len)
{
	int		i;

	for (i=0 ; i<len ; i++)
		((byte *)data)[i] = MSG_ReadByte (msg_read);
}


//===========================================================================

void SZ_Init (sizebuf_t *buf, byte *data, int length)
{
	memset (buf, 0, sizeof(*buf));
	buf->data = data;
	buf->maxsize = length;
}

void SZ_Clear (sizebuf_t *buf)
{
	buf->cursize = 0;
	buf->overflowed = false;
}

void *SZ_GetSpace (sizebuf_t *buf, int length)
{
	void	*data;
	
	if (buf->cursize + length > buf->maxsize)
	{
		if (!buf->allowoverflow)
			Com_Error (ERR_FATAL, "SZ_GetSpace: overflow without allowoverflow set\n(Cursize = %i, Requested = %i, Max = %i)", buf->cursize, length, buf->maxsize);
		
		if (length > buf->maxsize)
			Com_Error (ERR_FATAL, "SZ_GetSpace: %i is > full buffer size", length);
			
		Com_Printf ("SZ_GetSpace: overflow\n");
		SZ_Clear (buf); 
		buf->overflowed = true;
	}

	data = buf->data + buf->cursize;
	buf->cursize += length;
	
	return data;
}

void SZ_Write (sizebuf_t *buf, void *data, int length)
{
	if (length == 0)		// memcpy needs valid pointers even for no bytes; callers may pass no data
		return;
	memcpy (SZ_GetSpace(buf,length),data,length);		
}

void SZ_Print (sizebuf_t *buf, char *data)
{
	int		len;
	
	len = strlen(data)+1;

	if (buf->cursize)
	{
		if (buf->data[buf->cursize-1])
			memcpy ((byte *)SZ_GetSpace(buf, len),data,len); // no trailing 0
		else
			memcpy ((byte *)SZ_GetSpace(buf, len-1)-1,data,len); // write over trailing 0
	}
	else
		memcpy ((byte *)SZ_GetSpace(buf, len),data,len);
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

	if (argc > MAX_NUM_ARGVS)
		Com_Error (ERR_FATAL, "argc > MAX_NUM_ARGVS");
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
}

/*
================
COM_AddParm

Adds the given string at the end of the current argument list
================
*/
void COM_AddParm (char *parm)
{
	if (com_argc == MAX_NUM_ARGVS)
		Com_Error (ERR_FATAL, "COM_AddParm: MAX_NUM)ARGS");
	com_argv[com_argc++] = parm;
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

	FS_InitFilesystem ();

	Cbuf_AddText ("exec default.cfg\n");
	Cbuf_AddText ("exec config.cfg\n");

	Cbuf_AddEarlyCommands (true);
	Cbuf_Execute ();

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
	KPLog_InitCvars ();	// log_file / log_level / log_keep / con_loglevel (the configs and +set have run)
	Perf_Init ();		// perf_window / perf_hitch_ms (kpperf.c)
	showtrace = Cvar_Get ("showtrace", "0", 0);
#ifdef DEDICATED_ONLY
	dedicated = Cvar_Get ("dedicated", "1", CVAR_NOSET);
#else
	dedicated = Cvar_Get ("dedicated", "0", CVAR_NOSET);
#endif
	deathmatch = Cvar_Get ("deathmatch", "0", CVAR_LATCH);

	s = va("%s %s %s %s", Com_VersionString (), CPUSTRING, "Sep  5 1999", BUILDSTRING);
	Cvar_Get ("version", s, CVAR_SERVERINFO|CVAR_NOSET);
	Com_Printf ("Kingpin release %s+%s (version %s)\n", KP_RELEASE, KP_BUILD_REVISION, s);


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
		return;			// an ERR_DROP was thrown
	}

	Perf_FrameStart ();		// the last frame's time into the perf window (kpperf.c)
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

	ts_scale = (timescale->value ? timescale->value : 1) * SV_DemoTimeScale ();
	if (fixedtime->value)
	{
		msec = fixedtime->value;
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

	KPLog_Frame ();		// log cvar changes, the log file buffer to disk
}

/*
=================
Qcommon_Shutdown
=================
*/
void Qcommon_Shutdown (void)
{
}

