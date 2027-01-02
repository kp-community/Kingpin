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
// cl_main.c  -- client main loop

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "cl_sys.h"
#include "cl_srvlist.h"
#include "cl_dlsched.h"
#include "cl_skins.h"
#include "cl_juniors.h"
#include "cl_files.h"
#include "../qcommon/dlnames.h"
#include "cl_xdl.h"
#include "cl_master.h"
#include "../qcommon/movelevel.h"
#include <errno.h>

char	parental_buf[32];
cvar_t	*cam_dist;
cvar_t	*cam_speed;
cvar_t	*cam_zofs;
cvar_t	*cl_bloodtime;
cvar_t	*cl_captions;
cvar_t	*cl_fireworks;
cvar_t	*cl_oldchat;
cvar_t	*cl_parental_lock;
cvar_t	*cl_parental_override;
cvar_t	*cl_parental_password;
cvar_t	*cl_physical_memory;
cvar_t	*extras;
cvar_t	*hudguys;
cvar_t	*hudtalk;
cvar_t	*props;
/* the cvar string is "r_directional_lighting"; menu.c says r_directional_lighting, see the #define in client.h */
cvar_t	*directional_lighting;
cvar_t	*r_lightflares;
cvar_t	*r_sfx_pause;

cvar_t	*freelook;

cvar_t	*adr0;
cvar_t	*adr1;
cvar_t	*adr2;
cvar_t	*adr3;
cvar_t	*adr4;
cvar_t	*adr5;
cvar_t	*adr6;
cvar_t	*adr7;
cvar_t	*adr8;

cvar_t	*cl_stereo_separation;
cvar_t	*cl_stereo;

cvar_t	*rcon_client_password;
cvar_t	*rcon_address;

cvar_t	*cl_noskins;
cvar_t	*cl_autoskins;
cvar_t	*cl_footsteps;
cvar_t	*cl_timeout;
cvar_t	*cl_predict;
cvar_t	*cl_movecode;
//cvar_t	*cl_minfps;
cvar_t	*cl_maxfps;
cvar_t	*cl_master;			// the master server of the Join Server list, "host[:port]"; empty = none
cvar_t	*cl_async;		// as the community patch
cvar_t	*cl_async_smooth;	// 0 = with cl_async the view moves only when a command is sent, as before (for comparison)
cvar_t	*r_maxfps;
cvar_t	*cl_gun;
cvar_t	*cl_gunalpha;

cvar_t	*cl_add_particles;
cvar_t	*cl_add_lights;
cvar_t	*cl_add_entities;
cvar_t	*cl_add_blend;

cvar_t	*cl_shownet;
cvar_t	*cl_showmiss;
cvar_t	*cl_showclamp;

cvar_t	*cl_paused;
cvar_t	*cl_timedemo;

cvar_t	*lookspring;
cvar_t	*lookstrafe;
cvar_t	*sensitivity;

cvar_t	*m_pitch;
cvar_t	*m_yaw;
cvar_t	*m_forward;
cvar_t	*m_side;

cvar_t	*in_script;			// console scripts play without input devices, on the fixedtime clock (cl_input.c)

cvar_t	*cl_lightlevel;

//
// userinfo
//
cvar_t	*info_password;
cvar_t	*info_spectator;
cvar_t	*name;
cvar_t	*skin;
cvar_t	*rate;
cvar_t	*fov;
cvar_t	*msg;
cvar_t	*hand;
cvar_t	*gender;
cvar_t	*gender_auto;

cvar_t	*cl_vwep;

client_static_t	cls;
client_state_t	cl;

centity_t		cl_entities[MAX_EDICTS];

entity_state_t	cl_parse_entities[MAX_PARSE_ENTITIES];
cmentshape_t	cl_parse_shapes[MAX_PARSE_ENTITIES];

//======================================================================


/*
====================
CL_WriteDemoMessage

Dumps the current net message, prefixed by the length
====================
*/
void CL_WriteDemoMessage (void)
{
	int		len, swlen, i, pos;

	if (cl_numdlranges)
	{
		// (the community patch's "downloads excluded from demos"): the packet without its svc_download / svc_pushdownload messages
		len = net_message.cursize - 8;
		for (i = 0; i < cl_numdlranges; i++)
			len -= cl_dlranges[i][1] - cl_dlranges[i][0];
		if (len <= 0)
			return;
		swlen = LittleLong(len);
		fwrite (&swlen, 4, 1, cls.demofile);
		pos = 8;
		for (i = 0; i < cl_numdlranges; i++)
		{
			fwrite (net_message.data + pos, cl_dlranges[i][0] - pos, 1, cls.demofile);
			pos = cl_dlranges[i][1];
		}
		fwrite (net_message.data + pos, net_message.cursize - pos, 1, cls.demofile);
		return;
	}

	// the first eight bytes are just packet sequencing stuff
	len = net_message.cursize-8;
	swlen = LittleLong(len);
	fwrite (&swlen, 4, 1, cls.demofile);
	fwrite (net_message.data+8,	len, 1, cls.demofile);
}

/*
====================
CL_CopyString

What strncpy (dst, src, size - 1) followed by dst[size - 1] = 0 does: at most size - 1 characters, the rest of dst
zeroed. Names longer than the buffer are cut on purpose here.
====================
*/
void CL_CopyString (char *dst, const char *src, int size)
{
	int		i;

	for (i = 0; i < size - 1 && src[i]; i++)
		dst[i] = src[i];
	for ( ; i < size; i++)
		dst[i] = 0;
}


// the recording in progress: its file, and when and at which server frame it began
static char		cl_demo_name[MAX_OSPATH];
static double	cl_demo_t0;
static int		cl_demo_frame0;

// ends the recording and closes its file; prints a line naming the file when it could not be written
static void CL_RecordEnd (void)
{
	int			len;
	long		bytes;
	qboolean	failed;

	len = -1;
	if (!ferror (cls.demofile))
		fwrite (&len, 4, 1, cls.demofile);
	bytes = ftell (cls.demofile);
	failed = ferror (cls.demofile) != 0;
	if (fclose (cls.demofile))
		failed = true;
	cls.demofile = NULL;
	cls.demorecording = false;
	if (failed)
		Com_Printf ("The recording ended: %s could not be written\n", cl_demo_name);
	else
		Com_DPrintf ("Stopped demo.\n");
	KPLOG (LA_CLIENT, LL_INFO, "demo.record", "file=%s seconds=%.1f server_frames=%d bytes=%ld map=%s", KPLog_Q (cl_demo_name),
		KPLog_Time () - cl_demo_t0, cl.frame.serverframe - cl_demo_frame0, bytes, KPLog_Q (cl.configstrings[CS_MODELS+1]));
}

// called each client frame: ends the recording when a write to its file has failed
static void CL_RecordCheckWrite (void)
{
	if (cls.demorecording && ferror (cls.demofile))
		CL_RecordEnd ();
}

/*
====================
CL_Stop_f

stop recording a demo
====================
*/
void CL_Stop_f (void)
{
	if (!cls.demorecording)
	{
		if (CL_KpnpRecording ())
			CL_KpnpStopRecord ();
		else
			Com_Printf ("Not recording a demo.\n");
		return;
	}

	CL_RecordEnd ();
}

// whether "record <demoname>" can begin now; prints why not
static qboolean CL_RecordCheck (void)
{
	if (Cmd_Argc() != 2)
	{
		Com_Printf ("record <demoname>\n");
		return false;
	}

	if (cls.demorecording || CL_KpnpRecording ())
	{
		Com_Printf ("Already recording.\n");
		return false;
	}

	if (cls.state != ca_active)
	{
		Com_Printf ("You must be in a level to record.\n");
		return false;
	}

	return FS_NameInGame (Cmd_Argv(1));
}

// record <demoname> on a KPNP connection (demos/<demoname>.kpnp, made by the library's recorder); false: it is not one
static qboolean CL_RecordKpnp (void)
{
	char	name[MAX_OSPATH];

	if (!CL_KpnpActive ())
		return false;
	if (CL_DemoPlaying ())
	{
		Com_Printf ("A demo's play is not recorded.\n");
		return true;
	}
	Com_sprintf (name, sizeof(name), "%s/demos/%s.kpnp", FS_Gamedir(), Cmd_Argv(1));
	if (CL_KpnpRecord (name))
	{
		Com_Printf ("recording to %s.\n", name);
		Com_Printf ("This is a KPNP demo, which the original game cannot play.\n"
			"To record a .dm2 instead, set cl_kpnp 0, then start a map, load a save or connect again.\n"
			"cl_kpnp 0 turns KPNP off for online games too.\n");
	}
	return true;
}

/*
====================
CL_Record_f

record <demoname>

Begins recording a demo from the current position
====================
*/
void CL_Record_f (void)
{
	char	name[MAX_OSPATH];
	char	buf_data[MAX_MSGLEN];
	sizebuf_t	buf;
	int		i;
	int		len;
	entity_state_t	*ent;
	entity_state_t	nullstate;

	if (!CL_RecordCheck () || CL_RecordKpnp ())
		return;

	//
	// open the demo file
	//
	Com_sprintf (name, sizeof(name), "%s/demos/%s.dm2", FS_Gamedir(), Cmd_Argv(1));

	Com_Printf ("recording to %s.\n", name);		// the command's answer (the demo.record event comes when it stops)
	FS_CreatePath (name);
	cls.demofile = FS_fopen (name, "wb");
	if (!cls.demofile)
	{
		Com_Printf ("ERROR: couldn't open.\n");
		return;
	}
	cls.demorecording = true;
	Com_sprintf (cl_demo_name, sizeof(cl_demo_name), "%s", name);
	cl_demo_t0 = KPLog_Time ();
	cl_demo_frame0 = cl.frame.serverframe;

	// don't start saving messages until a non-delta compressed message is received
	cls.demowaiting = true;

	//
	// write out messages to hold the startup information
	//
	SZ_Init (&buf, (byte *)buf_data, sizeof(buf_data));

	// send the serverdata
	MSG_WriteByte (&buf, svc_serverdata);
	MSG_WriteLong (&buf, PROTOCOL_VERSION);
	MSG_WriteLong (&buf, 0x10000 + cl.servercount);
	MSG_WriteByte (&buf, 1);	// demos are always attract loops
	MSG_WriteString (&buf, cl.gamedir);
	MSG_WriteShort (&buf, cl.playernum);

	MSG_WriteString (&buf, cl.configstrings[CS_NAME]);

	// a kpded2 update rate other than 10: the demo says it first, as kpded2's own demos do (cl_xdl.h "upd N 1")
	if (cls.frame_msec != 100)
	{
		if (cls.sv_fps)
		{	// the server's own rate first, so playback takes the same time step (XDL_UpdateMsec)
			MSG_WriteByte (&buf, svc_stufftext);
			MSG_WriteString (&buf, va ("\x7fp fps %i\n", cls.sv_fps));
		}
		MSG_WriteByte (&buf, svc_stufftext);
		MSG_WriteString (&buf, va ("\x7fp upd %i 1\n", cls.update_fps));
	}

	// configstrings
	for (i=0 ; i<MAX_CONFIGSTRINGS ; i++)
	{
		if (cl.configstrings[i][0])
		{
			if (buf.cursize + strlen (cl.configstrings[i]) + 32 > buf.maxsize)
			{	// write it out
				len = LittleLong (buf.cursize);
				fwrite (&len, 4, 1, cls.demofile);
				fwrite (buf.data, buf.cursize, 1, cls.demofile);
				buf.cursize = 0;
			}

			MSG_WriteByte (&buf, svc_configstring);
			MSG_WriteShort (&buf, i);
			MSG_WriteString (&buf, cl.configstrings[i]);
		}

	}

	// baselines
	memset (&nullstate, 0, sizeof(nullstate));
	for (i=0; i<MAX_EDICTS ; i++)
	{
		ent = &cl_entities[i].baseline;
		if (!ent->number)
			continue;

		if (buf.cursize + 64 > buf.maxsize)
		{	// write it out
			len = LittleLong (buf.cursize);
			fwrite (&len, 4, 1, cls.demofile);
			fwrite (buf.data, buf.cursize, 1, cls.demofile);
			buf.cursize = 0;
		}

		MSG_WriteByte (&buf, svc_spawnbaseline);		
		MSG_WriteDeltaEntity (&nullstate, &cl_entities[i].baseline, &buf, true, true, 0, 100);
	}

	MSG_WriteByte (&buf, svc_stufftext);
	MSG_WriteString (&buf, "precache\n");

	// write it to the demo file

	len = LittleLong (buf.cursize);
	fwrite (&len, 4, 1, cls.demofile);
	fwrite (buf.data, buf.cursize, 1, cls.demofile);

	// the rest of the demo file will be individual frames
}

//======================================================================

/*
===================
Cmd_ForwardToServer

adds the current command line as a clc_stringcmd to the client message.
things like godmode, noclip, etc, are commands directed to the server,
so when they are typed in at the console, they will need to be forwarded.
===================
*/
void Cmd_ForwardToServer (void)
{
	char	*cmd;
	char	text[MAX_STRING_CHARS];

	cmd = Cmd_Argv(0);
	if ((cls.state <= ca_connected && !CL_KpnpEntered ()) || *cmd == '-' || *cmd == '+')
	{
		Com_Printf ("Unknown command \"%s\"\n", cmd);
		return;
	}

	if (Cmd_Argc() > 1)
		Com_sprintf (text, sizeof(text), "%s %s", cmd, Cmd_Args());
	else
		Com_sprintf (text, sizeof(text), "%s", cmd);
	CL_ServerCommand (text);
}

/*
===================
CL_ServerCommand

Sends a console command to the server
===================
*/
void CL_ServerCommand (const char *text)
{
	if (CL_KpnpActive ())
	{
		CL_KpnpConsole (text);
		return;
	}
	MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
	SZ_Print (&cls.netchan.message, (char *)text);		// (it only reads text)
}

/*
===================
CL_Mark_f

mark [text]: writes a numbered note to the log (at most one per MARK_LOG_MSEC). In a running game it also sends every
mark to the server as mark <n> "<text>". The text keeps its printable ASCII characters, up to MARK_TEXT_MAX of them,
with each double quote changed to a single one.
===================
*/
static void CL_Mark_f (void)
{
	static int			marks;
	static kplimit_t	limit;
	char		text[MARK_TEXT_MAX + 1];
	const char	*s;
	int			skipped, len = 0;
	qboolean	in_game = cls.state == ca_active && !cl.attractloop;

	marks++;
	for (s = Cmd_Args (); *s && len < MARK_TEXT_MAX; s++)
		if (*s >= ' ' && *s <= '~')
			text[len++] = *s == '"' ? '\'' : *s;
	text[len] = 0;

	if (KPLog_Limit (&limit, cls.realtime, MARK_LOG_MSEC, &skipped))
		KPLOG (LA_CORE, LL_INFO, "mark", "n=%d text=%s srv_frame=%d ack=%d out=%d pos=%.12g,%.12g,%.12g connected=%d"
			" from_server=%d skipped=%d", marks, KPLog_Q (text), cl.frame.serverframe,
			cls.netchan.incoming_acknowledged, cls.netchan.outgoing_sequence, cl.pred.origin[0], cl.pred.origin[1],
			cl.pred.origin[2], in_game, Cmd_FromServer (), skipped);

	if (in_game)
		CL_ServerCommand (va ("mark %d \"%s\"", marks, text));
}

void CL_Setenv_f( void )
{
	int argc = Cmd_Argc();

	if ( argc > 2 )
	{
		char buffer[1000];
		int i;
		size_t len = 0;

		for ( i = 2; i < argc; i++ )
			len += strlen( Cmd_Argv( i ) ) + 1;

		if ( len >= sizeof(buffer) )
		{
			Com_Printf( "setenv: value too long (%d characters, at most %d)\n", (int)len, (int)sizeof(buffer) - 1 );
			return;
		}

		buffer[0] = 0;

		for ( i = 2; i < argc; i++ )
		{
			strcat( buffer, Cmd_Argv( i ) );
			strcat( buffer, " " );
		}

		Sys_Setenv( Cmd_Argv(1), buffer );
	}
	else if ( argc == 2 )
	{
		char *env = getenv( Cmd_Argv(1) );

		if ( env )
		{
			Com_Printf( "%s=%s\n", Cmd_Argv(1), env );
		}
		else
		{
			Com_Printf( "%s undefined\n", Cmd_Argv(1) );
		}
	}
}


/*
==================
CL_ForwardToServer_f
==================
*/
void CL_ForwardToServer_f (void)
{
	if (cls.state != ca_connected && cls.state != ca_active)
		return;

	// don't forward the first argument
	if (Cmd_Argc() > 1)
		CL_ServerCommand (Cmd_Args());
}


/*
==================
CL_Pause_f
==================
*/
void CL_Pause_f (void)
{
	// never pause in multiplayer
	if (Cvar_VariableValue ("maxclients") > 1 || !Com_ServerState ())
	{
		Cvar_SetValue ("paused", 0);
		return;
	}

	Cvar_SetValue ("paused", !cl_paused->value);
}

// what is ending the connection, for its client.disconnect event: the command or the path (NULL: "-")
static const char	*cl_disconnect_via;

/*
==================
CL_Quit_f
==================
*/
void CL_Quit_f (void)
{
	com_drop_reason = "user";
	cl_disconnect_via = "quit";
	CL_Disconnect ();
	com_drop_reason = NULL;
	Com_Quit ();
}

