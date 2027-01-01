$input v_texcoord0, v_atlasUv, v_tileParams, v_color0

#include <bgfx_shader.sh>

SAMPLER2DARRAY(u_texArray,  0);

#include "tile-uv.sc"

void main()
{
	vec2 tileSt = v_texcoord0.xy;
	vec2 tileScale = v_tileParams.zw;
	bool tiling = (abs(tileScale.x - 1.0) > 0.0001) || (abs(tileScale.y - 1.0) > 0.0001);

	vec2 t = tiling ? tileLocalUv(tileSt, tileScale) : clamp(tileSt, 0.0, 1.0);

	vec3 atlasUv = vec3(v_atlasUv.xy + t * v_atlasUv.zw, v_texcoord0.z);
	vec4 texColor = tiling
		? texture2DArrayLod(u_texArray, atlasUv, 0.0)
		: texture2DArray(u_texArray, atlasUv);
	float outA = texColor.a * v_color0.a;
	vec4 finalColor = vec4(texColor.rgb * v_color0.rgb * v_color0.a, outA);
	if (outA < 0.001)
		discard;
	gl_FragColor = finalColor;
}
