/* The language of the game: dynamically scans language\tlate_*.dat files, keeps the choice in language.txt next to the exe.
   Original range 0x40c1c0-0x40c1d6; file name unknown, names are ours. */

#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#include <windows.h>
#include <language.h>
#include <files.h>
#include <safestr.h>

#define LANGUAGE_FILENAME "language.txt"
#define DEFAULT_LANGUAGE 0

typedef struct
{
	int language;
	const char *code;
	int name;
	const wchar_t *display_name;
	const wchar_t *change_text;
	const char *font_directory;
	const wchar_t *font_name;
	const wchar_t *frame_rate_text;
	const wchar_t *antialiasing_text;
	const wchar_t *filtering_text;
	const wchar_t *window_texts[3];
} KNOWN_LANGUAGE;

static const KNOWN_LANGUAGE known_languages[] =
{
	{0, "en", 0x83, L"ENGLISH", L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}},
	{1, "us", 0, L"ENGLISH (US)", L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}},
	{2, "fr", 0x84, L"FRANCAIS", L"CHANGER DE LANGUE", "standard", L"Legal IssuesRegular",
		L"LIMITE FPS", L"ANTICRENELAGE", L"FILTRAGE TEXTURES",
		{L"FENETRE", L"PLEIN ECRAN", L"SANS BORDURE"}},
	{3, "gr", 0x85, L"DEUTSCH", L"SPRACHE \x00c4NDERN", "standard", L"Legal IssuesRegular",
		L"FPS-LIMIT", L"KANTENGL\x00c4TTUNG", L"TEXTURFILTER",
		{L"FENSTER", L"VOLLBILD", L"RANDLOS"}},
	{4, "it", 0x86, L"ITALIANO", L"CAMBIA LINGUA", "standard", L"Legal IssuesRegular",
		L"LIMITE FPS", L"ANTI-ALIASING", L"FILTRO TEXTURE",
		{L"FINESTRA", L"SCHERMO INTERO", L"SENZA BORDI"}},
	{5, "sp", 0x87, L"ESPANOL", L"CAMBIAR IDIOMA", "standard", L"Legal IssuesRegular",
		L"L\x00cdMITE FPS", L"ANTIALIASING", L"FILTRO TEXTURAS",
		{L"VENTANA", L"PANTALLA COMPLETA", L"SIN BORDES"}},
	{6, "jp", 0, L"JAPANESE", L"CHANGE LANGUAGE", "standard", L"MS UI Gothic",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}},
	{7, "cz", 0x88, L"CESKY", L"ZM\x011aNIT JAZYK", "czech", L"MS UI Gothic",
		L"LIMIT FPS", L"VYHLAZOV\x00c1N\x00cd", L"FILTR TEXTUR",
		{L"OKNO", L"CEL\x00c1 OBRAZOVKA", L"BEZ OKRAJ\x016e"}},
	{8, "ru", 0x8a, L"\x0420\x0423\x0421\x0421\x041a\x0418\x0419", L"\x0421\x041c\x0415\x041d\x0418\x0422\x042c \x042f\x0417\x042b\x041a", "russia", L"ARIAL",
		L"\x041b\x0418\x041c\x0418\x0422 FPS", L"\x0421\x0413\x041b\x0410\x0416\x0418\x0412\x0410\x041d\x0418\x0415", L"\x0424\x0418\x041b\x042c\x0422\x0420 \x0422\x0415\x041a\x0421\x0422\x0423\x0420",
		{L"\x041e\x041a\x041d\x041e", L"\x041f\x041e\x041b\x041d\x042b\x0419 \x042d\x041a\x0420\x0410\x041d", L"\x0411\x0415\x0417 \x0420\x0410\x041c\x041a\x0418"}},
	{9, "pl", 0, L"POLSKI", L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}},
	{10, "hn", 0, L"MAGYAR", L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}},
	{11, "rm", 0, L"ROMANA", L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}},
	{12, "tk", 0, L"TURKCE", L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"}}
};

int system_language = DEFAULT_LANGUAGE;
int number_of_selectable_languages = 0;
LANGUAGE languages[MAX_SELECTABLE_LANGUAGES];
static int languages_scanned = 0;

static const KNOWN_LANGUAGE *find_known_language(const char *code)
{
	int i;
	int count = (int)(sizeof(known_languages) / sizeof(known_languages[0]));

	for (i = 0; i < count; i++)
	{
		if (!stricmp(code, known_languages[i].code))
			return &known_languages[i];
	}
	return NULL;
}

