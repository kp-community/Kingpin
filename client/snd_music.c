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
snd_music.c: CD tracks as Ogg Vorbis files.

When the server asks for CD track N (configstring CS_CDTRACK, or the `cd` / `ogg` commands), CDAudio_Play first asks S_MusicPlay: it plays
music/TrackNN.ogg or music/NN.ogg (two digits) from the game directories, ranked as every other replacement (a file in a higher-priority game
directory wins whatever its name; at the same rank TrackNN.ogg wins), and only when neither exists the CD code runs as it always did. The
file is decoded as the mixer needs it (stb_vorbis through snd_codec.c), resampled to the mixer rate with the band-limited resampler and written
into the raw-sample stream the mixer copies into its paint buffer (the path cinematics use), scaled by ogg_volume.

Looping is the CD code's: a looping track repeats cd_loopcount times, then cd_looptrack loops for ever (CDAudio_MessageHandler). The track
is decoded again from the start through the same resampler, so the loop is gapless.

Cvars (the names Yamagi Quake II uses): ogg_enable (1), ogg_volume (0.7), ogg_pausewithgame (0). Command: ogg play|loop N, stop, pause, resume,
info; the `cd` command's play / loop / stop / pause / resume / info act on the music when an Ogg track is playing or exists for the track.
*/

#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"
#include "snd_codec.h"

cvar_t	*ogg_enable;
cvar_t	*ogg_volume;
cvar_t	*ogg_pausewithgame;

#define MUS_CHUNK	1024		// frames decoded / resampled at a time

static struct
{
	byte			*file;			// the whole file (Z_Malloc'ed by FS_LoadFile)
	snd_ogg_t		*ogg;
	snd_resampler_t	rs;
	qboolean		rs_valid;
	int				channels, rate, frames;
	char			name[MAX_QPATH];
	int				track;			// the CD track number it stands for
	qboolean		looping;
	int				loopcounter;	// times the track has finished (cd_loopcount)
	qboolean		paused;
	qboolean		ending;			// decoded to the end, not looping: the resampler's tail is drained, then it stops
	int				want_track;		// the last request (to start again when ogg_enable goes back to 1)
	qboolean		want_loop;
	float			in[MUS_CHUNK * 2], out[MUS_CHUNK * 2];
} mus;

static void S_MusicClose (void)
{
	if (mus.ogg)
		SND_OggClose (mus.ogg);
	if (mus.file)
		FS_FreeFile (mus.file);
	if (mus.rs_valid)
		SND_RsFree (&mus.rs);
	mus.ogg = NULL;
	mus.file = NULL;
	mus.rs_valid = false;
	mus.name[0] = 0;
	mus.paused = false;
	mus.ending = false;
}

void S_MusicStop (void)
{
	S_MusicClose ();
	mus.track = 0;
}

/*
The file for CD track N: music/TrackNN.ogg or music/NN.ogg, the one from the higher-priority game directory (a mod's own music beats main's
under either name), TrackNN.ogg at the same rank. Empty name: neither exists.
*/
static void S_MusicFind (int track, char *name, int size)
{
	char	a[MAX_QPATH], b[MAX_QPATH];
	int		ra, rb;

	Com_sprintf (a, sizeof(a), "music/Track%02i.ogg", track);
	Com_sprintf (b, sizeof(b), "music/%02i.ogg", track);
	ra = FS_FileGamedir (a);
	rb = FS_FileGamedir (b);
	name[0] = 0;
	if (ra >= 0 && ra >= rb)
		Com_sprintf (name, size, "%s", a);
	else if (rb >= 0)
		Com_sprintf (name, size, "%s", b);
}

// opens NAME for TRACK; false (with the one console line) when it cannot be played
static qboolean S_MusicOpen (char *name, int track)
{
	const char	*why;
	int			len;
	byte		*data;

	S_MusicClose ();
	len = FS_LoadFile (name, (void **)&data);
	if (!data)
	{
		Com_Printf ("%s: rejected: cannot be read\n", name);
		return false;
	}
	why = SND_OggOpen (data, len, &mus.ogg, &mus.channels, &mus.rate, &mus.frames);
	if (why)
	{
		Com_Printf ("%s: rejected: %s\n", name, why);
		FS_FreeFile (data);
		mus.ogg = NULL;
		return false;
	}
	mus.file = data;
	mus.track = track;
	Com_sprintf (mus.name, sizeof(mus.name), "%s", name);
	Com_DPrintf ("music: %s for CD track %i (%i Hz, %s, %.1f s)\n", name, track, mus.rate, mus.channels == 2 ? "stereo" : "mono",
		(double)mus.frames / mus.rate);
	return true;
}

