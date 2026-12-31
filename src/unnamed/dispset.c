/* The display settings of Display Options and the graphics effects, kept in display.cfg next to the exe. Without that file the resolution
   and the effects are the configuration program's, or the desktop's resolution and all effects if that was never run. */

#include <stdio.h>
#include <string.h>
#include <appset.h>
#include <dirdraw.h>
#include <screen.h>
#include <ui_sys.h>
#include <d3dstate.h>
#include <gameloop.h>
#include <dispset.h>

#define DISPLAY_SETTINGS_FILENAME "display.cfg"
#define OLD_DISPLAY_SETTINGS_FILENAME "display.txt"
#define DEFAULT_MAXIMUM_FRAME_RATE 120		/* the original's */
#define DEFAULT_ANTIALIASING ANTIALIASING_4X
#define DEFAULT_TEXTURE_FILTERING 16

extern int application_colour_depth;

static char *window_status_names[] = {"", "window", "fullscreen", "borderless"};
static char *antialiasing_names[NUMBER_OF_ANTIALIASING_SETTINGS] = {"off", "2x", "4x", "8x", "ssaa"};

#define NUMBER_OF_GRAPHICS_OPTIONS 8
static char *graphics_option_names[NUMBER_OF_GRAPHICS_OPTIONS] = {"shadows", "reflections", "depth_of_field", "heat_haze", "bloom", "road_detail", "leaf_detail", "ambient_occlusion"};	/* bit 0 first */

static void write_display_settings(void);

/* After read_registry_settings. */
void initialise_display_settings(void)
{
	char name[24];
	int width;
	int height;
	int maximum_frame_rate;
	char antialiasing[16];
	int texture_filtering;
	int options_read = 0;
	FILE *file = fopen(DISPLAY_SETTINGS_FILENAME, "r");

	if (!file && !rename(OLD_DISPLAY_SETTINGS_FILENAME, DISPLAY_SETTINGS_FILENAME))
		file = fopen(DISPLAY_SETTINGS_FILENAME, "r");

	application_settings.window_status = DISPLAY_FULLSCREEN;
	application_settings.maximum_frame_rate = DEFAULT_MAXIMUM_FRAME_RATE;
	application_settings.antialiasing = DEFAULT_ANTIALIASING;
	application_settings.texture_filtering = DEFAULT_TEXTURE_FILTERING;
	if (file)
	{
		if (fscanf(file, "%d x %d %15s %d", &width, &height, name, &maximum_frame_rate) == 4 && width >= 640 && width <= 16384
			&& height >= 480 && height <= 16384 && maximum_frame_rate >= 30)
		{
			int i;

			application_settings.width = width;
			application_settings.height = height;
			application_settings.maximum_frame_rate = maximum_frame_rate;

			for (i = DISPLAY_WINDOWED; i <= DISPLAY_BORDERLESS; i++)
			{
				if (!stricmp(name, window_status_names[i]))
					application_settings.window_status = i;
			}
		}
		if (fscanf(file, " fps antialiasing %15s filtering %dx", antialiasing, &texture_filtering) == 2)
		{
			int i;

			for (i = 0; i < NUMBER_OF_ANTIALIASING_SETTINGS; i++)
			{
				if (!stricmp(antialiasing, antialiasing_names[i]))
					application_settings.antialiasing = i;
			}

			if (texture_filtering >= 1 && texture_filtering <= 16)
				application_settings.texture_filtering = texture_filtering;
		}

		{
			char line[80];
			char value[16];
			int i;

			while (fgets(line, sizeof(line), file))
			{
				if (sscanf(line, "%23s %15s", name, value) != 2)
					continue;

				for (i = 0; i < NUMBER_OF_GRAPHICS_OPTIONS; i++)
				{
					if (stricmp(name, graphics_option_names[i]) || (stricmp(value, "on") && stricmp(value, "off")))
						continue;
					if (!stricmp(value, "on"))
						graphics_options |= 1 << i;
					else
						graphics_options &= ~(1 << i);
					options_read |= 1 << i;
				}
			}
		}

		fclose(file);
	}
	if (!application_settings.width || !application_settings.height)
		get_desktop_size(&application_settings.width, &application_settings.height);
	if (options_read != GRAPHICS_OPTION_ALL)
		write_display_settings();		/* so that there is a file to edit */
}

/* Without the file (a folder that can't be written to) the settings only last until the game is closed. */
static void write_display_settings(void)
{
	int i;
	FILE *file = fopen(DISPLAY_SETTINGS_FILENAME, "w");

	if (!file)
		return;
	fprintf(file, "%d x %d %s %d fps\nantialiasing %s\nfiltering %dx\n", application_settings.width, application_settings.height,
		window_status_names[application_settings.window_status], application_settings.maximum_frame_rate,
		antialiasing_names[application_settings.antialiasing], application_settings.texture_filtering);

	for (i = 0; i < NUMBER_OF_GRAPHICS_OPTIONS; i++)
		fprintf(file, "%s %s\n", graphics_option_names[i], graphics_options & 1 << i ? "on" : "off");

	fclose(file);
}

/* Not during a race: the HUD keeps the size of the screen. */
/* The effects (GRAPHICS_OPTION_...) apply from the next start, road detail and leaves at once. */
void change_display_settings(int width, int height, int window_status, int maximum_frame_rate, 
	int antialiasing, int texture_filtering, int effects)
{
	int new_mode = width != application_settings.width 
		|| height != application_settings.height
		|| window_status != application_settings.window_status 
		|| antialiasing != application_settings.antialiasing;

	if (!new_mode && maximum_frame_rate == application_settings.maximum_frame_rate
		&& texture_filtering == application_settings.texture_filtering && effects == graphics_options)
		return;
	graphics_options = effects;
	application_settings.maximum_frame_rate = maximum_frame_rate;
	application_settings.antialiasing = antialiasing;
	application_settings.texture_filtering = texture_filtering;
	update_texture_anisotropy();
	if (new_mode && change_display_resolution(width, height, application_colour_depth, window_status))
	{
		application_settings.width = width;
		application_settings.height = height;
		application_settings.window_status = window_status;
		ui_set_master_viewport(0.0f, 0.0f, (float)get_screen_width(main_screen), (float)get_screen_height(main_screen));
		update_all_ui_object_positions();
	}
	write_display_settings();
	reset_gameloop();
}
