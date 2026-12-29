/* The language of the game: the choice in Game Options, kept in language.txt next to the exe. English without that file.
   Original range 0x40c1c0-0x40c1d6; file name unknown, names are ours. */

#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <language.h>
#include <files.h>
#include <safestr.h>

#define LANGUAGE_FILENAME "language.txt"
#define DEFAULT_LANGUAGE 0

int system_language = DEFAULT_LANGUAGE;

/* The languages to choose from, in the order they are offered. FONTS\STANDARD has no Czech and no Russian letters, so those two have
   their own fonts. */
LANGUAGE languages[NUMBER_OF_SELECTABLE_LANGUAGES] =
{
	{0, "en", 0x83, L"CHANGE LANGUAGE", "standard", L"Legal IssuesRegular",
		L"FPS LIMIT", L"ANTI-ALIASING", L"TEXTURE FILTERING",
		{L"WINDOW", L"FULL SCREEN", L"BORDERLESS"},
		{L"SHADOWS", L"REFLECTIONS", L"DEPTH OF FIELD", L"HEAT HAZE", L"BLOOM", L"ROAD DETAIL", L"TREES"},
		{L"ORIGINAL", L"ENHANCED"}},
	{2, "fr", 0x84, L"CHANGER DE LANGUE", "standard", L"Legal IssuesRegular",
		L"LIMITE FPS", L"ANTICRENELAGE", L"FILTRAGE TEXTURES",
		{L"FENETRE", L"PLEIN ECRAN", L"SANS BORDURE"},
		{L"OMBRES", L"REFLETS", L"PROFONDEUR", L"BRUME DE CHALEUR", L"BLOOM", L"DETAIL ROUTE", L"ARBRES"},
		{L"ORIGINAL", L"AMELIORE"}},
	{3, "gr", 0x85, L"SPRACHE \x00c4NDERN", "standard", L"Legal IssuesRegular",
		L"FPS-LIMIT", L"KANTENGL\x00c4TTUNG", L"TEXTURFILTER",
		{L"FENSTER", L"VOLLBILD", L"RANDLOS"},
		{L"SCHATTEN", L"SPIEGELUNGEN", L"TIEFENSCH\x00c4RFE", L"HITZEFLIMMERN", L"BLOOM", L"STRASSENDETAILS", L"B\x00c4UME"},
		{L"ORIGINAL", L"VERBESSERT"}},
	{4, "it", 0x86, L"CAMBIA LINGUA", "standard", L"Legal IssuesRegular",
		L"LIMITE FPS", L"ANTI-ALIASING", L"FILTRO TEXTURE",
		{L"FINESTRA", L"SCHERMO INTERO", L"SENZA BORDI"},
		{L"OMBRE", L"RIFLESSI", L"PROFONDITA CAMPO", L"FOSCHIA DI CALORE", L"BLOOM", L"DETTAGLIO STRADA", L"ALBERI"},
		{L"ORIGINALE", L"MIGLIORATO"}},
	{5, "sp", 0x87, L"CAMBIAR IDIOMA", "standard", L"Legal IssuesRegular",
		L"L\x00cdMITE FPS", L"ANTIALIASING", L"FILTRO TEXTURAS",
		{L"VENTANA", L"PANTALLA COMPLETA", L"SIN BORDES"},
		{L"SOMBRAS", L"REFLEJOS", L"PROFUNDIDAD", L"BRUMA DE CALOR", L"BLOOM", L"DETALLE CARRETERA", L"\x00c1RBOLES"},
		{L"ORIGINAL", L"MEJORADO"}},
	{7, "cz", 0x88, L"ZM\x011aNIT JAZYK", "czech", L"MS UI Gothic",
		L"LIMIT FPS", L"VYHLAZOV\x00c1N\x00cd", L"FILTR TEXTUR",
		{L"OKNO", L"CEL\x00c1 OBRAZOVKA", L"BEZ OKRAJ\x016e"},
		{L"ST\x00cdNY", L"ODRAZY", L"HLOUBKA OSTROSTI", L"CHV\x011aN\x00cd VZDUCHU", L"Z\x00c1\x0158" L"E", L"DETAILY SILNICE", L"STROMY"},
		{L"P\x016eVODN\x00cd", L"VYLEP\x0160" L"EN\x00c9"}},
	{8, "ru", 0x8a, L"\x0421\x041c\x0415\x041d\x0418\x0422\x042c \x042f\x0417\x042b\x041a", "russia", L"ARIAL",
		L"\x041b\x0418\x041c\x0418\x0422 FPS", L"\x0421\x0413\x041b\x0410\x0416\x0418\x0412\x0410\x041d\x0418\x0415", L"\x0424\x0418\x041b\x042c\x0422\x0420 \x0422\x0415\x041a\x0421\x0422\x0423\x0420",
		{L"\x041e\x041a\x041d\x041e", L"\x041f\x041e\x041b\x041d\x042b\x0419 \x042d\x041a\x0420\x0410\x041d", L"\x0411\x0415\x0417 \x0420\x0410\x041c\x041a\x0418"},
		{L"\x0422\x0415\x041d\x0418", L"\x041e\x0422\x0420\x0410\x0416\x0415\x041d\x0418\x042f", L"\x0413\x041b\x0423\x0411\x0418\x041d\x0410 \x0420\x0415\x0417\x041a\x041e\x0421\x0422\x0418", L"\x041c\x0410\x0420\x0415\x0412\x041e", L"\x0421\x0412\x0415\x0427\x0415\x041d\x0418\x0415", L"\x0414\x0415\x0422\x0410\x041b\x0418 \x0414\x041e\x0420\x041e\x0413\x0418", L"\x0414\x0415\x0420\x0415\x0412\x042c\x042f"},
		{L"\x041e\x0420\x0418\x0413\x0418\x041d\x0410\x041b", L"\x0423\x041b\x0423\x0427\x0428\x0415\x041d\x041e"}}
};

// FUNCTION: 0x40c1c0
int initialise_language(void)
{
	char code[8];
	FILE *file = fopen(LANGUAGE_FILENAME, "r");
	int i;

	system_language = DEFAULT_LANGUAGE;
	if (!file)
		return system_language;
	if (fscanf(file, "%7s", code) == 1)
	{
		char directory[32];

		for (i = 0; i < NUMBER_OF_SELECTABLE_LANGUAGES; i++)
		{
			if (!stricmp(code, languages[i].code) && get_font_directory(&languages[i], directory, sizeof(directory)))
				system_language = languages[i].language;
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

	for (i = 0; i < NUMBER_OF_SELECTABLE_LANGUAGES; i++)
	{
		if (languages[i].language == language)
			return i;
	}

	return 0;
}