/*
CDAudio_Play's first step. True: an Ogg track plays (or keeps playing), the CD stays silent. False: no Ogg music for this track, the CD
code runs as before.
*/
qboolean S_MusicPlay (int track, qboolean looping)
{
	char	name[MAX_QPATH];

	mus.want_track = track;
	mus.want_loop = looping;
	if (!ogg_enable || !ogg_enable->value)
	{
		S_MusicStop ();
		return false;
	}
	if (track < 1)
	{
		S_MusicStop ();		// track 0: no music (as the CD code)
		return false;
	}
	if (mus.ogg && mus.track == track && !mus.ending)
	{
		mus.looping = looping;	// already playing this track: carry on (the CD code returns too)
		mus.paused = false;
		return true;
	}
	S_MusicFind (track, name, sizeof(name));
	if (!name[0])
	{
		S_MusicStop ();
		if (FS_HasFiles ("music/", ".ogg"))
			Com_Printf ("music: no music/Track%02i.ogg or music/%02i.ogg for CD track %i\n", track, track, track);
		return false;
	}
	if (!S_MusicOpen (name, track))
	{
		S_MusicStop ();
		return false;
	}
	mus.looping = looping;
	mus.loopcounter = 0;
	return true;
}

// the end of the file: loop as the CD code does, or let the tail play out
static void S_MusicEnd (void)
{
	char	name[MAX_QPATH];
	int		next;

	if (!mus.looping)
	{
		SND_RsFlush (&mus.rs);
		mus.ending = true;
		return;
	}
	next = mus.track;
	if (++mus.loopcounter >= Cvar_Get ("cd_loopcount", "4", 0)->value)
		next = (int)Cvar_Get ("cd_looptrack", "6", 0)->value;
	if (next == mus.track)
	{
		if (!SND_OggRewind (mus.ogg))
		{
			Com_Printf ("%s: cannot rewind; music stopped\n", mus.name);
			S_MusicStop ();
		}
		return;
	}
	// the CD code switches to cd_looptrack for good (looping); without a file for it the music ends
	S_MusicFind (next, name, sizeof(name));
	if (!name[0] || !S_MusicOpen (name, next))
	{
		if (!name[0])
			Com_Printf ("music: no music/Track%02i.ogg or music/%02i.ogg for cd_looptrack %i; music stopped\n", next, next, next);
		S_MusicStop ();
		return;
	}
	mus.looping = true;
	mus.loopcounter = -1000000;		// cd_looptrack loops for ever
}

/*
S_Update_: put music into the raw-sample stream up to ENDTIME (what this mix will paint). Called once a mix, after the device clock.
*/
void S_MusicFill (int endtime)
{
	int		n, i, c, lim;
	float	vol, l, r;

	if (!mus.ogg)
		return;
	if (mus.paused || (ogg_pausewithgame->value && cl_paused->value))
		return;
	if (!mus.rs_valid || mus.rs.outrate != dma.speed || mus.rs.inrate != mus.rate || mus.rs.channels != mus.channels)
	{
		if (mus.rs_valid)
			SND_RsFree (&mus.rs);
		SND_RsInit (&mus.rs, mus.channels, mus.rate, dma.speed);
		mus.rs_valid = true;
	}
	if (s_rawend < paintedtime)
		s_rawend = paintedtime;
	lim = paintedtime + MAX_RAW_SAMPLES - 1;
	if (endtime > lim)
		endtime = lim;
	vol = ogg_volume->value < 0 ? 0 : ogg_volume->value;

	while (s_rawend < endtime)
	{
		if (SND_RsAvail (&mus.rs) <= 0)
		{
			if (mus.ending)
			{
				S_MusicStop ();
				return;
			}
			n = SND_OggRead (mus.ogg, mus.in, MUS_CHUNK);
			if (n < 0 || (n == 0 && SND_OggTell (mus.ogg) < mus.frames))
			{
				Com_Printf ("%s: rejected: decoding stopped at sample frame %i of %i (corrupt or truncated); music stopped\n", mus.name,
					SND_OggTell (mus.ogg), mus.frames);
				S_MusicStop ();
				return;
			}
			if (n == 0)
			{
				S_MusicEnd ();
				if (!mus.ogg)
					return;
				if (mus.rs.inrate != mus.rate || mus.rs.channels != mus.channels)
					return;		// cd_looptrack has another format: the next mix sets the resampler up again
				continue;
			}
			SND_RsPush (&mus.rs, mus.in, n);
			continue;
		}
		n = endtime - s_rawend;
		if (n > MUS_CHUNK)
			n = MUS_CHUNK;
		n = SND_RsPull (&mus.rs, mus.out, n);
		for (i = 0; i < n; i++)
		{
			c = s_rawend & (MAX_RAW_SAMPLES - 1);
			l = mus.out[i * mus.channels] * vol;
			r = mus.channels == 2 ? mus.out[i * 2 + 1] * vol : l;
			l = l > 1 ? 1 : l < -1 ? -1 : l;
			r = r > 1 ? 1 : r < -1 ? -1 : r;
			s_rawsamples[c].left = (int)(l * 32767.0f) * 256;
			s_rawsamples[c].right = (int)(r * 32767.0f) * 256;
			s_rawend++;
		}
	}
}

