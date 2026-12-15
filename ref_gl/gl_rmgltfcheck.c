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
 * gl_rmgltfcheck.c: what RM_LoadGltf (gl_rmgltf.c) checks of a parsed glTF replacement before the morph or skeletal loader reads it:
 * the limits, the extras of every object, the emitter frame lists, the sub-object numbers, and the materials of the drawn parts (their
 * texture coordinates, images and values). What the loaders cannot honour is refused here; what is not drawn is announced.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rmshare.h"
#include "gl_rmgltf.h"

#define GLTF_MAX_INDICES	3000000				// of all drawn primitives together

// the texture slots of a material, in the order they are checked
enum { TS_BASE, TS_MR, TS_EMISSIVE, TS_NORMAL, TS_OCCLUSION, TS_NUM };

static const char *const check_slotname[TS_NUM] = { "baseColorTexture", "metallicRoughnessTexture", "emissiveTexture", "normalTexture", "occlusionTexture" };
static const char *const check_imageslot[TS_NUM] = { "base colour", "metallic-roughness", "emissive", "normal", "occlusion" };

static int Check_Fail (const gltf_load_t *in, const char *fmt, ...) KP_PRINTF (2, 3);

static int Check_Fail (const gltf_load_t *in, const char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Gltf_VFail (in->err, in->name, fmt, ap);
	va_end (ap);
	return 0;
}

static const char *Check_Name (const char *name, const char *none)
{
	return name ? name : none;
}

//=============================================================================
// limits

static int Check_Limits (const gltf_load_t *in)
{
	const cgltf_data	*data = in->data;
	cgltf_size			pi, total = 0;
	int					d, skinned = 0;

	if (data->materials_count > GLTF_MAX_MATERIALS)
		return Check_Fail (in, "the file has %u materials, the limit is %i", (unsigned)data->materials_count, GLTF_MAX_MATERIALS);
	for (d = 0; d < in->ndn; d++)
		if (in->dnl[d]->skin)
			skinned = 1;
	if (skinned && data->animations_count > RM_MAX_CLIPS)
		return Check_Fail (in, "the file has %u animation clips, the limit is %i", (unsigned)data->animations_count, RM_MAX_CLIPS);
	for (d = 0; d < in->ndn; d++)
		for (pi = 0; pi < in->dnl[d]->mesh->primitives_count; pi++)
		{
			const cgltf_primitive	*p = &in->dnl[d]->mesh->primitives[pi];
			const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
			cgltf_size				count = p->indices ? p->indices->count : pa ? pa->count : 0;

			if (count > GLTF_MAX_INDICES - total)
				return Check_Fail (in, "too many indices (more than %i)", GLTF_MAX_INDICES);
			total += count;
		}
	return 1;
}

//=============================================================================
// extras: keys and types, on every object that can carry them

static int Check_Extras (const gltf_load_t *in)
{
	const cgltf_data	*data = in->data;
	cgltf_size			ci, pi;
	char				what[96];
	int					d;

	for (ci = 0; ci < data->nodes_count; ci++)
	{
		_snprintf (what, sizeof(what) - 1, "node '%s'", Check_Name (data->nodes[ci].name, "(unnamed)"));
		what[sizeof(what) - 1] = 0;
		if (!Gltf_CheckExtrasOf (&data->nodes[ci].extras, what, in->err, in->name))
			return 0;
	}
	for (ci = 0; ci < data->materials_count; ci++)
	{
		_snprintf (what, sizeof(what) - 1, "material '%s'", Check_Name (data->materials[ci].name, "(unnamed)"));
		what[sizeof(what) - 1] = 0;
		if (!Gltf_CheckExtrasOf (&data->materials[ci].extras, what, in->err, in->name))
			return 0;
	}
	for (d = 0; d < in->ndn; d++)
	{
		const cgltf_mesh	*mesh = in->dnl[d]->mesh;

		if (!Gltf_CheckExtrasOf (&mesh->extras, "the mesh", in->err, in->name))
			return 0;
		for (pi = 0; pi < mesh->primitives_count; pi++)
		{
			_snprintf (what, sizeof(what) - 1, "primitive %u", (unsigned)pi);
			if (!Gltf_CheckExtrasOf (&mesh->primitives[pi].extras, what, in->err, in->name))
				return 0;
		}
	}
	return 1;
}

