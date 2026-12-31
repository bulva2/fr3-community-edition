/* \modules5\sound\pc\mus.c: the music. Banks of WMA tracks, listed in an .MPC file and played by wma.c. */

#include <string.h>
#include <windows.h>
#include <memalloc.h>
#include <safestr.h>
#include <files.h>
#include <debug.h>
#include <winmain.h>
#include <soundsys.h>
#include <sndbank.h>
#include <wma.h>

void deinitialise_music_system(void);

MEMORY_POOL music_system_memory_pool = NO_MEMORY_POOL;
float music_system_master_volume = 1.0f;

int music_system_active;

// FUNCTION: 0x475620
void initialise_music_system(void)
{
	if (!music_system_active)
		return;
	music_system_memory_pool = create_memory_pool("Music System");
	if (!get_sound_system_active())
	{
		music_system_active = 0;
		return;
	}
	initialise_wma_system();
	add_shutdown_function(deinitialise_music_system);
}

// FUNCTION: 0x475660
void deinitialise_music_system(void)
{
	if (!music_system_active)
		return;
	deinitialise_wma_system();
	music_system_active = 0;
}

/* Priority of music extensions: higher wins when the same track stem exists in multiple formats
   (some copies of the game ship every track as both .wav and .wma). */
static int music_extension_priority(const char *filename)
{
	const char *dot = strrchr(filename, '.');

	if (!dot)
		return 0;
	if (!stricmp(dot, ".wma"))
		return 3;
	if (!stricmp(dot, ".mp3"))
		return 2;
#ifndef __linux__
	if (!stricmp(dot, ".wav"))
		return 1;
#endif
	return 0;
}

static void extract_music_stem(const char *filename, char *stem, size_t stem_size)
{
	const char *dot = strrchr(filename, '.');
	size_t stem_len = dot ? (size_t)(dot - filename) : strlen(filename);

	if (stem_len >= stem_size)
		stem_len = stem_size - 1;
	memcpy(stem, filename, stem_len);
	stem[stem_len] = '\0';
}

// FUNCTION: 0x475680
SOUND_BANK load_music_bank_file(char *directory, char *name)
{
	char pattern[SOUND_FILENAME_LENGTH];
	WIN32_FIND_DATAA fd;
	HANDLE h;
	int number_of_tracks = 0;
	SOUND_BANK bank;

	if (!music_system_active)
		return invalid_sound_bank;

	safe_sprintf(pattern, sizeof(pattern), "%s\\*.*", directory);
	h = FindFirstFileA(pattern, &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && music_extension_priority(fd.cFileName) > 0)
				number_of_tracks++;
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}

	if (number_of_tracks <= 0)
		return invalid_sound_bank;

	bank = create_music_bank(number_of_tracks);
	h = FindFirstFileA(pattern, &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		int added = 0;

		do
		{
			int prio = !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? music_extension_priority(fd.cFileName) : 0;

			if (prio > 0)
			{
				char stem[SOUND_NAME_LENGTH];
				int count = 0;
				SOUND_MUSIC *existing = get_bank_music(bank, &count);
				int i;
				int found = -1;

				extract_music_stem(fd.cFileName, stem, sizeof(stem));
				for (i = 0; i < count; i++)
				{
					if (!stricmp(existing[i].name, stem))
					{
						found = i;
						break;
					}
				}
				if (found >= 0)
				{
					if (prio > music_extension_priority(existing[found].filename))
						safe_sprintf(existing[found].filename, sizeof(existing[found].filename), "%s\\%s", directory, fd.cFileName);
				}
				else if (added < number_of_tracks)
				{
					SOUND_MUSIC *track = add_music_to_bank(bank);

					safe_strcpy(track->name, sizeof(track->name), stem);
					safe_sprintf(track->filename, sizeof(track->filename), "%s\\%s", directory, fd.cFileName);
					added++;
				}
			}
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}

	return bank;
}

// FUNCTION: 0x4757d0
int get_number_of_music_tracks(SOUND_BANK bank)
{
	int number_of_tracks;

	get_bank_music(bank, &number_of_tracks);
	return number_of_tracks;
}

// FUNCTION: 0x4757f0
SOUND_ID find_music_track(SOUND_BANK bank, char *name)
{
	int number_of_tracks;
	SOUND_MUSIC *music = get_bank_music(bank, &number_of_tracks);
	int loop;

	for (loop = 0; loop < number_of_tracks; loop++)
	{
		if (strcmp(name, music[loop].name) == 0)
		{
			SOUND_ID track;

			track.type = bank.type;
			track.stamp = bank.stamp;
			track.bank = bank.index;
			track.index = loop;
			return track;
		}
	}

	return invalid_sound_id;
}

// FUNCTION: 0x4758c0
SOUND_ID get_music_track(SOUND_BANK bank, int index)
{
	int number_of_tracks;
	SOUND_ID track;

	get_bank_music(bank, &number_of_tracks);
	track.type = bank.type;
	track.stamp = bank.stamp;
	track.bank = bank.index;
	track.index = index;
	return track;
}

// FUNCTION: 0x475930
int play_music_track(SOUND_ID track)
{
	if (!music_system_active)
		return 0;
	play_wma_file(get_music(track)->filename);
	return 1;
}

// FUNCTION: 0x475950
int stop_music_track(void)
{
	if (!music_system_active)
		return 0;
	stop_wma_file();
	return 1;
}

// FUNCTION: 0x475970
int pause_music_track(void)
{
	if (!music_system_active)
		return 0;
	pause_wma_file();
	return 1;
}

// FUNCTION: 0x475990
int resume_music_track(void)
{
	if (!music_system_active)
		return 0;
	resume_wma_file();
	return 1;
}

// FUNCTION: 0x4759b0
int get_music_track_playing(void)
{
	if (!music_system_active)
		return 0;
	return get_wma_file_playing();
}

// FUNCTION: 0x4759c0
void register_music_finished_callback_function(void (*function)(void))
{
	if (!music_system_active)
		return;
	register_wma_finished_callback_function(function);
}

// FUNCTION: 0x4759d0
int update_music_system(void)
{
	update_wma_system();
	return 1;
}

// FUNCTION: 0x4759e0
void set_sound_system_music_master_volume(float volume)
{
	music_system_master_volume = volume;
	if (!music_system_active)
		return;
	set_wma_volume(volume);
}

// FUNCTION: 0x475a10
float get_sound_system_music_master_volume(void)
{
	return music_system_master_volume;
}
