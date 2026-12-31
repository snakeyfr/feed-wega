// Shared by the parts that know about the Wii U. They never see the game's own headers.
#pragma once
#include <coreinit/time.h>
#include <stdio.h>
#include "../../port/hw.h"

void video_start(void);
void video_stop(void);
void sound_stop(void);
void stop(const char *why) __attribute__((noreturn));	// says so, and ends the game
uint8_t *unpack_open(const char *path, int *w, int *h);	// a PNG picture; see unpack.c
bool unpack_row(const uint8_t *from, const uint8_t *above, uint8_t *to, int bytes);
typedef struct { bool on; float x, y; } Pointer;	// where a Wii Remote points, or a pad's own pen is, in 640ths and 480ths of the television
extern Pointer pointer;
bool panel_at(float x, float y, int *to_x, int *to_y);	// the place on the DS's bottom screen that is there, if it is
extern bool panel_open;				// somebody asked for it on the television
extern int panel_part;				// as in HwLow
extern bool on_gamepad;				// whoever plays holds the GamePad, so what is on its own screen need not be on the television
extern bool all_on_gamepad;			// the GamePad shows what the television does
#ifdef AUTOPLAY
void note(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define NOTE(...) note(__VA_ARGS__);
#else
#define NOTE(...)
#endif