//=============================================================================
// emitter_frames on an emitter node, for an sfx entry the original has, within its frames

// the sfx entry an empty node marks (extras.kingpin.emitter, else its emitter_<n> name), -1: none
static int Check_EmitterEntry (const cgltf_node *n)
{
	int		k = -1;

	if (Gltf_KpInt (&n->extras, GK_EMITTER, &k) != 1)
		k = Gltf_EmitterNodeNumber (n->name);
	return k;
}

static int Check_EmitterFrames (const gltf_load_t *in, cgltf_size ci)
{
	const cgltf_data	*data = in->data;
	const rmodel_t		*orig = in->orig;
	const cgltf_node	*n = &data->nodes[ci];
	const char			*nn = Check_Name (n->name, "(unnamed)");
	char				fv[GLTF_EMITTER_FRAMES_MAX + 1], msg[160];
	byte				mask[128];
	int					k, e;
	cgltf_size			cj;

	if (Gltf_KpString (&n->extras, GK_EMITTER_FRAMES, fv, sizeof(fv)) <= 0)
		return 1;
	k = Check_EmitterEntry (n);
	if (k < 0 || n->mesh)
		return Check_Fail (in, "node '%s': extras.kingpin.emitter_frames belongs on an emitter node (an empty named emitter_<n>, or with extras.kingpin.emitter = n)", nn);
	for (e = 0; e < orig->num_emitters; e++)
		if (orig->emitters[e].entry == k)
			break;
	if (e == orig->num_emitters)
		return Check_Fail (in, "node '%s': extras.kingpin.emitter_frames: the original has no sfx entry %i (%i usable entries)", nn, k, orig->num_emitters);
	for (cj = 0; cj < ci; cj++)
		if (!data->nodes[cj].mesh && Check_EmitterEntry (&data->nodes[cj]) == k)
			return Check_Fail (in, "node '%s': extras.kingpin.emitter_frames: node '%s' comes first and marks sfx entry %i (the first one counts): put the key there or remove one",
				nn, Check_Name (data->nodes[cj].name, "(unnamed)"), k);
	if (!Gltf_FrameList (fv, orig->num_frames, mask, msg, sizeof(msg)))
		return Check_Fail (in, "node '%s': extras.kingpin.emitter_frames \"%s\": %s", nn, fv, msg);
	return 1;
}

static int Check_Emitters (const gltf_load_t *in)
{
	cgltf_size	ci;

	for (ci = 0; ci < in->data->nodes_count; ci++)
		if (!Check_EmitterFrames (in, ci))
			return 0;
	return 1;
}

//=============================================================================
// sub-objects: a multi-object original needs a number on every part of the replacement

static int Check_Subobjects (const gltf_load_t *in)
{
	char		missing[120];
	int			nmissing = 0, d, obj;
	cgltf_size	pi;

	missing[0] = 0;
	for (d = 0; d < in->ndn; d++)
		for (pi = 0; pi < in->dnl[d]->mesh->primitives_count; pi++)
		{
			const cgltf_primitive	*p = &in->dnl[d]->mesh->primitives[pi];
			int						l = (int)strlen (missing);

			if (Gltf_PrimSubobject (in->data, p, &obj))
			{
				if (obj < 0 || obj > 31)
					return Check_Fail (in, "primitive %u: sub-object number %i is out of range (0 to 31)", (unsigned)pi, obj);
				continue;
			}
			if (in->orig->num_objects <= 1 || ++nmissing > 4)
				continue;
			if (p->material && p->material->name)
				_snprintf (missing + l, sizeof(missing) - 1 - l, "%s'%s'", l ? ", " : "", p->material->name);
			else
				_snprintf (missing + l, sizeof(missing) - 1 - l, "%sprimitive %u", l ? ", " : "", (unsigned)pi);
			missing[sizeof(missing) - 1] = 0;
		}
	if (nmissing)
		return Check_Fail (in, "the original has %i sub-objects but %i part(s) of the replacement have no sub-object number (%s%s): set extras.kingpin.subobject on the primitive or its material, or end the material's name in .sub<N>",
			in->orig->num_objects, nmissing, missing, nmissing > 4 ? ", ..." : "");
	return 1;
}

