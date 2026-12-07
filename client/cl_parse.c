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
// cl_parse.c  -- parse a message received from the server

#include "client.h"

/* CL_GetSkinFolders' buffer: three 64-byte folder names (body, head, legs) */
char	cl_skinfolders[192];

char *svc_strings[256] =
{
	"svc_bad",
	"svc_muzzleflash",
	"svc_muzzlflash2",
	"svc_muzzlflash3",
	"svc_temp_entity",
	"svc_layout",
	"svc_inventory",
	"svc_hud",
	"svc_nop",
	"svc_disconnect",
	"svc_reconnect",
	"svc_sound",
	"svc_print",
	"svc_stufftext",
	"svc_serverdata",
	"svc_configstring",
	"svc_spawnbaseline",
	"svc_centerprint",
	"svc_download",
	"svc_playerinfo",
	"svc_packetentities",
	"svc_deltapacketentities",
	"svc_frame",
	"svc_configstring_pointer",
	"svc_pushdownload"
};

//=============================================================================

void CL_DownloadFileName(char *dest, int destlen, char *fn)
{
	if (strncmp(fn, "players", 7) == 0)
		Com_sprintf (dest, destlen, "%s/%s", BASEDIRNAME, fn);
	else
		Com_sprintf (dest, destlen, "%s/%s", FS_Gamedir(), fn);
}

/*
===============
CL_CheckOrDownloadFile

Returns true if the file exists, otherwise it attempts
to start a download from the server.
===============
*/
extern cvar_t *allow_download_players;	// local declaration (cl_main.c); client.h does not declare it
qboolean	CL_CheckOrDownloadFile (char *filename)
{
	long	len;
	FILE *fp;
	char	name[MAX_OSPATH];

	if (Com_ServerState ())
		return true;

	if (allow_download_players->value == 0)
	{
		if (strstr (filename, "players/") || (strstr (filename, "actors/") && strstr (filename, ".tga")))
			return true;
	}

	if (strstr (filename, ".."))
	{
		Com_Printf ("Refusing to download a path with ..\n");
		return true;
	}

	if (FS_LoadFile (filename, NULL) != -1)
	{	// it exists, no need to download
		return true;
	}

	strcpy (cls.downloadname, filename);

	if (cls.dl_got)
	{
		free ((void *)cls.dl_got);
		cls.dl_got = 0;
	}
	if (cls.dl_reqtime)
	{
		free ((void *)cls.dl_reqtime);
		cls.dl_reqtime = 0;
	}
	if (cls.dl_data)
	{
		free ((void *)cls.dl_data);
		cls.dl_data = 0;
	}

	// download to a temp name, and only rename
	// to the real name when done, so if interrupted
	// a runt file wont be left
	COM_StripExtension (cls.downloadname, cls.downloadtempname);
	if (cl.configstrings[29][0] && atoi (cl.configstrings[29]) > 119)
		strcat (cls.downloadtempname, ".tm2");
	else
		strcat (cls.downloadtempname, ".tmp");

//ZOID
	// check to see if we already have a tmp for this file, if so, try to resume
	// open the file if not opened yet
	CL_DownloadFileName(name, sizeof(name), cls.downloadtempname);
	FS_CreatePath (name);

//	FS_CreatePath (name);

	fp = fopen (name, "r+b");
	if (fp) {
		fseek(fp, 0, SEEK_END);
		len = ftell(fp);

		cls.download = fp;
		if (cl.configstrings[29][0] && atoi (cl.configstrings[29]) > 119)
		{
			cls.dl_start = cls.realtime;
			Com_Printf ("Resuming %s at %i\n", cls.downloadname, len);
			MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
			MSG_WriteString (&cls.netchan.message,
				va("download5 %s %i %i", cls.downloadname, cls.dl_start, (int)len / 1024));
			cls.dl_nblocks = -((int)len / 1024);
			goto done;
		}

		// give the server an offset to start the download
		Com_Printf ("Resuming %s\n", cls.downloadname);
		MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
		MSG_WriteString (&cls.netchan.message,
			va("download %s %i", cls.downloadname, len));
	} else {
		if (cl.configstrings[29][0] && atoi (cl.configstrings[29]) > 119)
		{
			cls.dl_start = cls.realtime;
			Com_Printf ("Requesting Download: %s\n", cls.downloadname);
			MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
			MSG_WriteString (&cls.netchan.message, va("download5 %s %i", cls.downloadname, cls.dl_start));
		}
		else
		{
			Com_Printf ("Requesting Download (using old format): %s\n", cls.downloadname);
		MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
		MSG_WriteString (&cls.netchan.message,
			va("download %s", cls.downloadname));
	}
	}
done:
	cls.downloadnumber++;

	return false;
}

