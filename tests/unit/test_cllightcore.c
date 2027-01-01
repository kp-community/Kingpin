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
// unit tests of a light placed in the world as the scene draws it, and of a map's kp_light entities read into lights
// (client/cl_lightcore.c). Every expected position is worked out by hand and compared within 1e-5 (a unit's length).
//
// Partitions (function, partition, case):
//
//   CL_LightResolve       attach entity: the offset along the entity's axes, its anchor                 attach_entity
//                         the offset grown with the scale, the renderer's lift included                  attach_scale
//                         attach direction: along the direction; as the entity without one              attach_direction
//                         attach part N: the part's origin and angles, each of the ten parts            attach_part
//                         aim direction: the least turn, up turned with it; none without a direction    aim_direction
//                         angles: yaw, pitch (down) and roll as a model's turn                           angles
//                         view_offset: in the view's frame on its client, y negated left-handed, the    view
//                         entity's frame on any other
//                         aim converge: towards the point along the direction, the distance held to     converge
//                         converge's two values (a NaN held to the nearest); the view's line; none
//                         without a direction
//                         the flare: along the light's own axes after the aim, grown with the scale     flare
//                         (not in the view's frame)
//                         kind, flags, the values copied, the colour times the style held to 16         values
//                         dark (colour or style 0), numbers that are not finite, attach world: 0         refused
//   CL_LightResolveWorld  origin and aim; a light that is not the world's: 0                             world
//   CL_MapLightsParse     no entities, none of them kp_light, text that is not blocks: 0                 map_none
//                         keys read, the editor's ignored, counted with out NULL then filled, max       map_lights
//                         target: aimed at the first block of that targetname, winning over angles;     map_target
//                         a target not found keeps the light's own aim
//                         more targets than one pass looks for, among lights with none and refused     map_targets_many
//                         blocks; with room for all and for 40
//                         a refused block reported (its place and the key, NULL for a key twice) and    map_refused
//                         left out; a block of 65 pairs reported and the blocks after it read
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "acutest.h"
#include "../../client/cl_lightcore.h"

#define	WITHIN	1e-5f

static const float	white[3] = {1, 1, 1};

static qboolean Near3 (const float *got, float x, float y, float z)
{
	return fabsf (got[0] - x) < WITHIN && fabsf (got[1] - y) < WITHIN && fabsf (got[2] - z) < WITHIN;
}

#define CHECK3(got, x, y, z)	TEST_CHECK_ (Near3 (got, x, y, z), "%s is %g %g %g, want %g %g %g", #got, \
	(double)(got)[0], (double)(got)[1], (double)(got)[2], (double)(x), (double)(y), (double)(z))

// a white point light on its entity, with LightDefine's defaults
static kplight_t Light (void)
{
	kplight_t	light;

	memset (&light, 0, sizeof(light));
	light.kind = KL_KIND_POINT;
	VectorSet (light.color, 1, 1, 1);
	light.range = 300;
	light.cone = 60;
	light.nearclip = 4;
	light.converge[0] = 40;
	light.converge[1] = 380;
	light.flare_size = 8;
	return light;
}

// an entity at origin with angles, scale 0, no direction and no view
static cllightframe_t Frame (float x, float y, float z, float pitch, float yaw, float roll)
{
	cllightframe_t	frame;

	memset (&frame, 0, sizeof(frame));
	VectorSet (frame.origin, x, y, z);
	VectorSet (frame.angles, pitch, yaw, roll);
	return frame;
}

// gives frame the direction [PITCH], [YAW] at direction; NULL: none
static void Direction (cllightframe_t *frame, const float *direction)
{
	frame->has_direction = direction != NULL;
	if (direction)
	{
		frame->direction[PITCH] = direction[PITCH];
		frame->direction[YAW] = direction[YAW];
	}
}

// puts frame in the view at view (origin [3] then angles [3]); NULL: not in the view
static void View (cllightframe_t *frame, const float *view)
{
	const float	*angles = view ? view + 3 : NULL;

	frame->in_view = view != NULL;
	if (view)
	{
		VectorCopy (view, frame->view_origin);
		VectorCopy (angles, frame->view_angles);
	}
}

