$input v_color0, v_texcoord0, v_dir

// Fire, smoke and debris of turrets and impacts. Fire is light which is added
// (alpha 0), smoke and debris cover what is below. All are in one draw call, so
// the blending is premultiplied.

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

/** Several layers of noise, 0..1 */
float fbm(vec2 p)
{
    return 0.55 * noise(p) + 0.29 * noise(p * 2.13 + 17.0)
           + 0.16 * noise(p * 4.31 + 41.0);
}

vec4 fire(vec2 uv, float age, float seed, vec3 color, float power)
{
    float r2 = dot(uv, uv);
    float shape = exp(-4.5 * r2) * (1.0 - smoothstep(0.7, 1.0, r2));
    // Tongues, they are torn apart when the gas expands
    vec2 np = vec2(uv.x * 1.5 - age * 2.5, uv.y * 2.6) + seed * 97.0 + 10.0;
    float n = fbm(np);
    shape *= mix(1.0, smoothstep(0.3, 0.7, n) * 1.5, smoothstep(0.0, 0.4, age));

    // White-hot, then the color of the fire, at the end a dark glow
    float cooling = 1.0 - age;
    float brightest = max(max(color.r, color.g), max(color.b, 0.001));
    vec3 hot = color * 1.1 * cooling
               + vec3_splat(1.3 * brightest) * pow(cooling, 5.0);
    hot = mix(hot, hot * color / brightest, smoothstep(0.4, 1.0, age));
    vec3 light = hot * shape * power * smoothstep(0.0, 0.3, cooling);
    return vec4(vec3_splat(1.0) - exp(-light), 0.0);
}

vec4 smoke(vec2 uv, vec2 dir, float age, float seed, vec3 color, float power)
{
    // The cloud curls while it expands
    vec2 offset = vec2_splat(seed * 61.0);
    vec2 warp = vec2(noise(uv * 1.7 + offset + age * 0.8),
                     noise(uv * 1.7 + offset + 23.0 - age * 0.8)) - 0.5;
    vec2 p = uv + 0.55 * warp;
    float n = fbm(p * 2.2 + offset);
    float r = length(p);
    float density = 1.0 - smoothstep(0.25, 0.85, r + 0.5 * (0.5 - n));
    // It dissolves from the thin parts on
    density *= smoothstep(age * 0.75 - 0.1, age * 0.75 + 0.3, n + 0.15);
    density *= 1.0 - smoothstep(0.75, 1.0, length(uv));
    float fade = smoothstep(0.0, 0.06, age) * (1.0 - age) * (1.0 - age);
    float alpha = clamp(density * fade * power, 0.0, 1.0);

    // Lit by distant stars, so the cloud gets some depth
    vec2 world = uv.x * dir + uv.y * vec2(-dir.y, dir.x);
    float shade = 0.75 + 0.35 * (n - 0.5) * 2.0
                  - 0.25 * dot(world, vec2(0.6, 0.8));
    // Still glowing inside directly after the shot
    vec3 glow = vec3(1.0, 0.45, 0.15) * 1.2 * exp(-age * 22.0);
    return vec4((color * max(shade, 0.15) + glow) * alpha, alpha);
}

vec4 spark(vec2 uv, float age, vec3 color, float power)
{
    // Bright head, the tail gets thinner
    float t = 0.5 * uv.x + 0.5;
    float width = 0.15 + 0.75 * t;
    float across = uv.y / width;
    float shape = exp(-4.0 * across * across) * t * t
                  * (1.0 - smoothstep(0.85, 1.0, t))
                  * (1.0 - smoothstep(0.8, 1.0, abs(uv.y)));
    float cooling = 1.0 - age;
    vec3 light = (color + vec3_splat(0.9) * pow(cooling, 3.0)) * shape * power
                 * 2.2 * cooling;
    return vec4(vec3_splat(1.0) - exp(-light), 0.0);
}

vec2 toWorld(vec2 v, vec2 dir)
{
    return v.x * dir + v.y * vec2(-dir.y, dir.x);
}

// Same direction as for the smoke
#define LIGHT_DIR vec2(-0.6, -0.8)

vec4 stone(vec2 uv, vec2 dir, float age, float seed, vec3 color, float power)
{
    // Irregular polygon
    float corner = (atan2(uv.y, uv.x) / 6.2831853 + 0.5) * 7.0;
    float i = floor(corner);
    float r0 = hash(vec2(i, seed * 91.0));
    float r1 = hash(vec2(mod(i + 1.0, 7.0), seed * 91.0));
    float radius = 0.55 + 0.4 * mix(r0, r1, corner - i);
    float d = length(uv) - radius;
    float aa = max(fwidth(d), 0.001);
    float mask = clamp(0.5 - d / aa, 0.0, 1.0);

    // Facets, one side is lit
    float facet = hash(vec2(i, seed * 53.0 + 7.0));
    float light = dot(toWorld(uv / radius, dir), LIGHT_DIR);
    vec3 result = color * (0.75 + 0.55 * light + 0.35 * (facet - 0.5));
    // Hot directly after the hit
    result += vec3(1.0, 0.4, 0.1) * 0.5 * exp(-age * 14.0);
    float alpha = mask * power * (1.0 - smoothstep(0.75, 1.0, age));
    return vec4(max(result, vec3_splat(0.02)) * alpha, alpha);
}