/*
================
CL_Drop

Called after an ERR_DROP was thrown
================
*/
void CL_Drop (void)
{
	if (cls.state == ca_uninitialized)
		return;
	if (cls.state == ca_disconnected)
		return;

	if (!cl_disconnect_via)
		cl_disconnect_via = "drop";
	CL_Disconnect ();

	// drop loading plaque unless this is the initial game start
	if (cls.disable_servercount != -1)
		SCR_EndLoadingPlaque ();	// get rid of loading plaque
}


static netadr_t	cl_connect_adr;		// the server being connected to (the address its replies must come from)

/*
=======================
CL_SendConnectPacket

We have gotten a challenge from the server, so try and
connect.
======================
*/
void CL_SendConnectPacket (void)
{
	netadr_t	adr;
	int		port;
	char	request[MAX_MSGLEN], word[64];

	if (!NET_StringToAdr (cls.servername, &adr))
	{
		Com_Printf ("Bad server address\n");
		cls.connect_time = 0;
		return;
	}
	if (adr.port == 0)
		adr.port = BigShort (PORT_SERVER);
	cl_connect_adr = adr;

	port = Cvar_VariableValue ("qport");
	userinfo_modified = false;

	CL_DownloadNewConnection ();
	// words after the userinfo tell a kpded2 server what this client takes (cl_xdl.h): " fps" a server update rate other than 10,
	// " snp" positions rounded to the nearest eighth, " cmp=1" (fast-downloads) svc_cpacket and svc_xdownload. From the community
	// patch's client; the 1999 server reads only the first four arguments of connect. KPNP's word goes last.
	Com_sprintf (request, sizeof(request), "connect %i %i %i \"%s\"%s%s%s",
		PROTOCOL_VERSION, port, cls.challenge, Cvar_Userinfo(), XDL_CONNECT_FPS, XDL_CONNECT_SNP,
		net_compress && net_compress->value ? XDL_CONNECT_CAP : "" );
	CL_KpnpWord (4 + (int)strlen (request) + 1, word, sizeof(word));
	Netchan_OutOfBandPrint (NS_CLIENT, adr, "%s%s\n", request, word);
}

// the connection's facts for its client.connect / client.disconnect events
static double	cl_conn_t0;			// KPLog_Time of the first connect attempt
static int		cl_conn_attempts;	// connect / getchallenge packets sent for this connection
static double	cl_connected_t;		// KPLog_Time when the server accepted (0: not connected)
int				cl_log_reconnect;	// set by a map change's reconnect (cl_parse.c svc_reconnect, CL_Reconnect_f): its events are debug

// the connection's protocol for its client.connect and client.disconnect events: " protocol=kpnp conn=XXXXXXXX" or
// " protocol=32"; "" before the server has accepted
static const char *CL_ProtocolText (void)
{
	static char	text[MAX_OSPATH + 40];

	if (cls.state < ca_connected)
		return "";		// (not yet known)
	if (CL_KpnpConn ())
		Com_sprintf (text, sizeof(text), " protocol=kpnp conn=%08x", CL_KpnpConn ());
	else if (CL_KpnpActive ())
		Com_sprintf (text, sizeof(text), " protocol=kpnp demo=%s", KPLog_Q (cls.servername));
	else
		Com_sprintf (text, sizeof(text), " protocol=32");
	return text;
}


/*
=================
CL_CheckForResend

Resend a connect message if the last one has timed out
=================
*/
void CL_CheckForResend (void)
{
	netadr_t	adr;

	// if the local server is running and we aren't
	// then connect
	if (cls.state == ca_disconnected && Com_ServerState() )
	{
		cls.state = ca_connecting;
		strncpy (cls.servername, "localhost", sizeof(cls.servername)-1);
		if (!cl_conn_attempts++)
			cl_conn_t0 = KPLog_Time ();		// the client.connect event
		// we don't need a challenge on the localhost
		CL_SendConnectPacket ();
		return;
//		cls.connect_time = -99999;	// CL_CheckForResend() will fire immediately
	}

	// resend if we haven't gotten a reply yet
	if (cls.state != ca_connecting)
		return;

	if (cls.realtime - cls.connect_time < 3000)
		return;

	if (!NET_StringToAdr (cls.servername, &adr))
	{
		Com_Printf ("Bad server address\n");
		cls.state = ca_disconnected;
		return;
	}
	if (adr.port == 0)
		adr.port = BigShort (PORT_SERVER);

	cl_connect_adr = adr;
	cls.connect_time = cls.realtime;	// for retransmit requests

	// the first attempt answers the connect command; retries and the reconnects of a map change are debug
	// (the client.connect event says how it went)
	if (!cl_conn_attempts++)
		cl_conn_t0 = KPLog_Time ();
	if (cl_conn_attempts == 1 && !cl_log_reconnect)
		Com_Printf ("Connecting to %s...\n", cls.servername);
	else
		Com_DPrintf ("Connecting to %s... (attempt %d)\n", cls.servername, cl_conn_attempts);

	Netchan_OutOfBandPrint (NS_CLIENT, adr, "getchallenge\n");
}


/*
================
CL_Connect_f

================
*/
void CL_Connect_f (void)
{
	char	*server;

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("usage: connect <server>\n");
		return;	
	}
	
	if (Com_ServerState ())
	{	// if running a local server, kill it and reissue
		SV_Shutdown ("Server quit\n", false);
	}
	else
	{
		cl_disconnect_via = "connect";
		CL_Disconnect ();
	}

	server = Cmd_Argv (1);

	NET_Config (true);		// allow remote

	CL_Disconnect ();

	cls.state = ca_connecting;
	cl_connect_adr.type = NA_BROADCAST;		// no reply is accepted until CL_CheckForResend has resolved the name
	strncpy (cls.servername, server, sizeof(cls.servername)-1);
	cls.connect_time = -99999;	// CL_CheckForResend() will fire immediately
}


/*
=====================
CL_Rcon_f

  Send the rest of the command line over as
  an unconnected command.
=====================
*/
void CL_Rcon_f (void)
{
	char	message[1024];
	int		i;
	netadr_t	to;

	if (!rcon_client_password->string)
	{
		Com_Printf ("You must set 'rcon_password' before\n"
					"issuing an rcon command.\n");
		return;
	}

	message[0] = (char)255;
	message[1] = (char)255;
	message[2] = (char)255;
	message[3] = (char)255;
	message[4] = 0;

	NET_Config (true);		// allow remote

	strcat (message, "rcon ");

	strcat (message, rcon_client_password->string);
	strcat (message, " ");

	for (i=1 ; i<Cmd_Argc() ; i++)
	{
		strcat (message, Cmd_Argv(i));
		strcat (message, " ");
	}

	if (cls.state >= ca_connected)
		to = cls.netchan.remote_address;
	else
	{
		if (!strlen(rcon_address->string))
		{
			Com_Printf ("You must either be connected,\n"
						"or set the 'rcon_address' cvar\n"
						"to issue rcon commands\n");

			return;
		}
		NET_StringToAdr (rcon_address->string, &to);
		if (to.port == 0)
			to.port = BigShort (PORT_SERVER);
	}
	
	NET_SendPacket (NS_CLIENT, strlen(message)+1, message, to);
}


/*
=====================
CL_ClearState

=====================
*/
void CL_ClearState (void)
{
	S_StopAllSounds ();
	CL_ClearEffects ();
	CL_ClearTEnts ();

	memset (cl_lightflare_pool, 0, sizeof(cl_lightflare_pool));
	cl_num_lightflares = 0;
	CL_JuniorsClear (cl_junior_pool, &cl_num_juniors);

// wipe the entire cl structure
	HUD_Free (&cl.hud);
	memset (&cl, 0, sizeof(cl));
	perf_srv_frame = 0;
	CL_TablesReset ();
	cls.epoch++;
	memset (&cl_entities, 0, sizeof(cl_entities));
	memset (&cl_entdirs, 0, sizeof(cl_entdirs));
	memset (&cl_entlayouts, 0, sizeof(cl_entlayouts));
	memset (&cl_entlights, 0, sizeof(cl_entlights));
	memset (&cl_parse_shapes, 0, sizeof(cl_parse_shapes));
	CL_AnimClear ();
	KPLog_OnceClear (LO_CLIENT_LEVEL);
	KP_ScenePosesClear ();
	CL_FlamesClear ();
	CL_ViewEaseClear ();
	CL_CasingsClear ();

	SZ_Clear (&cls.netchan.message);

	cl_player_entity_ptr = NULL;
}

// a protocol 32 connection's goodbye, sent three times; a KPNP connection says its own (CL_KpnpDisconnect)
static void CL_SendDisconnect (void)
{
	byte	final[32];

	if (CL_KpnpActive ())
		return;
	final[0] = clc_stringcmd;
	strcpy ((char *)final+1, "disconnect");
	Netchan_Transmit (&cls.netchan, strlen((char *)final), final);
	Netchan_Transmit (&cls.netchan, strlen((char *)final), final);
	Netchan_Transmit (&cls.netchan, strlen((char *)final), final);
}

/*
=====================
CL_Disconnect

Goes from a connected state to full screen console state
Sends a disconnect message to the server
This is also called on Com_Error, so it shouldn't cause any errors
=====================
*/
static int	cl_redl_reconnecting;	// `redownload` is reconnecting: CL_Disconnect keeps cl_redownload

// a connection's counts for its client.disconnect event, with the keys of kpnp.closed where they mean the same: the
// valid frames taken in, and over protocol 32 the netchan's datagrams and bytes each way and the incoming sequence
// numbers skipped (KPNP's kpnp.closed has those); "" in a demo and before the server has accepted
static const char *CL_CountsText (void)
{
	static char	text[200];

	if (cls.state < ca_connected || cl.attractloop)
		return "";
	if (CL_KpnpActive ())
		Com_sprintf (text, sizeof(text), " frames_received=%d", cls.frames_received);
	else
		Com_sprintf (text, sizeof(text), " frames_received=%d bytes_sent=%llu bytes_received=%llu datagrams_sent=%u "
			"datagrams_received=%u drops=%u", cls.frames_received, (unsigned long long)cls.netchan.bytes_sent,
			(unsigned long long)cls.netchan.bytes_received, cls.netchan.datagrams_sent, cls.netchan.datagrams_received,
			cls.netchan.drops);
	return text;
}

// one client.disconnect event: why (com_drop_reason: user, server, error, reconnect; "other" for a new connect), what
// ended it (via), from where, how long the connection lasted. A map change's reconnect is debug.
static void CL_LogDisconnect (void)
{
	const char	*reason = com_drop_reason ? com_drop_reason : cl_log_reconnect ? "reconnect" : "other";
	int			level = !strcmp (reason, "reconnect") ? LL_DEBUG : LL_INFO;
	char		err[300] = "";

	if (!KPLOG_ON (LA_CLIENT, level))
		return;
	if (!strcmp (reason, "error") || !strcmp (reason, "server"))
		Com_sprintf (err, sizeof(err), " msg=%s", KPLog_Q (com_drop_msg));
	KPLOG (LA_CLIENT, level, "client.disconnect", "reason=%s server=%s map=%s seconds=%.1f demo=%d%s via=%s%s%s", reason,
		KPLog_Q (cls.servername[0] ? cls.servername : "-"), KPLog_Q (cl.configstrings[CS_MODELS+1][0] ? cl.configstrings[CS_MODELS+1] : "-"),
		cl_connected_t > 0 ? KPLog_Time () - cl_connected_t : 0.0, cl.attractloop ? 1 : 0, err,
		cl_disconnect_via ? cl_disconnect_via : "-", CL_ProtocolText (), CL_CountsText ());
}

void CL_Disconnect (void)
{
	if (cls.state == ca_disconnected)
	{
		cl_disconnect_via = NULL;
		return;
	}

	CL_LogDisconnect ();
	cl_disconnect_via = NULL;
	cl_connected_t = 0;
	cl_conn_attempts = 0;

	if (cl_timedemo && cl_timedemo->value)
	{
		int	time;
		
		time = Sys_Milliseconds () - cl.timedemo_start;
		if (time > 0)
			Com_Printf ("%i frames, %3.1f seconds: %3.1f fps\n", cl.timedemo_frames,
			time/1000.0, cl.timedemo_frames*1000.0 / time);
	}

	VectorClear (cl.refdef.blend);
	re.CinematicSetPalette(NULL);

	M_ForceMenuOff ();
	// every layer, the game-mode ones too: none outlives the connection (one pushed while disconnected stays, as the
	// menus do, until a connection is dropped)
	KP_ScreenLayersClear (true);

	Key_RestoreServerBindings ();
	Key_ClearHeldLines ();

	cls.connect_time = 0;

	SCR_StopCinematic ();

	if (cls.demorecording)
		CL_Stop_f ();

	CL_DownloadClearMissing ();		// the next server may have those files
	CL_DownloadClearNewModels ();

	CL_SendDisconnect ();
	CL_KpnpDisconnect ();
	CL_FilesEnd ();

	CL_ClearState ();
	CL_ResetServerRate ();

	// stop download
	if (cls.download) {
		fclose(cls.download);
		cls.download = NULL;
	}
	CL_DownloadSetPending (false);
	CL_DownloadNewConnection ();		// fast-downloads: forget the kpded2 transfer and the request pacing
	CL_DownloadClearRefreshed ();
	if (!cl_redl_reconnecting)
		cl_redownload = 0;

	cls.state = ca_disconnected;
}

void CL_Disconnect_f (void)
{
	com_drop_reason = "user";	// the drop below is the user's choice, not an error (Com_Error, client.disconnect)
	cl_disconnect_via = "disconnect";
	Com_Error (ERR_DROP, "Disconnected from server");
}

// true on a KPNP connection or demo, which changes level and downloads with its own messages: the caller, one of
// protocol 32's sign-on words, then does not run, and a debug line is printed
static qboolean CL_KpnpSkipsSignon (void)
{
	if (!CL_KpnpActive ())
		return false;
	Com_DPrintf ("\"%s\" is protocol 32's sign-on: not run on a KPNP connection\n", Cmd_Argv (0));
	return true;
}

/*
=================
CL_Changing_f

Just sent as a hint to the client that they should
drop to full console
=================
*/
void CL_Changing_f (void)
{
	if (CL_KpnpSkipsSignon ())
		return;

	//ZOID
	//if we are downloading, we don't change!  This so we don't suddenly stop downloading a map
	if (cls.download)
		return;

	SCR_BeginLoadingPlaque ();
	cls.state = ca_connected;	// not active anymore, but not disconnected
	Com_DPrintf ("\nChanging map...\n");		// the map.load event says how it went
	cl_log_reconnect = 1;
}


/*
=================
CL_Reconnect_f

The server is changing levels
=================
*/
void CL_Reconnect_f (void)
{
	cl_kpnpplay_t	play;

	//ZOID
	//if we are downloading, we don't change!  This so we don't suddenly stop downloading a map
	if (cls.download)
		return;
	CL_KpnpPlayState (&play);
	if (play.playing)
		return;		// a KPNP demo's play has no server to connect to again (its servername is the demo's file)

	S_StopAllSounds ();
	SCR_StopCinematic ();
	cl_log_reconnect = 1;		// a reconnect's disconnect/connect events are debug (map.load tells how it went)
	if (cls.state == ca_connected && !CL_KpnpActive ()) {
		Com_DPrintf ("reconnecting...\n");
		cls.state = ca_connected;
		MSG_WriteChar (&cls.netchan.message, clc_stringcmd);
		MSG_WriteString (&cls.netchan.message, "new");
		return;
	}

	if (*cls.servername) {
		if (cls.state >= ca_connected) {
			cl_disconnect_via = "reconnect";
			CL_Disconnect();
			cls.connect_time = cls.realtime - 1500;
		} else
			cls.connect_time = -99999; // fire immediately

		cls.state = ca_connecting;
		Com_DPrintf ("reconnecting...\n");
	}
}

/*
=================
Server pings: the time each "info" packet was sent, so a reply shows its round trip in the Join Server menu.
A reply from an address not in the table (a broadcast answer) is timed from the broadcast.
=================
*/
#define CL_MAX_SERVERLIST	256				// servers.txt entries pinged at most
#define CL_MAX_ADDRESSBOOK	127				// address book cvars adr0 .. adr126 pinged (the menu edits the first few)
#define CL_MAX_PINGSENT		(CL_MAX_ADDRESSBOOK + CL_MAX_SERVERLIST + 4)

static struct
{
	netadr_t	adr;		// the address the packet went to (for a GameSpy query: the query address)
	int			time;		// when it was sent
	int			gs;			// a GameSpy "\status\" query (servers.txt), not a Quake II info packet
	int			ping;		// round trip of the first reply, -1 until one came
	srvl_gs_t	acc;		// what the reply datagrams said so far
}	cl_pingsent[CL_MAX_PINGSENT];
static int		cl_numpingsent;
static int		cl_broadcast_time;

// While the Join Server menu is open, the addresses of the last search that have not answered are asked again: at most
// CL_PING_REFRESHES times after a search, CL_PING_REFRESH_MS apart, among the first CL_PING_REFRESH_MAX addresses pinged.
#define CL_PING_REFRESHES		2
#define CL_PING_REFRESH_MS		1000
#define CL_PING_REFRESH_MAX		50
static int		cl_refreshes_done;
static int		cl_refresh_time;

static void CL_NotePingSent (netadr_t adr, int gs)
{
	if (cl_numpingsent < CL_MAX_PINGSENT)
	{
		cl_pingsent[cl_numpingsent].adr = adr;
		cl_pingsent[cl_numpingsent].time = Sys_Milliseconds ();
		cl_pingsent[cl_numpingsent].gs = gs;
		cl_pingsent[cl_numpingsent].ping = -1;
		SRVL_GSInit (&cl_pingsent[cl_numpingsent].acc);
		cl_numpingsent++;
	}
}

