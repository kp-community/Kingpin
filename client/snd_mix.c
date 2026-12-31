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
#include "../game/kp_sound.h"		// KP_SOUND_DRY_MAX: a dry share is out of it

#define	PAINTBUFFER_SIZE	2048
portable_samplepair_t paintbuffer[PAINTBUFFER_SIZE];
static portable_samplepair_t	paintdry[PAINTBUFFER_SIZE];	// the part of paintbuffer the room reverb leaves out
static int		s_blocksize;		// the samples of the block being painted
static qboolean	s_dryused;			// paintdry holds this block's dry part: the music's, or a voice's dry share
int		snd_scaletable[32][256];
int 	*snd_p, snd_linear_count, snd_vol;
short	*snd_out;

#define	S_VOLUME_MAX	4		// the mixer treats a larger s_volume as this (the menu's slider stops at 1)
#define	S_ECHO_COUNT_MAX	16			// the mixer treats a larger s_reverb_count as this (the default is 4, the client sets 1 to 3)
#define	S_ECHO_DELAY_MAX	22050		// the mixer treats a larger s_reverb_delay as this many samples, 1 second at 22 kHz (the client sets 1000 to 2000)
#define	S_GAIN_ONE			65536		// a voice's gain (snd_voice_t.gq) of 1, Q16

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
// so the room reverb can leave it out
static void S_PaintStream (int count)
{
	int		i, streamed;	// streamed: how many of the block's samples the music stream has

	s_blocksize = count;
	streamed = s_rawend - paintedtime;
	if (streamed > count)
		streamed = count;
	if (streamed < 0)
		streamed = 0;
	for (i = 0 ; i < streamed ; i++)
		paintbuffer[i] = paintdry[i] = s_rawsamples[(paintedtime + i) & (MAX_RAW_SAMPLES-1)];
	memset (paintbuffer + streamed, 0, (count - streamed) * sizeof(paintbuffer[0]));
	s_dryused = streamed > 0;
	if (s_dryused)
		memset (paintdry + streamed, 0, (count - streamed) * sizeof(paintdry[0]));
}

// the pair of paintdry for the block's sample at offset; the first voice with a dry share in a block that has no music
// clears paintdry first
static portable_samplepair_t *S_DryAt (int offset)
{
	if (!s_dryused)
	{
		memset (paintdry, 0, s_blocksize * sizeof(paintdry[0]));
		s_dryused = true;
	}
	return &paintdry[offset];
}

/*
paints count samples of a stock channel from paintbuffer[offset]: a neutral voice, and any voice the echoes of
s_reverb_test take, through the 1999 paints; any other through S_PaintVoice, at unity gain. Returns the samples painted,
fewer than count when the voice reached its sound's end sooner
*/
static int S_PaintChannelBlock (channel_t *ch, sfxcache_t *sc, int count, int offset)
{
	snd_voice_t	*v = &ch->voice;
	int			left;

	if (S_EchoChannel (ch) || SndDsp_Neutral (v))
	{
		if (sc->stereo)
			S_PaintChannelFromStereo16 (ch, sc, count, offset);
		else if (sc->width == 1)
			S_PaintChannelFrom8 (ch, sc, count, offset);
		else
			S_PaintChannelFrom16 (ch, sc, count, offset);
		return count;
	}
	if (!v->gq)
		v->gq = S_GAIN_ONE;		// a record of zeros has gain 0; a stock voice plays at its channel's volume
	S_PaintVoice (ch, sc, count, offset, ch->autosound ? 0 : sc->loopstart);
	if (v->rel_len && v->rel_left <= 0)
		ch->leftvol = ch->rightvol = 0;		// released: silent until S_AddLoopSounds frees the channel
	left = ch->end - paintedtime - offset;
	return left < count ? left : count;
}

static int S_VoiceSamplesLeft (const snd_voice_t *v, int length, int base);

