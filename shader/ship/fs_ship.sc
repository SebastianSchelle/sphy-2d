$input v_texcoord0, v_atlasUv, v_tileParams, v_color0, v_damage

// Same as texrect, with the damage of the ship: scratches, burn marks, holes
// and small fires. More damage only adds to what is already visible. Parts of
// wrecks are cut out when they are salvaged, v_texcoord0.w is the amount. All of it
// is aligned to the pixels of the textures to look like a part of them.

#include <bgfx_shader.sh>

SAMPLER2DARRAY(u_texArray, 0);
uniform vec4 u_time;

#include "../tex-rectangle/tile-uv.sc"

#define TEXEL 0.15  // [m], see gfx::kTexturePixelToWorld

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

float fbm(vec2 p)
{
    return 0.55 * noise(p) + 0.29 * noise(p * 2.13 + 17.0)
           + 0.16 * noise(p * 4.31 + 41.0);
}

/**
 * One scratch per cell, or none.
 * @return x: bare metal, y: shadow next to it
 */
vec2 scratch(vec2 p, float cellSize, float amount)
{
    vec2 id = floor(p / cellSize);
    vec2 f = p - (id + 0.5) * cellSize;
    if (hash(id + 3.7) > amount)
    {
        return vec2(0.0, 0.0);
    }
    float angle = 6.2831853 * hash(id + 11.3);
    vec2 dir = vec2(cos(angle), sin(angle));
    float along = dot(f, dir);
    float across = dot(f, vec2(-dir.y, dir.x)) + 0.12 * along * along;
    float halfLength = cellSize * (0.18 + 0.28 * hash(id + 23.9));
    float onLength = step(abs(along), halfLength);
    return onLength
           * vec2(step(abs(across), 0.5 * TEXEL),
                  step(abs(across - TEXEL), 0.5 * TEXEL));
}

/**
 * Salvaged parts, they get more and bigger until nearly nothing is left.
 * @return distance to the edge, negative inside [m]
 */
float cutOut(vec2 p, float removed)
{
    float cellSize = 4.5;
    vec2 cell = floor(p / cellSize);
    float d = 1000.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            vec2 id = cell + vec2(float(x), float(y));
            float begin = 0.75 * hash(id + 151.7);
            float grow = clamp((removed - begin) / (1.0 - begin), 0.0, 1.0);
            vec2 center = (id + 0.5
                           + 0.5 * (vec2(hash(id + 15.1), hash(id + 19.7)) - 0.5))
                          * cellSize;
            float radius = (0.55 + 0.3 * hash(id + 141.9)) * cellSize * sqrt(grow);
            d = min(d, grow > 0.0 ? length(p - center) - radius : 1000.0);
        }
    }
    return d + 0.9 * (noise(p * 1.7) - 0.5);
}