static void test_attach_entity (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (100, 200, 300, 0, 90, 0);
	rlight_t		out;
	vec3_t			anchor;

	VectorSet (light.offset, 10, 5, 2);		// 10 forward (+y), 5 left (-x), 2 up
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1);
	CHECK3 (out.origin, 95, 210, 302);
	CHECK3 (out.forward, 0, 1, 0);
	CHECK3 (out.up, 0, 0, 1);
	CHECK3 (anchor, 100, 200, 300);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);		// anchor may be NULL
}

static void test_attach_scale (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	rlight_t		out;
	vec3_t			anchor;

	VectorSet (light.offset, 10, 0, 4);
	frame.scale = 1;		// grown by 2 about the origin, after the renderer's lift of 24 a unit of scale
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1);
	CHECK3 (out.origin, 20, 0, 56);
	frame.scale = -0.5f;	// half the size, lowered by 12 before it
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1);
	CHECK3 (out.origin, 5, 0, -4);
	CHECK3 (anchor, 0, 0, 0);
}

static void test_attach_direction (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (10, 20, 30, 0, 0, 0);
	const float		direction[2] = {0, 180};
	rlight_t		out;

	light.attach = KL_ATTACH_DIRECTION;
	VectorSet (light.offset, 10, 0, 0);
	Direction (&frame, direction);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.origin, 0, 20, 30);
	CHECK3 (out.forward, -1, 0, 0);
	Direction (&frame, NULL);		// as the entity
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.origin, 20, 20, 30);
	CHECK3 (out.forward, 1, 0, 0);
}

static void test_attach_part (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	rlight_t		out;
	vec3_t			anchor;
	unsigned		part;

	light.attach = KL_ATTACH_PART;
	VectorSet (light.offset, 1, 0, 0);
	for (part = 0; part <= KL_MAX_PART; part++)
	{
		VectorSet (frame.part_origin[part], (float)part, 2, 3);
		VectorSet (frame.part_angles[part], 0, 90, 0);
	}
	for (part = 0; part <= KL_MAX_PART; part++)
	{
		light.part = part;
		TEST_CHECK_ (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1, "part %u", part);
		CHECK3 (out.origin, (float)part, 3, 3);
		CHECK3 (out.forward, 0, 1, 0);
		CHECK3 (anchor, (float)part, 2, 3);
	}
}

static void test_aim_direction (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	const float		down[2] = {90, 0}, behind[2] = {0, 180}, left[2] = {0, 90};
	rlight_t		out;

	light.kind = KL_KIND_SPOT;
	light.aim = KL_AIM_DIRECTION;
	Direction (&frame, down);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, 0, 0, -1);
	CHECK3 (out.up, 1, 0, 0);
	Direction (&frame, behind);		// half a turn: up stays
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, -1, 0, 0);
	CHECK3 (out.up, 0, 0, 1);
	Direction (&frame, left);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, 0, 1, 0);
	CHECK3 (out.up, 0, 0, 1);
	Direction (&frame, NULL);			// aim attach
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, 1, 0, 0);
}

static void test_angles (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 90, 0);
	rlight_t		out;
	const float		h = sqrtf (0.5f);

	light.kind = KL_KIND_SPOT;
	VectorSet (light.angles, 0, 90, 0);		// a quarter turn left of the entity's +y
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, -1, 0, 0);
	CHECK3 (out.up, 0, 0, 1);
	VectorSet (light.angles, 45, 0, 0);		// pitched down
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, 0, h, -h);
	CHECK3 (out.up, 0, h, h);
	frame = Frame (0, 0, 0, 0, 0, 0);
	VectorSet (light.angles, 0, 0, 90);		// a model's roll: up turned to the left
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, 1, 0, 0);
	CHECK3 (out.up, 0, 1, 0);
	frame = Frame (0, 0, 0, 0, 0, 90);		// the entity rolled the same way, the light rolled back
	VectorSet (light.angles, 0, 0, -90);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.up, 0, 0, 1);
}

