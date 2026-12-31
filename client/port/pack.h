// The HD visuals and audio: larger files that somebody can put on their card from the settings.
// With them there, the game uses those in place of its own.
#pragma once
#include "common.h"
#include "hd.h"
#ifndef __3DS__
#undef HD_PARTS
#define HD_PARTS 0				// nobody else has them yet
#endif
#include "hw.h"
#include <stdlib.h>

bool pack_here(void);				// all of it, and made for this version of the game
bool pack_has(int part);
void pack_path(int part, bool half, char *to, int size);
void pack_remove(void);
