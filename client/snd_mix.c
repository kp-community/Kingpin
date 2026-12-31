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
// snd_mix.c -- portable code to mix sounds for snd_dma.c

#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"

#define	PAINTBUFFER_SIZE	2048
portable_samplepair_t paintbuffer[PAINTBUFFER_SIZE];
static portable_samplepair_t	paintdry[PAINTBUFFER_SIZE];	// the part of paintbuffer the room reverb leaves out
int		snd_scaletable[32][256];
int 	*snd_p, snd_linear_count, snd_vol;
short	*snd_out;

#define	S_VOLUME_MAX	4		// the mixer treats a larger s_volume as this (the menu's slider stops at 1)
#define	S_ECHO_COUNT_MAX	16			// the mixer treats a larger s_reverb_count as this (the default is 4, the client sets 1 to 3)
#define	S_ECHO_DELAY_MAX	22050		// the mixer treats a larger s_reverb_delay as this many samples, 1 second at 22 kHz (the client sets 1000 to 2000)

// value kept within 0..max; a value that is not a number gives 0
static float S_Bounded (float value, float max)
{
	if (!(value > 0))
		return 0;
	return value > max ? max : value;
}

// a sample scaled by vol, where 256 is full volume; the product is taken in 64 bits so that it cannot overflow
static int S_ScaleSample (int data, int vol)
{
	return (int)(((long long)data * vol) >> 8);
}

static void S_WriteLinearBlastStereo16 (void)
{
	int		i;
	int		val;

	for (i=0 ; i<snd_linear_count ; i+=2)
	{
		val = snd_p[i]>>8;
		if (val > 0x7fff)
			snd_out[i] = 0x7fff;
		else if (val < (short)0x8000)
			snd_out[i] = (short)0x8000;
		else
			snd_out[i] = val;

		val = snd_p[i+1]>>8;
		if (val > 0x7fff)
			snd_out[i+1] = 0x7fff;
		else if (val < (short)0x8000)
			snd_out[i+1] = (short)0x8000;
		else
			snd_out[i+1] = val;
	}
}

// pbuf: the DMA buffer, 16-bit stereo (one 32-bit pair per sample frame)
void S_TransferStereo16 (uint32_t *pbuf, int endtime)
{
	int		lpos;
	int		lpaintedtime;
	
	snd_p = (int *) paintbuffer;
	lpaintedtime = paintedtime;

	while (lpaintedtime < endtime)
	{
	// handle recirculating buffer issues
		lpos = lpaintedtime & ((dma.samples>>1)-1);

		snd_out = (short *) pbuf + (lpos<<1);

		snd_linear_count = (dma.samples>>1) - lpos;
		if (lpaintedtime + snd_linear_count > endtime)
			snd_linear_count = endtime - lpaintedtime;

		snd_linear_count <<= 1;

	// write a linear blast of samples
		S_WriteLinearBlastStereo16 ();

		snd_p += snd_linear_count;
		lpaintedtime += (snd_linear_count>>1);
	}
}

