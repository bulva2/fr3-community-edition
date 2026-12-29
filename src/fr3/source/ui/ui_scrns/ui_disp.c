/* \fr3\source\ui\ui_scrns\ui_disp.c: the display options screen (UI\DISP.UI): speedometer, track map, mirror, resolution, window, frame
   rate, antialiasing, texture filtering and the effects, switched with the arrows. UI\DISP.UI has only rows for the first two, so the others are made here, from the track map's; the two
   console rows after it stay hidden. Names are FR2's; its static functions carry a display_options_ prefix here (match.py keys names
   across files). */

#include <debug.h>
#include <safestr.h>
#include <rgb.h>
#include <snd_init.h>
#include <ui_object.h>
#include <ui_sys.h>
#include <translat.h>
#include <ui_inter.h>
#include <ui_scrns.h>
#include <ui_init.h>
#include <ui_funcs.h>
#include <gd_funcs.h>
#include <gf_funcs.h>
#include <gameflow.h>
#include <langbase.h>
#include <language.h>
#include <appset.h>
#include <dirdraw.h>
#include <dispset.h>

#define DISPLAY_OPTION_SPEEDO 1
#define DISPLAY_OPTION_TRACK_MAP 2
#define DISPLAY_OPTION_SCREEN 3
#define DISPLAY_OPTION_POSITION_SCREEN 4
#define DISPLAY_OPTION_MIRROR 5		/* the first row made here */
#define DISPLAY_OPTION_RESOLUTION 6
#define DISPLAY_OPTION_WINDOW 7
#define DISPLAY_OPTION_FRAME_RATE 8
#define DISPLAY_OPTION_ANTIALIASING 9
#define DISPLAY_OPTION_FILTERING 10
#define DISPLAY_OPTION_SHADOWS 11		/* the effects, in the order of the bits GRAPHICS_OPTION_... */
#define DISPLAY_OPTION_REFLECTIONS 12
#define DISPLAY_OPTION_DEPTH_OF_FIELD 13
#define DISPLAY_OPTION_HEAT_HAZE 14
#define DISPLAY_OPTION_BLOOM 15
#define DISPLAY_OPTION_ROAD_DETAIL 16
#define DISPLAY_OPTION_LEAVES 17
#ifdef _WIN64
#define NUM_DISPLAY_OPTIONS 18
#else
#define NUM_DISPLAY_OPTIONS 16		/* the 32-bit version can't draw the last two */
#endif
#define NUMBER_OF_EFFECTS (NUM_DISPLAY_OPTIONS - DISPLAY_OPTION_SHADOWS)
#define FIRST_ROW_Y 0.141667f
#define ROWS_HEIGHT (12 * NEW_ROW_SPACING)		/* outside a race, first to last: the more rows, the closer they are */
#define NEW_ROW_Y 0.254167f
#define NEW_ROW_SPACING 0.05625f
#define NUMBER_OF_FRAME_RATE_LIMITS 6
#define NUMBER_OF_FILTERING_SETTINGS 5		/* off, 2x, 4x, 8x, 16x */
#define ADDED_ROWS_HEIGHT (8 * NEW_ROW_SPACING - ROWS_RAISED)		/* that the back button had no room for */
#define ROWS_Y 0.075f
#define ROWS_RAISED 0.05f		/* outside a race, so that the back button stays on the screen */

void display_options_screen_notify_function(UI_OBJECT *obj, int arg);
void display_options_button_highlighted_function(UI_OBJECT *obj, int arg);
void display_options_screen_update(void);
void display_options_select_function(UI_OBJECT *obj, int arg);
void display_options_save_data_and_exit(UI_OBJECT *obj, int arg);
void display_options_set_background(void);

wchar_t *display_option_names[NUM_DISPLAY_OPTIONS] = {L"Invalid", L"SPEEDO", L"TRACKMAP", L"SCREEN", L"POSSCREEN", L"MIRROR", L"RESOLUTION",
	L"WINDOW", L"FRAMERATE", L"ANTIALIAS", L"FILTERING", L"SHADOWS", L"REFLECTIONS", L"DEPTHOFFIELD", L"HEATHAZE", L"BLOOM",
#ifdef _WIN64
	L"ROADDETAIL", L"LEAVES"
#endif
	};