static void test_view (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (500, 500, 500, 0, 0, 0);
	const float		view[6] = {0, 0, 50, 0, 90, 0};
	rlight_t		out;
	vec3_t			anchor;

	light.kind = KL_KIND_SPOT;
	light.flags = KL_VIEW;
	VectorSet (light.offset, 1, 0, 0);
	VectorSet (light.view_offset, 10, -7, -6);
	View (&frame, view);
	frame.scale = 1;		// the view's frame does not grow
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1);
	CHECK3 (out.origin, 7, 10, 44);
	CHECK3 (out.forward, 0, 1, 0);
	CHECK3 (anchor, 0, 0, 50);
	frame.left_handed = 1;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1);
	CHECK3 (out.origin, -7, 10, 44);
	VectorSet (light.angles, 0, -90, 0);	// the view's aim turned
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.forward, 1, 0, 0);
	View (&frame, NULL);		// any other client: offset on the entity
	frame.scale = 0;
	VectorClear (light.angles);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, anchor) == 1);
	CHECK3 (out.origin, 501, 500, 500);
	CHECK3 (anchor, 500, 500, 500);
}

static void test_converge (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	const float		ahead[2] = {0, 0}, view[6] = {0, 0, 50, 0, 90, 0};
	const float		len = sqrtf (100 * 100 + 10 * 10), far_len = sqrtf (380 * 380 + 10 * 10);
	rlight_t		out;
	float			distance;

	light.kind = KL_KIND_SPOT;
	light.aim = KL_AIM_CONVERGE;
	VectorSet (light.offset, 0, 10, 0);		// 10 left of the line the entity looks along
	Direction (&frame, ahead);
	distance = 100;
	TEST_CHECK (CL_LightResolve (&light, &frame, distance, white, &out, NULL) == 1);
	CHECK3 (out.forward, 100 / len, -10 / len, 0);
	CHECK3 (out.up, 0, 0, 1);
	distance = 1000;			// held to the furthest
	TEST_CHECK (CL_LightResolve (&light, &frame, distance, white, &out, NULL) == 1);
	CHECK3 (out.forward, 380 / far_len, -10 / far_len, 0);
	distance = NAN;			// held to the nearest
	TEST_CHECK (CL_LightResolve (&light, &frame, distance, white, &out, NULL) == 1);
	CHECK3 (out.forward, 40 / sqrtf (1700), -10 / sqrtf (1700), 0);
	distance = 100;
	View (&frame, view);						// the view's line: 100 along +y from its origin
	light.flags = KL_VIEW;
	VectorSet (light.view_offset, 0, 10, 0);	// 10 left of the view, at (-10, 0, 50)
	TEST_CHECK (CL_LightResolve (&light, &frame, distance, white, &out, NULL) == 1);
	CHECK3 (out.origin, -10, 0, 50);
	CHECK3 (out.forward, 10 / len, 100 / len, 0);
	Direction (&frame, NULL);					// aim attach: the view's forward
	TEST_CHECK (CL_LightResolve (&light, &frame, distance, white, &out, NULL) == 1);
	CHECK3 (out.forward, 0, 1, 0);
}

static void test_flare (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	const float		down[2] = {90, 0}, view[6] = {0, 0, 50, 0, 0, 0};
	rlight_t		out;

	light.kind = KL_KIND_SPOT;
	light.flare = 2;
	light.flare_size = 16;
	VectorSet (light.flare_offset, 5, 1, 0);
	VectorSet (light.offset, 10, 0, 0);
	frame.scale = 1;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.origin, 20, 0, 48);
	CHECK3 (out.flare_origin, 30, 2, 48);
	TEST_CHECK (out.flare == 2 && out.flare_size == 16);
	light.aim = KL_AIM_DIRECTION;			// after the aim: 10 down and 2 left
	Direction (&frame, down);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.flare_origin, 20, 2, 38);
	View (&frame, view);						// in the view's frame: not grown
	light.flags = KL_VIEW;
	light.aim = KL_AIM_ATTACH;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.flare_origin, 5, 1, 50);
	light.flare = 0;						// no flare: at the light
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	CHECK3 (out.flare_origin, 0, 0, 50);
}

