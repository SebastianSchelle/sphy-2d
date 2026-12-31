$input a_position, a_color0, a_texcoord0, a_texcoord1
$output v_color, v_beam, v_param

#include <bgfx_shader.sh>

void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 0.0, 1.0));
    v_color = a_color0;
    v_beam = a_texcoord0;
    v_param = a_texcoord1;
}