/*
===============
CL_Download_f

Request a download from the server
===============
*/
void	CL_Download_f (void)
{
	char filename[MAX_OSPATH];

	if (cls.dl_got)
	{
		free ((void *)cls.dl_got);
		cls.dl_got = 0;
	}
	if (cls.dl_reqtime)
	{
		free ((void *)cls.dl_reqtime);
		cls.dl_reqtime = 0;
	}
	if (cls.dl_data)
	{
		free ((void *)cls.dl_data);
		cls.dl_data = 0;
	}

	if (Cmd_Argc() != 2) {
		Com_Printf("Usage: download <filename>\n");
		return;
	}

	Com_sprintf(filename, sizeof(filename), "%s", Cmd_Argv(1));

	if (strstr (filename, ".."))
	{
		Com_Printf ("Refusing to download a path with ..\n");
		return;
	}

	if (FS_LoadFile (filename, NULL) != -1)
	{	// it exists, no need to download
		Com_Printf("File already exists.\n");
		return;
	}

	strcpy (cls.downloadname, filename);
	Com_Printf ("Requesting Download: %s\n", cls.downloadname);

	// download to a temp name, and only rename
	// to the real name when done, so if interrupted
	// a runt file wont be left
	COM_StripExtension (cls.downloadname, cls.downloadtempname);
	strcat (cls.downloadtempname, ".tmp");

	MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
	MSG_WriteString (&cls.netchan.message,
		va("download %s", cls.downloadname));

	cls.downloadnumber++;
}

/*
======================
CL_RegisterSounds
======================
*/
void CL_RegisterSounds (void)
{
	int		i;

	S_BeginRegistration ();
	CL_RegisterTEntSounds ();
	for (i=1 ; i<MAX_SOUNDS ; i++)
	{
		if (!cl.configstrings[CS_SOUNDS+i][0])
			break;
		cl.sound_precache[i] = S_RegisterSound (cl.configstrings[CS_SOUNDS+i]);
		Sys_SendKeyEvents ();	// pump message loop
	}
	S_EndRegistration ();
}

int CL_FindFreeDownloadSlot (void)
{
	int		i, n;
	qboolean	last;

	last = false;
	n = 0;
	for (i=0 ; i<cls.dl_nblocks ; i++)
	{
		if (!((char *)cls.dl_got)[i]
			&& ((int *)cls.dl_reqtime)[i]
			&& ((int *)cls.dl_reqtime)[i] > cls.realtime - 3000)
		{
			if (n++ > (int)(rate->value * 0.00125f))
				return -1;
		}
	}
	i = 0;
	if (cls.dl_nblocks > 0)
	{
		do
		{
			if (i == cls.dl_nblocks-1 && last)
				return -1;
			if (!((char *)cls.dl_got)[i])
			{
				if (i < cls.dl_nblocks-1)
					last = true;
				if (!((int *)cls.dl_reqtime)[i]
					|| ((int *)cls.dl_reqtime)[i] <= cls.realtime - 3000)
					return i;
			}
			i++;
		} while (i < cls.dl_nblocks);
		if (last)
			return -1;
	}
	return -2;
}

/* helper of CL_ParsePushDownload; true when every byte of the received download buffer
   (cls.dl_got) from the current position (cls.dl_written) + 1 up to len is non-zero */
int CL_PushDownloadScan (int len)
{
	int		i;

	if (len <= cls.dl_written)
		return 0;
	for (i = cls.dl_written + 1; i < len; i++)
	{
		if (((char *)cls.dl_got)[i] == 0)
			return 0;
	}
	return 1;
}


/*
=====================================================================

  SERVER CONNECTING MESSAGES

=====================================================================
*/

