// The 3D view on the top screen: the camera, the facility, and shapes put into it.
// Positions are metres in fixed point: x east, y up, z south.
#pragma once
#include "video.h"
#include "plan.h"

typedef struct {
	fx x, y, z;
	int yaw, pitch, roll;		// heading, up, and tipped to the side
	fx zoom;			// ONE is normal
} Camera;

extern Camera cam;
extern bool torch;			// light only what is near the camera
extern u32 rooms_seen;			// a bit for every room drawn this frame

void view_init(void);
void view_begin(void);			// starts a frame as seen from cam
void view_rooms(int room);		// draws every room that can be seen from this one, or SEWER
void view_flat(void);			// from here on, flat drawing in front
void view_end(void);
extern int view_corners;
extern bool view_full;

void light_room(int room, int r, int g, int b);	// 0-40 each, 32 is normal
void light_all(int r, int g, int b);
u16 lit(u16 colour, int room, fx x, fx z);	// how a thing of this colour looks there
#ifdef PORT
void view_light(fx x, fx y, fx z, u16 colour, fx reach);	// shines on what is about, this frame; after view_begin()
#else
#define view_light(...) ((void)0)	// more than the DS can do
#endif
static inline bool sees(int room) { return rooms_seen >> room & 1; }

void view_push(fx x, fx y, fx z, int heading, fx scale);	// a thing's own axes: z is forwards
void view_pop(void);
void view_mesh(int id, bool mirrored);				// a part of Wega: a WEGA_ number

// A block from low to high corner, narrower at the top by taper on each side.
typedef struct { fx x0, y0, z0, x1, y1, z1, taper; } Block;
void view_block(const Block *b, int front, int side, int top, u16 colour, int alpha);	// PROP_ numbers, or -1 for plain
enum { SHAPE_BOX, SHAPE_BALL, SHAPE_DOME, SHAPE_DRUM, SHAPE_ROLL, SHAPE_RING };	// round ones fill the block; a roll lies along z, or along y if that is longer
void view_shape(const Block *b, int shape, u16 colour);	// the DS makes do with blocks

void view_icon(int icon, fx x, fx y, fx z, fx size, u16 colour, int alpha);	// always faces the camera
void view_glow(fx x, fx y, fx z, fx size, u16 colour, int alpha);
void view_shadow(fx x, fx z, fx size, int alpha);
void view_quad(int tex, const fx at[4][3], const s16 uv[4][2], u16 colour, int alpha);
void view_prop(int prop, const fx at[4][3], u16 colour);			// top left, bottom left, bottom right, top right
void view_sign(fx x, fx y, fx z, fx size, const char *text, u16 colour, int run);	// lettering on a wall: run is 1 on an east one, -1 on a west one, 2 on a north one, -2 on a south one
void view_name(fx x, fx y, fx z, fx size, const char *text, u16 colour);	// centred, and always faces the camera
bool view_point(fx x, fx y, fx z, int *to_x, int *to_y);	// where on the screen that is; false if behind you
void flat_device(int x, int y, int device);
void view_device(fx x, fx y, fx z, fx size, int before, int device);	// the console somebody is on, left of a name that many pixels wide
