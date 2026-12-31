// Shared by the parts that know about the PSP. They never see the game's own headers.
#pragma once
#include <pspkernel.h>
#include <stdio.h>
#include "../../port/hw.h"

#define SCREEN_W 480
#define SCREEN_H 272
void video_start(void);
void video_stop(void);
void sound_stop(void);
void stop(const char *why) __attribute__((noreturn));	// says so, and ends the game
typedef struct { bool on; float x, y; } Pointer;	// moved with the stick while the panel is up; pixels
extern Pointer pointer;
bool panel_at(float x, float y, int *to_x, int *to_y);	// the place on the DS's bottom screen that is there, if it is
extern bool panel_open;				// somebody asked for it
extern int panel_part;				// as in HwLow
#ifdef AUTOPLAY
void note(const char *format, ...);
#define NOTE(...) note(__VA_ARGS__);
#else
#define NOTE(...)
#endif