/*
=====================
CL_ParsePushDownload

Kingpin 1.21 chunked download (svc_pushdownload).  Message: short size, then (size > 0) long total file size,
long download id, long chunk number, size data bytes.  size == 0 acknowledges a chunk request (long chunk number follows),
size == -1 means the server has no such file.  cls.dl_*: dl_nblocks number of 1K chunks, [1] byte per
chunk "received", [2] int per chunk "time requested", [3] the data (1K per chunk), [4] last chunk written to disk (in order),
[5] chunks received, [6] id of the running download (-1 none).
=====================
*/
void CL_ParsePushDownload (void)
{
	int		size, total, id, chunk;
	int		have, rem;
	char	buf[1024];
	char	name[MAX_OSPATH];
	char	name2[MAX_OSPATH];
	char	name3[MAX_OSPATH];

	size = MSG_ReadShort (&net_message);
	if (size == 0)
	{
		chunk = MSG_ReadLong (&net_message);
		((int *)cls.dl_reqtime)[chunk] = 0;
		return;
	}
	if (size == -1)
	{
		MSG_ReadByte (&net_message);
		Com_Printf ("Server does not have this file.\n");
		if (cls.download)
		{
			fclose (cls.download);
			cls.download = NULL;
		}
		CL_RequestNextDownload ();
		return;
	}

	total = MSG_ReadLong (&net_message);
	id = MSG_ReadLong (&net_message);
	chunk = MSG_ReadLong (&net_message);

	memcpy (buf, net_message.data + net_message.readcount, size);
	net_message.readcount += size;

	if (id != cls.dl_start)
		return;

	have = 0;
	if (chunk == 0 && cls.dl_nblocks < 0)
		cls.dl_nblocks = 0;

	if (!cls.dl_got)
	{
		// first chunk: allocate the bookkeeping (a negative count is a number of chunks already on disk)
		if (cls.dl_nblocks < 0)
			have = -cls.dl_nblocks;
		cls.dl_recvd = have;
		cls.dl_nblocks = (int)ceil (total * 0.0009765625);
		cls.dl_got = (int)malloc (cls.dl_nblocks);
		memset ((void *)cls.dl_got, 0, cls.dl_nblocks);
		cls.dl_reqtime = (int)malloc (cls.dl_nblocks * 4);
		memset ((void *)cls.dl_reqtime, 0, cls.dl_nblocks * 4);
		cls.dl_written = -1;
		cls.dl_data = (int)malloc (total);
		memset ((void *)cls.dl_data, 0, total);
		if (have)
		{
			cls.dl_written = have - 1;
			do
			{
				have--;
				((char *)cls.dl_got)[have] = 1;
			} while (have);
		}
		((int *)cls.dl_reqtime)[chunk] = cls.realtime;
	}

	// open the file if not opened yet
	if (!cls.download)
	{
		CL_DownloadFileName (name, sizeof(name), cls.downloadtempname);
		FS_CreatePath (name);
		cls.download = fopen (name, "wb");
		if (!cls.download)
		{
			net_message.readcount += size;
			Com_Printf ("Failed to open %s\n", cls.downloadtempname);
			CL_RequestNextDownload ();
			return;
		}
	}

	if (((char *)cls.dl_got)[chunk])
	{
		Com_DPrintf ("Duplicate chunk received (%d), ignoring.\n", chunk);
	}
	else if (((int *)cls.dl_reqtime)[chunk] == 0)
	{
		Com_DPrintf ("Chunk received without a request (%d), ignoring.\n", chunk);
	}
	else
	{
		Com_DPrintf ("Chunk received: %d\n", chunk);
		memcpy ((char *)cls.dl_data + chunk * 1024, buf, size);
		cls.dl_recvd++;
		((char *)cls.dl_got)[chunk] = 1;
		if (CL_PushDownloadScan (chunk))
		{
			fwrite ((char *)cls.dl_data + (cls.dl_written + 1) * 1024, 1,
				(chunk - (cls.dl_written + 1)) * 1024 + size, cls.download);
			cls.dl_written = chunk;
		}
	}

	CL_FindFreeDownloadSlot ();

	if (cls.dl_recvd < cls.dl_nblocks)
	{
		cls.downloadpercent = (int)((float)cls.dl_recvd / ((float)cls.dl_nblocks * 1.0) * 100.0);
		return;
	}

	// every chunk is here: write what is left, free everything and move the temp file into place
	if (cls.dl_written < cls.dl_nblocks - 1)
	{
		rem = total % 1024;
		if (rem == 0)
			rem = 1024;
		fwrite ((char *)cls.dl_data + (cls.dl_written + 1) * 1024, 1,
			(cls.dl_nblocks - cls.dl_written - 2) * 1024 + rem, cls.download);
	}
	free ((void *)cls.dl_got);
	cls.dl_got = 0;
	free ((void *)cls.dl_reqtime);
	cls.dl_reqtime = 0;
	free ((void *)cls.dl_data);
	cls.dl_data = 0;
	cls.dl_nblocks = 0;
	fclose (cls.download);

	CL_DownloadFileName (name2, sizeof(name2), cls.downloadtempname);
	CL_DownloadFileName (name3, sizeof(name3), cls.downloadname);
	if (rename (name2, name3))
		Com_Printf ("failed to rename.\n");

	cls.download = NULL;
	cls.downloadpercent = 0;
	cls.dl_start = -1;

	CL_RequestNextDownload ();
}


/*
=====================
CL_ParseDownload

A download message has been received from the server
=====================
*/
void CL_ParseDownload (void)
{
	int		size, percent;
	char	name[MAX_OSPATH];
	int		r;

	// read the data
	size = MSG_ReadShort (&net_message);
	percent = MSG_ReadByte (&net_message);
	if (size == -1)
	{
		Com_Printf ("File not found.\n");
		if (cls.download)
		{
			// if here, we tried to resume a file but the server said no
			fclose (cls.download);
			cls.download = NULL;
		}
		CL_RequestNextDownload ();
		return;
	}

	// open the file if not opened yet
	if (!cls.download)
	{
		CL_DownloadFileName(name, sizeof(name), cls.downloadtempname);

		FS_CreatePath (name);

		cls.download = fopen (name, "wb");
		if (!cls.download)
		{
			net_message.readcount += size;
			Com_Printf ("Failed to open %s\n", cls.downloadtempname);
			CL_RequestNextDownload ();
			return;
		}
	}

	fwrite (net_message.data + net_message.readcount, 1, size, cls.download);
	net_message.readcount += size;

	if (percent != 100)
	{
		// request next block
// change display routines by zoid
#if 0
		Com_Printf (".");
		if (10*(percent/10) != cls.downloadpercent)
		{
			cls.downloadpercent = 10*(percent/10);
			Com_Printf ("%i%%", cls.downloadpercent);
		}
#endif
		cls.downloadpercent = percent;

		MSG_WriteByte (&cls.netchan.message, clc_stringcmd);
		SZ_Print (&cls.netchan.message, "nextdl");
	}
	else
	{
		char	oldn[MAX_OSPATH];
		char	newn[MAX_OSPATH];

//		Com_Printf ("100%%\n");

		fclose (cls.download);

		// rename the temp file to it's final name
		CL_DownloadFileName(oldn, sizeof(oldn), cls.downloadtempname);
		CL_DownloadFileName(newn, sizeof(newn), cls.downloadname);
		r = rename (oldn, newn);
		if (r)
			Com_Printf ("failed to rename.\n");

		cls.download = NULL;
		cls.downloadpercent = 0;

		// get another file if needed

		CL_RequestNextDownload ();
	}
}


