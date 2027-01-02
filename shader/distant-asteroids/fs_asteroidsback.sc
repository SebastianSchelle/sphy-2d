$input v_texcoord0

#include <bgfx_shader.sh>

// Belts and fields of asteroids far behind the ships. Each layer is a grid, a
// cell contains one asteroid at most and it never leaves its cell.

#define ROCK_LAYERS 5
// belt, view, size, then cell and view of each layer, see distant-asteroids.hpp
uniform vec4 u_rocks[13];
uniform vec4 u_time;

#define PERIOD 1024.0

float hash(vec2 p)
{
	vec3 p3 = fract(vec3(p.xyx) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.x + p3.y) * p3.z);
}

// Value noise, 0..1. The cells are separate to keep the precision
float cellNoise(vec2 cell, vec2 p)
{
	vec2 i = floor(p);
	vec2 f = p - i;
	vec2 u = f * f * (3.0 - 2.0 * f);
	vec2 c0 = mod(cell + i, vec2_splat(PERIOD));
	vec2 c1 = mod(c0 + 1.0, vec2_splat(PERIOD));
	return mix(
		mix(hash(c0), hash(vec2(c1.x, c0.y)), u.x),
		mix(hash(vec2(c0.x, c1.y)), hash(c1), u.x),
		u.y);
}

// How many asteroids there are, 0..1. x: long belts, y: round fields
vec2 density(vec2 cell, vec2 p)
{
	float large = 0.7 * cellNoise(cell, p)
		+ 0.3 * cellNoise(mod(cell * 2.0 + 31.0, vec2_splat(PERIOD)), p * 2.0);
	// Most of the space has no belts at all
	float region = smoothstep(0.56, 0.74,
		cellNoise(mod(cell + 139.0, vec2_splat(PERIOD)), p));
	float belt = 1.0 - smoothstep(0.01, 0.06, abs(large - 0.5));
	float field = smoothstep(0.86, 0.97,
		cellNoise(mod(cell + 77.0, vec2_splat(PERIOD)), p));
	return vec2(belt * region, field);
}

float bumps(vec2 p, float seed)
{
	vec2 cell = vec2(seed, 2.0 * seed);
	return 0.6 * cellNoise(cell, p + 20.0)
		+ 0.28 * cellNoise(cell + 40.0, p * 2.3 + 20.0)
		+ 0.12 * cellNoise(cell + 80.0, p * 5.1 + 20.0);
}

// q: position in the turned asteroid, its radius is about 1
// light: direction to the sun in the same system
// detail: 0 for asteroids with only a few pixels
vec4 rock(vec2 q, vec3 light, float seed, float haze, float edge, float detail)
{
	float len = length(q);
	vec2 dir = q / max(len, 0.001);
	vec2 cell = vec2(seed, 3.0 * seed);
	float radius = 0.62 + 0.30 * cellNoise(cell, dir * 1.2 + 10.0)
		+ 0.14 * cellNoise(cell + 9.0, dir * 3.1 + 10.0);
	float t = len / radius;
	float alpha = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, t);
	if (alpha <= 0.0)
	{
		return vec4_splat(0.0);
	}
	t = min(t, 1.0);

	// Flat in the middle, steep at the border
	vec3 normal = vec3(dir * t * t * 1.5, sqrt(max(1.0 - t * t, 0.0)) + 0.35);
	if (detail > 0.0)
	{
		float h = bumps(q * 2.6, seed);
		vec2 slope = vec2(bumps(q * 2.6 + vec2(0.12, 0.0), seed) - h,
			bumps(q * 2.6 + vec2(0.0, 0.12), seed) - h);
		normal.xy -= slope * 5.0 * detail;
		for (int i = 0; i < 4; i++)
		{
			vec2 pos = vec2(hash(vec2(seed, float(i) + 3.0)),
				hash(vec2(seed + 7.0, float(i) + 5.0))) * 1.3 - 0.65;
			float size = 0.10 + 0.22 * hash(vec2(seed + 13.0, float(i)));
			vec2 d = (q - pos) / size;
			float dist = length(d);
			// Inside of a crater the slope is the other way round
			float wall = smoothstep(0.25, 0.8, dist)
				* (1.0 - smoothstep(0.85, 1.0, dist));
			float rim = smoothstep(0.95, 1.1, dist)
				* (1.0 - smoothstep(1.15, 1.45, dist));
			normal.xy += d / max(dist, 0.01) * (0.5 * rim - 0.9 * wall) * detail;
		}
	}
	float lit = max(dot(normalize(normal), light), 0.0);
	// A few steps, as the pictures of the near ones
	float shade = floor((0.10 + 0.95 * lit) * 9.0 + 0.5) / 9.0;

	float type = hash(vec2(seed, 91.0));
	vec3 color = type < 0.45 ? vec3(0.40, 0.40, 0.42)
		: type < 0.70 ? vec3(0.44, 0.36, 0.30)
		: type < 0.88 ? vec3(0.26, 0.27, 0.31)
		: vec3(0.36, 0.47, 0.56);
	vec3 far = vec3(0.058, 0.074, 0.115);
	return vec4(mix(color * shade * 0.95, far * (0.6 + 1.2 * shade), haze), 1.0)
		* alpha;
}

