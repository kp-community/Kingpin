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
 * dlnames.c: the names of the files a level uses, as both protocols' downloads name them (see dlnames.h).
 */
#include "qcommon.h"
#include "dlnames.h"

const char *const	dl_fixed_files[] = {
	"pics/armor.tga",
	"pics/armor_bg.tga",
	"pics/armor_br.tga",
	"pics/armor_br2.tga",
	"pics/armor_by.tga",
	"pics/armor_hg.tga",
	"pics/armor_hr.tga",
	"pics/armor_hr2.tga",
	"pics/armor_hv_b.tga",
	"pics/armor_hv_h.tga",
	"pics/armor_hv_l.tga",
	"pics/armor_hy.tga",
	"pics/armor_lg.tga",
	"pics/armor_lr.tga",
	"pics/armor_lr2.tga",
	"pics/armor_lt_b.tga",
	"pics/armor_lt_h.tga",
	"pics/armor_lt_l.tga",
	"pics/armor_ly.tga",
	"pics/h_backpack.tga",
	"pics/h_bazooka.tga",
	"pics/h_chest_hvy.tga",
	"pics/h_chest_lt.tga",
	"pics/h_grenade_l.tga",
	"pics/h_heavymachinegun_cooling.tga",
	"pics/h_helmet_hvy.tga",
	"pics/h_helmet_lt.tga",
	"pics/h_hmg.tga",
	"pics/h_hmg_clip.tga",
	"pics/h_pants_hvy.tga",
	"pics/h_pants_lt.tga",
	"pics/net.tga",
	"pics/note.tga",
	"pics/team1_icon.tga",
	"pics/team2_icon.tga",
	"sound/actors/player/bodyfalls/jibs.wav",
	"sound/actors/player/lava_in.wav",
	"sound/actors/player/male/watr_in.wav",
	"sound/actors/player/male/watr_out.wav",
	"sound/actors/player/male/watr_un.wav",
	"sound/actors/player/step water/watr_in.wav",
	"sound/misc/talk.wav",
	"sound/misc/tele1.wav",
	"sound/weapons/bullethit_armor1.wav",
	"sound/weapons/bullethit_armor2.wav",
	"sound/weapons/bullethit_armor3.wav",
	"sound/weapons/bullethit_wood1.wav",
	"sound/weapons/bullethit_wood2.wav",
	"sound/weapons/bullethit_wood3.wav",
	"sound/weapons/grenade_launcher/gl_fire.wav",
	"sound/weapons/grenade_launcher/grenade bounce1.wav",
	"sound/weapons/grenade_launcher/grenade bounce2.wav",
	"sound/weapons/grenade_launcher/grenade bounce3.wav",
	"sound/weapons/grenade_launcher/reload.wav",
	"sound/weapons/hmg/hmg.wav",
	"sound/weapons/hmg/hmgcock.wav",
	"sound/weapons/hmg/single.wav",
	"sound/weapons/noammo.wav",
	"sound/weapons/rocket_launcher/reload.wav",
	"sound/weapons/rocket_launcher/rl_fire.wav",
	"sound/weapons/rocket_launcher/rl_rocket.wav",
	"sound/weapons/rocket_launcher/rocklf1a.wav",
	"sound/world/explosion2.wav",
	"sound/world/shock.wav",
	"models/weapons/grenade/grenade.tga",
	"models/weapons/grenade/tris.md2",
	"models/weapons/shella/tris.md2",
	"models/weapons/v_grenade_launcher/clip.mdx",
	"models/weapons/v_grenade_launcher/lhand.mdx",
	"models/weapons/v_hmg/clip.mdx",
	"models/weapons/v_hmg/lhand.mdx",
	"models/weapons/v_hmgcool/hmgcool.mdx",
	"models/weapons/v_rocket_launcher/clip.mdx",
	"models/weapons/v_rocket_launcher/hand.mdx",
	"models/weapons/v_rocket_launcher/shell_a.mdx",
	"models/weapons/v_tomgun/lhand.mdx",
	"models/weapons/v_tomgun/rhand.mdx"
};
const int			dl_num_fixed = sizeof(dl_fixed_files) / sizeof(dl_fixed_files[0]);

const char *const	dl_sky_sides[7] = { "rt", "bk", "lf", "ft", "up", "dn", "winrefl" };