/*
=====================================================================

  SERVER CONNECTING MESSAGES

=====================================================================
*/

/*
==================
CL_ParseServerData
==================
*/
void CL_ParseServerData (void)
{
	char	*str;
	int		i;
	
	Com_DPrintf ("Serverdata packet received.\n");
//
// wipe the client_state_t struct
//
	CL_ClearState ();
	cls.state = ca_connected;

// parse protocol version number
	i = MSG_ReadLong (&net_message);
	cls.serverProtocol = i;

	// BIG HACK to let demos from release work with the 3.0x patch!!!
	if (!Com_ServerState() && i != PROTOCOL_VERSION)
		Com_Error (ERR_DROP,"Server returned version %i, not %i", i, PROTOCOL_VERSION);

	cl.servercount = MSG_ReadLong (&net_message);
	cl.attractloop = MSG_ReadByte (&net_message);

	// game directory
	str = MSG_ReadString (&net_message);
	strncpy (cl.gamedir, str, sizeof(cl.gamedir)-1);

	// set gamedir
	if ((*str && (!fs_gamedirvar->string || !*fs_gamedirvar->string || strcmp(fs_gamedirvar->string, str))) || (!*str && (fs_gamedirvar->string || *fs_gamedirvar->string)))
		Cvar_Set("game", str);

	// parse player entity number
	cl.playernum = MSG_ReadShort (&net_message);

	// get the full level name
	str = MSG_ReadString (&net_message);

	if (cl.playernum == -1)
	{	// playing a cinematic or showing a pic, not a level
		SCR_PlayCinematic (str);
	}
	else
	{
		// seperate the printfs so the server message can have a color
		Com_Printf("\n\n\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\37\n\n");
		Com_Printf ("%c%s\n", 2, str);

		// need to prep refresh at next oportunity
		cl.refresh_prepped = false;
	}
}

/*
==================
CL_ParseBaseline
==================
*/
void CL_ParseBaseline (void)
{
	entity_state_t	*es;
	int				bits;
	int				newnum;
	entity_state_t	nullstate;

	memset (&nullstate, 0, sizeof(nullstate));

	newnum = CL_ParseEntityBits (&bits);
	es = &cl_entities[newnum].baseline;
	CL_ParseDelta (&nullstate, es, newnum, bits);
}




/*
=====================================================================

ACTION MESSAGES

=====================================================================
*/



// zeroes ci->model[], loads head/legs/body .mdx and the variant models listed in extras.txt
void CL_LoadClientModelParts (clientinfo_t *ci, char *dir, char *variant)
{
	char	names[512];
	char	path2[64];
	char	path[64];
	char	c, v;
	char	*vp;
	int		part;
	int		i, j, k;
	FILE	*f;

	memset (ci->model, 0, sizeof(ci->model));

	strcpy (path, dir);
	strcat (path, "head.mdx");
	ci->model[0] = re.RegisterModel (path);

	strcpy (path, dir);
	strcat (path, "legs.mdx");
	ci->model[1] = re.RegisterModel (path);

	strcpy (path, dir);
	strcat (path, "body.mdx");
	ci->model[2] = re.RegisterModel (path);

	for (j = 0; j < 4; j++)
	{
		if (!variant[j])
			return;
		if (variant[j] > '0')
			goto found;
	}
	return;
found:

	strcpy (path2, Cvar_Get ("basedir", "", 0)->string);
	strcat (path2, "/main/");
	strcat (path2, dir);
	strcat (path2, "extras.txt");
	f = fopen (path2, "r");
	memset (names, 0, sizeof(names));
	if (!f)
		return;

	while (!(f->_flag & _IOEOF))
	{
		fscanf (f, "%c", &c);
		if (c >= '1' && c <= '9')
		{
			part = c - '1';
			fscanf (f, " %s\n", path2);
		}
		else if (c == '+')
		{
			for (j = 0; j < 8; j++)
				if (!names[part * 128 + j * 16])
					break;
			if (j == 8)
				fscanf (f, "%s\n", path2);
			else
				fscanf (f, "%s\n", &names[(j + part * 8) * 16]);
		}
	}
	fclose (f);

	k = 3;
	vp = variant;
	for (i = 0; i < 32; i += 8, vp++)
	{
		if (!*vp)
			return;
		if (*vp > '0')
		{
			Com_sprintf (path, 64, va ("%s%s.mdx", dir, &names[(*vp - '1' + i) * 16]));
			ci->model[k++] = re.RegisterModel (path);
		}
	}
}

// reads <dir>skinfolder.txt (basedir/main first, then cddir/main) and fills parts[0..2] with the
// body / head / legs folder names

