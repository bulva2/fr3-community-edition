/* \fr3\source\ui\ui_scrns\ui_gmopt.c: the game options screen (UI\GMOPT.UI): autosave, gears and the language, switched with the arrows.
   UI\GMOPT.UI has no language row, so it is made here, from the gears one.
   Names are ours, after FR2's screen files. */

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
#include <gf_uimod.h>
#include <langbase.h>
#include <language.h>

#define NUM_GAME_OPTIONS 8
#define GAME_OPTION_SAVE 1
#define GAME_OPTION_GEARS 2
#define GAME_OPTION_CAMERA_SHAKE 3
#define GAME_OPTION_HANDLING 4
#define GAME_OPTION_TCS 5
#define GAME_OPTION_ABS 6
#define GAME_OPTION_LANGUAGE 7
#define CAMERA_SHAKE_ROW_Y 0.466f
#define CAMERA_SHAKE_ROW_OFFSET_TIME 0.16f
#define HANDLING_ROW_Y 0.518f
#define HANDLING_ROW_OFFSET_TIME 0.20f
#define TCS_ROW_Y 0.570f
#define TCS_ROW_OFFSET_TIME 0.24f
#define ABS_ROW_Y 0.622f
#define ABS_ROW_OFFSET_TIME 0.28f
#define LANGUAGE_ROW_Y 0.674f
#define LANGUAGE_ROW_OFFSET_TIME 0.32f

extern int camera_shake_enabled;

typedef struct
{
	int unused;
	int save;
	UI_OBJECT *values[NUM_GAME_OPTIONS];
	int window;
	UI_OBJECT *buttons[NUM_GAME_OPTIONS];
	int gears;
	int camera_shake;
	int handling;					/* 1 = standard/arcade, 2 = simulation */
	int tcs;						/* DRIVING_AID_... */
	int abs;
	int language;					/* index in languages[] */
} GAME_OPTIONS;

void game_options_screen_notify_function(UI_OBJECT *obj, int arg);
void game_options_update(void);
static wchar_t *get_driving_aid_text(int setting);
void game_options_highlighted_function(UI_OBJECT *obj, int arg);
void game_options_select_function(UI_OBJECT *obj, int arg);
void game_options_finish(UI_OBJECT *obj, int arg);

wchar_t *game_option_names[NUM_GAME_OPTIONS] = {L"Invalid", L"SAVE", L"GEARS", L"CAMSHAKE", L"HANDLING", L"TCS", L"ABS", L"LANGUAGE"};
UI_OBJECT *game_options_screen = 0;
UI_OBJECT *game_options_menu_bar = 0;
UI_OBJECT *game_options_left_arrow = 0;
UI_OBJECT *game_options_right_arrow = 0;
UI_OBJECT *game_options_bottom_bar = 0;
GAME_OPTIONS game_options;

static void create_extra_row_object(wchar_t *source_id, wchar_t *id, float y, float offset_time, int text_enum)
{
	UI_OBJECT *source = get_ui_object(game_options_screen, source_id);
	UI_OBJECT *obj = copy_ui_object(source);

	fn_set_ui_object_parent[obj->type](obj, fn_get_ui_object_parent[source->type](source));
	fn_set_ui_object_id[obj->type](obj, id);
	fn_set_ui_object_text_enum[obj->type](obj, text_enum);
	fn_set_ui_object_virtual_y[obj->type](obj, y);
	fn_set_ui_object_position_offset_time[obj->type](obj, offset_time);
}

static void connect_game_options(int above, int below)
{
	fn_set_ui_object_down_connection[game_options.buttons[above]->type](game_options.buttons[above], game_options.buttons[below]);
	fn_set_ui_object_up_connection[game_options.buttons[below]->type](game_options.buttons[below], game_options.buttons[above]);
}

