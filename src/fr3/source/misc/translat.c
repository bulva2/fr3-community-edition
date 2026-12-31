/* \fr3\source\misc\translat.c: the language database, the game's text by text type. Original range 0x4f9660-0x4f9b66.
   Names from FR2's fr2/source/misc/translat.c; the allocation functions are FR3's, named by us. */

#include <string.h>
#include <debug.h>
#include <gamepool.h>
#include <safemem.h>
#include <safestr.h>
#include <wstring.h>
#include <mfile.h>
#include <file_tag.h>
#include <ui_sys.h>
#include <language.h>
#include <gamefile.h>

#define TRANSLATION_MEMORY_POOL 69
#define NUMBER_OF_TEXT_TYPES 1649
#define LANGUAGE_DATABASE_INITIAL_SIZE 0x20000
#define MAX_TEXT_LENGTH 0x2000

static void initialise_language_file(void);
void set_current_language(int language);
int get_current_language(void);
char *get_current_language_filename(int language_index);

static wchar_t *language_database = 0;
static int language_database_capacity = 0;
static volatile int language_database_initialised = 0;
extern wchar_t *text_enum_names[NUMBER_OF_TEXT_TYPES];

static wchar_t insert_name_string[MAX_TEXT_LENGTH];
static wchar_t insert_number_string[MAX_TEXT_LENGTH];
static int current_language;
static wchar_t *text_array[NUMBER_OF_TEXT_TYPES];

// FUNCTION: 0x4f9660
void allocate_language_database(void)
{
	language_database_capacity = LANGUAGE_DATABASE_INITIAL_SIZE;
	language_database = safe_malloc_aligned_memory(get_game_memory_pool(TRANSLATION_MEMORY_POOL),
		language_database_capacity * sizeof(wchar_t), 0);
}

// FUNCTION: 0x4f9680
void free_language_database(void)
{
	if (language_database)
		safe_free(get_game_memory_pool(TRANSLATION_MEMORY_POOL), language_database);
	language_database = 0;
	language_database_capacity = 0;
}

// FUNCTION: 0x4f96a0
void initialise_language_database(int language)
{
	int found = 0;
	int i;

	scan_available_languages();
	set_ui_system_text_array(text_array, text_enum_names, NUMBER_OF_TEXT_TYPES);
	set_current_language(language);
	for (i = 0; i < number_of_selectable_languages; i++)
	{
		if (languages[i].language == get_current_language())
		{
			found = 1;
			break;
		}
	}
	if (!found)
		set_current_language(initialise_language());
	initialise_language_file();
	language_database_initialised = 1;
}

// FUNCTION: 0x4f9710
static void initialise_language_file(void)
{
	int i;
	char *filename;
	TAG_MEMORY_FILE file_ptr;
	wchar_t *text;

	for (i = 0; i < NUMBER_OF_TEXT_TYPES; i++)
		text_array[i] = 0;

	filename = get_current_language_filename(get_current_language());
	file_ptr.file = game_memory_file_open(TRANSLATION_MEMORY_POOL, filename);
	text = safe_malloc_aligned_memory(get_game_memory_pool(TRANSLATION_MEMORY_POOL), MAX_TEXT_LENGTH * sizeof(wchar_t), 0);
	if (file_ptr.file)
	{
		wchar_t *database;
		int used;
		int needed = file_ptr.file->length + 0x4000;

		if (needed < LANGUAGE_DATABASE_INITIAL_SIZE)
			needed = LANGUAGE_DATABASE_INITIAL_SIZE;
		if (needed > language_database_capacity)
		{
			if (language_database)
				safe_free(get_game_memory_pool(TRANSLATION_MEMORY_POOL), language_database);
			language_database_capacity = needed;
			language_database = safe_malloc_aligned_memory(get_game_memory_pool(TRANSLATION_MEMORY_POOL),
				language_database_capacity * sizeof(wchar_t), 0);
		}

		memset(language_database, 0, language_database_capacity * sizeof(wchar_t));
		used = 0;
		database = language_database;

		while (1)
		{
			int length;
			int type;

			if (get_next_unicode_file_string(text, MAX_TEXT_LENGTH, &file_ptr, 1) <= 0)
				break;
			type = get_enum_from_unicode_string(text, text_enum_names, NUMBER_OF_TEXT_TYPES);
			length = get_next_unicode_file_string(text, MAX_TEXT_LENGTH, &file_ptr, 0);
			if (length <= 0)
				break;
			if (!(length + used < language_database_capacity))
			{
				int new_cap = language_database_capacity * 2 + length;
				wchar_t *new_db = safe_malloc_aligned_memory(get_game_memory_pool(TRANSLATION_MEMORY_POOL),
					new_cap * sizeof(wchar_t), 0);
				int j;

				memset(new_db, 0, new_cap * sizeof(wchar_t));
				memcpy(new_db, language_database, used * sizeof(wchar_t));
				for (j = 0; j < NUMBER_OF_TEXT_TYPES; j++)
				{
					if (text_array[j])
						text_array[j] = new_db + (text_array[j] - language_database);
				}
				safe_free(get_game_memory_pool(TRANSLATION_MEMORY_POOL), language_database);
				language_database = new_db;
				language_database_capacity = new_cap;
				database = language_database + used;
			}
			safe_wcscpy(database, length, text);
			text_array[type] = database;
			database += length;
			used += length;
		}

		game_memory_file_close(TRANSLATION_MEMORY_POOL, file_ptr.file);
	}
	else
	{
#line 322 "\fr3\source\misc\translat.c"
		set_error_location(__FILE__, __LINE__, 0); error_printf("Cannot Open Language File %s", filename);
	}
	safe_free(get_game_memory_pool(TRANSLATION_MEMORY_POOL), text);
}

