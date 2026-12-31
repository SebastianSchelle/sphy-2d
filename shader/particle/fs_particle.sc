$input v_color0, v_texcoord0

// Glowing gas: white-hot when it is ejected, then it takes the color of the
// fire, gets darker and dissolves. Many particles add up to a flame.

#include <bgfx_shader.sh>

float hash(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float noise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x),
               mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x),
               f.y);
}

void main()
{
    vec2 uv = v_texcoord0.xy;  // -1..1
    float age = v_texcoord0.z; // 0..1
    float seed = v_texcoord0.w;
    vec3 color = v_color0.rgb;
    float power = v_color0.a;

    float r2 = dot(uv, uv);
    float shape = exp(-5.0 * r2) * (1.0 - smoothstep(0.7, 1.0, r2));

    // Old gas gets ragged
    vec2 np = vec2(uv.x * 1.6 - age * 2.0, uv.y * 2.2) + seed * 97.0 + 10.0;
    float n = 0.65 * noise(np) + 0.35 * noise(np * 2.3);
    shape *= mix(1.0, smoothstep(0.25, 0.75, n) * 1.4, smoothstep(0.0, 0.6, age));

    float cooling = 1.0 - age;
    float brightest = max(max(color.r, color.g), max(color.b, 0.001));
    vec3 hot = color * 0.9 * cooling + vec3_splat(brightest) * pow(cooling, 6.0);
    vec3 light = hot * shape * power * smoothstep(0.0, 0.35, cooling);
    gl_FragColor = vec4(vec3_splat(1.0) - exp(-light), 0.0);
}