/*
===================
S_TransferPaintBuffer

Adds the room reverb to the painted block up to endtime and writes the block to the device's buffer in the device's
format. dry is the part of the block the reverb leaves out (NULL: none).
===================
*/
void S_TransferPaintBuffer(int endtime, const portable_samplepair_t *dry)
{
	int 	out_idx;
	int 	count;
	int 	out_mask;
	int 	*p;
	int 	step;
	int		val;
	uint32_t	*pbuf;

	pbuf = (uint32_t *)dma.buffer;

	if (s_testsound->value)
	{
		int		i;
		int		count;

		// write a fixed sine wave
		count = (endtime - paintedtime);
		for (i=0 ; i<count ; i++)
			paintbuffer[i].left = paintbuffer[i].right = sin((paintedtime+i)*0.1)*20000*256;
		dry = NULL;		// the test tone replaced the whole block, so the reverb leaves none of it out
	}

	S_ReverbProcess (paintbuffer, dry, endtime - paintedtime);

	if (dma.samplebits == 16 && dma.channels == 2)
	{	// optimized case
		S_TransferStereo16 (pbuf, endtime);
	}
	else
	{	// general case
		p = (int *) paintbuffer;
		count = (endtime - paintedtime) * dma.channels;
		out_mask = dma.samples - 1; 
		out_idx = paintedtime * dma.channels & out_mask;
		step = 3 - dma.channels;

		if (dma.samplebits == 16)
		{
			short *out = (short *) pbuf;
			while (count--)
			{
				val = *p >> 8;
				p+= step;
				if (val > 0x7fff)
					val = 0x7fff;
				else if (val < (short)0x8000)
					val = (short)0x8000;
				out[out_idx] = val;
				out_idx = (out_idx + 1) & out_mask;
			}
		}
		else if (dma.samplebits == 8)
		{
			unsigned char *out = (unsigned char *) pbuf;
			while (count--)
			{
				val = *p >> 8;
				p+= step;
				if (val > 0x7fff)
					val = 0x7fff;
				else if (val < (short)0x8000)
					val = (short)0x8000;
				out[out_idx] = (val>>8) + 128;
				out_idx = (out_idx + 1) & out_mask;
			}
		}
	}
}


/*
===============================================================================

CHANNEL MIXING

===============================================================================
*/

void S_PaintChannelFrom8 (channel_t *ch, sfxcache_t *sc, int endtime, int offset);
void S_PaintChannelFrom16 (channel_t *ch, sfxcache_t *sc, int endtime, int offset);
void S_PaintChannelFromStereo16 (channel_t *ch, sfxcache_t *sc, int count, int offset);


// the echoes of s_reverb_test are for the listener's own mono 16-bit sounds
static qboolean S_EchoChannel (const channel_t *ch)
{
	const sfxcache_t	*sc = ch->sfx ? ch->sfx->cache : NULL;

	return s_reverb_test->value && s_khz->value == 22 && ch->entnum == cl.playernum+1 && sc && !sc->stereo && sc->width == 2;
}

// how many times an echoing sound plays (the first is the sound itself), from 0 to S_ECHO_COUNT_MAX
static int S_EchoCount (void)
{
	return (int)S_Bounded (s_reverb_count->value, S_ECHO_COUNT_MAX);
}

// the samples between one play of an echoing sound and the next, from 0 to S_ECHO_DELAY_MAX
static int S_EchoDelay (void)
{
	return (int)S_Bounded (s_reverb_delay->value, S_ECHO_DELAY_MAX);
}

// starts a block of count samples: paintbuffer gets the music stream, then silence. The music also goes into paintdry,
// so the room reverb can leave it out. Returns whether the block has any music
static qboolean S_PaintStream (int count)
{
	int		i, streamed;	// streamed: how many of the block's samples the music stream has

	streamed = s_rawend - paintedtime;
	if (streamed > count)
		streamed = count;
	if (streamed < 0)
		streamed = 0;
	for (i = 0 ; i < streamed ; i++)
		paintbuffer[i] = paintdry[i] = s_rawsamples[(paintedtime + i) & (MAX_RAW_SAMPLES-1)];
	memset (paintbuffer + streamed, 0, (count - streamed) * sizeof(paintbuffer[0]));
	if (!streamed)
		return false;
	memset (paintdry + streamed, 0, (count - streamed) * sizeof(paintdry[0]));
	return true;
}

