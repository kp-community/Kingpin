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
 * gl_rmgltfmat.c: the materials of a glTF replacement (gl_rmgltf.c, gl_rmgltfskin.c): factors, samplers, texture transforms and where
 * each texture's image is.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rmshare.h"
#include "gl_rmgltf.h"

// where the PNG / JPEG image of a texture view is: a byte range of the .glb (*ofs), else bytes copied into the arena (*ptr: an image
// in an external .bin or a data: URI), else a file beside the model (path). 0 when there is none
static int Gltf_ImageSource (const gltf_load_t *in, const cgltf_texture_view *tv, int *ofs, int *n, const byte **ptr, char *path)
{
	rm_arena_t			*arena = in->arena;
	const cgltf_image	*im = tv && tv->texture ? tv->texture->image : NULL;
	const byte			*d;

	*ofs = -1;
	*n = 0;
	*ptr = NULL;
	path[0] = 0;
	if (!im)
		return 0;
	if (im->uri && !strncmp (im->uri, "data:", 5))
	{
		const char	*b64 = strstr (im->uri, ";base64,");
		void		*out = NULL;
		cgltf_size	sz, l;
		cgltf_options	o;

		if (!b64)
			return 0;
		b64 += 8;
		l = strlen (b64);
		while (l && b64[l - 1] == '=')
			l--;
		sz = l * 3 / 4;
		memset (&o, 0, sizeof(o));
		if (cgltf_load_buffer_base64 (&o, sz, b64, &out) != cgltf_result_success || !out || sz <= 8)
		{
			free (out);
			return 0;
		}
		if (!arena->sizing)
		{
			byte	*copy = (byte *)RM_Alloc (arena, sz);

			memcpy (copy, out, sz);
			*ptr = copy;
		}
		else
			RM_Alloc (arena, sz);
		*n = (int)sz;
		free (out);
		return 1;
	}
	if (im->uri)
	{
		char	msg[200];

		if (!Gltf_ImagePath (in->gpath, im->uri, path, MAX_QPATH, msg, sizeof(msg)))
		{
			path[0] = 0;
			return 0;
		}
		return 1;
	}
	if (!im->buffer_view)
		return 0;
	d = (const byte *)cgltf_buffer_view_data (im->buffer_view);
	if (!d || im->buffer_view->size <= 8)
		return 0;
	*n = (int)im->buffer_view->size;
	if (d >= in->glb && d + im->buffer_view->size <= in->glb + in->len)
	{
		*ofs = (int)(d - in->glb);
		return 1;
	}
	// an external buffer (freed after the load): the image's bytes go into the arena
	{
		byte	*copy = (byte *)RM_Alloc (arena, im->buffer_view->size);

		if (!arena->sizing)
			memcpy (copy, d, im->buffer_view->size);
		*ptr = copy;
	}
	return 1;
}

// a texture view's sampler (glTF 2.0 3.8.4: wrapping MUST be followed, filtering SHOULD) and KHR_texture_transform, into the material's slot
static void Gltf_ViewInfo (rm_material_t *dst, int slot, const cgltf_texture_view *tv)
{
	float	*x = dst->xf[slot];

	x[0] = 1; x[1] = 0; x[2] = 0;
	x[3] = 0; x[4] = 1; x[5] = 0;
	memset (dst->samp[slot], 0, sizeof(dst->samp[slot]));
	if (!tv || !tv->texture)
		return;
	if (tv->texture->sampler)
	{
		const cgltf_sampler	*sm = tv->texture->sampler;

		dst->samp[slot][0] = (int)sm->wrap_s;
		dst->samp[slot][1] = (int)sm->wrap_t;
		dst->samp[slot][2] = (int)sm->min_filter;
		dst->samp[slot][3] = (int)sm->mag_filter;
	}
	if (tv->has_transform)
	{
		// KHR_texture_transform: uv' = T * R * S * (u, v, 1), R = mat3 (cos, sin, 0, -sin, cos, 0, 0, 0, 1) (column-major, the extension's GLSL)
		const cgltf_texture_transform	*t = &tv->transform;
		double							c = cos (t->rotation), s = sin (t->rotation);

		x[0] = (float)(c * t->scale[0]);	x[1] = (float)(-s * t->scale[1]);	x[2] = t->offset[0];
		x[3] = (float)(s * t->scale[0]);	x[4] = (float)(c * t->scale[1]);	x[5] = t->offset[1];
		if (x[0] != 1 || x[1] != 0 || x[2] != 0 || x[3] != 0 || x[4] != 1 || x[5] != 0)
			dst->has_xf = 1;
	}
}

