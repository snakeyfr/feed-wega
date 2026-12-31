// Wega's body: where he stands, his poses and drawing him.
#pragma once
#include "common.h"

typedef enum {
	MOOD_CALM, MOOD_EAGER, MOOD_CHEW, MOOD_SCREAM, MOOD_HUNGRY, MOOD_RAGE,
	MOOD_WAVE, MOOD_LUNGE, MOOD_STUFFED, MOOD_ROAR, MOOD_COLD, MOOD_HOT, MOOD_HAUL,
} Mood;

// How a hand differs from the portrait, where both are held up to his cheeks. x is
// outwards, z is forwards; reach is its length, and below 0 the fingers hang down.
// lean tips the fingers forwards, and size makes the whole hand bigger.
typedef struct { fx x, y, z, reach; int turn, lean; fx size; } Hand;

typedef struct {
	Mood mood;
	int time;			// frames in this mood
	fx x, y, z;			// where his feet are, in metres
	int heading, room;
	fx size;			// ONE is 3.8 metres
	fx speed;			// metres a frame, for his waddle
	int stride;
	int face_heading;		// where his head points
	fx gape;			// how far his jaw is down, in pixels
	fx lid, pupil;			// 0 open to 1 shut; size of his pupils
	fx look_x, look_y;		// pixels
	fx brow, hop;			// pixels his brows are down, and his cap is up
	int frown, tilt;
	Hand hand[2];
	fx squash, squash_speed;
	int hair, hair_speed;
	fx glow;			// the badge on his cap, 0-1
	fx shake_x, shake_y;
	bool tongue;			// sticking out, so his mouth stays open
	bool watching;			// something at (watch_x, watch_y, watch_z)
	fx watch_x, watch_y, watch_z;
	int heat;			// below 0 is cold, above is hot; about 32 at the worst
} Wega;

extern Wega wega;

void wega_reset(void);
void wega_mood(Mood mood);
void wega_bump(fx amount);		// squash and stretch
void wega_watch(fx x, fx y, fx z);
void wega_update(void);
void wega_draw(void);
void wega_mouth(fx *x, fx *y, fx *z);
void wega_eyes(void);			// blazing