// FUNCTION: 0x4f9870
void deinitialise_language_database(void)
{
	int i;

	language_database_initialised = 0;

	for (i = 0; i < NUMBER_OF_TEXT_TYPES; i++)
		text_array[i] = 0;
}

// FUNCTION: 0x4f98a0
wchar_t *get_text(int type)
{
	char text_type_name[64];

	if (!text_array[type] && type)
	{
		wchar_to_char(text_type_name, text_enum_names[type]);
#line 371 "\fr3\source\misc\translat.c"
		set_error_location(__FILE__, __LINE__, 0); error_printf("No text present for text_type %d:%s", type, text_type_name);
	}
	return text_array[type];
}

// FUNCTION: 0x4f9910
char *get_current_language_filename(int language_index)
{
	int idx = get_language_index(language_index);

	return languages[idx].filename;
}

// FUNCTION: 0x4f9970
wchar_t *get_text_with_number(int type, int number)
{
	wchar_t line[MAX_TEXT_LENGTH];
	wchar_t number_text[64];
	wchar_t *start;
	int number_identifier_length;

	safe_swprintf(number_text, 64, L"%d", number);
	safe_wcscpy(insert_number_string, MAX_TEXT_LENGTH, get_text(type));
	start = wcsstr(insert_number_string, L"(NUMBER)");
	number_identifier_length = wcslen(L"(NUMBER)");

	while (start)
	{
		int offset = start - insert_number_string;

		wcsncpy(line, insert_number_string, offset);
		line[offset] = 0;
		safe_wcscat(line, MAX_TEXT_LENGTH, number_text);
		safe_wcscat(line, MAX_TEXT_LENGTH, start + number_identifier_length);
		safe_wcscpy(insert_number_string, MAX_TEXT_LENGTH, line);
		start = wcsstr(insert_number_string, L"(NUMBER)");
	}

	return insert_number_string;
}

// FUNCTION: 0x4f9a60
wchar_t *get_text_with_name(int type, wchar_t *name)
{
	wchar_t line[MAX_TEXT_LENGTH];
	wchar_t *start;
	int number_identifier_length;

	safe_wcscpy(insert_name_string, MAX_TEXT_LENGTH, get_text(type));
	start = wcsstr(insert_name_string, L"(NAME)");
	number_identifier_length = wcslen(L"(NAME)");

	while (start)
	{
		int offset = start - insert_name_string;

		wcsncpy(line, insert_name_string, offset);
		line[offset] = 0;
		safe_wcscat(line, MAX_TEXT_LENGTH, name);
		safe_wcscat(line, MAX_TEXT_LENGTH, start + number_identifier_length);
		safe_wcscpy(insert_name_string, MAX_TEXT_LENGTH, line);
		start = wcsstr(insert_name_string, L"(NAME)");
	}

	return insert_name_string;
}

// FUNCTION: 0x4f9b40
void set_current_language(int language)
{
	current_language = language;
}

// FUNCTION: 0x4f9b50
int get_current_language(void)
{
	return current_language;
}

// FUNCTION: 0x4f9b60
int get_language_database_initialised(void)
{
	return language_database_initialised;
}
