// Mixes the sounds as the DS's hardware would, only more smoothly.
#include "pack.h"
#include <maxmod9.h>

#define VOICES 32
#define AS_STORED 3			// 16 bits, the low byte first, on a console that has it last

typedef struct {
	u32 id;					// 0 when free
	const u8 *data;
	u32 count, at, part, step;		// samples; part and step in 65536ths
	int left, right;
	u8 format;
	bool loops;
	bool dry;				// has all it needs recorded with it
	int near[4], index;			// the samples round this moment, which is between the second and third
	s32 wave;				// the decoder's own
} Voice;

static Voice voices[VOICES];
static u32 last_id;
static int rate;
static mm_stream music;
static s16 ready[512 * 2];
static int have, spot, music_part, near[4][2];

static const s16 steps[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
	337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
	5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};

static int sample(Voice *v, u32 i) {
	if (v->format == 1) return ((const s16 *)v->data)[i];
	if (v->format == AS_STORED) return (s16)(v->data[i * 2] | v->data[i * 2 + 1] << 8);
	if (v->format == 0) return (s8)v->data[i] << 8;
	static const s8 moves[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
	if (!i) v->wave = (s16)(v->data[0] | v->data[1] << 8), v->index = clampi(v->data[2], 0, 88);
	int code = v->data[4 + i / 2] >> (i & 1) * 4 & 15, s = steps[v->index], far = s >> 3;
	if (code & 1) far += s >> 2;
	if (code & 2) far += s >> 1;
	if (code & 4) far += s;
	v->index = clampi(v->index + moves[code & 7], 0, 88);
	return v->wave = clampi(v->wave + (code & 8 ? -far : far), -32768, 32767);
}

static void advance(Voice *v) {
	v->near[0] = v->near[1], v->near[1] = v->near[2], v->near[2] = v->near[3];
	if (++v->at >= v->count) {
		if (!v->loops) {
			if (v->at > v->count + 1) v->id = 0;
			v->near[3] = 0;
			return;
		}
		v->at = 0;
	}
	v->near[3] = sample(v, v->at);
}

// A smooth curve through the four samples; part is in 65536ths.
static inline int between(int a, int b, int c, int d, u32 part) {
	const int f = part >> 5;
	return b + ((((((3 * (b - c) + d - a) * f >> 11) + 2 * a - 5 * b + 4 * c - d) * f >> 11) + c - a) * f >> 12);
}

// ---------------------------------------------------------------- the room
// Four long pipes that feed each other, at half the rate: sound comes back later, duller and
// from all sides, for as long as the place is big.
#define PIPE 1280
static const int longs[4] = {557, 743, 947, 1163};
static struct { s16 line[4][PIPE]; int at, dull[4], out[2][2], in; } hall;
static volatile int wet, stays;				// how loud it is, and how much is left each time round, in 4096ths

void sound_room(int size, int bright) {			// metres across; 0 for none
	stays = size ? clampi(1700 + size * 95, 0, 3560) : 0;
	wet = size ? clampi(100 + size * (bright ? 16 : 10), 0, 640) : 0;
}

static void echo(int *mix, const int *send, int count) {
	static int louder;
	for (int i = 0; i < count; i += 2) {
		int in = clampi((send[i] + send[i + 1]) >> 2, -20000, 20000), got[4], all = 0;
		for (int k = 0; k < 4; k++) {
			const int from = hall.at - longs[k], v = hall.line[k][from < 0 ? from + PIPE : from];
			got[k] = hall.dull[k] += (v - hall.dull[k]) * 5 >> 3;
			all += got[k];
		}
		for (int k = 0; k < 4; k++) hall.line[k][hall.at] = clampi((in >> 1) + ((got[k] - (all >> 1)) * stays >> 12), -32768, 32767);
		if (++hall.at == PIPE) hall.at = 0;
		louder += clampi(wet - louder, -2, 2);
		for (int s = 0; s < 2; s++) {
			int now = (got[s] - got[s + 2]) * louder >> 11, last = hall.out[s][0];
			mix[i * 2 + s] += (last + now) >> 1, mix[i * 2 + 2 + s] += now;
			hall.out[s][0] = now;
		}
	}
}

static void music_next(void) {
	if (spot == have) {
		have = music.callback(256, ready, MM_STREAM_16BIT_STEREO), spot = 0;
		if (!have) return;
	}
	for (int s = 0; s < 2; s++) near[0][s] = near[1][s], near[1][s] = near[2][s], near[2][s] = near[3][s];
	near[3][0] = ready[spot * 2], near[3][1] = ready[spot * 2 + 1];
	spot++;
}

static inline int soft(int v) {				// rounds off what is too loud instead of cutting it
	int a = v < 0 ? -v : v;
	if (a > 24576) a = 24576 + (a - 24576) * 8191 / (a - 24576 + 8191);
	return v < 0 ? -a : a;
}

static void fill(s16 *out, int count) {
	static int mix[1024 * 2], send[1024];
	for (int done = 0; done < count;) {
		int n = mini(count - done, 1024);
		memset(mix, 0, n * 8);
		memset(send, 0, n * 4);
		if (music.callback) {
			int step = (u64)music.sampling_rate * 65536 / rate;
			for (int i = 0; i < n; i++) {
				for (music_part += step; music_part >= 65536; music_part -= 65536) music_next();
				for (int s = 0; s < 2; s++) mix[i * 2 + s] = between(near[0][s], near[1][s], near[2][s], near[3][s], music_part);
			}
		}
		hw_lock(true);
		for (Voice *v = voices; v < voices + VOICES; v++)
			for (int i = 0; i < n && v->id; i++) {
				int s = hw_fast ? between(v->near[0], v->near[1], v->near[2], v->near[3], v->part) : v->near[1] + ((v->near[2] - v->near[1]) * (int)(v->part >> 2) >> 14), l = s * v->left >> 8, r = s * v->right >> 8;
				mix[i * 2] += l, mix[i * 2 + 1] += r;
				if (!v->dry) send[i] += l + r;
				for (v->part += v->step; v->part >= 65536 && v->id; v->part -= 65536) advance(v);
			}
		hw_lock(false);
		echo(mix, send, n);
		for (int i = 0; i < n * 2; i++) *out++ = soft(mix[i]);
		done += n;
	}
}

// The same clips just as they were recorded, if they have the HD audio.
extern const u8 sfx_clips[], pa_clips[];
static struct { u32 clip, at, count, rate; } *better;	// clip: the top bit for announcements, and the place among those
static int betters;

static void better_load(void) {
	u32 size, head[4];
	FILE *f = pack_file("sounds.bin", &size);
	if (!f) return;
	u8 *all = malloc(size);
	if (all && fread(all, 1, size, f) == size) {
		memcpy(head, all, 4);
		if (head[0] < 200) better = (void *)(all + 4), betters = head[0];
	} else free(all);
	fclose(f);
}

static Voice *find(u32 id) {
	for (int i = 0; id && i < VOICES; i++) if (voices[i].id == id) return &voices[i];
	return NULL;
}

#ifdef SOUNDTEST
static void all_sounds(void);
#endif

void mmInit(mm_ds_system *nothing) {
	better_load();
#ifdef SOUNDTEST
	all_sounds();
#endif
	hw_sound(fill, &rate);
}

static void loud(Voice *v, int volume, int pan) { v->left = volume * (256 - pan) >> 8, v->right = volume * pan >> 8; }

mm_sfxhand mmEffectEx(const mm_sound_effect *e) {
	const mm_ds_sample *s = e->sample;
	if (!rate) return 0;
	Voice v = {.data = s->data, .format = s->format, .loops = s->repeat_mode == 1, .dry = s->format == 1};
	v.count = s->format == 2 ? (s->length * 4 - 4) * 2 : s->format == 1 ? s->length * 2 : s->length * 4;
	v.step = (u64)s->base_rate * 32 * e->rate * 64 / rate;		// base_rate is in 32nds of a thousand and a bit
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	extern const u8 clips_end[];			// the game's own clips; what is made here, such as speech, is in the right order already
	if (v.format == 1 && v.data >= pa_clips && v.data < clips_end) v.format = AS_STORED;
#endif
	const u32 clip = v.data >= pa_clips && v.data < sfx_clips ? 0x80000000u | (v.data - pa_clips) : (u32)(v.data - sfx_clips);
	for (int i = 0; i < betters; i++) if (better[i].clip == clip) {
		v.data = (const u8 *)better - 4 + better[i].at, v.format = 1, v.count = better[i].count;
		v.step = (u64)better[i].rate * e->rate * 64 / rate;
		break;
	}
	loud(&v, e->volume, e->panning);
	v.near[0] = v.near[1] = sample(&v, 0);
	v.near[2] = sample(&v, 1), v.near[3] = sample(&v, 2);
	v.at = 2;
	hw_lock(true);
	Voice *to = NULL;
	for (int i = 0; i < VOICES && !to; i++) if (!voices[i].id) to = &voices[i];
	if (to) {
		if (!++last_id) last_id = 1;
		v.id = last_id;
		*to = v;
	}
	hw_lock(false);
	return to ? v.id : 0;
}

void mmEffectCancel(mm_sfxhand id) {
	hw_lock(true);
	Voice *v = find(id);
	if (v) v->id = 0;
	hw_lock(false);
}

void mmEffectVolume(mm_sfxhand id, int volume) {
	hw_lock(true);
	Voice *v = find(id);
	if (v) loud(v, volume, 128);
	hw_lock(false);
}

void mmStreamOpen(mm_stream *s) { music = *s; }

#ifdef SOUNDTEST			// a test build writes down what every clip sounds like; tools/check_sounds.py compares them with the recordings
#include "pa.h"
#include "sfx.h"

static void all_sounds(void) {
	static s16 out[512 * 2];
	FILE *f = fopen("shots/clips.raw", "wb");
	rate = 48000;
	for (int i = 0; f && i < SFX_COUNT + (int)(sizeof(pa_takes) / sizeof(*pa_takes)); i++) {
		mm_ds_sample clip = i < SFX_COUNT ? sfx_samples[i] : (mm_ds_sample){.length = pa_takes[i - SFX_COUNT].size / 4, .format = 2, .repeat_mode = 2,
			.base_rate = pa_takes[i - SFX_COUNT].rate * 1024 / 32768, .data = pa_clips + pa_takes[i - SFX_COUNT].at};
		mm_sound_effect e = {.sample = &clip, .rate = 1024, .volume = 255, .panning = 128};
		for (u32 id = mmEffectEx(&e); find(id);) fill(out, 512), fwrite(out, 1, sizeof(out), f);
		memset(out, 0x55, sizeof(out)), fwrite(out, 1, sizeof(out), f);		// where one ends
	}
	if (f) fclose(f);
	exit(0);
}
#endif

// ---------------------------------------------------------- the microphone
static void (*heard)(void *, void *, size_t);
static s16 *mic_to;
static int mic_size, mic_at;

void micSetCallback(void (*call)(void *, void *, size_t), void *user) { heard = call; }
bool micStart(void *buffer, size_t size, int format, int mode) {
	mic_to = buffer, mic_size = size / 2, mic_at = 0;
	return hw_mic(true);
}
void micStop(void) { hw_mic(false), mic_size = 0; }
void port_mic_step(void) {
	while (mic_size) {
		int n = hw_mic_take(mic_to + mic_at, mic_size - mic_at);
		if (n <= 0) return;
		if ((mic_at += n) == mic_size) mic_at = 0, heard(NULL, mic_to, mic_size * 2);
	}
}
