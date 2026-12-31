// Shared by the parts that know about the 3DS. They never see the game's own headers.
#pragma once
#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include "../../port/hw.h"

void video_start(void);
void video_stop(void);
void sound_stop(void);
void stop(const char *why) __attribute__((noreturn));	// says so, and ends the game
void say(const char *what);