// two texture slots' transforms (rm_material_t.xf) are the same
static int Gltf_SameTransform (const float a[6], const float b[6])
{
	int		k;

	for (k = 0; k < 6; k++)
		if (a[k] != b[k])
			return 0;
	return 1;
}

// the materials of the file (all of them: a model has a handful): factors, the embedded images as byte ranges of the .glb, samplers,
// texture transforms, emission, double-sidedness, the texture coordinate set (Gltf_Preflight, gl_rmgltfcheck.c, rejected what cannot be honoured)
void Gltf_Materials (const gltf_load_t *in, rmodel_t *rm)
{
	const cgltf_data	*data = in->data;
	cgltf_size			i;
	int					m;

	if (data->materials_count == 0 || data->materials_count > GLTF_MAX_MATERIALS)
		return;			// (more than the limit was rejected by Gltf_Preflight)
	rm->num_materials = (int)data->materials_count;
	rm->materials = (rm_material_t *)RM_AllocArray (in->arena, data->materials_count, sizeof(rm_material_t));
	for (i = 0; i < data->materials_count; i++)
	{
		const cgltf_material	*src = &data->materials[i];
		rm_material_t			*dst = &rm->materials[i];
		const cgltf_texture_view	*bv = src->has_pbr_metallic_roughness ? &src->pbr_metallic_roughness.base_color_texture : NULL;
		const cgltf_texture_view	*mv = src->has_pbr_metallic_roughness ? &src->pbr_metallic_roughness.metallic_roughness_texture : NULL;
		float					strength = src->has_emissive_strength ? src->emissive_strength.emissive_strength : 1.0f;
		int						k;

		dst->image_ofs = -1;
		dst->mr_ofs = -1;
		dst->emis_ofs = -1;
		dst->nrm_ofs = -1;
		dst->occ_ofs = -1;
		dst->nrm_scale = 1;
		dst->occ_strength = 1;
		dst->shading = -1;
		{
			// extras.kingpin.shading (checked by Gltf_Preflight)
			char	sv[16];

			if (Gltf_KpString (&src->extras, GK_SHADING, sv, sizeof(sv)) > 0)
				dst->shading = !strcmp (sv, "pbr") ? RMP_SHADING_PBR : RMP_SHADING_RETAIL;
		}
		dst->roughness = 1;
		dst->base[0] = dst->base[1] = dst->base[2] = dst->base[3] = 1;
		if (src->name)
		{
			strncpy (dst->name, src->name, sizeof(dst->name) - 1);
			dst->name[sizeof(dst->name) - 1] = 0;
		}
		dst->alpha_mode = src->alpha_mode == cgltf_alpha_mode_mask ? 1 : src->alpha_mode == cgltf_alpha_mode_blend ? 2 : 0;
		dst->alpha_cutoff = src->alpha_cutoff;
		dst->double_sided = src->double_sided ? 1 : 0;
		Gltf_ViewInfo (dst, RM_TEX_BASE, bv);
		Gltf_ViewInfo (dst, RM_TEX_MR, mv);
		Gltf_ViewInfo (dst, RM_TEX_EMIS, &src->emissive_texture);
		Gltf_ViewInfo (dst, RM_TEX_NORMAL, &src->normal_texture);
		Gltf_ViewInfo (dst, RM_TEX_OCCL, &src->occlusion_texture);
		dst->emis_tex = src->emissive_texture.texture != NULL;
		// the normal and occlusion textures (glTF 2.0 3.9.4, 3.9.5): scale, strength; the image bytes like the other slots
		if (src->normal_texture.texture)
		{
			dst->has_nrm = 1;
			dst->nrm_scale = src->normal_texture.scale;
			Gltf_ImageSource (in, &src->normal_texture, &dst->nrm_ofs, &dst->nrm_len, &dst->src_ptr[RM_TEX_NORMAL], dst->src_path[RM_TEX_NORMAL]);
		}
		if (src->occlusion_texture.texture)
		{
			const cgltf_texture_view	*o = &src->occlusion_texture;

			dst->has_occ = 1;
			dst->occ_strength = o->scale;		// (cgltf keeps occlusionTexture.strength in scale)
			// the same image as the metallic-roughness texture with the same sampler, set and transform (glTF's ORM packing): one texture unit
			dst->occ_same = mv && mv->texture && (mv->texture == o->texture || (mv->texture->image == o->texture->image && mv->texture->sampler == o->texture->sampler))
				&& Gltf_ViewSet (mv) == Gltf_ViewSet (o) && Gltf_SameTransform (dst->xf[RM_TEX_MR], dst->xf[RM_TEX_OCCL]);
			Gltf_ImageSource (in, o, &dst->occ_ofs, &dst->occ_len, &dst->src_ptr[RM_TEX_OCCL], dst->src_path[RM_TEX_OCCL]);
		}
		dst->uvset = 0;
		if (bv && bv->texture)
			dst->uvset = Gltf_ViewSet (bv);
		else if (mv && mv->texture)
			dst->uvset = Gltf_ViewSet (mv);
		else if (src->emissive_texture.texture)
			dst->uvset = Gltf_ViewSet (&src->emissive_texture);
		else if (src->normal_texture.texture)
			dst->uvset = Gltf_ViewSet (&src->normal_texture);
		else if (src->occlusion_texture.texture)
			dst->uvset = Gltf_ViewSet (&src->occlusion_texture);
		for (k = 0; k < 3; k++)
			dst->emis[k] = src->emissive_factor[k] * strength;
		Gltf_ImageSource (in, &src->emissive_texture, &dst->emis_ofs, &dst->emis_len, &dst->src_ptr[RM_TEX_EMIS], dst->src_path[RM_TEX_EMIS]);
		if (!src->has_pbr_metallic_roughness)
			continue;
		dst->metallic = src->pbr_metallic_roughness.metallic_factor;
		dst->roughness = src->pbr_metallic_roughness.roughness_factor;
		memcpy (dst->base, src->pbr_metallic_roughness.base_color_factor, sizeof(dst->base));
		if (!(dst->metallic >= 0 && dst->metallic <= 1))
			dst->metallic = 0;
		if (!(dst->roughness >= 0 && dst->roughness <= 1))
			dst->roughness = 1;
		dst->spec = dst->metallic > 0.01f;
		// the metallicRoughness texture (G = roughness * roughnessFactor, B = metallic * metallicFactor) and the base colour texture
		Gltf_ImageSource (in, mv, &dst->mr_ofs, &dst->mr_len, &dst->src_ptr[RM_TEX_MR], dst->src_path[RM_TEX_MR]);
		Gltf_ImageSource (in, bv, &dst->image_ofs, &dst->image_len, &dst->src_ptr[RM_TEX_BASE], dst->src_path[RM_TEX_BASE]);
	}
	for (m = 0; m < rm->num_meshes; m++)
		if (rm->meshes[m].material > 0 && rm->materials[rm->meshes[m].material - 1].spec)
			rm->has_spec = 1;
}