// FUNCTION: 0x4b4780
void initialise_ui_game_options_screens(void)
{
	int i;
	wchar_t text[32];

	game_options.window = -1;
	game_options.unused = -1;
	game_options.save = -1;
	game_options_screen = get_screen_ui_object(L"UI\\GMOPT.UI");
	fn_set_ui_object_notify_on[game_options_screen->type](game_options_screen, 3);
	fn_set_ui_object_function[game_options_screen->type](game_options_screen, game_options_screen_notify_function);
	game_options_menu_bar = get_ui_object(game_options_screen, L"MENUBAR");
	game_options_left_arrow = get_ui_object(game_options_screen, L"LEFTARROW");
	game_options_right_arrow = get_ui_object(game_options_screen, L"RIGHTARROW");
	game_options_bottom_bar = get_ui_object(game_options_screen, L"VERTICAL_BOTTOM_BAR");
	create_extra_row_object(L"GEARS", L"CAMSHAKE", CAMERA_SHAKE_ROW_Y, CAMERA_SHAKE_ROW_OFFSET_TIME, 0x10b);
	create_extra_row_object(L"GEARSNUMBER", L"CAMSHAKENUMBER", CAMERA_SHAKE_ROW_Y, CAMERA_SHAKE_ROW_OFFSET_TIME, 0);
	create_extra_row_object(L"GEARS", L"HANDLING", HANDLING_ROW_Y, HANDLING_ROW_OFFSET_TIME, 0x110);
	create_extra_row_object(L"GEARSNUMBER", L"HANDLINGNUMBER", HANDLING_ROW_Y, HANDLING_ROW_OFFSET_TIME, 0);
	create_extra_row_object(L"GEARS", L"TCS", TCS_ROW_Y, TCS_ROW_OFFSET_TIME, 0x115);
	create_extra_row_object(L"GEARSNUMBER", L"TCSNUMBER", TCS_ROW_Y, TCS_ROW_OFFSET_TIME, 0);
	create_extra_row_object(L"GEARS", L"ABS", ABS_ROW_Y, ABS_ROW_OFFSET_TIME, 0x108);
	create_extra_row_object(L"GEARSNUMBER", L"ABSNUMBER", ABS_ROW_Y, ABS_ROW_OFFSET_TIME, 0);
	create_extra_row_object(L"GEARS", L"LANGUAGE", LANGUAGE_ROW_Y, LANGUAGE_ROW_OFFSET_TIME, 0);
	create_extra_row_object(L"GEARSNUMBER", L"LANGUAGENUMBER", LANGUAGE_ROW_Y, LANGUAGE_ROW_OFFSET_TIME, 0);

	for (i = 1; i < NUM_GAME_OPTIONS; i++)
	{
		game_options.buttons[i] = get_ui_object(game_options_screen, game_option_names[i]);
		safe_swprintf(text, 32, L"%s%s", game_option_names[i], L"NUMBER");
		game_options.values[i] = get_ui_object(game_options_screen, text);
		if (game_options.buttons[i])
		{
			fn_set_ui_object_item_number[game_options.buttons[i]->type](game_options.buttons[i], i);
			fn_set_ui_object_function[game_options.buttons[i]->type](game_options.buttons[i], game_options_select_function);
			fn_set_ui_object_highlighted_function[game_options.buttons[i]->type](game_options.buttons[i],
				game_options_highlighted_function);
		}
	}

	connect_game_options(GAME_OPTION_SAVE, GAME_OPTION_GEARS);
	connect_game_options(GAME_OPTION_GEARS, GAME_OPTION_CAMERA_SHAKE);
	connect_game_options(GAME_OPTION_CAMERA_SHAKE, GAME_OPTION_HANDLING);
	connect_game_options(GAME_OPTION_HANDLING, GAME_OPTION_TCS);
	connect_game_options(GAME_OPTION_TCS, GAME_OPTION_ABS);
	connect_game_options(GAME_OPTION_ABS, GAME_OPTION_LANGUAGE);
	connect_game_options(GAME_OPTION_LANGUAGE, GAME_OPTION_SAVE);
}

