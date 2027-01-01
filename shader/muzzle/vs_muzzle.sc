$input a_position, i_data0, i_data1, i_data2
$output v_color0, v_texcoord0, v_dir

#include <bgfx_shader.sh>

uniform mat4 u_myproj;

void main()
{
    vec2 dir = i_data0.zw;
    vec2 side = vec2(-dir.y, dir.x);
    // The quad is twice as big as the particle, for the soft border
    vec2 uv = a_position * 2.0;
    vec2 worldPos = i_data0.xy + dir * (uv.x * i_data1.x)
                    + side * (uv.y * i_data1.y);
    gl_Position = mul(u_myproj, vec4(worldPos, 0.0, 1.0));
    v_texcoord0 = vec4(uv, i_data1.zw);
    v_color0 = i_data2;
    v_dir = dir;
}
