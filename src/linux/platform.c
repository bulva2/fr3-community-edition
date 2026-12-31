/* The parts of Windows the game needs, on Linux and SDL 3: the window and its messages, files, threads and time. Input is in input.c.
   All of SDL's window functions run in the main thread, which waits in GetMessageA; the game itself runs in a second one. */
#include <windows.h>
#include <winbase.h>
#include <winreg.h>
#include <SDL3/SDL.h>
#include <dirent.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <iconv.h>
#include <malloc.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include "platform.h"

#ifndef FNM_CASEFOLD		/* x64.h has included the headers without GNU's additions */
#define FNM_CASEFOLD (1 << 4)
#endif

#undef unlink
#undef fopen

#define STACK_SIZE (8 << 20)
#define TICKS_1601 116444736000000000ll		/* Windows' file times are 100 ns since 1601 */

extern char *linux_path(char *path, const char *name);
extern int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command_line, int show);

typedef struct
{
	enum { A_FILE, A_THREAD, ANOTHER } kind;
	int file;
	pthread_t thread;
	char name[1024];
} OBJECT;

typedef struct
{
	DIR *directory;
	char path[1024];
	char pattern[256];
} SEARCH;

typedef struct { void (*function)(void *); void *data; } CALL;

SDL_Window *linux_window;
static char command_line[1024];
static WNDPROC window_procedure;
static int window_style;
static char desktop;		/* its address stands for the desktop's window */

/* the main thread */

void linux_in_main_thread(void (*function)(void *), void *data)
{
	if (SDL_IsMainThread())
		function(data);
	else
		SDL_RunOnMainThread(function, data, true);
}

typedef struct { UINT msg; WPARAM wparam; LPARAM lparam; LRESULT result; } MESSAGE;

static void send_message(void *data)
{
	MESSAGE *message = data;

	message->result = window_procedure(linux_window, message->msg, message->wparam, message->lparam);
}

LRESULT WINAPI SendMessageA(HWND window, UINT msg, WPARAM wparam, LPARAM lparam)
{
	MESSAGE message = {msg, wparam, lparam};

	linux_in_main_thread(send_message, &message);
	return message.result;
}

BOOL WINAPI PostMessageA(HWND window, UINT msg, WPARAM wparam, LPARAM lparam)
{
	SDL_Event event = {SDL_EVENT_USER};

	event.user.code = msg;
	event.user.data1 = (void *)wparam;
	event.user.data2 = (void *)lparam;
	return SDL_PushEvent(&event);
}

void WINAPI PostQuitMessage(int code)
{
	PostMessageA(NULL, WM_QUIT, code, 0);
}

static void type_text(const char *text)
{
	static iconv_t converter;
	char out[64];
	char *in = (char *)text, *to = out, *p;
	size_t left = strlen(text), space = sizeof(out);

	/* ponytail: always the Central European characters, as the Czech Windows has; the game's language could choose */
	if (!converter)
		converter = iconv_open("CP1250", "UTF-8");
	if (converter == (iconv_t)-1)
		return;
	iconv(converter, &in, &left, &to, &space);

	for (p = out; p < to; p++)
		PostMessageA(NULL, WM_CHAR, (unsigned char)*p, 0);
}

BOOL WINAPI GetMessageA(MSG *msg, HWND window, UINT first, UINT last)
{
	SDL_Event event;

	while (1)
	{
		memset(msg, 0, sizeof(*msg));
		msg->hwnd = linux_window;
		if (!SDL_WaitEvent(&event))
			continue;
		linux_input_event(&event);

		switch (event.type)
		{
			case SDL_EVENT_USER:
				msg->message = event.user.code;
				msg->wParam = (WPARAM)event.user.data1;
				msg->lParam = (LPARAM)event.user.data2;
				return msg->message != WM_QUIT;
			case SDL_EVENT_QUIT:
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				msg->message = WM_CLOSE;
				return 1;
			case SDL_EVENT_WINDOW_MOVED:
				msg->message = WM_MOVE;
				return 1;
			case SDL_EVENT_WINDOW_FOCUS_GAINED:
			case SDL_EVENT_WINDOW_FOCUS_LOST:
				msg->wParam = event.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
				PostMessageA(NULL, WM_ACTIVATEAPP, msg->wParam, 0);
				msg->message = WM_ACTIVATE;
				return 1;
			case SDL_EVENT_TEXT_INPUT:
				type_text(event.text.text);
				break;
			case SDL_EVENT_KEY_DOWN:
				if (event.key.key == SDLK_BACKSPACE || event.key.key == SDLK_RETURN || event.key.key == SDLK_ESCAPE || event.key.key == SDLK_TAB)
				{
					msg->message = WM_CHAR;
					msg->wParam = event.key.key;
					return 1;
				}
				break;
		}
	}
}