// FUNCTION: 0x4b48d0
void game_options_screen_notify_function(UI_OBJECT *obj, int arg)
{
	if (fn_get_ui_object_drawable[obj->type](obj))
	{
		UI_OBJECT *save;
		UI_OBJECT *window;

		initialise_menubar_icon(game_options_bottom_bar);
		window = get_ui_object(game_options_screen, L"MOVINGWINDOW");
		game_options.window = get_driver_profile_skill_level();
		game_options.save = get_autosave_enabled();
		game_options.gears = get_driver_profile_automatic_gearbox_enabled();
		game_options.camera_shake = camera_shake_enabled ? 1 : 0;
		game_options.handling = get_driver_profile_driving_model() == 2 ? 2 : 1;
		game_options.tcs = get_driver_profile_traction_control_enabled();
		game_options.abs = get_driver_profile_anti_lock_brakes_enabled();
		game_options.language = get_language_index(get_current_language());
		fn_set_ui_object_virtual_y[window->type](window, -0.2f);
		if (get_gameflow_current_ui_module_type() == 13)
		{
			initialise_screen(obj, 0x1a9, 1, 1);
			fn_set_ui_object_drawable[game_options_bottom_bar->type](game_options_bottom_bar, 1);
		}
		else
		{
			initialise_screen(obj, 0x1b8, 0, 1);
			fn_set_ui_object_drawable[game_options_bottom_bar->type](game_options_bottom_bar, 0);
		}
		save = get_ui_object(game_options_screen, L"SAVE");
		fn_set_ui_object_font_colour[save->type](save, ui_text_colour.r, ui_text_colour.g, ui_text_colour.b, ui_text_colour.a);
		fn_set_ui_object_highlighted_font_colour[save->type](save, ui_black_colour.r, ui_black_colour.g, ui_black_colour.b, ui_black_colour.a);
		fn_set_ui_object_disabled[game_options.values[GAME_OPTION_SAVE]->type](game_options.values[GAME_OPTION_SAVE], 0);
		fn_set_ui_object_font_colour[game_options.values[GAME_OPTION_SAVE]->type](game_options.values[GAME_OPTION_SAVE],
			ui_text_colour.r, ui_text_colour.g, ui_text_colour.b, ui_text_colour.a);
		set_ui_selected_object(game_options.buttons[GAME_OPTION_SAVE]);
		game_options_update();
		if (get_gameflow_current_ui_module_type() != 13)
			set_back_event_function_ptr((void (*)(void))game_options_finish);
		{
			UI_OBJECT *icons = get_ui_object(game_options_screen, L"MENUBAR_ICONS");

			fn_set_ui_object_drawable[icons->type](icons, 0);
		}
		fn_set_ui_object_x_start[game_options_menu_bar->type](game_options_menu_bar,
			fn_get_ui_object_x_end[game_options_menu_bar->type](game_options_menu_bar));
		fn_set_ui_object_y_start[game_options_menu_bar->type](game_options_menu_bar,
			fn_get_ui_object_y_end[game_options_menu_bar->type](game_options_menu_bar));
		fn_set_ui_object_x_start[game_options_left_arrow->type](game_options_left_arrow,
			fn_get_ui_object_x_end[game_options_left_arrow->type](game_options_left_arrow));
		fn_set_ui_object_y_start[game_options_left_arrow->type](game_options_left_arrow,
			fn_get_ui_object_y_end[game_options_left_arrow->type](game_options_left_arrow));
		fn_set_ui_object_x_start[game_options_right_arrow->type](game_options_right_arrow,
			fn_get_ui_object_x_end[game_options_right_arrow->type](game_options_right_arrow));
		fn_set_ui_object_y_start[game_options_right_arrow->type](game_options_right_arrow,
			fn_get_ui_object_y_end[game_options_right_arrow->type](game_options_right_arrow));
	}
	else
		set_back_event_function_ptr(0);
}

// FUNCTION: 0x4b4b50
UI_OBJECT *get_ui_game_options_screen(void)
{
	return game_options_screen;
}