//=============================================================================
// materials of the parts that are used: images and texture coordinates (refused when they cannot be honoured)

// a data: URI image; *mt: what its media type says it is
static int Check_DataUri (const gltf_load_t *in, const cgltf_image *im, const char *slot, const cgltf_material *m, const char **mt)
{
	if (!strncmp (im->uri, "data:image/png;", 15))
		*mt = "image/png";
	else if (!strncmp (im->uri, "data:image/jpeg;", 16))
		*mt = "image/jpeg";
	else
		*mt = "of another type";
	if (!strstr (im->uri, ";base64,"))
		return Check_Fail (in, "image '%s' (%s of material '%s'): a data: URI must be base64", Check_Name (im->name, "?"), slot, Check_Name (m->name, "?"));
	return 1;
}

// an image file beside the model, through the file system; *mt: its file name's type when the file gives none
static int Check_ImageFile (const gltf_load_t *in, const cgltf_image *im, const char *slot, const cgltf_material *m, const char **mt)
{
	char		gp[MAX_QPATH], msg[200] = "";
	const char	*dot;

	if (!Gltf_ImagePath (in->gpath, im->uri, gp, sizeof(gp), msg, sizeof(msg)))
		return Check_Fail (in, "image '%s' (%s of material '%s'): %s", Check_Name (im->name, "?"), slot, Check_Name (m->name, "?"), msg);
	dot = strrchr (gp, '.');
	if (!im->mime_type)
		*mt = dot && !_stricmp (dot, ".png") ? "image/png" : dot && (!_stricmp (dot, ".jpg") || !_stricmp (dot, ".jpeg")) ? "image/jpeg" : NULL;
	if (ri.FS_LoadFile (gp, NULL) <= 0)
		return Check_Fail (in, "image '%s' (%s of material '%s'): %s not found", Check_Name (im->name, "?"), slot, Check_Name (m->name, "?"), gp);
	return 1;
}

// the image of texture slot t: a PNG or JPEG the loader can read
static int Check_Image (const gltf_load_t *in, const cgltf_texture_view *tv, int t, const cgltf_material *m)
{
	const char			*slot = check_imageslot[t];
	const cgltf_image	*im;
	const char			*mt;

	if (!tv || !tv->texture)
		return 1;
	im = tv->texture->image;
	if (!im)
		return Check_Fail (in, "material '%s': the %s texture has no PNG or JPEG image source (WebP, KTX2 and other sources are not supported)", Check_Name (m->name, "?"), slot);
	mt = im->mime_type;
	if (im->uri && !strncmp (im->uri, "data:", 5))
	{
		if (!Check_DataUri (in, im, slot, m, &mt))
			return 0;
	}
	else if (im->uri)
	{
		if (!Check_ImageFile (in, im, slot, m, &mt))
			return 0;
	}
	else if (!im->buffer_view)
		return Check_Fail (in, "image '%s' (%s of material '%s') has no data", Check_Name (im->name, "?"), slot, Check_Name (m->name, "?"));
	if (!mt || (strcmp (mt, "image/png") && strcmp (mt, "image/jpeg")))
		return Check_Fail (in, "image '%s' (%s of material '%s') is %s: only PNG and JPEG are supported", Check_Name (im->name, "?"), slot, Check_Name (m->name, "?"),
			mt ? mt : "of an unknown type");
	return 1;
}

