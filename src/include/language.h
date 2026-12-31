/* language.c: dynamic language discovery and selection. Header name is ours. */
#ifndef LANGUAGE_H
#define LANGUAGE_H

#include <stddef.h>

#define MAX_SELECTABLE_LANGUAGES 64

typedef struct
{
	int language;					/* numeric language id (0=en, 1=us, 2=fr, 3=gr, 4=it, 5=sp, 6=jp, 7=cz, 8=ru, 9+=custom) */
	char *code;						/* in language.txt */
	int name;						/* text type of its name, or 0 to use display_name */
	wchar_t *change_text;			/* "Change language" */
	char *font_directory;
	wchar_t *font_name;
	wchar_t *frame_rate_text;		/* "FPS limit" */
	wchar_t *antialiasing_text;
	wchar_t *filtering_text;		/* "Texture filtering" */
	wchar_t *window_texts[3];		/* window, full screen, borderless: DISPLAY_... - 1 */
	wchar_t *effect_texts[7];	/* in the order of the bits GRAPHICS_OPTION_... */
	wchar_t *detail_texts[2];	/* original, enhanced */
	char filename[64];				/* e.g. "language\\tlate_en.dat" */
	char code_buf[16];
	char font_dir_buf[32];
	wchar_t display_name[32];
} LANGUAGE;

extern int system_language;
extern int number_of_selectable_languages;
extern LANGUAGE languages[MAX_SELECTABLE_LANGUAGES];

extern void scan_available_languages(void);
extern int initialise_language(void);
extern void set_system_language(int language);
extern int get_language_index(int language);
extern int get_font_directory(LANGUAGE *language, char *directory, int size);

#endif