void main()
{
    vec2 tileSt = v_texcoord0.xy;
    vec2 tileScale = v_tileParams.zw;
    bool tiling = (abs(tileScale.x - 1.0) > 0.0001)
                  || (abs(tileScale.y - 1.0) > 0.0001);
    vec2 t = tiling ? tileLocalUv(tileSt, tileScale) : clamp(tileSt, 0.0, 1.0);
    vec3 atlasUv = vec3(v_atlasUv.xy + t * v_atlasUv.zw, v_texcoord0.z);
    vec4 texColor = tiling ? texture2DArrayLod(u_texArray, atlasUv, 0.0)
                           : texture2DArray(u_texArray, atlasUv);
    // Has to be calculated for all pixels
    float texelPx = TEXEL / max(fwidth(v_damage.x) + fwidth(v_damage.y), 1e-5);
    float alpha = texColor.a * v_color0.a;
    if (alpha < 0.001)
    {
        discard;
    }
    vec3 color = texColor.rgb * v_color0.rgb;
    vec3 emission = vec3_splat(0.0);
    float visible = 1.0;

    // Above 1: wreck which cools down until 2, without fire then
    float damage = min(v_damage.z, 1.0);
    float cold = max(v_damage.z - 1.0, 0.0);
    if (damage > 0.001)
    {
        vec2 p = (floor(v_damage.xy / TEXEL) + 0.5) * TEXEL
                 + v_damage.w * vec2(613.0, 397.0) + 100.0;
        // Single pixels would flicker if the ship is small on the screen
        float fine = smoothstep(0.3, 0.9, texelPx);

        // BURN MARKS
        float soot = smoothstep(0.0, 0.3, fbm(p * 0.45) - 0.82 + 0.55 * damage);
        color *= mix(1.0, 0.3, 0.85 * soot);

        // SCRATCHES
        vec2 scratches = scratch(p, 2.1, 1.1 * damage)
                         + scratch(p + 31.7, 3.3, 0.9 * damage)
                         + scratch(p * vec2(1.0, -1.0) + 57.1, 1.5,
                                   0.7 * damage - 0.1);
        scratches = min(scratches, vec2(1.0, 1.0)) * fine;
        color *= 1.0 - 0.55 * scratches.y;
        color = mix(color, vec3(0.62, 0.64, 0.68) * (1.0 - 0.5 * soot),
                    0.75 * scratches.x);

        // HOLES, at most one per cell
        float cellSize = 3.2;
        vec2 id = floor(p / cellSize);
        float begin = 0.25 + 0.95 * hash(id + 71.3);  // damage at first
        if (damage > begin)
        {
            float grow = clamp((damage - begin) / 0.3, 0.0, 1.0);
            vec2 center = (id + 0.5
                           + 0.4 * (vec2(hash(id + 5.1), hash(id + 9.7)) - 0.5))
                          * cellSize;
            float radius = (0.3 + 0.55 * hash(id + 41.9)) * (0.4 + 0.6 * grow);
            float d = length(p - center) + 0.7 * (noise(p * 2.4) - 0.5) - radius;

            color *= 1.0 - 0.65 * exp(-max(d, 0.0) * 2.6);
            // Bent edge, the lower one is lit
            float edge = step(0.0, d) * step(d, 1.2 * TEXEL);
            float lit = step(0.0, p.y - center.y);
            color = mix(color, vec3_splat(0.16 + 0.4 * lit), 0.8 * edge);
            // Broken structure inside
            float inside = step(d, 0.0);
            vec2 beams = step(vec2_splat(0.78), fract(p / 0.75));
            vec3 depth = vec3(0.02, 0.02, 0.025)
                         + 0.07 * max(beams.x, beams.y) * step(d, -TEXEL);
            color = mix(color, depth, inside);

            // FIRE, smoldering in some of the holes
            if (hash(id + 83.3) < 1.3 * smoothstep(0.4, 0.95, damage))
            {
                float phase = 40.0 * hash(id + 13.9);
                // The fires of a wreck go out one after the other
                float end = 0.3 + 0.7 * hash(id + 29.1);
                float burning = 1.0 - smoothstep(end - 0.25, end, cold);
                float time = u_time.x + phase;
                float flicker = 0.75 + 0.15 * sin(time * 5.3)
                                + 0.1 * sin(time * 13.7 + 1.0);
                float n = fbm(vec2(p.x * 1.9 + 0.3 * sin(time * 0.9),
                                   p.y * 1.9 + time * 0.8) + phase);
                float heat = inside * smoothstep(0.3, 0.72, n) * flicker;
                emission += mix(vec3(0.75, 0.12, 0.02), vec3(1.0, 0.72, 0.25),
                                heat) * heat * 1.3 * burning;
                // Light on the hull around it
                emission += burning * vec3(1.0, 0.33, 0.07) * 0.42 * flicker
                            * exp(-max(d, 0.0) * 2.4) * (1.0 - inside);
            }
        }

        // SALVAGED PARTS
        float removed = v_texcoord0.w;
        if (removed > 0.001)
        {
            float d = cutOut(p, removed);
            color *= 1.0 - 0.6 * exp(-max(d, 0.0) * 1.8);
            float edge = step(0.0, d) * step(d, 1.3 * TEXEL);
            color = mix(color, vec3_splat(0.22 + 0.4 * hash(floor(p / 0.6))),
                        0.85 * edge);
            // Torn frames of the hull stand out into the hole
            float inside = step(d, 0.0);
            vec2 frames = step(vec2_splat(0.8), fract(p / 0.9));
            float length = 0.3 + 1.3 * hash(floor(p / 0.9) + 37.1);
            float frame = max(frames.x, frames.y) * step(-length, d);
            color = mix(color, vec3(0.13, 0.13, 0.15), inside);
            emission *= 1.0 - inside;
            visible = mix(1.0, frame, inside);
        }
    }
    if (visible < 0.5)
    {
        discard;
    }
    gl_FragColor = vec4(color * v_color0.a + emission * alpha, alpha);
}