// texture coordinates (glTF 2.0 3.9.x textureInfo.texCoord, KHR_texture_transform texCoord): one set per material, and the primitive must have it
static int Check_TexCoords (const gltf_load_t *in, const cgltf_primitive *p, cgltf_size pi, const cgltf_material *m, const cgltf_texture_view *const *tv)
{
	const char	*mn = Check_Name (m->name, "(unnamed)");
	int			t, s, set = -1, set_slot = -1;

	for (t = 0; t < TS_NUM; t++)
	{
		if (!tv[t] || !tv[t]->texture)
			continue;
		s = Gltf_ViewSet (tv[t]);
		if (s < 0 || s > 1)
			return Check_Fail (in, "material '%s': %s uses TEXCOORD_%i: only TEXCOORD_0 and TEXCOORD_1 are read", mn, check_slotname[t], s);
		if (set >= 0 && s != set)
			return Check_Fail (in, "material '%s': %s uses TEXCOORD_%i but %s uses TEXCOORD_%i: the textures of one material must use one set",
				mn, check_slotname[set_slot], set, check_slotname[t], s);
		set = s;
		set_slot = t;
	}
	if (set >= 0 && !cgltf_find_accessor (p, cgltf_attribute_type_texcoord, set))
		return Check_Fail (in, "primitive %u: its material '%s' samples TEXCOORD_%i, which the primitive does not have", (unsigned)pi, mn, set);
	return 1;
}

// KHR_texture_transform of each slot: finite, and on the normalTexture only an offset and a positive scale
static int Check_Transforms (const gltf_load_t *in, const cgltf_material *m, const cgltf_texture_view *const *tv)
{
	const char	*mn = Check_Name (m->name, "(unnamed)");
	int			t;

	for (t = 0; t < TS_NUM; t++)
	{
		const cgltf_texture_transform	*x;

		if (!tv[t] || !tv[t]->texture || !tv[t]->has_transform)
			continue;
		x = &tv[t]->transform;
		if (!(fabs (x->offset[0]) < 1e6 && fabs (x->offset[1]) < 1e6 && fabs (x->rotation) < 1e6 && fabs (x->scale[0]) < 1e6 && fabs (x->scale[1]) < 1e6))
			return Check_Fail (in, "material '%s': KHR_texture_transform of %s has a value that is not finite or absurd", mn, check_slotname[t]);
		// a rotated or mirrored normal texture would need its sampled vector turned as well, which the tangent frame does not provide
		if (t == TS_NORMAL && (x->rotation != 0 || x->scale[0] <= 0 || x->scale[1] <= 0))
			return Check_Fail (in, "material '%s': KHR_texture_transform on the normalTexture may only offset and scale (positive): a rotation or a negative scale would turn the normals; rotate or mirror the image instead",
				mn);
	}
	return 1;
}

// the material's factors and strengths: finite, in their ranges
static int Check_Factors (const gltf_load_t *in, const cgltf_material *m)
{
	const char	*mn = Check_Name (m->name, "(unnamed)");
	int			t;

	if (m->normal_texture.texture && !(fabs (m->normal_texture.scale) < 1e6))
		return Check_Fail (in, "material '%s': normalTexture.scale is not finite (or absurdly large)", mn);
	if (m->occlusion_texture.texture && !(m->occlusion_texture.scale >= 0 && m->occlusion_texture.scale <= 1))
		return Check_Fail (in, "material '%s': occlusionTexture.strength must be 0 to 1", mn);
	for (t = 0; t < 3; t++)
		if (!(m->emissive_factor[t] >= 0 && m->emissive_factor[t] <= 1))
			return Check_Fail (in, "material '%s': emissiveFactor must be 0 to 1", mn);
	if (m->has_emissive_strength && !(m->emissive_strength.emissive_strength >= 0 && m->emissive_strength.emissive_strength < 1e6))
		return Check_Fail (in, "material '%s': KHR_materials_emissive_strength must be 0 or more", mn);
	if (m->has_pbr_metallic_roughness)
		for (t = 0; t < 4; t++)
			if (!(m->pbr_metallic_roughness.base_color_factor[t] >= 0 && m->pbr_metallic_roughness.base_color_factor[t] <= 1))
				return Check_Fail (in, "material '%s': baseColorFactor must be 0 to 1", mn);
	return 1;
}