// servers.txt lists GameSpy query ports: a plain datagram "\status\" with no 0xffffffff header (see cl_srvlist.h)
static void CL_SendQuery (netadr_t adr, int gs)
{
	if (gs)
		NET_SendPacket (NS_CLIENT, 8, "\\status\\", adr);
	else
		Netchan_OutOfBandPrint (NS_CLIENT, adr, "info %i", PROTOCOL_VERSION);
}

static void CL_SendInfoPing (netadr_t adr)
{
	CL_SendQuery (adr, 0);
	CL_NotePingSent (adr, 0);
}

static void CL_SendGameSpyQuery (netadr_t adr)
{
	CL_SendQuery (adr, 1);
	CL_NotePingSent (adr, 1);
}

/*
=================
CL_GameSpyReply

A datagram that does not start with 0xffffffff, from an address we sent a "\status\" query to: merge it into that
server's record and show the server in the Join Server menu at its game address (hostport, else query port + 10).
Returns false when the packet is not such a reply.
=================
*/
static qboolean CL_GameSpyReply (void)
{
	int			i, now, queryport, gameport;
	char		info[96], hostbuf[64];
	netadr_t	gadr;
	srvl_gs_t	*gs;

	if (net_message.cursize < 2 || net_message.data[0] != '\\')
		return false;
	for (i = 0; i < cl_numpingsent; i++)
		if (cl_pingsent[i].gs && NET_CompareAdr (cl_pingsent[i].adr, net_from))
			break;
	if (i == cl_numpingsent)
		return false;

	now = Sys_Milliseconds ();
	gs = &cl_pingsent[i].acc;
	if (SRVL_GSParse (gs, (char *)net_message.data, net_message.cursize) <= 0 || !gs->gotany)
		return true;			// ours, but nothing usable in it

	if (cl_pingsent[i].ping < 0)	// the first datagram times the round trip; the later parts of a split reply do not
	{
		cl_pingsent[i].ping = now - cl_pingsent[i].time;
		if (cl_pingsent[i].ping < 0)
			cl_pingsent[i].ping = 0;
	}

	gadr = net_from;
	queryport = (unsigned short)BigShort (net_from.port);
	gameport = SRVL_GSGamePort (gs, queryport);
	gadr.port = BigShort ((short)gameport);

	Com_sprintf (hostbuf, sizeof(hostbuf), "%s", gs->hostname[0] ? gs->hostname : NET_AdrToString (gadr));
	Com_sprintf (info, sizeof(info), "%s %s %2i/%2i", hostbuf, gs->mapname[0] ? gs->mapname : "-",
		gs->numplayers < 0 ? 0 : gs->numplayers, gs->maxplayers < 0 ? 0 : gs->maxplayers);
	M_AddToServerList (gadr, info, cl_pingsent[i].ping, gs->gametype);
	return true;
}

static qboolean CL_PingAlreadySent (netadr_t adr)
{
	int		i;

	for (i = 0; i < cl_numpingsent; i++)
		if (NET_CompareAdr (cl_pingsent[i].adr, adr))
			return true;
	return false;
}

/*
=================
CL_ParseStatusMessage

Handle a reply from a ping
=================
*/
void CL_ParseStatusMessage (void)
{
	char	*s;
	int		i, ping = -1, t0 = 0;

	s = MSG_ReadString(&net_message);

	Com_Printf ("%s\n", s);

	for (i = 0; i < cl_numpingsent; i++)
		if (NET_CompareAdr (cl_pingsent[i].adr, net_from))
		{
			t0 = cl_pingsent[i].time;
			break;
		}
	if (!t0)
		t0 = cl_broadcast_time;
	if (t0)
	{
		ping = Sys_Milliseconds () - t0;
		if (ping < 0)
			ping = 0;
	}
	if (i < cl_numpingsent && cl_pingsent[i].ping < 0)
		cl_pingsent[i].ping = ping;
	M_AddToServerList (net_from, s, ping, NULL);
}


/*
=================
The list file (cvar cl_serverlist, default servers.txt in the base directory): where servers.txt is read from and the master's list is saved to.
Returns false when the list is turned off (empty value).
=================
*/
static qboolean CL_ServerListPath (char *path, int size)
{
	cvar_t	*cv = Cvar_Get ("cl_serverlist", "servers.txt", 0);

	if (!cv->string[0])
		return false;
	if (FS_PathIsAbsolute (cv->string))
		Com_sprintf (path, size, "%s", cv->string);
	else
		Com_sprintf (path, size, "%s/%s", fs_basedir->string, cv->string);
	return true;
}

/*
=================
CL_ServerListReport

A bad or ignored line of servers.txt: printed once on the console (not again while the file keeps its contents)
=================
*/
static void CL_ServerListReport (void *ctx, int line, const char *msg)
{
	if (*(int *)ctx)
		Com_Printf ("%s:%i: %s\n", ((char *)ctx) + sizeof(int), line, msg);
}

/*
=================
CL_PingServerList

Sends a GameSpy status query (the list holds query ports) to every address of the list file (cvar cl_serverlist, default servers.txt, in the base directory;
empty = off), except those already pinged (address book, earlier lines).
=================
*/
static void CL_PingServerList (void)
{
	static srvl_entry_t	entries[CL_MAX_SERVERLIST];
	static unsigned		reported_sig;
	static int			reported_once;
	struct { int print; char name[MAX_OSPATH + 8]; } rctx;
	cvar_t		*cv;
	char		path[MAX_OSPATH];
	FILE		*f;
	char		*buf;
	long		len;
	int			n, total, i, sent = 0, dup = 0, bad = 0;
	unsigned	sig;
	cv = Cvar_Get ("cl_serverlist", "servers.txt", 0);
	if (!CL_ServerListPath (path, sizeof(path)))
		return;

	f = FS_fopen (path, "rb");
	if (!f)
	{
		if (strcmp (cv->string, "servers.txt"))		// the default file is optional; a name the player chose must exist
			Com_Printf ("cl_serverlist: cannot open %s\n", path);
		return;
	}
	fseek (f, 0, SEEK_END);
	len = ftell (f);
	fseek (f, 0, SEEK_SET);
	if (len < 0 || len > 1024 * 1024)
	{
		fclose (f);
		Com_Printf ("%s: %s (limit 1 MB); no servers from the list\n", path, len < 0 ? "unreadable" : "file too large");
		return;
	}
	buf = Z_Malloc (len + 1);
	if ((long)fread (buf, 1, len, f) != len)
	{
		fclose (f);
		Z_Free (buf);
		Com_Printf ("%s: read error; no servers from the list\n", path);
		return;
	}
	fclose (f);
	buf[len] = 0;

	// report bad lines only when the file's contents changed since the last report
	sig = 2166136261u;
	for (i = 0; i < len; i++)
		sig = (sig ^ (unsigned char)buf[i]) * 16777619u;
	sig ^= (unsigned)len;
	rctx.print = !reported_once || sig != reported_sig;
	reported_once = 1;
	reported_sig = sig;
	Com_sprintf (rctx.name, sizeof(rctx.name), "%s", cv->string);

	n = SRVL_Parse (buf, (int)len, entries, CL_MAX_SERVERLIST, &total, CL_ServerListReport, &rctx);
	Z_Free (buf);
	if (total > n && rctx.print)
		Com_Printf ("%s: %i entries, only the first %i are used\n", cv->string, total, n);

	for (i = 0; i < n; i++)
	{
		netadr_t	adr;

		if (!NET_StringToAdr (entries[i].text, &adr))
		{
			bad++;
			if (rctx.print)
				Com_Printf ("%s:%i: cannot resolve %s\n", cv->string, entries[i].line, entries[i].text);
			continue;
		}
		if (!adr.port)
			adr.port = BigShort(PORT_SERVER);
		if (CL_PingAlreadySent (adr))
		{
			dup++;
			continue;
		}
		CL_SendGameSpyQuery (adr);
		sent++;
	}
	Com_Printf ("querying %i servers from %s (%i already pinged, %i unresolved)\n", sent, cv->string, dup, bad);
}


/*
=================
The master server (community patch readme "Internet server browsing"): "Join server" asks cl_master (default master.kingpin.info) for the live
list, in a background thread (cl_master.c). The servers of servers.txt are queried at once, so the menu fills while the master is asked; when the
list arrives it is saved to servers.txt and the servers not queried yet are queried. A master that does not answer leaves servers.txt as it is.
=================
*/
static int CL_FileSame (const char *path, const char *text, int len)
{
	FILE	*f = FS_fopen (path, "rb");
	char	*buf;
	int		same = 0;

	if (!f)
		return 0;
	buf = Z_Malloc (len + 2);
	same = ((int)fread (buf, 1, len + 1, f) == len) && !memcmp (buf, text, len);
	Z_Free (buf);
	fclose (f);
	return same;
}

/*
Writes the list atomically: a temp file first, the old file kept as <path>.bak (the one before it is dropped), then the rename. An unchanged list is
not written. Returns 1 when written, 0 when unchanged, -1 on an error (printed on the console; the old file is left in place or restored).
*/
static int CL_WriteServerListFile (const char *path, const char *text, int len)
{
	char	tmp[MAX_OSPATH + 8], bak[MAX_OSPATH + 8];
	FILE	*f;
	int		ok, err;

	if (strlen (path) + 5 >= sizeof(tmp))
	{
		Com_Printf ("%s: the path is too long to save the list\n", path);
		return -1;
	}
	if (CL_FileSame (path, text, len))
		return 0;
	sprintf (tmp, "%s.tmp", path);
	sprintf (bak, "%s.bak", path);
	errno = 0;
	f = FS_fopen (tmp, "wb");
	ok = f && (int)fwrite (text, 1, len, f) == len && !fflush (f);
	err = errno;
	if (f && fclose (f) && ok)
	{
		ok = 0;
		err = errno;
	}
	if (!ok)
	{
		Com_Printf ("%s: cannot write the server list (%s); the old file is kept\n", tmp, err ? strerror (err) : "write failed");
		FS_remove (tmp);
		return -1;
	}
	f = FS_fopen (path, "rb");
	if (f)
	{
		fclose (f);
		FS_remove (bak);
		if (FS_rename (path, bak))
		{
			Com_Printf ("%s: cannot keep the old list as %s; the new list is not saved\n", path, bak);
			FS_remove (tmp);
			return -1;
		}
	}
	if (FS_rename (tmp, path))
	{
		Com_Printf ("%s: cannot put the new list in place (%s)\n", path, strerror (errno));
		FS_rename (bak, path);		// put the old one back
		FS_remove (tmp);
		return -1;
	}
	return 1;
}

static void CL_MasterReport (void *ctx, int line, const char *msg)
{
	Com_Printf ("master list, entry %i: %s\n", line, msg);
}

static void CL_MasterPoll (void)
{
	static srvl_entry_t	entries[CL_MAX_SERVERLIST];
	const char	*data, *spec;
	char		err[200], path[MAX_OSPATH], text[CL_MAX_SERVERLIST * (SRVL_MAX_ADDR + 2) + 512];
	int			len, r, n, total, final, i, sent = 0, dup = 0, bad = 0, w;

	r = CL_MasterResult (&data, &len, err, sizeof(err));
	if (!r)
		return;
	spec = CL_MasterSpec ();
	if (r < 0)
	{
		Com_Printf ("master server %s: %s; the saved list is used\n", spec, err);
		return;
	}
	n = SRVL_MasterParseList (data, len, entries, CL_MAX_SERVERLIST, &total, &final, CL_MasterReport, NULL);
	CL_MasterDone ();
	if (n == 0)
	{
		Com_Printf ("master server %s: no servers in the reply; the saved list is used\n", spec);
		return;
	}
	Com_Printf ("master server %s: %i servers%s\n", spec, total, final ? "" : " (the reply was cut off)");
	if (total > n)
		Com_Printf ("master server: only the first %i are used\n", n);

	// save it as the fallback copy, only a complete reply
	if (final && CL_ServerListPath (path, sizeof(path)))
	{
		w = SRVL_FormatList (text, sizeof(text), entries, n, spec);
		if (w > 0)
		{
			r = CL_WriteServerListFile (path, text, w);
			if (r > 0)
				Com_Printf ("saved the list to %s (the previous one is %s.bak)\n", path, path);
		}
	}

	// query the ones not queried yet (servers.txt may have had them)
	for (i = 0; i < n; i++)
	{
		netadr_t	adr;

		if (!NET_StringToAdr (entries[i].text, &adr))
		{
			bad++;
			continue;
		}
		if (!adr.port)
			adr.port = BigShort(PORT_SERVER);
		if (CL_PingAlreadySent (adr))
		{
			dup++;
			continue;
		}
		CL_SendGameSpyQuery (adr);
		sent++;
	}
	Com_Printf ("querying %i more servers from the master (%i already pinged, %i unresolved)\n", sent, dup, bad);
}

static void CL_MasterRefresh (void)
{
	static int	last_start;
	int			now = Sys_Milliseconds ();

	if (!cl_master || !cl_master->string[0])
		return;
	if (last_start && now - last_start < CL_SEARCH_INTERVAL)
		return;				// asked a moment ago
	if (CL_MasterStart (cl_master->string, Com_VersionString ()))
	{
		last_start = now;
		Com_Printf ("asking the master server %s for the server list...\n", cl_master->string);
	}
}

/*
=================
CL_PingServers_f
=================
*/
void CL_PingServers_f (void)
{
	int			i;
	netadr_t	adr;
	char		name[32];
	char		*adrstring;
	cvar_t		*noudp;

	NET_Config (true);		// allow remote

	cl_numpingsent = 0;
	cl_broadcast_time = Sys_Milliseconds ();
	cl_refreshes_done = 0;
	cl_refresh_time = cl_broadcast_time;

	// send a broadcast packet
	Com_Printf ("pinging broadcast...\n");

	noudp = Cvar_Get ("noudp", "0", CVAR_NOSET);
	if (!noudp->value)
	{
		adr.type = NA_BROADCAST;
		adr.port = BigShort(PORT_SERVER);
		Netchan_OutOfBandPrint (NS_CLIENT, adr, "info %i", PROTOCOL_VERSION);
	}

	// send a packet to each address book entry
	for (i=0 ; i<CL_MAX_ADDRESSBOOK ; i++)
	{
		Com_sprintf (name, sizeof(name), "adr%i", i);
		adrstring = Cvar_VariableString (name);
		if (!adrstring || !adrstring[0])
			continue;

		if (!NET_StringToAdr (adrstring, &adr))
		{
			Com_Printf ("Bad address: %s\n", adrstring);
			continue;
		}
		if (!adr.port)
			adr.port = BigShort(PORT_SERVER);
		if (CL_PingAlreadySent (adr))
			continue;
		Com_Printf ("pinging %s...\n", adrstring);
		CL_SendInfoPing (adr);
	}

	// and to each address of servers.txt
	CL_PingServerList ();

	// and the master server's list, when it arrives (in the background)
	CL_MasterRefresh ();
}


/*
=================
CL_RefreshServerPings

Called while the Join Server menu is drawn: sends the query of the last search again (an "info" packet, or the "\status\"
query of a servers.txt entry) to each address that has not answered yet, once a second, twice after each search. Its reply
is timed from this send.
=================
*/
void CL_RefreshServerPings (void)
{
	int		i, n, now;

	if (cl_refreshes_done >= CL_PING_REFRESHES || !cl_numpingsent)
		return;
	now = Sys_Milliseconds ();
	if (now - cl_refresh_time < CL_PING_REFRESH_MS)
		return;
	cl_refresh_time = now;
	cl_refreshes_done++;

	n = cl_numpingsent < CL_PING_REFRESH_MAX ? cl_numpingsent : CL_PING_REFRESH_MAX;
	for (i = 0; i < n; i++)
	{
		if (cl_pingsent[i].ping >= 0)
			continue;
		CL_SendQuery (cl_pingsent[i].adr, cl_pingsent[i].gs);
		SRVL_GSInit (&cl_pingsent[i].acc);
		cl_pingsent[i].time = now;
	}
}


/*
=================
CL_Skins_f

List the players' skins
=================
*/
void CL_Skins_f (void)
{
	int		i;

	for (i=0 ; i<MAX_CLIENTS ; i++)
	{
		if (!cl.configstrings[CS_PLAYERSKINS+i][0])
			continue;
		Com_Printf ("client %i: %s\n", i, cl.configstrings[CS_PLAYERSKINS+i]);
	}
}




/*
=================
CL_FromServerConnecting

True when the packet being read comes from the server this client is connecting to.
=================
*/
static qboolean CL_FromServerConnecting (void)
{
	if (cls.state == ca_connecting && NET_CompareAdr (net_from, cl_connect_adr))
		return true;

	Com_DPrintf ("%s: reply ignored, not from the server being connected to\n", NET_AdrToString (net_from));
	return false;
}

/*
=================
CL_ClientConnect

The server accepted the connection (line: the packet's text after its four
bytes of all ones). A KPNP connection's channel is set up too, and never sent:
its counters hold the command numbers.
=================
*/
static void CL_ClientConnect (const char *line)
{
	clk_answer_t	answer;

	if (cls.state == ca_connected)
	{
		Com_Printf ("Dup connect received.  Ignored.\n");
		return;
	}
	if (!CL_FromServerConnecting ())
		return;
	answer = CL_KpnpAnswer (line, false);
	if (answer == CLK_ENDED)
		return;
	Netchan_Setup (NS_CLIENT, &cls.netchan, net_from, cls.quakePort);
	Movelevel_ClientLocal (NET_IsLocalAddress (cls.netchan.remote_address));
	cls.frames_received = 0;
	if (answer == CLK_P32)
	{
		MSG_WriteChar (&cls.netchan.message, clc_stringcmd);
		MSG_WriteString (&cls.netchan.message, "new");
	}
	cls.state = ca_connected;
	// one client.connect event when the server accepts (a map change's reconnect: debug)
	cl_connected_t = KPLog_Time ();
	KPLOG (LA_CLIENT, cl_log_reconnect ? LL_DEBUG : LL_INFO, "client.connect", "server=%s address=%s loopback=%d attempts=%d ms=%d%s",
		KPLog_Q (cls.servername), KPLog_Q (NET_AdrToString (net_from)), net_from.type == NA_LOOPBACK ? 1 : 0, cl_conn_attempts,
		cl_conn_t0 > 0 ? (int)((cl_connected_t - cl_conn_t0) * 1000.0 + 0.5) : 0, CL_ProtocolText ());
	cl_log_reconnect = 0;
	cl_conn_attempts = 0;
	cl_conn_t0 = 0;
}