static void test_values (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	const float		style[3] = {2, 2, 0.5f};
	rlight_t		out;

	light.kind = KL_KIND_SPOT;
	light.flags = KL_SHADOWS;
	VectorSet (light.color, 1, 16, 0.5f);
	light.range = 900;
	light.cone = 50;
	light.cone_inner = 20;
	light.nearclip = 8;
	light.beam = 0.25f;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, style, &out, NULL) == 1);
	TEST_CHECK (out.kind == RLIGHT_SPOT && out.flags == RLIGHT_SHADOWS && !out.cookie && !out.holder);
	CHECK3 (out.color, 2, 16, 0.25f);
	TEST_CHECK (out.range == 900 && out.cone == 50 && out.cone_inner == 20 && out.nearclip == 8 && out.beam == 0.25f);
	light.kind = KL_KIND_POINT;
	light.flags = KL_VIEW;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 1);
	TEST_CHECK (out.kind == RLIGHT_POINT && out.flags == 0);
}

static void test_refused (void)
{
	kplight_t		light = Light ();
	cllightframe_t	frame = Frame (0, 0, 0, 0, 0, 0);
	const float		dark[3] = {0, 0, 0}, nan_direction[2] = {NAN, 0};
	rlight_t		out;

	TEST_CHECK (CL_LightResolve (&light, &frame, 0, dark, &out, NULL) == 0);
	VectorClear (light.color);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 0);
	light = Light ();
	frame.origin[1] = NAN;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 0);
	frame = Frame (0, 0, 0, INFINITY, 0, 0);
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 0);
	frame = Frame (0, 0, 0, 0, 0, 0);
	frame.scale = NAN;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 0);
	frame.scale = 0;
	Direction (&frame, nan_direction);
	light.aim = KL_AIM_DIRECTION;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 0);
	light = Light ();
	light.attach = KL_ATTACH_WORLD;
	TEST_CHECK (CL_LightResolve (&light, &frame, 0, white, &out, NULL) == 0);
}

static void test_world (void)
{
	kplight_t	light = Light ();
	rlight_t	out;

	light.kind = KL_KIND_SPOT;
	light.attach = KL_ATTACH_WORLD;
	VectorSet (light.offset, 1, 2, 3);
	VectorSet (light.angles, 90, 0, 0);
	light.flare = 1;
	VectorSet (light.flare_offset, 4, 0, 0);
	TEST_CHECK (CL_LightResolveWorld (&light, white, &out) == 1);
	CHECK3 (out.origin, 1, 2, 3);
	CHECK3 (out.forward, 0, 0, -1);
	CHECK3 (out.up, 1, 0, 0);
	CHECK3 (out.flare_origin, 1, 2, -1);
	light.attach = KL_ATTACH_ENTITY;
	TEST_CHECK (CL_LightResolveWorld (&light, white, &out) == 0);
}

// the reports of CL_MapLightsParse's refused, in order
static struct
{
	int		count;
	int		block[8];
	char	key[8][32];
}	reports;

static void Refused (int block, const char *key)
{
	if (reports.count < 8)
	{
		reports.block[reports.count] = block;
		snprintf (reports.key[reports.count], sizeof(reports.key[0]), "%s", key ? key : "(block)");
	}
	reports.count++;
}

static void test_map_none (void)
{
	kplight_t	lights[2];

	TEST_CHECK (CL_MapLightsParse ("", NULL, 0, NULL) == 0);
	TEST_CHECK (CL_MapLightsParse (NULL, NULL, 0, NULL) == 0);
	TEST_CHECK (CL_MapLightsParse ("{ \"classname\" \"worldspawn\" }\n{ \"classname\" \"light\" \"origin\" \"0 0 0\" }",
		lights, 2, NULL) == 0);
	TEST_CHECK (CL_MapLightsParse ("{ \"classname\" \"kp_light\" ", lights, 2, NULL) == 0);	// not closed
	TEST_CHECK (CL_MapLightsParse ("\"classname\" \"kp_light\"", lights, 2, NULL) == 0);		// outside blocks
}

static const char	map_text[] =
	"{ \"classname\" \"worldspawn\" \"_tb_textures\" \"textures/gen\" }\n"
	"{ \"classname\" \"kp_light\" \"origin\" \"10 20 30\" \"color\" \"1 0.5 0.25\" \"range\" \"200\" \"_tb_layer\" \"3\" "
		"\"spawnflags\" \"1\" }\n"
	"// a comment\n"
	"{ \"classname\" \"kp_light\" \"origin\" \"0 0 64\" \"kind\" \"spot\" \"style\" \"2\" \"cookie\" \"pics/lens.png\" }\n"
	"{ \"classname\" \"kp_light\" \"origin\" \"0 0 64\" \"kind\" \"spot\" \"angle\" \"90\" }\n"
	"{ \"classname\" \"kp_light\" \"origin\" \"0 0 64\" \"kind\" \"spot\" \"mangle\" \"30 45 0\" }\n";

