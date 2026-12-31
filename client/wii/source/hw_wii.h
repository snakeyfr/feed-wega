// Shared by the parts that know about the Wii. They never see the game's own headers.
#pragma once
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include "../../port/hw.h"

void video_start(void);
void video_stop(void);
void sound_stop(void);
void stop(const char *why) __attribute__((noreturn));	// says so, and ends the game
typedef struct { bool on; float x, y; } Pointer;	// where the Wii Remote points, in 640ths and 480ths
extern Pointer pointer;
bool panel_at(float x, float y, int *to_x, int *to_y);	// the place on the DS's bottom screen that is there, if it is
extern bool panel_open;				// somebody asked for it
extern int panel_part;				// as in HwLow
#ifdef AUTOPLAY
#define NOTE(...) fprintf(stderr, __VA_ARGS__), fprintf(stderr, "\n");
#else
#define NOTE(...)
#endif
