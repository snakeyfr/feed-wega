// Music, effects, the PA system and the microphone.
#pragma once
#include "common.h"
#include "sfx.h"
#include "tunes.h"
#include "pa.h"

void sound_init(void);
void sound_step(void);			// once a frame: keeps announcements moving
void music(int tune);			// a TUNE_ number; restarts only if it changed
void music_stop(void);
void sfx(int effect, int volume, int pan);	// volume 0-255, pan 0-255 with 128 centred
void sfx_at(int effect, int volume, int pan, int rate);	// rate 1024 is normal speed
void sfx_from(int effect, int volume, fx x, fx z);	// heard from the camera
void sfx_from_at(int effect, int volume, fx x, fx z, int rate);
void feeding_scream(void);		// the clip played each time he is fed
bool feeding_scream_over(void);
void siren(bool on);			// once a frame: wails, waits a second and a half, and wails again

void pa_call(int call);			// a PA_ number; waits for the one before it
void pa_urgent(int call);		// cuts in
void pa_silence(void);
void pa_bulletin(const char *words);		// put up by whoever runs the server
#ifdef PORT
void sound_room(int size, int bright);		// how many metres across the place is that everything echoes in, and whether it is all tiles and steel
#endif
const char *pa_caption(void);		// what is being said, or NULL
bool pa_muffled(bool on);		// down in the sewer

bool talk_start(void);			// DSi: starts recording an announcement
void talk_stop(void);			// and plays it to the whole facility
int talk_level(void);			// 0-16 while recording
#define TALK_LONGEST (4 * 60)

// For talking to others as you speak.
#define MIC_CHUNK 1024
bool mic_stream(bool on);		// false if there is no microphone to be had
const s16 *mic_chunk(void);		// the next chunk, once it is full, or NULL
