$input a_position, a_color0, a_texcoord0, a_texcoord1, a_texcoord2, a_texcoord3
$output v_color0, v_frame, v_state, v_iconUv, v_iconSize

#include <bgfx_shader.sh>

uniform mat4 u_myproj;

void main()
{
    gl_Position = mul(u_myproj, vec4(a_position, 0.0, 1.0));
    v_color0 = a_color0;
    v_frame = a_texcoord0;
    v_state = a_texcoord1;
    v_iconUv = a_texcoord2;
    v_iconSize = a_texcoord3;
}
