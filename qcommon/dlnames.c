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

const dl_newtype_t	dl_new_types[] = {
	{".glb", true, "r_gltf"},
	{".md3", true, "r_md3"},
	{".frames", false, NULL},
	{".eject", false, NULL}
};
const int			dl_num_new_types = sizeof(dl_new_types) / sizeof(dl_new_types[0]);

_Static_assert (sizeof(dl_new_types) / sizeof(dl_new_types[0]) == DL_MODEL_NAMES + DL_SIDECARS,
	"dl_new_types holds DL_MODEL_NAMES models and DL_SIDECARS files beside one");

/*
The images the renderer keeps when the files behind names change (ref_gl/gl_image.c, GL_FreeImages: the four console
fonts gl_draw.c loads; its other kept textures are made in memory, not read from files). A server's copy would stay in use
after its level, so none is taken from a server.
*/
static const char *const	dl_kept_images[] = {
	"pics/conchars.tga", "pics/conchars2.tga", "pics/conchars3.tga", "pics/conchars_high_11x11.tga"
};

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

qboolean DL_SkyFile (const char *sky, int side, char *out, int size)
{
	int		n = snprintf (out, (size_t)size, "env/%s%s.tga", sky, dl_sky_sides[side]);

	return n >= 0 && n < size;
}

// the type of name (its last '.' after its last '/'), or NULL
static const char *DL_Type (const char *name)
{
	const char	*file = strrchr (name, '/');

	return strrchr (file ? file : name, '.');
}

qboolean DL_HasType (const char *name, const char *type)
{
	const char	*t = DL_Type (name);

	return t && !Q_stricmp ((char *)t, (char *)type);
}

const dl_newtype_t *DL_NewModelType (const char *name)
{
	const char	*type = DL_Type (name);
	int			i;

	if (!type)
		return NULL;
	for (i = 0; i < dl_num_new_types; i++)
		if (!Q_stricmp ((char *)type, (char *)dl_new_types[i].type))
			return &dl_new_types[i];
	return NULL;
}

int DL_SidecarFiles (const char *model, char out[DL_SIDECARS][MAX_QPATH])
{
	const dl_newtype_t	*own = DL_NewModelType (model);
	const char			*type = DL_Type (model);
	int					i, n = 0, made;

	if (!own || !own->model || type == model)
		return 0;
	for (i = 0; i < dl_num_new_types && n < DL_SIDECARS; i++)
	{
		if (dl_new_types[i].model)
			continue;
		made = snprintf (out[n], MAX_QPATH, "%.*s%s", (int)(type - model), model, dl_new_types[i].type);
		if (made >= 0 && made < MAX_QPATH)
			n++;
	}
	return n;
}

qboolean DL_ModelStem (const char *name, char *out, int size)
{
	const char	*type = DL_Type (name);
	int			stem;

	if (!DL_NewModelType (name) || type == name)
		return false;
	stem = (int)(type - name);
	if (stem >= size)
		return false;
	memcpy (out, name, (size_t)stem);
	out[stem] = 0;
	return true;
}

int DL_ModelNames (const char *stem, qboolean original, char out[DL_MODEL_NAMES][MAX_QPATH])
{
	const char	*types[DL_MODEL_NAMES];
	int			i, n = 0, t = 0;

	if (original)
	{
		for (i = 0; i < DL_MODEL_NAMES; i++)
			types[t++] = fs_original_types[i];
	}
	else
	{
		for (i = 0; i < dl_num_new_types; i++)
			if (dl_new_types[i].model && t < DL_MODEL_NAMES)
				types[t++] = dl_new_types[i].type;
	}
	for (i = 0; i < t; i++)
		if (DL_Join (out[n], MAX_QPATH, "", stem, types[i]))
			n++;
	return n;
}

qboolean DL_ModelFound (const char *stem, qboolean original)
{
	char	names[DL_MODEL_NAMES][MAX_QPATH];
	int		i, n = DL_ModelNames (stem, original, names);

	for (i = 0; i < n; i++)
		if (FS_LoadFile (names[i], NULL) >= 0)
			return true;
	return false;
}

qboolean DL_FormatOn (const char *name)
{
	const dl_newtype_t	*t = DL_NewModelType (name);

	return !t || !t->setting || Cvar_Get ((char *)t->setting, "1", 0)->value != 0;
}

qboolean DL_RendererKeeps (const char *name)
{
	int		i;

	for (i = 0; i < (int)(sizeof(dl_kept_images) / sizeof(dl_kept_images[0])); i++)
		if (!Q_stricmp ((char *)name, (char *)dl_kept_images[i]))
			return true;
	return false;
}
