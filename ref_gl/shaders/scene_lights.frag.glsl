// The scene's lights as a fragment stage reads them: the block KpLights of the pass being drawn (gl_rlightcore.h's
// rlblock_t, the same bytes), the shadow atlas on unit 8 and the pass's cookies on units 9 to 15. A program that lights
// with the scene's lights lists this part, and calls these functions in this order: the light's colour and direction
// from kp_SceneLightArriving, the surface's wrap from kp_SceneLightWrap, and the wrapped lights' sum through
// kp_SceneLightsFinish, whose result the pass adds to the picture.
struct KpLight
{
	vec4 origin_range;	// xyz the origin, w the range
	vec4 color_nearclip;	// rgb the colour, w the near plane as held
	vec4 forward_cone;	// xyz forward, w the cosine of half the cone (-2: a point light)
	vec4 up_inner;	// xyz up, w the cosine of half the inner cone
	vec4 shadow;	// x the first cell (-1: none), y the tangent of half a point light's face angle, z and w its depth terms (gl_rlightcore.h)
	vec4 cookie;	// x the cookie's unit (-1: none)
	mat4 clip;	// a spot's projection times its view: its cell and depth from a world point (gl_rlightcore.h)
};
layout(std140) uniform KpLights {
	vec4 kp_LightCounts;	// x the pass's lights, y the cells across the atlas, z a cell's side, w the cells down
	KpLight kp_Lights[16];
};
uniform sampler2DShadow s_tex8;	// the shadow atlas
uniform sampler2D s_tex9, s_tex10, s_tex11, s_tex12, s_tex13, s_tex14, s_tex15;	// the cookies

// The look. Each value is named once here.
const float kp_LightNearDistance0 = 20.0;	// up to this distance from a light a surface takes kp_LightNearShare0 of it
const float kp_LightNearShare0 = 0.32;
const float kp_LightNearDistance1 = 300.0;	// at this distance it takes kp_LightNearShare1; the share rises in a
const float kp_LightNearShare1 = 0.78;		// straight line through both and stops at 1
const float kp_LightWrapFloor = 0.22;		// the share a surface edge on to the light takes
const float kp_LightWrapSlope = 0.78;		// added times the cosine of the angle to the light: 1 facing it, 0 turned well away
const float kp_LightHeadroomTop = 1.05;		// a surface takes this share of a light,
const float kp_LightHeadroomSlope = 0.75;	// less this times its own brightness,
const float kp_LightHeadroomLeast = 0.22;	// held between this and 1
const float kp_LightShoulderKnee = 0.72;	// up to this brightness a lit surface shows its light in full
const float kp_LightShoulderRate = 1.85;	// above it the brightness levels off, (1 - knee) / this above the knee
const vec3 kp_LightLuma = vec3 (0.2126, 0.7152, 0.0722);	// a colour's brightness: the weights of red, green and blue

// how many lights this pass has
int kp_SceneLightCount ()
{
	return int (kp_LightCounts.x);
}

// the shadow atlas's texture coordinates of cell_uv (0 to 1 across the cell), held half a texel inside cell
vec2 kp_LightCellCoord (int cell, vec2 cell_uv)
{
	float side = kp_LightCounts.z;
	float across = max (kp_LightCounts.y, 1.0);
	vec2 corner = vec2 (float (cell % int (across)), float (cell / int (across))) * side;
	return (corner + clamp (cell_uv * side, vec2 (0.5), vec2 (side - 0.5))) / (vec2 (across, kp_LightCounts.w) * side);
}

// the 2 x 2 filtered share of a light that passes the depth comparison at a place in a cell
float kp_LightCellShare (int cell, vec2 cell_uv, float depth)
{
	return textureLod (s_tex8, vec3 (kp_LightCellCoord (cell, cell_uv), depth), 0.0);
}

// the share of a point light that reaches the point at direction from it: the face by the direction's largest axis,
// the place and depth in it by gl_rlightcore.h's rule
float kp_LightPointShadow (KpLight light, vec3 direction)
{
	vec3 a = abs (direction);
	int axis = (a.x >= a.y && a.x >= a.z) ? 0 : (a.y >= a.z ? 1 : 2);
	float along = direction[axis];
	int face = axis * 2 + (along < 0.0 ? 1 : 0);
	vec3 forward = vec3 (0.0);
	forward[axis] = along < 0.0 ? -1.0 : 1.0;
	vec3 up = axis == 2 ? vec3 (1.0, 0.0, 0.0) : vec3 (0.0, 0.0, 1.0);
	float depth = abs (along);
	vec3 right = cross (forward, up);
	vec2 plane = vec2 (dot (direction, right), dot (direction, up)) / (depth * light.shadow.y);
	float stored = light.shadow.z + light.shadow.w / depth;
	return kp_LightCellShare (int (light.shadow.x) + face, plane * 0.5 + 0.5, stored);
}

// the share of a spot that reaches world_position, by its clip matrix; 1 behind the spot or outside its cell
float kp_LightSpotShadow (KpLight light, vec3 world_position)
{
	vec4 clip = light.clip * vec4 (world_position, 1.0);
	if (clip.w <= 0.0)
		return 1.0;
	vec3 ndc = clip.xyz / clip.w;
	if (any (greaterThan (abs (ndc.xy), vec2 (1.0))))
		return 1.0;
	return kp_LightCellShare (int (light.shadow.x), ndc.xy * 0.5 + 0.5, ndc.z * 0.5 + 0.5);
}