void S_PaintChannels(int endtime)
{
	int 	i;
	int 	end;
	channel_t *ch;
	sfxcache_t	*sc;
	int		ltime, count;
	int		echo_tail;		// how long, in samples, an echoing channel is kept after its sound ends
	playsound_t	*ps;
	const portable_samplepair_t	*dry;		// the part of the block the reverb leaves out (NULL: none)

	echo_tail = S_EchoCount () * S_EchoDelay ();
	snd_vol = S_Bounded (s_volume->value, S_VOLUME_MAX)*256;
	if (CL_DemoStopped ())
		snd_vol = 0;		// a demo that is stopped is silent, a fast one quieter
	else if (CL_DemoSpeed () > 1)
		snd_vol = (int)(snd_vol / CL_DemoSpeed () * 1.41f);

//Com_Printf ("%i to %i\n", paintedtime, endtime);
	while (paintedtime < endtime)
	{
	// if paintbuffer is smaller than DMA buffer
		end = endtime;
		if (endtime - paintedtime > PAINTBUFFER_SIZE)
			end = paintedtime + PAINTBUFFER_SIZE;

		// start any playsounds
		while (1)
		{
			ps = s_pendingplays.next;
			if (ps == &s_pendingplays)
				break;	// no more pending sounds
			if (ps->begin <= paintedtime)
			{
				S_IssuePlaysound (ps);
				continue;
			}

			if (ps->begin < end)
				end = ps->begin;		// stop here
			break;
		}
		end = S_SetBlockStart (end);	// set starts due now; a later one that cuts a stock channel ends the block there

		dry = S_PaintStream (end - paintedtime) ? paintdry : NULL;

	// paint in the channels.
		ch = channels;
		for (i=0; i<MAX_CHANNELS ; i++, ch++)
		{
			ltime = paintedtime;
		
			while (ltime < end)
			{
				if (!ch->sfx || (!ch->leftvol && !ch->rightvol) )
					break;

				// max painting is to the end of the buffer
				count = end - ltime;

				// might be stopped by running out of data
				if (S_EchoChannel (ch))
				{
					if (echo_tail - ltime + ch->end < count)
						count = echo_tail - ltime + ch->end;
				}
				else if (ch->end - ltime < count)
					count = ch->end - ltime;
		
				sc = S_LoadSound (ch->sfx);
				if (!sc)
					break;

				if (count > 0 && ch->sfx)
				{	
					if (sc->stereo)
						S_PaintChannelFromStereo16 (ch, sc, count, ltime - paintedtime);
					else if (sc->width == 1)
						S_PaintChannelFrom8(ch, sc, count, ltime - paintedtime);
					else
						S_PaintChannelFrom16(ch, sc, count, ltime - paintedtime);
	
					ltime += count;
				}

			// if at end of loop, restart
				if (ltime >= ch->end)
				{
					if (ch->autosound)
					{	// autolooping sounds always go back to start
						ch->pos = 0;
						ch->end = ltime + sc->length;
					}
					else if (sc->loopstart >= 0)
					{
						ch->pos = sc->loopstart;
						ch->end = ltime + sc->length - ch->pos;
					}
					else				
					{	// channel just stopped
						if (S_EchoChannel (ch))
						{
							if (ltime >= echo_tail + ch->end)
							{
								if (ch->sfx->kp_scale != 0.0f && ch->sfx->kp_scale != 1.0)
								{
									Z_Free (ch->sfx->cache);
									Z_Free (ch->sfx);
								}
								ch->sfx = NULL;
							}
						}
						else
						{
							if (ch->sfx->kp_scale != 0.0f && ch->sfx->kp_scale != 1.0)
							{
								Z_Free (ch->sfx->cache);
								Z_Free (ch->sfx);
							}
							ch->sfx = NULL;
						}
					}
				}
			}
															  
		}

		S_SetPaint (end);		// the set voices (their own pool, after the stock channels)

	// transfer out according to DMA format
		if (s_capturing)
			S_CaptureWrite (paintbuffer, end - paintedtime);
		S_TransferPaintBuffer(end, dry);
		paintedtime = end;
	}
}

void S_InitScaletable (void)
{
	int		i, j;
	int		scale;

	s_volume->modified = false;
	for (i=0 ; i<32 ; i++)
	{
		scale = i * 8 * 256 * S_Bounded (s_volume->value, S_VOLUME_MAX);
		for (j=0 ; j<256 ; j++)
			snd_scaletable[i][j] = ((signed char)j) * scale;
	}
}