/*
=================
CL_ConnectionlessPacket

Responses to broadcasts, etc
=================
*/
void CL_ConnectionlessPacket (void)
{
	char	*s;
	char	*c;
	
	MSG_BeginReading (&net_message);
	MSG_ReadLong (&net_message);	// skip the -1

	s = MSG_ReadStringLine (&net_message);

	Cmd_TokenizeString (s, false);

	c = Cmd_Argv(0);

	Com_DPrintf ("%s: %s\n", NET_AdrToString (net_from), c);

	// server connection
	if (!strcmp(c, "client_connect"))
	{
		CL_ClientConnect (s);
		return;
	}

	// server responding to a status broadcast
	if (!strcmp(c, "info"))
	{
		CL_ParseStatusMessage ();
		return;
	}

	// remote command from gui front end
	if (!strcmp(c, "cmd"))
	{
		if (!NET_IsLocalAddress(net_from))
		{
			Com_Printf ("Command packet from remote host.  Ignored.\n");
			return;
		}
		Sys_AppActivate ();
		s = MSG_ReadString (&net_message);
		Cbuf_AddText (s);
		Cbuf_AddText ("\n");
		return;
	}
	// print command from somewhere
	if (!strcmp(c, "print"))
	{
		s = MSG_ReadString (&net_message);
		Com_Printf ("%s", s);
		if (cls.state == ca_connecting && CL_FromServerConnecting ())
			CL_KpnpAnswer (s, true);		// a refusal ends the attempt
		return;
	}

	// ping from somewhere
	if (!strcmp(c, "ping"))
	{
		Netchan_OutOfBandPrint (NS_CLIENT, net_from, "ack");
		return;
	}

	// challenge from the server we are connecting to
	if (!strcmp(c, "challenge"))
	{
		if (!CL_FromServerConnecting ())
			return;
		cls.challenge = atoi(Cmd_Argv(1));
		CL_SendConnectPacket ();
		return;
	}

	// echo request from server
	if (!strcmp(c, "echo"))
	{
		Netchan_OutOfBandPrint (NS_CLIENT, net_from, "%s", Cmd_Argv(1) );
		return;
	}

	Com_Printf ("Unknown command.\n");
}

/*
=================
CL_ReadPackets
=================
*/
static void CL_MasterPoll (void);

// a protocol 32 connection that has heard nothing from its server for cl_timeout seconds is dropped; KPNP's library
// times its own connection
static void CL_CheckTimeout (void)
{
	if (CL_KpnpActive ())
		return;

	if (cls.state >= ca_connected
	 && cls.realtime - cls.netchan.last_received > cl_timeout->value*1000)
	{
		if (++cl.timeoutcount > 5)	// timeoutcount saves debugger
		{
			Com_Printf ("\nServer connection timed out.\n");
			cl_disconnect_via = "timeout";
			CL_Disconnect ();
		}
	}
	else
		cl.timeoutcount = 0;
}

void CL_ReadPackets (void)
{
	CL_MasterPoll ();
	CL_ParseRestore ();		// fast-downloads: an error inside an svc_cpacket left net_message on its content

	while (NET_GetPacket (NS_CLIENT, &net_from, &net_message))
	{
//	Com_Printf ("packet\n");
		//
		// remote command packet
		//
		if (net_message.cursize >= 4 && *(int *)net_message.data == -1)
		{
			CL_ConnectionlessPacket ();
			continue;
		}

		// a GameSpy status reply from a server of servers.txt (a plain datagram, no 0xffffffff header)
		if (CL_GameSpyReply ())
			continue;

		if (CL_KpnpDatagram ())
			continue;

		if (cls.state == ca_disconnected || cls.state == ca_connecting)
			continue;		// dump it if not connected

		if (net_message.cursize < 8)
		{
			Com_Printf ("%s: Runt packet\n",NET_AdrToString(net_from));
			continue;
		}

		//
		// packet from server
		//
		if (!NET_CompareAdr (net_from, cls.netchan.remote_address))
		{
			Com_DPrintf ("%s:sequenced packet without connection\n"
				,NET_AdrToString(net_from));
			continue;
		}
		if (!Netchan_Process(&cls.netchan, &net_message))
			continue;		// wasn't accepted for some reason
		CL_NetStats_Received ();		// net.window (cl_netstats.c)
		CL_ParseServerMessage ();
	}

	CL_KpnpFrame ();
	CL_CheckTimeout ();
}


//=============================================================================

/*
==============
CL_FixUpGender

Kingpin has no gender fix-up: the userinfo goes out as it is
==============
*/
void CL_FixUpGender (void)
{
}

/*
==============
CL_Userinfo_f
==============
*/
void CL_Userinfo_f (void)
{
	Com_Printf ("User info settings:\n");
	Info_Print (Cvar_Userinfo());
}

/*
=================
CL_Snd_Restart_f

Restart the sound subsystem so it can pick up
new parameters and flush all sounds
=================
*/
void CL_Snd_Restart_f (void)
{
	S_Shutdown ();
	S_Init ();
	CL_RegisterSounds ();
}

int precache_check; // for autodownload of precache items
int precache_spawncount;
int precache_tex;
int precache_model_skin;

byte *precache_model; // used for skin checking in alias models

#define PLAYER_MULT 17	// Kingpin: 3 mdx parts + 8 weapon mdx + 3 skins; + skinfolder.txt, extras.txt, the extras models (17, was 14)

// ENV_CNT is map load, ENV_CNT+1 is first env map
#define ENV_CNT (CS_PLAYERSKINS + MAX_CLIENTS * PLAYER_MULT)
#define TEXTURE_CNT (ENV_CNT+13)

/* Quake II's static env_suf[6] (the skybox download suffixes) is not here: Kingpin's CL_RequestNextDownload has no skybox step. */




/*
As the community patch: more of what a map and its players need is downloaded, all over the stock "download" /
"download5" requests (no protocol change): sounds with the "sound/" prefix, the sky's six sides and its window reflection, the skins named
inside every .md2 / .mdx (downloaded or not), and a new player model's skinfolder.txt, extras.txt and the extras its variant uses.
Beyond the patch: a new model the server names as .glb or .md3, one the player has no original of (CL_CheckOrDownloadFile:
a server never replaces a model the player has), the images inside every .md3, and the .frames and .eject beside a .glb
or .md3 the player has.
*/
static int	dl_skin_model;		// models phase: the CS_MODELS index whose skins are being checked
static int	dl_skin_index;		// and the next skin in it
static int	dl_side;			// and the next file beside it to ask for (CL_CheckModelSidecars)
static int	dl_sky;				// sky phase: next of the 7 files
static int	dl_fixed;			// sounds phase: the next of dl_fixed_files (dlnames.c) to ask for
static int	dl_gender;			// sounds phase: which gender (0 male, 1 female) of a "*" player sound is asked for next
static char	dl_paks[16][64];	// the .pak files the server's configstrings name (cl_dlsched.h), downloaded first
static int	dl_num_paks;
static int	dl_pak_next;
static int	dl_player_new;		// the current player's model was downloaded in this connection (so its skinfolder.txt / extras.txt are asked for)
static char	dl_newmodels[MAX_CLIENTS][MAX_QPATH];	// those models ("name/"); cleared by CL_Disconnect (CL_DownloadClearNewModels)
static int	dl_numnewmodels;

void CL_DownloadClearNewModels (void)
{
	dl_numnewmodels = 0;
}

static qboolean CL_DownloadNewModel (const char *model, qboolean add)
{
	int		i;

	for (i = 0; i < dl_numnewmodels; i++)
		if (!strcmp (dl_newmodels[i], model))
			return true;
	if (add && dl_numnewmodels < MAX_CLIENTS)
	{
		CL_CopyString (dl_newmodels[dl_numnewmodels++], model, MAX_QPATH);
		return true;
	}
	return false;
}
static int	dl_extra;			// the current player's next extras entry

// the images named in model file `name` (.md3); false when a download was started (*idx is the next image to check)
static qboolean CL_CheckMd3Skins (const char *name, int *idx)
{
	byte	*buf;
	int		len, num, k;
	char	names[CL_MD3_IMAGES][MAX_QPATH];

	len = FS_LoadFile ((char *)name, (void **)&buf);
	if (!buf)
		return true;
	num = CL_Md3SkinNames (buf, len, names, CL_MD3_IMAGES);
	FS_FreeFile (buf);

	for (k = *idx; k < num; k++)
	{
		*idx = k + 1;
		if (!CL_CheckOrDownloadFile (names[k]))
			return false;
	}
	return true;
}

// the skins named in model file `name` (.md2 / .mdx / .md3); false when a download was started (*idx is the next skin to check)
static qboolean CL_CheckModelSkins (const char *name, int *idx)
{
	byte	*buf;
	int		len, n, num, ofs, k;
	char	skin[MAX_QPATH];

	n = strlen (name);
	if (n < 5 || name[0] == '*' || name[0] == '#')
		return true;
	if (DL_HasType (name, ".md3"))
		return CL_CheckMd3Skins (name, idx);
	if (!DL_HasType (name, ".md2") && !DL_HasType (name, ".mdx"))
		return true;
	len = FS_LoadFile ((char *)name, (void **)&buf);
	if (!buf)
		return true;

	num = CL_ModelSkinTable (buf, len, &ofs);

	for (k = *idx; k < num; k++)
	{
		memcpy (skin, buf + ofs + k * MAX_SKINNAME, sizeof(skin) - 1);
		skin[sizeof(skin) - 1] = 0;
		*idx = k + 1;
		if (skin[0] && !CL_CheckOrDownloadFile (skin))
		{
			FS_FreeFile (buf);
			return false;
		}
	}
	FS_FreeFile (buf);
	return true;
}

// the sidecars (.frames, .eject) beside model file `name` when it is a .glb or .md3 the player has, each asked for once;
// false when a download was started (dl_side is the next one to ask for)
static qboolean CL_CheckModelSidecars (const char *name)
{
	char	side[DL_SIDECARS][MAX_QPATH];
	int		n;

	if (FS_LoadFile ((char *)name, NULL) == -1)
		return true;
	n = DL_SidecarFiles (name, side);		// (none beside another name)
	while (dl_side < n)
		if (!CL_CheckOrDownloadFile (side[dl_side++]))
			return false;
	dl_side = 0;
	return true;
}

/*
=================
CL_MapMismatch

Drops the connection: the map's file is not the server's
=================
*/
static _Noreturn void CL_MapMismatch (unsigned map_checksum)
{
	strncpy (cl_redl_map, cl.configstrings[CS_MODELS+1], MAX_QPATH - 1);	// for the "redownload" command
	cl_redl_map[MAX_QPATH - 1] = 0;
	Com_Error (ERR_DROP, "Local map version differs from server: %i != '%s'\n",
		map_checksum, cl.configstrings[CS_MAPCHECKSUM]);
}

// whether a map's checksum is the server's
static qboolean CL_MapChecksumMatches (unsigned map_checksum)
{
	return map_checksum == atoi(cl.configstrings[CS_MAPCHECKSUM]);
}

/*
=================
CL_CheckMapFile

The map's file as the asset sources now give it against the server's checksum, as the precache checks it; a file that is
not there counts as a mismatch
=================
*/
void CL_CheckMapFile (void)
{
	void		*buf;
	int			length;
	unsigned	map_checksum;

	length = FS_LoadFile (cl.configstrings[CS_MODELS+1], &buf);
	if (!buf)
		CL_MapMismatch (0);
	map_checksum = LittleLong (Com_BlockChecksum (buf, length));
	FS_FreeFile (buf);
	if (!CL_MapChecksumMatches (map_checksum))
		CL_MapMismatch (map_checksum);
}

/*
=================
CL_LoadLevel

Loads the level's collision map (configstring CS_MODELS+1); false when its
checksum, in *checksum, is not the server's
=================
*/
qboolean CL_LoadLevel (unsigned *checksum)
{
	CM_LoadMap (cl.configstrings[CS_MODELS+1], true, checksum);
	// a load that read the file passed the check of it: CL_PrepRefresh need not read it again. One that kept the server's map
	// (a listen game's, after a change of the asset sources) did not: CL_PrepRefresh checks the new list's file
	cl.map_check = CM_SourcesStale ();
	return CL_MapChecksumMatches (*checksum);
}

