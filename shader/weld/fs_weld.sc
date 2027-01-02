$input v_color, v_weld

// Tool of a repair drone at the hull of a ship: a flickering arc and sparks,
// which fly away from the hull and cool down from white to red.

#include <bgfx_shader.sh>

uniform vec4 u_time;

#define NUM_SPARKS 18
// Period of the random numbers, keeps them precise after a long time
#define PERIOD 251.0

float hash(vec2 p)
{
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

/** Distance to the line from a to b */
float segment(vec2 p, vec2 a, vec2 b)
{
    vec2 way = b - a;
    float t = clamp(dot(p - a, way) / max(dot(way, way), 1e-5), 0.0, 1.0);
    return length(p - a - t * way);
}

void main()
{
    // [m], 0: where the tool touches the hull, +y: away from the hull
    vec2 pos = v_weld.xy;
    float seed = v_weld.z;
    float extent = v_weld.w; // half size of the drawn area

    // The arc burns with short breaks
    float tick = mod(floor(u_time.x * 24.0), PERIOD);
    float strength = 0.5 + 0.5 * hash(vec2(tick, seed));
    float isOn = step(0.18, hash(vec2(floor(tick / 5.0), seed + 7.0)));
    float arc = strength * isOn;

    float dist = length(pos);
    float core = exp(-dist * dist / 0.05);
    float glow = exp(-dist * dist / 0.5);
    float halo = 0.3 / (1.0 + 2.0 * dist * dist);
    vec3 light = arc * (vec3_splat(3.5) * core
                        + v_color.rgb * (1.8 * glow + halo));

    for (int i = 0; i < NUM_SPARKS; ++i)
    {
        float id = float(i) + 17.0 * seed;
        float life = mix(0.25, 0.6, hash(vec2(id, 3.0)));
        float time = u_time.x / life + hash(vec2(id, 5.0));
        float cycle = mod(floor(time), PERIOD);
        float age = fract(time); // 0..1
        // Mostly flat above the hull
        float angle = mix(0.12, 3.02, hash(vec2(id, cycle + 11.0)));
        float reach = extent * mix(0.3, 0.9, hash(vec2(id + 31.0, cycle)));
        vec2 dir = vec2(cos(angle), sin(angle));
        // Slows down
        float head = reach * age * (2.0 - age);
        float tail = reach * max(age - 0.12, 0.0) * (2.12 - age);
        float gap = segment(pos, dir * tail, dir * head);
        float spark = exp(-gap * gap / 0.005)
                      + 0.25 * exp(-gap * gap / 0.05);
        vec3 color = mix(vec3(1.0, 0.95, 0.8), vec3(1.0, 0.32, 0.06), age);
        light += 2.8 * spark * (1.0 - age * age) * color;
    }

    // Nothing may be visible of the border of the drawn area
    light *= 1.0 - smoothstep(0.75, 1.0, dist / extent);
    gl_FragColor = vec4(vec3_splat(1.0) - exp(-light), 0.0);
}
