// Shared by all shaders of the Vulkan renderer. The blocks have the layout of the structs in vulkan.c. Direct3D multiplies row vectors with
// row-major matrices, so its matrices arrive here transposed: projection * view * world * v.
layout(set = 0, binding = 0, std140) uniform VERTEX_CONSTANTS { vec4 c[96]; } vc;
layout(set = 0, binding = 1, std140) uniform PIXEL_CONSTANTS { vec4 c[32]; } pc;
layout(set = 0, binding = 2, std140) uniform STATE
{
	mat4 world, view, projection;
	mat4 texture_matrix[8];
	vec4 material_diffuse, material_ambient, material_specular, material_emissive;
	vec4 light_diffuse, light_ambient, light_specular, light_direction;
	vec4 ambient, fog_colour, texture_factor;
	vec4 fog;				// start, end, density
	vec4 viewport;			// x, y, width, height
	vec4 values;			// specular power, point size, alpha reference
	uvec4 modes;			// FLAG_ bits, vertex fog, table fog, alpha function (0: no test)
	uvec4 sources;			// where diffuse, ambient, specular and emissive come from: 0 material, 1 diffuse, 2 specular
	uvec4 stages[8];		// colour op and arguments 1, 2, 0; the same for alpha; coordinate index and transform flags; STAGE_ bits
	vec4 sun;				// the direction to it, as the camera sees it
	vec4 scales;			// the projection's, x and y
} st;
layout(set = 0, binding = 3) uniform sampler2D flat_textures[8];
layout(set = 0, binding = 4) uniform samplerCube cube_textures[8];

#define FLAG_LIGHTING 1u
#define FLAG_LIGHT 2u
#define FLAG_NORMALIZE 4u
#define FLAG_LOCAL_VIEWER 8u
#define FLAG_SPECULAR 16u
#define FLAG_FLAT 32u
#define FLAG_FOG 64u
#define FLAG_TRANSFORMED 128u	// the vertices are in pixels
#define FLAG_HAS_DIFFUSE 256u
#define FLAG_HAS_SPECULAR 512u
#define FLAG_HAS_NORMAL 1024u
#define FLAG_RANGE_FOG 2048u
#define FLAG_LEAVES 4096u
#define HAS(flag) ((st.modes.x & (flag)) != 0u)

const float BIG = 3.402823466e+38;

float fog_factor(uint mode, float z)
{
	if (mode == 1u)
		return clamp(exp(-st.fog.z * z), 0.0, 1.0);
	if (mode == 2u)
		return clamp(exp(-st.fog.z * st.fog.z * z * z), 0.0, 1.0);
	return st.fog.y == st.fog.x ? 1.0 : clamp((st.fog.y - z) / (st.fog.y - st.fog.x), 0.0, 1.0);
}
