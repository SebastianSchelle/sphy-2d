$input v_color0, v_frame, v_state, v_iconUv, v_iconSize

// Aim point of the controller. All lengths are in pixels, see drawCrosshair().

#include <bgfx_shader.sh>

/** Distance to a line between two points */
float sdLine(vec2 p, vec2 a, vec2 b)
{
    vec2 ab = b - a;
    float t = clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0);
    return length(p - a - t * ab);
}

void main()
{
    vec2 p = v_frame.xy;
    float lock = v_state.x;  // 1: snapped to a target
    float aa = max(fwidth(p.x), 0.001);
    vec3 color = mix(v_color0.rgb, vec3(1.0, 0.3, 0.12), lock);

    // It closes around the target
    float radius = mix(12.0, 9.0, lock);
    vec2 a = abs(p);
    vec2 q = a.x > a.y ? a : a.yx;
    float ticks = sdLine(q, vec2(radius - 3.0, 0.0), vec2(radius + 5.0, 0.0));
    // The ring has gaps at the ticks
    float gap = smoothstep(0.25, 0.35, q.y / max(q.x, 0.001));
    float ring = abs(length(p) - radius);
    float dot0 = length(p) - 0.8;
    // Corners, only at a target
    vec2 c = a - vec2_splat(13.0);
    float corner = min(sdLine(c, vec2(0.0, 0.0), vec2(-5.0, 0.0)),
                       sdLine(c, vec2(0.0, 0.0), vec2(0.0, -5.0)));

    // x: shape, y: dark border, so it is visible on bright ships
    vec2 width = vec2(0.7, 2.0);
    vec2 result = clamp(0.5 - (vec2_splat(ticks) - width) / aa, 0.0, 1.0);
    result = max(result, clamp(0.5 - (vec2_splat(ring) - width * 0.8) / aa,
                               0.0, 1.0) * gap * 0.75);
    result = max(result, clamp(0.5 - (vec2_splat(dot0) - width * 0.6) / aa,
                               0.0, 1.0));
    result = max(result, clamp(0.5 - (vec2_splat(corner) - width) / aa,
                               0.0, 1.0) * lock);
    float shape = result.x * 0.95;
    float alpha = shape + result.y * 0.45 * (1.0 - shape);
    gl_FragColor = vec4(color * shape, alpha) * v_color0.a;
}