// how much of light i reaches world_position: 1 with no shadow cell, else the share the shadow leaves
float kp_SceneLightShadow (int i, vec3 world_position)
{
	KpLight light = kp_Lights[i];
	if (light.shadow.x < 0.0)
		return 1.0;
	vec3 direction = world_position - light.origin_range.xyz;
	if (dot (direction, direction) < light.color_nearclip.w * light.color_nearclip.w)
		return 1.0;
	if (light.forward_cone.w < -1.5)
		return kp_LightPointShadow (light, direction);
	return kp_LightSpotShadow (light, world_position);
}

// the share of a light at a distance: a cubic fall-off that reaches 0 at the range, times the near ramp
float kp_LightFalloff (float distance_to_light, float range)
{
	float s = clamp (1.0 - distance_to_light / range, 0.0, 1.0);
	float near_slope = (kp_LightNearShare1 - kp_LightNearShare0) / (kp_LightNearDistance1 - kp_LightNearDistance0);
	float near_share = clamp (kp_LightNearShare0 + near_slope * (distance_to_light - kp_LightNearDistance0),
		kp_LightNearShare0, 1.0);
	return s * s * (3.0 - 2.0 * s) * near_share;
}

// a spot's share of a point by the angle from its axis: 1 inside the inner cone, 0 outside the outer one
float kp_LightCone (KpLight light, vec3 from_light)
{
	float outer = light.forward_cone.w;
	float t = clamp ((dot (from_light, light.forward_cone.xyz) - outer) / max (light.up_inner.w - outer, 1e-4), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

// the colour of a spot's cookie in the direction from the light: its middle on forward, its top towards up, the cone's
// circle touching its sides. Level 0 is read: inside a loop and a branch a lookup has no slope to pick a level from.
vec3 kp_LightCookie (KpLight light, vec3 from_light)
{
	float outer = light.forward_cone.w;
	vec3 forward = light.forward_cone.xyz;
	vec3 up = light.up_inner.xyz;
	float z = dot (from_light, forward);
	float half_width = sqrt (max (1.0 - outer * outer, 0.0)) / max (outer, 1e-4);
	vec2 plane = vec2 (dot (from_light, cross (forward, up)), dot (from_light, up)) / (max (z, 1e-4) * half_width);
	vec2 uv = vec2 (0.5 + 0.5 * plane.x, 0.5 - 0.5 * plane.y);
	int unit = int (light.cookie.x);
	if (unit == 9)  return textureLod (s_tex9, uv, 0.0).rgb;
	if (unit == 10) return textureLod (s_tex10, uv, 0.0).rgb;
	if (unit == 11) return textureLod (s_tex11, uv, 0.0).rgb;
	if (unit == 12) return textureLod (s_tex12, uv, 0.0).rgb;
	if (unit == 13) return textureLod (s_tex13, uv, 0.0).rgb;
	if (unit == 14) return textureLod (s_tex14, uv, 0.0).rgb;
	if (unit == 15) return textureLod (s_tex15, uv, 0.0).rgb;
	return vec3 (1.0);
}

// the colour of light i arriving at world_position, and the unit vector to the light
vec3 kp_SceneLightArriving (int i, vec3 world_position, out vec3 to_light)
{
	KpLight light = kp_Lights[i];
	vec3 offset = light.origin_range.xyz - world_position;
	float distance_to_light = length (offset);
	to_light = distance_to_light > 1e-4 ? offset / distance_to_light : vec3 (0.0, 0.0, 1.0);
	if (distance_to_light >= light.origin_range.w)
		return vec3 (0.0);
	vec3 color = light.color_nearclip.rgb * kp_LightFalloff (distance_to_light, light.origin_range.w);
	if (light.forward_cone.w > -1.5)
	{
		color *= kp_LightCone (light, -to_light);
		if (light.cookie.x >= 0.0)
			color *= kp_LightCookie (light, -to_light);
	}
	if (dot (color, color) <= 0.0)
		return vec3 (0.0);
	return color * kp_SceneLightShadow (i, world_position);
}

// the share of a light the surface takes, by its normal and the unit vector to the light
float kp_SceneLightWrap (vec3 normal, vec3 to_light)
{
	return clamp (kp_LightWrapFloor + kp_LightWrapSlope * dot (normal, to_light), 0.0, 1.0);
}

// brightness x rolled off: unchanged up to the knee, then rising ever slower to a top below 1
float kp_LightShoulder (float x)
{
	float span = (1.0 - kp_LightShoulderKnee) / kp_LightShoulderRate;
	float above = max (x - kp_LightShoulderKnee, 0.0);
	return min (x, kp_LightShoulderKnee) + span * (1.0 - exp (-above / span));
}

// what the pass adds to a picture of colour base for the summed light: a bright base takes less of the light, and
// the sum is rolled off below the display's top. 0 for no light, never negative
vec3 kp_SceneLightsFinish (vec3 base, vec3 light)
{
	float headroom = clamp (kp_LightHeadroomTop - kp_LightHeadroomSlope * dot (base, kp_LightLuma),
		kp_LightHeadroomLeast, 1.0);
	vec3 lit = base + light * headroom;
	vec3 shouldered_lit = vec3 (kp_LightShoulder (lit.r), kp_LightShoulder (lit.g), kp_LightShoulder (lit.b));
	vec3 shouldered_base = vec3 (kp_LightShoulder (base.r), kp_LightShoulder (base.g), kp_LightShoulder (base.b));
	return max (shouldered_lit - shouldered_base, vec3 (0.0));
}