vec4 metal(vec2 uv, vec2 dir, float age, float seed, vec3 color, float power)
{
    // Torn piece of a plate
    float slope = mix(-0.35, 0.35, hash(vec2(seed * 71.0, 3.0)));
    float halfWidth = 0.65 + slope * uv.x
                      + 0.2 * (hash(vec2(floor(uv.x * 2.5), seed * 37.0)) - 0.5);
    vec2 q = vec2(abs(uv.x + 0.3 * uv.y) - 0.8, abs(uv.y) - halfWidth);
    float d = max(q.x, q.y);
    float aa = max(fwidth(uv.y), 0.001);
    float mask = clamp(0.5 - d / aa, 0.0, 1.0);

    // Flashes when it turns into the light
    float glint = pow(abs(dot(dir, LIGHT_DIR)), 10.0);
    vec3 result = color * (0.55 + 0.25 * uv.y) + vec3_splat(0.9 * glint);
    result += vec3(1.0, 0.45, 0.12) * 1.1 * exp(-age * 7.0);
    float alpha = mask * power * (1.0 - smoothstep(0.75, 1.0, age));
    return vec4(result * alpha, alpha);
}

/** Part of a wreck which tumbles through space, freshly torn out */
vec4 scrap(vec2 uv, vec2 dir, float age, float seed, vec3 color, float power)
{
    // It is flat and turns around its long axis, so it gets narrow and wide
    float phase = 6.2831853 * hash(vec2(seed * 83.0, 5.0));
    float turn = phase + (9.0 + 16.0 * hash(vec2(seed * 47.0, 9.0))) * age;
    float facing = cos(turn);
    float flat_ = max(abs(facing), 0.12);
    vec2 q = vec2(uv.x, uv.y / flat_);

    // Torn plate, angled profile or strut with cross beams
    float shape = hash(vec2(seed * 29.0, 13.0));
    float torn = 0.22 * (hash(vec2(floor(q.y * 3.0 + 4.0), seed * 61.0)) - 0.5);
    float d;
    if (shape < 0.5)
    {
        float slope = mix(-0.4, 0.4, hash(vec2(seed * 17.0, 21.0)));
        d = max(abs(q.x + torn) - 0.78, abs(q.y + slope * q.x) - 0.6);
        vec2 hole = vec2(mix(-0.4, 0.4, hash(vec2(seed, 3.0))), 0.1);
        d = max(d, 0.2 - length(q - hole));
    }
    else if (shape < 0.75)
    {
        float leg = max(abs(q.x + torn) - 0.85, abs(q.y + 0.45) - 0.22);
        d = min(leg, max(abs(q.x + 0.6) - 0.22, abs(q.y) - 0.7));
    }
    else
    {
        float rail = max(abs(q.x + torn) - 0.9, abs(abs(q.y) - 0.45) - 0.13);
        float beams = max(abs(fract(q.x * 1.6) - 0.5) - 0.14,
                          max(abs(q.y) - 0.5, abs(q.x) - 0.85));
        d = min(rail, beams);
    }
    float aa = max(fwidth(d), 0.001);
    float mask = clamp(0.5 - d / aa, 0.0, 1.0);

    // Both sides have a different brightness, it flashes when it faces the sun
    float light = 0.5 + 0.3 * facing + 0.2 * dot(dir, LIGHT_DIR);
    float glint = pow(abs(sin(turn + 0.6)), 24.0);
    vec3 result = color * max(light, 0.18) * (0.85 + 0.25 * noise(q * 5.0))
                  + vec3(0.9, 0.95, 1.0) * 0.7 * glint;
    // The torn edges glow and cool down, from white to red
    float heat = exp(-age * 5.0) * smoothstep(-0.32, 0.0, d);
    result += mix(vec3(1.0, 0.16, 0.02), vec3(1.0, 0.75, 0.4), heat) * 1.6 * heat;
    float alpha = mask * power * (1.0 - smoothstep(0.7, 1.0, age));
    return vec4(result * alpha, alpha);
}

void main()
{
    vec2 uv = v_texcoord0.xy;   // -1..1
    float age = v_texcoord0.z;  // 0..1
    float kind = floor(v_texcoord0.w);  // see gfx::ParticleKind
    float seed = v_texcoord0.w - kind;
    vec3 color = v_color0.rgb;
    float power = v_color0.a;
    if (kind < 0.5)
    {
        gl_FragColor = fire(uv, age, seed, color, power);
    }
    else if (kind < 1.5)
    {
        gl_FragColor = smoke(uv, v_dir, age, seed, color, power);
    }
    else if (kind < 2.5)
    {
        gl_FragColor = spark(uv, age, color, power);
    }
    else if (kind < 3.5)
    {
        gl_FragColor = stone(uv, v_dir, age, seed, color, power);
    }
    else if (kind < 4.5)
    {
        gl_FragColor = metal(uv, v_dir, age, seed, color, power);
    }
    else
    {
        gl_FragColor = scrap(uv, v_dir, age, seed, color, power);
    }
}
