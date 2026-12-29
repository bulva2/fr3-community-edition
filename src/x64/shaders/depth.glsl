// For occlusion.frag, apply.frag and detail.frag, each compiled twice: MULTISAMPLED reads the first sample of a multisampled depth buffer.
// pc.c[0]: the projection's x and y scales, and a and b of depth = a + b / distance; pc.c[1]: the viewport; pc.c[2].x: pixels for each pixel of the occlusion
#ifdef MULTISAMPLED
layout(set = 0, binding = 4) uniform sampler2DMS depth_buffers[8];
#define DEPTH_SIZE textureSize(depth_buffers[0])
#else
#define depth_buffers flat_textures
#define DEPTH_SIZE textureSize(depth_buffers[0], 0)
#endif

const float FADE_START = 60.0, FADE_END = 120.0;		// metres

float distance_at(ivec2 pixel)
{
	ivec2 low = ivec2(pc.c[1].xy);

	pixel = clamp(pixel, low, min(low + ivec2(pc.c[1].zw), DEPTH_SIZE) - 1);
	float depth = texelFetch(depth_buffers[0], pixel, 0).r;

	return min(pc.c[0].w / min(depth - pc.c[0].z, -1e-7), 10000.0);
}

vec3 position_at(ivec2 pixel)
{
	float z = distance_at(pixel);

	return vec3(((vec2(pixel) + 0.5 - pc.c[1].xy) / pc.c[1].zw * 2.0 - 1.0) * vec2(1.0, -1.0) / pc.c[0].xy * z, z);
}

// the surface's direction, from the neighbours that are on the same surface
vec3 normal_at(ivec2 pixel, vec3 centre)
{
	vec3 left = centre - position_at(pixel - ivec2(1, 0)), right = position_at(pixel + ivec2(1, 0)) - centre;
	vec3 up = centre - position_at(pixel - ivec2(0, 1)), down = position_at(pixel + ivec2(0, 1)) - centre;
	vec3 normal = normalize(cross(abs(left.z) < abs(right.z) ? left : right, abs(up.z) < abs(down.z) ? up : down));

	return dot(normal, centre) > 0.0 ? -normal : normal;
}