BOOL WINAPI TranslateMessage(const MSG *msg)
{
	return 0;
}

LRESULT WINAPI DispatchMessageA(const MSG *msg)
{
	return window_procedure(msg->hwnd, msg->message, msg->wParam, msg->lParam);
}

LRESULT WINAPI DefWindowProcA(HWND window, UINT msg, WPARAM wparam, LPARAM lparam)
{
	return 0;
}

/* the window */

WORD WINAPI RegisterClassA(const WNDCLASSA *window_class)
{
	window_procedure = window_class->lpfnWndProc;
	return 1;
}

HWND WINAPI CreateWindowExA(DWORD ex_style, LPCSTR class_name, LPCSTR name, DWORD style, int x, int y, int width, int height, HWND parent, HMENU menu,
	HINSTANCE instance, LPVOID param)
{
	window_style = style;
	SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");		/* no title bar on GNOME's Wayland; SDL_VIDEO_DRIVER=wayland still chooses it */
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD | SDL_INIT_HAPTIC)
		|| !(linux_window = SDL_CreateWindow(name, 640, 480, SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY)))
	{
		MessageBoxA(NULL, SDL_GetError(), "FR3", 0);
		return NULL;
	}
	SDL_StartTextInput(linux_window);
	return linux_window;
}

LONG WINAPI GetWindowLongA(HWND window, int index)
{
	return index == -16 ? window_style : 0;
}

LONG WINAPI SetWindowLongA(HWND window, int index, LONG value)
{
	LONG old = window_style;

	window_style = value;
	return old;
}

typedef struct { int width, height, rate; } SIZE_AND_RATE;

/* A window with a caption gets the size; one without covers the desktop. Linux may refuse to move windows, so SDL's centre stays. */
static void set_window(void *data)
{
	SIZE_AND_RATE *size = data;

	if (window_style & WS_CAPTION)
	{
		float density = SDL_GetWindowPixelDensity(linux_window);

		SDL_SetWindowFullscreen(linux_window, false);
		SDL_SetWindowSize(linux_window, size->width / density, size->height / density);
		SDL_SetWindowPosition(linux_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	}
	else
	{
		SDL_SetWindowFullscreenMode(linux_window, NULL);
		SDL_SetWindowFullscreen(linux_window, true);
	}
	SDL_SyncWindow(linux_window);
}

BOOL WINAPI SetWindowPos(HWND window, HWND after, int x, int y, int width, int height, UINT flags)
{
	SIZE_AND_RATE size = {width, height};

	if (!(flags & 1))
		linux_in_main_thread(set_window, &size);
	return 1;
}

static void set_screen_mode(void *data)
{
	SIZE_AND_RATE *size = data;
	SDL_DisplayMode mode;

	if (SDL_GetClosestFullscreenDisplayMode(SDL_GetDisplayForWindow(linux_window), size->width, size->height, size->rate, true, &mode))
		SDL_SetWindowFullscreenMode(linux_window, &mode);
	SDL_SetWindowFullscreen(linux_window, true);
	SDL_SyncWindow(linux_window);
}

void linux_full_screen(int width, int height, int rate)
{
	SIZE_AND_RATE size = {width, height, rate};

	linux_in_main_thread(set_screen_mode, &size);
}

static void get_modes(void *data)
{
	LINUX_MODES *modes = data;
	SDL_DisplayID display = SDL_GetPrimaryDisplay();
	const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(display);
	SDL_DisplayMode **list;
	int i, count = 0;

	if (mode)
		modes->modes[modes->count++] = (LINUX_MODE){mode->w * mode->pixel_density, mode->h * mode->pixel_density, mode->refresh_rate + 0.5f};
	list = SDL_GetFullscreenDisplayModes(display, &count);

	for (i = 0; i < count && modes->count < LINUX_MAXIMUM_MODES; i++)
		modes->modes[modes->count++] = (LINUX_MODE){list[i]->w * list[i]->pixel_density, list[i]->h * list[i]->pixel_density, list[i]->refresh_rate + 0.5f};

	SDL_free(list);
}

/* the desktop's own mode is the first */
const LINUX_MODES *linux_modes(void)
{
	static LINUX_MODES modes;

	if (!modes.count)
		linux_in_main_thread(get_modes, &modes);
	return &modes;
}

BOOL WINAPI GetClientRect(HWND window, RECT *rect)
{
	memset(rect, 0, sizeof(*rect));
	return SDL_GetWindowSizeInPixels(linux_window, &rect->right, &rect->bottom);
}

BOOL WINAPI GetWindowRect(HWND window, RECT *rect)
{
	if (window != &desktop)
		return GetClientRect(window, rect);
	rect->left = rect->top = 0;
	rect->right = linux_modes()->modes[0].width;
	rect->bottom = linux_modes()->modes[0].height;
	return 1;
}

HWND WINAPI GetDesktopWindow(void)
{
	return &desktop;
}

BOOL WINAPI SystemParametersInfoA(UINT action, UINT param, void *data, UINT flags)
{
	return action == 0x30 && GetWindowRect(&desktop, data);		/* the desktop without the taskbar */
}

BOOL WINAPI AdjustWindowRectEx(RECT *rect, DWORD style, BOOL menu, DWORD ex_style)
{
	return 1;		/* SDL's sizes are without the frame */
}

typedef struct { const char *text, *caption; } BOX;

static void show_box(void *data)
{
	BOX *box = data;

	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, box->caption, box->text, linux_window);
}

