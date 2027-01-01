$input v_texcoord0

#include <bgfx_shader.sh>

// Clouds below the ships. Own shader, as the order of the shaders in the manifest
// is the drawing order.
#define DUST_LAYERS 3
#include "space-dust.sc"

void main()
{
	gl_FragColor = spaceDust(v_texcoord0, gl_FragCoord.xy);
}