void CL_RequestNextDownload (void)
{
	unsigned	map_checksum;		// for detecting cheater maps
	char fn[MAX_OSPATH];
	char *parts[3];
	int		n;

	CL_DownloadSetPending (false);		// CL_CheckOrDownloadFile sets it again when it starts a download

	// PAK files first (patch readme "PAK downloading tweaks"): every configstring naming a .pak, before anything else
	while (dl_pak_next < dl_num_paks)
	{
		if (!CL_CheckOrDownloadFile (dl_paks[dl_pak_next++]))
			return; // started a download
	}

//ZOID
	// Kingpin: the allow_download* cvars are gone, everything is checked
	if (precache_check == CS_MODELS) { // confirm map
		precache_check = CS_MODELS+2; // 0 isn't used
		if (!CL_CheckOrDownloadFile(cl.configstrings[CS_MODELS+1]))
				return; // started a download
	}
	if (precache_check >= CS_MODELS && precache_check < CS_MODELS+MAX_MODELS) {
			while (precache_check < CS_MODELS+MAX_MODELS &&
				cl.configstrings[precache_check][0]) {
				if (cl.configstrings[precache_check][0] == '*' ||
					cl.configstrings[precache_check][0] == '#') {
					precache_check++;
					continue;
				}
				if (!CL_CheckOrDownloadFile(cl.configstrings[precache_check++]))
				return; // started a download
		}
		// then the skins every model names (Quake II 3.20 did the same in a second pass), and the sidecars beside it
		while (dl_skin_model < MAX_MODELS && cl.configstrings[CS_MODELS+dl_skin_model][0]) {
			if (!CL_CheckModelSkins (cl.configstrings[CS_MODELS+dl_skin_model], &dl_skin_index)
				|| !CL_CheckModelSidecars (cl.configstrings[CS_MODELS+dl_skin_model]))
				return; // started a download
			dl_skin_model++;
			dl_skin_index = 0;
		}
		precache_check = CS_SOUNDS;
	}
	if (precache_check >= CS_SOUNDS && precache_check < CS_SOUNDS+MAX_SOUNDS) {
		if (precache_check == CS_SOUNDS) {
			while (dl_fixed < dl_num_fixed)
				if (!CL_CheckOrDownloadFile ((char *)dl_fixed_files[dl_fixed++]))
					return; // started a download
			precache_check++;	// 0 isn't used
		}
		while (precache_check < CS_SOUNDS+MAX_SOUNDS &&
				cl.configstrings[precache_check][0]) {
			// sounds live under sound/ (the original asked for the bare name, which no server has, every time); "*" names are
			// per-gender player sounds (sound/actors/player/male/ and female/, as S_RegisterSexedSound looks them up), "#" names
			// are full paths (S_RegisterSound)
			char	*s = cl.configstrings[precache_check];
			char	*name;

			if (s[0] == '*') {
				name = va ("sound/actors/player/%s/%s", dl_gender ? "female" : "male", s + 1);
				if (++dl_gender == 2) {
					dl_gender = 0;
					precache_check++;
				}
			} else {
				precache_check++;
				if (!DL_SoundFile (s, fn, sizeof(fn)))
					continue;
				name = fn;
			}
			if (!CL_CheckOrDownloadFile(name))
				return; // started a download
		}
		precache_check = CS_IMAGES;
	}
	if (precache_check >= CS_IMAGES && precache_check < CS_IMAGES+MAX_IMAGES) {
		while (precache_check < CS_IMAGES+MAX_IMAGES &&
			cl.configstrings[precache_check][0]) {
			// an image name is a path from the game folder after a '/' ("/pics/...")
			char	*s = cl.configstrings[precache_check++];

			if (!CL_CheckOrDownloadFile(s[0] == '/' ? s + 1 : s))
				return; // started a download
		}
		precache_check = CS_PLAYERSKINS;
	}
	// skins are special, since a player has three things to download:
	// model, weapon model and skin
	// so precache_check is now *3
	// player files: a player has PLAYER_MULT things to download (the three .mdx parts, eight weapon .mdx and three skins)
	if (precache_check >= CS_PLAYERSKINS && precache_check < CS_PLAYERSKINS + MAX_CLIENTS * PLAYER_MULT) {
		while (precache_check < CS_PLAYERSKINS + MAX_CLIENTS * PLAYER_MULT) {
				int i;
				char model[MAX_QPATH], skin[MAX_QPATH] = "", *p;

				i = (precache_check - CS_PLAYERSKINS)/PLAYER_MULT;
				n = (precache_check - CS_PLAYERSKINS)%PLAYER_MULT;

				if (!cl.configstrings[CS_PLAYERSKINS+i][0]) {
					precache_check = CS_PLAYERSKINS + (i + 1) * PLAYER_MULT;
					continue;
				}

				if ((p = strchr(cl.configstrings[CS_PLAYERSKINS+i], '\\')) != NULL)
					p++;
				else
					p = cl.configstrings[CS_PLAYERSKINS+i];
				strcpy(model, p);
				p = strchr(model, '/');
				if (!p)
					p = strchr(model, '\\');
				if (p) {
					*p++ = 0;
					strcpy(skin, p);
				} else
					*skin = 0;
				if (strlen (skin) < 11)
					strcpy (skin, DEFAULT_PLAYER_SKINS);
			strcat (model, "/");

			switch (n) {
				case 0: // model
					Com_sprintf(fn, sizeof(fn), "players/%shead.mdx", model);
					// a model whose parts have to be downloaded is "new": its skinfolder.txt / extras.txt are asked for too
					dl_player_new = CL_DownloadNewModel (model, FS_LoadFile (fn, NULL) == -1
						|| FS_LoadFile (va ("players/%slegs.mdx", model), NULL) == -1 || FS_LoadFile (va ("players/%sbody.mdx", model), NULL) == -1);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 1;
						return; // started a download
					}
					/*FALL THROUGH*/

				case 1: // weapon model
					Com_sprintf(fn, sizeof(fn), "players/%slegs.mdx", model);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 2;
						return; // started a download
					}
					/*FALL THROUGH*/

				case 2: // weapon skin
					Com_sprintf(fn, sizeof(fn), "players/%sbody.mdx", model);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 3;
						return; // started a download
					}
					/*FALL THROUGH*/

				case 3: // skin
					Com_sprintf(fn, sizeof(fn), "players/%sw_bazooka.mdx", model);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 4;
						return; // started a download
					}
					/*FALL THROUGH*/

				case 4: // skin_i
					Com_sprintf(fn, sizeof(fn), "players/%sw_flamethrower.mdx", model);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 5;
						return; // started a download
					}
				/* fall through */
			case 5:
				Com_sprintf(fn, sizeof(fn), "players/%sw_grenade launcher.mdx", model);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 6;
					return; // started a download
				}
				/* fall through */
			case 6:
				Com_sprintf(fn, sizeof(fn), "players/%sw_heavy machinegun.mdx", model);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 7;
					return; // started a download
				}
				/* fall through */
			case 7:
				Com_sprintf(fn, sizeof(fn), "players/%sw_pipe.mdx", model);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 8;
					return; // started a download
				}
				/* fall through */
			case 8:
				Com_sprintf(fn, sizeof(fn), "players/%sw_pistol.mdx", model);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 9;
					return; // started a download
				}
				/* fall through */
			case 9:
				Com_sprintf(fn, sizeof(fn), "players/%sw_shotgun.mdx", model);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 10;
					return; // started a download
				}
				/* fall through */
			case 10:
				Com_sprintf(fn, sizeof(fn), "players/%sw_tommygun.mdx", model);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 11;
					return; // started a download
				}
				/* fall through */
			case 11:
				// a model the client did not have: its skinfolder.txt (where its skins are) and extras.txt (its accessories);
				// both are optional, so a server without them answers "not found" once
				if (dl_player_new) {
					Com_sprintf(fn, sizeof(fn), "players/%sskinfolder.txt", model);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 12;
						return; // started a download
					}
				}
				/* fall through */
			case 12:
				if (dl_player_new) {
					Com_sprintf(fn, sizeof(fn), "players/%sextras.txt", model);
					if (!CL_CheckOrDownloadFile(fn)) {
						precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 13;
						dl_extra = 0;
						return; // started a download
					}
				}
				dl_extra = 0;
				/* fall through */
			case 13:
				// the extras models the player's variant (the characters after the three skin numbers) selects, as CL_LoadClientModelParts
				if (strlen (skin) > 12) {
					char	names[512], *vp = skin + 12;

					if (CL_ReadExtras (va ("players/%s", model), names)) {
						while (dl_extra < 4 && vp[dl_extra]) {
							int		e = dl_extra++;

							if (vp[e] <= '0' || vp[e] > '8' || !names[(vp[e] - '1' + e * 8) * 16])
								continue;
							Com_sprintf(fn, sizeof(fn), "players/%s%s.mdx", model, &names[(vp[e] - '1' + e * 8) * 16]);
							if (!CL_CheckOrDownloadFile(fn)) {
								precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 13;
								return; // started a download
							}
						}
					}
				}
				/* fall through */
			case 14:
				CL_GetSkinFolders (va ("players/%s", model), parts);
				Com_sprintf(fn, sizeof(fn), "%shead_%c%c%c.tga", parts[1], skin[0], skin[1], skin[2]);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 15;
					return; // started a download
				}
				/* fall through */
			case 15:
				CL_GetSkinFolders (va ("players/%s", model), parts);
				Com_sprintf(fn, sizeof(fn), "%sbody_%c%c%c.tga", parts[0], skin[4], skin[5], skin[6]);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 16;
					return; // started a download
				}
				/* fall through */
			case 16:
				CL_GetSkinFolders (va ("players/%s", model), parts);
				Com_sprintf(fn, sizeof(fn), "%slegs_%c%c%c.tga", parts[2], skin[8], skin[9], skin[10]);
				if (!CL_CheckOrDownloadFile(fn)) {
					precache_check = CS_PLAYERSKINS + i * PLAYER_MULT + 17;
					return; // started a download
				}
				// move on to next model
				precache_check = CS_PLAYERSKINS + (i + 1) * PLAYER_MULT;
			}
		}
		// precache phase completed
		precache_check = ENV_CNT;
	}

	if (precache_check == ENV_CNT) {
		precache_check = ENV_CNT + 1;
		precache_tex = 0;

		if (!CL_LoadLevel (&map_checksum))
			CL_MapMismatch (map_checksum);
	}

	if (precache_check == ENV_CNT+1) {
		// the sky (CS_SKY): its six sides and the window reflection map (gl_warp.c R_SetSky); Kingpin had no sky step
		while (dl_sky < 7 && cl.configstrings[CS_SKY][0]) {
			if (DL_SkyFile (cl.configstrings[CS_SKY], dl_sky++, fn, sizeof(fn)) && !CL_CheckOrDownloadFile(fn))
				return; // started a download
		}
		precache_check = TEXTURE_CNT;
	}

	if (precache_check == TEXTURE_CNT) {
			// pick up the textures of the map
			while (precache_tex < CM_NumTextures ()) {
				if (DL_TextureFile (CM_TextureName (precache_tex++), fn, sizeof(fn)) && !CL_CheckOrDownloadFile(fn))
					return; // started a download
			}
		precache_check = ENV_CNT+999;
	}

//ZOID
	CL_RegisterSounds ();
	CL_PrepRefresh ();

	cl_redownload = 0;			// the refresh of `redownload` is done
	cl_redl_map[0] = 0;
	MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
	MSG_WriteString (&cls.netchan.message, va("begin %i\n", precache_spawncount) );
}

/*
=================
CL_Redownload_f

Behaviour from the community patch's readme ( "PAK update downloading", "Map redownloading"). After being kicked for an old
PAK or a different map version: moves the stale file to a backup (".bak", never deleted, always printed on the console) and reconnects to the
same server, which downloads it again. "redownload" alone refreshes the map that failed the version check (cl_redl_map) and every PAK the
server offers; "redownload <file>" also refreshes that file (a path below the game directory, such as maps/foo.bsp).
The server's own wording of the kick is not known without a wire capture, so this does not read it.
A KPNP connection takes the same steps: with no file of that name left, the level's list has it fetched.
=================
*/
static int CL_RedlExists (void *ctx, const char *name)
{
	FILE	*f = FS_fopen (name, "rb");

	if (!f)
		return 0;
	fclose (f);
	return 1;
}

static int CL_RedlMove (const char *relname)
{
	char	path[MAX_OSPATH], bak[MAX_OSPATH + 8];
	int		dirs, found = 0, moved = 0;

	for (dirs = 0; dirs < 2; dirs++)
	{
		Com_sprintf (path, sizeof(path), "%s/%s", dirs ? FS_BaseGamedir () : FS_Gamedir (), relname);
		if (!CL_RedlExists (NULL, path))
			continue;
		found = 1;
		if (!DLS_BackupName (bak, sizeof(bak), path, CL_RedlExists, NULL))
		{
			Com_Printf ("redownload: no free backup name for %s\n", path);
			continue;
		}
		if (FS_rename (path, bak))
			Com_Printf ("redownload: cannot move %s (in use?)\n", path);
		else
		{
			Com_Printf ("redownload: %s kept as %s\n", path, bak);
			moved = 1;
		}
	}
	if (moved)
	{
		CL_SourcesChange ();
		FS_SourcesChanged ();
	}
	if (!found)
	{
		fsfrom_t	from;

		if (FS_LoadFileFrom ((char *)relname, NULL, &from) == -1)
			Com_Printf ("redownload: %s is not on disk\n", relname);
		else if (from.kind == FS_HIT_MODULE)
			Com_Printf ("redownload: %s is supplied by a module; it cannot be replaced by a download\n", relname);
		else
			Com_Printf ("redownload: %s is inside a .pak file; it cannot be replaced by a download\n", relname);
	}
	return found;
}

void CL_Redownload_f (void)
{
	if (!cls.servername[0])
	{
		Com_Printf ("redownload: no server to reconnect to; connect to one first\n");
		return;
	}
	if (Cmd_Argc () > 2)
	{
		Com_Printf ("usage: redownload [file]\n");
		return;
	}
	if (Cmd_Argc () == 2)
	{
		if (strstr (Cmd_Argv (1), "..") || Cmd_Argv (1)[0] == '/' || Cmd_Argv (1)[0] == '\\' || strchr (Cmd_Argv (1), ':'))
		{
			Com_Printf ("redownload: not a path below the game directory: %s\n", Cmd_Argv (1));
			return;
		}
		CL_RedlMove (Cmd_Argv (1));
	}
	else if (cl_redl_map[0])
		CL_RedlMove (cl_redl_map);
	else if (!CL_KpnpActive ())
		Com_Printf ("redownload: no map version error was seen; the PAK files the server offers are refreshed\n");
	cl_redl_map[0] = 0;

	cl_redownload = 1;
	cl_redl_reconnecting = 1;
	CL_Reconnect_f ();
	cl_redl_reconnecting = 0;
}

/*
=================
CL_Precache_f

The server will send this command right
before allowing the client into the server
=================
*/
void CL_Precache_f (void)
{
	if (CL_KpnpSkipsSignon ())
		return;

	//Yet another hack to let old demos work
	//the old precache sequence
	if (Cmd_Argc() < 2) {
		unsigned	map_checksum;		// for detecting cheater maps

		CM_LoadMap (cl.configstrings[CS_MODELS+1], true, &map_checksum);
		// the demo path's collision map (a demo's server loads none), for the trace
		KPLOG (LA_MAP, LL_DEBUG, "map.clientcm", "map=%s brush_models=%d checksum=%u", KPLog_Q (cl.configstrings[CS_MODELS+1]),
			CM_NumInlineModels (), map_checksum);
		CL_RegisterSounds ();
		CL_PrepRefresh ();
		return;
	}

	{
		// PAK files first: the .pak names among all configstrings (models, sounds, images ... any slot; how a server announces them is not known
		// from the 1999 protocol, so every slot is looked at)
		dl_num_paks = DLS_CollectPaks (cl.configstrings, MAX_CONFIGSTRINGS, dl_paks, 16);
		dl_pak_next = 0;
	}
	precache_check = CS_MODELS;
	precache_spawncount = atoi(Cmd_Argv(1));
	dl_skin_model = 1;		// (0 isn't used)
	dl_skin_index = 0;
	dl_side = 0;
	dl_sky = 0;
	dl_gender = 0;
	dl_fixed = 0;

	CL_RequestNextDownload();
}

void CL_ReadParentalLock (void)	/* the installer's parental lock and its password, from the platform layer (called by CL_InitLocal) */
{
	if (Sys_ParentalLock (parental_buf, sizeof(parental_buf)))
		Cvar_ForceSet ("cl_parental_lock", "1");
}

void CL_CheckSystem (void)
{
	char			mem[256];
	int				megs;
	cvar_t			*cfgver;

	Com_Printf ("\n------- Checking System ------------\n");
	megs = (int)ceil (Sys_PhysicalMemory () * (1.0 / 1048576.0));
	Com_sprintf (mem, sizeof(mem), "%i", megs);
	cl_physical_memory = Cvar_Get ("cl_physical_memory", "0", CVAR_NOSET);
	Cvar_ForceSet ("cl_physical_memory", mem);
	if (cl_physical_memory->value < 128)
	{
		Cvar_Get ("gl_maxtexsize", "128", 0);
		Cvar_ForceSet ("gl_maxtexsize", "128");
	}
	else
		Cvar_Get ("gl_maxtexsize", "4096", 0);	// 4096 as the community patch (the original: 256)

	// a config.cfg written by the original game or an older build archives gl_maxtexsize 128 or 256, the old defaults, which would
	// keep the 256 cap. Ignored once, with a message; cfg_version (archived) records that the config has been through this
	cfgver = Cvar_Get ("cfg_version", "0", CVAR_ARCHIVE);
	if (cfgver->value < 1)
	{
		cvar_t	*mts = Cvar_Get ("gl_maxtexsize", "4096", 0);

		if (cl_physical_memory->value >= 128 && (mts->value == 128 || mts->value == 256))
		{
			Com_Printf ("gl_maxtexsize %s from config.cfg ignored once: the default is now 4096. Set it again to keep a limit.\n", mts->string);
			Cvar_Set ("gl_maxtexsize", "4096");
		}
		Cvar_Set ("cfg_version", "1");
	}
	Com_DPrintf ("%smb Physical Memory detected.\n", mem);
	Com_Printf ("------------------------------------\n\n ");
}

/* the "time" command: prints the local time */
void CL_PrintTime (void)
{
	char	timebuf[128];
	time_t	now;

	time (&now);
	strftime (timebuf, sizeof(timebuf), "%H:%M:%S", localtime (&now));
	Com_Printf ("The current time is: %s\n", timebuf);
}


