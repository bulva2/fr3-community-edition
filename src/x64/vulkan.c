/* The Vulkan renderer of the 64-bit build. The game draws through some 70 methods of Direct3D 9's interfaces; these are our own versions of them on
   Vulkan 1.3, so nothing of Direct3D is loaded. Methods the game never calls stay NULL (crash.c reports such a call).

   - Buffers and textures keep a copy in ordinary memory, which is what Lock returns. A changed one is copied to the graphics card at its next draw.
     A changed vertex or index buffer gets new space each time, so earlier draws still find their own data.
   - The fixed-function pipeline is one large shader pair (shaders/fixed.*) steered by the STATE block; the game's own shaders are translated by
     tools/x64shaders.py.
   - All images stay in the layout GENERAL, and every change of render target is followed by a full barrier.
   - The picture is drawn to an image of our own and copied to the window by Present.
   Start with "d3d9" on the command line for the real Direct3D, "vkdebug" for the validation layer (messages in vulkan.log). */

#ifndef __linux__
#define WIN32_LEAN_AND_MEAN
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#include <windows.h>
#include <d3d9.h>
#include <math.h>
#include <stdint.h>
#include <vulkan/vulkan.h>
#include <shaders.h>
#ifdef __linux__
#include <SDL3/SDL_vulkan.h>
#else
#pragma comment(lib, "vulkan-1.lib")
#pragma comment(lib, "user32.lib")
#endif

#define LEAVES 128					/* the stencil bit of what has holes in its texture: trees, hedges and fences are flat pictures without corners */
#define TRACK 64					/* and that of the track: what has colours in its vertices. Cars have normals. */
#define FRAMES 2					/* the processor is at most this many frames ahead */
#define PAGE 4096
#define BLOCK_SIZE (32 << 20)
#define CHUNK_SIZE (8 << 20)
#define LEFT_FOR_GAME (256 << 20)
#define STAGES 8
#define NUMBER_OF_QUERIES 1024
#define MAXIMUM_PIPELINES 4096		/* a power of 2 */
#define MAXIMUM_SAMPLERS 256
#define MAXIMUM_LAYOUTS 64
#define MAXIMUM_IMAGES 8
#define COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define CHECK(call) check(call, #call, __LINE__)

typedef struct BLOCK
{
	struct BLOCK *next;
	VkDeviceMemory memory;
	VkBuffer buffer;
	char *data;
	unsigned int pages;
	unsigned int hint;
	unsigned char *used;
} BLOCK;

typedef struct
{
	BLOCK *block;
	unsigned int page;
	unsigned int pages;
} SPACE;

typedef struct CHUNK
{
	struct CHUNK *next;
	VkDeviceMemory memory;
	VkBuffer buffer;
	char *data;
	VkDeviceSize size;
	VkDeviceSize used;
} CHUNK;

typedef struct
{
	VkBuffer buffer;
	VkDeviceSize offset;
	void *data;
} SLICE;

typedef struct
{
	VkCommandPool pool;
	VkCommandBuffer commands;
	VkFence fence;
	VkSemaphore acquired;
	CHUNK *chunks;
	CHUNK *chunk;
} FRAME;

/* something to destroy when the graphics card has finished the frame */
typedef struct
{
	uint64_t frame;
	SPACE space;
	VkImage image;
	VkImageView views[2];
	int query;
} GARBAGE;

typedef struct
{
	const void *vtbl;
	long references;
	unsigned int size;
	char *memory;
	int locked;
	int changed;
	SPACE space;
} BUFFER;

typedef struct
{
	D3DFORMAT format;
	VkFormat vulkan;
	int bytes;						/* of a pixel, or of a block of 4 * 4 */
	int compressed;
	VkComponentMapping swizzle;
} FORMAT;

typedef struct
{
	const void *vtbl;
	long references;
	const FORMAT *format;
	unsigned int width;
	unsigned int height;
	unsigned int levels;
	unsigned int layers;
	unsigned int samples;
	DWORD usage;
	int target;						/* drawn to by the graphics card: what is locked isn't its picture */
	int ready;						/* the image has its layout */
	int holes;						/* parts of the picture are transparent */
	int leaves;						/* a tree or a bush, by its name */
	VkImage image;
	VkImageView view;
	SPACE space;
	char *memory[6][16];
	unsigned short changed[6];		/* a bit for each level */
} TEXTURE;

typedef struct
{
	const void *vtbl;
	long references;
	TEXTURE *texture;
	unsigned int level;
	unsigned int layer;
	VkImageView view;
} SURFACE;

typedef struct
{
	const void *vtbl;
	long references;
	VkShaderModule module;
} SHADER;

typedef struct
{
	const void *vtbl;
	long references;
	int index;
	int issued;
} QUERY;

typedef struct
{
	DWORD fvf;						/* 0: of a declaration */
	unsigned int flags;				/* FLAG_ bits */
	unsigned int two_coordinates;	/* a bit for each set of texture coordinates with 2 numbers */
	VkVertexInputAttributeDescription attributes[16];
	unsigned int count;
} LAYOUT;

typedef struct
{
	const void *vtbl;
	long references;
	LAYOUT *layout;
} DECLARATION;

/* std140, as in shaders/common.glsl */
typedef struct
{
	float world[16], view[16], projection[16], texture_matrix[STAGES][16];
	float material_diffuse[4], material_ambient[4], material_specular[4], material_emissive[4];
	float light_diffuse[4], light_ambient[4], light_specular[4], light_direction[4];
	float ambient[4], fog_colour[4], texture_factor[4];
	float fog[4], viewport[4], values[4];
	unsigned int modes[4], sources[4], stages[STAGES][4];
	float sun[4], scales[4];
} STATE;

enum
{
	FLAG_LIGHTING = 1,
	FLAG_LIGHT = 2,
	FLAG_NORMALIZE = 4,
	FLAG_LOCAL_VIEWER = 8,
	FLAG_SPECULAR = 16,
	FLAG_FLAT = 32,
	FLAG_FOG = 64,
	FLAG_TRANSFORMED = 128,
	FLAG_HAS_DIFFUSE = 256,
	FLAG_HAS_SPECULAR = 512,
	FLAG_HAS_NORMAL = 1024,
	FLAG_RANGE_FOG = 2048,
	FLAG_LEAVES = 4096
};

typedef struct
{
	VkShaderModule vertex, pixel;
	const LAYOUT *layout;
	unsigned int topology;			/* its class */
	unsigned int blend;				/* on, source, destination, operation */
	unsigned int write_mask;
	unsigned int clamp;
	VkFormat colour_format, depth_format;
	unsigned int samples;
} PIPELINE_KEY;

static struct { PIPELINE_KEY key; VkPipeline pipeline; } pipelines[MAXIMUM_PIPELINES];
static struct { DWORD states[14]; VkSampler sampler; } samplers[MAXIMUM_SAMPLERS];
static LAYOUT layouts[MAXIMUM_LAYOUTS];
static int number_of_pipelines, number_of_samplers, number_of_layouts;

static CRITICAL_SECTION lock;
static VkInstance instance;
static VkPhysicalDevice gpu;
static VkPhysicalDeviceProperties gpu_properties;
static VkPhysicalDeviceMemoryProperties gpu_memory;
static VkDevice device;
static VkQueue queue;
static VkDescriptorSetLayout set_layout;
static VkPipelineLayout pipeline_layout;
static VkQueryPool queries;
static unsigned char query_used[NUMBER_OF_QUERIES];
static VkShaderModule fixed_vertex, fixed_pixel, gamma_vertex, gamma_pixel, occlusion_pixel[2], apply_pixel[2], detail_pixel[2];	/* the second: multisampled */
static VkFormat depth_stencil_format;
static PFN_vkCmdPushDescriptorSetKHR push_descriptors;

static VkSurfaceKHR window_surface;
static VkSwapchainKHR swapchain;
static VkExtent2D swapchain_size;
static VkImage swapchain_images[MAXIMUM_IMAGES];
static VkSemaphore presentable[MAXIMUM_IMAGES];
static uint32_t number_of_images;
static int swapchain_old;
static D3DPRESENT_PARAMETERS present;
static HWND window;

static FRAME frames[FRAMES];
static uint64_t frame_number = FRAMES;		/* of the frame being recorded; those up to frame_number - FRAMES are finished once it has begun */
static int recording;
static int rendering;
static GARBAGE *garbage;
static int number_of_garbage, garbage_size;
static BLOCK *buffer_blocks, *image_blocks;

static DWORD render_states[256];
static DWORD stage_states[STAGES][33];
static DWORD sampler_states[STAGES][14];
static TEXTURE *textures[STAGES];
static TEXTURE *no_texture[2];				/* black, 2D and cube */
static STATE state;
static float vertex_constants[96][4], pixel_constants[32][4];
static int state_changed, vertex_constants_changed, pixel_constants_changed, textures_changed, everything_changed;
static int light_enabled;
static D3DVIEWPORT9 viewport;
static SURFACE *target, *depth, *back_buffer, *back_depth;
static SURFACE *occlusion_buffer;
static TEXTURE *grain, *leaves;
static int leaves_lit;
static SURFACE *bright_buffer;				/* the back buffer with the gamma ramp, in full screen */
static int screen_changed;					/* the desktop has our resolution */
static BUFFER *stream, *indices;
static BUFFER *defaults;					/* for inputs of a vertex shader that the vertices don't have */
static UINT stream_offset, stream_stride;
static LAYOUT *layout;
static SHADER *vertex_shader, *pixel_shader;

static const IDirect3D9Vtbl object_vtbl;
static const IDirect3DDevice9Vtbl device_vtbl;
static const IDirect3DTexture9Vtbl texture_vtbl;
static const IDirect3DCubeTexture9Vtbl cube_texture_vtbl;
static const IDirect3DSurface9Vtbl surface_vtbl;
static const IDirect3DVertexBuffer9Vtbl buffer_vtbl;
static const IDirect3DVertexShader9Vtbl shader_vtbl;
static const IDirect3DVertexDeclaration9Vtbl declaration_vtbl;
static const IDirect3DQuery9Vtbl query_vtbl;
static struct { const IDirect3D9Vtbl *vtbl; } the_object = {&object_vtbl};
static struct { const IDirect3DDevice9Vtbl *vtbl; } the_device = {&device_vtbl};

#define SWIZZLE(r, g, b, a) {VK_COMPONENT_SWIZZLE_##r, VK_COMPONENT_SWIZZLE_##g, VK_COMPONENT_SWIZZLE_##b, VK_COMPONENT_SWIZZLE_##a}

static const FORMAT formats[] =
{
	{D3DFMT_A8R8G8B8, VK_FORMAT_B8G8R8A8_UNORM, 4, 0, SWIZZLE(R, G, B, A)},
	{D3DFMT_X8R8G8B8, VK_FORMAT_B8G8R8A8_UNORM, 4, 0, SWIZZLE(R, G, B, ONE)},
	{D3DFMT_R5G6B5, VK_FORMAT_R5G6B5_UNORM_PACK16, 2, 0, SWIZZLE(R, G, B, ONE)},
	{D3DFMT_A1R5G5B5, VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, 0, SWIZZLE(R, G, B, A)},
	{D3DFMT_X1R5G5B5, VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, 0, SWIZZLE(R, G, B, ONE)},
	{D3DFMT_A4R4G4B4, VK_FORMAT_B4G4R4A4_UNORM_PACK16, 2, 0, SWIZZLE(G, R, A, B)},	/* every card has this one: its B is our A and so on */
	{D3DFMT_X4R4G4B4, VK_FORMAT_B4G4R4A4_UNORM_PACK16, 2, 0, SWIZZLE(G, R, A, ONE)},
	{D3DFMT_A8, VK_FORMAT_R8_UNORM, 1, 0, SWIZZLE(ZERO, ZERO, ZERO, R)},
	{D3DFMT_L8, VK_FORMAT_R8_UNORM, 1, 0, SWIZZLE(R, R, R, ONE)},
	{D3DFMT_A8L8, VK_FORMAT_R8G8_UNORM, 2, 0, SWIZZLE(R, R, R, G)},
	{D3DFMT_DXT1, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8, 1, SWIZZLE(R, G, B, A)},
	{D3DFMT_DXT2, VK_FORMAT_BC2_UNORM_BLOCK, 16, 1, SWIZZLE(R, G, B, A)},
	{D3DFMT_DXT3, VK_FORMAT_BC2_UNORM_BLOCK, 16, 1, SWIZZLE(R, G, B, A)},
	{D3DFMT_DXT4, VK_FORMAT_BC3_UNORM_BLOCK, 16, 1, SWIZZLE(R, G, B, A)},
	{D3DFMT_DXT5, VK_FORMAT_BC3_UNORM_BLOCK, 16, 1, SWIZZLE(R, G, B, A)},
	{D3DFMT_D16, VK_FORMAT_D16_UNORM, 2, 0, SWIZZLE(R, G, B, A)},
	{D3DFMT_D24S8, VK_FORMAT_D24_UNORM_S8_UINT, 4, 0, SWIZZLE(R, G, B, A)}
};

static void write_log(const char *text)
{
	FILE *file = fopen("vulkan.log", "a");

	if (file)
	{
		fputs(text, file);
		fputs("\n", file);
		fclose(file);
	}
}

static void check(VkResult result, const char *call, int line)
{
	char text[512];

	if (result >= 0)
		return;
	snprintf(text, sizeof(text), "Vulkan error %d at vulkan.c:%d\n%s", result, line, call);
	write_log(text);
	MessageBoxA(NULL, text, "FR3 Vulkan", MB_ICONERROR);
	ExitProcess(1);
}

static VkBool32 VKAPI_PTR debug_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
	const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
	static int count;

	if (count++ < 200)
		write_log(data->pMessage);
	return VK_FALSE;
}

/* memory */

/* The game's data has 4-byte pointers, so everything it uses has to be below 2 GB (see x64_low). Windows gives out the lowest free addresses first,
   and NVIDIA's driver reserves 1 GB for its own heap. With the low addresses taken, except for "left", the driver gets higher ones.
   Linux gives out the highest ones first. */
#ifdef __linux__
static int number_taken;
#define take_addresses(left)
#define give_addresses_back()
#else
static void *__ptr64 taken[64];
static int number_taken;

static void take_addresses(unsigned __int64 left)
{
	while (number_taken < COUNT(taken))
	{
		MEMORY_BASIC_INFORMATION region;
		unsigned __int64 at = 0;
		unsigned __int64 largest = 0;
		unsigned __int64 place = 0;

		while (at < 0x7fff0000 && VirtualQuery((void *__ptr64)at, &region, sizeof(region)))
		{
			unsigned __int64 start = (at + 0xffff) & ~0xffffull;		/* Windows reserves from multiples of 64 KB */
			unsigned __int64 end = min(at + region.RegionSize, 0x7fff0000);

			if (region.State == MEM_FREE && end > start && end - start > largest)
			{
				largest = end - start;
				place = start;
			}
			at += region.RegionSize;
		}

		if (largest <= left + 0xffff)
			break;
		taken[number_taken] = VirtualAlloc((void *__ptr64)place, (SIZE_T)(largest - left), MEM_RESERVE, PAGE_NOACCESS);
		if (!taken[number_taken])
			break;
		number_taken++;
	}
}

static void give_addresses_back(void)
{
	while (number_taken)
		VirtualFree(taken[--number_taken], 0, MEM_RELEASE);
}
#endif

static unsigned int memory_type(unsigned int allowed, VkMemoryPropertyFlags flags)
{
	unsigned int i;

	for (i = 0; i < gpu_memory.memoryTypeCount; i++)
		if ((allowed >> i & 1) && (gpu_memory.memoryTypes[i].propertyFlags & flags) == flags)
			return i;

	check(VK_ERROR_OUT_OF_DEVICE_MEMORY, "memory_type", __LINE__);
	return 0;
}

static VkDeviceMemory allocate_memory(VkDeviceSize size, unsigned int allowed, VkMemoryPropertyFlags flags)
{
	VkMemoryAllocateInfo info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	VkDeviceMemory memory;

	info.allocationSize = size;
	info.memoryTypeIndex = memory_type(allowed, flags);
	if (!number_taken)		/* the game never sees GPU memory or Vulkan's mapped staging buffers */
	{
		take_addresses(1 << 20);
		CHECK(vkAllocateMemory(device, &info, NULL, &memory));
		give_addresses_back();
	}
	else
		CHECK(vkAllocateMemory(device, &info, NULL, &memory));
	return memory;
}