// FUNCTION: 0x4b4b60
void game_options_update(void)
{
	int i;
	wchar_t text[32];

	fn_set_ui_object_disabled[game_options.buttons[GAME_OPTION_GEARS]->type](game_options.buttons[GAME_OPTION_GEARS], 0);
	fn_set_ui_object_font_colour[game_options.buttons[GAME_OPTION_GEARS]->type](game_options.buttons[GAME_OPTION_GEARS],
		ui_text_colour.r, ui_text_colour.g, ui_text_colour.b, ui_text_colour.a);
	fn_set_ui_object_highlighted_font_colour[game_options.buttons[GAME_OPTION_GEARS]->type](
		game_options.buttons[GAME_OPTION_GEARS], ui_black_colour.r, ui_black_colour.g, ui_black_colour.b, ui_black_colour.a);

	fn_set_ui_object_text[game_options.buttons[GAME_OPTION_LANGUAGE]->type](game_options.buttons[GAME_OPTION_LANGUAGE],
		languages[get_language_index(get_current_language())].change_text);

	for (i = 1; i < NUM_GAME_OPTIONS; i++)
	{
		set_ui_object_in_sync_with_button(game_options.values[i], game_options.buttons[i]);
		switch (i)
		{
			case GAME_OPTION_SAVE:
				if (!fn_get_ui_object_disabled[game_options.values[i]->type](game_options.values[i]))
				{
					if (game_options.save)
						safe_swprintf(text, 32, L"%s", get_text(0x2ba));
					else
						safe_swprintf(text, 32, L"%s", get_text(0x2b8));
					fn_set_ui_object_font_colour[game_options.values[i]->type](game_options.values[i], ui_text_colour.r,
						ui_text_colour.g, ui_text_colour.b, ui_text_colour.a);
				}
				else
				{
					game_options.save = 0;
					safe_swprintf(text, 32, L"%s", get_text(0x2b8));
					fn_set_ui_object_font_colour[game_options.values[i]->type](game_options.values[i], ui_disabled_colour.r,
						ui_disabled_colour.g, ui_disabled_colour.b, ui_disabled_colour.a);
				}
				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i], text);
				break;
			case GAME_OPTION_GEARS:
				if (game_options.gears)
					safe_swprintf(text, 32, L"%s", get_text(0x113));
				else
					safe_swprintf(text, 32, L"%s", get_text(0x114));
				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i], text);
				break;
			case GAME_OPTION_CAMERA_SHAKE:
				safe_swprintf(text, 32, L"%s", get_text(game_options.camera_shake ? 0x2ba : 0x2b8));
				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i], text);
				break;
			case GAME_OPTION_HANDLING:
				safe_swprintf(text, 32, L"%s", get_text(game_options.handling == 2 ? 0x112 : 0x111));
				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i], text);
				break;
			case GAME_OPTION_TCS:
				safe_swprintf(text, 32, L"%s", get_driving_aid_text(game_options.tcs));
				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i], text);
				break;
			case GAME_OPTION_ABS:
				safe_swprintf(text, 32, L"%s", get_driving_aid_text(game_options.abs));
				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i], text);
				break;
			case GAME_OPTION_LANGUAGE:
			{
				LANGUAGE *lang = &languages[game_options.language];

				fn_set_ui_object_text[game_options.values[i]->type](game_options.values[i],
					lang->name ? get_text(lang->name) : lang->display_name);
				break;
			}
			default:
#line 336 "\fr3\source\ui\ui_scrns\ui_gmopt.c"
				set_error_location(__FILE__, __LINE__, 0);
				error_printf("unhandled button id");
				break;
		}

		if (get_ui_selected_object() == game_options.buttons[i])
		{
			float x = fn_get_ui_object_x_end[game_options_right_arrow->type](game_options_right_arrow);

			reposition_arrows_around_text(game_options.values[i], game_options_left_arrow, game_options_right_arrow);
			fn_set_ui_object_x_start[game_options_right_arrow->type](game_options_right_arrow, x);
		}
	}
}

static wchar_t *get_driving_aid_text(int setting)
{
	if (setting == DRIVING_AID_ORIGINAL)
		return languages[get_language_index(get_current_language())].detail_texts[0];
	return get_text(setting == DRIVING_AID_ON ? 0x2ba : 0x2b8);
}

