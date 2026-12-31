#include "sound.h"
#include "save.h"
#include "tape.h"
#include "view.h"
#include <maxmod9.h>

#define SCREAM_FRAMES 186		// the clip runs 3.1 seconds
#define MUSIC_LEVEL 124			// of 256
#define QUEUE 5
#define CHIME_FRAMES 62
#define MIC_SAMPLES 512
#define TALK_RATE 8182			// the DSi's 32.73 kHz over four
#define TALK_SAMPLES (TALK_RATE * 4)

static int level = MUSIC_LEVEL;
static mm_sfxhand scream, voice;
static u32 scream_end;

static u8 queue[QUEUE];
static int waiting, saying = -1, said_for, say_until;
static bool own_words, muffled;		// the player's recording is what is playing

#define SIREN_FRAMES (SFX_SIREN_MS * 60 / 1003)
#define SIREN_PAUSE 90			// a second and a half of quiet between one and the next
static mm_sfxhand wail[2];		// one for each side, which makes it twice as loud
static int siren_at;

static s16 mic_data[MIC_SAMPLES] ALIGN(32);
static s16 talk[TALK_SAMPLES] ALIGN(32);
static volatile int talked, loudness;
static volatile bool recording, streaming;
static s16 stream[4][MIC_CHUNK];	// a chunk is read while the next fills
static volatile u32 streamed;		// samples
static u32 taken;			// chunks

static void mic_heard(void *user, void *buf, size_t size) {
	const s16 *in = buf;
	int total = 0;
	DC_InvalidateRange(buf, size);
	for (int i = 0; i < MIC_SAMPLES; i++) {
		total += absi(in[i]);
		if (recording && talked < TALK_SAMPLES) talk[talked++] = in[i];
	}
	if (streaming) memcpy(&stream[streamed / MIC_CHUNK % 4][streamed % MIC_CHUNK], in, MIC_SAMPLES * 2), streamed += MIC_SAMPLES;
	loudness = total / MIC_SAMPLES;
}

static void mic_ready(void) {
	static bool ready;
	if (ready) return;
	ready = true;
	micInit();
	pmMicSetAmp(true, PmMicGain_80);
	micSetCallback(mic_heard, NULL);
	micSetDmaRate(MicRate_Div4);
}

void sound_init(void) {
	mm_ds_system nothing = {0};		// every sound is handed over as it is played
	mmInit(&nothing);
	soundSetMixerVolume(127);		// it starts out at 100
	if (dsi) mic_ready();
}

void music(int tune) { tape_play(tune); }
void music_stop(void) { tape_play(-1); }

static int by(int volume, int setting) { return volume * clampi(setting, 0, LOUDEST) / LOUDEST; }		// as loud as the settings say

static bool speaking(void) { return own_words || (saying >= 0 && said_for >= CHIME_FRAMES && pa_calls[saying].takes); }

static mm_sfxhand play(int effect, int volume, int pan, int rate) {
	if (speaking() && effect != SFX_SIREN) volume = volume * 9 / 16;		// make way for the announcement
	volume = by(clampi(volume, 0, 255), effect == SFX_CHIME ? progress.speech : progress.sounds);
	if (!volume) return 0;
	mm_sound_effect e = {{.sample = (mm_ds_sample *)&sfx_samples[effect]}, rate, 0, volume, clampi(pan, 0, 255)};
	return mmEffectEx(&e);
}

void sfx(int effect, int volume, int pan) { play(effect, volume, pan, 1024); }
void sfx_at(int effect, int volume, int pan, int rate) { play(effect, volume, pan, rate); }

void sfx_from_at(int effect, int volume, fx x, fx z, int rate) {
	fx dx = x - cam.x, dz = z - cam.z, away = length2(dx, dz);
	int loud = volume * FX(7) / (FX(7) + away), pan = 128;
	if (away > FX(0.3)) pan += fmul(divf32(fmul(dx, cosine(cam.yaw)) + fmul(dz, wave(cam.yaw)), away), 80);
	if (loud > 6) play(effect, loud, pan, rate);
}

void sfx_from(int effect, int volume, fx x, fx z) { sfx_from_at(effect, volume, x, z, rnd_in(980, 1070)); }

void feeding_scream(void) {
	if (scream) mmEffectCancel(scream);
	int rate = rnd_in(975, 1095);		// no two suppers sound quite the same
	fx away = length2(LAIR_X - cam.x, LAIR_Z - cam.z);
	scream = play(SFX_SCREAM_FEED, clampi(265 - away / 700, 110, 255), 128, rate);
	scream_end = frame + SCREAM_FRAMES * 1024 / rate;
}

bool feeding_scream_over(void) { return frame >= scream_end; }

void siren(bool on) {
	if (!on) {
		for (int i = 0; i < 2; i++) if (wail[i]) mmEffectCancel(wail[i]), wail[i] = 0;
		siren_at = 0;
		return;
	}
	if (siren_at == 0) for (int i = 0; i < 2; i++) wail[i] = play(SFX_SIREN, muffled ? 30 : saying >= 0 && pa_calls[saying].takes ? 80 : 205, i * 255, 1024);
	if (++siren_at >= SIREN_FRAMES + SIREN_PAUSE) siren_at = 0;
}

