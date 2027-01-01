$input v_color0, v_frame, v_state, v_iconUv, v_iconSize

// Frame around a selected or hovered ship. Above it: icon of the ship class
// and a thin bar for the shield and the hull. All lengths are in pixels, so it
// looks the same at each zoom. The layout has to match drawSelectionFrame().

#include <bgfx_shader.sh>

SAMPLER2DARRAY(u_texArray, 0);
uniform vec4 u_time;

#define HEADER_CENTER 12.0  // above the frame
#define ICON_SPACE 20.0     // width which is used by the icon

float sdBox(vec2 p, vec2 halfSize)
{
    vec2 d = abs(p) - halfSize;
    return length(max(d, vec2_splat(0.0))) + min(max(d.x, d.y), 0.0);
}

/** Puts the color on top, both are premultiplied */
vec4 over(vec4 below, vec4 top)
{
    return top + below * (1.0 - top.a);
}

vec4 solid(vec3 color, float alpha)
{
    return vec4(color * alpha, alpha);
}

/** @param value  0..1, filled part */
vec4 drawBar(vec2 p, vec2 lower, vec2 upper, float value, vec3 color, float aa)
{
    vec2 size = upper - lower;
    float d = sdBox(p - 0.5 * (lower + upper), 0.5 * size);
    float inside = clamp(0.5 - d / aa, 0.0, 1.0);
    float border = clamp(0.5 - (d - 1.0) / aa, 0.0, 1.0);
    vec4 result = solid(vec3_splat(0.01), 0.65 * border);

    vec2 rel = (p - lower) / size;
    float filled = clamp(0.5 - (p.x - lower.x - value * size.x) / aa, 0.0, 1.0);
    // Brighter at the top and at the current value
    vec3 light = color * mix(1.15, 0.75, rel.y);
    light += color * 0.6 * exp(-max(value * size.x - (p.x - lower.x), 0.0) / 3.0);
    vec4 bar = mix(solid(color * 0.25, 0.6), solid(light, 1.0), filled);
    // Marks at each 10 %, if there is enough space
    float cell = 0.1 * size.x;
    float toMark = abs(fract((p.x - lower.x) / cell + 0.5) - 0.5) * cell;
    float mark = clamp(0.5 - (toMark - 0.5) / aa, 0.0, 1.0);
    bar.rgb *= 1.0 - 0.55 * mark * step(6.0, cell);
    return over(result, bar * inside);
}

void main()
{
    vec2 p = v_frame.xy;           // relative to the center of the ship
    vec2 halfSize = v_frame.zw;    // of the frame
    float hull = v_state.x;        // 0..1
    float shield = v_state.y;      // 0..1, negative: the ship has none
    float selected = v_state.z;    // 1: selected, 0: only hovered
    float layer = v_state.w;
    vec3 color = v_color0.rgb;
    float aa = max(fwidth(p.x), 0.001);

    // FRAME: bright corners, a faint line between them
    float radius = 3.0;
    float d = sdBox(p, halfSize - vec2_splat(radius)) - radius;
    float cornerLen = clamp(0.4 * min(halfSize.x, halfSize.y), 5.0, 24.0);
    vec2 toCorner = halfSize - abs(p);
    float corner = (1.0 - smoothstep(cornerLen - 1.0, cornerLen + 1.0,
                                     max(toCorner.x, toCorner.y)));
    float thick = clamp(0.5 - (abs(d) - 1.0) / aa, 0.0, 1.0);
    float thin = clamp(0.5 - (abs(d) - 0.5) / aa, 0.0, 1.0);

    vec4 result = vec4_splat(0.0);
    result = over(result, solid(color, thin * mix(0.1, 0.22, selected)));
    vec3 cornerColor = mix(color, vec3_splat(1.0), 0.15);
    result = over(result,
                  solid(cornerColor, thick * corner * mix(0.45, 0.8, selected)));

    // HEADER
    float halfWidth = max(halfSize.x, 30.0);
    float y = p.y + halfSize.y + HEADER_CENTER;
    vec2 q = vec2(p.x, y);
    float left = -halfWidth + ICON_SPACE;
    vec3 hullColor = mix(vec3(0.95, 0.15, 0.08),
                         mix(vec3(0.95, 0.75, 0.1), vec3(0.2, 0.85, 0.3),
                             smoothstep(0.45, 0.8, hull)),
                         smoothstep(0.15, 0.45, hull));
    // A nearly destroyed ship blinks
    hullColor *= 1.0 + 0.5 * step(hull, 0.2) * sin(u_time.x * 9.0);
    if (shield >= 0.0)
    {
        result = over(result,
                      drawBar(q, vec2(left, -4.5), vec2(halfWidth, -1.5),
                              shield, vec3(0.25, 0.65, 1.0), aa));
        result = over(result,
                      drawBar(q, vec2(left, 0.5), vec2(halfWidth, 4.5),
                              hull, hullColor, aa));
    }
    else
    {
        result = over(result,
                      drawBar(q, vec2(left, -2.0), vec2(halfWidth, 2.0),
                              hull, hullColor, aa));
    }

    // ICON, as bright as possible because it is small
    vec2 iconPos = (q - vec2(-halfWidth + 0.5 * ICON_SPACE - 3.0, 0.0))
                       / max(v_iconSize, vec2_splat(0.001))
                   + vec2_splat(0.5);
    vec2 uv = clamp(iconPos, vec2_splat(0.0), vec2_splat(1.0));
    vec4 icon = texture2DArray(
        u_texArray, vec3(v_iconUv.xy + uv * v_iconUv.zw, layer));
    vec2 inIcon = step(vec2_splat(0.0), iconPos)
                  * step(iconPos, vec2_splat(1.0));
    vec3 tint = mix(color, vec3_splat(1.0), 0.35);
    result = over(result,
                  vec4(icon.rgb * tint, icon.a) * inIcon.x * inIcon.y);

    gl_FragColor = result * v_color0.a;
}