// FUNCTION: 0x4b4dd0
void game_options_highlighted_function(UI_OBJECT *obj, int arg)
{
	int item = fn_get_ui_object_item_number[obj->type](obj);
	float x;
	float virtual_x;
	float offset;
	UI_OBJECT *icon;

	if (arg)
	{
		int *direction = (int *)arg;

		if (*direction == 3 || *direction == 2)
		{
			switch (item)
			{
				case GAME_OPTION_SAVE:
					if (fn_get_ui_object_disabled[game_options.buttons[GAME_OPTION_SAVE]->type](
							game_options.buttons[GAME_OPTION_SAVE]))
						game_options.save = 0;
					else
					{
						game_options.save = !game_options.save;
						play_application_2d_sound_effect(8);
					}
					break;
				case GAME_OPTION_GEARS:
					game_options.gears = !game_options.gears;
					play_application_2d_sound_effect(8);
					break;
				case GAME_OPTION_CAMERA_SHAKE:
					game_options.camera_shake = !game_options.camera_shake;
					camera_shake_enabled = game_options.camera_shake;
					play_application_2d_sound_effect(8);
					break;
				case GAME_OPTION_HANDLING:
					game_options.handling = (game_options.handling == 2) ? 1 : 2;
					play_application_2d_sound_effect(8);
					break;
				case GAME_OPTION_TCS:
					game_options.tcs = (game_options.tcs + (*direction == 3 ? 1 : NUMBER_OF_DRIVING_AID_SETTINGS - 1)) % NUMBER_OF_DRIVING_AID_SETTINGS;
					play_application_2d_sound_effect(8);
					break;
				case GAME_OPTION_ABS:
					game_options.abs = (game_options.abs + (*direction == 3 ? 1 : NUMBER_OF_DRIVING_AID_SETTINGS - 1)) % NUMBER_OF_DRIVING_AID_SETTINGS;
					play_application_2d_sound_effect(8);
					break;
				case GAME_OPTION_LANGUAGE:
				{
					int old = game_options.language;
					char directory[32];

					if (number_of_selectable_languages > 0)
					{
						do		/* past those this copy has no fonts for */
						{
							game_options.language += *direction == 3 ? 1 : number_of_selectable_languages - 1;
							game_options.language %= number_of_selectable_languages;
						} while (game_options.language != old && !get_font_directory(&languages[game_options.language], directory, sizeof(directory)));
					}

					play_application_2d_sound_effect(8);
					break;
				}
				default:
#line 439 "\fr3\source\ui\ui_scrns\ui_gmopt.c"
					set_error_location(__FILE__, __LINE__, 0);
					error_printf("unhandled button id %d", item);
					break;
			}
		}
	}
	game_options_update();
	icon = get_ui_object(game_options_screen, L"MENUBAR_ICON");
	virtual_x = fn_get_ui_object_virtual_x[icon->type](icon);
	offset = (fn_get_ui_object_virtual_y_size[game_options_menu_bar->type](game_options_menu_bar) -
		fn_get_ui_object_virtual_y_size[game_options_left_arrow->type](game_options_left_arrow)) * 0.5f;
	fn_set_ui_object_x_start[game_options_menu_bar->type](game_options_menu_bar,
		fn_get_ui_object_x_end[game_options_menu_bar->type](game_options_menu_bar));
	fn_set_ui_object_y_start[game_options_menu_bar->type](game_options_menu_bar,
		fn_get_ui_object_y_end[game_options_menu_bar->type](game_options_menu_bar));
	fn_set_ui_object_y_start[game_options_left_arrow->type](game_options_left_arrow,
		fn_get_ui_object_y_end[game_options_menu_bar->type](game_options_menu_bar) + offset);
	fn_set_ui_object_y_start[game_options_right_arrow->type](game_options_right_arrow,
		fn_get_ui_object_y_end[game_options_menu_bar->type](game_options_menu_bar) + offset);
	x = fn_get_ui_object_x_end[game_options_right_arrow->type](game_options_right_arrow) +
		fn_get_ui_object_x_size_end[game_options_right_arrow->type](game_options_right_arrow) + -1.0f;
	fn_set_ui_object_drawable[game_options_left_arrow->type](game_options_left_arrow, 1);
	fn_set_ui_object_drawable[game_options_right_arrow->type](game_options_right_arrow, 1);
	fn_set_ui_object_x_end[game_options_menu_bar->type](game_options_menu_bar, x + virtual_x);
	fn_set_ui_object_y_end[game_options_menu_bar->type](game_options_menu_bar, fn_get_ui_object_y_end[obj->type](obj));
	fn_set_ui_object_y_end[game_options_left_arrow->type](game_options_left_arrow,
		fn_get_ui_object_y_end[obj->type](obj) + offset);
	fn_set_ui_object_y_end[game_options_right_arrow->type](game_options_right_arrow,
		fn_get_ui_object_y_end[obj->type](obj) + offset);
	/* source uncertain (docs/uncertain-matches.md): this test compiles to nothing, but gives the original's registers */
	if (!icon)
		x = 0.0f;
	reset_position_time_values(game_options_menu_bar);
	reset_position_time_values(game_options_left_arrow);
	reset_position_time_values(game_options_right_arrow);
}

// FUNCTION: 0x4b5090
void game_options_select_function(UI_OBJECT *obj, int arg)
{
	reset_ui_object(obj);
	if (get_gameflow_current_ui_module_type() == 13)
		game_options_finish(obj, arg);
	else
		ui_select_sound_effect = 9;
}

// FUNCTION: 0x4b50c0
void game_options_finish(UI_OBJECT *obj, int arg)
{
	camera_shake_enabled = game_options.camera_shake;
	add_ui_data_item_int(get_ui_data_output_ptr(), 0x21, game_options.save);
	add_ui_data_item_int(get_ui_data_output_ptr(), 0x1e, game_options.gears);
	add_ui_data_item_int(get_ui_data_output_ptr(), 0x1d, game_options.handling);
	add_ui_data_item_int(get_ui_data_output_ptr(), 0x1f, game_options.tcs);
	add_ui_data_item_int(get_ui_data_output_ptr(), 0x20, game_options.abs);
	add_ui_data_item_int(get_ui_data_output_ptr(), 0x22, languages[game_options.language].language);
	set_game_flow_ui_module_state(2);
}