void CL_GetSkinFolders (char *dir, char **parts)
{
	char	path[64];
	FILE	*f;
	char	*line, *p;

	strcpy (path, Cvar_Get ("basedir", "", 0)->string);
	strcat (path, "/main/");
	strcat (path, dir);
	strcat (path, "skinfolder.txt");
	f = fopen (path, "r");
	if (!f)
	{
		strcpy (path, Cvar_Get ("cddir", "", 0)->string);
		strcat (path, "/main/");
		strcat (path, dir);
		strcat (path, "skinfolder.txt");
		f = fopen (path, "r");
	}

	Com_sprintf (cl_skinfolders, 64, "%s", dir);
	parts[0] = cl_skinfolders;
	parts[1] = cl_skinfolders;
	parts[2] = cl_skinfolders;
	if (!f)
		return;

	fscanf (f, "%s\n%s\n%s", cl_skinfolders, cl_skinfolders + 64, cl_skinfolders + 128);
	fclose (f);

	if (cl_skinfolders[0])
	{
		if (!strstr (cl_skinfolders, "body:") && !strstr (cl_skinfolders, "legs:") && !strstr (cl_skinfolders, "head:"))
		{
			parts[0] = cl_skinfolders;
			parts[1] = cl_skinfolders;
			parts[2] = cl_skinfolders;
		}
		else
		{
			for (p = cl_skinfolders + 5; (int)p < (int)cl_skinfolders + 197; p += 64)
			{
				line = p - 5;
				if (strstr (line, "body:"))
					parts[0] = p;
				else if (strstr (line, "head:"))
					parts[1] = p;
				else if (strstr (line, "legs:"))
					parts[2] = p;
			}
		}
	}

	if (parts[0][strlen (parts[0]) - 1] != '/')
		strcat (parts[0], "/");
	if (parts[1][strlen (parts[1]) - 1] != '/')
		strcat (parts[1], "/");
	if (parts[2][strlen (parts[2]) - 1] != '/')
		strcat (parts[2], "/");
}

// head%i.mdx skins into ci->skin[]
void CL_LoadClientSkins (clientinfo_t *ci, char *skins, char *dir)
{
	char	*parts[3];
	char	path[64];
	char	mdx[64];

	CL_GetSkinFolders (dir, parts);

	skins[3] = 0;
	skins[7] = 0;

	strcpy (path, parts[1]);
	strcat (path, "head_");
	strcat (path, skins);
	strcat (path, ".tga");
	ci->skin[0] = re.RegisterSkin (path);

	if (ci->skin[0] && skins[0] >= '5' && skins[0] <= '9')
	{
		strcpy (mdx, dir);
		strcat (mdx, va ("head%i.mdx", skins[0] - '4'));
		if (re.RegisterModel (mdx))
			ci->model[0] = re.RegisterModel (mdx);
	}

	strcpy (path, parts[2]);
	strcat (path, "legs_");
	strcat (path, skins + 8);
	strcat (path, ".tga");
	ci->skin[1] = re.RegisterSkin (path);

	strcpy (path, parts[0]);
	strcat (path, "body_");
	strcat (path, skins + 4);
	strcat (path, ".tga");
	ci->skin[2] = re.RegisterSkin (path);

	skins[3] = ' ';
	skins[7] = ' ';
}