void main()
{
	vec4 belt = u_rocks[0];
	vec4 view = u_rocks[1];
	vec4 size0 = u_rocks[2]; // x: pixel, y: texel, compared to half the screen
	vec2 screen = v_texcoord0;
	vec2 beltPos = belt.zw + screen * view.xy;

	// Dust between the asteroids
	vec2 here = density(belt.xy, beltPos);
	float haze =
		cellNoise(mod(belt.xy * 160.0, vec2_splat(PERIOD)), beltPos * 160.0)
		* cellNoise(mod(belt.xy * 420.0, vec2_splat(PERIOD)), beltPos * 420.0);
	float glow = max(here.x, 0.7 * here.y) * haze;
	vec4 result = vec4(vec3(0.085, 0.090, 0.115) * glow, 0.25 * glow);

	for (int i = 0; i < ROCK_LAYERS; i++)
	{
		vec4 origin = u_rocks[3 + i * 2];
		vec4 layer = u_rocks[4 + i * 2];
		vec2 p = origin.zw + screen * layer.xy;
		float id = float(i) * 101.0;
		// Each row is shifted, so the grid is not visible
		float row = mod(origin.y + floor(p.y), PERIOD);
		p.x += hash(vec2(row, id + 5.0));
		vec2 inner = floor(p);
		vec2 cell = vec2(mod(origin.x + inner.x, PERIOD), row);
		p -= inner;

		// Mostly small ones
		float size = hash(cell + id + 11.0);
		float radius = mix(0.07, 0.44, size * size * size);
		vec2 center = radius + (1.0 - 2.0 * radius)
			* vec2(hash(cell + id + 23.0), hash(cell.yx * 1.37 + id + 37.5));
		float pixel = size0.x * layer.x;
		vec2 offset = p - center;
		if (dot(offset, offset) > 1.2 * radius * radius)
		{
			continue;
		}
		// The same for the whole asteroid, so none is cut off
		vec2 there = density(belt.xy, beltPos - offset * view.xy / layer.xy);
		float chance = max(layer.z, max(0.30 * there.x, 0.20 * there.y));
		if (hash(cell + id + 53.0) > chance)
		{
			continue;
		}

		float seed = floor(hash(cell + id + 71.0) * 900.0) + 1.0;
		float angle = 6.2831853 * hash(cell + id + 83.0)
			+ u_time.x * (hash(cell + id + 97.0) - 0.5) * 0.12 * (1.2 - size);
		float c = cos(angle);
		float s = sin(angle);
		vec2 q = vec2(c * offset.x + s * offset.y, c * offset.y - s * offset.x)
			/ radius;
		vec3 light = normalize(vec3(-0.62, 0.58, 0.42));
		light.xy = vec2(c * light.x + s * light.y, c * light.y - s * light.x);

		// Visible pixels as the near ones, but not smaller than a real pixel
		float texel = size0.y * layer.x / radius;
		q = (floor(q / texel) + 0.5) * texel;
		float real = pixel / radius;
		vec4 color = rock(q, light, seed, layer.w, max(0.6 * real, 0.001),
			1.0 - smoothstep(0.08, 0.25, real));
		// Points would flicker
		color *= 1.0 - smoothstep(0.7, 1.6, real);
		result = color + result * (1.0 - color.a);
	}
	gl_FragColor = result * vec4(vec3_splat(min(view.z, 1.0) * max(view.z, 1.0)),
		min(view.z, 1.0));
}