// once a frame (CL_Frame): ogg_enable switched off stops the music, switched on starts the last requested track again
void S_MusicUpdate (void)
{
	static int	was = -1;
	int			now = ogg_enable->value != 0;

	if (was != -1 && now != was)
	{
		if (!now)
			S_MusicStop ();
		else if (mus.want_track > 0)
			CDAudio_Play (mus.want_track, mus.want_loop);
	}
	was = now;
}

/*
The music part of the `cd` and `ogg` commands. True: handled (the CD code does nothing more).
*/
qboolean S_MusicCommand (char *command, char *arg)
{
	char	name[MAX_QPATH];
	int		t;

	if (!Q_strcasecmp (command, "play") || !Q_strcasecmp (command, "loop"))
	{
		t = atoi (arg);
		S_MusicFind (t, name, sizeof(name));
		if (!name[0] || !ogg_enable->value)
			return false;
		if (mus.ogg && mus.track == t)
			S_MusicStop ();		// an explicit command starts the track from the beginning
		CDAudio_Play (t, !Q_strcasecmp (command, "loop"));
		return true;
	}
	if (!mus.ogg)
		return false;
	if (!Q_strcasecmp (command, "stop"))
		CDAudio_Stop ();
	else if (!Q_strcasecmp (command, "pause"))
		mus.paused = true;
	else if (!Q_strcasecmp (command, "resume"))
		mus.paused = false;
	else if (!Q_strcasecmp (command, "info"))
		Com_Printf ("%s %s track %i: %s, %i Hz, %s, %i of %i sample frames\n", mus.paused ? "Paused" : "Currently",
			mus.looping ? "looping" : "playing", mus.track, mus.name, mus.rate, mus.channels == 2 ? "stereo" : "mono", SND_OggTell (mus.ogg), mus.frames);
	else
		return false;
	return true;
}

static void S_Ogg_f (void)
{
	char	*cmd = Cmd_Argv (1);

	if (Cmd_Argc () < 2)
	{
		Com_Printf ("usage: ogg play N | loop N | stop | pause | resume | info\n");
		return;
	}
	if (S_MusicCommand (cmd, Cmd_Argv (2)))
		return;
	if (!Q_strcasecmp (cmd, "play") || !Q_strcasecmp (cmd, "loop"))
		Com_Printf ("no music/Track%02i.ogg or music/%02i.ogg%s\n", atoi (Cmd_Argv (2)), atoi (Cmd_Argv (2)), ogg_enable->value ? "" : " (ogg_enable is 0)");
	else if (!Q_strcasecmp (cmd, "info") || !Q_strcasecmp (cmd, "stop") || !Q_strcasecmp (cmd, "pause") || !Q_strcasecmp (cmd, "resume"))
		Com_Printf ("no Ogg music playing\n");
	else
		Com_Printf ("usage: ogg play N | loop N | stop | pause | resume | info\n");
}

void S_MusicInit (void)
{
	ogg_enable = Cvar_Get ("ogg_enable", "1", CVAR_ARCHIVE);
	ogg_volume = Cvar_Get ("ogg_volume", "0.7", CVAR_ARCHIVE);
	ogg_pausewithgame = Cvar_Get ("ogg_pausewithgame", "0", CVAR_ARCHIVE);
	Cmd_AddCommand ("ogg", S_Ogg_f);
}
