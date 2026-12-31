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
 * kplight.h: a light an entity carries or a map places (game/kp_entity.h, whose comments are the rules), as the engine
 * keeps it; its wire text in a KPNP table entry; and the text a game library or a map writes it in. The server and the
 * client check a light by the same rule here. Pure: no engine state, nothing allocated.
 */
#ifndef QCOMMON_KPLIGHT_H
#define QCOMMON_KPLIGHT_H

#include "../game/q_shared.h"

#define	KL_KIND_POINT		1u
#define	KL_KIND_SPOT		2u
#define	KL_SHADOWS			0x1u		// flags
#define	KL_VIEW				0x2u		// view_offset given
#define	KL_FLAGS			0x3u
#define	KL_ATTACH_ENTITY	0u
#define	KL_ATTACH_DIRECTION	1u
#define	KL_ATTACH_PART		2u
#define	KL_ATTACH_WORLD		3u			// a map's light: offset is its origin, angles its aim; never on the wire
#define	KL_AIM_ATTACH		0u
#define	KL_AIM_DIRECTION	1u
#define	KL_AIM_CONVERGE		2u			// towards the point the holder looks at
#define	KL_MAX_PART			9u
#define	KL_MAX_COLOR		16.0f
#define	KL_MAX_RANGE		65536.0f
#define	KL_MAX_CONE			170.0f
#define	KL_MAX_BEAM			16.0f
#define	KL_MAX_LENGTH		4096.0f		// an offset's coordinate
#define	KL_MAX_ORIGIN		1048576.0f	// a map light's origin: each coordinate within this of 0
#define	KL_MAX_ANGLE		360.0f
#define	KL_MAX_STYLE		256u		// style + 1
#define	KL_MAX_FLARE		16.0f
#define	KL_MAX_FLARE_SIZE	1024.0f
#define	KL_MAX_NUMBER		255			// light numbers 1 to 255
#define	KL_TABLE_ENTRIES	(KL_MAX_NUMBER + 1)
#define	KL_WORDS			32			// a light's words as this build writes it, its word count first
#define	KL_WORD_DIGITS		8			// a word's hexadecimal digits
#define	KL_TEXT_MIN			(KL_WORDS * KL_WORD_DIGITS)	// a light with no cookie: 256 hexadecimal digits
#define	KL_ENTRY_MAX		65280		// a number's wire text, in bytes, at most (KP_ENTITY_LIGHT_ENTRY_MAX): one
										// KPNP message of the protocol's default size less the TABLESET's own fields
#define	KL_MAX_PAIRS		64			// a block's pairs: every key once is fewer, so a longer block is no light

typedef struct
{
	unsigned	kind, flags;
	vec3_t		color;			// intensity applied
	float		range, cone, cone_inner, nearclip, beam;
	unsigned	style;			// 0 none, else the light style + 1
	unsigned	attach, part;
	vec3_t		offset;			// KL_ATTACH_WORLD: the origin in the world
	unsigned	aim;
	float		converge[2];	// KL_AIM_CONVERGE: the nearest and furthest distance of the point aimed at
	vec3_t		angles;
	vec3_t		view_offset;	// read with KL_VIEW
	float		flare, flare_size;	// the glow at the light: its strength (0 none) and width
	vec3_t		flare_offset;	// where the glow is from the light's origin, along the light's own axes
	char		cookie[MAX_QPATH];	// "" none
} kplight_t;

// whether light obeys every rule of LightDefine's (ranges, finite numbers, kinds, flags, attach and part, the cookie's
// characters); world: a map's light, which is KL_ATTACH_WORLD and nothing else. On a refusal *bad (bad may be NULL)
// is the name of the key whose value broke the rule
qboolean	KL_Valid (const kplight_t *light, qboolean world, const char **bad);
// the wire text of count valid lights into text (size bytes, ending 0); its length, or 0 when it does not fit
int			KL_Text (const kplight_t *lights, int count, char *text, size_t size);
// the lights of a wire text of n bytes: their count, or 0 for a text that is not one or more whole valid lights (the
// empty text included). A light's words past KL_WORDS are skipped. lights NULL: counts only; else room for max, and a
// text of more is refused
int			KL_ParseText (const char *text, size_t n, kplight_t *lights, int max);
// a block's key and value pairs into light, with the defaults game/kp_entity.h gives, checking only the syntax,
// intensity's range and part N's form (KL_Valid checks the rest): 1, or 0 with *bad the key that failed (NULL for the
// block itself: a key twice). world: a map's block (its map keys are read, attach world; attach, offset, aim and
// view_offset refused; a key not listed is ignored, where LightDefine's text refuses it)
int			KL_FromPairs (const char *const (*pairs)[2], int count, qboolean world, kplight_t *light, const char **bad);
// one block's pairs, as KL_ParseBlocks hands them over
typedef void (*klblockfn_t) (const char *const (*pairs)[2], int count, void *user);
// the blocks of text, ended where the game library's reader of a map's entities ends them (a token that starts with '{'
// opens a block, a key that starts with '}' closes it). Calls each (pairs, count, user) in order, with count -1 for a
// block of more than KL_MAX_PAIRS pairs or with a word or string of MAX_TOKEN_CHARS characters or more. Answers the
// blocks' count, or -1 for text that is not blocks (a block not closed, a value that starts with '}', anything but
// space outside them), for which each is never called. each NULL: counts only. pairs, and a *bad KL_FromPairs takes
// from them, last only until each returns. Reads no more than text's terminating 0
int			KL_ParseBlocks (const char *text, klblockfn_t each, void *user);

#endif
