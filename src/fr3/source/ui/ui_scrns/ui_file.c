/* \fr3\source\ui\ui_scrns\ui_file.c: the file operations screen (UI\FILE.UI): loading and saving the game, with the error
   pop ups. Names are ours, after FR2's screen files. */

#include <debug.h>
#include <windows.h>
#include <entity.h>
#include <ent_data.h>
#include <soundgrp.h>
#include <soundsys.h>
#include <snd_init.h>
#include <ev_push.h>
#include <ui_object.h>
#include <ui_sys.h>
#include <translat.h>
#include <ui_inter.h>
#include <save.h>
#include <ui_init.h>
#include <ui_msgbx.h>
#include <gf_funcs.h>
#include <dirdraw.h>
#include <competit.h>
#include <debugsys.h>
#include <langbase.h>
#include <ui_man.h>
#include <gf_uimod.h>
#include <memcard.h>
#include <frametime.h>
#include <fontsys.h>
#include <colour.h>
#include <at428ec0.h>
#include <screen.h>
#include <viewport.h>

static unsigned int save_indicator_start_ms = 0;
static unsigned int save_indicator_end_ms = 0;

static void trigger_save_indicator(void)
{
	save_indicator_start_ms = get_time_in_milliseconds();
	save_indicator_end_ms = save_indicator_start_ms + 1200;
}

void draw_saving_indicator(void)
{
	unsigned int now;
	unsigned int remaining;
	float alpha;
	RGB_COLOUR colour;
	wchar_t *text = L"SAVING...";
	float width;
	float x;

	if (save_indicator_end_ms == 0)
		return;
	now = get_time_in_milliseconds();
	if ((int)(save_indicator_end_ms - now) <= 0)
	{
		save_indicator_end_ms = 0;
		return;
	}
	if (!get_font_type_loaded(2))
		return;

	remaining = save_indicator_end_ms - now;
	alpha = (remaining < 300) ? ((float)remaining / 300.0f) : 1.0f;

	if (begin_2d_rendering())
	{
		colour.r = 240;
		colour.g = 220;
		colour.b = 90;
		colour.a = (unsigned char)(255.0f * alpha);
		set_font_colour(colour);
		set_font_type(2);
		width = get_font_string_length_virtual(text);
		x = 0.96f - width;
		set_ui_alignment((x + width * 0.5f) * get_screen_width(main_screen));
		draw_text_virtual(text, x, 0.92f, 0);
		clear_ui_alignment();
		end_2d_rendering();
	}
}

void file_screen_notify_function(UI_OBJECT *obj, int arg);
void file_set_texts_for_module(int unused);
void file_set_texts(int title, int subtitle, int button);
void file_show_message(wchar_t *text, int a, UI_OBJECT_NOTIFY_FUNCTION function);
void file_button_select_function(UI_OBJECT *obj, int arg);
void file_start_operation(void);
void file_do_operation(void);
void file_load(int type, int port, int save_type, int save_index);
void file_save(int type, int port, int save_type, int save_index);
void file_load_failed_function(UI_OBJECT *obj, int arg);
void file_retry_function(UI_OBJECT *obj, int arg);
void file_save_failed_function(UI_OBJECT *obj, int arg);
void file_format_function(UI_OBJECT *obj, int arg);
void file_finish(void);
void file_blank_events(void);

UI_OBJECT *file_screen = 0;
UI_OBJECT *file_title_text;
UI_OBJECT *file_subtitle_text;
UI_OBJECT *file_button1;

// FUNCTION: 0x4b3500
void initialise_ui_file_screens(void)
{
	file_screen = get_screen_ui_object(L"UI\\FILE.UI");
	fn_set_ui_object_notify_on[file_screen->type](file_screen, 3);
	fn_set_ui_object_function[file_screen->type](file_screen, file_screen_notify_function);
	file_title_text = get_ui_object(file_screen, L"TITLE");
	file_subtitle_text = get_ui_object(file_screen, L"SUBTITLE");
	file_button1 = get_ui_object(file_screen, L"BUTTON1");
	fn_set_ui_object_function[file_button1->type](file_button1, file_button_select_function);
}

// FUNCTION: 0x4b3580
void file_screen_notify_function(UI_OBJECT *obj, int arg)
{
	ENTITY *session = get_session_entity();
	int paused = 0;
	int module_type = get_gameflow_current_ui_module_type();

	if (session)
		paused = ((SESSION_ENTITY *)session->data)->ingame_paused_flag;
	if (fn_get_ui_object_drawable[obj->type](obj))
	{
		int start = 1;

		if (module_type == UI_MODULE_FILE_AUTOSAVE)
		{
			file_start_operation();
			return;
		}
		if (!paused)
		{
			pause_all_sound_groups();
			resume_application_2d_sounds();
			update_sound_system();
		}
		set_ui_selected_object(file_button1);
		if (start)
			file_start_operation();
		else
			set_game_flow_ui_module_state(2);
	}
	else
	{
		if (is_a_popup_active())
			deactivate_a_popup_box();
		if (module_type != UI_MODULE_FILE_AUTOSAVE && !paused)
		{
			resume_all_sound_groups();
			update_sound_system();
		}
	}
}

