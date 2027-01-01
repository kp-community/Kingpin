// Dynamic lights per vertex, up to eight.
uniform vec4 u_dlight_position[8];
uniform vec4 u_dlight_color[8];

// adds the dynamic lights. dlight response vertex: (intensity - distance) / divisor. world: as the map's dynamic
// lights, ((r - d) / r) squared, r the intensity less the light's height above the vertex's tangent plane, d the
// distance across it
vec3 dlights_add (vec3 c, vec3 pos, vec3 n)
{
	for (int j = 0; j < 8; j++)
	{
		vec3 dd = u_dlight_position[j].xyz - pos;
		float a = 0.0;
		if (u_dlight_color[j].w > 1.5)
		{
			float fdist = dot (dd, n);
			float frad = u_dlight_position[j].w - abs (fdist);
			float fd = length (dd - n * fdist);
			if (frad > 0.0 && fd < frad)
			{
				a = (frad - fd) / frad;
				a *= a;
			}
		}
		else
			a = max ((u_dlight_position[j].w - length (dd)) / props_dlight_divisor (), 0.0);
		c += a * u_dlight_color[j].rgb;
	}
	return c;
}
