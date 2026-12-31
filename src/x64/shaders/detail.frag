// Fine grain on the track close to the camera, where its own textures are blurred: doubled, it multiplies the picture, so a half changes nothing.
// flat_textures[1]: the grain; pc.c[3] to [5]: the camera's axes in the world, pc.c[6]: its position
const float FINE = 0.5, COARSE = 0.2;				// strengths
const float FINE_SIZE = 1.1, COARSE_SIZE = 4.7;		// metres that the grain repeats after

vec2 ground(vec3 v)
{
	return (pc.c[3].xz * v.x + pc.c[4].xz * v.y + pc.c[5].xz * v.z);
}

// where the neighbouring pixel sees the same surface
vec3 along(vec3 centre, vec3 normal, vec2 pixels)
{
	vec3 ray = vec3(centre.xy / centre.z + pixels * vec2(2.0, -2.0) / pc.c[1].zw / pc.c[0].xy, 1.0);
	float facing = dot(normal, ray);

	return ray * dot(normal, centre) / (abs(facing) < 1e-4 ? -1e-4 : facing) - centre;
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec3 centre = position_at(pixel);

	out_pixel = vec4(0.5, 0.5, 0.5, 1.0);
	if (centre.z > FADE_START)
		return;

	vec3 normal = normal_at(pixel, centre);
	float flatness = smoothstep(0.5, 0.8, abs(dot(normal, vec3(pc.c[3].y, pc.c[4].y, pc.c[5].y))));
	vec2 at = ground(centre) + pc.c[6].xz;
	vec2 x = ground(along(centre, normal, vec2(1.0, 0.0))), y = ground(along(centre, normal, vec2(0.0, 1.0)));
	mat2 turn = mat2(0.8, 0.6, -0.6, 0.8) / COARSE_SIZE;		// or the repetition shows
	float fine = textureGrad(flat_textures[1], at / FINE_SIZE, x / FINE_SIZE, y / FINE_SIZE).r - 0.5;
	float coarse = textureGrad(flat_textures[1], turn * at, turn * x, turn * y).r - 0.5;

	out_pixel.rgb = vec3(0.5 + (fine * FINE + coarse * COARSE) * flatness * smoothstep(FADE_START, FADE_START * 0.5, centre.z));
}
