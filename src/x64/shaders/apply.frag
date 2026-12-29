// Multiplies the picture by the ambient occlusion, smoothed over the 4 * 4 pixels that occlusion.frag's pattern repeats in, without
// mixing near and far.
void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	float z = distance_at(pixel);

	out_pixel = vec4(1.0);
	if (z >= FADE_END)
		return;

	ivec2 corner = ivec2(floor(gl_FragCoord.xy / pc.c[2].x - 0.5)) - 1;
	ivec2 last = textureSize(flat_textures[1], 0) - 1;
	float sum = 0.0, weights = 0.0;

	for (int y = 0; y < 4; y++)
	{
		for (int x = 0; x < 4; x++)
		{
			ivec2 at = clamp(corner + ivec2(x, y), ivec2(0), last);
			float weight = max(1.0 - abs(distance_at(ivec2((vec2(at) + 0.5) * pc.c[2].x)) - z) / (0.1 + 0.03 * z), 0.001);

			sum += texelFetch(flat_textures[1], at, 0).r * weight;
			weights += weight;
		}
	}

	out_pixel = vec4(vec3(sum / weights), 1.0);
}