static VkBuffer create_buffer(VkDeviceSize size, VkDeviceMemory *memory, char **data)
{
	VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	VkMemoryRequirements needs;
	VkBuffer buffer;

	info.size = size;
	info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
	CHECK(vkCreateBuffer(device, &info, NULL, &buffer));
	vkGetBufferMemoryRequirements(device, buffer, &needs);
	*memory = allocate_memory(needs.size, needs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	CHECK(vkBindBufferMemory(device, buffer, *memory, 0));
	if (!number_taken)
	{
		take_addresses(1 << 20);
		CHECK(vkMapMemory(device, *memory, 0, VK_WHOLE_SIZE, 0, (void **)data));
		give_addresses_back();
	}
	else
		CHECK(vkMapMemory(device, *memory, 0, VK_WHOLE_SIZE, 0, (void **)data));
	return buffer;
}

/* Finds free pages in the blocks of a list, from where the last search ended, or adds a block. types is 0 for buffers. */
static SPACE allocate_space(BLOCK **list, VkDeviceSize size, VkDeviceSize alignment, unsigned int types)
{
	unsigned int pages = (unsigned int)((size + PAGE - 1) / PAGE);
	unsigned int step = alignment > PAGE ? (unsigned int)(alignment / PAGE) : 1;
	SPACE space;
	BLOCK *block;
	int round;

	space.pages = pages;

	for (block = *list; block; block = block->next)
	{
		for (round = 0; round < 2; round++)
		{
			unsigned int page = round ? 0 : (block->hint + step - 1) / step * step;

			while (page + pages <= block->pages)
			{
				unsigned int i;

				for (i = pages; i && !block->used[page + i - 1]; i--)
					;

				if (!i)
				{
					memset(block->used + page, 1, pages);
					block->hint = page + pages;
					space.block = block;
					space.page = page;
					return space;
				}
				page = (page + i + step - 1) / step * step;
			}
		}
	}

	block = (calloc)(1, sizeof(BLOCK));
	block->pages = max(pages, BLOCK_SIZE / PAGE);
	block->used = (calloc)(1, block->pages);
	if (types)
		block->memory = allocate_memory((VkDeviceSize)block->pages * PAGE, types, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	else
		block->buffer = create_buffer((VkDeviceSize)block->pages * PAGE, &block->memory, &block->data);
	block->next = *list;
	*list = block;
	memset(block->used, 1, pages);
	block->hint = pages;
	space.block = block;
	space.page = 0;
	return space;
}

static GARBAGE *add_garbage(void)
{
	GARBAGE *g;

	if (number_of_garbage == garbage_size)
	{
		garbage_size = garbage_size ? garbage_size * 2 : 256;
		garbage = (realloc)(garbage, garbage_size * sizeof(GARBAGE));
	}
	g = &garbage[number_of_garbage++];
	memset(g, 0, sizeof(GARBAGE));
	g->frame = frame_number;
	g->query = -1;
	return g;
}

static void free_garbage(uint64_t finished)
{
	int i, kept = 0;

	for (i = 0; i < number_of_garbage; i++)
	{
		GARBAGE *g = &garbage[i];

		if (g->frame > finished)
		{
			garbage[kept++] = *g;
			continue;
		}
		vkDestroyImageView(device, g->views[0], NULL);
		vkDestroyImageView(device, g->views[1], NULL);
		vkDestroyImage(device, g->image, NULL);
		if (g->space.block)
			memset(g->space.block->used + g->space.page, 0, g->space.pages);
		if (g->query >= 0)
			query_used[g->query] = 0;
	}

	number_of_garbage = kept;
}

/* frames */

static VkCommandBuffer commands(void)
{
	FRAME *frame = &frames[frame_number % FRAMES];

	if (!recording)
	{
		VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		CHUNK *chunk;

		CHECK(vkWaitForFences(device, 1, &frame->fence, VK_TRUE, UINT64_MAX));
		free_garbage(frame_number - FRAMES);
		CHECK(vkResetCommandPool(device, frame->pool, 0));

		for (chunk = frame->chunks; chunk; chunk = chunk->next)
			chunk->used = 0;

		frame->chunk = frame->chunks;
		begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		CHECK(vkBeginCommandBuffer(frame->commands, &begin));
		recording = 1;
		everything_changed = 1;
	}
	return frame->commands;
}

/* memory that lasts for the frame */
static SLICE frame_memory(VkDeviceSize size)
{
	FRAME *frame = &frames[frame_number % FRAMES];
	SLICE slice;
	CHUNK *chunk;

	commands();

	for (chunk = frame->chunk; chunk && chunk->used + size > chunk->size; chunk = chunk->next)
		;

	if (!chunk)
	{
		chunk = (calloc)(1, sizeof(CHUNK));
		chunk->size = max(size, CHUNK_SIZE);
		chunk->buffer = create_buffer(chunk->size, &chunk->memory, &chunk->data);
		chunk->next = frame->chunks;
		frame->chunks = chunk;
	}
	if (size < CHUNK_SIZE)
		frame->chunk = chunk;
	slice.buffer = chunk->buffer;
	slice.offset = chunk->used;
	slice.data = chunk->data + chunk->used;
	chunk->used = (chunk->used + size + 255) & ~(VkDeviceSize)255;
	return slice;
}

static void full_barrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to)
{
	VkMemoryBarrier2 memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
	VkImageMemoryBarrier2 change = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
	VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};

	memory.srcStageMask = memory.dstStageMask = change.srcStageMask = change.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	memory.srcAccessMask = change.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
	memory.dstAccessMask = change.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
	info.memoryBarrierCount = 1;
	info.pMemoryBarriers = &memory;
	if (image)
	{
		change.oldLayout = from;
		change.newLayout = to;
		change.srcQueueFamilyIndex = change.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		change.image = image;
		change.subresourceRange.aspectMask = aspect;
		change.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
		change.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
		info.imageMemoryBarrierCount = 1;
		info.pImageMemoryBarriers = &change;
	}
	vkCmdPipelineBarrier2(commands(), &info);
}

static void end_rendering(void)
{
	if (!rendering)
		return;
	vkCmdEndRendering(commands());
	rendering = 0;
	full_barrier(VK_NULL_HANDLE, 0, 0, 0);
}

static VkImageAspectFlags aspect_of(const FORMAT *format)
{
	switch (format->format)
	{
		case D3DFMT_D16:
			return VK_IMAGE_ASPECT_DEPTH_BIT;
		case D3DFMT_D24S8:
			return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
		default:
			return VK_IMAGE_ASPECT_COLOR_BIT;
	}
}

static VkFormat vulkan_format(const FORMAT *format)
{
	return format->format == D3DFMT_D24S8 ? depth_stencil_format : format->vulkan;
}

static unsigned int row_size(const TEXTURE *texture, unsigned int level)
{
	unsigned int width = max(texture->width >> level, 1);

	return (texture->format->compressed ? (width + 3) / 4 : width) * texture->format->bytes;
}

static unsigned int number_of_rows(const TEXTURE *texture, unsigned int level)
{
	unsigned int height = max(texture->height >> level, 1);

	return texture->format->compressed ? (height + 3) / 4 : height;
}

/* more than one of 50 pixels of the largest picture */
static int has_holes(const TEXTURE *texture)
{
	const unsigned char *at = texture->memory[0][0];
	unsigned int count = row_size(texture, 0) * number_of_rows(texture, 0) / texture->format->bytes;
	unsigned int holes = 0, i, pixel;

	for (i = 0; i < count; i++, at += texture->format->bytes)
	{
		switch (texture->format->format)
		{
			case D3DFMT_A8R8G8B8:
				holes += at[3] < 128;
				break;
			case D3DFMT_A1R5G5B5:
				holes += at[1] < 128;
				break;
			case D3DFMT_A4R4G4B4:
				holes += at[1] < 128;
				break;
			case D3DFMT_DXT1:		/* the fourth colour of a block with 3 colours */
				if (*(const unsigned short *)at <= *(const unsigned short *)(at + 2))
					for (pixel = 0; pixel < 32; pixel += 2)
						holes += (*(const unsigned int *)(at + 4) >> pixel & 3) == 3;

				break;
			case D3DFMT_DXT2:
			case D3DFMT_DXT3:
				for (pixel = 0; pixel < 16; pixel++)
					holes += (at[pixel / 2] >> pixel % 2 * 4 & 15) < 8;

				break;
			case D3DFMT_DXT4:
			case D3DFMT_DXT5:
				for (pixel = 0; pixel < 16; pixel++)
				{
					int code = *(const unsigned __int64 *)at >> (16 + pixel * 3) & 7;
					int steps = at[0] > at[1] ? 7 : 5;
					int alpha = code < 2 ? at[code] : code <= steps ? (at[0] * (steps + 1 - code) + at[1] * (code - 1)) / steps : code == 6 ? 0 : 255;

					holes += alpha < 128;
				}

				break;
			default:
				return 0;
		}
	}

	return holes > count * (texture->format->compressed ? 16 : 1) / 50;
}

