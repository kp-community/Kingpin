// The pbr lights (RM_PbrLights): the ambient and up to twelve lights in linear light, then the dynamic lights per pixel.
uniform vec4 u_light_mode;	// x 1: the table's ambient (here), y 1: no ceiling (model_pbr_finish)
uniform vec3 u_peak;
uniform vec3 u_ambient;
uniform vec3 u_table_light_direction;
uniform vec3 u_light_directions[12];
uniform vec3 u_light_radiances[12];
uniform vec4 u_dlight_position[8];
uniform vec4 u_dlight_color[8];
uniform float u_dlight_divisor;

vec3 pbr_ambient;

void pbr_light_sums (vec3 n, vec3 v)
{
	float nv = clamp (dot (n, v), 0.0, 1.0);
	pbr_ambient = u_ambient;
	if (u_light_mode.x > 0.5)
		pbr_ambient = to_linear (0.5 * u_peak * (1.0 + 0.3 * min (dot (n, u_table_light_direction), 0.0)));
	light_sum = pbr_ambient;
	diffuse_sum = vec3 (0.0);
	specular_sum = vec3 (0.0);
	for (int j = 0; j < 12; j++)
		pbr_add_light (n, v, nv, u_light_directions[j], u_light_radiances[j]);
}

// the dynamic lights, per pixel: each one's direction and distance from the pixel, and the falloff of `dlight response`.
// Its radiance is to_linear of the falloff times its colour, which already holds gl_modulate and lighting rgb. The light
// point and the twelve lights leave these lights out, so none is counted twice.
void pbr_dlight_sums (vec3 n, vec3 v, vec3 model_normal, bool front, vec3 position)
{
	float nv = clamp (dot (n, v), 0.0, 1.0);
	vec3 ng = normalize (front ? model_normal : -model_normal);
	for (int j = 0; j < 8; j++)
	{
		vec3 dd = u_dlight_position[j].xyz - position;
		float a = 0.0;
		if (u_dlight_color[j].w > 1.5)
		{
			// world: the world's formula, the distance in the surface's tangent plane against the intensity left after the distance to it
			float fdist = dot (dd, ng);
			float frad = u_dlight_position[j].w - abs (fdist);
			float fd = length (dd - ng * fdist);
			if (frad > 0.0 && fd < frad)
			{
				a = (frad - fd) / frad;
				a *= a;
			}
		}
		else
			a = max ((u_dlight_position[j].w - length (dd)) / u_dlight_divisor, 0.0);
		if (a > 0.0)
			pbr_add_light (n, v, nv, normalize (dd), to_linear (a * u_dlight_color[j].rgb));
	}
}
