// Dust clouds, used by fs_dustback.sc and fs_dustfront.sc (DUST_LAYERS)

// 5 per layer, see space-dust.hpp: cloud, warp, region, color, view
uniform vec4 u_dust[15];

// Compared to the size of a cloud cell
#define WARP_SIZE 1.8
#define REGION_SIZE 1.5
#define COLOR_SIZE 2.5
// Higher: fewer places with clouds. 0.5: 36%, 0.575: 20%, 0.62: 12%
#define REGION_MIN 0.575
#define PERIOD 1024.0

float hash(vec2 p)
{
	vec3 p3 = fract(vec3(p.xyx) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.x + p3.y) * p3.z);
}

float gradient(vec2 cell, vec2 d)
{
	float angle = 6.2831853 * hash(cell);
	return dot(vec2(cos(angle), sin(angle)), d);
}

// Gradient noise, 0..1. The integer part of the position is separate to keep
// the precision.
float cellNoise(vec2 cell, vec2 p)
{
	vec2 i = floor(p);
	vec2 f = p - i;
	vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
	vec2 c0 = mod(cell + i, vec2_splat(PERIOD));
	vec2 c1 = mod(c0 + 1.0, vec2_splat(PERIOD));
	float n = mix(
		mix(gradient(c0, f),
			gradient(vec2(c1.x, c0.y), f - vec2(1.0, 0.0)), u.x),
		mix(gradient(vec2(c0.x, c1.y), f - vec2(0.0, 1.0)),
			gradient(c1, f - vec2(1.0, 1.0)), u.x),
		u.y);
	return clamp(0.5 + 0.85 * n, 0.0, 1.0);
}

// x: soft billows, y: thin filaments. pixel: size of a pixel in cells, details
// below are left out.
vec2 clouds(vec2 cell, vec2 p, float pixel)
{
	vec2 sum = vec2_splat(0.0);
	float amplitude = 0.5;
	for (int i = 0; i < 8; i++)
	{
		float detail = 1.0 - smoothstep(0.25, 0.6, pixel);
		float n = mix(0.5, cellNoise(cell, p), detail);
		float ridge = 1.0 - abs(2.0 * n - 1.0);
		sum += amplitude * vec2(n, mix(0.6, ridge * ridge, detail));
		cell = mod(cell * 2.0 + 17.0, vec2_splat(PERIOD));
		p *= 2.0;
		pixel *= 2.0;
		amplitude *= 0.5;
	}
	return sum;
}

// Places with clouds, the same for all layers. About 20% of the world.
float cloudRegion(vec2 cell, vec2 p)
{
	float n = 0.7 * cellNoise(cell, p)
		+ 0.3 * cellNoise(mod(cell * 3.0 + 51.0, vec2_splat(PERIOD)), p * 3.0);
	return smoothstep(REGION_MIN, REGION_MIN + 0.16, n);
}

// Depends only on the position in the global world
vec3 dustColor(vec2 cell, vec2 p)
{
	vec2 n = vec2(cellNoise(cell, p), cellNoise(cell + 411.0, p));
	n = smoothstep(0.3, 0.7, n);
	vec3 slate = vec3(0.30, 0.35, 0.42);
	vec3 mauve = vec3(0.36, 0.32, 0.38);
	vec3 sage = vec3(0.30, 0.36, 0.34);
	vec3 sand = vec3(0.43, 0.36, 0.30);
	return mix(mix(slate, mauve, n.x), mix(sage, sand, n.x), n.y);
}

// Premultiplied color of all layers, screen: -1..1
vec4 spaceDust(vec2 screen, vec2 fragCoord)
{
	vec4 result = vec4_splat(0.0);
	for (int i = 0; i < DUST_LAYERS; i++)
	{
		vec4 cloud = u_dust[i * 5];
		vec4 warp = u_dust[i * 5 + 1];
		vec4 region = u_dust[i * 5 + 2];
		vec4 color = u_dust[i * 5 + 3];
		vec4 view = u_dust[i * 5 + 4];
		vec2 pos = screen * view.xy;

		vec2 rp = region.zw + pos / REGION_SIZE;
		float visible = cloudRegion(region.xy, rp);
		if (visible <= 0.0)
		{
			continue;
		}

		// The form changes from place to place: billows or filaments, smooth
		// or twisted, closed or torn
		float filaments = smoothstep(0.38, 0.62, cellNoise(region.xy + 307.0, rp));
		float twist = smoothstep(0.3, 0.7, cellNoise(region.xy + 613.0, rp));
		float torn = smoothstep(0.3, 0.7, cellNoise(region.xy + 809.0, rp));

		vec2 wp = warp.zw + pos / WARP_SIZE;
		vec2 w = vec2(cellNoise(warp.xy, wp), cellNoise(warp.xy + 205.0, wp));
		vec2 cp = cloud.zw + pos + mix(0.3, 1.8, twist) * (w - 0.5);
		vec2 shapes = clouds(cloud.xy, cp, view.w);
		float density = mix(shapes.x, shapes.y * 0.8, filaments);
		float start = mix(0.25, 0.45, torn);
		density = smoothstep(start, start + mix(0.5, 0.3, torn), density);

		float alpha = density * visible * view.z;
		vec3 rgb = dustColor(color.xy, color.zw + pos / COLOR_SIZE)
			* (0.6 + 0.6 * density);
		// Farther layers come first
		result = vec4(rgb * alpha, alpha) + result * (1.0 - alpha);
	}
	// Against visible steps in the dark gradients
	float dither = (hash(mod(fragCoord, vec2_splat(1024.0))) - 0.5) / 255.0;
	result.rgb = max(result.rgb + dither * step(0.002, result.a), 0.0);
	return result;
}