int WINAPI MessageBoxA(HWND window, LPCSTR text, LPCSTR caption, UINT type)
{
	BOX box = {text, *caption ? caption : "FR3"};

	fprintf(stderr, "%s: %s\n", box.caption, text);
	if (linux_window)
		linux_in_main_thread(show_box, &box);
	else
		show_box(&box);
	return 1;
}

/* files */

HANDLE WINAPI CreateFileA(LPCSTR name, DWORD access, DWORD share, void *security, DWORD how, DWORD flags, HANDLE model)
{
	OBJECT *object = malloc(sizeof(OBJECT));

	object->kind = A_FILE;
	object->file = open(linux_path(object->name, name), O_RDONLY | O_CLOEXEC);
	if (object->file >= 0)
		return object;
	free(object);
	return INVALID_HANDLE_VALUE;
}

HANDLE WINAPI CreateFileMappingA(HANDLE file, void *security, DWORD protect, DWORD size_high, DWORD size_low, LPCSTR name)
{
	OBJECT *object;

	if (file == INVALID_HANDLE_VALUE)
		return NULL;
	object = malloc(sizeof(OBJECT));
	*object = *(OBJECT *)file;
	object->file = dup(object->file);
	return object;
}

/* The length is kept in front of the view: munmap wants it. */
void *WINAPI MapViewOfFile(HANDLE mapping, DWORD access, DWORD offset_high, DWORD offset_low, DWORD bytes)
{
	OBJECT *object = mapping;
	struct stat about;
	char *view;

	if (fstat(object->file, &about))
		return NULL;
	view = mmap(NULL, about.st_size + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
	if (view == MAP_FAILED)
		return NULL;
	*(size_t *)view = about.st_size + 4096;
	if (about.st_size && mmap(view + 4096, about.st_size, PROT_READ, MAP_PRIVATE | MAP_FIXED, object->file, 0) == MAP_FAILED)
		return NULL;
	return view + 4096;
}

BOOL WINAPI UnmapViewOfFile(void *view)
{
	char *start = (char *)view - 4096;

	return !munmap(start, *(size_t *)start);
}

BOOL WINAPI CloseHandle(HANDLE handle)
{
	OBJECT *object = handle;

	if (!object || object == INVALID_HANDLE_VALUE)
		return 0;
	if (object->kind == A_FILE)
		close(object->file);
	if (object->kind == A_THREAD)
		pthread_detach(object->thread);
	free(object);
	return 1;
}

BOOL WINAPI DeleteFileA(LPCSTR name)
{
	return !linux_unlink(name);
}

BOOL WINAPI MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags)
{
	return !linux_rename(from, to);		/* always replaces */
}

