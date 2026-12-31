// The part of the DS's library that the game uses, for consoles that are not a DS.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../hw.h"

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef int16_t t16; typedef int16_t v16;

// Our files and the server have the small end of a number first, like the DS.
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define small16(v) __builtin_bswap16(v)
#define small32(v) __builtin_bswap32(v)
#else
#define small16(v) (v)
#define small32(v) (v)
#endif

#define ALIGN(n) __attribute__((aligned(n)))
#define MK_NOINLINE __attribute__((noinline))
#define ITCM_CODE
#define sniprintf snprintf
#define SPRITE_COUNT 128
#define sassert(what, ...) ((void)(what))
#define RGB15(r, g, b) ((r) | (g) << 5 | (b) << 10)

static inline s32 divf32(s32 a, s32 b) { return b ? (s32)(((s64)a << 12) / b) : a < 0 ? -0x7FFFFFFF : 0x7FFFFFFF; }
#define sqrtf32 port_root
#ifdef __PSP__					// which works out long ones without its hardware
static inline s32 port_root(s32 a) { return a > 0 ? (s32)sqrtf(a * 4096.0f) : 0; }
#else
static inline s32 port_root(s32 a) { return a > 0 ? (s32)sqrt((double)a * 4096.0) : 0; }
#endif
extern s16 port_wave[4097];
static inline s16 sinLerp(s16 angle) { int a = angle & 32767, i = a >> 3, f = a & 7; return port_wave[i] + ((port_wave[i + 1] - port_wave[i]) * f >> 3); }
static inline s16 cosLerp(s16 angle) { return sinLerp(angle + 8192); }

enum { KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128, KEY_R = 256, KEY_L = 512, KEY_X = 1024, KEY_Y = 2048, KEY_TOUCH = 4096 };
typedef struct { int px, py; } touchPosition;
void scanKeys(void);
u32 keysHeld(void);
u32 keysDown(void);
bool touchRead(touchPosition *at);
extern HwInput port_input;

#define pmMainLoop() hw_running()
void threadWaitForVBlank(void);			// shows the frame that was drawn
void setBrightness(int screens, int level);
#define isDSiMode() true			// the extras are all here
#define setCpuClock(fast) ((void)0)

// ------------------------------------------------------------------- 3D
enum { GL_QUADS = 1, GL_PROJECTION, GL_MODELVIEW, GL_TRANS_MANUALSORT = 0, GL_WBUFFERING = 0 };
enum { GL_RGB16, GL_RGB256, GL_RGB8_A5, GL_TEXTURE_WRAP_S = 1, GL_TEXTURE_WRAP_T = 2, GL_TEXTURE_COLOR0_TRANSPARENT = 4 };
#define POLY_ALPHA(n) ((n) << 16)
#define POLY_ID(n) 0
enum { POLY_CULL_BACK = 0, POLY_CULL_FRONT = 1, POLY_CULL_NONE = 2 };
typedef struct { s32 m[16]; } m4x4;
void glPushMatrix(void);
void glPopMatrix(int count);
void glMatrixMode(int mode);
void glLoadMatrix4x4(const m4x4 *m);
void glLoadIdentity(void);
void glResetMatrixStack(void);
void glTranslatef32(s32 x, s32 y, s32 z);
void glScalef32(s32 x, s32 y, s32 z);
void glRotateXi(int angle);
void glRotateYi(int angle);
void glRotateZi(int angle);
void glPolyFmt(u32 format);
void glColor(u16 colour);
void glBegin(int what);
void glTexCoord2t16(int u, int v);
void glVertex3v16(int x, int y, int z);
void glFlush(int how);

typedef struct { float u, v, w, h; } Look;	// a place in the sheet of props, as parts of it
void port_load(void);				// textures, and what is built beforehand
void port_use(int tex);
void port_part(int id, bool mirrored);		// of Wega
void port_view(void);
void port_mesh(int which, float r, float g, float b);	// a room, then the parts of Wega
void port_lamps(int room, float r, float g, float b);	// the ones on its ceiling, to be reflected
void port_light(s32 x, s32 y, s32 z, float r, float g, float b, float reach);	// one that shines on everything about, for this frame
void port_torch(void);
bool relief_find(int group, int tex, float away, u32 first, u32 count, u32 *from, u32 *many);	// relief.c
void relief_start(HwCorner *corners, u32 first, u32 room, int groups);
void relief_frame(void);
#ifdef __PSP__
#define PIECE 64					// corners: what is built beforehand is in pieces that lie together
typedef struct { s16 at[3]; u16 reach; } Piece;	// the ball round one, in 4096ths
void piece_round(Piece *p, const HwCorner *c, int count);	// gl.c
const Piece *relief_pieces(u32 first);		// for what relief_find gave
#endif
extern float port_near, port_far;
extern bool port_fine;
extern int port_drawn, port_most;
void port_block(const s32 lo[3], const s32 hi[3], s32 taper, const Look looks[6], const float ink[3], int alpha);
void port_round(const s32 lo[3], const s32 hi[3], int shape, const float colour[3]);	// a SHAPE_ that fills the block
void port_flat(int tex, const float at[4][2], const float uv[4][2], u16 colour, int alpha);	// 256 by 192, corners as the DS has them
void port_frame_begin(void);
bool port_flushed(void);
void port_speed(char *to, int size);
extern bool port_idle;				// the picture is running late: go on with the game, but do not draw this time
extern int port_ease;				// how much is left out to keep up, as in hw_ease
void port_scene(HwScene *out);
void port_low(HwLow *out);
extern float port_dark;
extern int port_stage;				// what the bottom screen is while no game is on: a LOW_

// ----------------------------------------------------------------- the rest
typedef struct { int (*run)(void *); void *arg; } Thread;
#define MAIN_THREAD_PRIO 0
static inline void threadPrepare(Thread *t, int (*run)(void *), void *arg, void *stack, int priority) { t->run = run, t->arg = arg; }
#define threadAttachLocalStorage(t, where) ((void)0)
static inline void threadStart(Thread *t) { hw_thread(t->run, t->arg); }
#define tickGetCount() hw_ticks()
#define TICK_FREQ hw_ticks_a_second
#define DC_FlushRange(at, size) ((void)(at))
#define DC_InvalidateRange(at, size) ((void)(at))

enum { PmMicGain_80, MicRate_Div4, MicFmt_Pcm16, MicMode_Repeat };
#define micInit() ((void)0)
#define pmMicSetAmp(on, gain) ((void)0)
#define micSetDmaRate(rate) ((void)0)
void micSetCallback(void (*heard)(void *, void *, size_t), void *user);
bool micStart(void *buffer, size_t size, int format, int mode);
void micStop(void);
void port_mic_step(void);
#define soundSetMixerVolume(n) ((void)0)