const dl_beside_t	dl_beside[] = {
	{".glb", true, true, "r_gltf"},
	{".gltf", true, false, "r_gltf"},
	{".md3", true, true, "r_md3"},
	{".frames", false, true, NULL},
	{".eject", false, true, NULL}
};
const int			dl_num_beside = sizeof(dl_beside) / sizeof(dl_beside[0]);

const char *const	dl_original_types[2] = { ".mdx", ".md2" };

// out = prefix + name + suffix, whole, or false
static qboolean DL_Join (char *out, int size, const char *prefix, const char *name, const char *suffix)
{
	int		n = snprintf (out, (size_t)size, "%s%s%s", prefix, name, suffix);

	return n >= 0 && n < size;
}

qboolean DL_SoundFile (const char *cs, char *out, int size)
{
	if (!cs[0] || cs[0] == '*')
		return false;
	if (cs[0] == '#')
		return DL_Join (out, size, "", cs + 1, "");
	return DL_Join (out, size, "sound/", cs, "");
}

qboolean DL_ImageFile (const char *cs, char *out, int size)
{
	if (cs[0] != '/')
		return false;
	return DL_Join (out, size, "", cs + 1, "");
}

qboolean DL_TextureFile (const char *name, char *out, int size)
{
	return DL_Join (out, size, "textures/", name, ".tga");
}

// the type of name (its last '.' after its last '/'), or NULL
static const char *DL_Type (const char *name)
{
	const char	*file = strrchr (name, '/');

	return strrchr (file ? file : name, '.');
}

// the row of dl_beside for name's type, or NULL
static const dl_beside_t *DL_Beside (const char *name)
{
	const char	*type = DL_Type (name);
	int			i;

	if (!type)
		return NULL;
	for (i = 0; i < dl_num_beside; i++)
		if (!Q_stricmp ((char *)type, (char *)dl_beside[i].type))
			return &dl_beside[i];
	return NULL;
}

// the length of model's name without its type when the type is an original's (.mdx, .md2), else -1
static int DL_OriginalStem (const char *model)
{
	const char	*type = DL_Type (model);

	if (!type || type == model || (Q_stricmp ((char *)type, (char *)dl_original_types[0])
		&& Q_stricmp ((char *)type, (char *)dl_original_types[1])))
		return -1;
	return (int)(type - model);
}

// out (MAX_QPATH bytes) = the first stem characters of model + type, whole, or false
static qboolean DL_BesideName (char *out, const char *model, int stem, const char *type)
{
	int		n = snprintf (out, MAX_QPATH, "%.*s%s", stem, model, type);

	return n >= 0 && n < MAX_QPATH;
}

int DL_ReplacementFiles (const char *model, char out[][MAX_QPATH], int max)
{
	int		stem = DL_OriginalStem (model), i, n = 0;

	if (stem < 0)
		return 0;
	for (i = 0; i < dl_num_beside && n < max; i++)
		if (dl_beside[i].download && DL_BesideName (out[n], model, stem, dl_beside[i].type))
			n++;
	return n;
}

qboolean DL_ReplacementType (const char *name)
{
	const dl_beside_t	*b = DL_Beside (name);

	return b && b->download;
}

qboolean DL_OriginalOf (const char *replacement, char *out, int size)
{
	const char	*type = DL_Type (replacement);
	int			stem;

	if (!DL_Beside (replacement) || type == replacement)
		return false;
	stem = (int)(type - replacement);
	if (stem >= size)
		return false;
	memcpy (out, replacement, (size_t)stem);
	out[stem] = 0;
	return true;
}

qboolean DL_FormatOn (const char *name)
{
	const dl_beside_t	*b = DL_Beside (name);

	return !b || !b->setting || Cvar_Get ((char *)b->setting, "1", 0)->value != 0;
}

qboolean DL_PlayerReplacement (const char *model)
{
	char	name[MAX_QPATH];
	int		stem = DL_OriginalStem (model), i;

	if (stem < 0)
		return false;
	for (i = 0; i < dl_num_beside; i++)
		if (dl_beside[i].model && DL_BesideName (name, model, stem, dl_beside[i].type) && DL_FormatOn (name)
			&& !FS_FileTied (name) && FS_LoadFile (name, NULL) > 0)
			return true;
	return false;
}
