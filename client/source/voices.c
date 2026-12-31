// Push to talk. Speech is squeezed to four bits a sample and sent in packets of an eighth
// of a second. Each speaker has a ring of sound that plays round and round, a quarter of a
// second behind what is being written into it, which hides the bumps in the line.
#include "net.h"
#include "online.h"
#include "view.h"
#include <maxmod9.h>

#define RATE 8182
#define PACKET MIC_CHUNK
#define RING (PACKET * 4)
#define LEAD (PACKET * 2)
#define VOICES 3
#define SEND_VOICE 4

typedef struct {
	s16 data[RING] ALIGN(32);
	mm_ds_sample clip;
	mm_sfxhand sound;
	int who;				// or -1
	u32 wrote;				// samples since it began
	u64 began;
} Voice;

static Voice voices[VOICES];
static bool on_air;
static int predicted, step_at, sequence, loudest;
u32 muted;
int last_heard = -1;

// ------------------------------------------------------- squeezing: IMA ADPCM
static const s16 steps[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
	337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
	5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
static const s8 moves[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static void unfold(int code, int *value, int *at) {
	int step = steps[*at], change = step >> 3;
	if (code & 4) change += step;
	if (code & 2) change += step >> 1;
	if (code & 1) change += step >> 2;
	*value = clampi(*value + (code & 8 ? -change : change), -32768, 32767);
	*at = clampi(*at + moves[code & 7], 0, 88);
}

static int fold(int sample, int *value, int *at) {
	int step = steps[*at], away = sample - *value, code = 0;
	if (away < 0) code = 8, away = -away;
	if (away >= step) code |= 4, away -= step;
	if (away >= step >> 1) code |= 2, away -= step >> 1;
	if (away >= step >> 2) code |= 1;
	unfold(code, value, at);
	return code;
}

// ------------------------------------------------------------- listening
static u32 played(const Voice *v) { return (u32)((tickGetCount() - v->began) * RATE / TICK_FREQ); }

static void hush(Voice *v) {
	if (v->who >= 0) mmEffectCancel(v->sound);
	v->who = -1;
}

void voices_reset(void) {
	for (int i = 0; i < VOICES; i++) {
		if (voices[i].clip.data) hush(&voices[i]);
		voices[i].who = -1;
	}
	if (on_air) mic_stream(false);
	on_air = false;
	muted = 0;
	last_heard = -1;
}

static int loudness_of(int who, bool loud) {
	fx away = length2(people[who].x - player.x, people[who].z - player.z);
	return loud ? 255 : clampi(255 - away * 11 / ONE, 60, 255);
}

void voices_hear(int who, bool loud, const u8 *data, int size) {
	if (who >= PEOPLE || size < 5 || muted >> who & 1 || progress.deaf) return;
	people[who].talking = 20;
	last_heard = who;
	Voice *v = NULL;
	for (int i = 0; i < VOICES; i++) if (voices[i].who == who) v = &voices[i];
	for (int i = 0; i < VOICES && !v; i++) if (voices[i].who < 0) v = &voices[i];
	if (!v) return;
	if (v->who < 0) {
		memset(v->data, 0, sizeof(v->data));
		DC_FlushRange(v->data, sizeof(v->data));
		v->who = who;
		v->wrote = LEAD;
		v->began = tickGetCount();
		v->clip = (mm_ds_sample){.loop_start = 0, .length = RING / 2, .format = 1, .repeat_mode = 1, .base_rate = RATE * 1024 / 32768, .data = v->data};
		mm_sound_effect e = {.sample = &v->clip, .rate = 1024, .handle = 0, .volume = loudness_of(who, loud), .panning = 128};
		v->sound = mmEffectEx(&e);
	} else mmEffectVolume(v->sound, loudness_of(who, loud));
	int count = mini((size - 3) * 2, PACKET), at = clampi(data[0], 0, 88), value = (s16)(data[1] | data[2] << 8);
	if (v->wrote - played(v) > RING - PACKET - 64) return;		// too far ahead of itself
	for (int i = 0; i < count; i++) {
		unfold(data[3 + i / 2] >> (i & 1 ? 4 : 0) & 15, &value, &at);
		v->data[(v->wrote + i) % RING] = value;
	}
	v->wrote += count;
	int room = RING - 64 - (int)(v->wrote - played(v));
	for (int i = 0; i < mini(room, PACKET); i++) v->data[(v->wrote + i) % RING] = 0;	// silence, if nothing follows
	DC_FlushRange(v->data, sizeof(v->data));
}

// --------------------------------------------------------------- talking
static void send(const s16 *in, bool loud) {
	u8 out[6 + PACKET / 2] = {SEND_VOICE, loud, sequence++, step_at, predicted, predicted >> 8};
	int peak = 1;
	for (int i = 0; i < PACKET; i++) peak = maxi(peak, absi(in[i]));
	loudest = maxi(peak, loudest - loudest / 8);			// turns quiet voices up, a little behind them
	int gain = clampi(24000 * 256 / loudest, 256, 256 * 10);
	for (int i = 0; i < PACKET; i++) out[6 + i / 2] |= fold(clampi(in[i] * gain >> 8, -32000, 32000), &predicted, &step_at) << (i & 1 ? 4 : 0);
	net_send(out, sizeof(out));
}

bool voices_on_air(void) { return on_air; }

void voices_step(bool talk, bool loud) {
	for (int i = 0; i < VOICES; i++) {
		Voice *v = &voices[i];
		if (v->who >= 0 && (played(v) >= v->wrote || muted >> v->who & 1 || progress.deaf)) hush(v);
	}
	if (talk && !on_air) {
		on_air = mic_stream(true);
		predicted = step_at = 0;
		loudest = 3000;
	} else if (!talk && on_air) {
		mic_stream(false);
		on_air = false;
	}
	const s16 *chunk;
	while (on_air && (chunk = mic_chunk())) send(chunk, loud);
}

void voices_draw(int y) {
	if (on_air) {
		int up = 2 + talk_level();
		flat_text(6, y, "Talking", RGB15(31, 12, 10));
		for (int i = 0; i < 6; i++) flat_fill(48 + i * 4, y + 8 - mini(9, up * (3 + (i * 7 + frame / 4) % 4) / 5), 2, 1 + mini(9, up * (3 + (i * 7 + frame / 4) % 4) / 5), RGB15(31, 12, 10), 31);
		return;
	}
	if (last_heard < 0 || !people[last_heard].talking) return;
	char text[40];
	sniprintf(text, sizeof(text), "%s )))", person_called(&people[last_heard]));
	flat_text(6, y, text, people[last_heard].friendly ? RGB15(12, 31, 12) : WHITE);
}
