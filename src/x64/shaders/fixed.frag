// Direct3D's texture stages
vec4 current, temporary, texel;

vec4 argument(uint a)
{
	vec4 v;

	switch (a & 15u)
	{
		case 0u: v = vertex_colour(0); break;
		case 1u: v = current; break;
		case 2u: v = texel; break;
		case 3u: v = st.texture_factor; break;
		case 4u: v = vertex_colour(1); break;
		case 5u: v = temporary; break;
		default: v = vec4(1.0); break;
	}
	if ((a & 16u) != 0u)
		v = 1.0 - v;
	if ((a & 32u) != 0u)
		v = v.aaaa;
	return v;
}

vec4 combine(uint packed_op)
{
	uint op = packed_op & 255u;
	vec4 a = argument(packed_op >> 8 & 255u);
	vec4 b = argument(packed_op >> 16 & 255u);
	vec4 c = argument(packed_op >> 24);

	switch (op)
	{
		case 2u: return a;
		case 3u: return b;
		case 4u: return a * b;
		case 5u: return a * b * 2.0;
		case 6u: return a * b * 4.0;
		case 7u: return a + b;
		case 8u: return a + b - 0.5;
		case 9u: return (a + b - 0.5) * 2.0;
		case 10u: return a - b;
		case 11u: return a + b - a * b;
		case 12u: return mix(b, a, vertex_colour(0).a);
		case 13u: return mix(b, a, texel.a);
		case 14u: return mix(b, a, st.texture_factor.a);
		case 15u: return a + b * (1.0 - texel.a);
		case 16u: return mix(b, a, current.a);
		case 18u: return vec4(a.rgb + a.a * b.rgb, a.a);
		case 19u: return vec4(a.rgb * b.rgb + a.a, a.a);
		case 20u: return vec4((1.0 - a.a) * b.rgb + a.rgb, a.a);
		case 21u: return vec4((1.0 - a.rgb) * b.rgb + a.a, a.a);
		case 24u: return vec4(clamp(4.0 * dot(a.rgb - 0.5, b.rgb - 0.5), 0.0, 1.0));
		case 25u: return c + a * b;
		case 26u: return mix(b, a, c);
	}
	return current;
}

// false after the last stage
bool run_stage(int i, vec4 t)
{
	uvec4 stage = st.stages[i];
	vec4 result;

	if ((stage.x & 255u) <= 1u)
		return false;
	if ((stage.w & 256u) != 0u)
	{
		uint count = stage.w >> 16 & 7u;

		t /= count == 3u ? t.z : count == 2u ? t.y : t.w;
	}
	if ((stage.w & 1u) == 0u)
		texel = vec4(0.0, 0.0, 0.0, 1.0);
	else if ((stage.w & 2u) != 0u)
		texel = texture(cube_textures[i], t.xyz);
	else
		texel = texture(flat_textures[i], t.xy);
	result = combine(stage.x);
	if ((stage.x & 255u) != 24u)
		result.a = (stage.y & 255u) <= 1u ? current.a : combine(stage.y).a;
	result = clamp(result, 0.0, 1.0);
	if ((stage.w & 512u) != 0u)
		temporary = result;
	else
		current = result;
	return true;
}

// Trees and bushes are flat pictures. The leaves get a finer pattern where the picture is blurred, light from above that the leaves over them
// keep out, and the sun shines through when it is behind them.
const float LEAF_TEXELS = 40.0;			// of the picture, for the 512 of the pattern
const float DETAIL = 1.4, RAGGED = 2.5, THROUGH = 1.2;

float brightness(vec2 at, float level)
{
	vec4 colour = textureLod(flat_textures[0], at, level);

	return dot(colour.rgb, vec3(0.3, 0.6, 0.1));
}

vec4 leaves(vec4 colour)
{
	vec2 at = in_texture[0].xy, size = vec2(textureSize(flat_textures[0], 0));
	vec2 x = dFdx(at) * size, y = dFdy(at) * size;		// in texels
	float detail = textureGrad(flat_textures[7], at * size / LEAF_TEXELS, x / LEAF_TEXELS, y / LEAF_TEXELS).r - 0.5;
	vec2 up = -y / max(length(y), 1e-6) / size;			// a texel upwards on the screen
	float tall = log2(size.y);

	// how much is above, close and further away
	float cover = 0.5 * textureLod(flat_textures[0], at + up * size.y * 0.05, tall - 4.0).a + 0.5 * textureLod(flat_textures[0], at + up * size.y * 0.16, tall - 3.0).a;
	float shade = mix(1.3, 0.68, smoothstep(0.35, 1.0, cover));

	// bunches of leaves stand out
	float here = brightness(at, 1.5), above = brightness(at + up * 5.0, 2.5);
	shade *= clamp(1.0 + 0.5 * (here - above) / (here + above + 0.05), 0.7, 1.25);

	vec3 ray = normalize(vec3(((gl_FragCoord.xy - st.viewport.xy) / st.viewport.zw * 2.0 - 1.0) * vec2(1.0, -1.0) / st.scales.xy, 1.0));
	float through = pow(max(dot(ray, st.sun.xyz), 0.0), 5.0) * (1.1 - smoothstep(0.35, 1.0, cover)) * THROUGH;

	colour.rgb *= (shade + through * vec3(1.1, 1.1, 0.6)) * (1.0 + detail * DETAIL);
	colour.a += detail * RAGGED * 4.0 * colour.a * (1.0 - colour.a);		// only at the edges
	return clamp(colour, 0.0, 1.0);
}

void main()
{
	current = vertex_colour(0);
	temporary = vec4(0.0);

	// no loop: in one, NVIDIA's driver 610.88 reads 0 from in_texture[i]
	if (run_stage(0, in_texture[0]) && run_stage(1, in_texture[1]) && run_stage(2, in_texture[2]) && run_stage(3, in_texture[3])
			&& run_stage(4, in_texture[4]) && run_stage(5, in_texture[5]) && run_stage(6, in_texture[6]))
		run_stage(7, in_texture[7]);

	if (HAS(FLAG_SPECULAR))
		current.rgb += vertex_colour(1).rgb;
	if (HAS(FLAG_LEAVES))
		current = leaves(current);
	finish(current);
}
