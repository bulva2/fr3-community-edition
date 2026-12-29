/* language.c: language selection. Header name is ours. */
#ifndef LANGUAGE_H
#define LANGUAGE_H

#include <stddef.h>

#define NUMBER_OF_SELECTABLE_LANGUAGES 7

typedef struct
{
	int language;					/* as in language_filename_table (translat.c) */
	char *code;						/* in language.txt */
	int name;						/* text type of its name, which every font can draw */
	wchar_t *change_text;		/* "Change language" */
	char *font_directory;
	wchar_t *font_name;
	wchar_t *frame_rate_text;	/* "FPS limit" */
	wchar_t *antialiasing_text;
	wchar_t *filtering_text;	/* "Texture filtering" */
	wchar_t *window_texts[3];	/* window, full screen, borderless: DISPLAY_... - 1 */
	wchar_t *effect_texts[7];	/* in the order of the bits GRAPHICS_OPTION_... */
	wchar_t *detail_texts[2];	/* original, enhanced */
} LANGUAGE;

extern int system_language;
extern LANGUAGE languages[NUMBER_OF_SELECTABLE_LANGUAGES];

extern int initialise_language(void);
extern void set_system_language(int language);
extern int get_language_index(int language);
extern int get_font_directory(LANGUAGE *language, char *directory, int size);

#endif