// ------------------------------------------------------------ the PA system
static mm_sfxhand play_clip(const void *data, u32 bytes, int format, int rate, int volume) {
	static mm_ds_sample clip;		// has to outlive the call
	clip = (mm_ds_sample){.loop_start = 0, .length = bytes / 4, .format = format, .repeat_mode = 2, .base_rate = rate * 1024 / 32768, .data = (void *)data};
	mm_sound_effect e = {.sample = &clip, .rate = 1024, .handle = 0, .volume = by(volume, progress.speech), .panning = 128};
	return mmEffectEx(&e);
}

static char bulletin[64];
static int bulletin_time;

static void begin(int call) {
	saying = call;
	said_for = 0;
	say_until = CHIME_FRAMES + 170;
	play(SFX_CHIME, muffled ? 90 : 190, 128, 1024);
}

void pa_call(int call) {
	if (saying == call) return;
	for (int i = 0; i < waiting; i++) if (queue[i] == call) return;
	if (saying < 0 && !own_words) begin(call);
	else if (waiting < QUEUE) queue[waiting++] = call;
}

void pa_silence(void) {
	if (voice) mmEffectCancel(voice);
	voice = 0;
	waiting = 0;
	saying = -1;
	own_words = false;
}

void pa_urgent(int call) {
	pa_silence();
	begin(call);
}

bool pa_muffled(bool on) { return muffled = on; }

void pa_bulletin(const char *words) {
	strlcpy(bulletin, words, sizeof(bulletin));
	bulletin_time = 600;		// ten seconds
	play(SFX_CHIME, 230, 128, 1200);
}

const char *pa_caption(void) { return bulletin_time ? bulletin : own_words ? "(your announcement)" : saying >= 0 ? pa_calls[saying].caption : NULL; }

void sound_step(void) {
	if (bulletin_time) bulletin_time--;
	bool busy = saying >= 0 || own_words || recording || (siren_at && siren_at < SIREN_FRAMES) || !feeding_scream_over();
	int want = saying >= 0 || own_words || streaming ? MUSIC_LEVEL / 4 : busy ? MUSIC_LEVEL / 2 : MUSIC_LEVEL;
	level += clampi(want - level, -8, 3);
	tape_step(by(level, progress.music));
	if (own_words && ++said_for >= say_until) own_words = false, voice = 0;
	if (saying >= 0) {
		if (++said_for == CHIME_FRAMES && pa_calls[saying].takes) {
			int take = pa_calls[saying].first + rnd_to(pa_calls[saying].takes);
			voice = play_clip(pa_clips + pa_takes[take].at, pa_takes[take].size, 2, pa_takes[take].rate, muffled ? 170 : 255);
			say_until = CHIME_FRAMES + pa_takes[take].frames + 20;
		}
		if (said_for >= say_until) saying = -1, voice = 0;
	}
	if (saying < 0 && !own_words && waiting) {
		int next = queue[0];
		waiting--;
		for (int i = 0; i < waiting; i++) queue[i] = queue[i + 1];
		begin(next);
	}
}

// ---------------------------------------------------------- the microphone
bool talk_start(void) {
	if (!EARS || recording || streaming) return false;
	mic_ready();
	pa_silence();
	talked = loudness = 0;
	recording = micStart(mic_data, sizeof(mic_data), MicFmt_Pcm16, MicMode_Repeat);
	return recording;
}

bool mic_stream(bool on) {
	if (on == streaming) return on;
	if (!on) {
		streaming = false;
		micStop();
		return false;
	}
	mic_ready();
	streamed = taken = loudness = 0;
#ifdef AUTOPLAY
	return streaming = true;
#endif
	return streaming = micStart(mic_data, sizeof(mic_data), MicFmt_Pcm16, MicMode_Repeat);
}

const s16 *mic_chunk(void) {
#ifdef AUTOPLAY						// a test build hums instead
	static int due;
	if ((due += 8182) >= MIC_CHUNK * 60) {
		due -= MIC_CHUNK * 60;
		for (int i = 0; i < MIC_CHUNK; i++, streamed++) stream[streamed / MIC_CHUNK % 4][i] = wave(streamed * 32768 / 24 & 32767) * 2;
		loudness = 3000;
	}
#endif
	if (streamed / MIC_CHUNK <= taken) return NULL;
	if (streamed / MIC_CHUNK - taken > 3) taken = streamed / MIC_CHUNK - 1;	// fell behind
	return stream[taken++ % 4];
}

int talk_level(void) { return recording || streaming ? clampi(loudness / 400, 0, 16) : 0; }

void talk_stop(void) {
	if (!recording) return;
	recording = false;
	micStop();
	int count = talked & ~1;
	if (count < TALK_RATE / 4) return;	// too short to be anything
	int peak = 1;
	for (int i = 0; i < count; i++) peak = maxi(peak, absi(talk[i]));
	int gain = mini(30000 * 256 / peak, 256 * 12);
	for (int i = 0; i < count; i++) talk[i] = clampi(talk[i] * gain >> 8, -32000, 32000);
	DC_FlushRange(talk, count * 2);
	voice = play_clip(talk, count * 2, 1, TALK_RATE, 255);
	own_words = true;
	said_for = 0;
	say_until = count * 60 / TALK_RATE + 15;
}
