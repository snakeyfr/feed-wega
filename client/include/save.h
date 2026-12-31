// Progress, kept on the SD card when there is one.
#pragma once
#include "common.h"

enum { GEAR_WHEELS, GEAR_SHOES, GEAR_TRAY, GEAR_TURBO, GEAR_FANS, GEAR_COUNT };
#define NAME_LONGEST 10
#define SECRET_SIZE 10
#define CONSOLE_SIZE 8
#define LOUDEST 5
#define LOOK_MOST 5

typedef struct {
	u32 magic;
	u8 day, finished, gear, guest;	// next shift 1-5; one gear bit per upgrade; which made-up name to use online
	u16 coins, best;			// longest mess about in hours
	u32 xp;
	bool deaf;				// no voices, please
	u8 music, sounds, speech;		// how loud: 0 to LOUDEST
	u8 look;				// 1 to LOOK_MOST: how fast you turn
	bool strafe;				// left and right sidestep, L and R turn
	bool lefty;				// A B X Y in place of the D-pad, and the other way round
	bool calm;				// no flashing
	bool steady;				// no shaking
	bool unmarked;				// no sign of what console the others are on
	bool motion;				// turning the console turns you, where it can tell
	char name[NAME_LONGEST + 1];		// of the online account, or empty
	u8 secret[SECRET_SIZE];			// what proves it is yours; it never leaves the console
	u8 console[CONSOLE_SIZE];		// made up here, so that the account can tell its consoles apart
	u32 sum;
} Progress;

extern Progress progress;
extern bool can_save;

void save_load(void);
void save_write(void);
void save_soon(void);			// the same, without anybody having to wait where that takes long
int level_of(u32 xp, int *done, int *need);	// and how far it is to the next
static inline bool has(int gear) { return progress.gear >> gear & 1; }