static DWORD file_attributes(const char *path)
{
	struct stat about;

	if (stat(path, &about))
		return -1;
	return (S_ISDIR(about.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL) | (access(path, W_OK) ? FILE_ATTRIBUTE_READONLY : 0);
}

DWORD WINAPI GetFileAttributesA(LPCSTR name)
{
	char path[1024];

	return file_attributes(linux_path(path, name));
}

static FILETIME file_time(__int64 seconds)
{
	__int64 ticks = seconds * 10000000 + TICKS_1601;
	FILETIME time = {ticks, ticks >> 32};

	return time;
}

static time_t seconds_of(const FILETIME *time)
{
	return (((__int64)time->dwHighDateTime << 32 | time->dwLowDateTime) - TICKS_1601) / 10000000;
}

BOOL WINAPI GetFileTime(HANDLE file, FILETIME *created, FILETIME *accessed, FILETIME *written)
{
	struct stat about;

	if (fstat(((OBJECT *)file)->file, &about))
		return 0;
	if (created)
		*created = file_time(about.st_mtime);		/* Linux doesn't always know when a file was created */
	if (accessed)
		*accessed = file_time(about.st_atime);
	if (written)
		*written = file_time(about.st_mtime);
	return 1;
}

BOOL WINAPI FileTimeToLocalFileTime(const FILETIME *time, FILETIME *local)
{
	time_t seconds = seconds_of(time);

	*local = file_time(seconds + localtime(&seconds)->tm_gmtoff);
	return 1;
}

BOOL WINAPI FileTimeToSystemTime(const FILETIME *time, WORD *system)		/* a SYSTEMTIME */
{
	time_t seconds = seconds_of(time);
	struct tm *parts = gmtime(&seconds);

	system[0] = parts->tm_year + 1900;
	system[1] = parts->tm_mon + 1;
	system[2] = parts->tm_wday;
	system[3] = parts->tm_mday;
	system[4] = parts->tm_hour;
	system[5] = parts->tm_min;
	system[6] = parts->tm_sec;
	system[7] = 0;
	return 1;
}

BOOL WINAPI FindNextFileA(HANDLE find, WIN32_FIND_DATAA *data)
{
	SEARCH *search = find;
	struct dirent *entry;
	struct stat about;
	char path[1300];

	while ((entry = readdir(search->directory)))
	{
		if (strcmp(search->pattern, "*.*") && fnmatch(search->pattern, entry->d_name, FNM_CASEFOLD))
			continue;
		if (strlen(entry->d_name) >= sizeof(data->cFileName))
			continue;
		snprintf(path, sizeof(path), "%s/%s", search->path, entry->d_name);
		if (stat(path, &about))
			continue;
		memset(data, 0, sizeof(*data));
		strcpy(data->cFileName, entry->d_name);
		data->dwFileAttributes = file_attributes(path) | (entry->d_name[0] == '.' && entry->d_name[1] && entry->d_name[1] != '.' ? FILE_ATTRIBUTE_HIDDEN : 0);
		data->nFileSizeLow = about.st_size;
		data->ftCreationTime = data->ftLastWriteTime = data->ftLastAccessTime = file_time(about.st_mtime);
		return 1;
	}
	return 0;
}

BOOL WINAPI FindClose(HANDLE find)
{
	SEARCH *search = find;

	closedir(search->directory);
	free(search);
	return 1;
}

HANDLE WINAPI FindFirstFileA(LPCSTR name, WIN32_FIND_DATAA *data)
{
	SEARCH *search = malloc(sizeof(SEARCH));
	char folder[1024];
	char *p, *last = NULL;

	snprintf(folder, sizeof(folder), "%s", name);

	for (p = folder; *p; p++)
		if (*p == '\\' || *p == '/')
			last = p;

	snprintf(search->pattern, sizeof(search->pattern), "%s", last ? last + 1 : folder);
	if (last)
		*last = '\0';
	search->directory = opendir(linux_path(search->path, last ? folder : "."));
	if (!search->directory)
	{
		free(search);
		return INVALID_HANDLE_VALUE;
	}
	if (FindNextFileA(search, data))
		return search;
	FindClose(search);
	return INVALID_HANDLE_VALUE;
}

DWORD WINAPI GetModuleFileNameA(HMODULE module, LPSTR name, DWORD size)
{
	return 0;		/* main() has set the folder */
}

BOOL WINAPI SetCurrentDirectoryA(LPCSTR path)
{
	return !chdir(path);
}

/* threads: the game has addresses of its local variables in 4 bytes, so the stacks have to be below 2 GB */

static pthread_t start_thread(void *(*function)(void *), void *data, int detached)
{
	void *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_32BIT, -1, 0);
	pthread_attr_t attributes;
	pthread_t thread;

	x64_low(stack);
	mprotect(stack, 4096, PROT_NONE);		/* a stack that is too deep crashes there */
	pthread_attr_init(&attributes);
	pthread_attr_setstack(&attributes, stack, STACK_SIZE);
	if (detached)
		pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&thread, &attributes, function, data))
		abort();
	return thread;
}