static void test_map_lights (void)
{
	kplight_t	lights[4];

	TEST_CHECK (CL_MapLightsParse (map_text, NULL, 0, NULL) == 4);
	memset (lights, 0, sizeof(lights));
	TEST_CHECK (CL_MapLightsParse (map_text, lights, 4, NULL) == 4);
	TEST_CHECK (lights[0].kind == KL_KIND_POINT && lights[0].attach == KL_ATTACH_WORLD && lights[0].range == 200);
	CHECK3 (lights[0].offset, 10, 20, 30);
	CHECK3 (lights[0].color, 1, 0.5f, 0.25f);
	TEST_CHECK (lights[1].kind == KL_KIND_SPOT && lights[1].style == 3 && !strcmp (lights[1].cookie, "pics/lens.png"));
	CHECK3 (lights[1].angles, 90, 0, 0);		// a spot's default: straight down
	CHECK3 (lights[2].angles, 0, 90, 0);
	CHECK3 (lights[3].angles, -45, 30, 0);		// mangle: yaw 30, pitch 45 up
	memset (lights, 0, sizeof(lights));
	TEST_CHECK (CL_MapLightsParse (map_text, lights, 2, NULL) == 2);	// room for two
	TEST_CHECK (lights[1].kind == KL_KIND_SPOT && lights[1].style == 3);
}

// the forward axis of a map light, as the scene places it
static void MapForward (const kplight_t *light, vec3_t forward)
{
	rlight_t	out;

	TEST_CHECK (CL_LightResolveWorld (light, white, &out) == 1);
	VectorCopy (out.forward, forward);
}

static void test_map_target (void)
{
	static const char	text[] =
		"{ \"classname\" \"kp_light\" \"kind\" \"spot\" \"origin\" \"0 0 100\" \"target\" \"t1\" \"angles\" \"0 90 0\" }\n"
		"{ \"classname\" \"kp_light\" \"kind\" \"spot\" \"origin\" \"0 0 100\" \"target\" \"floor\" }\n"
		"{ \"classname\" \"kp_light\" \"kind\" \"spot\" \"origin\" \"0 0 100\" \"target\" \"nowhere\" \"angle\" \"180\" }\n"
		"{ \"targetname\" \"t1\" \"classname\" \"info_null\" \"origin\" \"100 0 100\" }\n"
		"{ \"classname\" \"info_null\" \"targetname\" \"t1\" \"origin\" \"0 100 100\" }\n"
		"{ \"classname\" \"info_null\" \"targetname\" \"floor\" }\n";
	kplight_t			lights[3];
	vec3_t				forward;

	TEST_CHECK (CL_MapLightsParse (text, lights, 3, NULL) == 3);
	MapForward (&lights[0], forward);
	CHECK3 (forward, 1, 0, 0);			// the first t1, not the light's angles
	MapForward (&lights[1], forward);
	CHECK3 (forward, 0, 0, -1);			// a target with no origin is at the map's
	MapForward (&lights[2], forward);
	CHECK3 (forward, -1, 0, 0);			// no such target: its own angle
}

