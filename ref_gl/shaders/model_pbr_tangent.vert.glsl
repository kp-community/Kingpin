// The normal map's tangent frame at the vertex.
varying vec4 v_tangent;

// a morph model without tangent deltas keeps the base tangent: made perpendicular to this frame's normal (Gram-Schmidt) and given the
// normal's length again (the MikkTSpace frame is interpolated unnormalised, with T and N of one length per vertex)
void tangent_varying (vec3 n)
{
	vec4 t = pose_tangent ();
	float nn = dot (n, n);
	if (nn > 0.0)
	{
		vec3 g = t.xyz - n * (dot (n, t.xyz) / nn);
		float gg = dot (g, g);
		if (gg > 0.0)
			t.xyz = g * sqrt (nn / gg);
	}
	v_tangent = t;
}