static void add_scanned_language(const char *code, const char *filename, int *next_custom_id)
{
	LANGUAGE *dst;
	const KNOWN_LANGUAGE *known;
	char custom_font_check[64];
	int i;

	if (number_of_selectable_languages >= MAX_SELECTABLE_LANGUAGES)
		return;
	for (i = 0; i < number_of_selectable_languages; i++)
	{
		if (!stricmp(languages[i].code_buf, code))
			return;
	}

	dst = &languages[number_of_selectable_languages++];
	memset(dst, 0, sizeof(*dst));
	safe_strcpy(dst->code_buf, sizeof(dst->code_buf), (char *)code);
	dst->code = dst->code_buf;
	safe_sprintf(dst->filename, sizeof(dst->filename), "language\\%s", filename);

	known = find_known_language(code);
	if (known)
	{
		dst->language = known->language;
		dst->name = known->name;
		dst->change_text = (wchar_t *)known->change_text;
		safe_strcpy(dst->font_dir_buf, sizeof(dst->font_dir_buf), (char *)known->font_directory);
		dst->font_directory = dst->font_dir_buf;
		dst->font_name = (wchar_t *)known->font_name;
		dst->frame_rate_text = (wchar_t *)known->frame_rate_text;
		dst->antialiasing_text = (wchar_t *)known->antialiasing_text;
		dst->filtering_text = (wchar_t *)known->filtering_text;
		dst->window_texts[0] = (wchar_t *)known->window_texts[0];
		dst->window_texts[1] = (wchar_t *)known->window_texts[1];
		dst->window_texts[2] = (wchar_t *)known->window_texts[2];
		for (i = 0; i < 31 && code[i]; i++)
			dst->display_name[i] = (wchar_t)toupper((unsigned char)code[i]);
		dst->display_name[i] = 0;
	}
	else
	{
		dst->language = (*next_custom_id)++;
		dst->name = 0;
		dst->change_text = L"CHANGE LANGUAGE";
		safe_sprintf(custom_font_check, sizeof(custom_font_check), "fonts\\%s\\fontbase.dat", code);
		if (file_exists(custom_font_check))
			safe_strcpy(dst->font_dir_buf, sizeof(dst->font_dir_buf), (char *)code);
		else
			safe_strcpy(dst->font_dir_buf, sizeof(dst->font_dir_buf), "standard");
		dst->font_directory = dst->font_dir_buf;
		dst->font_name = L"Legal IssuesRegular";
		dst->frame_rate_text = L"FPS LIMIT";
		dst->antialiasing_text = L"ANTI-ALIASING";
		dst->filtering_text = L"TEXTURE FILTERING";
		dst->window_texts[0] = L"WINDOW";
		dst->window_texts[1] = L"FULL SCREEN";
		dst->window_texts[2] = L"BORDERLESS";
		for (i = 0; i < 31 && code[i]; i++)
			dst->display_name[i] = (wchar_t)toupper((unsigned char)code[i]);
		dst->display_name[i] = 0;
	}
}

void scan_available_languages(void)
{
	WIN32_FIND_DATAA fd;
	HANDLE h;
	int next_custom_id = 100;
	int i;

	if (languages_scanned)
		return;
	languages_scanned = 1;
	number_of_selectable_languages = 0;

	/* Put English first if present */
	if (file_exists("language\\tlate_en.dat"))
		add_scanned_language("en", "tlate_en.dat", &next_custom_id);

	h = FindFirstFileA("language\\tlate_*.dat", &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			const char *name = fd.cFileName;
			size_t len = strlen(name);

			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && len > 10)
			{
				char code[16];
				size_t code_len = len - 10; /* strip "tlate_" (6) and ".dat" (4) */

				if (code_len > 0 && code_len < sizeof(code))
				{
					size_t j;

					for (j = 0; j < code_len; j++)
						code[j] = (char)tolower((unsigned char)name[6 + j]);
					code[code_len] = '\0';
					add_scanned_language(code, name, &next_custom_id);
				}
			}
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}

	/* Fallback if language folder wasn't found during scan */
	if (number_of_selectable_languages == 0)
	{
		for (i = 0; i < (int)(sizeof(known_languages) / sizeof(known_languages[0])); i++)
		{
			char fn[32];

			safe_sprintf(fn, sizeof(fn), "tlate_%s.dat", known_languages[i].code);
			add_scanned_language(known_languages[i].code, fn, &next_custom_id);
		}
	}
}

// FUNCTION: 0x40c1c0
int initialise_language(void)
{
	char code[16];
	FILE *file;
	int i;

	scan_available_languages();
	system_language = (number_of_selectable_languages > 0) ? languages[0].language : DEFAULT_LANGUAGE;
	file = fopen(LANGUAGE_FILENAME, "r");
	if (!file)
		return system_language;
	if (fscanf(file, "%15s", code) == 1)
	{
		char directory[32];

		for (i = 0; i < number_of_selectable_languages; i++)
		{
			if (!stricmp(code, languages[i].code) && get_font_directory(&languages[i], directory, sizeof(directory)))
			{
				system_language = languages[i].language;
				break;
			}
		}
	}
	fclose(file);
	return system_language;
}

/* The folder with the language's fonts. Czech copies of the game have a folder for each set, the others have the standard fonts in FONTS itself.
   Returns 0 if this copy doesn't have them. */
int get_font_directory(LANGUAGE *language, char *directory, int size)
{
	char filename[64];

	safe_sprintf(directory, size, "fonts\\%s", language->font_directory);
	safe_sprintf(filename, sizeof(filename), "%s\\fontbase.dat", directory);
	if (file_exists(filename))
		return 1;
	safe_strcpy(directory, size, "fonts");
	return !strcmp(language->font_directory, "standard") && file_exists("fonts\\fontbase.dat");
}

/* Without the file (a folder that can't be written to) the choice only lasts until the game is closed. */
void set_system_language(int language)
{
	FILE *file;

	scan_available_languages();
	system_language = language;
	file = fopen(LANGUAGE_FILENAME, "w");
	if (!file)
		return;
	fprintf(file, "%s\n", languages[get_language_index(language)].code);
	fclose(file);
}

/* The language's place in languages[]. */
int get_language_index(int language)
{
	int i;

	scan_available_languages();
	for (i = 0; i < number_of_selectable_languages; i++)
	{
		if (languages[i].language == language)
			return i;
	}

	return 0;
}