typedef struct { LPTHREAD_START_ROUTINE function; void *data; } THREAD_START;

static void *thread_start(void *data)
{
	THREAD_START start = *(THREAD_START *)data;

	free(data);
	start.function(start.data);
	return NULL;
}

/* ponytail: the stack of a thread that ends is only freed by WaitForSingleObject; of the others only the music starts more than one (8 MB of addresses per song) */
HANDLE WINAPI CreateThread(void *security, DWORD stack_size, LPTHREAD_START_ROUTINE function, LPVOID data, DWORD flags, DWORD *id)
{
	THREAD_START *start = malloc(sizeof(THREAD_START));
	OBJECT *object = malloc(sizeof(OBJECT));

	start->function = function;
	start->data = data;
	object->kind = A_THREAD;
	object->thread = start_thread(thread_start, start, 0);
	return object;
}

/* Only for threads, without a time limit: the only use is the thread that saves. */
DWORD WINAPI WaitForSingleObject(HANDLE handle, DWORD milliseconds)
{
	OBJECT *object = handle;
	pthread_attr_t attributes;
	void *stack;
	size_t size;

	if (object->kind != A_THREAD)
		return 0;
	pthread_getattr_np(object->thread, &attributes);
	pthread_attr_getstack(&attributes, &stack, &size);
	pthread_attr_destroy(&attributes);
	pthread_join(object->thread, NULL);
	munmap(stack, size);
	object->kind = ANOTHER;		/* nothing is left for CloseHandle to detach */
	return 0;
}

HANDLE WINAPI GetProcessHeap(void)
{
	return NULL;
}

void *WINAPI HeapAlloc(HANDLE heap, DWORD flags, size_t size)
{
	return malloc(size);
}

BOOL WINAPI HeapFree(HANDLE heap, DWORD flags, void *memory)
{
	free(memory);
	return 1;
}

DWORD WINAPI GetCurrentThreadId(void)
{
	return syscall(SYS_gettid);
}

HANDLE WINAPI CreateEventA(void *security, BOOL manual, BOOL state, LPCSTR name)
{
	OBJECT *object = malloc(sizeof(OBJECT));

	object->kind = ANOTHER;
	return object;
}

/* time */

static __int64 nanoseconds(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec * 1000000000ll + now.tv_nsec;
}

DWORD WINAPI timeGetTime(void)
{
	return nanoseconds() / 1000000;
}

BOOL WINAPI QueryPerformanceCounter(__int64 *count)
{
	*count = nanoseconds() / 100;
	return 1;
}

BOOL WINAPI QueryPerformanceFrequency(__int64 *frequency)
{
	*frequency = 10000000;		/* Windows' */
	return 1;
}

void WINAPI Sleep(DWORD milliseconds)
{
	struct timespec time = {milliseconds / 1000, milliseconds % 1000 * 1000000};

	while (milliseconds == INFINITE)
		pause();

	nanosleep(&time, NULL);
}

