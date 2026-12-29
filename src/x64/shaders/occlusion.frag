// Ambient occlusion: how much of what is within RADIUS around a point keeps the light out, from the depth buffer alone. The result is
// rough: apply.frag smooths it.
const float RADIUS = 1.5;			// metres
const float STRENGTH = 5.0;
const int SAMPLES = 16;

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy * pc.c[2].x);
	vec3 centre = position_at(pixel);
	float fade = clamp((FADE_END - centre.z) / (FADE_END - FADE_START), 0.0, 1.0);

	out_pixel = vec4(1.0);
	if (fade == 0.0)
		return;

	vec3 normal = normal_at(pixel, centre);

	float size = min(RADIUS * pc.c[0].y / centre.z * 0.5 * pc.c[1].w, pc.c[1].w * 0.3);		// of the circle, in pixels
	ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
	float turn = float((cell.x * 5 + cell.y * 7 + (cell.x ^ cell.y) * 3) & 15) / 16.0;
	float sum = 0.0;

	for (int i = 0; i < SAMPLES; i++)
	{
		float part = (float(i) + 0.5) / float(SAMPLES);
		float angle = (part * 7.0 + turn) * 6.2831853;
		vec3 v = position_at(pixel + ivec2(vec2(cos(angle), sin(angle)) * part * size)) - centre;
		float far = length(v);

		// how steeply it stands over the surface; what is almost flat is the depth's rounding or a rounded shape
		sum += max(dot(v, normal) / max(far, 0.05) - 0.12, 0.0) * max(1.0 - far * far / (RADIUS * RADIUS), 0.0);
	}

	float light = max(1.0 - sum * STRENGTH / float(SAMPLES), 0.15);

	out_pixel.r = mix(1.0, light, fade);
}