UI_OBJECT *display_options_right_arrow = 0;
UI_OBJECT *display_options_left_arrow = 0;
UI_OBJECT *display_options_menu_bar = 0;
UI_OBJECT *display_options_menu_bar_icons = 0;
UI_OBJECT *display_options_screen = 0;
int display_options_current_button = -1;
int display_options_data_value[NUM_DISPLAY_OPTIONS];
UI_OBJECT *display_options_button_value[NUM_DISPLAY_OPTIONS];
UI_OBJECT *display_options_button[NUM_DISPLAY_OPTIONS];
static int display_options_width;
static int display_options_height;
static int frame_rate_limits[NUMBER_OF_FRAME_RATE_LIMITS] = {60, 120, 144, 165, 180, 240};

static void create_display_option_object(wchar_t *source_id, int button_index, wchar_t *suffix)
{
	UI_OBJECT *source = get_ui_object(display_options_screen, source_id);
	UI_OBJECT *obj = copy_ui_object(source);
	int row = button_index - DISPLAY_OPTION_MIRROR;
	wchar_t id[32];

	safe_swprintf(id, 32, L"%s%s", display_option_names[button_index], suffix);
	fn_set_ui_object_parent[obj->type](obj, fn_get_ui_object_parent[source->type](source));
	fn_set_ui_object_id[obj->type](obj, id);
	fn_set_ui_object_text_enum[obj->type](obj, 0);
	fn_set_ui_object_virtual_y[obj->type](obj, NEW_ROW_Y + row * NEW_ROW_SPACING);
	fn_set_ui_object_position_offset_time[obj->type](obj, 0.4f + row * 0.1f);
}

static void connect_display_options(int above, int below)
{
	fn_set_ui_object_down_connection[display_options_button[above]->type](display_options_button[above], display_options_button[below]);
	fn_set_ui_object_up_connection[display_options_button[below]->type](display_options_button[below], display_options_button[above]);
}

// FUNCTION: 0x4b1a20
void initialise_ui_display_options_screens(void)
{
	int button_index;
	wchar_t buffer[32];

	display_options_screen = get_screen_ui_object(L"UI\\DISP.UI");
	fn_set_ui_object_notify_on[display_options_screen->type](display_options_screen, 3);
	fn_set_ui_object_function[display_options_screen->type](display_options_screen, display_options_screen_notify_function);
	display_options_left_arrow = get_ui_object(display_options_screen, L"LEFTARROW");
	display_options_right_arrow = get_ui_object(display_options_screen, L"RIGHTARROW");
	display_options_menu_bar = get_ui_object(display_options_screen, L"MENUBAR");
	display_options_menu_bar_icons = get_ui_object(display_options_screen, L"MENUBAR_ICONS");

	for (button_index = DISPLAY_OPTION_MIRROR; button_index < NUM_DISPLAY_OPTIONS; button_index++)
	{
		create_display_option_object(L"TRACKMAP", button_index, L"");
		create_display_option_object(L"TRACKMAPNUMBER", button_index, L"NUMBER");
	}

	for (button_index = 1; button_index < NUM_DISPLAY_OPTIONS; button_index++)
	{
		display_options_data_value[button_index] = 1;
		display_options_button[button_index] = get_ui_object(display_options_screen, display_option_names[button_index]);
		if (button_index == DISPLAY_OPTION_POSITION_SCREEN)
			display_options_button_value[button_index] = 0;
		else
		{
			safe_swprintf(buffer, 32, L"%s%s", display_option_names[button_index], L"NUMBER");
			display_options_button_value[button_index] = get_ui_object(display_options_screen, buffer);
		}
		fn_set_ui_object_item_number[display_options_button[button_index]->type](display_options_button[button_index],
			button_index);
		fn_set_ui_object_function[display_options_button[button_index]->type](display_options_button[button_index],
			display_options_select_function);
		fn_set_ui_object_highlighted_function[display_options_button[button_index]->type](
			display_options_button[button_index], display_options_button_highlighted_function);
		if (button_index == DISPLAY_OPTION_POSITION_SCREEN)
			fn_set_ui_object_drawable[display_options_button[button_index]->type](display_options_button[button_index], 0);
		else if (button_index == DISPLAY_OPTION_SCREEN)
		{
			fn_set_ui_object_drawable[display_options_button[button_index]->type](display_options_button[button_index], 0);
			fn_set_ui_object_drawable[display_options_button_value[button_index]->type](
				display_options_button_value[button_index], 0);
		}
	}

	connect_display_options(DISPLAY_OPTION_TRACK_MAP, DISPLAY_OPTION_MIRROR);
	connect_display_options(DISPLAY_OPTION_MIRROR, DISPLAY_OPTION_RESOLUTION);
	connect_display_options(DISPLAY_OPTION_RESOLUTION, DISPLAY_OPTION_WINDOW);
	connect_display_options(DISPLAY_OPTION_WINDOW, DISPLAY_OPTION_FRAME_RATE);
	connect_display_options(DISPLAY_OPTION_FRAME_RATE, DISPLAY_OPTION_ANTIALIASING);
	connect_display_options(DISPLAY_OPTION_ANTIALIASING, DISPLAY_OPTION_FILTERING);

	for (button_index = DISPLAY_OPTION_SHADOWS; button_index < NUM_DISPLAY_OPTIONS; button_index++)
		connect_display_options(button_index - 1, button_index);

	connect_display_options(NUM_DISPLAY_OPTIONS - 1, DISPLAY_OPTION_SPEEDO);
}