/*
=================
CL_InitLocal
=================
*/
void CL_InitLocal (void)
{
	cls.state = ca_disconnected;
	cls.realtime = Sys_Milliseconds ();
	CL_AnimInit ();
	CL_CasingsInit ();

	CL_InitInput ();

	adr0 = Cvar_Get( "adr0", "", CVAR_ARCHIVE );
	adr1 = Cvar_Get( "adr1", "", CVAR_ARCHIVE );
	adr2 = Cvar_Get( "adr2", "", CVAR_ARCHIVE );
	adr3 = Cvar_Get( "adr3", "", CVAR_ARCHIVE );
	adr4 = Cvar_Get( "adr4", "", CVAR_ARCHIVE );
	adr5 = Cvar_Get( "adr5", "", CVAR_ARCHIVE );
	adr6 = Cvar_Get( "adr6", "", CVAR_ARCHIVE );
	adr7 = Cvar_Get( "adr7", "", CVAR_ARCHIVE );
	adr8 = Cvar_Get( "adr8", "", CVAR_ARCHIVE );

//
// register our variables
//
	cl_stereo_separation = Cvar_Get( "cl_stereo_separation", "0.4", CVAR_ARCHIVE );
	cl_stereo = Cvar_Get( "cl_stereo", "0", 0 );

	cl_add_blend = Cvar_Get ("cl_blend", "1", 0);
	cl_add_lights = Cvar_Get ("cl_lights", "1", 0);
	cl_add_particles = Cvar_Get ("cl_particles", "1", 0);
	cl_add_entities = Cvar_Get ("cl_entities", "1", 0);
	cl_gun = Cvar_Get ("cl_gun", "1", 0);
	cl_gunalpha = Cvar_Get ("cl_gunalpha", "1", 0);		// community patch: the view weapon's opacity, 0 = not drawn
	cl_footsteps = Cvar_Get ("cl_footsteps", "1", 0);
	cl_noskins = Cvar_Get ("cl_noskins", "0", 0);
	cl_autoskins = Cvar_Get ("cl_autoskins", "0", 0);
	cl_predict = Cvar_Get ("cl_predict", "1", 0);
//	cl_minfps = Cvar_Get ("cl_minfps", "5", 0);
	cl_maxfps = Cvar_Get ("cl_maxfps", "90", 0);
	max_download_rate = Cvar_Get ("max_download_rate", "0", CVAR_ARCHIVE);		// bytes per second for downloads, 0 = unlimited (patch readme: "Faster downloading")
	download_pps = Cvar_Get ("download_pps", "60", CVAR_ARCHIVE);		// fast-downloads: packets per second the client sends while downloading (kpded2's sv_maxpps kicks above its limit)
	net_compress = Cvar_Get ("net_compress", "1", 0);		// fast-downloads (community patch name and default): 0 = do not announce "cmp=1" to kpded2 servers
	cl_updaterate = Cvar_Get ("cl_updaterate", "0", CVAR_ARCHIVE);	// kpded2: snapshots a second to ask a server above 10 for; 0 = its rate
	Cvar_Get ("nocurse", "0", CVAR_ARCHIVE);	// kpded2 reads it (with the parental lock): 1 = no cursing sounds from mods that have them
	CL_ResetServerRate ();
	CL_KpnpInit ();
	cl_movecode = Cvar_Get ("cl_movecode", "1", CVAR_ARCHIVE);	// 0: a KPNP connection does not offer the movement modules' extension: no server's module is fetched or run, and a server that runs one refuses the connection
	cl_master = Cvar_Get ("cl_master", "master.kingpin.info", CVAR_ARCHIVE);		// the master server for the Join Server list ("host[:port]", default port 28900); empty = none
	cl_async = Cvar_Get ("cl_async", "1", 0);		// 0 = one command per frame, as the original game
	// 1: with cl_async the view and the other players move in every frame drawn (a clock finer than a millisecond, the
	// movement predicted between commands, a clock that follows the snapshots without jumps). 0: the view moves only
	// when a command is sent, as before; for comparison and troubleshooting. Not saved, so a 0 cannot be left behind
	cl_async_smooth = Cvar_Get ("cl_async_smooth", "1", 0);
	r_maxfps = Cvar_Get ("r_maxfps", "120", CVAR_ARCHIVE);		// frame rate limit with cl_async 1; 0 = none (vertical sync still applies). 120 as the community patch (retail.cfg: 0)

	cl_upspeed = Cvar_Get ("cl_upspeed", "200", 0);
	cl_forwardspeed = Cvar_Get ("cl_forwardspeed", "160", 0);
	cl_sidespeed = Cvar_Get ("cl_sidespeed", "160", 0);
	cl_yawspeed = Cvar_Get ("cl_yawspeed", "140", 0);
	cl_pitchspeed = Cvar_Get ("cl_pitchspeed", "150", 0);
	cl_anglespeedkey = Cvar_Get ("cl_anglespeedkey", "1.5", 0);

	cl_run = Cvar_Get ("cl_run", "0", CVAR_ARCHIVE);
	freelook = Cvar_Get( "freelook", "0", CVAR_ARCHIVE );
	hudtalk = Cvar_Get( "hudtalk", "1", CVAR_ARCHIVE );
	hudguys = Cvar_Get( "hudguys", "1", CVAR_ARCHIVE );
	props = Cvar_Get( "props", "1", CVAR_ARCHIVE );
	lookspring = Cvar_Get ("lookspring", "0", CVAR_ARCHIVE);
	lookstrafe = Cvar_Get ("lookstrafe", "0", CVAR_ARCHIVE);
	sensitivity = Cvar_Get ("sensitivity", "3", CVAR_ARCHIVE);

	m_pitch = Cvar_Get ("m_pitch", "0.022", CVAR_ARCHIVE);
	m_yaw = Cvar_Get ("m_yaw", "0.022", 0);
	m_forward = Cvar_Get ("m_forward", "1", 0);
	m_side = Cvar_Get ("m_side", "1", 0);

	cl_shownet = Cvar_Get ("cl_shownet", "0", 0);
	cl_showmiss = Cvar_Get ("cl_showmiss", "0", 0);
	cl_showclamp = Cvar_Get ("showclamp", "0", 0);
	cl_timeout = Cvar_Get ("cl_timeout", "120", 0);
	cl_paused = Cvar_Get ("paused", "0", 0);
	cl_timedemo = Cvar_Get ("timedemo", "0", 0);

	rcon_client_password = Cvar_Get ("rcon_password", "", 0);
	rcon_address = Cvar_Get ("rcon_address", "", 0);

	cl_lightlevel = Cvar_Get ("r_lightlevel", "0", 0);

	// Kingpin: third person camera, light flares, blood, captions, parental lock
	cam_zofs = Cvar_Get ("cam_zofs", "30", 0);
	cam_speed = Cvar_Get ("cam_speed", "4", 0);
	cam_dist = Cvar_Get ("cam_dist", "45", 0);
	r_sfx_pause = Cvar_Get ("r_sfx_pause", "0", 0);
	r_lightflares = Cvar_Get ("r_lightflares", "1", CVAR_ARCHIVE);
	cl_fireworks = Cvar_Get ("cl_fireworks", "1", CVAR_ARCHIVE);
	cl_bloodtime = Cvar_Get ("cl_bloodtime", "1", CVAR_ARCHIVE);
	cl_captions = Cvar_Get ("cl_captions", "0", CVAR_ARCHIVE);
	directional_lighting = Cvar_Get ("r_directional_lighting", "2", CVAR_ARCHIVE);	/* 2 as the community patch: with an ambient floor (the original game: 1; see retail.cfg) */

	cl_parental_lock = Cvar_Get ("cl_parental_lock", "0", CVAR_NOSET);
	CL_ReadParentalLock ();
	cl_parental_password = Cvar_Get ("parental_password", "", 0);
	cl_parental_password->modified = (strlen (cl_parental_password->string) > 0);
	cl_parental_override = Cvar_Get ("cl_parental_override", "0", CVAR_NOSET);
	cl_oldchat = Cvar_Get ("cl_oldchat", "0", CVAR_ARCHIVE);

	//
	// userinfo
	//
	info_password = Cvar_Get ("password", "", CVAR_USERINFO);
	name = Cvar_Get ("name", "unnamed", CVAR_USERINFO | CVAR_ARCHIVE);
	skin = Cvar_Get ("skin", "male_thug/001 001 001", CVAR_USERINFO | CVAR_ARCHIVE);
	extras = Cvar_Get ("extras", "0", CVAR_USERINFO | CVAR_ARCHIVE);
	rate = Cvar_Get ("rate", CL_RATE_DEFAULT, CVAR_USERINFO);
	msg = Cvar_Get ("msg", "0", CVAR_USERINFO);
	hand = Cvar_Get ("hand", "0", CVAR_USERINFO | CVAR_ARCHIVE);
	fov = Cvar_Get ("fov", "90", CVAR_USERINFO | CVAR_ARCHIVE);	// the 4:3 angle; Hor+ makes it 106 x 74 at 16:9. The game DLL sees it
	Cvar_Get ("ver", va("%i", Com_VersionNumber ()), CVAR_USERINFO);	// the client's version for servers and game DLLs

	cl_vwep = Cvar_Get ("cl_vwep", "1", 0);


	//
	// register our commands
	//
	Cmd_AddCommand ("cmd", CL_ForwardToServer_f);
	Cmd_AddCommand ("pause", CL_Pause_f);
	Cmd_AddCommand ("pingservers", CL_PingServers_f);
	Cmd_AddCommand ("skins", CL_Skins_f);

	Cmd_AddCommand ("userinfo", CL_Userinfo_f);
	Cmd_AddCommand ("snd_restart", CL_Snd_Restart_f);

	Cmd_AddCommand ("changing", CL_Changing_f);
	Cmd_AddCommand ("disconnect", CL_Disconnect_f);
	Cmd_AddCommand ("record", CL_Record_f);
	Cmd_AddCommand ("stop", CL_Stop_f);

	Cmd_AddCommand ("quit", CL_Quit_f);

	Cmd_AddCommand ("connect", CL_Connect_f);
	Cmd_AddCommand ("reconnect", CL_Reconnect_f);

	Cmd_AddCommand ("rcon", CL_Rcon_f);

// 	Cmd_AddCommand ("packet", CL_Packet_f); // this is dangerous to leave in

	Cmd_AddCommand ("setenv", CL_Setenv_f );

	Cmd_AddCommand ("precache", CL_Precache_f);

	Cmd_AddCommand ("download", CL_Download_f);
	Cmd_AddCommand ("redownload", CL_Redownload_f);

	Cmd_AddCommand ("mark", CL_Mark_f);

	//
	// forward to server commands
	//
	// the only thing this does is allow command completion
	// to work -- all unknown commands are automatically
	// forwarded to the server
	Cmd_AddCommand ("time", CL_PrintTime);

	//
	// forward to server commands
	//
	// the only thing this does is allow command completion
	// to work -- all unknown commands are automatically
	// forwarded to the server
	Cmd_AddCommand ("wave", NULL);
	Cmd_AddCommand ("inven", NULL);
	Cmd_AddCommand ("kill", NULL);
	Cmd_AddCommand ("use", NULL);
	Cmd_AddCommand ("drop", NULL);
	Cmd_AddCommand ("say", NULL);
	Cmd_AddCommand ("say_team", NULL);
	Cmd_AddCommand ("info", NULL);
	Cmd_AddCommand ("prog", NULL);
	Cmd_AddCommand ("give", NULL);
	Cmd_AddCommand ("immortal", NULL);
	Cmd_AddCommand ("notarget", NULL);
	Cmd_AddCommand ("noclip", NULL);
	Cmd_AddCommand ("invuse", NULL);
	Cmd_AddCommand ("invprev", NULL);
	Cmd_AddCommand ("invnext", NULL);
	Cmd_AddCommand ("invdrop", NULL);
	Cmd_AddCommand ("weapnext", NULL);
	Cmd_AddCommand ("weapprev", NULL);
	Cmd_AddCommand ("hud", NULL);
	Cmd_AddCommand ("+activate", NULL);
	Cmd_AddCommand ("-activate", NULL);
	Cmd_AddCommand ("extracrispy", NULL);

	PlayerConfig_ClearSkinSelection ();
}



/*
===============
CL_WriteConfiguration

Writes key bindings and archived cvars to config.cfg: only the one the game started with (main's, or a mod's that
exists), and only until the game directory changes
===============
*/
void CL_WriteConfiguration (void)
{
	FILE	*f;
	char	path[MAX_OSPATH + 16];

	if (cls.state == ca_uninitialized)
		return;

	Con_SaveHistory ();

	if (fs_gamedir_changed)
		return;
	Com_sprintf (path, sizeof(path),"%s/config.cfg",FS_Gamedir());
	if (Cvar_VariableString ("gamedir")[0])
	{
		f = FS_fopen (path, "r");
		if (!f)
			return;
		fclose (f);
	}
	f = FS_fopen (path, "w");
	if (!f)
	{
		Com_Printf ("Couldn't write config.cfg.\n");
		return;
	}

	fprintf (f, "// generated by kingpin, do not modify\n");
	Key_WriteBindings (f);
	fclose (f);

	Cvar_WriteVariables (path);
}

/*
===============
CL_SourcesChange

Before the asset sources change: the sounds stop and are freed, so that they load again from the new sources (every
sound keeps its handle)
===============
*/
void CL_SourcesChange (void)
{
	S_StopAllSounds ();
	S_FreeSounds ();
}

/*
===============
CL_SourcesProblem

Why a reassembly of the asset sources is refused now, for the client's part of it: the returned text names the state;
NULL when the client has no objection (a dedicated server has none)
===============
*/
const char *CL_SourcesProblem (void)
{
	if (SCR_Drawing ())
		return "while a frame is being drawn";
	if (cl.map_registering)
		return "during a map registration";
	if (cls.state == ca_uninitialized && re.BeginRegistration)
		return "while the client is starting";
	return NULL;
}

/*
===============
CL_GamedirChange

Before the game directory changes: the binds go back to those of main's config.cfg (after the commands already in
the buffer), and the sounds stop and are freed so that they load again from the new game directory
===============
*/
void CL_GamedirChange (void)
{
	if (cls.state == ca_uninitialized)
		return;

	if (Key_QueueBindings (va ("%s/config.cfg", FS_BaseGamedir ())))
		Com_Printf ("Reloaded binds\n");
	CL_SourcesChange ();
}

/*
===============
CL_SourcesChanged

After the asset sources have changed: the images are freed (the fonts stay), so that they load again from the new
sources; a map in play is registered again before it is next drawn
===============
*/
void CL_SourcesChanged (void)
{
	if (cls.state == ca_uninitialized)
		return;

	if (re.FreeImages)
		re.FreeImages ();
	cl.refresh_prepped = false;
	cl.map_check = true;
}

/*
===============
CL_ReloadSounds

After a reassembly of the asset sources: with a map in play every named sound loads again at once, on this thread; a sound
that is not in play loads when it is first started. The number of sounds loaded (0 with no sound started); -1 with no map in play
===============
*/
int CL_ReloadSounds (void)
{
	if (cls.state != ca_active)
		return -1;
	return S_LoadAllSounds ();
}


/*
==================
CL_FixCvarCheats

==================
*/

typedef struct
{
	char	*name;
	char	*value;
	cvar_t	*var;
} cheatvar_t;

cheatvar_t	cheatvars[] = {
	{"timescale", "1"},
	{"timedemo", "0"},
	{"r_drawworld", "1"},
	{"cl_testlights", "0"},
	{"r_fullbright", "0"},
	{"r_drawflat", "0"},
	{"paused", "0"},
	{"fixedtime", "0"},
	{"gl_lightmap", "0"},
	{"gl_modulate", "1"},
	{"gl_saturatelighting", "0"},
	{NULL, NULL}
};

int		numcheatvars;

void CL_FixCvarCheats (void)
{
	int			i;
	cheatvar_t	*var;
	cl_kpnpplay_t	play;

	if ( !strcmp(cl.configstrings[CS_MAXCLIENTS], "1")
		|| !cl.configstrings[CS_MAXCLIENTS][0] )
		return;		// single player can cheat
	CL_KpnpPlayState (&play);
	if (play.playing)
		return;		// a KPNP demo's play is alone, whatever server it was recorded on

	// find all the cvars if we haven't done it yet
	if (!numcheatvars)
	{
		while (cheatvars[numcheatvars].name)
		{
			cheatvars[numcheatvars].var = Cvar_Get (cheatvars[numcheatvars].name,
					cheatvars[numcheatvars].value, 0);
			numcheatvars++;
		}
	}

	// make sure they are all set to the proper values
	for (i=0, var = cheatvars ; i<numcheatvars ; i++, var++)
	{
		if ( strcmp (var->var->string, var->value) )
		{
			Cvar_Set (var->name, var->value);
		}
	}
}

//============================================================================

/*
==================
CL_SendCommand

==================
*/
void CL_SendCommand (void)
{
	// get new key events
	Sys_SendKeyEvents ();

	// allow mice or other external controllers to add commands
	IN_Commands ();

	// process console commands
	Cbuf_Execute ();

	// queue one console line held while the level loaded
	Key_QueueHeldLine ();

	// fix any cheating cvars
	CL_FixCvarCheats ();

	// send intentions now
	CL_SendCmd ();

	// resend a connection request if necessary
	CL_CheckForResend ();
}




//============================================================================



int		CL_UpdateReverb_count = 0;

// s_reverb 1: traces up from the view origin; a high open ceiling turns on the reverb (s_reverb_test) and sets its delay / count / volume.
// Any other s_reverb leaves the echoes off; 2 and up measure the room for the reverb of snd_reverb.c
void CL_UpdateReverb (void)
{
	vec3_t	end;
	trace_t	tr;
	float	h;
	double	f;
	static vec3_t	last_loc;

	S_ReverbListener (s_reverb->value >= 2 && cls.state == ca_active, cl.refdef.vieworg, cl.frame.playerstate.rdflags & RDF_UNDERWATER);
	if (s_reverb->value != 1)
	{
		s_reverb_test->value = 0;
		return;
	}

	if (s_khz->value != 22)
	{
		s_reverb_test->value = 0;
		return;
	}

	if (VectorDistance (cl.refdef.vieworg, last_loc) > 8)
	{
		VectorCopy (cl.refdef.vieworg, last_loc);
		VectorCopy (cl.refdef.vieworg, end);
		end[2] += 2048;
		tr = CL_PMTrace (cl.refdef.vieworg, vec3_origin, vec3_origin, end);
		if (tr.fraction >= 1 || (h = tr.endpos[2] - cl.refdef.vieworg[2]) <= 64 || (tr.surface->flags & SURF_SKY))
		{
			CL_UpdateReverb_count -= 2;
			if (CL_UpdateReverb_count <= 0)
			{
				if (s_reverb_test->value != 0)
					s_reverb_test->value = 0;
				CL_UpdateReverb_count = 0;
			}
		}
		else
		{
			if (s_reverb_test->value == 0 && ++CL_UpdateReverb_count >= 10)
				s_reverb_test->value = 1;
			if (s_reverb_test->value != 0)
			{
				if (h < 256)
					s_reverb_delay->value = 1000;
				else if (h > 512)
					s_reverb_delay->value = 1500;
				else
				{
					f = (h - 256.0) * 0.00390625;
					s_reverb_delay->value = f * 500.0 + 1000.0;
				}
				if (h < 512)
				{
					f = (h - 64) * 0.002232142857142857;
					s_reverb_count->value = 4.0 - ceil (f * 3.0);
					s_reverb_volscale->value = 0.55 - f * 0.3;
					return;
				}
				if (h > 800)
				{
					s_reverb_count->value = 1;
					s_reverb_volscale->value = 0.7;
					s_reverb_delay->value = 2000;
					return;
				}
				s_reverb_count->value = 1;
				s_reverb_volscale->value = 0.25;
			}
		}
	}
}


/*
==================
CL_Frame

==================
*/
float	cl_time_frac;		// milliseconds to add to cl.time for the exact time of this frame (see CL_Frame); 0 = cl.time is all there is
float	cl_move_frac;		// the same for the predicted movement: not reset when cl.time is clamped to a snapshot (the commands' time runs on)

// The client's clock against the snapshots (cl_async live play). The snapshots are 100 ms apart, and the entities are drawn
// between the last two: cl.time has to run from servertime - 100 to servertime while the next one is on its way. Quake II
// held it there by force: stopped at servertime until the next snapshot came, and put forward to servertime - 100 when that
// one came early. On a connection with jitter one or the other happened at about every snapshot, and everything on screen
// that is not the player's own view stood still or skipped that long, ten times a second.
// Here the clock runs on, and its distance to the snapshots is taken out slowly instead: each snapshot is measured as it
// comes in (how far the clock is from the start of its interval; zero is the aim, the middle of the jitter), and the frames
// after it run the clock faster or slower by a part of that, never more than CL_CLOCK_RATE of a frame's time. What is left
// outside the two snapshots (a few milliseconds of jitter) is drawn by carrying the movement on in a straight line, up to
// CL_CLOCK_EXTRAP ms (cl_ents.c). The clock is only set, as before, when it is far off: over CL_CLOCK_HARD ms, or over
// CL_CLOCK_SOFT ms the same way in two snapshots running (the server's time has really moved, as after a stall).
// cl.time stays the one client clock, in whole milliseconds: the whole milliseconds of the correction go into it.
#define CL_CLOCK_TAU	300.0f		// ms in which about two thirds of a measured distance are taken out
#define CL_CLOCK_RATE	0.08f		// the most the clock is made faster or slower
#define CL_CLOCK_SOFT	50.0f
#define CL_CLOCK_HARD	200.0f