/*
================
CL_LoadClientinfo

================
*/
void CL_LoadClientinfo (clientinfo_t *ci, char *s)
{
	int i;
	char		*t;
	char		weapon_filename[MAX_QPATH];
	char		skin_name[MAX_QPATH];
	char		skin_names[MAX_QPATH];
	char		variant[MAX_QPATH];
	char		model_dir[MAX_QPATH];
	char		model_name[MAX_QPATH];
	qboolean	bad;

	// isolate the player's name
	strcpy(ci->name, s);
	t = strstr (s, "\\");
	if (t)
	{
		ci->name[t-s] = 0;
		s = t+1;
	}

	if (!cl_noskins->value && *s != 0)
	{
		bad = false;
		// isolate the model name
		strcpy (model_name, s);
		t = strstr(model_name, "/");
		if (!t)
			t = strstr(model_name, "\\");
		if (!t)
			t = model_name;
		*t = 0;

		// isolate the skin name
		strcpy (skin_name, s + strlen(model_name) + 1);

		if (strlen(skin_name) > 11)
		{
			skin_name[11] = 0;
			Com_sprintf (variant, sizeof(variant), skin_name + 12);
		}
		else
			Com_sprintf (variant, sizeof(variant), "0");

		if (strlen(model_name) < 4)
		{
			Com_sprintf (model_name, sizeof(model_name), "male_thug");
			Com_sprintf (skin_name, sizeof(skin_name), "018 016 010");
			Com_sprintf (variant, sizeof(variant), "0");
		}

		Com_sprintf (model_dir, sizeof(model_dir), "players/%s/", model_name);
		CL_LoadClientModelParts (ci, model_dir, variant);
		if (!ci->model[0] || !ci->model[1] || !ci->model[2])
		{
			if (strstr(model_name, "female"))
		{
			strcpy(model_name, "female_chick");
			Com_sprintf (model_dir, sizeof(model_dir), "players/female_chick/");
				Com_sprintf (variant, sizeof(variant), "0");
				CL_LoadClientModelParts (ci, model_dir, variant);
			}
			else
			{
				strcpy (model_name, "male_thug");
				Com_sprintf (model_dir, sizeof(model_dir), "players/male_thug/");
				Com_sprintf (skin_names, sizeof(skin_names), "018 016 010");
				Com_sprintf (variant, sizeof(variant), "0");
				CL_LoadClientModelParts (ci, model_dir, variant);
			}
		}

		Com_sprintf (skin_names, sizeof(skin_names), "%s", skin_name);
		CL_LoadClientSkins (ci, skin_names, model_dir);

		for (i = 0; i < 3; i++)
		{
			if (!ci->skin[i])
			{
				skin_names[i*4] = '0';
				skin_names[i*4+1] = '0';
				skin_names[i*4+2] = '1';
				bad = true;
			}
		}
		if (bad)
			CL_LoadClientSkins (ci, skin_names, model_dir);

		// if we don't have the skin and the model wasn't male,
		// see if the male has it (this is for CTF's skins)
 		if (!ci->skin[0] || !ci->skin[1] || !ci->skin[2])
		{
			if (strstr(model_name, "female"))
			{
				Com_sprintf (model_dir, sizeof(model_dir), "players/female_chick/");
			Com_sprintf (weapon_filename, sizeof(weapon_filename), "players/female_chick/gun.mdx");
			}
			else
			{
				Com_sprintf (model_dir, sizeof(model_dir), "players/male_thug/");
				Com_sprintf (weapon_filename, sizeof(weapon_filename), "players/male_thug/gun.mdx");
			}
			Com_sprintf (skin_names, sizeof(skin_names), "001 001 001");
			Com_sprintf (variant, sizeof(variant), "0");
			CL_LoadClientModelParts (ci, model_dir, variant);
			memset (ci->weaponmodel, 0, sizeof(ci->weaponmodel));
			ci->weaponmodel[0] = re.RegisterModel (weapon_filename);
			CL_LoadClientSkins (ci, skin_names, model_dir);
		}

		// if we still don't have a skin, it means that the male model didn't have
		// it, so default to grunt
		if (!deathmatch->value && Com_ServerState() && Com_ServerState() != 4)
			return;

		// weapon file
		for (i = 0; i < num_cl_weaponmodels; i++) {
			Com_sprintf (weapon_filename, sizeof(weapon_filename), "players/%s/%s", model_name, cl_weaponmodels[i]);
			ci->weaponmodel[i] = re.RegisterModel(weapon_filename);
			if (!cl_vwep->value)
				break; // only one when vwep is off
		}
	}
	else
	{
		Com_sprintf (model_dir, sizeof(model_dir), "players/male_thug/");
				// try male
				Com_sprintf (weapon_filename, sizeof(weapon_filename), "players/male_thug/gun.mdx");
		Com_sprintf (skin_names, sizeof(skin_names), "018 016 010");
		Com_sprintf (variant, sizeof(variant), "0");
		CL_LoadClientModelParts (ci, model_dir, variant);
		memset (ci->weaponmodel, 0, sizeof(ci->weaponmodel));
				ci->weaponmodel[0] = re.RegisterModel(weapon_filename);
		CL_LoadClientSkins (ci, skin_names, model_dir);
		ci->icon = re.RegisterPic (ci->iconname);
	}
}

/*
================
CL_ParseClientinfo

Load the skin, icon, and model for a client
================
*/
void CL_ParseClientinfo (int player)
{
	char			*s;
	clientinfo_t	*ci;

	s = cl.configstrings[player+CS_PLAYERSKINS];

	ci = &cl.clientinfo[player];

	if (strlen(s))
		CL_LoadClientinfo (ci, s);
}

// entries of 0x14 bytes (CS_LIGHTFLARES strings "%i %i %f %f %f %f"), declared locally
typedef struct
{
	byte	a, b;
	short	pad;
	float	v[4];
} kp_lightflare_t;
extern kp_lightflare_t	cl_lightflare_pool[];

// entries of 0x20 bytes (CS_JUNIORS strings "%f %f %f %f %f %f %i %i"), declared locally
typedef struct
{
	float	v[6];
	float	f;
	byte	b;
	byte	pad[3];
} kp_junior_t;
extern kp_junior_t	cl_junior_pool[];

