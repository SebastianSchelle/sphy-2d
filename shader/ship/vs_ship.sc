$input a_position, i_data0, i_data1, i_data2, i_data3, i_data4
$output v_texcoord0
$output v_atlasUv
$output v_tileParams
$output v_color0
$output v_damage

#include <bgfx_shader.sh>

uniform mat4 u_myproj;

void main()
{
	float c = cos(i_data2.x);
	float s = sin(i_data2.x);

	vec2 scaled = a_position * i_data0.zw;
	vec2 transformed = vec2(
		scaled.x * c - scaled.y * s,
		scaled.x * s + scaled.y * c);
	vec2 worldPos = transformed + i_data0.xy;
	gl_Position = mul(u_myproj, vec4(worldPos, 0.0, 1.0));
	// Logo on a hull: i_data3 is its offset, 0 and its rotation on the hull,
	// see RenderEngine::queueShipLogo
	bool isLogo = i_data3.z == 0.0;
	vec4 tileParams = isLogo ? vec4(0.0, 0.0, 1.0, 1.0) : i_data3;
	vec2 tileScale = tileParams.zw;
	vec2 tileOffset = tileParams.xy;
	vec2 unitUv = a_position + 0.5;
	vec2 tileSt = unitUv * tileScale + tileOffset;
	// See RenderEngine::queueShipTexRect
	float removed = floor(i_data2.z / 4.0);
	v_texcoord0 = vec4(tileSt, i_data2.y, removed / 255.0);
	v_atlasUv = i_data1;
	v_tileParams = tileParams;
	v_color0 = i_data4;
	// Position on the texture [m], amount of damage, seed
	// The damage of a logo continues the one of the hull
	float lc = cos(i_data3.w);
	float ls = sin(i_data3.w);
	vec2 onHull = isLogo ? i_data3.xy + vec2(scaled.x * lc - scaled.y * ls,
											 scaled.x * ls + scaled.y * lc)
						 : scaled;
	v_damage = vec4(onHull, i_data2.z - 4.0 * removed, i_data2.w);
}
