$input a_position, a_color0, a_texcoord0
$output v_color, v_weld

#include <bgfx_shader.sh>

uniform mat4 u_myproj;

void main()
{
    gl_Position = mul(u_myproj, vec4(a_position, 0.0, 1.0));
    v_color = a_color0;
    v_weld = a_texcoord0;
}