// FUNCTION: 0x4b1bd0
void display_options_screen_notify_function(UI_OBJECT *obj, int arg)
{
	if (fn_get_ui_object_drawable[obj->type](obj))
	{
		int i;
		UI_OBJECT *moving_window = get_ui_object(display_options_screen, L"MOVINGWINDOW");

		fn_set_ui_object_virtual_y[moving_window->type](moving_window, get_player_race_running() ? ROWS_Y : ROWS_Y - ROWS_RAISED);

		for (i = 1; i < NUM_DISPLAY_OPTIONS; i++)
		{
			int row = i < DISPLAY_OPTION_SCREEN ? i - 1 : i - 3;		/* without the two console rows */
			float y = FIRST_ROW_Y + row * (get_player_race_running() ? NEW_ROW_SPACING : ROWS_HEIGHT / (NUM_DISPLAY_OPTIONS - 4));

			if (i == DISPLAY_OPTION_SCREEN || i == DISPLAY_OPTION_POSITION_SCREEN)
				continue;
			fn_set_ui_object_virtual_y[display_options_button[i]->type](display_options_button[i], y);
			fn_set_ui_object_virtual_y[display_options_button_value[i]->type](display_options_button_value[i], y);
		}

		display_options_width = application_settings.width;
		display_options_height = application_settings.height;
		display_options_data_value[DISPLAY_OPTION_WINDOW] = application_settings.window_status;
		display_options_data_value[DISPLAY_OPTION_FRAME_RATE] = 0;

		for (i = 0; i < NUMBER_OF_FRAME_RATE_LIMITS; i++)
		{
			if (frame_rate_limits[i] <= application_settings.maximum_frame_rate)
				display_options_data_value[DISPLAY_OPTION_FRAME_RATE] = i;
		}

		display_options_data_value[DISPLAY_OPTION_ANTIALIASING] = application_settings.antialiasing;
		display_options_data_value[DISPLAY_OPTION_FILTERING] = 0;

		for (i = 0; i < NUMBER_OF_FILTERING_SETTINGS; i++)
		{
			if (1 << i <= application_settings.texture_filtering)
				display_options_data_value[DISPLAY_OPTION_FILTERING] = i;
		}

		for (i = DISPLAY_OPTION_SHADOWS; i < NUM_DISPLAY_OPTIONS; i++)
			display_options_data_value[i] = graphics_options >> (i - DISPLAY_OPTION_SHADOWS) & 1;

		/* not in a race: the HUD keeps the size of the screen */
		for (i = DISPLAY_OPTION_RESOLUTION; i < NUM_DISPLAY_OPTIONS; i++)
		{
			fn_set_ui_object_drawable[display_options_button[i]->type](display_options_button[i], !get_player_race_running());
			fn_set_ui_object_drawable[display_options_button_value[i]->type](display_options_button_value[i], !get_player_race_running());
		}

		display_options_data_value[DISPLAY_OPTION_SPEEDO] = get_driver_profile_speed_units();
		display_options_data_value[DISPLAY_OPTION_TRACK_MAP] = get_driver_profile_track_map_enabled();
		display_options_data_value[DISPLAY_OPTION_MIRROR] = get_driver_profile_mirror_enabled();
		display_options_data_value[DISPLAY_OPTION_SCREEN] = get_driver_profile_screen_mode();
		if (get_player_race_running())
		{
			fn_set_ui_object_font_colour[display_options_button[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button[DISPLAY_OPTION_SPEEDO], ui_disabled_colour.r, ui_disabled_colour.g,
				ui_disabled_colour.b, ui_disabled_colour.a);
			fn_set_ui_object_disabled[display_options_button[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button[DISPLAY_OPTION_SPEEDO], 1);
			fn_set_ui_object_drawable[display_options_button[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button[DISPLAY_OPTION_SPEEDO], 0);
			fn_set_ui_object_drawable[display_options_button_value[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button_value[DISPLAY_OPTION_SPEEDO], 0);
			set_ui_selected_object(display_options_button[DISPLAY_OPTION_TRACK_MAP]);
		}
		else
		{
			fn_set_ui_object_font_colour[display_options_button[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button[DISPLAY_OPTION_SPEEDO], ui_text_colour.r, ui_text_colour.g, ui_text_colour.b,
				ui_text_colour.a);
			fn_set_ui_object_disabled[display_options_button[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button[DISPLAY_OPTION_SPEEDO], 0);
			fn_set_ui_object_drawable[display_options_button[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button[DISPLAY_OPTION_SPEEDO], 1);
			fn_set_ui_object_drawable[display_options_button_value[DISPLAY_OPTION_SPEEDO]->type](
				display_options_button_value[DISPLAY_OPTION_SPEEDO], 1);
			if (display_options_current_button == -1)
				set_ui_selected_object(display_options_button[DISPLAY_OPTION_SPEEDO]);
			else
				set_ui_selected_object(display_options_button[display_options_current_button]);
		}
		initialise_screen(obj, 0x1b7, 1, 1);
		display_options_set_background();
		display_options_screen_update();
		fn_set_ui_object_x_start[display_options_menu_bar->type](display_options_menu_bar,
			fn_get_ui_object_x_end[display_options_menu_bar->type](display_options_menu_bar));
		fn_set_ui_object_y_start[display_options_menu_bar->type](display_options_menu_bar,
			fn_get_ui_object_y_end[display_options_menu_bar->type](display_options_menu_bar));
		fn_set_ui_object_x_start[display_options_left_arrow->type](display_options_left_arrow,
			fn_get_ui_object_x_end[display_options_left_arrow->type](display_options_left_arrow));
		fn_set_ui_object_y_start[display_options_left_arrow->type](display_options_left_arrow,
			fn_get_ui_object_y_end[display_options_left_arrow->type](display_options_left_arrow));
		fn_set_ui_object_x_start[display_options_right_arrow->type](display_options_right_arrow,
			fn_get_ui_object_x_end[display_options_right_arrow->type](display_options_right_arrow));
		fn_set_ui_object_y_start[display_options_right_arrow->type](display_options_right_arrow,
			fn_get_ui_object_y_end[display_options_right_arrow->type](display_options_right_arrow));
		set_back_event_function_ptr((void (*)(void))display_options_save_data_and_exit);
	}
	else
		set_back_event_function_ptr(0);
}

// FUNCTION: 0x4b1e10
UI_OBJECT *get_ui_display_options_screen(void)
{
	return display_options_screen;
}

// FUNCTION: 0x4b1e30
void display_options_button_highlighted_function(UI_OBJECT *obj, int arg)
{
	int button_id = fn_get_ui_object_item_number[obj->type](obj);
	float x = 0.0f;
	float virtual_x;
	float offset;
	UI_OBJECT *icon;

	display_options_current_button = button_id;
	if (arg)
	{
		int *direction = (int *)arg;

		if (*direction == 3)
			display_options_data_value[button_id]++;
		else if (*direction == 2)
			display_options_data_value[button_id]--;
		if (*direction == 3 || *direction == 2)
		{
			switch (button_id)
			{
				case DISPLAY_OPTION_SCREEN:
					if (display_options_data_value[button_id] <= 0)
						display_options_data_value[button_id] = 2;
					else if (display_options_data_value[button_id] >= 3)
						display_options_data_value[button_id] = 1;
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_SPEEDO:
					if (display_options_data_value[button_id] <= 0)
						display_options_data_value[button_id] = 2;
					else if (display_options_data_value[button_id] >= 3)
						display_options_data_value[button_id] = 1;
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_TRACK_MAP:
				case DISPLAY_OPTION_MIRROR:
				case DISPLAY_OPTION_SHADOWS:
				case DISPLAY_OPTION_REFLECTIONS:
				case DISPLAY_OPTION_DEPTH_OF_FIELD:
				case DISPLAY_OPTION_HEAT_HAZE:
				case DISPLAY_OPTION_BLOOM:
				case DISPLAY_OPTION_ROAD_DETAIL:
				case DISPLAY_OPTION_LEAVES:
					if (display_options_data_value[button_id] < 0)
						display_options_data_value[button_id] = 1;
					else if (display_options_data_value[button_id] > 1)
						display_options_data_value[button_id] = 0;
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_POSITION_SCREEN:
					display_options_data_value[button_id] = 0;
					break;
				case DISPLAY_OPTION_RESOLUTION:
					get_next_display_resolution(&display_options_width, &display_options_height, *direction == 3 ? 1 : -1);
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_WINDOW:
					if (display_options_data_value[button_id] < DISPLAY_WINDOWED)
						display_options_data_value[button_id] = DISPLAY_BORDERLESS;
					else if (display_options_data_value[button_id] > DISPLAY_BORDERLESS)
						display_options_data_value[button_id] = DISPLAY_WINDOWED;
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_FRAME_RATE:
					if (display_options_data_value[button_id] < 0)
						display_options_data_value[button_id] = NUMBER_OF_FRAME_RATE_LIMITS - 1;
					else if (display_options_data_value[button_id] >= NUMBER_OF_FRAME_RATE_LIMITS)
						display_options_data_value[button_id] = 0;
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_ANTIALIASING:
					if (display_options_data_value[button_id] < 0)
						display_options_data_value[button_id] = NUMBER_OF_ANTIALIASING_SETTINGS - 1;
					else if (display_options_data_value[button_id] >= NUMBER_OF_ANTIALIASING_SETTINGS)
						display_options_data_value[button_id] = 0;
					play_application_2d_sound_effect(8);
					break;
				case DISPLAY_OPTION_FILTERING:
					if (display_options_data_value[button_id] < 0)
						display_options_data_value[button_id] = NUMBER_OF_FILTERING_SETTINGS - 1;
					else if (display_options_data_value[button_id] >= NUMBER_OF_FILTERING_SETTINGS)
						display_options_data_value[button_id] = 0;
					play_application_2d_sound_effect(8);
					break;
				case 0:
				default:
#line 384 "\fr3\source\ui\ui_scrns\ui_disp.c"
					set_error_location(__FILE__, __LINE__, 0);
					error_printf("unhandled button id");
					break;
			}
		}
	}
	display_options_screen_update();
	icon = get_ui_object(display_options_screen, L"MENUBAR_ICON");
	virtual_x = fn_get_ui_object_virtual_x[icon->type](icon);
	offset = (fn_get_ui_object_virtual_y_size[display_options_menu_bar->type](display_options_menu_bar) -
		fn_get_ui_object_virtual_y_size[display_options_left_arrow->type](display_options_left_arrow)) * 0.5f;
	fn_set_ui_object_x_start[display_options_menu_bar->type](display_options_menu_bar,
		fn_get_ui_object_x_end[display_options_menu_bar->type](display_options_menu_bar));
	fn_set_ui_object_y_start[display_options_menu_bar->type](display_options_menu_bar,
		fn_get_ui_object_y_end[display_options_menu_bar->type](display_options_menu_bar));
	fn_set_ui_object_y_start[display_options_left_arrow->type](display_options_left_arrow,
		fn_get_ui_object_y_end[display_options_menu_bar->type](display_options_menu_bar) + offset);
	fn_set_ui_object_y_start[display_options_right_arrow->type](display_options_right_arrow,
		fn_get_ui_object_y_end[display_options_menu_bar->type](display_options_menu_bar) + offset);
	if (button_id == DISPLAY_OPTION_POSITION_SCREEN)
	{
		x = fn_get_ui_object_x_end[obj->type](obj);
		fn_set_ui_object_virtual_x[display_options_right_arrow->type](display_options_right_arrow,
			fn_get_ui_object_virtual_x[display_options_left_arrow->type](display_options_left_arrow));
	}
	else
	{
		x = fn_get_ui_object_x_end[display_options_right_arrow->type](display_options_right_arrow) +
			fn_get_ui_object_x_size_end[display_options_right_arrow->type](display_options_right_arrow);
		x -= 1.0f;
	}
	fn_set_ui_object_x_end[display_options_menu_bar->type](display_options_menu_bar, x + virtual_x);
	fn_set_ui_object_y_end[display_options_menu_bar->type](display_options_menu_bar, fn_get_ui_object_y_end[obj->type](obj));
	fn_set_ui_object_y_end[display_options_left_arrow->type](display_options_left_arrow,
		fn_get_ui_object_y_end[obj->type](obj) + offset);
	fn_set_ui_object_y_end[display_options_right_arrow->type](display_options_right_arrow,
		fn_get_ui_object_y_end[obj->type](obj) + offset);
	reset_position_time_values(display_options_menu_bar);
	reset_position_time_values(display_options_left_arrow);
	reset_position_time_values(display_options_right_arrow);
}

// FUNCTION: 0x4b21b0
void display_options_screen_update(void)
{
	int button_id;
	wchar_t text[32];
	LANGUAGE *language = &languages[get_language_index(get_current_language())];

	fn_set_ui_object_text[display_options_button[DISPLAY_OPTION_MIRROR]->type](display_options_button[DISPLAY_OPTION_MIRROR],
		get_text(0x667));
	fn_set_ui_object_text[display_options_button[DISPLAY_OPTION_RESOLUTION]->type](display_options_button[DISPLAY_OPTION_RESOLUTION],
		get_text(0x445));
	fn_set_ui_object_text[display_options_button[DISPLAY_OPTION_WINDOW]->type](display_options_button[DISPLAY_OPTION_WINDOW],
		get_text(0xfd));
	fn_set_ui_object_text[display_options_button[DISPLAY_OPTION_FRAME_RATE]->type](display_options_button[DISPLAY_OPTION_FRAME_RATE],
		language->frame_rate_text);
	fn_set_ui_object_text[display_options_button[DISPLAY_OPTION_ANTIALIASING]->type](display_options_button[DISPLAY_OPTION_ANTIALIASING],
		language->antialiasing_text);
	fn_set_ui_object_text[display_options_button[DISPLAY_OPTION_FILTERING]->type](display_options_button[DISPLAY_OPTION_FILTERING],
		language->filtering_text);

	for (button_id = DISPLAY_OPTION_SHADOWS; button_id < NUM_DISPLAY_OPTIONS; button_id++)
		fn_set_ui_object_text[display_options_button[button_id]->type](display_options_button[button_id],
			language->effect_texts[button_id - DISPLAY_OPTION_SHADOWS]);

	for (button_id = 1; button_id < NUM_DISPLAY_OPTIONS; button_id++)
	{
		switch (button_id)
		{
			case DISPLAY_OPTION_SPEEDO:
				if (display_options_data_value[button_id] == 2)
					safe_swprintf(text, 32, L"%s", get_text(0x2b5));
				else
					safe_swprintf(text, 32, L"%s", get_text(0x2b0));
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					text);
				break;
			case DISPLAY_OPTION_TRACK_MAP:
			case DISPLAY_OPTION_MIRROR:
			case DISPLAY_OPTION_SHADOWS:
			case DISPLAY_OPTION_REFLECTIONS:
			case DISPLAY_OPTION_DEPTH_OF_FIELD:
			case DISPLAY_OPTION_HEAT_HAZE:
			case DISPLAY_OPTION_BLOOM:
				if (display_options_data_value[button_id] == 0)
					safe_swprintf(text, 32, L"%s", get_text(0x2b8));
				else
					safe_swprintf(text, 32, L"%s", get_text(0x2ba));
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					text);
				break;
			case DISPLAY_OPTION_ROAD_DETAIL:
			case DISPLAY_OPTION_LEAVES:
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					language->detail_texts[display_options_data_value[button_id]]);
				break;
			case DISPLAY_OPTION_SCREEN:
				switch (display_options_data_value[button_id])
				{
					case 1:
						safe_swprintf(text, 32, L"%s", get_text(0xfe));
						break;
					case 2:
						safe_swprintf(text, 32, L"%s", get_text(0xff));
						break;
					case 0:
					default:
#line 561 "\fr3\source\ui\ui_scrns\ui_disp.c"
						set_error_location(__FILE__, __LINE__, 0);
						error_printf("unhandled GAMEDATA_SCREEN_TYPE");
						break;
				}

				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					text);
				break;
			case DISPLAY_OPTION_POSITION_SCREEN:
				break;
			case DISPLAY_OPTION_RESOLUTION:
				safe_swprintf(text, 32, L"%d X %d", display_options_width, display_options_height);
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					text);
				break;
			case DISPLAY_OPTION_WINDOW:
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					language->window_texts[display_options_data_value[button_id] - 1]);
				break;
			case DISPLAY_OPTION_FRAME_RATE:
				safe_swprintf(text, 32, L"%d", frame_rate_limits[display_options_data_value[button_id]]);
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					text);
				break;
			case DISPLAY_OPTION_ANTIALIASING:
			case DISPLAY_OPTION_FILTERING:
				if (!display_options_data_value[button_id])
					safe_swprintf(text, 32, L"%s", get_text(0x2b8));
				else if (button_id == DISPLAY_OPTION_ANTIALIASING && display_options_data_value[button_id] == ANTIALIASING_SUPERSAMPLING)
					safe_swprintf(text, 32, L"SSAA");
				else
					safe_swprintf(text, 32, L"%dX", 1 << display_options_data_value[button_id]);
				fn_set_ui_object_text[display_options_button_value[button_id]->type](display_options_button_value[button_id],
					text);
				break;
			case 0:
			default:
#line 580 "\fr3\source\ui\ui_scrns\ui_disp.c"
				set_error_location(__FILE__, __LINE__, 0);
				error_printf("unhandled button id");
				break;
		}

		if (get_ui_selected_object() == display_options_button[button_id])
		{
			if (button_id == DISPLAY_OPTION_POSITION_SCREEN)
			{
				fn_set_ui_object_drawable[display_options_left_arrow->type](display_options_left_arrow, 0);
				fn_set_ui_object_drawable[display_options_right_arrow->type](display_options_right_arrow, 0);
				fn_set_ui_object_drawable[display_options_menu_bar_icons->type](display_options_menu_bar_icons, 1);
			}
			else
			{
				fn_set_ui_object_drawable[display_options_left_arrow->type](display_options_left_arrow, 1);
				fn_set_ui_object_drawable[display_options_right_arrow->type](display_options_right_arrow, 1);
				fn_set_ui_object_drawable[display_options_menu_bar_icons->type](display_options_menu_bar_icons, 0);
			}
		}
		if (button_id != DISPLAY_OPTION_POSITION_SCREEN)
		{
			set_ui_object_in_sync_with_button(display_options_button_value[button_id], display_options_button[button_id]);
			if (get_ui_selected_object() == display_options_button[button_id])
			{
				float x = fn_get_ui_object_x_end[display_options_right_arrow->type](display_options_right_arrow);

				reposition_arrows_around_text(display_options_button_value[button_id], display_options_left_arrow, display_options_right_arrow);
				fn_set_ui_object_x_start[display_options_right_arrow->type](display_options_right_arrow, x);
			}
		}
	}
}

