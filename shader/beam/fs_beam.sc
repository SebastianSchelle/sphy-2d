$input v_color, v_beam, v_param

// Beam of light: a hot core inside a gaussian body and a wide, faint halo.
// Everything is calculated as an amount of light first and converted to a
// color at the end, so bright parts become white instead of a flat color.

#include <bgfx_shader.sh>

uniform vec4 u_time;

// Period of the noise [cells], keeps it precise after a long time
#define PERIOD 256.0

float hash(vec2 p)
{
    p.x = mod(p.x, PERIOD);
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

/** Smooth random curve, 0..1. Each row is an own curve. */
float noise(float x, float row)
{
    float i = floor(x);
    float f = x - i;
    f = f * f * (3.0 - 2.0 * f);
    return mix(hash(vec2(i, row)), hash(vec2(i + 1.0, row)), f);
}

/** Noise with structures of the size 1 / freq, moving along the beam */
float flow(float x, float freq, float speed, float row)
{
    float moved = fract(u_time.x * speed * freq / PERIOD) * PERIOD;
    return noise(x * freq - moved + PERIOD, row);
}

float gauss(float x, float sigma)
{
    float q = x / sigma;
    return exp(-0.5 * q * q);
}

void main()
{
    // All lengths are in beam widths
    float x = v_beam.x;       // along the beam, 0: start
    float y = v_beam.y;       // distance to the center line
    float len = v_beam.z;
    float seed = v_beam.w;
    float power = v_param.x;
    float hit = v_param.y;    // 1: ends at an object, 0: in empty space
    float extent = v_param.z; // half size of the drawn area

    // Irregularities: the beam is slightly bent, changes its width and
    // transports brighter and darker sections
    float bend = (flow(x, 0.11, 9.0, seed) - 0.5) * 0.24
                 + (flow(x, 0.45, 17.0, seed + 1.0) - 0.5) * 0.14;
    bend *= smoothstep(0.0, 3.0, x);
    float yb = y - bend;
    float swell = 0.8 + 0.4 * flow(x, 0.19, 14.0, seed + 2.0);
    float streaks = 0.65 * flow(x, 0.23, 38.0, seed + 3.0)
                    + 0.35 * flow(x, 0.9, 55.0, seed + 4.0);
    float energy = 0.45 + 1.1 * streaks;
    float flicker = 0.94 + 0.12 * noise(fract(u_time.x * 17.0 / PERIOD) * PERIOD,
                                        seed + 5.0);

    // Profile across the beam. The body is as bright as half its maximum at
    // the configured width.
    float core = gauss(yb, 0.17 * swell);
    float body = gauss(yb, 0.42 * swell);
    float halo = 0.2 * gauss(y, 1.2) + 0.07 / (1.0 + 1.5 * y * y);

    // Soft ends. Without a hit the beam loses its light in the last part.
    float start = smoothstep(-0.35, 0.35, x);
    float endHit = 1.0 - smoothstep(-0.35, 0.35, x - len);
    float endFree = 1.0 - smoothstep(0.8 * len, len, x);
    float along = start * mix(endFree, endHit, hit);

    // Light at the emitter and where the beam hits
    float d1 = length(vec2(x, y));
    float d2 = length(vec2(x - len, y));
    float glow1 = 0.5 * gauss(d1, 0.55) + 0.12 * gauss(d1, 1.3);
    float pulse = 0.75 + 0.5 * noise(fract(u_time.x * 23.0 / PERIOD) * PERIOD,
                                     seed + 6.0);
    float glow2 = hit * pulse * (1.3 * gauss(d2, 0.5) + 0.3 * gauss(d2, 1.5));

    float white = core * energy * along + 0.8 * glow1 * gauss(d1, 0.4)
                  + 1.2 * glow2 * gauss(d2, 0.45);
    float colored = (body * energy + halo) * along + glow1 + glow2;

    // Nothing may be visible of the border of the drawn area
    float outside = max(max(-x, x - len), 0.0);
    float border = 1.0 - smoothstep(0.6, 1.0, length(vec2(outside, y)) / extent);

    vec3 color = v_color.rgb;
    float brightest = max(max(color.r, color.g), max(color.b, 0.001));
    vec3 light = color * colored + vec3_splat(1.8 * brightest) * white;
    light *= power * flicker * border;

    // Exposure like a camera
    vec3 result = vec3_splat(1.0) - exp(-light);

    // Hides the steps of very dark gradients
    float dither = fract(52.9829189
                         * fract(dot(gl_FragCoord.xy,
                                     vec2(0.06711056, 0.00583715))));
    result += (dither - 0.5) / 255.0 * step(0.001, result.r + result.g + result.b);
    gl_FragColor = vec4(max(result, vec3_splat(0.0)), 0.0);
}