void CL_UpdateConfigString (char *s, int i)
{
	int		n, k;
	int		p, q;
	char	buf[32];

	if (i >= CS_LIGHTS && i < CS_LIGHTS+MAX_LIGHTSTYLES)
	{
		CL_SetLightstyle (i - CS_LIGHTS);
	}
	else if (i == CS_CDTRACK)
	{
		if (cl.refresh_prepped)
			CDAudio_Play (atoi(cl.configstrings[CS_CDTRACK]), true);
	}
	else if (i >= CS_MODELS && i < CS_MODELS+MAX_MODELS)
	{
		if (cl.refresh_prepped)
		{
			cl.model_draw[i-CS_MODELS] = re.RegisterModel (cl.configstrings[i]);
			if (cl.configstrings[i][0] == '*')
				cl.model_clip[i-CS_MODELS] = CM_InlineModel (cl.configstrings[i]);
			else
				cl.model_clip[i-CS_MODELS] = NULL;
		}
	}
	else if (i >= CS_SOUNDS && i < CS_SOUNDS+MAX_SOUNDS)
	{
		if (cl.refresh_prepped)
			cl.sound_precache[i-CS_SOUNDS] = S_RegisterSound (cl.configstrings[i]);
	}
	else if (i >= CS_IMAGES && i < CS_IMAGES+MAX_IMAGES)
	{
		if (cl.refresh_prepped)
			cl.image_precache[i-CS_IMAGES] = re.RegisterPic (cl.configstrings[i]);
	}
	else if (i >= CS_MODELSKINS && i < CS_MODELSKINS+MAX_MODELS)
	{
		if (cl.refresh_prepped)
		{
			n = MSG_ReadByte (&net_message);
			strncpy (buf, cl.configstrings[i] + (strlen(cl.configstrings[i]) / n - 1) * n, n);
			buf[n] = 0;
			re.RegisterModelSkin (cl.model_draw[i-CS_MODELSKINS], buf);
			strcat (buf, "p1");
			re.RegisterModelSkin (cl.model_draw[i-CS_MODELSKINS], buf);
			buf[n] = 0;
			strcat (buf, "p2");
			re.RegisterModelSkin (cl.model_draw[i-CS_MODELSKINS], buf);
		}
	}
	else if (i >= CS_PLAYERSKINS && i < CS_PLAYERSKINS+MAX_CLIENTS)
	{
		if (cl.refresh_prepped)
			CL_ParseClientinfo (i-CS_PLAYERSKINS);
	}
	else if (i >= CS_LIGHTFLARES && i < CS_LIGHTFLARES+MAX_LIGHTFLARES)
	{
		cl_num_lightflares = i - CS_LIGHTFLARES;
		k = cl_num_lightflares;
		sscanf (s, "%i %i %f %f %f %f", &p, &q, &cl_lightflare_pool[k].v[0], &cl_lightflare_pool[k].v[1], &cl_lightflare_pool[k].v[2], &cl_lightflare_pool[k].v[3]);
		cl_lightflare_pool[cl_num_lightflares].a = (byte)p;
		cl_lightflare_pool[cl_num_lightflares].b = (byte)q;
		cl_num_lightflares++;
	}
	else if (i >= CS_JUNIORS && i < CS_JUNIORS+MAX_JUNIOR_STRINGS)
	{
		k = cl_num_juniors;
		sscanf (s, "%f %f %f %f %f %f %i %i", &cl_junior_pool[k].v[0], &cl_junior_pool[k].v[1], &cl_junior_pool[k].v[2], &cl_junior_pool[k].v[3], &cl_junior_pool[k].v[4], &cl_junior_pool[k].v[5], &p, &q);
		k = cl_num_juniors;
		cl_junior_pool[k].f = (float)p;
		cl_junior_pool[k].b = (byte)q;
		cl_num_juniors++;
	}
}


/*
================
CL_ParseConfigString
================
*/
void CL_ParseConfigString (void)
{
	int		i;
	char	*s;

	i = MSG_ReadShort (&net_message);
	if (i < 0 || i >= MAX_CONFIGSTRINGS)
		Com_Error (ERR_DROP, "configstring > MAX_CONFIGSTRINGS");
	s = MSG_ReadString(&net_message);
	strcpy (cl.configstrings[i], s);

	CL_UpdateConfigString (s, i);
}

void CL_ParseConfigStringPointer (void)
{
	int		i;
	char	*s;

	typedef struct { int d[0xc200]; } csblock_t;
	csblock_t *src;
	src = (csblock_t *)MSG_ReadLong (&net_message);
	*(csblock_t *)cl.configstrings = *src;
	i = 0;
	s = cl.configstrings[0];
	do
	{
		if (strlen(s))
			CL_UpdateConfigString (s, i);
		s += MAX_QPATH;
		i++;
	}
	while ((int)s < (int)cl.configstrings[MAX_CONFIGSTRINGS]);
}


/*
=====================================================================

ACTION MESSAGES

=====================================================================
*/

/*
==================
CL_ParseStartSoundPacket
==================
*/
void CL_ParseStartSoundPacket(void)
{
    vec3_t  pos_v;
	float	*pos;
    int 	channel, ent;
    int 	sound_num;
    float 	volume;
    float 	attenuation;  
	int		flags;
	float	ofs;

	flags = MSG_ReadByte (&net_message);
	sound_num = MSG_ReadByte (&net_message);

    if (flags & SND_VOLUME)
		volume = MSG_ReadByte (&net_message) / 255.0;
	else
		volume = DEFAULT_SOUND_PACKET_VOLUME;
	
    if (flags & SND_ATTENUATION)
		attenuation = MSG_ReadByte (&net_message) / 64.0;
	else
		attenuation = DEFAULT_SOUND_PACKET_ATTENUATION;	

    if (flags & SND_OFFSET)
		ofs = MSG_ReadByte (&net_message) / 1000.0;
	else if (flags & SND_OFFSET_NEG)
	{
		ofs = MSG_ReadByte (&net_message) / 64.0;
		ofs *= -1.0;
	}
	else
		ofs = 0;

	if (flags & SND_ENT)
	{	// entity reletive
		channel = MSG_ReadShort(&net_message); 
		ent = channel>>3;
		if (ent > MAX_EDICTS)
			Com_Error (ERR_DROP,"CL_ParseStartSoundPacket: ent = %i", ent);

		channel &= 7;
	}
	else
	{
		ent = 0;
		channel = 0;
	}

	if (flags & SND_POS)
	{	// positioned in space
		MSG_ReadPos (&net_message, pos_v);
 
		pos = pos_v;
	}
	else	// use entity number
		pos = NULL;

	if (!cl.sound_precache[sound_num])
		return;

	S_StartSound (pos, ent, channel, cl.sound_precache[sound_num], volume, attenuation, ofs);
}       