int		cl_clock_smooth;	// this frame the clock is run this way (no clamps to the snapshot)
int		cl_clock_new;		// cl_ents.c: a snapshot came in this frame
float	cl_clock_err;		// ms the clock is ahead of the newest snapshot's interval start, less what has been taken out since

/*
 * wip-lag frame trace (cl_lagtrace N): one record per main-loop iteration with the time spent in each part of the frame, plus
 * sound load events. Written to <gamedir>/kplag_eng.csv / kplag_eng_events.csv when N frames are recorded, when the demo
 * (or map) stops being active, on cl_lagdump and at quit. Off by default; reads the performance counter only.
 */
#define LAG_MAX_EVENTS	20000
#define LAG_MAX_FRAMES	1000000
typedef struct
{
	double	t0, t_sv, t_cl0, t_net, t_scr0, t_scr1, t_snd1, t1;
	float	game;
	int		msec, ran, state, framecount, cltime, sndloads, ents;
	float	sndload_ms, msg_ms, late_ms;
	int		waited;
	int		sent, pend_ms, cmd_msec, clamp;		// the command: 0 none, 1 sent, 2 sent early (instant shot); time since the last one; its msec; cl.time clamped to the snapshot (-1 low, 1 high)
	float	time_frac, lerp;
	float	yaw, pitch, org[3];					// the view angles drawn and the predicted origin
	float	slew, clock_err;					// the clock: ms added to it this frame to follow the snapshots; ms it was ahead of the snapshot that came in this frame
	int		snapshot, resync;					// a snapshot came in; the clock was set to it
	double	t_swap0, t_present;					// before and after the renderer's end of frame (the buffer swap); 0 = none this frame
	double	t_top, t_pump0, t_pump1, t_wait;	// the main loop before this frame: its top, the message pump's start and end, the end of the wait for the frame's time
	float	pump2_ms;							// the message pumps inside the frame
	int		msgs, move_msgs, key_msgs;	// window events since the frame before: dispatched by the pumps, mouse motion, key and text
} lagfrec_t;
typedef struct { double t; int frame; float ms; char kind[8]; char name[64]; } lagfev_t;

cvar_t			*cl_lagtrace;
int				cl_lag_on;
int				cl_lag_clamp;		// cl_ents.c: cl.time was clamped to the snapshot this frame (-1 low, 1 high)
double			cl_lag_game_ms;
static int		lag_max, lag_n, lag_nev, lag_active_frames, lag_inactive_run;
static lagfrec_t	*lag_rec, lag_cur;
static lagfev_t	*lag_ev;
static int		lag_sndloads;
static float	lag_sndload_ms;
static double	lag_pump2_us;		// perf_pump2_us at the frame's start
static unsigned	lag_msgs[3];		// the message totals at the end of the frame before

double CL_LagMs (void)
{
	return Sys_MicroSeconds () * 0.001;
}

#define LAG_T(x)	do { if (cl_lag_on) lag_cur.x = CL_LagMs (); } while (0)

// around the renderer's end of frame, where the buffers are swapped (SCR_UpdateScreen): t0 before the call, now it is over
void CL_LagPresent (double t0)
{
	double	t1 = CL_LagMs ();

	if (cl_lag_on)
	{
		lag_cur.t_swap0 = t0;
		lag_cur.t_present = t1;
	}
	Perf_Present (t1);
}

void CL_LagEvent (const char *kind, const char *name, double ms)
{
	lagfev_t	*ev;

	if (!cl_lag_on)
		return;
	if (!strcmp (kind, "sound"))
	{
		lag_sndloads++;
		lag_sndload_ms += (float)ms;
	}
	if (lag_nev >= LAG_MAX_EVENTS)
		return;
	ev = &lag_ev[lag_nev++];
	ev->t = CL_LagMs ();
	ev->frame = lag_n;
	ev->ms = (float)ms;
	strncpy (ev->kind, kind, sizeof (ev->kind) - 1);
	ev->kind[sizeof (ev->kind) - 1] = 0;
	strncpy (ev->name, name, sizeof (ev->name) - 1);
	ev->name[sizeof (ev->name) - 1] = 0;
}

void CL_LagDump (const char *why)
{
	char	path[MAX_OSPATH];
	FILE	*f;
	int		k;
	double	last_present = 0;

	if (!lag_rec || lag_n < 1)
	{
		cl_lag_on = 0;
		return;
	}
	cl_lag_on = 0;
	Com_sprintf (path, sizeof (path), "%s/kplag_eng.csv", FS_Gamedir ());
	f = FS_fopen (path, "w");
	if (f)
	{
		fprintf (f, "frame,t0_ms,t1_ms,period_ms,work_ms,msec,ran,state,framecount,cl_time,sv_ms,game_ms,net_ms,prep_ms,scr_ms,snd_ms,tail_ms,ents,snd_loads,snd_load_ms,msg_ms,late_ms,waited,sent,pend_ms,cmd_msec,time_frac,lerp,clamp,yaw,pitch,dyaw,org_x,org_y,org_z,dorg,slew_ms,snapshot,clock_err_ms,resync,swap_ms,t_present_ms,present_period_ms,post_ms,pump_ms,wait_ms,pre_ms,pump2_ms,msgs,move_msgs,key_msgs\n");
		for (k = 0; k < lag_n; k++)
		{
			lagfrec_t	*r = &lag_rec[k];

			if (r->ran)
				fprintf (f, "%i,%.4f,%.4f,%.4f,%.4f,%i,1,%i,%i,%i,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%i,%i,%.4f,%.4f,%.4f,%i", k, r->t0, r->t1,
					k ? r->t0 - lag_rec[k-1].t0 : 0.0, r->t1 - r->t0, r->msec, r->state, r->framecount, r->cltime,
					r->t_sv - r->t0, r->game, r->t_net - r->t_cl0, r->t_scr0 - r->t_net, r->t_scr1 - r->t_scr0, r->t_snd1 - r->t_scr1,
					r->t1 - r->t_snd1, r->ents, r->sndloads, r->sndload_ms, r->msg_ms, r->late_ms, r->waited);
			else
				fprintf (f, "%i,%.4f,%.4f,%.4f,%.4f,%i,0,%i,%i,%i,%.4f,%.4f,0,0,0,0,0,%i,%i,%.4f,%.4f,%.4f,%i", k, r->t0, r->t1,
					k ? r->t0 - lag_rec[k-1].t0 : 0.0, r->t1 - r->t0, r->msec, r->state, r->framecount, r->cltime,
					r->t_sv - r->t0, r->game, r->ents, r->sndloads, r->sndload_ms, r->msg_ms, r->late_ms, r->waited);
			{
				// the command and the view of this frame; dyaw and dorg are the change from the frame before
				float	dyaw = 0, dorg = 0;

				if (k)
				{
					vec3_t	d;

					dyaw = r->yaw - lag_rec[k-1].yaw;
					if (dyaw > 180)
						dyaw -= 360;
					else if (dyaw < -180)
						dyaw += 360;
					VectorSubtract (r->org, lag_rec[k-1].org, d);
					dorg = VectorLength (d);
				}
				fprintf (f, ",%i,%i,%i,%.4f,%.4f,%i,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.4f", r->sent, r->pend_ms, r->cmd_msec, r->time_frac, r->lerp,
					r->clamp, r->yaw, r->pitch, dyaw, r->org[0], r->org[1], r->org[2], dorg);
			}
			{
				// the clock against the snapshots, and the buffer swap: the time spent in it, the time right after it and
				// the time since the swap before. With vsync the swap waits for the display, so the period is close to the
				// display's cadence; without it, it is when the frames were handed over
				double	period = 0;

				if (r->t_present)
				{
					if (last_present)
						period = r->t_present - last_present;
					last_present = r->t_present;
				}
				fprintf (f, ",%.4f,%i,%.4f,%i,%.4f,%.4f,%.4f", r->slew, r->snapshot, r->clock_err, r->resync,
					r->t_present ? r->t_present - r->t_swap0 : 0.0, r->t_present, period);
			}
			// the time between the frames: period_ms = the work_ms of the frame before + post_ms + pump_ms + wait_ms + pre_ms.
			// post: from the end of the frame before to the top of the main loop (the log's flush; a pass of the loop that
			// ran no frame is in here too); pump: the main loop's message pump; wait: the wait for the frame's time (and the
			// sleep of a minimized window); pre: from there to this frame's start (the perf window's report). pump2 is the
			// message pumps inside this frame (part of net_ms), and the messages are those since the end of the frame before
			fprintf (f, ",%.4f,%.4f,%.4f,%.4f,%.4f,%i,%i,%i\n", k ? r->t_top - lag_rec[k-1].t1 : 0.0, r->t_pump1 - r->t_pump0,
				(r->t_pump0 - r->t_top) + (r->t_wait - r->t_pump1), r->t0 - r->t_wait, r->pump2_ms,
				r->msgs, r->move_msgs, r->key_msgs);
		}
		fclose (f);
	}
	Com_sprintf (path, sizeof (path), "%s/kplag_eng_events.csv", FS_Gamedir ());
	f = FS_fopen (path, "w");
	if (f)
	{
		fprintf (f, "t_ms,frame,kind,ms,name\n");
		for (k = 0; k < lag_nev; k++)
			fprintf (f, "%.4f,%i,%s,%.4f,%s\n", lag_ev[k].t, lag_ev[k].frame, lag_ev[k].kind, lag_ev[k].ms, lag_ev[k].name);
		fclose (f);
	}
	Com_Printf ("KPLAG_ENG_DONE %i frames, %i events (%s)\n", lag_n, lag_nev, why);
	free (lag_rec);
	lag_rec = NULL;
	free (lag_ev);
	lag_ev = NULL;
	lag_n = lag_nev = 0;
	if (cl_lagtrace)
		Cvar_Set ("cl_lagtrace", "0");
}

void CL_LagDump_f (void)
{
	CL_LagDump ("cl_lagdump");
}

// Qcommon_Frame entry (msec: what the main loop passed)
void CL_LagFrameBegin (int msec)
{
	if (!cl_lagtrace)
	{
		cl_lagtrace = Cvar_Get ("cl_lagtrace", "0", 0);
		Cmd_AddCommand ("cl_lagdump", CL_LagDump_f);
	}
	if (!cl_lag_on && cl_lagtrace->value >= 1 && !lag_rec)
	{
		lag_max = cl_lagtrace->value > LAG_MAX_FRAMES ? LAG_MAX_FRAMES : (int)cl_lagtrace->value;	// (a float above INT_MAX is no int)
		lag_rec = (lagfrec_t *)calloc (lag_max, sizeof (lagfrec_t));
		lag_ev = (lagfev_t *)calloc (LAG_MAX_EVENTS, sizeof (lagfev_t));
		if (!lag_rec || !lag_ev)
		{
			// out of memory: free what was got (the next frame would allocate again) and switch the trace off
			free (lag_rec);
			free (lag_ev);
			lag_rec = NULL;
			lag_ev = NULL;
			Com_Printf ("kplag: no memory for a trace of %i frames\n", lag_max);
			Cvar_Set ("cl_lagtrace", "0");
		}
		else
		{
			lag_n = lag_nev = lag_active_frames = lag_inactive_run = 0;
			lag_msgs[0] = perf_msgs;
			lag_msgs[1] = perf_msgs_move;
			lag_msgs[2] = perf_msgs_key;
			cl_lag_on = 1;
			Com_Printf ("kplag: engine trace of up to %i frames\n", lag_max);
		}
	}
	if (!cl_lag_on)
		return;
	memset (&lag_cur, 0, sizeof (lag_cur));
	lag_cur.t0 = CL_LagMs ();
	lag_cur.msec = msec;
	{
		lag_cur.t_top = cl_lag_loop_us[0] * 0.001;
		lag_cur.t_pump0 = cl_lag_loop_us[1] * 0.001;
		lag_cur.t_pump1 = cl_lag_loop_us[2] * 0.001;
		lag_cur.t_wait = cl_lag_loop_us[3] * 0.001;
		lag_pump2_us = perf_pump2_us;
		lag_cur.msg_ms = (float)cl_lag_msg_ms;
		lag_cur.late_ms = (float)cl_lag_late_ms;
		lag_cur.waited = cl_lag_waited;
	}
	lag_sndloads = 0;
	lag_sndload_ms = 0;
	cl_lag_game_ms = 0;
	cl_lag_clamp = 0;
}

void CL_LagMarkSv (void)
{
	LAG_T (t_sv);
}

void CL_LagFrameEnd (void)
{
	if (!cl_lag_on)
		return;
	lag_cur.t1 = CL_LagMs ();
	lag_cur.game = (float)cl_lag_game_ms;
	lag_cur.state = cls.state;
	lag_cur.framecount = cls.framecount;
	lag_cur.cltime = cl.time;
	lag_cur.ents = cls.state == ca_active ? cl.frame.num_entities : 0;
	lag_cur.sndloads = lag_sndloads;
	lag_cur.sndload_ms = lag_sndload_ms;
	lag_cur.clamp = cl_lag_clamp;
	lag_cur.pump2_ms = (float)((perf_pump2_us - lag_pump2_us) * 0.001);
	lag_cur.msgs = (int)(perf_msgs - lag_msgs[0]);
	lag_cur.move_msgs = (int)(perf_msgs_move - lag_msgs[1]);
	lag_cur.key_msgs = (int)(perf_msgs_key - lag_msgs[2]);
	lag_msgs[0] = perf_msgs;
	lag_msgs[1] = perf_msgs_move;
	lag_msgs[2] = perf_msgs_key;
	lag_cur.time_frac = cl_time_frac;
	if (cls.state == ca_active)
	{
		lag_cur.lerp = cl.lerpfrac;
		lag_cur.yaw = cl.refdef.viewangles[YAW];
		lag_cur.pitch = cl.refdef.viewangles[PITCH];
		VectorCopy (cl.pred.origin, lag_cur.org);
	}
	lag_rec[lag_n++] = lag_cur;
	if (lag_cur.ran && cls.state == ca_active)
	{
		lag_active_frames++;
		lag_inactive_run = 0;
	}
	else if (cls.state != ca_active)
		lag_inactive_run++;
	if (lag_n >= lag_max)
		CL_LagDump ("buffer full");
	else if (lag_active_frames >= 100 && lag_inactive_run >= 30)
		CL_LagDump ("demo ended");
	else if (cl_lagtrace->value < 1)
		CL_LagDump ("cl_lagtrace 0");
}

/*
As the community patch: asynchronous render and network. With cl_async 1 (the default) and a running game, the frame
rate is r_maxfps (0 = no limit) and commands go to the server at cl_maxfps, as the patch describes; a command is sent at once when the
fire button goes down ("instant shots"), and only about 20 times a second while nothing is pressed, moved or turned ("reduced idle
bandwidth"): at once when a snapshot arrives, because the server takes the time to its acknowledgement as the ping, and once in between.
cl_async 0, timedemos, and every state before the game runs take the synchronous path: one command per frame at cl_maxfps, as before.
*/
#define CL_IDLE_MS		60		// idle: the command between two snapshots 100 ms apart; past the middle, so a late snapshot brings no third

static qboolean CL_AsyncActive (void)
{
	return cl_async && cl_async->value && !cl_timedemo->value && cls.state == ca_active;
}

// Between two commands the view follows the input: the time since the last command is predicted as a pending command
// (cl_pred.c). Only in live play at the real clock: demo playback, fixedtime and timescale keep the view of the commands sent.
int				cl_async_on;			// this frame took the cl_async path
int				cl_pending_msec;		// the time the pending command covers; 0 = none

static qboolean CL_SmoothActive (void)
{
	return CL_AsyncActive () && cl_async_smooth->value && !cl.attractloop && !fixedtime->value && (!timescale->value || timescale->value == 1);
}

/*
==================
CL_ClockSync

After the packets of a frame are read: the newest snapshot against the clock (cl_clock_err, measured by CL_ParseFrame).
Small distances are left to the frames (CL_Frame takes them out slowly); a clock that is far off is set to the start of
the snapshot's interval, as Quake II did for every distance.
==================
*/
static void CL_ClockSync (void)
{
	static int	far_side;		// the last snapshot was over CL_CLOCK_SOFT off: 1 ahead, -1 behind
	float		soft, hard;
	int			side;

	if (!cl_clock_smooth || cls.state != ca_active)
	{
		cl_clock_smooth = 0;
		cl_clock_err = 0;
		far_side = 0;
		return;
	}
	if (!cl_clock_new)
		return;

	if (cl_lag_on)
	{
		lag_cur.snapshot = 1;
		lag_cur.clock_err = cl_clock_err;
	}
	// the thresholds are shares of the snapshot interval (kpded2's update rate above 10 makes it shorter); 50 and 200 ms at 10 Hz
	soft = CL_CLOCK_SOFT * cls.frame_msec / 100.0f;
	hard = CL_CLOCK_HARD * cls.frame_msec / 100.0f;
	side = cl_clock_err > soft ? 1 : cl_clock_err < -soft ? -1 : 0;
	if (cl_clock_err > hard || cl_clock_err < -hard || (side && side == far_side))
	{
		if (cl_showclamp->value)
			Com_Printf ("clock set %i\n", (int)cl_clock_err);
		cl.time = cl.frame.servertime - cls.frame_msec;
		cl_time_frac = 0;
		cl_clock_err = 0;
		far_side = 0;
		if (cl_lag_on)
			lag_cur.resync = 1;
	}
	else
		far_side = side;
}