// primitive pi of a drawn mesh: its material's texture coordinates, and the first time the material is seen, its images and values
static int Check_PrimMaterial (const gltf_load_t *in, const cgltf_mesh *mesh, cgltf_size pi)
{
	const cgltf_material		*m = mesh->primitives[pi].material;
	const cgltf_texture_view	*tv[TS_NUM];
	cgltf_size					k;
	int							t;

	if (!m)
		return 1;
	tv[TS_BASE] = m->has_pbr_metallic_roughness ? &m->pbr_metallic_roughness.base_color_texture : NULL;
	tv[TS_MR] = m->has_pbr_metallic_roughness ? &m->pbr_metallic_roughness.metallic_roughness_texture : NULL;
	tv[TS_EMISSIVE] = &m->emissive_texture;
	tv[TS_NORMAL] = &m->normal_texture;			// honoured with shading = pbr (Gltf_Materials; RM_PbrCheck rejects them without it)
	tv[TS_OCCLUSION] = &m->occlusion_texture;
	if (!Check_TexCoords (in, &mesh->primitives[pi], pi, m, tv))
		return 0;
	for (k = 0; k < pi; k++)
		if (mesh->primitives[k].material == m)
			return 1;			// the rest was checked for this material already
	for (t = 0; t < TS_NUM; t++)
		if (!Check_Image (in, tv[t], t, m))
			return 0;
	return Check_Transforms (in, m, tv) && Check_Factors (in, m);
}

static int Check_Materials (const gltf_load_t *in)
{
	cgltf_size	pi;
	int			d;

	for (d = 0; d < in->ndn; d++)
		for (pi = 0; pi < in->dnl[d]->mesh->primitives_count; pi++)
			if (!Check_PrimMaterial (in, in->dnl[d]->mesh, pi))
				return 0;
	return 1;
}

//=============================================================================
// what the file has that is not drawn: announced (normal and occlusion maps are drawn with shading = pbr; a required extension
// the loader does not implement was refused before)

static void Check_Notes (const gltf_load_t *in)
{
	const cgltf_data	*data = in->data;
	cgltf_size			ci, pi;
	int					d, color0 = 0;

	if (!in->report)
		return;
	for (d = 0; d < in->ndn; d++)
		for (pi = 0; pi < in->dnl[d]->mesh->primitives_count; pi++)
			if (cgltf_find_accessor (&in->dnl[d]->mesh->primitives[pi], cgltf_attribute_type_color, 0))
				color0++;
	if (color0)
		RM_Diag (RMD_IGNORED, in->label, 0, "COLOR_0 (vertex colours) on %i primitive(s): not drawn (glTF multiplies the base colour by it; this engine does not)", color0);
	for (ci = 0; ci < data->extensions_used_count; ci++)
		if (data->extensions_used[ci] && !Gltf_ExtensionSupported (data->extensions_used[ci]))
			RM_Diag (RMD_IGNORED, in->label, 0, "extension %s (not supported)", data->extensions_used[ci]);
}

//=============================================================================

int Gltf_Preflight (const gltf_load_t *in)
{
	if (!Check_Limits (in) || !Check_Extras (in) || !Check_Emitters (in) || !Check_Subobjects (in) || !Check_Materials (in))
		return 0;
	Check_Notes (in);
	return 1;
}
