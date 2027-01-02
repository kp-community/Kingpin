// One shell of a spot light's beam, added to the picture: brightest where the view looks straight through the shell,
// fading where it grazes it and towards the far end, and cut where the light does not reach (its shadow).
in vec3 v_world;
in vec3 v_normal;
in float v_along;
in float v_fogz;
uniform vec3 u_eye;	// the view's origin
uniform vec3 u_color;	// the light's colour times its beam strength, times the shell's share
uniform int u_light;	// the light's place in the block of its pass
const float GRAZE_POWER = 1.5;	// how fast a shell fades as the view turns edge on to it
const float REACH_POWER = 2.0;	// how fast it fades towards the far end
const float APEX_RAMP = 0.03;	// the part of the length over which it fades in from the apex
// the shell's share where the view meets it: full face on, none edge on
float beam_graze ()
{
	vec3 to_eye = u_eye - v_world;
	float dist = length (to_eye);
	float nlen = length (v_normal);
	if (dist <= 0.0 || nlen <= 0.0)
		return 0.0;
	return pow (abs (dot (v_normal / nlen, to_eye / dist)), GRAZE_POWER);
}
// the share along the beam: in from the apex over APEX_RAMP, out to nothing at the far end
float beam_reach ()
{
	return pow (max (1.0 - v_along, 0.0), REACH_POWER) * smoothstep (0.0, APEX_RAMP, v_along);
}
void main ()
{
	float strength = beam_graze () * beam_reach () * kp_SceneLightShadow (u_light, v_world) * kp_FogFraction (v_fogz);
	kp_FragColor = vec4 (u_color * strength, 1.0);
}
