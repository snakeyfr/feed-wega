// The game's own file, and the music that is recorded inside it.
#pragma once
#include "common.h"

const char *own_file(void);	// where the game is on its card, or NULL if it isn't on one
void tape_open(void);		// once the card is ready
void tape_close(void);		// lets go of the game's file
extern bool tape_pak;		// on a DS: there is a Memory Expansion Pak, and the music goes into that
void tape_play(int tune);	// a TUNE_ number, or -1; what is playing dies away first
void tape_step(int loud);	// once a frame, with how loud it should be, 0-256