void SHOWNET(char *s)
{
	if (cl_shownet->value>=2)
		Com_Printf ("%3i:%s\n", net_message.readcount-1, s);
}

/*
=====================
CL_ParseServerMessage
=====================
*/
void CL_ParseServerMessage (void)
{
	int			cmd;
	char		*s;
	int			i;

//
// if recording demos, copy the message out
//
	if (cl_shownet->value == 1)
		Com_Printf ("%i ",net_message.cursize);
	else if (cl_shownet->value >= 2)
		Com_Printf ("------------------\n");


//
// parse the message
//
	while (1)
	{
		if (net_message.readcount > net_message.cursize)
		{
			Com_Error (ERR_DROP,"CL_ParseServerMessage: Bad server message");
			break;
		}

		cmd = MSG_ReadByte (&net_message);

		if (cmd == -1)
		{
			SHOWNET("END OF MESSAGE");
			break;
		}

		if (cl_shownet->value>=2)
		{
			if (!svc_strings[cmd])
				Com_Printf ("%3i:BAD CMD %i\n", net_message.readcount-1,cmd);
			else
				SHOWNET(svc_strings[cmd]);
		}
	
	// other commands
		switch (cmd)
		{
		case svc_nop:
//			Com_Printf ("svc_nop\n");
			break;
			
		case svc_disconnect:
			Com_Error (ERR_DISCONNECT,"Server disconnected\n");
			break;

		case svc_reconnect:
			Com_Printf ("Server disconnected, reconnecting\n");
			if (cls.download) {
				//ZOID, close download
				fclose (cls.download);
				cls.download = NULL;
			}
			cls.state = ca_connecting;
			cls.connect_time = -99999;	// CL_CheckForResend() will fire immediately
			break;

		case svc_print:
			i = MSG_ReadByte (&net_message);
			if (i == PRINT_CHAT)
			{
				S_StartLocalSound ("misc/talk.wav");
				con.ormask = 128;
			}
			Com_Printf ("%s", MSG_ReadString (&net_message));
			con.ormask = 0;
			break;
			
		case svc_centerprint:
			SCR_CenterPrint (MSG_ReadString (&net_message));
			break;
			
		case svc_stufftext:
			s = MSG_ReadString (&net_message);
			Com_DPrintf ("stufftext: %s\n", s);
			Cbuf_AddText (s);
			break;
			
		case svc_serverdata:
			Cbuf_Execute ();		// make sure any stuffed commands are done
			CL_ParseServerData ();
			break;
			
		case svc_configstring:
			CL_ParseConfigString ();
			break;
			
		case svc_configstring_pointer:
			CL_ParseConfigStringPointer ();
			break;
			
		case svc_sound:
			CL_ParseStartSoundPacket();
			break;
			
		case svc_spawnbaseline:
			CL_ParseBaseline ();
			break;

		case svc_temp_entity:
			CL_ParseTEnt ();
			break;

		case svc_muzzleflash:
			CL_ParseMuzzleFlash ();
			break;

		case svc_muzzleflash2:
			CL_ParseMuzzleFlash2 ();
			break;

		case svc_muzzleflash3:
			CL_ParseMuzzleFlash3 ();
			break;

		case svc_download:
			CL_ParseDownload ();
			break;

		case svc_pushdownload:
			CL_ParsePushDownload ();
			break;

		case svc_frame:
			CL_ParseFrame ();
			break;

		case svc_inventory:
			CL_ParseInventory ();
			break;

		case svc_layout:
			s = MSG_ReadString (&net_message);
			strncpy (cl.layout, s, sizeof(cl.layout)-1);
			break;

		case svc_hud:
			scr_hud->value += 1;
			if (scr_hud->value > 2)
				scr_hud->value = 0;
			break;

		case svc_playerinfo:
		case svc_packetentities:
		case svc_deltapacketentities:
			Com_Error (ERR_DROP, "Out of place frame data");
			break;

		default:
			Com_Error (ERR_DROP,"CL_ParseServerMessage: Illegible server message\n");
			break;
		}
	}

	CL_AddNetgraph ();

	//
	// we don't know if it is ok to save a demo message until
	// after we have parsed the frame
	//
	if (cls.demorecording && !cls.demowaiting)
		CL_WriteDemoMessage ();

}