// more targets than one pass looks for, among lights that name none and blocks that are refused: each targeted light
// is aimed by its place among the lights taken, with room for all of them and for 40
static void test_map_targets_many (void)
{
	static char	text[32768];
	kplight_t	lights[107];
	int			place[80];
	vec3_t		forward;
	size_t		at = 0;
	int			i, taken = 0;

	for (i = 0; i < 80; i++)
	{
		if (i % 3 == 0)
		{
			at += (size_t)snprintf (text + at, sizeof(text) - at, "{ \"classname\" \"kp_light\" \"origin\" \"0 0 0\" }\n"
				"{ \"classname\" \"kp_light\" \"origin\" \"0 0 0\" \"range\" \"0\" \"target\" \"t0\" }\n");
			taken++;
		}
		place[i] = taken++;
		at += (size_t)snprintf (text + at, sizeof(text) - at, "{ \"classname\" \"kp_light\" \"kind\" \"spot\" "
			"\"origin\" \"0 0 0\" \"target\" \"t%d\" }\n", i);
	}
	for (i = 79; i >= 0; i--)		// each target at its own yaw: i degrees
		at += (size_t)snprintf (text + at, sizeof(text) - at, "{ \"targetname\" \"t%d\" \"origin\" \"%.6f %.6f 0\" }\n",
			i, 100 * cos (i * M_PI / 180), 100 * sin (i * M_PI / 180));
	TEST_ASSERT (at < sizeof(text) - 1 && taken == 107);
	TEST_CHECK (CL_MapLightsParse (text, lights, 107, NULL) == 107);
	for (i = 0; i < 80; i++)
	{
		MapForward (&lights[place[i]], forward);
		TEST_CHECK_ (Near3 (forward, cosf (i * (float)M_PI / 180), sinf (i * (float)M_PI / 180), 0), "light %d", i);
	}
	TEST_CHECK (CL_MapLightsParse (text, lights, 40, NULL) == 40);
	for (i = 0; i < 80 && place[i] < 40; i++)
	{
		MapForward (&lights[place[i]], forward);
		TEST_CHECK_ (Near3 (forward, cosf (i * (float)M_PI / 180), sinf (i * (float)M_PI / 180), 0), "of 40, %d", i);
	}
}

static void test_map_refused (void)
{
	char		text[4096] = "{ \"classname\" \"worldspawn\" }\n"
		"{ \"classname\" \"kp_light\" \"origin\" \"0 0 0\" \"range\" \"0\" }\n"
		"{ \"classname\" \"kp_light\" \"origin\" \"0 0 0\" \"range\" \"9\" \"range\" \"8\" }\n"
		"{ \"classname\" \"kp_light\" \"origin\" \"0 0 0\" \"attach\" \"entity\" }\n"
		"{ \"classname\" \"kp_light\" ";
	kplight_t	lights[2];
	int			i;

	for (i = 0; i < 64; i++)		// with the classname, 65 pairs
		snprintf (text + strlen (text), sizeof(text) - strlen (text), "\"k%d\" \"1\" ", i);
	strcat (text, "}\n{ \"classname\" \"kp_light\" \"origin\" \"1 2 3\" }\n");
	memset (&reports, 0, sizeof(reports));
	TEST_CHECK (CL_MapLightsParse (text, NULL, 0, NULL) == 1);
	TEST_CHECK (reports.count == 0);
	TEST_CHECK (CL_MapLightsParse (text, NULL, 0, Refused) == 1);		// counting reports as filling does
	TEST_CHECK_ (reports.count == 4, "%d reports", reports.count);
	memset (&reports, 0, sizeof(reports));
	TEST_CHECK (CL_MapLightsParse (text, lights, 2, Refused) == 1);
	CHECK3 (lights[0].offset, 1, 2, 3);
	TEST_CHECK_ (reports.count == 4, "%d reports", reports.count);
	TEST_CHECK (reports.block[0] == 1 && !strcmp (reports.key[0], "range"));
	TEST_CHECK (reports.block[1] == 2 && !strcmp (reports.key[1], "(block)"));
	TEST_CHECK (reports.block[2] == 3 && !strcmp (reports.key[2], "attach"));
	TEST_CHECK (reports.block[3] == 4 && !strcmp (reports.key[3], "(block)"));
}

TEST_LIST = {
	{ "attach_entity", test_attach_entity },
	{ "attach_scale", test_attach_scale },
	{ "attach_direction", test_attach_direction },
	{ "attach_part", test_attach_part },
	{ "aim_direction", test_aim_direction },
	{ "angles", test_angles },
	{ "view", test_view },
	{ "converge", test_converge },
	{ "flare", test_flare },
	{ "values", test_values },
	{ "refused", test_refused },
	{ "world", test_world },
	{ "map_none", test_map_none },
	{ "map_lights", test_map_lights },
	{ "map_target", test_map_target },
	{ "map_targets_many", test_map_targets_many },
	{ "map_refused", test_map_refused },
	{ NULL, NULL }
};
