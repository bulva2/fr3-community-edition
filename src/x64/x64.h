/* Forced into every file of the 64-bit build (tools/build64.py). */
#ifndef X64_H
#define X64_H

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* Windows writes 8 bytes where our pointer has 4: the call gets a temporary, and x64_done copies it back. tools/x64ptr.py adds both. */
extern void *x64_out(void *pointer);
extern long x64_done(long result);

extern void x64_install_crash_handler(void);
extern void x64_draw_ambient_occlusion(float x_scale, float y_scale, float a, float b);		/* x64/vulkan.c */
extern void x64_draw_road_detail(float x_scale, float y_scale, float a, float b, const float *camera);
extern void x64_set_leaves(int lit, float x_scale, float y_scale, const float *sun);
extern void x64_name_texture(void *texture, const char *name);

/* The films: x64/film.c and linux/film.c. The volume is in hundredths of a decibel. */
extern int film_open(const char *filename, int sound, int *width, int *height);
extern int film_update(unsigned char *data, int pitch);
extern void film_set_volume(int volume);
extern void film_close(void);

/* Returns the pointer if it fits in 4 bytes; otherwise the game ends with a message. */
extern void *x64_low(void *pointer);

#define malloc(size) x64_low(malloc(size))
#define calloc(count, size) x64_low(calloc(count, size))
#define realloc(pointer, size) x64_low(realloc(pointer, size))
#define fopen(name, mode) x64_low(fopen(name, mode))

#ifndef __linux__		/* tools/buildlinux.py clears them itself */
/* The compiler leaves rubbish in the upper half of a 4-byte pointer passed to a variadic function; these clear it. */
extern int x64_sprintf(char *buffer, const char *format, ...);
extern int x64_vsprintf(char *buffer, const char *format, va_list args);
extern int x64_vswprintf(wchar_t *buffer, size_t size, const wchar_t *format, va_list args);
extern int x64_fprintf(FILE *file, const char *format, ...);
extern int x64_printf(const char *format, ...);
extern int x64_sscanf(const char *text, const char *format, ...);

#define sprintf x64_sprintf
#define vsprintf x64_vsprintf
#define vswprintf x64_vswprintf
#define fprintf x64_fprintf
#define printf x64_printf
#define sscanf x64_sscanf
#endif

#endif
