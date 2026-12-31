// What a console has to be able to do to run the game. Everything else in port/ is the same for
// all of them: gl.c, video.c and blocks.c turn the DS's drawing into lists of squares, mixer.c
// mixes the sound. A new console needs only these functions, in a folder of its own.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __PSP__					// its graphics hardware wants them in this order
typedef struct { float u, v; uint8_t r, g, b, a; int8_t n[4]; float x, y, z; } HwVertex;
typedef struct { int16_t u, v; uint8_t r, g, b, a; int8_t n[4]; int16_t x, y, z, none; } HwCorner;
#else
typedef struct { float x, y, z, u, v; uint8_t r, g, b, a; int8_t n[4]; } HwVertex;	// as seen from the camera, looking along -z; u and v from 0 to 1
typedef struct { int16_t x, y, z, none, u, v; uint8_t r, g, b, a; int8_t n[4]; } HwCorner;	// of what is built beforehand: 4096ths, and 16ths of a small pixel
#endif
enum { CULL_NONE, CULL_BACK, CULL_FRONT };
typedef struct {			// squares: four corners each
	int16_t tex, model;		// tex -1 for none; model -1 for corners of this frame's own, or which of the scene's
	uint8_t cull, blend, close, flat;	// close: may reach too far to the side for the PSP. flat: x and y are a place on a 256 by 192 screen, and it goes over everything
	float shine;			// how much of the lamps it reflects; below 0 for what gives light itself
	int first, count;		// corners
} HwBatch;
typedef struct {			// something built beforehand, put into the scene
	float m[12];			// three rows of four
	float light[3];
} HwModel;
enum { HW_DEVICE_DS = 1, HW_DEVICE_3DS, HW_DEVICE_WII, HW_DEVICE_WIIU, HW_DEVICE_PSP };
extern const int hw_device;
enum { HW_LAMPS = 3, HW_LIGHTS = 6 };
typedef struct { float x, y, z, r, g, b, reach; bool beam; } HwLight;	// as seen from the camera; the first HW_LAMPS only make things shine, as their light is painted on. A beam goes the way the camera looks

typedef struct {			// the top screen, or the main one
	const HwBatch *batches;
	const HwVertex *own;		// corners of the frame they were made in
	const HwModel *models;
	HwLight lights[HW_LIGHTS];	// reach 0 for none
	int count, corners;
	float tall;			// one over the tangent of half the height of the view
	float dark;			// 0 to 1, over everything
} HwScene;

enum { LOW_ASIDE, LOW_WANTED, LOW_ALONE, LOW_OVER, LOW_NOT };	// the map and such, for those who ask; to be answered now; a menu; a title, whose picture is the main screen's; nothing
typedef struct {			// the bottom screen, 256 by 192 whatever its real size
	const uint32_t *paper;		// hw_low_w by hw_low_h, red in the top byte
	int from, to;			// rows that changed
	const HwVertex *icons;		// the last is in front
	int corners;
	float light[3];			// for the picture
	float dark;
	int part;			// for consoles with only one screen, one of these
} HwLow;

typedef struct {
	uint32_t keys;			// KEY_ bits
	bool touch;
	int x, y;			// 256 by 192
	int walk_x, walk_y, look_x, look_y;	// sticks, -4096 to 4096, right and up
	int turn, tilt;			// how far the console itself was turned since last time, 32768 to a full turn
} HwInput;

extern int hw_wide, hw_low_w, hw_low_h;	// how many of the 192nds of its height the main view is wide, and the bottom screen in pixels
#ifdef PROFILE					// a test build that says what takes how long
enum { P_MIX, P_STEP, P_DRAW, P_MESH, P_LOOSE, P_BLOCK, P_SCENE, P_LOW, P_BUILD, P_SYNC, P_BLANK, P_COUNT };
extern uint32_t prof[P_COUNT], prof_at[P_COUNT];
void prof_on(int what), prof_off(int what);
#define ON(what) prof_on(what);
#define OFF(what) prof_off(what);
#else
#define ON(what)
#define OFF(what)
#endif
extern const int hw_icons;		// the texture that small icons are in
extern const char *const hw_files;	// where the game's own files are, with a slash
extern const char *const hw_saves;	// and where it can keep some
extern bool hw_fast;			// the better model of this console
extern bool hw_two_sticks;
extern bool hw_one_screen;		// whether what is on the bottom screen has to share this one
extern const bool hw_ears;		// a microphone

void hw_init(void);
void hw_motion(bool on);			// whether turning the console is to be noticed
bool hw_running(void);			// false once the game should end
void hw_input(HwInput *in);
void hw_texture(int tex, const char *name, int w, int h, bool repeats);	// w and h as they are on the DS
void hw_picture(const char *name);	// for the bottom screen
HwCorner *hw_models(int corners);	// room for what is built beforehand, or NULL if there is not enough
void hw_models_ready(int first, int count);	// those have been written
enum { HW_EASIEST = 3 };
void hw_ease(int level);		// 0 for the best picture, up to HW_EASIEST for the least work
#ifdef __PSP__
bool hw_low_seen(void);			// whether the bottom screen's part is up at the moment
extern int hw_due;			// how many sixtieths of a second there have to be between this picture and the last
#endif
uint32_t hw_beats(void);		// how many sixtieths of a second the screen has shown so far
float hw_building(void);			// and how long it took to tell it what to draw
float hw_drawing(void);			// how long the graphics hardware took over a frame of late, in thousandths of a second
HwVertex *hw_corners(int *most);	// room for a new frame's corners
void hw_show(const HwScene *top, const HwLow *low);	// and waits for the next sixtieth of a second

void hw_sound(void (*fill)(int16_t *stereo, int count), int *rate);	// calls fill from a thread of its own; rate stays 0 if there is none
void hw_lock(bool on);			// keeps that thread out
bool hw_mic(bool on);
int hw_mic_take(int16_t *out, int most);	// at about 8182 a second

bool hw_net(bool on);
int hw_net_joined(void);		// 1 yes, 0 not yet, -1 no
void hw_thread(int (*run)(void *), void *arg);
void hw_nap(void);			// lets a thread rest for a moment
void relief_stop(void);		// in relief.c: call this before the graphics are let go of
uint64_t hw_ticks(void);
extern const uint64_t hw_ticks_a_second;
int hw_card_free(void);			// how many millions of bytes would still fit on the card
FILE *pack_file(const char *name, uint32_t *size);	// in pack.c: something out of the HD visuals and audio, from where it starts, or NULL if it is not there
bool hw_card(void);			// goes to the folder where saves belong; false if there is no card
const char *hw_own_file(void);		// the game itself, if it is one file that can be replaced, or NULL
void hw_let_go(bool yes);		// of the game's own files while that happens
#ifdef __3DS__
bool hw_installed(void);		// whether the system keeps the game, with an icon of its own
bool hw_install(FILE *file, int size, void (*step)(int done, int of));	// puts a newer one in its place
#endif
