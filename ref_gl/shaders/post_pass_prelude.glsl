uniform vec4 kp_Area;
uniform vec2 kp_PictureSize;
uniform vec4 kp_Params[8];
uniform sampler2D kp_Picture;
uniform sampler2D kp_Image0;
uniform sampler2D kp_Image1;
uniform sampler2D kp_Image2;
uniform sampler2D kp_Image3;
in vec2 kp_UV;
in vec2 kp_AreaUV;
vec4 kp_Sample (vec2 uv)
{
	vec2 lo = (kp_Area.xy + 0.5) / kp_PictureSize;
	vec2 hi = (kp_Area.xy + kp_Area.zw - 0.5) / kp_PictureSize;
	return texture (kp_Picture, clamp (uv, lo, hi));
}
#line 1
