layout(location = 0) in vec4 in_colour[2];
layout(location = 2) flat in vec4 in_flat_colour[2];
layout(location = 4) in vec4 in_texture[8];
layout(location = 12) in float in_fog;
layout(location = 0) out vec4 out_pixel;

vec4 vertex_colour(int i)
{
	return HAS(FLAG_FLAT) ? in_flat_colour[i] : in_colour[i];
}

// the alpha test (or sharpened alpha-to-coverage) and fog, after either kind of pixel shader
void finish(vec4 colour)
{
	if (st.modes.w == 8u)
	{
		float cutoff = st.values.z / 255.0;
		float a_in = clamp(colour.a, 0.0, 1.0);
		float fw = max(fwidth(a_in), 0.0001);

		colour.a = clamp((a_in - cutoff) / fw + 0.5, 0.0, 1.0);
		if (colour.a <= 0.0)
			discard;
	}
	else if (st.modes.w != 0u)
	{
		float a = round(clamp(colour.a, 0.0, 1.0) * 255.0);
		float r = st.values.z;
		bool pass = true;

		switch (st.modes.w)
		{
			case 1u: pass = false; break;
			case 2u: pass = a < r; break;
			case 3u: pass = a == r; break;
			case 4u: pass = a <= r; break;
			case 5u: pass = a > r; break;
			case 6u: pass = a != r; break;
			case 7u: pass = a >= r; break;
		}
		if (!pass)
			discard;
	}
	if (HAS(FLAG_FOG))
	{
		float fog = st.modes.z != 0u ? fog_factor(st.modes.z, 1.0 / gl_FragCoord.w) : in_fog;

		colour.rgb = mix(st.fog_colour.rgb, clamp(colour.rgb, 0.0, 1.0), fog);
	}
	out_pixel = colour;
}