// FUNCTION: 0x4b23f0
void display_options_select_function(UI_OBJECT *obj, int arg)
{
	reset_ui_object(obj);
	ui_select_sound_effect = 9;
}

// FUNCTION: 0x4b2410
void display_options_save_data_and_exit(UI_OBJECT *obj, int arg)
{
	UI_DATA_OUTPUT_STRUCT *data_output_ptr = get_ui_data_output_ptr();

	add_ui_data_item_int(data_output_ptr, 0x42, display_options_data_value[DISPLAY_OPTION_SPEEDO]);
	add_ui_data_item_int(data_output_ptr, 0x43, display_options_data_value[DISPLAY_OPTION_TRACK_MAP]);
	add_ui_data_item_int(data_output_ptr, 0x23, display_options_data_value[DISPLAY_OPTION_MIRROR]);

	if (!get_player_race_running())
	{
		int effects = graphics_options >> NUMBER_OF_EFFECTS << NUMBER_OF_EFFECTS;		/* the rest has no rows */
		int i;

		for (i = DISPLAY_OPTION_SHADOWS; i < NUM_DISPLAY_OPTIONS; i++)
			effects |= display_options_data_value[i] << (i - DISPLAY_OPTION_SHADOWS);

		add_ui_data_item_int(data_output_ptr, 0x100, display_options_width);
		add_ui_data_item_int(data_output_ptr, 0x101, display_options_height);
		add_ui_data_item_int(data_output_ptr, 0x102, display_options_data_value[DISPLAY_OPTION_WINDOW]);
		add_ui_data_item_int(data_output_ptr, 0x103, frame_rate_limits[display_options_data_value[DISPLAY_OPTION_FRAME_RATE]]);
		add_ui_data_item_int(data_output_ptr, 0x104, display_options_data_value[DISPLAY_OPTION_ANTIALIASING]);
		add_ui_data_item_int(data_output_ptr, 0x105, 1 << display_options_data_value[DISPLAY_OPTION_FILTERING]);
		add_ui_data_item_int(data_output_ptr, 0x106, effects);		/* in one: there is only room for 10 items */
	}
	
	set_game_flow_ui_module_state(2);
}