// FUNCTION: 0x4b3600
UI_OBJECT *get_ui_file_screen(void)
{
	return file_screen;
}

// FUNCTION: 0x4b3620
void file_set_texts_for_module(int unused)
{
	int type = get_gameflow_current_ui_module_type();

	switch (type)
	{
		case UI_MODULE_FILE_AUTOSAVE:
		case UI_MODULE_FILE_SAVE:
			file_set_texts(0x2d7, 0, 0x2c0);
			break;
		case UI_MODULE_FILE_LOAD:
		case UI_MODULE_FILE_LOAD_AT_BOOTUP:
			file_set_texts(0x2d3, 0, 0x2c0);
			break;
		default:
#line 393 "\fr3\source\ui\ui_scrns\ui_file.c"
			set_error_location(__FILE__, __LINE__, 0);
			error_printf("Invalid UI_MODULE for file operations (%d)", type);
			break;
	}
}

// FUNCTION: 0x4b3680
void file_set_texts(int title, int subtitle, int button)
{
	fn_set_ui_object_text_enum[file_title_text->type](file_title_text, title);
	fn_set_ui_object_text_enum[file_subtitle_text->type](file_subtitle_text, subtitle);
	fn_set_ui_object_text_enum[file_button1->type](file_button1, button);
}

// FUNCTION: 0x4b36d0
void file_show_message(wchar_t *text, int a, UI_OBJECT_NOTIFY_FUNCTION function)
{
	int type = get_gameflow_current_ui_module_type();

	activate_a_popup_box(text, a, function, 1);
	switch (type)
	{
		case UI_MODULE_FILE_AUTOSAVE:
		case UI_MODULE_FILE_SAVE:
			set_a_popup_box_title(get_text(0x2d7));
			break;
		case UI_MODULE_FILE_LOAD:
		case UI_MODULE_FILE_LOAD_AT_BOOTUP:
			set_a_popup_box_title(get_text(0x2d3));
			break;
		default:
#line 449 "\fr3\source\ui\ui_scrns\ui_file.c"
			set_error_location(__FILE__, __LINE__, 0);
			error_printf("Invalid UI_MODULE for file operations (%d)", type);
			break;
	}

	file_set_texts(0, 0, 0);
}

// FUNCTION: 0x4b3760
void file_button_select_function(UI_OBJECT *obj, int arg)
{
	file_start_operation();
}

// FUNCTION: 0x4b3770
void file_start_operation(void)
{
	get_gameflow_current_ui_module_type();
	file_do_operation();
}

// FUNCTION: 0x4b3790
void file_do_operation(void)
{
	int type = get_gameflow_current_ui_module_type();
	int port = 1;

	switch (type)
	{
		case UI_MODULE_FILE_AUTOSAVE:
		case UI_MODULE_FILE_SAVE:
			push_events(file_blank_events, "blank autosave events");
			file_save(type, port, 1, 0);
			break;
		case UI_MODULE_FILE_LOAD:
		case UI_MODULE_FILE_LOAD_AT_BOOTUP:
			file_load(type, port, 1, 0);
			restore_competition_database_pointers();
			break;
		default:
#line 558 "\fr3\source\ui\ui_scrns\ui_file.c"
			set_error_location(__FILE__, __LINE__, 0);
			error_printf("Invalid UI_MODULE for file operations (%d)", type);
			break;
	}
}

