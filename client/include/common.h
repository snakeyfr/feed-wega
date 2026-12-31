// Shared types, fixed-point maths and input.
#pragma once
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include "art.h"

typedef s32 fx;				// 20.12 fixed point
#define ONE 4096
#define FX(n) ((fx)((n) * 4096.0f))	// constants only: the DS has no float hardware

static inline fx fmul(fx a, fx b) { return (fx)(((s64)a * b) >> 12); }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int absi(int v) { return v < 0 ? -v : v; }
static inline int mini(int a, int b) { return a < b ? a : b; }
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline fx ease(fx from, fx to, fx k) { return from + fmul(to - from, k); }

// Angles run 0-32767 for a full turn. Headings are 0 for north and grow clockwise.
#define TURN 32768
#define DEG(d) ((int)((d) * 91.02223f))
static inline fx wave(int angle) { return sinLerp((s16)angle); }
static inline fx cosine(int angle) { return cosLerp((s16)angle); }
static inline int turn_to(int from, int to) { return ((to - from + TURN / 2) & (TURN - 1)) - TURN / 2; }	// the short way round
int angle_of(fx across, fx along);	// 0 straight along, growing towards across
static inline int heading_to(fx dx, fx dz) { return angle_of(dx, -dz); }
fx length2(fx dx, fx dz);

typedef struct {
	bool down, held, up;		// stylus this frame
	int x, y;
	u32 pressed, keys;		// buttons pressed this frame, and held
	int walk_x, walk_y, look_x, look_y;	// sticks, -ONE to ONE, where there are any: right and up
	int spin, tip;			// how far the console itself was turned this frame
} Input;

extern Input pen;
extern u32 frame;			// frames since power-on
extern bool dsi;			// running with the DSi's extra hardware
#ifdef PORT
#define TWO_STICKS hw_two_sticks
#define DEVICE hw_device
#define EARS hw_ears				// a microphone
#define ONE_SCREEN hw_one_screen
#ifdef __PSP__
#define BUTTON_A "X"				// what is written on it
#else
#define BUTTON_A "A"
#endif
#else
#define TWO_STICKS false
#define DEVICE 1
#define EARS true
#define ONE_SCREEN false
#define BUTTON_A "A"
#endif
extern bool mirrored;			// for left-handers: A B X Y and the D-pad have changed places
extern const char *launched_as;		// the file the game was started from, if whatever started it said so

u32 rnd(void);
static inline int rnd_to(int n) { return (int)(((u64)rnd() * (u32)n) >> 32); }
static inline int rnd_in(int lo, int hi) { return lo + rnd_to(hi - lo + 1); }
static inline bool tapped(int x, int y, int w, int h) {
	return pen.down && pen.x >= x && pen.x < x + w && pen.y >= y && pen.y < y + h;
}

void next_frame(void);			// shows what was drawn, then reads the controls
void fade_out(void);			// waits until both screens are black
void fade_in(void);			// starts brightening and returns at once