// FUNCTION: 0x4b2460
void display_options_set_background(void)
{
	UI_OBJECT *title = get_ui_object(display_options_screen, L"TITLE");
	UI_OBJECT *dark_strip = get_ui_object(display_options_screen, L"IN_GAME_DARK_STRIP");
	UI_OBJECT *back_icon = get_ui_object(display_options_screen, L"BACK_ICON");
	UI_OBJECT *back_text = get_ui_object(display_options_screen, L"BACK_TEXT");

	if (get_player_race_running())
	{
		int i;

		fn_set_ui_object_texture_graphic_enum[display_options_screen->type](display_options_screen, 0);
		fn_set_ui_object_clear[display_options_screen->type](display_options_screen, 1);
		fn_set_ui_object_drawable[title->type](title, 0);
		fn_set_ui_object_drawable[dark_strip->type](dark_strip, 1);

		for (i = 1; i <= DISPLAY_OPTION_MIRROR; i++)
		{
			fn_set_ui_object_font_colour[display_options_button[i]->type](display_options_button[i],
				ui_grey_button_text_colour.r, ui_grey_button_text_colour.g, ui_grey_button_text_colour.b,
				ui_grey_button_text_colour.a);
			fn_set_ui_object_highlighted_font_colour[display_options_button[i]->type](display_options_button[i],
				ui_highlighted_text_colour.r, ui_highlighted_text_colour.g, ui_highlighted_text_colour.b,
				ui_highlighted_text_colour.a);
		}

		fn_set_ui_object_virtual_y[back_icon->type](back_icon, 0.364518f + NEW_ROW_SPACING);
		fn_set_ui_object_virtual_y[back_text->type](back_text, 0.34585f + NEW_ROW_SPACING);
		fn_set_ui_object_font_colour[back_text->type](back_text, 0xcc, 0xcc, 0xcc, 0xff);
	}
	else
	{
		fn_set_ui_object_texture_graphic_enum[display_options_screen->type](display_options_screen,
			get_texture_graphic_enum_from_filename("GRAPHICS\\GAME\\BKGNDS\\350.PSD"));
		fn_set_ui_object_clear[display_options_screen->type](display_options_screen, 0);
		fn_set_ui_object_drawable[title->type](title, 1);
		fn_set_ui_object_drawable[dark_strip->type](dark_strip, 0);
		fn_set_ui_object_virtual_y[back_icon->type](back_icon, 0.51666f + ADDED_ROWS_HEIGHT);
		fn_set_ui_object_virtual_y[back_text->type](back_text, 0.495833f + ADDED_ROWS_HEIGHT);
		fn_set_ui_object_font_colour[back_text->type](back_text, 0, 0, 0, 0xff);
	}
}
