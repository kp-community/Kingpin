/*
Copyright (C) 1997-2001 Id Software, Inc.
Copyright (C) 2026 The Community Kingpin contributors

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

// ref.h -- the data the engine passes to the renderer; the interface tables are in ref_ex.h

#ifndef REF_H
#define REF_H

#include "../game/q_shared.h"
#include "../qcommon/kplog.h"	// log levels and areas; the renderer defines KPLOG_REF first (it logs through refimport_t)
#include "ranim.h"
#include "rpose.h"

#define	MAX_DLIGHTS		32
#define	MAX_ENTITIES	256		// 128 in the original game; 256 as the community patch. The engine's r_entities; the renderer loops num_entities and sorts up to this many translucent ones
#define	MAX_PARTICLES	4096

#define POWERSUIT_SCALE		4.0F

#define SHELL_RED_COLOR		0xF2
#define SHELL_GREEN_COLOR	0xD0
#define SHELL_BLUE_COLOR	0xF3

#define SHELL_RG_COLOR		0xDC
//#define SHELL_RB_COLOR		0x86
#define SHELL_RB_COLOR		0x68
#define SHELL_BG_COLOR		0x78

//ROGUE
#define SHELL_DOUBLE_COLOR	0xDF // 223
#define	SHELL_HALF_DAM_COLOR	0x90
#define SHELL_CYAN_COLOR	0x72
//ROGUE

#define SHELL_WHITE_COLOR	0xD7

// Quake II's entity_t with Kingpin's fields from renderfx2 on. The 1.21 renderer reads this layout; the asserts in
// ref_ex.h hold it.
typedef struct entity_s
{
	struct model_s		*model;			// opaque type outside refresh
	float				angles[3];

	/*
	** most recent data
	*/
	float				origin[3];		// also used as RF_BEAM's "from"
	int					frame;			// also used as RF_BEAM's diameter

	/*
	** previous data for lerping
	*/
	float				oldorigin[3];	// also used as RF_BEAM's "to"
	int					oldframe;

	/*
	** misc
	*/
	float	backlerp;				// 0.0 = current, 1.0 = old
	int		skinnum;				// also used as RF_BEAM's palette index

	int		lightstyle;				// for flashing entities
	float	alpha;					// ignore if RF_TRANSLUCENT isn't set

	struct image_s	*skin;			// NULL for inline skin
	int		flags;

	int				renderfx2;				// RF2_* (game/q_shared.h); the renderer tests them
	byte			invisible_objects;		// bit flags of MDX sub-objects NOT to draw (model_part_t.invisible_objects)
	byte			skinnum_parts[MAX_MODELPART_OBJECTS];	// per-object skins of the model part
	byte			has_parts;				// 1 when built from a model_part_t; the renderer tests it before the shadow test
	unsigned short	anim;					// 1-based handle of this frame's animation request (ranim.h), or RPOSE_HANDLE + its pose reference (rpose.h); 0 = none
	model_lighting_t	model_lighting;		// directional model lights (entity_state_t.model_lighting)
	float			scale;					// 0.0 .. 2.0, 0 drawn as 1 (entity_state_t.scale)
	int				drawn;					// renderer scratch: already drawn in the opaque pass; the second pass draws the rest
} entity_t;

// Quake II's dlight_t with Kingpin's kp_ext after it. The 1.21 renderer reads this layout; the asserts in ref_ex.h hold it.
typedef struct
{
	vec3_t	origin;
	vec3_t	color;
	float	intensity;
	// kp_ext[0] is an integer flag stored in a float slot (read it as int): non-zero makes this a line light from
	// kp_ext[1..3] through origin (V_AddLight stores 0)
	float	kp_ext[4];
} dlight_t;

// Quake II's particle_t with two Kingpin fields after it. The 1.21 renderer reads this layout; the asserts in ref_ex.h
// hold it.
typedef struct
{
	vec3_t	origin;
	int		color;			// palette index
	float	alpha;
	int		kp_type;		// 0 plain, 1 - 49 textured sprite, 50 and up special colour ramps
	int		kp_extra;		// spawn time, milliseconds
} particle_t;

// an element of refdef_t's light paint list: paints light into the surfaces around a point. The 1.21 renderer reads
// this layout; the asserts in ref_ex.h hold it.
typedef struct
{
	int		kp_unused0;
	vec3_t	origin;
	float	radius;
	float	kp_param[4];	// intensity (negative darkens), then red, green, blue factors
} lightpaint_t;

typedef struct
{
	float		rgb[3];			// 0.0 - 2.0
	float		white;			// highest of rgb
} lightstyle_t;

// Quake II's refdef_t with Kingpin's three (count, list) pairs after it, which V_RenderView fills. The 1.21 renderer
// copies and reads it up to gun_fov_y; the asserts in ref_ex.h hold this layout.
typedef struct
{
	int			x, y, width, height;	// in virtual screen coordinates
	float		fov_x, fov_y;
	float		vieworg[3];
	float		viewangles[3];
	float		blend[4];			// rgba 0-1 full screen blend
	float		time;				// time is used to auto animate
	int			rdflags;			// RDF_UNDERWATER, etc

	byte		*areabits;			// if not NULL, only areas with set bits will be drawn

	lightstyle_t	*lightstyles;	// [MAX_LIGHTSTYLES]

	int			num_entities;
	entity_t	*entities;

	int			num_dlights;
	dlight_t	*dlights;

	int			num_particles;
	particle_t	*particles;

	int			num_weather_particles;
	particle_t	*weather_particles;		// at most 6000 (V_AddParticle2), drawn by the renderer's weather pass
	int			num_flare_dlights;
	dlight_t	*flare_dlights;			// at most 64: one for each visible light flare (origin the trace's hit, colour
										// (1,1,1), intensity 64), for specular lighting
	int			num_lightpaints;
	lightpaint_t	*lightpaints;		// at most 32 (V_AddLightPaint), for R_MarkLightpaintSurfaces
	float		gun_fov_y;			// vertical fov of the view weapon's own projection (0 = use fov_y)
	int			areabytes;			// bytes of areabits: read only with REFEX_HOST_AREABYTES
} refdef_t;

// The interface tables (the original GetRefAPI: refexport_retail_t / refimport_retail_t; the extended GetRefAPIEx:
// refexport_t / refimport_t, size-prefixed, append-only) are in ref_gl/ref_ex.h.
#include "ref_ex.h"

#endif	// REF_H