static Uint32 timer_tick(void *data, SDL_TimerID id, Uint32 interval)
{
	PostMessageA(NULL, WM_TIMER, (WPARAM)data, 0);
	return interval;
}

static SDL_TimerID timer;

UINT WINAPI SetTimer(HWND window, UINT id, UINT interval, void *function)
{
	timer = SDL_AddTimer(interval, timer_tick, (void *)(size_t)id);
	return id;
}

BOOL WINAPI KillTimer(HWND window, UINT id)
{
	return SDL_RemoveTimer(timer);
}

/* the system */

void WINAPI GlobalMemoryStatus(MEMORYSTATUS *status)
{
	memset(status, 0, sizeof(*status));
	status->dwLength = sizeof(*status);
	status->dwTotalPhys = (unsigned __int64)sysconf(_SC_PHYS_PAGES) * 4096;
	status->dwAvailPhys = (unsigned __int64)sysconf(_SC_AVPHYS_PAGES) * 4096;
}

HMODULE WINAPI LoadLibraryA(LPCSTR name)
{
	return !stricmp(name, "ddraw.dll") || !stricmp(name, "dinput8.dll") || !stricmp(name, "dsound.dll") ? (HMODULE)&desktop : NULL;
}

FARPROC WINAPI GetProcAddress(HMODULE library, LPCSTR name)
{
	return !strcmp(name, "DirectInput8Create") ? (FARPROC)linux_create_input : NULL;
}

int GetDXVersion(DWORD *version, char *text, int size)
{
	*version = 0x90000;
	return 0;
}

LONG WINAPI RegOpenKeyExA(HKEY key, LPCSTR name, DWORD options, DWORD access, HKEY *result)
{
	return strcmp(name, "Software") ? 2 : 0;		/* the game wants this one to be there, but not its own */
}

/* the crash handler: "addr2line -fe fr3_de <addresses>" gives the lines */

static void crash_handler(int number, siginfo_t *info, void *context)
{
	void *calls[64];
	int file = open("linuxcrash.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	int count = backtrace(calls, 64);

	dprintf(file, "signal %d at %p\n", number, info->si_addr);
	backtrace_symbols_fd(calls, count, file);
	backtrace_symbols_fd(calls, count, 2);
	signal(number, SIG_DFL);
	raise(number);
}

void x64_install_crash_handler(void)
{
	static const int signals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
	struct sigaction action = {0};
	void *calls[1];
	int i;

	backtrace(calls, 1);		/* loads its library now */
	action.sa_sigaction = crash_handler;
	action.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_NODEFER;

	for (i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
		sigaction(signals[i], &action, NULL);
}

void *x64_low(void *pointer)
{
	if ((size_t)pointer > 0x7fffffff)
	{
		fputs("The game has no memory left below 2 GB, where its data has to be.\n", stderr);
		abort();
	}
	return pointer;
}

const char *linux_command_line(void)
{
	return command_line;
}

static void *run_game(void *data)
{
	return (void *)(size_t)WinMain(NULL, NULL, command_line, 1);
}

int main(int argc, char **argv)
{
	char path[1024];
	ssize_t length;
	pthread_t thread;
	void *result;
	int i;

	/* All of malloc's memory comes from the heap behind the program, which is below 2 GB. Without random addresses there is the most room. */
	if (!(personality(0xffffffff) & ADDR_NO_RANDOMIZE) && personality(ADDR_NO_RANDOMIZE) != -1)
		execv("/proc/self/exe", argv);
	mallopt(M_ARENA_MAX, 1);
	mallopt(M_MMAP_MAX, 0);
	mallopt(M_TRIM_THRESHOLD, 64 << 20);
	length = readlink("/proc/self/exe", path, sizeof(path) - 1);
	if (length > 0)
	{
		path[length] = '\0';
		*strrchr(path, '/') = '\0';
		chdir(path);
	}

	for (i = 1; i < argc; i++)
		if (strlen(command_line) + strlen(argv[i]) + 2 < sizeof(command_line))
			strcat(strcat(command_line, i > 1 ? " " : ""), argv[i]);

	thread = start_thread(run_game, NULL, 0);
	pthread_join(thread, &result);
	fflush(NULL);
	_exit((int)(size_t)result);		/* the game's thread still runs */
}