/* gives the image its layout and copies what has changed */
static void prepare_texture(TEXTURE *texture)
{
	unsigned int layer, level;

	if (!texture->ready)
	{
		end_rendering();
		full_barrier(texture->image, aspect_of(texture->format), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
		texture->ready = 1;
	}

	for (layer = 0; layer < texture->layers; layer++)
	{
		if (!texture->changed[layer])
			continue;
		end_rendering();
		if (texture->changed[0] & 1)
			texture->holes = has_holes(texture);

		for (level = 0; level < texture->levels; level++)
		{
			VkBufferImageCopy copy = {0};
			unsigned int size = row_size(texture, level) * number_of_rows(texture, level);
			SLICE slice;

			if (!(texture->changed[layer] >> level & 1))
				continue;
			slice = frame_memory(size);
			memcpy(slice.data, texture->memory[layer][level], size);
			copy.bufferOffset = slice.offset;
			copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			copy.imageSubresource.mipLevel = level;
			copy.imageSubresource.baseArrayLayer = layer;
			copy.imageSubresource.layerCount = 1;
			copy.imageExtent.width = max(texture->width >> level, 1);
			copy.imageExtent.height = max(texture->height >> level, 1);
			copy.imageExtent.depth = 1;
			vkCmdCopyBufferToImage(commands(), slice.buffer, texture->image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
		}

		texture->changed[layer] = 0;
		full_barrier(VK_NULL_HANDLE, 0, 0, 0);
	}
}

static void begin_rendering(void)
{
	VkRenderingAttachmentInfo colour = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
	VkRenderingAttachmentInfo z = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
	VkRenderingInfo info = {VK_STRUCTURE_TYPE_RENDERING_INFO};

	if (rendering)
		return;
	prepare_texture(target->texture);
	colour.imageView = target->view;
	colour.imageLayout = z.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	colour.loadOp = z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	colour.storeOp = z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	info.renderArea.extent.width = max(target->texture->width >> target->level, 1);
	info.renderArea.extent.height = max(target->texture->height >> target->level, 1);
	info.layerCount = 1;
	info.colorAttachmentCount = 1;
	info.pColorAttachments = &colour;
	if (depth)
	{
		prepare_texture(depth->texture);
		z.imageView = depth->view;
		info.renderArea.extent.width = min(info.renderArea.extent.width, depth->texture->width);
		info.renderArea.extent.height = min(info.renderArea.extent.height, depth->texture->height);
		info.pDepthAttachment = &z;
		if (aspect_of(depth->texture->format) & VK_IMAGE_ASPECT_STENCIL_BIT)
			info.pStencilAttachment = &z;
	}
	vkCmdBeginRendering(commands(), &info);
	rendering = 1;
}

/* textures and surfaces */

static const FORMAT *find_format(D3DFORMAT format)
{
	int i;

	for (i = 0; i < COUNT(formats); i++)
		if (formats[i].format == format)
			return &formats[i];

	return NULL;
}

static VkImageView create_view(TEXTURE *texture, VkImageViewType type, unsigned int level, unsigned int levels, unsigned int layer, int attachment)
{
	VkImageViewCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
	VkImageView view;

	info.image = texture->image;
	info.viewType = type;
	info.format = vulkan_format(texture->format);
	if (!attachment)
		info.components = texture->format->swizzle;
	info.subresourceRange.aspectMask = aspect_of(texture->format);
	if (!attachment)		/* a shader reads the depth alone */
		info.subresourceRange.aspectMask &= ~VK_IMAGE_ASPECT_STENCIL_BIT;
	info.subresourceRange.baseMipLevel = level;
	info.subresourceRange.levelCount = levels;
	info.subresourceRange.baseArrayLayer = layer;
	info.subresourceRange.layerCount = type == VK_IMAGE_VIEW_TYPE_CUBE ? 6 : 1;
	CHECK(vkCreateImageView(device, &info, NULL, &view));
	return view;
}

static TEXTURE *create_texture(unsigned int width, unsigned int height, unsigned int levels, unsigned int layers, unsigned int samples, DWORD usage, D3DFORMAT format)
{
	const FORMAT *found = find_format(format);
	VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	VkMemoryRequirements needs;
	TEXTURE *texture;
	unsigned int full = 1;

	if (!found || !width || !height)
		return NULL;

	while (max(width, height) >> full)
		full++;

	if (!levels || levels > full)
		levels = full;
	texture = calloc(1, sizeof(TEXTURE));
	texture->vtbl = layers == 6 ? (const void *)&cube_texture_vtbl : &texture_vtbl;
	texture->references = 1;
	texture->format = found;
	texture->width = width;
	texture->height = height;
	texture->levels = levels;
	texture->layers = layers;
	texture->samples = samples;
	texture->usage = usage;
	texture->target = (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) != 0;
	info.imageType = VK_IMAGE_TYPE_2D;
	info.format = vulkan_format(found);
	info.extent.width = width;
	info.extent.height = height;
	info.extent.depth = 1;
	info.mipLevels = levels;
	info.arrayLayers = layers;
	info.samples = samples;		/* the bits are the numbers */
	if (layers == 6)
		info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
	info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	if (usage & D3DUSAGE_RENDERTARGET)
		info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	if (usage & D3DUSAGE_DEPTHSTENCIL)
		info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	else if (samples > 1)
		info.usage &= ~(VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
	CHECK(vkCreateImage(device, &info, NULL, &texture->image));
	vkGetImageMemoryRequirements(device, texture->image, &needs);
	texture->space = allocate_space(&image_blocks, needs.size, needs.alignment, needs.memoryTypeBits);
	CHECK(vkBindImageMemory(device, texture->image, texture->space.block->memory, (VkDeviceSize)texture->space.page * PAGE));
	if (usage & D3DUSAGE_DEPTHSTENCIL || samples == 1)
		texture->view = create_view(texture, layers == 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D, 0, levels, 0, 0);
	return texture;
}

static void release_texture(TEXTURE *texture)
{
	GARBAGE *g;
	unsigned int layer, level;

	if (!texture || --texture->references)
		return;

	for (layer = 0; layer < STAGES; layer++)
	{
		if (textures[layer] == texture)
		{
			textures[layer] = NULL;
			textures_changed = state_changed = 1;
		}
	}

	g = add_garbage();
	g->image = texture->image;
	g->views[0] = texture->view;
	g->space = texture->space;

	for (layer = 0; layer < 6; layer++)
		for (level = 0; level < 16; level++)
			free(texture->memory[layer][level]);

	free(texture);
}

static SURFACE *create_surface_layer(TEXTURE *texture, unsigned int layer, unsigned int level)
{
	SURFACE *surface = calloc(1, sizeof(SURFACE));

	surface->vtbl = &surface_vtbl;
	surface->references = 1;
	surface->texture = texture;
	surface->level = level;
	surface->layer = layer;
	if (texture->target)
		surface->view = create_view(texture, VK_IMAGE_VIEW_TYPE_2D, level, 1, layer, 1);
	return surface;
}

static SURFACE *create_surface(TEXTURE *texture, unsigned int level)
{
	return create_surface_layer(texture, 0, level);
}

static void release_surface(SURFACE *surface)
{
	if (!surface || --surface->references)
		return;
	add_garbage()->views[0] = surface->view;
	release_texture(surface->texture);
	free(surface);
}

static SURFACE *create_target(unsigned int width, unsigned int height, unsigned int samples, DWORD usage, D3DFORMAT format)
{
	TEXTURE *texture = create_texture(width, height, 1, 1, samples, usage, format);

	return texture ? create_surface(texture, 0) : NULL;		/* which now holds the only reference */
}

static HRESULT lock_level(TEXTURE *texture, unsigned int layer, unsigned int level, D3DLOCKED_RECT *locked, const RECT *rectangle)
{
	unsigned int pitch;

	if (level >= texture->levels || layer >= texture->layers)
		return D3DERR_INVALIDCALL;
	pitch = row_size(texture, level);
	if (!texture->memory[layer][level])
		texture->memory[layer][level] = calloc(number_of_rows(texture, level), pitch);
	locked->Pitch = pitch;
	locked->pBits = texture->memory[layer][level];
	if (rectangle)
	{
		int block = texture->format->compressed ? 4 : 1;

		locked->pBits = (char *)locked->pBits + rectangle->top / block * pitch + rectangle->left / block * texture->format->bytes;
	}
	return D3D_OK;
}

static HRESULT unlock_level(TEXTURE *texture, unsigned int layer, unsigned int level)
{
	if (level >= texture->levels || layer >= texture->layers)
		return D3DERR_INVALIDCALL;
	EnterCriticalSection(&lock);
	if (!texture->target && texture->memory[layer][level])
	{
		texture->changed[layer] |= 1 << level;
		textures_changed = 1;
	}
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static ULONG STDMETHODCALLTYPE texture_release(IDirect3DTexture9 *self)
{
	ULONG left = ((TEXTURE *)self)->references - 1;

	EnterCriticalSection(&lock);
	release_texture((TEXTURE *)self);
	LeaveCriticalSection(&lock);
	return left;
}

static void STDMETHODCALLTYPE texture_preload(IDirect3DTexture9 *self)
{
}

static HRESULT STDMETHODCALLTYPE texture_get_surface(IDirect3DTexture9 *self, UINT level, IDirect3DSurface9 **surface)
{
	TEXTURE *texture = (TEXTURE *)self;

	if (level >= texture->levels)
		return D3DERR_INVALIDCALL;
	EnterCriticalSection(&lock);
	texture->references++;
	*surface = (IDirect3DSurface9 *)create_surface(texture, level);
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE texture_lock(IDirect3DTexture9 *self, UINT level, D3DLOCKED_RECT *locked, const RECT *rectangle, DWORD flags)
{
	return lock_level((TEXTURE *)self, 0, level, locked, rectangle);
}

static HRESULT STDMETHODCALLTYPE texture_unlock(IDirect3DTexture9 *self, UINT level)
{
	return unlock_level((TEXTURE *)self, 0, level);
}

static const IDirect3DTexture9Vtbl texture_vtbl =
{
	.Release = texture_release, .PreLoad = texture_preload, .GetSurfaceLevel = texture_get_surface, .LockRect = texture_lock, .UnlockRect = texture_unlock
};

static HRESULT STDMETHODCALLTYPE cube_get_surface(IDirect3DCubeTexture9 *self, D3DCUBEMAP_FACES face, UINT level, IDirect3DSurface9 **surface)
{
	TEXTURE *texture = (TEXTURE *)self;

	if (face >= texture->layers || level >= texture->levels)
		return D3DERR_INVALIDCALL;
	EnterCriticalSection(&lock);
	texture->references++;
	*surface = (IDirect3DSurface9 *)create_surface_layer(texture, face, level);
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE cube_lock(IDirect3DCubeTexture9 *self, D3DCUBEMAP_FACES face, UINT level, D3DLOCKED_RECT *locked, const RECT *rectangle, DWORD flags)
{
	return lock_level((TEXTURE *)self, face, level, locked, rectangle);
}

static HRESULT STDMETHODCALLTYPE cube_unlock(IDirect3DCubeTexture9 *self, D3DCUBEMAP_FACES face, UINT level)
{
	return unlock_level((TEXTURE *)self, face, level);
}

static const IDirect3DCubeTexture9Vtbl cube_texture_vtbl =
{
	.Release = (void *)texture_release, .PreLoad = (void *)texture_preload, .GetCubeMapSurface = cube_get_surface, .LockRect = cube_lock, .UnlockRect = cube_unlock
};

static ULONG STDMETHODCALLTYPE surface_release(IDirect3DSurface9 *self)
{
	ULONG left = ((SURFACE *)self)->references - 1;

	EnterCriticalSection(&lock);
	release_surface((SURFACE *)self);
	LeaveCriticalSection(&lock);
	return left;
}

static HRESULT STDMETHODCALLTYPE surface_get_desc(IDirect3DSurface9 *self, D3DSURFACE_DESC *description)
{
	SURFACE *surface = (SURFACE *)self;

	memset(description, 0, sizeof(*description));
	description->Format = surface->texture->format->format;
	description->Type = D3DRTYPE_SURFACE;
	description->Usage = surface->texture->usage;
	description->Width = max(surface->texture->width >> surface->level, 1);
	description->Height = max(surface->texture->height >> surface->level, 1);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE surface_lock(IDirect3DSurface9 *self, D3DLOCKED_RECT *locked, const RECT *rectangle, DWORD flags)
{
	return lock_level(((SURFACE *)self)->texture, ((SURFACE *)self)->layer, ((SURFACE *)self)->level, locked, rectangle);
}

static HRESULT STDMETHODCALLTYPE surface_unlock(IDirect3DSurface9 *self)
{
	return unlock_level(((SURFACE *)self)->texture, ((SURFACE *)self)->layer, ((SURFACE *)self)->level);
}

static const IDirect3DSurface9Vtbl surface_vtbl =
{
	.Release = surface_release, .GetDesc = surface_get_desc, .LockRect = surface_lock, .UnlockRect = surface_unlock
};

/* vertex and index buffers */

static BUFFER *new_buffer(unsigned int size)
{
	BUFFER *buffer = calloc(1, sizeof(BUFFER));

	buffer->vtbl = &buffer_vtbl;
	buffer->references = 1;
	buffer->size = size;
	buffer->memory = calloc(1, size);
	buffer->changed = 1;
	return buffer;
}

static SLICE buffer_slice(BUFFER *buffer)
{
	SLICE slice;

	if (buffer->changed)
	{
		if (buffer->space.block)
			add_garbage()->space = buffer->space;
		buffer->space = allocate_space(&buffer_blocks, buffer->size, 1, 0);
		memcpy(buffer->space.block->data + (size_t)buffer->space.page * PAGE, buffer->memory, buffer->size);
		buffer->changed = buffer->locked;
	}
	slice.buffer = buffer->space.block->buffer;
	slice.offset = (VkDeviceSize)buffer->space.page * PAGE;
	slice.data = NULL;
	return slice;
}

static ULONG STDMETHODCALLTYPE buffer_release(IDirect3DVertexBuffer9 *self)
{
	BUFFER *buffer = (BUFFER *)self;
	ULONG left = --buffer->references;

	if (left)
		return left;
	EnterCriticalSection(&lock);
	if (stream == buffer)
		stream = NULL;
	if (indices == buffer)
		indices = NULL;
	if (buffer->space.block)
		add_garbage()->space = buffer->space;
	free(buffer->memory);
	free(buffer);
	LeaveCriticalSection(&lock);
	return 0;
}

static void STDMETHODCALLTYPE buffer_preload(IDirect3DVertexBuffer9 *self)
{
}

static HRESULT STDMETHODCALLTYPE buffer_lock(IDirect3DVertexBuffer9 *self, UINT offset, UINT size, void **data, DWORD flags)
{
	BUFFER *buffer = (BUFFER *)self;

	if (offset > buffer->size)
		return D3DERR_INVALIDCALL;
	buffer->locked = buffer->changed = 1;
	*data = buffer->memory + offset;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE buffer_unlock(IDirect3DVertexBuffer9 *self)
{
	((BUFFER *)self)->locked = 0;
	((BUFFER *)self)->changed = 1;
	return D3D_OK;
}

static const IDirect3DVertexBuffer9Vtbl buffer_vtbl =		/* IDirect3DIndexBuffer9's is the same */
{
	.Release = buffer_release, .PreLoad = buffer_preload, .Lock = buffer_lock, .Unlock = buffer_unlock
};

/* shaders, vertex layouts and queries */

static VkShaderModule create_module(unsigned int hash, int pixel)
{
	VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
	VkShaderModule module;
	int i;

	for (i = 0; i < COUNT(shaders); i++)
	{
		if (shaders[i].hash == hash && shaders[i].pixel == pixel)
		{
			info.codeSize = shaders[i].size;
			info.pCode = shaders[i].code;
			CHECK(vkCreateShaderModule(device, &info, NULL, &module));
			return module;
		}
	}

	return VK_NULL_HANDLE;
}

/* the hash of tools/x64shaders.py, over the same words */
static HRESULT create_shader(const DWORD *code, int pixel, void **result)
{
	unsigned int hash = 0x811c9dc5;
	const DWORD *at = code + 1;
	SHADER *shader;
	VkShaderModule module;

	while (*at != 0xffff)
	{
		if ((*at & 0xffff) == 0xfffe)
			at += 1 + (*at >> 16 & 0x7fff);
		else if ((*at & 0xffff) == 0x51)
			at += 6;
		else
			for (at++; *at >> 31; at++)
				;
	}

	for (; code <= at; code++)
		hash = (hash ^ *code) * 0x01000193;

	module = create_module(hash, pixel);
	if (!module)
	{
		write_log("A shader of the game has no translation: run tools/x64shaders.py");
		return D3DERR_INVALIDCALL;
	}
	shader = calloc(1, sizeof(SHADER));
	shader->vtbl = &shader_vtbl;
	shader->references = 1;
	shader->module = module;
	*result = shader;
	return D3D_OK;
}

static ULONG STDMETHODCALLTYPE shader_release(IDirect3DVertexShader9 *self)
{
	return 0;		/* there are 33, and pipelines use them: they stay */
}

static const IDirect3DVertexShader9Vtbl shader_vtbl = {.Release = shader_release};

static void add_attribute(LAYOUT *l, unsigned int location, VkFormat format, unsigned int offset)
{
	VkVertexInputAttributeDescription *a = &l->attributes[l->count++];

	a->location = location;
	a->binding = 0;
	a->format = format;
	a->offset = offset;
}

/* the inputs that the vertices don't have come from binding 1 */
static LAYOUT *finish_layout(LAYOUT *l)
{
	unsigned int location, i;

	for (location = 0; location < 16; location++)
	{
		for (i = 0; i < l->count && l->attributes[i].location != location; i++)
			;

		if (i < l->count)
		{
			if (location == 3)
				l->flags |= FLAG_HAS_NORMAL;
			else if (location == 5)
				l->flags |= FLAG_HAS_DIFFUSE;
			else if (location == 6)
				l->flags |= FLAG_HAS_SPECULAR;
			else if (location >= 7 && location < 15 && l->attributes[i].format == VK_FORMAT_R32G32_SFLOAT)
				l->two_coordinates |= 1 << (location - 7);
			continue;
		}
		if (location == 4)
			continue;
		add_attribute(l, location, VK_FORMAT_R32G32B32A32_SFLOAT, location == 5 ? 16 : 0);
		l->attributes[l->count - 1].binding = 1;
	}

	return l;
}

static LAYOUT *new_layout(DWORD fvf)
{
	if (number_of_layouts == MAXIMUM_LAYOUTS)
		check(VK_ERROR_UNKNOWN, "too many vertex layouts", __LINE__);
	layouts[number_of_layouts].fvf = fvf;
	return &layouts[number_of_layouts++];
}

static LAYOUT *layout_of_fvf(DWORD fvf)
{
	static const VkFormat coordinates[4] = {VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32_SFLOAT};
	static const int sizes[4] = {8, 12, 16, 4};
	LAYOUT *l;
	unsigned int offset = 12;
	int i;

	for (i = 0; i < number_of_layouts; i++)
		if (layouts[i].fvf == fvf)
			return &layouts[i];

	l = new_layout(fvf);
	if ((fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW)
	{
		add_attribute(l, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0);
		l->flags |= FLAG_TRANSFORMED;
		offset = 16;
	}
	else
		add_attribute(l, 0, VK_FORMAT_R32G32B32_SFLOAT, 0);
	if (fvf & D3DFVF_NORMAL)
	{
		add_attribute(l, 3, VK_FORMAT_R32G32B32_SFLOAT, offset);
		offset += 12;
	}
	if (fvf & D3DFVF_PSIZE)
		offset += 4;
	if (fvf & D3DFVF_DIFFUSE)
	{
		add_attribute(l, 5, VK_FORMAT_B8G8R8A8_UNORM, offset);
		offset += 4;
	}
	if (fvf & D3DFVF_SPECULAR)
	{
		add_attribute(l, 6, VK_FORMAT_B8G8R8A8_UNORM, offset);
		offset += 4;
	}

	for (i = 0; i < (int)(fvf >> D3DFVF_TEXCOUNT_SHIFT & 15); i++)
	{
		int type = fvf >> (16 + i * 2) & 3;

		add_attribute(l, 7 + i, coordinates[type], offset);
		offset += sizes[type];
	}

	return finish_layout(l);
}

static HRESULT STDMETHODCALLTYPE device_create_declaration(IDirect3DDevice9 *self, const D3DVERTEXELEMENT9 *elements, IDirect3DVertexDeclaration9 **result)
{
	static const VkFormat types[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_B8G8R8A8_UNORM};
	static const signed char locations[14] = {0, 1, 2, 3, 4, 7, 15, -1, -1, -1, 5, -1, -1, -1};
	DECLARATION *declaration = calloc(1, sizeof(DECLARATION));
	LAYOUT *l;

	EnterCriticalSection(&lock);
	l = new_layout(0);

	for (; elements->Stream != 0xff; elements++)
		if (elements->Type < COUNT(types) && elements->Usage < COUNT(locations) && locations[elements->Usage] >= 0)
			add_attribute(l, locations[elements->Usage] + elements->UsageIndex, types[elements->Type], elements->Offset);

	declaration->vtbl = &declaration_vtbl;
	declaration->references = 1;
	declaration->layout = finish_layout(l);
	*result = (IDirect3DVertexDeclaration9 *)declaration;
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static const IDirect3DVertexDeclaration9Vtbl declaration_vtbl = {.Release = (void *)shader_release};

static ULONG STDMETHODCALLTYPE query_release(IDirect3DQuery9 *self)
{
	QUERY *query = (QUERY *)self;

	EnterCriticalSection(&lock);
	add_garbage()->query = query->index;
	free(query);
	LeaveCriticalSection(&lock);
	return 0;
}

static HRESULT STDMETHODCALLTYPE query_issue(IDirect3DQuery9 *self, DWORD flags)
{
	QUERY *query = (QUERY *)self;

	EnterCriticalSection(&lock);
	end_rendering();
	if (flags & D3DISSUE_BEGIN)
	{
		vkCmdResetQueryPool(commands(), queries, query->index, 1);
		vkCmdBeginQuery(commands(), queries, query->index, VK_QUERY_CONTROL_PRECISE_BIT);
		query->issued = 0;
	}
	else
	{
		vkCmdEndQuery(commands(), queries, query->index);
		query->issued = 1;
		query->references = (long)frame_number;		/* a query has one owner: this is the frame it was issued in */
	}
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE query_get_data(IDirect3DQuery9 *self, void *data, DWORD size, DWORD flags)
{
	QUERY *query = (QUERY *)self;
	VkResult result = VK_NOT_READY;

	EnterCriticalSection(&lock);
	if (query->issued && (uint64_t)query->references < frame_number)		/* until then the reset hasn't been sent, and an older result is there */
		result = vkGetQueryPoolResults(device, queries, query->index, 1, sizeof(DWORD), data, sizeof(DWORD), 0);
	LeaveCriticalSection(&lock);
	return result == VK_SUCCESS ? S_OK : S_FALSE;
}

static const IDirect3DQuery9Vtbl query_vtbl = {.Release = query_release, .Issue = query_issue, .GetData = query_get_data};

/* drawing */

static VkBlendFactor blend_factor(DWORD factor, int target_alpha)
{
	switch (factor)
	{
		case D3DBLEND_ZERO:
			return VK_BLEND_FACTOR_ZERO;
		case D3DBLEND_SRCCOLOR:
			return VK_BLEND_FACTOR_SRC_COLOR;
		case D3DBLEND_INVSRCCOLOR:
			return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
		case D3DBLEND_SRCALPHA:
			return VK_BLEND_FACTOR_SRC_ALPHA;
		case D3DBLEND_INVSRCALPHA:
			return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		case D3DBLEND_DESTALPHA:
			return target_alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_ONE;
		case D3DBLEND_INVDESTALPHA:
			return target_alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ZERO;
		case D3DBLEND_DESTCOLOR:
			return VK_BLEND_FACTOR_DST_COLOR;
		case D3DBLEND_INVDESTCOLOR:
			return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
		case D3DBLEND_SRCALPHASAT:
			return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
		default:
			return VK_BLEND_FACTOR_ONE;
	}
}

static VkPipeline create_pipeline(const PIPELINE_KEY *key)
{
	static const VkDynamicState dynamic[] =
	{
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
		VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,
		VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_DEPTH_BIAS,
		VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE
	};
	VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
	VkVertexInputBindingDescription bindings[2] = {{0, 0, VK_VERTEX_INPUT_RATE_VERTEX}, {1, 0, VK_VERTEX_INPUT_RATE_VERTEX}};
	VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
	VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
	VkPipelineViewportStateCreateInfo view = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
	VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
	VkPipelineMultisampleStateCreateInfo samples = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
	VkPipelineDepthStencilStateCreateInfo z = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
	VkPipelineColorBlendAttachmentState blend = {0};
	VkPipelineColorBlendStateCreateInfo blends = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
	VkPipelineDynamicStateCreateInfo dynamics = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
	VkPipelineRenderingCreateInfo formats_used = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
	VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
	VkPipeline pipeline;

	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = key->vertex;
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = key->pixel;
	stages[0].pName = stages[1].pName = "main";
	input.vertexBindingDescriptionCount = 2;
	input.pVertexBindingDescriptions = bindings;
	input.vertexAttributeDescriptionCount = key->layout->count;
	input.pVertexAttributeDescriptions = key->layout->attributes;
	assembly.topology = key->topology;
	view.viewportCount = view.scissorCount = 1;
	raster.depthClampEnable = key->clamp & 1;
	raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
	raster.depthBiasEnable = VK_TRUE;
	raster.lineWidth = 1.0f;
	samples.rasterizationSamples = key->samples;
	samples.alphaToCoverageEnable = (key->clamp & 2) != 0;
	blend.colorWriteMask = key->write_mask;		/* red, green, blue and alpha are the same bits in both */
	if (key->blend)
	{
		blend.blendEnable = VK_TRUE;
		blend.srcColorBlendFactor = blend.srcAlphaBlendFactor = key->blend >> 8 & 255;
		blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = key->blend >> 16 & 255;
		blend.colorBlendOp = blend.alphaBlendOp = key->blend >> 24;
	}
	blends.attachmentCount = 1;
	blends.pAttachments = &blend;
	dynamics.dynamicStateCount = COUNT(dynamic);
	dynamics.pDynamicStates = dynamic;
	formats_used.colorAttachmentCount = 1;
	formats_used.pColorAttachmentFormats = &key->colour_format;
	formats_used.depthAttachmentFormat = key->depth_format;
	if (key->depth_format == depth_stencil_format)
		formats_used.stencilAttachmentFormat = key->depth_format;
	info.pNext = &formats_used;
	info.stageCount = 2;
	info.pStages = stages;
	info.pVertexInputState = &input;
	info.pInputAssemblyState = &assembly;
	info.pViewportState = &view;
	info.pRasterizationState = &raster;
	info.pMultisampleState = &samples;
	info.pDepthStencilState = &z;
	info.pColorBlendState = &blends;
	info.pDynamicState = &dynamics;
	info.layout = pipeline_layout;
	CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, NULL, &pipeline));
	return pipeline;
}

static VkPipeline find_pipeline(const PIPELINE_KEY *key)
{
	const unsigned int *words = (const unsigned int *)key;
	unsigned int hash = 0x811c9dc5;
	int i;

	for (i = 0; i < sizeof(PIPELINE_KEY) / 4; i++)
		hash = (hash ^ words[i]) * 0x01000193;

	for (hash ^= hash >> 15;; hash++)
	{
		hash &= MAXIMUM_PIPELINES - 1;
		if (!pipelines[hash].pipeline)
			break;
		if (!memcmp(&pipelines[hash].key, key, sizeof(PIPELINE_KEY)))
			return pipelines[hash].pipeline;
	}

	if (++number_of_pipelines == MAXIMUM_PIPELINES)
		check(VK_ERROR_UNKNOWN, "too many pipelines", __LINE__);
	pipelines[hash].key = *key;
	return pipelines[hash].pipeline = create_pipeline(key);
}

static VkSampler find_sampler(const DWORD *states)
{
	static const VkSamplerAddressMode modes[] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
		VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE};
	VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
	int i;

	for (i = 0; i < number_of_samplers; i++)
		if (!memcmp(samplers[i].states, states, sizeof(samplers[i].states)))
			return samplers[i].sampler;

	if (number_of_samplers == MAXIMUM_SAMPLERS)
		check(VK_ERROR_UNKNOWN, "too many samplers", __LINE__);
	info.magFilter = states[D3DSAMP_MAGFILTER] >= D3DTEXF_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
	info.minFilter = states[D3DSAMP_MINFILTER] >= D3DTEXF_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
	info.mipmapMode = states[D3DSAMP_MIPFILTER] >= D3DTEXF_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
	info.addressModeU = modes[min(states[D3DSAMP_ADDRESSU], 5)];
	info.addressModeV = modes[min(states[D3DSAMP_ADDRESSV], 5)];
	info.addressModeW = modes[min(states[D3DSAMP_ADDRESSW], 5)];
	info.mipLodBias = max(-15.0f, min(15.0f, *(const float *)&states[D3DSAMP_MIPMAPLODBIAS]));
	info.minLod = (float)states[D3DSAMP_MAXMIPLEVEL];
	info.maxLod = states[D3DSAMP_MIPFILTER] == D3DTEXF_NONE ? info.minLod : VK_LOD_CLAMP_NONE;
	if (states[D3DSAMP_MINFILTER] == D3DTEXF_ANISOTROPIC && states[D3DSAMP_MAXANISOTROPY] > 1)
	{
		info.anisotropyEnable = VK_TRUE;
		info.maxAnisotropy = min((float)states[D3DSAMP_MAXANISOTROPY], gpu_properties.limits.maxSamplerAnisotropy);
	}
	/* ponytail: the three fixed border colours; VK_EXT_custom_border_color if the game sets another */
	info.borderColor = (states[D3DSAMP_BORDERCOLOR] & 0xffffff) ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE
		: states[D3DSAMP_BORDERCOLOR] >> 24 ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
	memcpy(samplers[number_of_samplers].states, states, sizeof(samplers[0].states));
	CHECK(vkCreateSampler(device, &info, NULL, &samplers[number_of_samplers].sampler));
	return samplers[number_of_samplers++].sampler;
}

static void set_colour(float *result, D3DCOLOR colour)
{
	result[0] = (colour >> 16 & 255) / 255.0f;
	result[1] = (colour >> 8 & 255) / 255.0f;
	result[2] = (colour & 255) / 255.0f;
	result[3] = (colour >> 24) / 255.0f;
}

static int use_alpha_to_coverage(void)
{
	const DWORD *r = render_states;
	DWORD ref = r[D3DRS_ALPHAREF] & 255;

	return target && target->texture->samples > 1 && layout && !(layout->flags & FLAG_TRANSFORMED)
		&& !r[D3DRS_ALPHABLENDENABLE] && r[D3DRS_ALPHATESTENABLE]
		&& r[D3DRS_ZENABLE] && r[D3DRS_ZWRITEENABLE]
		&& !(r[D3DRS_COLORWRITEENABLE] & 8)
		&& (r[D3DRS_ALPHAFUNC] == D3DCMP_GREATER || r[D3DRS_ALPHAFUNC] == D3DCMP_GREATEREQUAL)
		&& ref >= 2 && ref < 254;
}

/* the pattern takes the place of the last texture, which the track doesn't use */
static const DWORD pattern_states[14] = {[D3DSAMP_ADDRESSU] = D3DTADDRESS_WRAP, [D3DSAMP_ADDRESSV] = D3DTADDRESS_WRAP, [D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP,
	[D3DSAMP_MAGFILTER] = D3DTEXF_LINEAR, [D3DSAMP_MINFILTER] = D3DTEXF_ANISOTROPIC, [D3DSAMP_MIPFILTER] = D3DTEXF_LINEAR, [D3DSAMP_MAXANISOTROPY] = 16};

static int draws_leaves(void)
{
	return leaves_lit && textures[0] && textures[0]->leaves && textures[0]->holes && !textures[7] && !pixel_shader
		&& (layout->flags & (FLAG_HAS_DIFFUSE | FLAG_HAS_NORMAL | FLAG_TRANSFORMED)) == FLAG_HAS_DIFFUSE;
}

static void fill_state(void)
{
	const DWORD *r = render_states;
	int i, own = r[D3DRS_COLORVERTEX] != 0;

	state.modes[0] = layout->flags;
	if (r[D3DRS_LIGHTING])
		state.modes[0] |= FLAG_LIGHTING;
	if (light_enabled)
		state.modes[0] |= FLAG_LIGHT;
	if (r[D3DRS_NORMALIZENORMALS])
		state.modes[0] |= FLAG_NORMALIZE;
	if (r[D3DRS_LOCALVIEWER])
		state.modes[0] |= FLAG_LOCAL_VIEWER;
	if (r[D3DRS_SPECULARENABLE])
		state.modes[0] |= FLAG_SPECULAR;
	if (r[D3DRS_SHADEMODE] == D3DSHADE_FLAT)
		state.modes[0] |= FLAG_FLAT;
	if (r[D3DRS_FOGENABLE])
		state.modes[0] |= FLAG_FOG;
	if (r[D3DRS_RANGEFOGENABLE])
		state.modes[0] |= FLAG_RANGE_FOG;
	if (draws_leaves())
		state.modes[0] |= FLAG_LEAVES;
	state.modes[1] = r[D3DRS_FOGVERTEXMODE];
	state.modes[2] = r[D3DRS_FOGTABLEMODE];
	if (use_alpha_to_coverage())
		state.modes[3] = 8;
	else
		state.modes[3] = r[D3DRS_ALPHATESTENABLE] && r[D3DRS_ALPHAFUNC] != D3DCMP_ALWAYS ? r[D3DRS_ALPHAFUNC] : 0;
	state.sources[0] = own ? r[D3DRS_DIFFUSEMATERIALSOURCE] : 0;
	state.sources[1] = own ? r[D3DRS_AMBIENTMATERIALSOURCE] : 0;
	state.sources[2] = own ? r[D3DRS_SPECULARMATERIALSOURCE] : 0;
	state.sources[3] = own ? r[D3DRS_EMISSIVEMATERIALSOURCE] : 0;
	set_colour(state.ambient, r[D3DRS_AMBIENT]);
	set_colour(state.fog_colour, r[D3DRS_FOGCOLOR]);
	set_colour(state.texture_factor, r[D3DRS_TEXTUREFACTOR]);
	state.fog[0] = *(const float *)&r[D3DRS_FOGSTART];
	state.fog[1] = *(const float *)&r[D3DRS_FOGEND];
	state.fog[2] = *(const float *)&r[D3DRS_FOGDENSITY];
	state.values[1] = *(const float *)&r[D3DRS_POINTSIZE];
	state.values[2] = (float)(r[D3DRS_ALPHAREF] & 255);
	state.viewport[0] = (float)viewport.X;
	state.viewport[1] = (float)viewport.Y;
	state.viewport[2] = (float)viewport.Width;
	state.viewport[3] = (float)viewport.Height;

	for (i = 0; i < STAGES; i++)
	{
		const DWORD *s = stage_states[i];
		DWORD flags = s[D3DTSS_TEXTURETRANSFORMFLAGS];

		state.stages[i][0] = s[D3DTSS_COLOROP] | s[D3DTSS_COLORARG1] << 8 | s[D3DTSS_COLORARG2] << 16 | s[D3DTSS_COLORARG0] << 24;
		state.stages[i][1] = s[D3DTSS_ALPHAOP] | s[D3DTSS_ALPHAARG1] << 8 | s[D3DTSS_ALPHAARG2] << 16 | s[D3DTSS_ALPHAARG0] << 24;
		state.stages[i][2] = s[D3DTSS_TEXCOORDINDEX];
		state.stages[i][3] = (textures[i] ? 1 : 0) | (textures[i] && textures[i]->layers == 6 ? 2 : 0)
			| ((layout->two_coordinates >> (s[D3DTSS_TEXCOORDINDEX] & 7) & 1) ? 4 : 0) | (flags & D3DTTFF_PROJECTED ? 256 : 0)
			| (s[D3DTSS_RESULTARG] == D3DTA_TEMP ? 512 : 0) | (flags & 7) << 16;
	}
}

static void push_state(VkCommandBuffer cmd)
{
	VkWriteDescriptorSet writes[5];
	VkDescriptorBufferInfo buffers[3];
	VkDescriptorImageInfo images[2][STAGES];
	unsigned int count = 0;
	int i;

#define PUSH_BLOCK(changed, number, source) \
	if (changed || everything_changed) \
	{ \
		SLICE slice = frame_memory(sizeof(source)); \
		memcpy(slice.data, &source, sizeof(source)); \
		buffers[number].buffer = slice.buffer; \
		buffers[number].offset = slice.offset; \
		buffers[number].range = sizeof(source); \
		memset(&writes[count], 0, sizeof(writes[0])); \
		writes[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; \
		writes[count].dstBinding = number; \
		writes[count].descriptorCount = 1; \
		writes[count].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; \
		writes[count++].pBufferInfo = &buffers[number]; \
		changed = 0; \
	}

	PUSH_BLOCK(vertex_constants_changed, 0, vertex_constants)
	PUSH_BLOCK(pixel_constants_changed, 1, pixel_constants)
	if (state_changed || everything_changed)
		fill_state();
	PUSH_BLOCK(state_changed, 2, state)
	if (textures_changed || everything_changed)
	{
		for (i = 0; i < STAGES; i++)
		{
			int cube = textures[i] && textures[i]->layers == 6;
			VkSampler sampler = find_sampler(sampler_states[i]);

			images[0][i].sampler = images[1][i].sampler = sampler;
			images[0][i].imageLayout = images[1][i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
			images[0][i].imageView = textures[i] && !cube ? textures[i]->view : no_texture[0]->view;
			images[1][i].imageView = cube ? textures[i]->view : no_texture[1]->view;
		}

		if (draws_leaves())
		{
			images[0][7].sampler = find_sampler(pattern_states);
			images[0][7].imageView = leaves->view;
		}

		for (i = 0; i < 2; i++)
		{
			memset(&writes[count], 0, sizeof(writes[0]));
			writes[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			writes[count].dstBinding = 3 + i;
			writes[count].descriptorCount = STAGES;
			writes[count].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			writes[count++].pImageInfo = images[i];
		}

		textures_changed = 0;
	}
	if (count)
		push_descriptors(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, count, writes);
	everything_changed = 0;
}

#define PATTERN_SIZE 512
#define PATTERN_LEVELS 10

static float pattern[PATTERN_SIZE][PATTERN_SIZE];

/* A picture that repeats, from the pattern: around a half, and always with this contrast. */
static TEXTURE *create_pattern(float contrast)
{
	TEXTURE *texture = create_texture(PATTERN_SIZE, PATTERN_SIZE, PATTERN_LEVELS, 1, 1, 0, D3DFMT_A8R8G8B8);
	float sum = 0.0f, square = 0.0f, scale;
	int x, y, level, size;

	for (y = 0; y < PATTERN_SIZE; y++)
		for (x = 0; x < PATTERN_SIZE; x++)
			sum += pattern[y][x];

	sum /= PATTERN_SIZE * PATTERN_SIZE;

	for (y = 0; y < PATTERN_SIZE; y++)
		for (x = 0; x < PATTERN_SIZE; x++)
		{
			pattern[y][x] -= sum;
			square += pattern[y][x] * pattern[y][x];
		}

	scale = contrast / (float)sqrt(square / (PATTERN_SIZE * PATTERN_SIZE));

	for (level = 0, size = PATTERN_SIZE; level < PATTERN_LEVELS; level++, size /= 2)
	{
		D3DLOCKED_RECT locked;

		lock_level(texture, 0, level, &locked, NULL);

		for (y = 0; y < size; y++)
			for (x = 0; x < size; x++)
			{
				int value;

				if (level)
					pattern[y][x] = (pattern[y * 2][x * 2] + pattern[y * 2][x * 2 + 1] + pattern[y * 2 + 1][x * 2] + pattern[y * 2 + 1][x * 2 + 1]) / 4;
				value = (int)(127.5f + 255.0f * max(-0.5f, min(0.5f, pattern[y][x] * scale)));
				((DWORD *)((char *)locked.pBits + y * locked.Pitch))[x] = 0xff000000 | value * 0x10101;
			}

		unlock_level(texture, 0, level);
	}

	return texture;
}

/* Small stones, lit from one side: a square that repeats without a seam, around a half. */
static TEXTURE *create_grain(void)
{
	static const float weights[] = {0.35f, 0.9f, 1.6f};
	static float height[PATTERN_SIZE][PATTERN_SIZE], layer[PATTERN_SIZE][PATTERN_SIZE], row[PATTERN_SIZE];
	unsigned int seed = 1, radius;
	int i, x, y, k, pass;

	memset(height, 0, sizeof(height));

	for (i = 0; i < 3; i++)
	{
		radius = 1 << i;

		for (y = 0; y < PATTERN_SIZE; y++)
			for (x = 0; x < PATTERN_SIZE; x++)
			{
				seed = seed * 1664525 + 1013904223;
				layer[y][x] = (seed >> 16) / 65535.0f - 0.5f;
			}

		/* twice along each axis: round shapes */
		for (pass = 0; pass < 4; pass++)
			for (y = 0; y < PATTERN_SIZE; y++)
			{
				for (x = 0; x < PATTERN_SIZE; x++)
				{
					row[x] = 0.0f;

					for (k = -(int)radius; k <= (int)radius; k++)
						row[x] += pass & 1 ? layer[(x + k) & (PATTERN_SIZE - 1)][y] : layer[y][(x + k) & (PATTERN_SIZE - 1)];
				}

				for (x = 0; x < PATTERN_SIZE; x++)
					*(pass & 1 ? &layer[x][y] : &layer[y][x]) = row[x] / (2 * radius + 1);
			}

		for (y = 0; y < PATTERN_SIZE; y++)
			for (x = 0; x < PATTERN_SIZE; x++)
				height[y][x] += layer[y][x] * weights[i] * radius;
	}

	for (y = 0; y < PATTERN_SIZE; y++)
		for (x = 0; x < PATTERN_SIZE; x++)
			pattern[y][x] = height[y][x] * 0.5f + height[y][x] - height[(y + 1) & (PATTERN_SIZE - 1)][(x + 1) & (PATTERN_SIZE - 1)];

	return create_pattern(0.16f);
}

/* Leaves lying over each other, each with its own brightness and turned its own way. */
static TEXTURE *create_leaves(void)
{
	unsigned int seed = 1;
	int leaf, x, y, i;

	memset(pattern, 0, sizeof(pattern));

	for (leaf = 0; leaf < 1500; leaf++)
	{
		float random[5], along_x, along_y;

		for (i = 0; i < 5; i++)
		{
			seed = seed * 1664525 + 1013904223;
			random[i] = (seed >> 16) / 65536.0f;
		}

		along_x = (float)cos(random[2] * 6.2831853f);
		along_y = (float)sin(random[2] * 6.2831853f);

		for (y = -24; y <= 24; y++)
			for (x = -24; x <= 24; x++)
			{
				float along = (x * along_x + y * along_y) / (15.0f + 8.0f * random[3]);
				float across = (y * along_x - x * along_y) / 7.0f;
				float edge = along * along + (float)fabs(across);		/* pointed at both ends */

				if (edge < 1.0f)
					pattern[((int)(random[0] * PATTERN_SIZE) + y) & (PATTERN_SIZE - 1)][((int)(random[1] * PATTERN_SIZE) + x) & (PATTERN_SIZE - 1)] =
						(0.4f + random[4]) * (1.0f - 0.7f * edge * edge) + 0.15f * across;
			}
	}

	return create_pattern(0.2f);
}

static VkStencilOp stencil_operation(DWORD operation)
{
	static const VkStencilOp operations[] = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_INCREMENT_AND_CLAMP,
		VK_STENCIL_OP_DECREMENT_AND_CLAMP, VK_STENCIL_OP_INVERT, VK_STENCIL_OP_INCREMENT_AND_WRAP, VK_STENCIL_OP_DECREMENT_AND_WRAP};

	return operations[min(operation, 8)];
}

/* D3DCMP_NEVER is 1, VK_COMPARE_OP_NEVER 0, and the order is the same */
#define COMPARISON(function) ((VkCompareOp)(max(min(function, 8), 1) - 1))

/* everything but the draw itself */
static VkCommandBuffer prepare_draw(D3DPRIMITIVETYPE type, SLICE vertices, UINT stride)
{
	static const VkPrimitiveTopology topologies[] = {0, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN};
	static const VkPrimitiveTopology classes[] = {0, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
	const DWORD *r = render_states;
	const FORMAT *format = target->texture->format;
	int has_alpha = format->format == D3DFMT_A8R8G8B8 || format->format == D3DFMT_A1R5G5B5;
	int transformed = (layout->flags & FLAG_TRANSFORMED) != 0;
	VkCommandBuffer cmd;
	VkViewport view;
	VkRect2D scissor;
	VkBuffer buffers[2];
	VkDeviceSize offsets[2], strides[2];
	SLICE constant;
	PIPELINE_KEY key;
	float bias = *(const float *)&r[D3DRS_DEPTHBIAS];
	int i;

	for (i = 0; i < STAGES; i++)
		if (textures[i])
			prepare_texture(textures[i]);

	constant = buffer_slice(defaults);
	begin_rendering();
	cmd = commands();
	push_state(cmd);
	memset(&key, 0, sizeof(key));
	key.vertex = vertex_shader ? vertex_shader->module : fixed_vertex;
	key.pixel = pixel_shader ? pixel_shader->module : fixed_pixel;
	key.layout = layout;
	key.topology = classes[type];
	key.clamp = transformed | (use_alpha_to_coverage() << 1);
	key.write_mask = r[D3DRS_COLORWRITEENABLE] & (has_alpha ? 15 : 7);
	if (r[D3DRS_ALPHABLENDENABLE])
	{
		static const VkBlendOp operations[] = {VK_BLEND_OP_ADD, VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT, VK_BLEND_OP_MIN, VK_BLEND_OP_MAX};
		DWORD from = r[D3DRS_SRCBLEND], to = r[D3DRS_DESTBLEND];

		if (from == D3DBLEND_BOTHSRCALPHA)
		{
			from = D3DBLEND_SRCALPHA;
			to = D3DBLEND_INVSRCALPHA;
		}
		else if (from == D3DBLEND_BOTHINVSRCALPHA)
		{
			from = D3DBLEND_INVSRCALPHA;
			to = D3DBLEND_SRCALPHA;
		}
		key.blend = 1 | blend_factor(from, has_alpha) << 8 | blend_factor(to, has_alpha) << 16 | operations[min(r[D3DRS_BLENDOP], 5)] << 24;
	}
	key.samples = target->texture->samples;
	key.colour_format = vulkan_format(format);
	if (depth)
		key.depth_format = vulkan_format(depth->texture->format);
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, find_pipeline(&key));

	/* a negative height turns Vulkan's y axis the way Direct3D has it */
	view.x = (float)viewport.X;
	view.y = (float)(viewport.Y + viewport.Height);
	view.width = (float)viewport.Width;
	view.height = -(float)viewport.Height;
	view.minDepth = transformed ? 0.0f : viewport.MinZ;
	view.maxDepth = transformed ? 1.0f : viewport.MaxZ;
	scissor.offset.x = viewport.X;
	scissor.offset.y = viewport.Y;
	scissor.extent.width = viewport.Width;
	scissor.extent.height = viewport.Height;
	vkCmdSetViewport(cmd, 0, 1, &view);
	vkCmdSetScissor(cmd, 0, 1, &scissor);
	vkCmdSetPrimitiveTopology(cmd, topologies[type]);
	vkCmdSetCullMode(cmd, r[D3DRS_CULLMODE] == D3DCULL_CW ? VK_CULL_MODE_FRONT_BIT : r[D3DRS_CULLMODE] == D3DCULL_CCW ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE);
	vkCmdSetDepthTestEnable(cmd, r[D3DRS_ZENABLE] != 0);
	vkCmdSetDepthWriteEnable(cmd, r[D3DRS_ZWRITEENABLE] != 0);
	vkCmdSetDepthCompareOp(cmd, COMPARISON(r[D3DRS_ZFUNC]));
	vkCmdSetDepthBias(cmd, bias * (depth && depth->texture->format->format == D3DFMT_D16 ? 65536.0f : 16777216.0f), 0.0f, *(const float *)&r[D3DRS_SLOPESCALEDEPTHBIAS]);
	vkCmdSetStencilTestEnable(cmd, r[D3DRS_STENCILENABLE] != 0);
	vkCmdSetStencilOp(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, stencil_operation(r[D3DRS_STENCILFAIL]), stencil_operation(r[D3DRS_STENCILPASS]),
		stencil_operation(r[D3DRS_STENCILZFAIL]), COMPARISON(r[D3DRS_STENCILFUNC]));
	vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, r[D3DRS_STENCILMASK]);
	vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, r[D3DRS_STENCILWRITEMASK]);
	vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, r[D3DRS_STENCILREF]);
	if (!r[D3DRS_STENCILENABLE] && r[D3DRS_ZWRITEENABLE])		/* the game doesn't use the stencil; the ambient occlusion and the road detail do */
	{
		int leaves = r[D3DRS_ALPHATESTENABLE] && r[D3DRS_ALPHAFUNC] != D3DCMP_ALWAYS && textures[0] && textures[0]->holes;
		int track = (layout->flags & (FLAG_HAS_DIFFUSE | FLAG_HAS_NORMAL | FLAG_TRANSFORMED)) == FLAG_HAS_DIFFUSE;

		vkCmdSetStencilTestEnable(cmd, VK_TRUE);
		vkCmdSetStencilOp(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS);
		vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, LEAVES | TRACK);
		vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, (leaves ? LEAVES : 0) | (track ? TRACK : 0));
	}
	buffers[0] = vertices.buffer;
	buffers[1] = constant.buffer;
	offsets[0] = vertices.offset;
	offsets[1] = constant.offset;
	strides[0] = stride;
	strides[1] = 0;
	vkCmdBindVertexBuffers2(cmd, 0, 2, buffers, offsets, NULL, strides);
	return cmd;
}

static unsigned int number_of_vertices(D3DPRIMITIVETYPE type, UINT primitives)
{
	switch (type)
	{
		case D3DPT_POINTLIST:
			return primitives;
		case D3DPT_LINELIST:
			return primitives * 2;
		case D3DPT_LINESTRIP:
			return primitives + 1;
		case D3DPT_TRIANGLELIST:
			return primitives * 3;
		default:
			return primitives + 2;
	}
}

static int can_draw(UINT primitives)
{
	return primitives && layout && target && viewport.Width && viewport.Height;
}

static HRESULT STDMETHODCALLTYPE device_draw(IDirect3DDevice9 *self, D3DPRIMITIVETYPE type, UINT first, UINT primitives)
{
	EnterCriticalSection(&lock);
	if (can_draw(primitives) && stream)
	{
		SLICE vertices = buffer_slice(stream);

		vertices.offset += stream_offset;
		vkCmdDraw(prepare_draw(type, vertices, stream_stride), number_of_vertices(type, primitives), 1, first, 0);
	}
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_draw_indexed(IDirect3DDevice9 *self, D3DPRIMITIVETYPE type, INT base, UINT lowest, UINT count, UINT first, UINT primitives)
{
	EnterCriticalSection(&lock);
	if (can_draw(primitives) && stream && indices)
	{
		SLICE vertices = buffer_slice(stream);
		SLICE index = buffer_slice(indices);
		VkCommandBuffer cmd;

		vertices.offset += stream_offset;
		cmd = prepare_draw(type, vertices, stream_stride);
		vkCmdBindIndexBuffer(cmd, index.buffer, index.offset, VK_INDEX_TYPE_UINT16);
		vkCmdDrawIndexed(cmd, number_of_vertices(type, primitives), 1, first, base, 0);
	}
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_draw_up(IDirect3DDevice9 *self, D3DPRIMITIVETYPE type, UINT primitives, const void *data, UINT stride)
{
	EnterCriticalSection(&lock);
	if (can_draw(primitives))
	{
		unsigned int count = number_of_vertices(type, primitives);
		SLICE vertices = frame_memory((VkDeviceSize)count * stride);

		memcpy(vertices.data, data, (size_t)count * stride);
		vkCmdDraw(prepare_draw(type, vertices, stride), count, 1, 0, 0);
		stream = NULL;
	}
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_clear(IDirect3DDevice9 *self, DWORD count, const D3DRECT *rectangles, DWORD flags, D3DCOLOR colour, float z, DWORD stencil)
{
	VkClearAttachment clears[2] = {0};
	VkClearRect area = {0};
	unsigned int number = 0;

	EnterCriticalSection(&lock);
	if (flags & D3DCLEAR_TARGET)
	{
		clears[number].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		set_colour(clears[number++].clearValue.color.float32, colour);
	}
	if (depth && (flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)))
	{
		if (flags & D3DCLEAR_ZBUFFER)
			clears[number].aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
		if ((flags & D3DCLEAR_STENCIL) && (aspect_of(depth->texture->format) & VK_IMAGE_ASPECT_STENCIL_BIT))
			clears[number].aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
		clears[number].clearValue.depthStencil.depth = max(0.0f, min(z, 1.0f));
		clears[number].clearValue.depthStencil.stencil = stencil;
		if (clears[number].aspectMask)
			number++;
	}
	area.rect.offset.x = viewport.X;
	area.rect.offset.y = viewport.Y;
	area.rect.extent.width = viewport.Width;
	area.rect.extent.height = viewport.Height;
	area.layerCount = 1;
	if (number && viewport.Width && viewport.Height)
	{
		begin_rendering();
		vkCmdClearAttachments(commands(), number, clears, 1, &area);
	}
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

/* the window */

static void create_swapchain(void)
{
	VkSurfaceCapabilitiesKHR capabilities;
	VkSwapchainCreateInfoKHR info = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
	VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
	VkPresentModeKHR modes[16];
	uint32_t i, count = COUNT(modes);

	CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, window_surface, &capabilities));
	swapchain_size = capabilities.currentExtent;
	if (swapchain_size.width == UINT32_MAX)		/* Wayland leaves the size to us */
	{
		RECT client;

		GetClientRect(window, &client);
		swapchain_size.width = client.right;
		swapchain_size.height = client.bottom;
	}
	if (!swapchain_size.width || !swapchain_size.height)
		return;		/* minimised */
	vkDeviceWaitIdle(device);
	info.surface = window_surface;
	info.minImageCount = max(capabilities.minImageCount, 3);
	if (capabilities.maxImageCount)
		info.minImageCount = min(info.minImageCount, capabilities.maxImageCount);
	info.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;
	info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	info.imageExtent = swapchain_size;
	info.imageArrayLayers = 1;
	info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	info.preTransform = capabilities.currentTransform;
	info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
	vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, window_surface, &count, modes);
	/* Mailbox if there is one: it neither tears nor waits, and the game has its own frame rate limit. With the others NVIDIA's driver may send the picture
	   past Windows when the window covers the screen: a screenshot shows an old one, or the overlay has no frame rate. */
	for (i = 0; i < count; i++)
	{
		if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR || (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR && info.presentMode == VK_PRESENT_MODE_FIFO_KHR
			&& present.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE))
			info.presentMode = modes[i];
	}

	info.clipped = VK_TRUE;
	info.oldSwapchain = swapchain;
	take_addresses(LEFT_FOR_GAME);		/* the driver reserves another 1 GB here */
	CHECK(vkCreateSwapchainKHR(device, &info, NULL, &swapchain));
	give_addresses_back();
	vkDestroySwapchainKHR(device, info.oldSwapchain, NULL);
	number_of_images = MAXIMUM_IMAGES;
	CHECK(vkGetSwapchainImagesKHR(device, swapchain, &number_of_images, swapchain_images));

	for (i = 0; i < number_of_images; i++)
		if (!presentable[i])
			CHECK(vkCreateSemaphore(device, &semaphore, NULL, &presentable[i]));

	swapchain_old = 0;
}

/* Full screen: the desktop gets our resolution while the window is in front, and the window is minimised when it isn't, as Direct3D does. Windows
   gives the desktop its own size back when the game ends. */
static void update_full_screen(void)
{
#ifdef __linux__
	if (!present.Windowed && !screen_changed)
		linux_full_screen(present.BackBufferWidth, present.BackBufferHeight, present.FullScreen_RefreshRateInHz);
	screen_changed = !present.Windowed;		/* SDL does the rest */
#else
	int front = GetForegroundWindow() == window;

	if (!present.Windowed && front && !screen_changed)
	{
		DEVMODEA mode = {0};

		mode.dmSize = sizeof(mode);
		mode.dmPelsWidth = present.BackBufferWidth;
		mode.dmPelsHeight = present.BackBufferHeight;
		mode.dmDisplayFrequency = present.FullScreen_RefreshRateInHz;
		mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | (mode.dmDisplayFrequency ? DM_DISPLAYFREQUENCY : 0);
		ChangeDisplaySettingsExA(NULL, &mode, NULL, CDS_FULLSCREEN, NULL);
		screen_changed = 1;
		SetWindowPos(window, HWND_TOPMOST, 0, 0, present.BackBufferWidth, present.BackBufferHeight, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
	}
	else if (screen_changed && (present.Windowed || !front))
	{
		ChangeDisplaySettingsExA(NULL, NULL, NULL, 0, NULL);
		screen_changed = 0;
		if (!present.Windowed)
			ShowWindow(window, SW_SHOWMINNOACTIVE);
	}
#endif
}

/* the back buffer through the gamma ramp; the last drawing of a frame, so no state is kept */
#define BLEND_MULTIPLY_TWICE (1 | VK_BLEND_FACTOR_DST_COLOR << 8 | VK_BLEND_FACTOR_SRC_COLOR << 16 | VK_BLEND_OP_ADD << 24)
#define BLEND_MULTIPLY (1 | VK_BLEND_FACTOR_ZERO << 8 | VK_BLEND_FACTOR_SRC_COLOR << 16 | VK_BLEND_OP_ADD << 24)

/* Draws a pixel shader over a rectangle of a surface, or over all of it. The blend is a pipeline key's; stencil: only where its bits in the
   mask are the wanted ones. */
static void draw_over(SURFACE *to, const VkRect2D *rectangle, VkShaderModule pixel, const VkDescriptorImageInfo *flat, const VkDescriptorImageInfo *other,
	const float *constants, unsigned int constants_size, unsigned int blend, SURFACE *stencil, int mask, int wanted)
{
	static LAYOUT nothing;
	VkRenderingAttachmentInfo colour = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
	VkRenderingAttachmentInfo z = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
	VkRenderingInfo info = {VK_STRUCTURE_TYPE_RENDERING_INFO};
	VkWriteDescriptorSet writes[3] = {0};
	VkDescriptorBufferInfo buffer = {0};
	VkCommandBuffer cmd = commands();
	VkViewport view = {0};
	PIPELINE_KEY key;
	SLICE constant = buffer_slice(defaults);
	VkBuffer buffers[2];
	VkDeviceSize offsets[2], strides[2] = {0};
	int count = 0;

	prepare_texture(to->texture);
	end_rendering();
	colour.imageView = to->view;
	colour.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	info.renderArea.extent.width = to->texture->width;
	info.renderArea.extent.height = to->texture->height;
	if (rectangle)
		info.renderArea = *rectangle;
	info.layerCount = info.colorAttachmentCount = 1;
	info.pColorAttachments = &colour;
	memset(&key, 0, sizeof(key));
	if (stencil)
	{
		z.imageView = stencil->view;
		z.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		z.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
		info.pDepthAttachment = &z;
		if (aspect_of(stencil->texture->format) & VK_IMAGE_ASPECT_STENCIL_BIT)
			info.pStencilAttachment = &z;
		key.depth_format = vulkan_format(stencil->texture->format);
	}
	key.vertex = gamma_vertex;
	key.pixel = pixel;
	key.layout = &nothing;
	key.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	key.blend = blend;
	key.write_mask = 7;
	key.samples = to->texture->samples;
	key.colour_format = vulkan_format(to->texture->format);
	view.width = (float)to->texture->width;
	view.height = (float)to->texture->height;
	view.maxDepth = 1.0f;
	writes[count].dstBinding = 3;
	writes[count++].pImageInfo = flat;
	if (other)
	{
		writes[count].dstBinding = 4;
		writes[count++].pImageInfo = other;
	}

	writes[0].sType = writes[1].sType = writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	writes[0].descriptorCount = writes[1].descriptorCount = STAGES;
	writes[0].descriptorType = writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	if (constants)
	{
		SLICE slice = frame_memory(sizeof(pixel_constants));

		memcpy(slice.data, constants, constants_size);
		buffer.buffer = slice.buffer;
		buffer.offset = slice.offset;
		buffer.range = sizeof(pixel_constants);
		writes[count].dstBinding = 1;
		writes[count].descriptorCount = 1;
		writes[count].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		writes[count++].pBufferInfo = &buffer;
	}
	buffers[0] = buffers[1] = constant.buffer;
	offsets[0] = offsets[1] = constant.offset;
	vkCmdBeginRendering(cmd, &info);
	rendering = 1;
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, find_pipeline(&key));
	push_descriptors(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, count, writes);
	vkCmdBindVertexBuffers2(cmd, 0, 2, buffers, offsets, NULL, strides);
	vkCmdSetViewport(cmd, 0, 1, &view);
	vkCmdSetScissor(cmd, 0, 1, &info.renderArea);
	vkCmdSetPrimitiveTopology(cmd, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
	vkCmdSetCullMode(cmd, VK_CULL_MODE_NONE);
	vkCmdSetDepthTestEnable(cmd, VK_FALSE);
	vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
	vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_ALWAYS);
	vkCmdSetDepthBias(cmd, 0.0f, 0.0f, 0.0f);
	vkCmdSetStencilTestEnable(cmd, info.pStencilAttachment != NULL);
	vkCmdSetStencilOp(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL);
	vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, mask);
	vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
	vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, wanted);
	vkCmdDraw(cmd, 3, 1, 0, 0);
	end_rendering();
	everything_changed = 1;
}

static void fill_images(VkDescriptorImageInfo *images, VkImageView view)
{
	static const DWORD states[14] = {[D3DSAMP_ADDRESSU] = D3DTADDRESS_CLAMP, [D3DSAMP_ADDRESSV] = D3DTADDRESS_CLAMP, [D3DSAMP_ADDRESSW] = D3DTADDRESS_CLAMP,
		[D3DSAMP_MAGFILTER] = D3DTEXF_LINEAR, [D3DSAMP_MINFILTER] = D3DTEXF_LINEAR};
	int i;

	for (i = 0; i < STAGES; i++)
	{
		images[i].sampler = find_sampler(states);
		images[i].imageView = view;
		images[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
}

static TEXTURE *brighten(void)
{
	VkDescriptorImageInfo images[STAGES];
	TEXTURE *from = back_buffer->texture;

	if (!bright_buffer)
		bright_buffer = create_target(from->width, from->height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8);
	fill_images(images, from->view);
	draw_over(bright_buffer, NULL, gamma_pixel, images, NULL, NULL, 0, 0, NULL, 0, 0);
	return bright_buffer->texture;
}

/* the constants that depth.glsl reads */
static void fill_projection(float (*constants)[4], float x_scale, float y_scale, float a, float b)
{
	constants[0][0] = x_scale;
	constants[0][1] = y_scale;
	constants[0][2] = viewport.MinZ + (viewport.MaxZ - viewport.MinZ) * a;
	constants[0][3] = (viewport.MaxZ - viewport.MinZ) * b;
	constants[1][0] = (float)viewport.X;
	constants[1][1] = (float)viewport.Y;
	constants[1][2] = (float)viewport.Width;
	constants[1][3] = (float)viewport.Height;
}

/* Darkens what is drawn so far where little light gets in: between cars and the road, in corners. The projection is of the current target:
   its x and y scales, and depth = a + b / distance. */
void x64_draw_ambient_occlusion(float x_scale, float y_scale, float a, float b)
{
	float constants[3][4] = {0};
	VkDescriptorImageInfo flat[STAGES], other[STAGES];
	VkRect2D rectangle;
	int multisampled, scale;
	unsigned int width, height;

	EnterCriticalSection(&lock);
	if (depth && target->texture->samples == depth->texture->samples)
	{
		multisampled = depth->texture->samples > 1;
		scale = target->texture->width > back_buffer->texture->width ? 2 : 1;		/* supersampled: the occlusion isn't */
		width = (target->texture->width + scale - 1) / scale;
		height = (target->texture->height + scale - 1) / scale;
		if (occlusion_buffer && (occlusion_buffer->texture->width != width || occlusion_buffer->texture->height != height))
		{
			release_surface(occlusion_buffer);
			occlusion_buffer = NULL;
		}
		if (!occlusion_buffer)
			occlusion_buffer = create_target(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8);
		prepare_texture(depth->texture);
		prepare_texture(occlusion_buffer->texture);
		fill_projection(constants, x_scale, y_scale, a, b);
		constants[2][0] = (float)scale;
		fill_images(flat, multisampled ? no_texture[0]->view : depth->texture->view);
		fill_images(other, multisampled ? depth->texture->view : no_texture[1]->view);
		rectangle.offset.x = viewport.X / scale;
		rectangle.offset.y = viewport.Y / scale;
		rectangle.extent.width = min((viewport.Width + scale - 1) / scale, width - rectangle.offset.x);
		rectangle.extent.height = min((viewport.Height + scale - 1) / scale, height - rectangle.offset.y);
		draw_over(occlusion_buffer, &rectangle, occlusion_pixel[multisampled], flat, other, constants[0], sizeof(constants), 0, NULL, 0, 0);
		flat[1].imageView = occlusion_buffer->texture->view;
		rectangle.offset.x = viewport.X;
		rectangle.offset.y = viewport.Y;
		rectangle.extent.width = min(viewport.Width, target->texture->width - viewport.X);
		rectangle.extent.height = min(viewport.Height, target->texture->height - viewport.Y);
		draw_over(target, &rectangle, apply_pixel[multisampled], flat, other, constants[0], sizeof(constants), BLEND_MULTIPLY, depth, LEAVES, 0);
	}
	LeaveCriticalSection(&lock);
}

/* Whether trees and bushes get finer leaves, depth and the sun shining through, in what is drawn from now on. The sun: the direction to it,
   as the camera sees it; the scales as below. */
void x64_set_leaves(int lit, float x_scale, float y_scale, const float *sun)
{
	EnterCriticalSection(&lock);
	if (lit && !leaves)
	{
		leaves = create_leaves();
		prepare_texture(leaves);
	}
	leaves_lit = lit;
	memcpy(state.sun, sun, 3 * sizeof(float));
	state.scales[0] = x_scale;
	state.scales[1] = y_scale;
	state_changed = textures_changed = 1;
	LeaveCriticalSection(&lock);
}

/* The game's name for a texture: the only thing that tells a tree from a fence. */
void x64_name_texture(void *texture, const char *name)
{
	static const char *names[] = {"TREE", "BUSH", "HEDGE", "PALM", "PINE", "BRANCH", "LEAF", "LEAVES", "FERN", "BANANA", "PLANT", "BAYA", "SHRUB", "KLIMOP", "SABAL", "NEWSAP"};
	int i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (strstr(name, names[i]))
			((TEXTURE *)texture)->leaves = 1;
}

/* Fine grain on the track near the camera. The projection as above; camera: its three axes and its position in the world. */
void x64_draw_road_detail(float x_scale, float y_scale, float a, float b, const float *camera)
{
	float constants[7][4] = {0};
	VkDescriptorImageInfo flat[STAGES], other[STAGES];
	VkRect2D rectangle;
	int multisampled;

	EnterCriticalSection(&lock);
	if (depth && target->texture->samples == depth->texture->samples)
	{
		multisampled = depth->texture->samples > 1;
		if (!grain)
			grain = create_grain();
		prepare_texture(grain);
		prepare_texture(depth->texture);
		fill_projection(constants, x_scale, y_scale, a, b);
		memcpy(constants[3], camera, 16 * sizeof(float));
		fill_images(flat, multisampled ? no_texture[0]->view : depth->texture->view);
		fill_images(other, multisampled ? depth->texture->view : no_texture[1]->view);
		flat[1].imageView = grain->view;
		flat[1].sampler = find_sampler(pattern_states);
		rectangle.offset.x = viewport.X;
		rectangle.offset.y = viewport.Y;
		rectangle.extent.width = min(viewport.Width, target->texture->width - viewport.X);
		rectangle.extent.height = min(viewport.Height, target->texture->height - viewport.Y);
		draw_over(target, &rectangle, detail_pixel[multisampled], flat, other, constants[0], sizeof(constants), BLEND_MULTIPLY_TWICE, depth, LEAVES | TRACK, TRACK);
	}
	LeaveCriticalSection(&lock);
}

static HRESULT STDMETHODCALLTYPE device_present(IDirect3DDevice9 *self, const RECT *from, const RECT *to, HWND other, const RGNDATA *region)
{
	FRAME *frame;
	VkCommandBuffer cmd;
	uint32_t image = 0;
	int visible = 0;
	VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
	VkPipelineStageFlags wait = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	RECT client;
	TEXTURE *picture;

	update_full_screen();
	EnterCriticalSection(&lock);
	cmd = commands();
	frame = &frames[frame_number % FRAMES];
	end_rendering();
	prepare_texture(back_buffer->texture);
	picture = present.Windowed ? back_buffer->texture : brighten();
	GetClientRect(window, &client);
	if (!swapchain || swapchain_old || client.right != (LONG)swapchain_size.width || client.bottom != (LONG)swapchain_size.height)
		create_swapchain();
	if (swapchain && swapchain_size.width && swapchain_size.height)
	{
		VkResult result = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, frame->acquired, VK_NULL_HANDLE, &image);

		visible = result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
		if (result != VK_SUCCESS)
			swapchain_old = 1;
		if (!visible && result != VK_ERROR_OUT_OF_DATE_KHR)
			CHECK(result);
	}
	if (visible)
	{
		VkImageBlit blit = {0};

		blit.srcSubresource.aspectMask = blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		blit.srcSubresource.layerCount = blit.dstSubresource.layerCount = 1;
		blit.srcOffsets[1].x = picture->width;
		blit.srcOffsets[1].y = picture->height;
		blit.dstOffsets[1].x = swapchain_size.width;
		blit.dstOffsets[1].y = swapchain_size.height;
		blit.srcOffsets[1].z = blit.dstOffsets[1].z = 1;
		full_barrier(swapchain_images[image], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
		vkCmdBlitImage(cmd, picture->image, VK_IMAGE_LAYOUT_GENERAL, swapchain_images[image], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
		full_barrier(swapchain_images[image], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
		submit.waitSemaphoreCount = submit.signalSemaphoreCount = 1;
		submit.pWaitSemaphores = &frame->acquired;
		submit.pWaitDstStageMask = &wait;
		submit.pSignalSemaphores = &presentable[image];
	}
	CHECK(vkEndCommandBuffer(cmd));
	CHECK(vkResetFences(device, 1, &frame->fence));
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &cmd;
	CHECK(vkQueueSubmit(queue, 1, &submit, frame->fence));
	if (visible)
	{
		VkPresentInfoKHR info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
		VkResult result;

		info.waitSemaphoreCount = 1;
		info.pWaitSemaphores = &presentable[image];
		info.swapchainCount = 1;
		info.pSwapchains = &swapchain;
		info.pImageIndices = &image;
		result = vkQueuePresentKHR(queue, &info);
		if (result != VK_SUCCESS)
			swapchain_old = 1;
		if (result != VK_ERROR_OUT_OF_DATE_KHR)
			CHECK(result);
	}
	recording = 0;
	frame_number++;
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

/* the device's states */

static void set_target_viewport(void)
{
	viewport.X = viewport.Y = 0;
	viewport.Width = max(target->texture->width >> target->level, 1);
	viewport.Height = max(target->texture->height >> target->level, 1);
	viewport.MinZ = 0.0f;
	viewport.MaxZ = 1.0f;
	state_changed = 1;
}

static void set_default_states(void)
{
	static const DWORD states[][2] =
	{
		{D3DRS_ZENABLE, 1}, {D3DRS_FILLMODE, D3DFILL_SOLID}, {D3DRS_SHADEMODE, D3DSHADE_GOURAUD}, {D3DRS_ZWRITEENABLE, 1}, {D3DRS_LASTPIXEL, 1}, {D3DRS_SRCBLEND, D3DBLEND_ONE},
		{D3DRS_DESTBLEND, D3DBLEND_ZERO}, {D3DRS_CULLMODE, D3DCULL_CCW}, {D3DRS_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRS_ALPHAFUNC, D3DCMP_ALWAYS}, {D3DRS_FOGEND, 0x3f800000},
		{D3DRS_FOGDENSITY, 0x3f800000}, {D3DRS_STENCILFAIL, 1}, {D3DRS_STENCILZFAIL, 1}, {D3DRS_STENCILPASS, 1}, {D3DRS_STENCILFUNC, D3DCMP_ALWAYS}, {D3DRS_STENCILMASK, ~0u},
		{D3DRS_STENCILWRITEMASK, ~0u}, {D3DRS_TEXTUREFACTOR, ~0u}, {D3DRS_CLIPPING, 1}, {D3DRS_LIGHTING, 1}, {D3DRS_COLORVERTEX, 1}, {D3DRS_LOCALVIEWER, 1},
		{D3DRS_DIFFUSEMATERIALSOURCE, 1}, {D3DRS_SPECULARMATERIALSOURCE, 2}, {D3DRS_POINTSIZE, 0x3f800000}, {D3DRS_POINTSCALE_A, 0x3f800000}, {D3DRS_MULTISAMPLEMASK, ~0u},
		{D3DRS_COLORWRITEENABLE, 15}, {D3DRS_BLENDOP, D3DBLENDOP_ADD}
	};
	int i;

	memset(render_states, 0, sizeof(render_states));
	memset(stage_states, 0, sizeof(stage_states));
	memset(sampler_states, 0, sizeof(sampler_states));
	memset(textures, 0, sizeof(textures));
	memset(&state, 0, sizeof(state));

	for (i = 0; i < COUNT(states); i++)
		render_states[states[i][0]] = states[i][1];

	for (i = 0; i < STAGES; i++)
	{
		stage_states[i][D3DTSS_COLOROP] = i ? D3DTOP_DISABLE : D3DTOP_MODULATE;
		stage_states[i][D3DTSS_ALPHAOP] = i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
		stage_states[i][D3DTSS_COLORARG1] = stage_states[i][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
		stage_states[i][D3DTSS_COLORARG2] = stage_states[i][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
		stage_states[i][D3DTSS_COLORARG0] = stage_states[i][D3DTSS_ALPHAARG0] = stage_states[i][D3DTSS_RESULTARG] = D3DTA_CURRENT;
		stage_states[i][D3DTSS_TEXCOORDINDEX] = i;
		sampler_states[i][D3DSAMP_ADDRESSU] = sampler_states[i][D3DSAMP_ADDRESSV] = sampler_states[i][D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
		sampler_states[i][D3DSAMP_MAGFILTER] = sampler_states[i][D3DSAMP_MINFILTER] = D3DTEXF_POINT;
		sampler_states[i][D3DSAMP_MAXANISOTROPY] = 1;
		state.texture_matrix[i][0] = state.texture_matrix[i][5] = state.texture_matrix[i][10] = state.texture_matrix[i][15] = 1.0f;
	}

	for (i = 0; i < 16; i += 5)
		state.world[i] = state.view[i] = state.projection[i] = 1.0f;

	light_enabled = 0;
	stream = indices = NULL;
	layout = NULL;
	vertex_shader = pixel_shader = NULL;
	everything_changed = 1;
}

static void create_back_buffer(void)
{
	back_buffer = create_target(present.BackBufferWidth, present.BackBufferHeight, 1, D3DUSAGE_RENDERTARGET, present.BackBufferFormat);
	back_depth = present.EnableAutoDepthStencil ? create_target(present.BackBufferWidth, present.BackBufferHeight, 1, D3DUSAGE_DEPTHSTENCIL, present.AutoDepthStencilFormat) : NULL;
	if (!back_buffer)
		check(VK_ERROR_FORMAT_NOT_SUPPORTED, "back buffer", __LINE__);
	target = back_buffer;
	target->references++;
	depth = back_depth;
	if (depth)
		depth->references++;
	set_target_viewport();
}

/* Sends what has been recorded and waits, so that everything released is free again: the game makes all its queries anew after a reset. */
static void finish_everything(void)
{
	FRAME *frame = &frames[frame_number % FRAMES];
	VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};

	if (recording)
	{
		CHECK(vkEndCommandBuffer(frame->commands));
		CHECK(vkResetFences(device, 1, &frame->fence));
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &frame->commands;
		CHECK(vkQueueSubmit(queue, 1, &submit, frame->fence));
		recording = 0;
	}
	CHECK(vkDeviceWaitIdle(device));
	free_garbage(frame_number);
	frame_number++;
}

static HRESULT STDMETHODCALLTYPE device_reset(IDirect3DDevice9 *self, D3DPRESENT_PARAMETERS *parameters)
{
	EnterCriticalSection(&lock);
	end_rendering();
	release_surface(target);
	release_surface(depth);
	release_surface(back_buffer);
	release_surface(back_depth);
	release_surface(bright_buffer);
	bright_buffer = NULL;
	release_surface(occlusion_buffer);
	occlusion_buffer = NULL;
	finish_everything();
	present = *parameters;
	set_default_states();
	create_back_buffer();
	swapchain_old = 1;
	screen_changed = screen_changed && present.Windowed;		/* sets the new resolution, or takes the old one back */
	LeaveCriticalSection(&lock);
	update_full_screen();
	return D3D_OK;
}

static ULONG STDMETHODCALLTYPE device_release(IDirect3DDevice9 *self)
{
	EnterCriticalSection(&lock);
	vkDeviceWaitIdle(device);		/* the process ends after this: the driver frees the rest */
	LeaveCriticalSection(&lock);
	return 0;
}

static HRESULT STDMETHODCALLTYPE device_ok(IDirect3DDevice9 *self)
{
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE object_get_caps(IDirect3D9 *self, UINT adapter, D3DDEVTYPE type, D3DCAPS9 *caps)
{
	memset(caps, 0, sizeof(*caps));
	caps->DeviceType = D3DDEVTYPE_HAL;
	caps->Caps3 = D3DCAPS3_ALPHA_FULLSCREEN_FLIP_OR_DISCARD;
	caps->DevCaps = D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_TEXTUREVIDEOMEMORY | D3DDEVCAPS_HWRASTERIZATION;
	caps->PrimitiveMiscCaps = D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_COLORWRITEENABLE;
	caps->TextureFilterCaps = D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MINFANISOTROPIC;
	caps->TextureOpCaps = 0x3ffffff & ~(D3DTEXOPCAPS_BUMPENVMAP | D3DTEXOPCAPS_BUMPENVMAPLUMINANCE | D3DTEXOPCAPS_PREMODULATE);
	caps->TextureCaps = D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_CUBEMAP | D3DPTEXTURECAPS_MIPMAP | D3DPTEXTURECAPS_PROJECTED;
	caps->MaxTextureWidth = caps->MaxTextureHeight = min(gpu_properties.limits.maxImageDimension2D, 8192);
	caps->MaxAnisotropy = (DWORD)gpu_properties.limits.maxSamplerAnisotropy;
	caps->MaxTextureBlendStages = caps->MaxSimultaneousTextures = STAGES;
	caps->MaxActiveLights = 1;
	caps->MaxPointSize = 64.0f;
	caps->MaxPrimitiveCount = caps->MaxVertexIndex = 0xffff;
	caps->MaxStreams = 1;
	caps->MaxStreamStride = 255;
	caps->VertexShaderVersion = D3DVS_VERSION(2, 0);
	caps->MaxVertexShaderConst = 96;
	caps->PixelShaderVersion = D3DPS_VERSION(2, 0);
	caps->PixelShader1xMaxValue = 8.0f;
	caps->NumSimultaneousRTs = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_get_caps(IDirect3DDevice9 *self, D3DCAPS9 *caps)
{
	return object_get_caps(NULL, 0, D3DDEVTYPE_HAL, caps);
}

static HRESULT STDMETHODCALLTYPE device_get_back_buffer(IDirect3DDevice9 *self, UINT chain, UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface9 **surface)
{
	back_buffer->references++;
	*surface = (IDirect3DSurface9 *)back_buffer;
	return D3D_OK;
}

static void STDMETHODCALLTYPE device_set_gamma(IDirect3DDevice9 *self, UINT chain, DWORD flags, const D3DGAMMARAMP *ramp)
{
	/* ponytail: the game only has one ramp, which is in shaders/gamma.frag; Present applies it in full screen, as Direct3D does */
}

static HRESULT STDMETHODCALLTYPE device_create_texture(IDirect3DDevice9 *self, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool,
	IDirect3DTexture9 **texture, HANDLE *handle)
{
	EnterCriticalSection(&lock);
	*texture = (IDirect3DTexture9 *)create_texture(width, height, levels, 1, 1, usage, format);
	LeaveCriticalSection(&lock);
	return *texture ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT STDMETHODCALLTYPE device_create_cube(IDirect3DDevice9 *self, UINT size, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool,
	IDirect3DCubeTexture9 **texture, HANDLE *handle)
{
	EnterCriticalSection(&lock);
	*texture = (IDirect3DCubeTexture9 *)create_texture(size, size, levels, 6, 1, usage, format);
	LeaveCriticalSection(&lock);
	return *texture ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT STDMETHODCALLTYPE device_create_vertices(IDirect3DDevice9 *self, UINT size, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9 **buffer, HANDLE *handle)
{
	*buffer = (IDirect3DVertexBuffer9 *)new_buffer(size);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_create_indices(IDirect3DDevice9 *self, UINT size, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer9 **buffer, HANDLE *handle)
{
	if (format != D3DFMT_INDEX16)
		return D3DERR_NOTAVAILABLE;
	*buffer = (IDirect3DIndexBuffer9 *)new_buffer(size);
	return D3D_OK;
}

static HRESULT create_any_surface(UINT width, UINT height, unsigned int samples, DWORD usage, D3DFORMAT format, IDirect3DSurface9 **surface)
{
	const VkPhysicalDeviceLimits *limits = &gpu_properties.limits;

	samples = max(samples, 1);
	if (!(samples & limits->framebufferColorSampleCounts & limits->framebufferDepthSampleCounts & limits->framebufferStencilSampleCounts))
		return D3DERR_NOTAVAILABLE;
	EnterCriticalSection(&lock);
	*surface = (IDirect3DSurface9 *)create_target(width, height, samples, usage, format);
	LeaveCriticalSection(&lock);
	return *surface ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT STDMETHODCALLTYPE device_create_target(IDirect3DDevice9 *self, UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD quality,
	BOOL lockable, IDirect3DSurface9 **surface, HANDLE *handle)
{
	return create_any_surface(width, height, samples, D3DUSAGE_RENDERTARGET, format, surface);
}

static HRESULT STDMETHODCALLTYPE device_create_depth(IDirect3DDevice9 *self, UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD quality,
	BOOL discard, IDirect3DSurface9 **surface, HANDLE *handle)
{
	return create_any_surface(width, height, samples, D3DUSAGE_DEPTHSTENCIL, format, surface);
}

static HRESULT STDMETHODCALLTYPE device_create_plain(IDirect3DDevice9 *self, UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, IDirect3DSurface9 **surface, HANDLE *handle)
{
	return create_any_surface(width, height, 1, 0, format, surface);
}

static HRESULT STDMETHODCALLTYPE device_get_front_buffer(IDirect3DDevice9 *self, UINT chain, IDirect3DSurface9 *surface)
{
	return D3DERR_INVALIDCALL;		/* the game's own screenshots, which it never has a surface for */
}

/* only whole colour surfaces: the game's one use is to turn a multisampled picture into a texture */
static HRESULT STDMETHODCALLTYPE device_stretch(IDirect3DDevice9 *self, IDirect3DSurface9 *from, const RECT *from_area, IDirect3DSurface9 *to, const RECT *to_area,
	D3DTEXTUREFILTERTYPE filter)
{
	TEXTURE *source = ((SURFACE *)from)->texture;
	TEXTURE *destination = ((SURFACE *)to)->texture;
	VkImageResolve area = {0};

	if (from_area || to_area || source->samples == 1 || destination->samples > 1 || source->width != destination->width || source->height != destination->height
			|| source->format->vulkan != destination->format->vulkan)
		return D3DERR_INVALIDCALL;
	area.srcSubresource.aspectMask = area.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	area.srcSubresource.layerCount = area.dstSubresource.layerCount = 1;
	area.extent.width = source->width;
	area.extent.height = source->height;
	area.extent.depth = 1;
	EnterCriticalSection(&lock);
	end_rendering();
	prepare_texture(source);
	prepare_texture(destination);
	vkCmdResolveImage(commands(), source->image, VK_IMAGE_LAYOUT_GENERAL, destination->image, VK_IMAGE_LAYOUT_GENERAL, 1, &area);
	full_barrier(VK_NULL_HANDLE, 0, 0, 0);
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_target(IDirect3DDevice9 *self, DWORD index, IDirect3DSurface9 *surface)
{
	SURFACE *old = target;

	if (!surface)
		return D3DERR_INVALIDCALL;
	EnterCriticalSection(&lock);
	if ((SURFACE *)surface != old)
		end_rendering();
	target = (SURFACE *)surface;
	target->references++;
	release_surface(old);
	set_target_viewport();
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_get_target(IDirect3DDevice9 *self, DWORD index, IDirect3DSurface9 **surface)
{
	target->references++;
	*surface = (IDirect3DSurface9 *)target;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_depth(IDirect3DDevice9 *self, IDirect3DSurface9 *surface)
{
	SURFACE *old = depth;

	EnterCriticalSection(&lock);
	if ((SURFACE *)surface != old)
		end_rendering();
	depth = (SURFACE *)surface;
	if (depth)
		depth->references++;
	release_surface(old);
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_get_depth(IDirect3DDevice9 *self, IDirect3DSurface9 **surface)
{
	*surface = (IDirect3DSurface9 *)depth;
	if (!depth)
		return D3DERR_NOTFOUND;
	depth->references++;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_transform(IDirect3DDevice9 *self, D3DTRANSFORMSTATETYPE type, const D3DMATRIX *matrix)
{
	float *to = NULL;

	if (type == D3DTS_WORLD)
		to = state.world;
	else if (type == D3DTS_VIEW)
		to = state.view;
	else if (type == D3DTS_PROJECTION)
		to = state.projection;
	else if (type >= D3DTS_TEXTURE0 && type <= D3DTS_TEXTURE7)
		to = state.texture_matrix[type - D3DTS_TEXTURE0];
	if (to)
	{
		memcpy(to, matrix, sizeof(D3DMATRIX));
		state_changed = 1;
	}
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_viewport(IDirect3DDevice9 *self, const D3DVIEWPORT9 *new_viewport)
{
	DWORD width = max(target->texture->width >> target->level, 1);
	DWORD height = max(target->texture->height >> target->level, 1);

	if (new_viewport->X > width || new_viewport->Y > height || new_viewport->Width > width - new_viewport->X || new_viewport->Height > height - new_viewport->Y)
		return D3DERR_INVALIDCALL;
	viewport = *new_viewport;
	state_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_material(IDirect3DDevice9 *self, const D3DMATERIAL9 *material)
{
	memcpy(state.material_diffuse, &material->Diffuse, 16);
	memcpy(state.material_ambient, &material->Ambient, 16);
	memcpy(state.material_specular, &material->Specular, 16);
	memcpy(state.material_emissive, &material->Emissive, 16);
	state.values[0] = material->Power;
	state_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_light(IDirect3DDevice9 *self, DWORD index, const D3DLIGHT9 *light)
{
	if (index || light->Type != D3DLIGHT_DIRECTIONAL)
		return D3DERR_INVALIDCALL;		/* the game has one light, a directional one */
	memcpy(state.light_diffuse, &light->Diffuse, 16);
	memcpy(state.light_ambient, &light->Ambient, 16);
	memcpy(state.light_specular, &light->Specular, 16);
	memcpy(state.light_direction, &light->Direction, 12);
	state_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_light_enable(IDirect3DDevice9 *self, DWORD index, BOOL enable)
{
	if (!index)
		light_enabled = enable;
	state_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_render_state(IDirect3DDevice9 *self, D3DRENDERSTATETYPE type, DWORD value)
{
	if (type >= COUNT(render_states))
		return D3DERR_INVALIDCALL;
	if (render_states[type] != value)
	{
		render_states[type] = value;
		state_changed = 1;
	}
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_get_render_state(IDirect3DDevice9 *self, D3DRENDERSTATETYPE type, DWORD *value)
{
	if (type >= COUNT(render_states))
		return D3DERR_INVALIDCALL;
	*value = render_states[type];
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_texture(IDirect3DDevice9 *self, DWORD stage, IDirect3DBaseTexture9 *texture)
{
	if (stage < STAGES && textures[stage] != (TEXTURE *)texture)
	{
		/* not counted as a reference: release_texture takes it out */
		textures[stage] = (TEXTURE *)texture;
		textures_changed = state_changed = 1;
	}
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_stage_state(IDirect3DDevice9 *self, DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
	if (stage < STAGES && type < COUNT(stage_states[0]) && stage_states[stage][type] != value)
	{
		stage_states[stage][type] = value;
		state_changed = 1;
	}
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_get_stage_state(IDirect3DDevice9 *self, DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD *value)
{
	if (stage >= STAGES || type >= COUNT(stage_states[0]))
		return D3DERR_INVALIDCALL;
	*value = stage_states[stage][type];
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_sampler_state(IDirect3DDevice9 *self, DWORD stage, D3DSAMPLERSTATETYPE type, DWORD value)
{
	if (stage < STAGES && type < COUNT(sampler_states[0]) && sampler_states[stage][type] != value)
	{
		sampler_states[stage][type] = value;
		textures_changed = 1;
	}
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_validate(IDirect3DDevice9 *self, DWORD *passes)
{
	*passes = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_palette_entries(IDirect3DDevice9 *self, UINT palette, const PALETTEENTRY *entries)
{
	return D3D_OK;		/* no card has had palettes for years; CheckDeviceFormat says so */
}

static HRESULT STDMETHODCALLTYPE device_set_palette(IDirect3DDevice9 *self, UINT palette)
{
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_software(IDirect3DDevice9 *self, BOOL software)
{
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_declaration(IDirect3DDevice9 *self, IDirect3DVertexDeclaration9 *declaration)
{
	layout = declaration ? ((DECLARATION *)declaration)->layout : NULL;
	state_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_fvf(IDirect3DDevice9 *self, DWORD fvf)
{
	EnterCriticalSection(&lock);
	layout = fvf ? layout_of_fvf(fvf) : NULL;
	state_changed = 1;
	LeaveCriticalSection(&lock);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_create_vertex_shader(IDirect3DDevice9 *self, const DWORD *code, IDirect3DVertexShader9 **shader)
{
	return create_shader(code, 0, (void **)shader);
}

static HRESULT STDMETHODCALLTYPE device_create_pixel_shader(IDirect3DDevice9 *self, const DWORD *code, IDirect3DPixelShader9 **shader)
{
	return create_shader(code, 1, (void **)shader);
}

static HRESULT STDMETHODCALLTYPE device_set_vertex_shader(IDirect3DDevice9 *self, IDirect3DVertexShader9 *shader)
{
	vertex_shader = (SHADER *)shader;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_pixel_shader(IDirect3DDevice9 *self, IDirect3DPixelShader9 *shader)
{
	pixel_shader = (SHADER *)shader;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_vertex_constants(IDirect3DDevice9 *self, UINT first, const float *constants, UINT count)
{
	if (first + count > COUNT(vertex_constants))
		return D3DERR_INVALIDCALL;
	memcpy(vertex_constants[first], constants, count * 16);
	vertex_constants_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_get_vertex_constants(IDirect3DDevice9 *self, UINT first, float *constants, UINT count)
{
	if (first + count > COUNT(vertex_constants))
		return D3DERR_INVALIDCALL;
	memcpy(constants, vertex_constants[first], count * 16);
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_pixel_constants(IDirect3DDevice9 *self, UINT first, const float *constants, UINT count)
{
	if (first + count > COUNT(pixel_constants))
		return D3DERR_INVALIDCALL;
	memcpy(pixel_constants[first], constants, count * 16);
	pixel_constants_changed = 1;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_stream(IDirect3DDevice9 *self, UINT number, IDirect3DVertexBuffer9 *buffer, UINT offset, UINT stride)
{
	if (number)
		return buffer ? D3DERR_INVALIDCALL : D3D_OK;		/* the game only has one stream */
	stream = (BUFFER *)buffer;
	stream_offset = offset;
	stream_stride = stride;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_set_indices(IDirect3DDevice9 *self, IDirect3DIndexBuffer9 *buffer)
{
	indices = (BUFFER *)buffer;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE device_create_query(IDirect3DDevice9 *self, D3DQUERYTYPE type, IDirect3DQuery9 **result)
{
	QUERY *query;
	int i;

	if (type != D3DQUERYTYPE_OCCLUSION)
		return D3DERR_NOTAVAILABLE;
	EnterCriticalSection(&lock);

	for (i = 0; i < NUMBER_OF_QUERIES && query_used[i]; i++)
		;

	if (i < NUMBER_OF_QUERIES)
	{
		query_used[i] = 1;
		query = calloc(1, sizeof(QUERY));
		query->vtbl = &query_vtbl;
		query->index = i;
		*result = (IDirect3DQuery9 *)query;
	}
	LeaveCriticalSection(&lock);
	return i < NUMBER_OF_QUERIES ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static const IDirect3DDevice9Vtbl device_vtbl =
{
	.Release = device_release, .TestCooperativeLevel = device_ok, .GetDeviceCaps = device_get_caps, .Reset = device_reset, .Present = device_present,
	.GetBackBuffer = device_get_back_buffer, .SetGammaRamp = device_set_gamma, .CreateTexture = device_create_texture, .CreateCubeTexture = device_create_cube,
	.CreateVertexBuffer = device_create_vertices, .CreateIndexBuffer = device_create_indices, .CreateRenderTarget = device_create_target,
	.CreateDepthStencilSurface = device_create_depth, .GetFrontBufferData = device_get_front_buffer, .StretchRect = device_stretch, .CreateOffscreenPlainSurface = device_create_plain,
	.SetRenderTarget = device_set_target, .GetRenderTarget = device_get_target, .SetDepthStencilSurface = device_set_depth, .GetDepthStencilSurface = device_get_depth,
	.BeginScene = device_ok, .EndScene = device_ok, .Clear = device_clear, .SetTransform = device_set_transform, .SetViewport = device_set_viewport,
	.SetMaterial = device_set_material, .SetLight = device_set_light, .LightEnable = device_light_enable, .SetRenderState = device_set_render_state,
	.GetRenderState = device_get_render_state, .SetTexture = device_set_texture, .GetTextureStageState = device_get_stage_state,
	.SetTextureStageState = device_set_stage_state, .SetSamplerState = device_set_sampler_state, .ValidateDevice = device_validate,
	.SetPaletteEntries = device_set_palette_entries, .SetCurrentTexturePalette = device_set_palette, .SetSoftwareVertexProcessing = device_set_software,
	.DrawPrimitive = device_draw, .DrawIndexedPrimitive = device_draw_indexed, .DrawPrimitiveUP = device_draw_up, .CreateVertexDeclaration = device_create_declaration,
	.SetVertexDeclaration = device_set_declaration, .SetFVF = device_set_fvf, .CreateVertexShader = device_create_vertex_shader, .SetVertexShader = device_set_vertex_shader,
	.SetVertexShaderConstantF = device_set_vertex_constants, .GetVertexShaderConstantF = device_get_vertex_constants, .SetStreamSource = device_set_stream,
	.SetIndices = device_set_indices, .CreatePixelShader = device_create_pixel_shader, .SetPixelShader = device_set_pixel_shader,
	.SetPixelShaderConstantF = device_set_pixel_constants, .CreateQuery = device_create_query
};

/* starting up */

static void create_device(void)
{
	static const char *extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
	float priority = 1.0f;
	VkDeviceQueueCreateInfo queue_info = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	VkPhysicalDeviceVulkan13Features features13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
	VkPhysicalDeviceVulkan12Features features12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
	VkPhysicalDeviceFeatures2 features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
	VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	VkDescriptorSetLayoutBinding bindings[5] = {0};
	VkDescriptorSetLayoutCreateInfo set_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
	VkPipelineLayoutCreateInfo layout_info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
	VkQueryPoolCreateInfo query_info = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
	VkQueueFamilyProperties families[16];
	VkFormatProperties depth_properties;
	uint32_t count = COUNT(families), family;
	int i;

	vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families);

	for (family = 0; family < count; family++)
	{
		VkBool32 can_present = VK_FALSE;

		vkGetPhysicalDeviceSurfaceSupportKHR(gpu, family, window_surface, &can_present);
		if (can_present && (families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
			break;
	}

	if (family == count)
		check(VK_ERROR_FEATURE_NOT_PRESENT, "no queue can draw to the window", __LINE__);
	queue_info.queueFamilyIndex = family;
	queue_info.queueCount = 1;
	queue_info.pQueuePriorities = &priority;
	features13.dynamicRendering = features13.synchronization2 = features13.shaderDemoteToHelperInvocation = VK_TRUE;
	features12.samplerMirrorClampToEdge = VK_TRUE;
	features12.pNext = &features13;
	features.pNext = &features12;
	features.features.samplerAnisotropy = features.features.depthClamp = features.features.occlusionQueryPrecise = features.features.textureCompressionBC = VK_TRUE;
	features.features.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
	info.pNext = &features;
	info.queueCreateInfoCount = 1;
	info.pQueueCreateInfos = &queue_info;
	info.enabledExtensionCount = COUNT(extensions);
	info.ppEnabledExtensionNames = extensions;
	if (vkCreateDevice(gpu, &info, NULL, &device) < 0)
	{
		give_addresses_back();
		CHECK(vkCreateDevice(gpu, &info, NULL, &device));
	}
	vkGetDeviceQueue(device, family, 0, &queue);
	push_descriptors = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(device, "vkCmdPushDescriptorSetKHR");
	vkGetPhysicalDeviceFormatProperties(gpu, VK_FORMAT_D24_UNORM_S8_UINT, &depth_properties);
	depth_stencil_format = depth_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT;

	for (i = 0; i < 5; i++)
	{
		bindings[i].binding = i;
		bindings[i].descriptorType = i < 3 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		bindings[i].descriptorCount = i < 3 ? 1 : STAGES;
		bindings[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	}

	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 5;
	set_info.pBindings = bindings;
	CHECK(vkCreateDescriptorSetLayout(device, &set_info, NULL, &set_layout));
	layout_info.setLayoutCount = 1;
	layout_info.pSetLayouts = &set_layout;
	CHECK(vkCreatePipelineLayout(device, &layout_info, NULL, &pipeline_layout));
	query_info.queryType = VK_QUERY_TYPE_OCCLUSION;
	query_info.queryCount = NUMBER_OF_QUERIES;
	CHECK(vkCreateQueryPool(device, &query_info, NULL, &queries));

	for (i = 0; i < FRAMES; i++)
	{
		VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
		VkCommandBufferAllocateInfo buffer = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
		VkFenceCreateInfo fence = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, VK_FENCE_CREATE_SIGNALED_BIT};
		VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};

		pool.queueFamilyIndex = family;
		CHECK(vkCreateCommandPool(device, &pool, NULL, &frames[i].pool));
		buffer.commandPool = frames[i].pool;
		buffer.commandBufferCount = 1;
		CHECK(vkAllocateCommandBuffers(device, &buffer, &frames[i].commands));
		CHECK(vkCreateFence(device, &fence, NULL, &frames[i].fence));
		CHECK(vkCreateSemaphore(device, &semaphore, NULL, &frames[i].acquired));
	}

	fixed_vertex = create_module(0, 0);
	fixed_pixel = create_module(0, 1);
	gamma_vertex = create_module(1, 0);
	gamma_pixel = create_module(1, 1);

	for (i = 0; i < 2; i++)
	{
		occlusion_pixel[i] = create_module(2 + i, 1);
		apply_pixel[i] = create_module(4 + i, 1);
		detail_pixel[i] = create_module(6 + i, 1);
	}
}

static void create_defaults(void)
{
	static const float values[2][4] = {{0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};
	D3DLOCKED_RECT locked;
	int i, face;

	defaults = new_buffer(sizeof(values));
	memcpy(defaults->memory, values, sizeof(values));

	for (i = 0; i < 2; i++)
	{
		no_texture[i] = create_texture(1, 1, 1, i ? 6 : 1, 1, 0, D3DFMT_A8R8G8B8);

		for (face = 0; face < (i ? 6 : 1); face++)
		{
			lock_level(no_texture[i], face, 0, &locked, NULL);
			*(DWORD *)locked.pBits = 0xff000000;
			unlock_level(no_texture[i], face, 0);
		}

		prepare_texture(no_texture[i]);
	}
}

static HRESULT STDMETHODCALLTYPE object_create_device(IDirect3D9 *self, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *parameters, IDirect3DDevice9 **result)
{
#ifndef __linux__
	VkWin32SurfaceCreateInfoKHR surface = {VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
#endif

	present = *parameters;
	window = parameters->hDeviceWindow ? parameters->hDeviceWindow : focus;
	take_addresses(LEFT_FOR_GAME);
#ifdef __linux__
	if (!SDL_Vulkan_CreateSurface(window, instance, NULL, &window_surface))
		check(VK_ERROR_INITIALIZATION_FAILED, SDL_GetError(), __LINE__);
#else
	surface.hinstance = GetModuleHandleA(NULL);
	surface.hwnd = window;
	CHECK(vkCreateWin32SurfaceKHR(instance, &surface, NULL, &window_surface));
#endif
	create_device();
	set_default_states();
	create_back_buffer();
	create_defaults();
	give_addresses_back();
	*result = (IDirect3DDevice9 *)&the_device;
	return D3D_OK;
}

static ULONG STDMETHODCALLTYPE object_release(IDirect3D9 *self)
{
	return 0;
}

static UINT STDMETHODCALLTYPE object_get_adapter_count(IDirect3D9 *self)
{
	return 1;
}

static HRESULT STDMETHODCALLTYPE object_get_identifier(IDirect3D9 *self, UINT adapter, DWORD flags, D3DADAPTER_IDENTIFIER9 *identifier)
{
	memset(identifier, 0, sizeof(*identifier));
	snprintf(identifier->Driver, sizeof(identifier->Driver), "%s", "vulkan-1.dll");
	snprintf(identifier->Description, sizeof(identifier->Description), "%s", gpu_properties.deviceName);
	identifier->VendorId = gpu_properties.vendorID;
	identifier->DeviceId = gpu_properties.deviceID;
	return D3D_OK;
}

static D3DDISPLAYMODE screen_modes[512];
static UINT number_of_modes;

static UINT STDMETHODCALLTYPE object_get_mode_count(IDirect3D9 *self, UINT adapter, D3DFORMAT format)
{
	DEVMODEA found = {0};
	UINT i, j;

	if (format != D3DFMT_X8R8G8B8)
		return 0;
	if (number_of_modes)
		return number_of_modes;		/* Windows is slow to list them */
	found.dmSize = sizeof(found);

	for (i = 0; number_of_modes < COUNT(screen_modes) && EnumDisplaySettingsA(NULL, i, &found); i++)
	{
		D3DDISPLAYMODE *mode = &screen_modes[number_of_modes];

		if (found.dmBitsPerPel != 32)
			continue;
		mode->Width = found.dmPelsWidth;
		mode->Height = found.dmPelsHeight;
		mode->RefreshRate = found.dmDisplayFrequency;
		mode->Format = D3DFMT_X8R8G8B8;

		for (j = 0; memcmp(&screen_modes[j], mode, sizeof(*mode)); j++)
			;

		if (j == number_of_modes)		/* Windows lists a mode once for every way to stretch it */
			number_of_modes++;
	}

	return number_of_modes;
}

static HRESULT STDMETHODCALLTYPE object_enum_modes(IDirect3D9 *self, UINT adapter, D3DFORMAT format, UINT number, D3DDISPLAYMODE *mode)
{
	if (number >= object_get_mode_count(self, adapter, format))
		return D3DERR_INVALIDCALL;
	*mode = screen_modes[number];
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE object_get_mode(IDirect3D9 *self, UINT adapter, D3DDISPLAYMODE *mode)
{
	DEVMODEA found = {0};

	found.dmSize = sizeof(found);
	EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &found);
	mode->Width = found.dmPelsWidth;
	mode->Height = found.dmPelsHeight;
	mode->RefreshRate = found.dmDisplayFrequency;
	mode->Format = D3DFMT_X8R8G8B8;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE object_check_type(IDirect3D9 *self, UINT adapter, D3DDEVTYPE type, D3DFORMAT screen, D3DFORMAT buffer, BOOL windowed)
{
	return screen == D3DFMT_X8R8G8B8 && (buffer == D3DFMT_X8R8G8B8 || buffer == D3DFMT_A8R8G8B8) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT STDMETHODCALLTYPE object_check_format(IDirect3D9 *self, UINT adapter, D3DDEVTYPE type, D3DFORMAT screen, DWORD usage, D3DRESOURCETYPE resource, D3DFORMAT format)
{
	const FORMAT *found = find_format(format);

	if (!found || ((usage & D3DUSAGE_RENDERTARGET) && format != D3DFMT_A8R8G8B8 && format != D3DFMT_X8R8G8B8 && format != D3DFMT_R5G6B5))
		return D3DERR_NOTAVAILABLE;
	return D3D_OK;
}

static HRESULT STDMETHODCALLTYPE object_check_depth(IDirect3D9 *self, UINT adapter, D3DDEVTYPE type, D3DFORMAT screen, D3DFORMAT colour, D3DFORMAT z)
{
	return z == D3DFMT_D16 || z == D3DFMT_D24S8 ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static const IDirect3D9Vtbl object_vtbl =
{
	.Release = object_release, .GetAdapterCount = object_get_adapter_count, .GetAdapterIdentifier = object_get_identifier, .GetAdapterModeCount = object_get_mode_count,
	.EnumAdapterModes = object_enum_modes, .GetAdapterDisplayMode = object_get_mode, .CheckDeviceType = object_check_type, .CheckDeviceFormat = object_check_format,
	.CheckDepthStencilMatch = object_check_depth, .GetDeviceCaps = object_get_caps, .CreateDevice = object_create_device
};

static IDirect3D9 *WINAPI create_object(UINT version)
{
	static const char *layer = "VK_LAYER_KHRONOS_validation";
#ifdef __linux__
	Uint32 needed;
	const char *extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, SDL_Vulkan_GetInstanceExtensions(&needed)[1], VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
#else
	const char *extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME, VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
#endif
	int debug = strstr(GetCommandLineA(), "vkdebug") != NULL;
	VkApplicationInfo application = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
	VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	VkPhysicalDevice found[8];
	uint32_t i, count = COUNT(found);

	if (instance)
		return (IDirect3D9 *)&the_object;
	InitializeCriticalSection(&lock);
	DeleteFileA("vulkan.log");
	application.pApplicationName = "FR3";
	application.apiVersion = VK_API_VERSION_1_3;
	info.pApplicationInfo = &application;
	info.enabledExtensionCount = debug ? 3 : 2;
	info.ppEnabledExtensionNames = extensions;
	info.enabledLayerCount = debug;
	info.ppEnabledLayerNames = &layer;
	take_addresses(LEFT_FOR_GAME);
	if (vkCreateInstance(&info, NULL, &instance) < 0)
	{
		give_addresses_back();
		CHECK(vkCreateInstance(&info, NULL, &instance));
	}
	if (debug)
	{
		VkDebugUtilsMessengerCreateInfoEXT messenger = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
		PFN_vkCreateDebugUtilsMessengerEXT create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT");
		VkDebugUtilsMessengerEXT made;

		messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
		messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
		messenger.pfnUserCallback = debug_message;
		create(instance, &messenger, NULL, &made);
		write_log("validation is on");
	}
	if (vkEnumeratePhysicalDevices(instance, &count, found) < 0 || !count)
	{
		give_addresses_back();
		count = COUNT(found);
		CHECK(vkEnumeratePhysicalDevices(instance, &count, found));
	}

	for (i = 0; i < count; i++)
	{
		vkGetPhysicalDeviceProperties(found[i], &gpu_properties);
		if (gpu_properties.apiVersion < VK_API_VERSION_1_3)
			continue;
		if (!gpu || gpu_properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
			gpu = found[i];
		if (gpu_properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
			break;
	}

	if (!gpu)
		check(VK_ERROR_INCOMPATIBLE_DRIVER, "no graphics card with Vulkan 1.3", __LINE__);
	vkGetPhysicalDeviceProperties(gpu, &gpu_properties);
	vkGetPhysicalDeviceMemoryProperties(gpu, &gpu_memory);
	give_addresses_back();
	return (IDirect3D9 *)&the_object;
}

#ifdef __linux__
HMODULE x64_load_renderer(void)
{
	return &the_object;
}

FARPROC x64_direct3d_create(HMODULE library)
{
	return (FARPROC)create_object;
}
#else
/* winmain.c calls these in place of LoadLibrary("d3d9.dll") and GetProcAddress(..., "Direct3DCreate9") */
HMODULE x64_load_renderer(void)
{
	return strstr(GetCommandLineA(), "d3d9") ? LoadLibraryA("d3d9.dll") : LoadLibraryA("vulkan-1.dll");
}

FARPROC x64_direct3d_create(HMODULE library)
{
	return strstr(GetCommandLineA(), "d3d9") ? GetProcAddress(library, "Direct3DCreate9") : (FARPROC)create_object;
}
#endif