void S_PaintChannelFrom8 (channel_t *ch, sfxcache_t *sc, int count, int offset)
{
	int 	data;
	int		*lscale, *rscale;
	unsigned char *sfx;
	int		i;
	portable_samplepair_t	*samp;

	if (ch->leftvol > 255)
		ch->leftvol = 255;
	if (ch->rightvol > 255)
		ch->rightvol = 255;
		
	// the row is leftvol >> 3, as in Kingpin 1.21 (Quake II 3.19 had >> 11: row 0 for every volume, 8-bit
	// sounds silent). snd_setplay.c's set paint function copies this line.
	lscale = snd_scaletable[ ch->leftvol >> 3];
	rscale = snd_scaletable[ ch->rightvol >> 3];
	sfx = (unsigned char *)sc->data + ch->pos;

	samp = &paintbuffer[offset];

	for (i=0 ; i<count ; i++, samp++)
	{
		data = sfx[i];
		samp->left += lscale[data];
		samp->right += rscale[data];
	}
	
	ch->pos += count;
}

void S_PaintChannelFrom16 (channel_t *ch, sfxcache_t *sc, int count, int offset)
{
	int data;
	int left, right;
	int leftvol, rightvol;
	signed short *sfx;
	portable_samplepair_t	*samp;
	int i, j, aoff, echoes, delay;
	float scale;

	if (S_EchoChannel (ch))
	{
		echoes = S_EchoCount ();
		delay = S_EchoDelay ();
		scale = 1;
		for (i=0 ; i<echoes ; i++)
		{
			aoff = delay * i;
			if (ch->pos >= aoff && ch->pos < ch->end + aoff)
			{
				leftvol = (int)(ch->leftvol*snd_vol * scale);
				rightvol = (int)(ch->rightvol*snd_vol * scale);
				sfx = (signed short *)sc->data + ch->pos - aoff;
				samp = &paintbuffer[offset];

				for (j=0 ; j<count ; j++, samp++)
				{
					if (ch->pos + j >= aoff + sc->length)
						break;
					data = sfx[j];
					left = S_ScaleSample (data, leftvol);
					right = S_ScaleSample (data, rightvol);
					samp->left += left;
					samp->right += right;
				}
			}
			scale *= S_Bounded (s_reverb_volscale->value, 1);
		}
	}
	else
	{
		leftvol = ch->leftvol*snd_vol;
	rightvol = ch->rightvol*snd_vol;
	sfx = (signed short *)sc->data + ch->pos;

	samp = &paintbuffer[offset];
	for (i=0 ; i<count ; i++, samp++)
	{
		data = *sfx++;
		left = S_ScaleSample (data, leftvol);
		right = S_ScaleSample (data, rightvol);
		samp->left += left;
		samp->right += right;
	}
	}
	ch->pos += count;
}

/*
a stereo 16-bit sound. The listener's own sounds (full volume, S_Spatialize) and unattenuated ones
(ATTN_NONE: dist_mult 0, not an entity loop sound) keep their two channels; a positional sound is mixed down to mono, (L + R) / 2, and
spatialized like any other.
*/
void S_PaintChannelFromStereo16 (channel_t *ch, sfxcache_t *sc, int count, int offset)
{
	int		leftvol, rightvol, i, data;
	short	*sfx;
	portable_samplepair_t	*samp;

	leftvol = ch->leftvol*snd_vol;
	rightvol = ch->rightvol*snd_vol;
	sfx = (short *)sc->data + ch->pos * 2;
	samp = &paintbuffer[offset];
	if (ch->entnum == cl.playernum+1 || (!ch->autosound && ch->dist_mult == 0))
	{
		for (i=0 ; i<count ; i++, samp++, sfx += 2)
		{
			samp->left += S_ScaleSample (sfx[0], leftvol);
			samp->right += S_ScaleSample (sfx[1], rightvol);
		}
	}
	else
	{
		for (i=0 ; i<count ; i++, samp++, sfx += 2)
		{
			data = (sfx[0] + sfx[1]) >> 1;
			samp->left += S_ScaleSample (data, leftvol);
			samp->right += S_ScaleSample (data, rightvol);
		}
	}
	ch->pos += count;
}