// FUNCTION: 0x4b3820
void file_load(int type, int port, int save_type, int save_index)
{
	int result;

	file_set_texts_for_module(1);
	result = load_game_data(port, save_type, save_index, 1);
	file_set_texts_for_module(0);
	if (result == 1)
	{
		ui_repaint();
		flip_screen();
		result = load_game_data(port, save_type, save_index, 0);
	}
	if (result >= 1)
		set_game_flow_ui_module_state(2);
	else
	{
		switch (result)
		{
			case 1:
#line 724 "\fr3\source\ui\ui_scrns\ui_file.c"
				set_error_location(__FILE__, __LINE__, 0);
				error_printf("TRUE case should already have been handled above (%d)", result);
				break;
			case -0x66:
				file_show_message(L"NOT_TRANSLATED: SERIOUS ERROR: no storage device to save to", 1, file_retry_function);
				set_a_popup_box_button_text(get_text(0x337), get_text(0x336));
				break;
			case -0x69:
			case -0x68:
			case -0x14:
			case 0:
				file_show_message(get_text(0x2d4), 0, file_load_failed_function);
				break;
			case -0x6e:
			case -0x67:
				if (type == UI_MODULE_FILE_LOAD_AT_BOOTUP)
				{
					if (save_get_free_blocks(port) >= calculate_save_game_memory_card_blocks_required(save_type) || result == -0x67)
					{
#line 788 "\fr3\source\ui\ui_scrns\ui_file.c"
						set_error_location(__FILE__, __LINE__, 0);
						debug_printf("No Save Data");
						set_game_flow_ui_module_state(2);
						set_save_game_error(0);
					}
					else
					{
						file_show_message(get_text_with_number(0x2d6, 0), 1, file_retry_function);
						set_a_popup_box_button_text(get_text(0x337), get_text(0x336));
						set_save_game_error(1);
					}
				}
				break;
			default:
#line 863 "\fr3\source\ui\ui_scrns\ui_file.c"
				set_error_location(__FILE__, __LINE__, 0);
				error_printf("Invalid result for loading (%d)", result);
				break;
		}
	}
}

// FUNCTION: 0x4b3a20
void file_save(int type, int port, int save_type, int save_index)
{
	int result;

	if (type == UI_MODULE_FILE_AUTOSAVE)
	{
		result = save_game_data(port, save_type, save_index, 1);
		if (result == 1)
		{
			memory_card_set_async_save(1);
			result = save_game_data(port, save_type, save_index, 0);
			memory_card_set_async_save(0);
			if (result == 1)
				trigger_save_indicator();
		}
	}
	else
	{
		file_set_texts_for_module(0);
		result = save_game_data(port, save_type, save_index, 1);
		if (result == 1)
		{
			memory_card_set_async_save(1);
			result = save_game_data(port, save_type, save_index, 0);
			memory_card_set_async_save(0);
			if (result == 1)
				trigger_save_indicator();
		}
	}
	set_save_game_error(0);
	switch (result)
	{
		case -0x6a:
			save_get_free_blocks(port);
			file_show_message(get_text_with_number(0x2d6, calculate_save_game_memory_card_blocks_required(save_type)), 1,
				file_retry_function);
			set_a_popup_box_button_text(get_text(0x337), get_text(0x336));
			set_save_game_error(1);
			break;
		case 1:
			set_gameflow_auto_save_required(0);
			set_gameflow_save_required(0);
			set_save_game_result_ok();
			set_game_flow_ui_module_state(2);
			break;
		case -0x69:
		case 0:
			file_show_message(get_text(0x2d5), 0, file_save_failed_function);
			break;
		case -0x67:
			file_show_message(L"NOT_TRANSLATED: SERIOUS ERROR: storage device is not formatted", 1, file_format_function);
			break;
		case -0x66:
			file_show_message(L"NOT_TRANSLATED: SERIOUS ERROR: storage device is not connected", 1, file_format_function);
			set_a_popup_box_button_text(get_text(0x337), get_text(0x336));
			break;
		case -0x68:
			break;
		default:
#line 1160 "\fr3\source\ui\ui_scrns\ui_file.c"
			set_error_location(__FILE__, __LINE__, 0);
			error_printf("Invalid result for saving (%d)", result);
			break;
	}
}

// FUNCTION: 0x4b3bc0
void file_load_failed_function(UI_OBJECT *obj, int arg)
{
	deactivate_a_popup_box();
	set_game_flow_ui_module_state(2);
}

// FUNCTION: 0x4b3bd0
void file_retry_function(UI_OBJECT *obj, int arg)
{
	int item = fn_get_ui_object_item_number[obj->type](obj);

	deactivate_a_popup_box();
	switch (item)
	{
		case 100:
			file_do_operation();
			break;
		case 101:
			file_finish();
			break;
		default:
			file_do_operation();
			break;
	}
}

// FUNCTION: 0x4b3c00
void file_save_failed_function(UI_OBJECT *obj, int arg)
{
	deactivate_a_popup_box();
	file_finish();
}

// FUNCTION: 0x4b3c10
void file_format_function(UI_OBJECT *obj, int arg)
{
#line 1400 "\fr3\source\ui\ui_scrns\ui_file.c"
	set_error_location(__FILE__, __LINE__, 0);
	error_printf("Format Operation not supported on this platform");
}

// FUNCTION: 0x4b3c40
void file_finish(void)
{
	set_game_flow_ui_module_state(2);
}

// FUNCTION: 0x4b3c50
void file_blank_events(void)
{
}