// restarts a looping voice at loopstart. A pitched voice wraps its 32.32 position across the loop so its fractional
// phase and overshoot are kept; a neutral voice keeps the 1999 integer wrap
static void S_LoopWrap (channel_t *ch, const sfxcache_t *sc, int ltime, int loopstart)
{
	snd_voice_t	*v = &ch->voice;

	if (v->pitched && loopstart >= 0 && loopstart < sc->length)
	{
		uint64_t	end = (uint64_t)sc->length << 32;
		uint64_t	loop_len = (uint64_t)(sc->length - loopstart) << 32;

		if (v->fpos >= end)
			v->fpos = ((uint64_t)loopstart << 32) + (v->fpos - end) % loop_len;
		else
			v->fpos = (uint64_t)loopstart << 32;
		ch->pos = (int)(v->fpos >> 32);
		ch->end = ltime + S_VoiceSamplesLeft (v, sc->length, ltime);
		return;
	}
	ch->pos = loopstart;
	ch->end = ltime + sc->length - ch->pos;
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

		S_PaintStream (end - paintedtime);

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
					ltime += S_PaintChannelBlock (ch, sc, count, ltime - paintedtime);

			// if at end of loop, restart
				if (ltime >= ch->end)
				{
					if (ch->autosound)
						S_LoopWrap (ch, sc, ltime, 0);
					else if (sc->loopstart >= 0)
						S_LoopWrap (ch, sc, ltime, sc->loopstart);
					else				
					{	// channel just stopped
						if (S_EchoChannel (ch))
						{
							if (ltime >= echo_tail + ch->end)
							{
								S_FreePitchCopy (ch->sfx);
								ch->sfx = NULL;
							}
						}
						else
						{
							S_FreePitchCopy (ch->sfx);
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
		S_TransferPaintBuffer(end, s_dryused ? paintdry : NULL);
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
		S_PaintAdd (samp, lscale[data], rscale[data]);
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
					S_PaintAdd (samp, left, right);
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
		S_PaintAdd (samp, left, right);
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
			S_PaintAdd (samp, S_ScaleSample (sfx[0], leftvol), S_ScaleSample (sfx[1], rightvol));
		}
	}
	else
	{
		for (i=0 ; i<count ; i++, samp++, sfx += 2)
		{
			data = (sfx[0] + sfx[1]) >> 1;
			S_PaintAdd (samp, S_ScaleSample (data, leftvol), S_ScaleSample (data, rightvol));
		}
	}
	ch->pos += count;
}

/*
===============================================================================

THE GENERAL PAINT: a voice that is not neutral (SndDsp_Neutral), of either pool

===============================================================================
*/

// a rate of 0 (or not a finite number) is as recorded
static float S_Rate (float pitch)
{
	return isfinite (pitch) && pitch > 0 ? pitch : 1;
}

static int S_Round (float f)
{
	return (int)floor (f + 0.5f);
}

// starts a voice's block of count samples: its position goes on in 32.32 from ch->pos (where the 1999 paints or a loop
// left it), and its step, filter and dry share move to the frame's targets. The step is its own rate times Doppler's
static void S_VoiceBlock (channel_t *ch, int count)
{
	snd_voice_t					*v = &ch->voice;
	const snd_voicetargets_t	*t = &v->targets;
	uint64_t					step;

	if (!v->pitched)
	{
		v->pitched = 1;
		v->step = v->step_target = SND_POS_ONE;
		v->fpos = (uint64_t)ch->pos << 32;
	}
	else if ((v->fpos >> 32) != (uint64_t)ch->pos)
		v->fpos = (uint64_t)ch->pos << 32;
	step = SndDsp_Step (S_Rate (v->pitch) * S_Rate (t->pitch));
	if (step != v->step_target)
	{
		v->step_target = step;
		v->step_ramp = count;
	}
	SndDsp_FilterTarget (&v->filter, dma.speed, t->cutoff, 1 - t->loss);
	SndDsp_FilterBlock (&v->filter, count);
	v->dry = t->dry < 0 ? 0 : t->dry > KP_SOUND_DRY_MAX ? KP_SOUND_DRY_MAX : t->dry;
}

// the voice's sample at its position through its filter, past its end reading on from loop (-1: none); a positional
// stereo sound is mixed down to mono
static void S_VoiceRead (snd_voice_t *v, const sfxcache_t *sc, int loop, qboolean own, int *l, int *r)
{
	qboolean	split = sc->stereo && own;		// the left and the right side differ
	float		fl, fr;

	if (sc->stereo)
	{
		SndDsp_ReadStereo ((const short *)sc->data, sc->length, loop, v->fpos, l, r);
		if (!own)
			*l = *r = (*l + *r) >> 1;
	}
	else
		*l = *r = SndDsp_ReadMono (sc->data, sc->width, sc->length, loop, v->fpos);
	if (!v->filter.active)
		return;
	fl = (float)*l;
	fr = (float)*r;
	SndDsp_FilterSample (&v->filter, &fl, split ? &fr : NULL);
	*l = S_Round (fl);
	*r = split ? S_Round (fr) : *l;
}

// moves the voice's position one sample on, and its step one sample along the pitch ramp
static void S_VoiceStep (snd_voice_t *v)
{
	v->fpos += v->step;
	if (v->step_ramp)
	{
		v->step = (uint64_t)((int64_t)v->step + ((int64_t)v->step_target - (int64_t)v->step) / v->step_ramp);
		v->step_ramp--;
	}
}

// the samples until the voice's position passes its sound's end, at its current step, capped so base + result fits int
static int S_VoiceSamplesLeft (const snd_voice_t *v, int length, int base)
{
	uint64_t	end, left, cap;

	if (length <= 0 || !v->step || base >= INT_MAX)
		return 0;
	end = (uint64_t)length << 32;
	if (v->fpos >= end)
		return 0;
	left = (end - v->fpos + v->step - 1) / v->step;
	cap = (uint64_t)INT_MAX - (base > 0 ? (uint64_t)base : 0);
	return left > cap ? (int)cap : (int)left;
}

// a voice back at the rate as recorded, with nothing else to do, leaves the 32.32 position (any fraction of a sample is
// dropped): the 1999 paints take it on from ch->pos
static void S_VoiceSettle (snd_voice_t *v)
{
	if (v->step != SND_POS_ONE || v->step_ramp)
		return;
	v->pitched = 0;
	if (SndDsp_Neutral (v))
		v->fpos = v->step = v->step_target = 0;
	else
		v->pitched = 1;		// a filter, a dry share or a ramp still needs the general paint
}

void S_VoiceStart (channel_t *ch, const sfxcache_t *sc, int start)
{
	snd_voice_t	*v = &ch->voice;

	if (SndDsp_Neutral (v))
		return;
	v->pitched = 1;
	v->fpos = (uint64_t)ch->pos << 32;
	v->step = v->step_target = SndDsp_Step (S_Rate (v->pitch) * S_Rate (v->targets.pitch));
	v->step_ramp = 0;
	SndDsp_FilterTarget (&v->filter, dma.speed, v->targets.cutoff, 1 - v->targets.loss);
	SndDsp_FilterBlock (&v->filter, 0);		// at its targets now
	ch->end = start + S_VoiceSamplesLeft (v, sc->length, start);
}

/*
S_PaintVoice

paints count samples of a voice from paintbuffer[offset], up to its sound's end or its release's: the core's read at
the 32.32 position, the filter, the gain ramp and release, then the 1999 integer gain; a dry share also goes into
paintdry. Afterwards ch->pos and ch->end follow the position. loop is the sample its sound wraps to (-1: none)
*/
void S_PaintVoice (channel_t *ch, sfxcache_t *sc, int count, int offset, int loop)
{
	snd_voice_t	*v = &ch->voice;
	portable_samplepair_t	*samp = &paintbuffer[offset];
	uint64_t	end = (uint64_t)sc->length << 32;
	int			i, lv, rv, l, r, left, right;
	qboolean	own;
	long long	g;

	S_VoiceBlock (ch, count);
	lv = ch->leftvol*snd_vol;
	rv = ch->rightvol*snd_vol;
	own = ch->entnum == cl.playernum+1 || (!ch->autosound && ch->dist_mult == 0);
	for (i = 0; i < count && v->fpos < end; i++, samp++)
	{
		if (v->gramp)
		{
			v->gq += (v->gq_target - v->gq) / v->gramp;
			v->gramp--;
		}
		g = v->gq;
		if (v->rel_len)
		{
			if (v->rel_left <= 0)
				break;
			g = g * v->rel_left / v->rel_len;
			v->rel_left--;
		}
		S_VoiceRead (v, sc, loop, own, &l, &r);
		left = (int)(((long long)l * lv * g) >> 24);
		right = (int)(((long long)r * rv * g) >> 24);
		S_PaintAdd (samp, left, right);
		if (v->dry)
			S_PaintAdd (S_DryAt (offset + i), (int)((long long)left * v->dry / KP_SOUND_DRY_MAX),
				(int)((long long)right * v->dry / KP_SOUND_DRY_MAX));
		S_VoiceStep (v);
	}
	ch->pos = (int)(v->fpos >> 32);
	ch->end = paintedtime + offset + i + S_VoiceSamplesLeft (v, sc->length, paintedtime + offset + i);
	S_VoiceSettle (v);
}