// the frame rate the main loop paces at (sys_win.c); 0 = no limit
float CL_FrameRateLimit (void)
{
	if (CL_AsyncActive ())
		return r_maxfps->value > 0 ? r_maxfps->value : 0;
	return cl_maxfps ? cl_maxfps->value : 0;
}

// CL_Frame: the frame events' frame_ms and frame_exact_ms
static int		cl_frame_ms;
static float	cl_frame_exact_ms;

// the values every frame event has: reads only
void CL_FrameValues (kpframe_t *f)
{
	memset (f, 0, sizeof(*f));
	f->framecount = cls.framecount;
	if (cls.state == ca_active)
		f->flags |= KPF_ACTIVE;
	if (cl_paused->value)
		f->flags |= KPF_PAUSED;
	if (cl.attractloop)
		f->flags |= KPF_DEMO;
	if (cl_timedemo->value)
		f->flags |= KPF_TIMEDEMO;
	f->epoch = cls.epoch;
	f->time = cl.time;
	f->time_frac = cl_time_frac;
	f->frame_ms = cl_frame_ms;
	f->frame_exact_ms = cl_frame_exact_ms;
}

// fires the FrameDrawn frame event: the frame-wide values only
static void CL_FrameDrawn (void)
{
	kpframe_t	f;

	if (!KP_FrameEventsHas (KP_FRAMEDRAWN))
		return;
	CL_FrameValues (&f);
	KP_FrameEventsFire (KP_FRAMEDRAWN, &f, NULL);
}

#define CL_LISTENER_VEL_MS		50		// the client time the listener's velocity is measured over, at least

/*
=================
CL_ListenerVelocity

The view's velocity for the sound's listener: its origin's change over at least CL_LISTENER_VEL_MS of client time,
kept until the next measurement. Zero after a cut: a jump past SND_TELEPORT_STEP in one frame, a new level, a pause,
a demo rewind, client time going back, or a client that is not in the game
=================
*/
static void CL_ListenerVelocity (vec3_t velocity)
{
	static vec3_t	from, last;		// the view's origin at the measurement's start, and in the last frame
	static vec3_t	measured;		// the last measurement
	static int		from_time;		// cl.time at the measurement's start
	static int		level, epoch;	// cl.servercount and cls.epoch then
	static qboolean	active;			// the last frame was in the game and unpaused
	vec3_t			step;

	if (cls.state != ca_active || cl_paused->value)
	{
		active = false;
		VectorClear (measured);
		VectorClear (velocity);
		return;
	}
	VectorSubtract (cl.refdef.vieworg, last, step);
	VectorCopy (cl.refdef.vieworg, last);
	if (!active || cl.servercount != level || cls.epoch != epoch || cl.time < from_time
		|| !(VectorLength (step) <= SND_TELEPORT_STEP))
	{
		VectorCopy (cl.refdef.vieworg, from);
		VectorClear (measured);
		from_time = cl.time;
		level = cl.servercount;
		epoch = cls.epoch;
		active = true;
	}
	else if (cl.time - from_time >= CL_LISTENER_VEL_MS)
	{
		VectorSubtract (cl.refdef.vieworg, from, step);
		VectorScale (step, 1000.0f / (cl.time - from_time), measured);
		VectorCopy (cl.refdef.vieworg, from);
		from_time = cl.time;
	}
	VectorCopy (measured, velocity);
}

// the sound's listener for this frame (the view, its velocity, the world around it), then the sound's update
static void CL_UpdateSound (void)
{
	snd_listener_t	listener;
	cl_world_t		world;

	VectorCopy (cl.refdef.vieworg, listener.origin);
	VectorCopy (cl.v_forward, listener.forward);
	VectorCopy (cl.v_right, listener.right);
	VectorCopy (cl.v_up, listener.up);
	CL_ListenerVelocity (listener.velocity);
	listener.underwater = (cl.frame.playerstate.rdflags & RDF_UNDERWATER) != 0;
	listener.world = NULL;
	if (cls.state == ca_active)
	{
		CL_WorldView (&world);
		listener.world = &world;
	}
	S_Update (&listener);
}

#define CL_DL_RENDER_MS		50		// while downloading: the screen is drawn every 50 ms (20 fps), the network every pass

void CL_Frame (int msec)
{
	static int	extratime;
	static int  lasttimecalled;
	static int	async_ms;		// time since the last command
	static int	sent_frame;		// the snapshot the last command acknowledged
	static float	async_credit;	// how far the last command was late (the next one may go that much earlier), so the average rate is cl_maxfps
	static double	extra_exact;	// as extratime, from the performance counter
	double			rate_clock;		// the clock before this frame's time (the perf window's check)
	int				rate_live, rate_pend = 0;
	int			frame_ms;

	if (dedicated->value)
		return;

	KP_FrameEventsReset ();
	CL_DemoFrame ();		// the wheel's change of a demo's speed, or its going back
	CL_RecordCheckWrite ();

	extratime += msec;
	extra_exact += sys_frame_exact_ms;

	// a KPNP connection is polled on any pass of the main loop at the time the library asks for (an acknowledgement held
	// for the next command, a datagram the rate held back), after the datagrams that waited are read
	if (CL_KpnpWakeDue ())
		CL_ReadPackets ();

	// a running download is served on every pass of the main loop, before any frame limit (rate, cl_maxfps, vsync); the
	// screen is then drawn at most every CL_DL_RENDER_MS (the progress display)
	if (!cl_timedemo->value && CL_DownloadPump ())
	{
		if (extratime < CL_DL_RENDER_MS)
			return;
	}
	else
	if (!cl_timedemo->value)
	{
		if (!cls.download || !cls.dl_got)
		{
			if (cls.state == ca_connected && extratime < 100)
			return;			// don't flood packets out while connecting
		}
		else if (cls.state == ca_connected && extratime < (int)(1000.0 / (rate->value * 0.005)))
			return;
		if (Sys_FramePaced)
		{
			// over 1000 frames a second the millisecond clock has not moved in most passes. Without cl_async every
			// frame sends a command: wait for the clock (cl_async draws these frames, at their exact time)
			if (!CL_AsyncActive () && extratime < 1)
				return;
		}
		else		// with precise pacing the main loop applies cl_maxfps itself
		{
		if (CL_AsyncActive ())
		{
			if (r_maxfps->value > 0 && extratime < 1000/r_maxfps->value)
				return;			// the render rate
		}
		else
		{
		if (extratime < 1000/cl_maxfps->value)
			return;			// framerate is too high
		if (!Com_ServerState() && rate->value < 15000 && extratime < (int)(1000.0 / (rate->value * 0.004 + 20.0)))
			return;			// framerate is too high
		}
		}
	}

	if (cl_lag_on)
	{
		lag_cur.ran = 1;
		LAG_T (t_cl0);
	}

	CL_NetStats_Frame ();		// net.window (cl_netstats.c)

	CL_ScriptFrame ();

	// let the mouse activate or deactivate
	IN_Frame ();

	// decide the simulation time
	cls.frametime = extratime/1000.0;
	rate_clock = cl.time + (double)cl_time_frac;
	cl.time += extratime;
	cls.realtime = curtime;

	// cl.time counts whole milliseconds, so at 120 frames a second its steps are 8, 8, 9, 8... while the frames are 8.33 ms
	// apart: everything interpolated by it moved unevenly. cl_time_frac carries the difference to the performance counter's
	// time (within a millisecond; a slow pull to zero takes up any drift between the two clocks). cl.time itself, the
	// commands and everything the server and the game see stay whole milliseconds.
	if (CL_SmoothActive ())
	{
		cl_time_frac += (float)(extra_exact - extratime);
		cl_time_frac -= cl_time_frac * 0.02f;
		if (cl_time_frac > 1)
			cl_time_frac = 1;
		else if (cl_time_frac < -1)
			cl_time_frac = -1;
		cl_move_frac += (float)(extra_exact - extratime);
		cl_move_frac -= cl_move_frac * 0.02f;
		if (cl_move_frac > 1)
			cl_move_frac = 1;
		else if (cl_move_frac < -1)
			cl_move_frac = -1;
	}
	else
		cl_time_frac = cl_move_frac = 0;

	// the clock follows the snapshots (see cl_clock_err above): a part of the distance measured at the last one is
	// taken out in this frame
	if (CL_SmoothActive () && !cl_paused->value)
	{
		float	ms = (float)extra_exact, slew, most;

		if (ms > 200)
			ms = 200;
		slew = cl_clock_err * ms / CL_CLOCK_TAU;
		most = CL_CLOCK_RATE * ms;
		if (slew > most)
			slew = most;
		else if (slew < -most)
			slew = -most;
		cl_clock_err -= slew;
		cl_time_frac -= slew;
		// whole milliseconds go into cl.time (it never runs backwards for this)
		if (cl_time_frac >= 1)
		{
			cl.time++;
			cl_time_frac -= 1;
		}
		else if (cl_time_frac <= -1 && extratime > 0)
		{
			cl.time--;
			cl_time_frac += 1;
		}
		cl_clock_smooth = 1;
		if (cl_lag_on)
			lag_cur.slew = -slew;
	}
	else
	{
		cl_clock_smooth = 0;
		cl_clock_err = 0;
	}
	cl_clock_new = 0;

	// the perf window's check of the clocks (kpperf.c): how far the client's clock went in this frame, against the
	// performance counter. Only frames of a running game at the real clock count (not a hitch, where the times are capped)
	rate_live = perf_on && cls.state == ca_active && !cl_paused->value && !cl_timedemo->value && !fixedtime->value
		&& (!timescale->value || timescale->value == 1) && CL_DemoTimeScale () == 1 && extra_exact <= 200;
	if (rate_live)
	{
		perf_real_ms += extra_exact;
		perf_clock_ms += cl.time + (double)cl_time_frac - rate_clock;
		if (!cl.attractloop)
			perf_cmd_real_ms += extra_exact;
	}
	rate_live = rate_live && !cl.attractloop;
	cl_frame_exact_ms = (float)extra_exact;
	extra_exact = 0;

	frame_ms = extratime;
	cl_frame_ms = frame_ms;
	extratime = 0;
#if 0
	if (cls.frametime > (1.0 / cl_minfps->value))
		cls.frametime = (1.0 / cl_minfps->value);
#else
	if (cls.frametime > (1.0 / 5))
		cls.frametime = (1.0 / 5);
#endif

	// if in the debugger last frame, don't timeout
	if (msec > 5000)
		cls.netchan.last_received = Sys_Milliseconds ();

	// fetch results from server
	CL_ReadPackets ();
	CL_CheckUpdateRate ();
	CL_ClockSync ();

	// send a new command message to the server
	if (CL_AsyncActive ())
	{
		float			interval = cl_maxfps->value > 0 ? 1000 / cl_maxfps->value : 0;
		float			idle_ms = cls.sv_fps > 10 ? 1000.0f / cls.sv_fps : CL_IDLE_MS;	// a kpded2 server above 10 wants a command a server frame
		qboolean		send, ack = false;

		rate_pend = async_ms;
		async_ms += frame_ms;
		Sys_SendKeyEvents ();		// key events now, so a shot can go out in this frame
		IN_Commands ();
		CL_AsyncInput ();			// mouse look at the render rate
		if (CL_InputIdle () && interval < idle_ms)
		{
			interval = idle_ms;
			ack = cl.frame.valid && cl.frame.serverframe != sent_frame;
			CL_NetStats_Idle (frame_ms);
		}
		send = ack || async_ms + async_credit >= interval || CL_AsyncFirePressed ();
		if (async_ms < 1)
			send = false;		// no millisecond since the last command (over 1000 frames a second): a command covers at least one
		cl_netstats_early = send && !ack && async_ms + async_credit < interval;	// net.shot: an instant shot (cl_netstats.c)
		if (cl_lag_on)
			lag_cur.sent = send ? 1 + cl_netstats_early : 0;
		if (send)
		{
			float	ft = cls.frametime;

			cls.frametime = async_ms / 1000.0;	// the command covers the time since the last one
			if (cls.frametime > 0.2)
				cls.frametime = 0.2;
			CL_SendCommand ();
			sent_frame = cl.frame.serverframe;
			cls.frametime = ft;
			async_credit += async_ms - interval;
			if (async_credit < 0 || async_credit > interval)
				async_credit = 0;
			async_ms = 0;
		}
		// the perf window's check: the time the commands cover (what was sent, and what the next one has so far)
		if (rate_live)
			perf_cmd_ms += (send ? cl.cmd.msec : 0) + async_ms - rate_pend;
		cl_async_on = 1;
		cl_pending_msec = CL_SmoothActive () ? async_ms : 0;
		if (cl_lag_on)
		{
			lag_cur.cmd_msec = send ? cl.cmd.msec : 0;
			lag_cur.pend_ms = async_ms;
		}
	}
	else
	{
		cl_async_on = 0;
		cl_pending_msec = 0;
		async_ms = 0;
		async_credit = 0;
		CL_SendCommand ();
		if (rate_live)
			perf_cmd_ms += cl.cmd.msec;
		if (cl_lag_on)
		{
			lag_cur.sent = 1;
			lag_cur.cmd_msec = cl.cmd.msec;
		}
	}

	// predict all unacknowledged movements
	CL_PredictMovement ();

	if (s_reverb_test)
		CL_UpdateReverb ();

	LAG_T (t_net);

	// allow rendering DLL change
	VID_CheckChanges ();
	if (!cl.refresh_prepped && cls.state == ca_active)
		CL_PrepRefresh ();

	// update the screen
	LAG_T (t_scr0);
	if (host_speeds->value)
		time_before_ref = Sys_Milliseconds ();
	{
		double	perf_t = perf_on ? KPLog_Time () : 0;	// the perf window's renderer share (kpperf.c)

		SCR_UpdateScreen ();
		if (perf_on)
			perf_ref_s += KPLog_Time () - perf_t;
	}
	if (host_speeds->value)
		time_after_ref = Sys_Milliseconds ();
	LAG_T (t_scr1);

	CL_FrameDrawn ();

	// update audio
	CL_AnimEventsFrame ();
	CL_UpdateSound ();
	LAG_T (t_snd1);

	S_MusicUpdate ();

	// advance local effects for next frame
	CL_RunDLights ();
	CL_RunLightStyles ();
	SCR_RunCinematic ();
	SCR_RunConsole ();

	cls.framecount++;

	if ( log_stats->value )
	{
		if ( cls.state == ca_active )
		{
			if ( !lasttimecalled )
			{
				lasttimecalled = Sys_Milliseconds();
				if ( log_stats_file )
					fprintf( log_stats_file, "0\n" );
			}
			else
			{
				int now = Sys_Milliseconds();

				if ( log_stats_file )
					fprintf( log_stats_file, "%d\n", now - lasttimecalled );
				lasttimecalled = now;
			}
		}
	}

	// parental lock password check
	if (cl_parental_password->modified)
	{
		cl_parental_password->modified = false;
		if (!strcmp (parental_buf, cl_parental_password->string))
		{
			Com_Printf ("Password Matched, parental lock TEMPORARILY disabled.\n");
			Cvar_ForceSet ("cl_parental_override", "1");
		}
		else
			Com_Printf ("Password incorrect, parental lock un-changed.\n");
	}
}


//============================================================================

/*
====================
CL_LogFields

the client's logfmt fields for the startup event: the renderer's video/GL fields
(refexport slot 37) and the sound device. Empty on a dedicated server.
====================
*/
int CL_LogFields (char *buf, int size)
{
	int			n = 0;

	buf[0] = 0;
	if (dedicated->value || size < 2)
		return 0;
	if (re.LogFields)
		n = re.LogFields (0, buf, size);
	if (n < size - 2)
	{
		if (n)
			buf[n++] = ' ';
		n += S_LogFields (buf + n, size - n);
	}
	return n;
}

/*
====================
CL_Init
====================
*/
void CL_Init (void)
{
	if (dedicated->value)
		return;		// nothing running on the client

	CL_TablesInit ();

	// all archived variables will now be loaded

	in_script = Cvar_Get ("in_script", "0", CVAR_NOSET);	// before the window, whose keys it stops

	Con_Init ();	
	CL_CheckSystem ();	
#if defined __linux__ || defined __sgi
	S_Init ();	
	VID_Init ();
#else
	VID_Init ();
	S_Init ();	// sound must be initialized after window is created
#endif
	
	V_Init ();
	
	SZ_Init (&net_message, net_message_buffer, sizeof(net_message_buffer));

	M_Init ();	
	
	SCR_Init ();
	cls.disable_screen = true;	// don't draw yet

	S_MusicInit ();
	CDAudio_Init ();
	CL_InitLocal ();
	IN_Init ();

//	Cbuf_AddText ("exec autoexec.cfg\n");
	FS_ExecAutoexec ();
	Cbuf_Execute ();

}


/*
===============
CL_Shutdown

Com_Quit and Com_Error call this before the log file is closed, and Sys_Error
for the fatal errors that do not come through Com_Error.  When Com_Error's
Sys_Error calls it again, it returns at once.
===============
*/
void CL_Shutdown(void)
{
	static qboolean isdown = false;
	
	if (isdown)
		return;
	isdown = true;

	CL_WriteConfiguration (); 

	CDAudio_Shutdown ();
	S_Shutdown();
	IN_Shutdown ();
	VID_Shutdown();
}


