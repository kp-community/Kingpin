// The vertex stage of every post pass (kppost.c): the full-screen triangles, with each fragment's place in the picture
// (kp_UV) and in the pass's area (kp_AreaUV). The two uniforms are post_pass_prelude.glsl's too.
uniform vec4 kp_Area;
uniform vec2 kp_PictureSize;
out vec2 kp_UV;
out vec2 kp_AreaUV;
void main ()
{
	gl_Position = vec4 (kp_Position.xy, 0.0, 1.0);
	kp_AreaUV = kp_TexCoord0;
	kp_UV = (kp_Area.xy + kp_TexCoord0 * kp_Area.zw) / kp_PictureSize;
}
