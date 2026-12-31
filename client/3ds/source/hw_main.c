// The rest of the 3DS: buttons, sticks, sound, the microphone, Wi-Fi and the SD card.
#include "hw_3ds.h"
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RATE 32728
#define MOMENT 546				// samples in one frame
#define MOMENTS 4

extern int __system_argc;
extern char **__system_argv;

const char *const hw_files = "romfs:/", *const hw_saves = "sdmc:/3ds/feed_wega/";
const uint64_t hw_ticks_a_second = SYSCLOCK_ARM11;
const int hw_device = HW_DEVICE_3DS;
bool hw_fast, hw_two_sticks, hw_one_screen = false;
const bool hw_ears = true;
u32 __ctru_heap_size = 14 << 20;			// all the rest is for what the graphics hardware reads

void say(const char *what) {
	static errorConf box;
	errorInit(&box, ERROR_TEXT_WORD_WRAP, CFG_LANGUAGE_EN);
	errorText(&box, what);
	errorDisp(&box);
}

void stop(const char *why) {
	say(why);
	exit(1);
}

static void the_end(void) {
	sound_stop();
	relief_stop();
	video_stop();
	if (hw_two_sticks) irrstExit();
	romfsExit();
}

void hw_init(void) {
	APT_CheckNew3DS(&hw_fast);
	osSetSpeedupEnable(true);			// three times as fast, and more to remember things in
	if (hw_fast && R_SUCCEEDED(irrstInit())) hw_two_sticks = true;
	romfsInit();
	video_start();
	atexit(the_end);
}

bool hw_running(void) { return aptMainLoop(); }
uint64_t hw_ticks(void) { return svcGetSystemTick(); }

// --------------------------------------------------------------- the controls
static bool feels;
static float degrees;				// a second, for each step of what the gyroscope says

void hw_motion(bool on) {
	if (on == feels) return;
	feels = on;
	if (on) HIDUSER_EnableAccelerometer(), HIDUSER_EnableGyroscope(), HIDUSER_GetGyroscopeRawToDpsCoefficient(&degrees);
	else HIDUSER_DisableGyroscope(), HIDUSER_DisableAccelerometer();
}

static int from_stick(int v, int still, int most) {	// nothing near the middle, and then evenly up to 4096
	int a = abs(v) - still;
	if (a <= 0) return 0;
	a = a * 4096 / (most - still);
	return v < 0 ? -(a > 4096 ? 4096 : a) : a > 4096 ? 4096 : a;
}

void hw_input(HwInput *in) {
	static const struct { u32 theirs, ours; } buttons[] = {
		{KEY_A, 1}, {KEY_B, 2}, {KEY_SELECT, 4}, {KEY_START, 8}, {KEY_DRIGHT, 16}, {KEY_DLEFT, 32}, {KEY_DUP, 64}, {KEY_DDOWN, 128},
		{KEY_R, 256}, {KEY_L, 512}, {KEY_X, 1024}, {KEY_Y, 2048}, {KEY_ZR, 1}, {KEY_ZL, 2},
	};
	hidScanInput();
	u32 held = hidKeysHeld();
	in->keys = 0;
	for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); i++) if (held & buttons[i].theirs) in->keys |= buttons[i].ours;
	touchPosition at;
	hidTouchRead(&at);
	in->touch = held & KEY_TOUCH;
	if (in->touch) in->x = at.px * 4 / 5, in->y = at.py * 4 / 5;
	circlePosition stick = {0}, nub = {0};
	hidCircleRead(&stick);
	if (hw_two_sticks) irrstCstickRead(&nub);
	in->walk_x = from_stick(stick.dx, 22, 145), in->walk_y = from_stick(stick.dy, 22, 145);
	in->look_x = from_stick(nub.dx, 14, 120), in->look_y = from_stick(nub.dy, 14, 120);
	in->turn = in->tilt = 0;
	if (!feels) return;
	// Turning about whatever is up at the moment, however the console is held. The library calls
	// the axis out of the touch screen y for one and z for the other; pull points down, x to the left.
	angularRate spin;
	accelVector pull;
	hidGyroRead(&spin), hidAccelRead(&pull);
	float weight = sqrtf(pull.y * (float)pull.y + pull.z * (float)pull.z) + 1, step = degrees / 60 * (32768 / 360.0f);
	float round = (spin.z * (float)pull.y + spin.y * (float)pull.z) / weight, over = spin.x;
	if (fabsf(round * degrees) > 1.5f) in->turn = round * step;
	if (fabsf(over * degrees) > 1.5f) in->tilt = -over * step;
}

// ---------------------------------------------------------------------- sound
static void (*filler)(int16_t *, int);
static ndspWaveBuf moments[MOMENTS];
static s16 *samples;
static LightEvent wanted;
static RecursiveLock lock;
static Thread mixer;
static volatile bool ending;

static void wake(void *nothing) { LightEvent_Signal(&wanted); }

static void mix(void *nothing) {
	while (!ending) {
		for (int i = 0; i < MOMENTS; i++) {
			if (moments[i].status != NDSP_WBUF_DONE && moments[i].status != NDSP_WBUF_FREE) continue;
			filler(moments[i].data_pcm16, MOMENT);
#ifdef AUTOPLAY
			static s16 *heard;			// what it sounded like, for checking
			static int much;
			if (!heard) heard = linearAlloc(14 * RATE * 4);
			if (heard && much >= 0 && much + MOMENT <= 14 * RATE) memcpy(heard + much * 2, moments[i].data_pcm16, MOMENT * 4), much += MOMENT;
			else if (heard && much > 0) {
				FILE *f = fopen("sdmc:/shots/sound.raw", "wb");
				if (f) fwrite(heard, 4, much, f), fclose(f);
				much = -1;
			}
#endif
			DSP_FlushDataCache(moments[i].data_pcm16, MOMENT * 4);
			ndspChnWaveBufAdd(0, &moments[i]);
		}
		LightEvent_Wait(&wanted);
	}
}

void hw_sound(void (*fill)(int16_t *, int), int *rate) {
	RecursiveLock_Init(&lock);
	if (R_FAILED(ndspInit())) {
		say("There will be no sound: the console's sound program is missing from the SD card.\n\nRun the free DSP1 app once to put it there (it makes 3ds/dspfirm.cdc), then start the game again.");
		return;
	}
	filler = fill;
	*rate = RATE;
	samples = linearAlloc(MOMENTS * MOMENT * 4);
	memset(samples, 0, MOMENTS * MOMENT * 4);
	u8 chosen = 1;					// mono, stereo or surround, as in the console's own settings
	if (R_SUCCEEDED(cfguInit())) CFGU_GetConfigInfoBlk2(1, 0x00070001, &chosen), cfguExit();
	ndspSetOutputMode(chosen == 0 ? NDSP_OUTPUT_MONO : chosen == 2 ? NDSP_OUTPUT_SURROUND : NDSP_OUTPUT_STEREO);
	ndspChnSetInterp(0, NDSP_INTERP_NONE);
	ndspChnSetRate(0, RATE);
	ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
	for (int i = 0; i < MOMENTS; i++) moments[i] = (ndspWaveBuf){.data_pcm16 = samples + i * MOMENT * 2, .nsamples = MOMENT};
	LightEvent_Init(&wanted, RESET_ONESHOT);
	ndspSetCallback(wake, NULL);
	s32 mine = 0x30;
	svcGetThreadPriority(&mine, CUR_THREAD_HANDLE);
	if (hw_fast) mixer = threadCreate(mix, NULL, 16384, 0x18, 2, false);	// on a processor of its own
	if (!mixer) APT_SetAppCpuTimeLimit(30), mixer = threadCreate(mix, NULL, 16384, mine - 1, -2, false);
}

void sound_stop(void) {
	if (!mixer) return;
	ending = true;
	LightEvent_Signal(&wanted);
	threadJoin(mixer, 1000000000);
	threadFree(mixer);
	ndspExit();
}

void hw_lock(bool on) {
	if (on) RecursiveLock_Lock(&lock);
	else RecursiveLock_Unlock(&lock);
}

// ------------------------------------------------------------- the microphone
#define EAR 0x10000
static u8 *ear;
static u32 heard;

bool hw_mic(bool on) {
	if (!on) {
		MICU_StopSampling();
		return false;
	}
	if (!ear) {
		ear = memalign(0x1000, EAR);
		if (!ear || R_FAILED(micInit(ear, EAR))) return false;
		MICU_SetGain(70);
	}
	heard = 0;
	return R_SUCCEEDED(MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED, MICU_SAMPLE_RATE_8180, 0, micGetSampleDataSize(), true));
}

int hw_mic_take(int16_t *out, int most) {
	u32 size = micGetSampleDataSize(), upto = micGetLastSampleOffset() & ~1u;
	int n = 0;
	for (; n < most && heard != upto; n++) {
		*out++ = *(s16 *)(ear + heard);
		if ((heard += 2) >= size) heard = 0;
	}
	return n;
}

// ---------------------------------------------------------------------- Wi-Fi
static bool online;

bool hw_net(bool on) {
	static u32 *room;
	if (on == online) return true;
	if (!on) {
		online = false;
		return true;			// the link stays up; the system looks after it
	}
	if (!room) {
		room = memalign(0x1000, 0x100000);
		if (!room) return false;
		acInit();
		if (R_FAILED(socInit(room, 0x100000))) {
			free(room);
			room = NULL;
			return false;
		}
	}
	return online = true;
}

int hw_net_joined(void) {
	u32 how = 0;
	return R_SUCCEEDED(ACU_GetStatus(&how)) && how == 3 ? 1 : 0;
}

void hw_nap(void) { svcSleepThread(2000000); }

static void run(void *what) {
	void **both = what;
	((int (*)(void *))both[0])(both[1]);
	free(both);
}
void hw_thread(int (*what)(void *), void *arg) {
	void **both = malloc(2 * sizeof(void *));
	both[0] = what, both[1] = arg;
	s32 mine = 0x30;
	svcGetThreadPriority(&mine, CUR_THREAD_HANDLE);
	threadCreate(run, both, 32768, mine + 1, -2, true);
}

// ---------------------------------------------------------------- the SD card
bool hw_card(void) {
	mkdir("sdmc:/3ds", 0777);
	mkdir("sdmc:/3ds/feed_wega", 0777);
	return !chdir("sdmc:/3ds/feed_wega");
}

int hw_card_free(void) {
	FS_ArchiveResource r;
	if (R_FAILED(FSUSER_GetArchiveResource(&r, SYSTEM_MEDIATYPE_SD))) return 0;
	return (u64)r.freeClusters * r.clusterSize / 1000000;
}

const char *hw_own_file(void) {
#if HDTEST == 3
	return "sdmc:/3ds/feed_wega/self.3dsx";	// the emulator does not say where a game was started from
#endif
	// that is for a .3dsx; the system keeps the others, and hw_install() is for those
	if (!envIsHomebrew() || __system_argc < 1 || !__system_argv[0]) return NULL;
	const char *path = __system_argv[0];
	int n = strlen(path);
	return n > 5 && !strcasecmp(path + n - 5, ".3dsx") && !access(path, F_OK) ? path : NULL;
}

void hw_let_go(bool yes) {
	if (yes) romfsExit();
	else romfsInit();
}

// ---------------------------------------------- a game that the system keeps
bool hw_installed(void) { return !envIsHomebrew(); }

bool hw_install(FILE *file, int size, void (*step)(int done, int of)) {
	static u8 some[0x10000];
	Handle to;
	if (R_FAILED(amInit())) return false;
	aptSetHomeAllowed(false), aptSetSleepAllowed(false);
	bool good = R_SUCCEEDED(AM_StartCiaInstall(MEDIATYPE_SD, &to));
	if (good) {
		int at = 0;
		while (good && at < size) {
			const u32 n = size - at < (int)sizeof(some) ? size - at : (int)sizeof(some);
			u32 went = 0;
			good = fread(some, 1, n, file) == n && R_SUCCEEDED(FSFILE_Write(to, &went, at, some, n, FS_WRITE_FLUSH)) && went == n;
			at += n;
			if (!(at / sizeof(some) % 8)) step(at, size);
		}
		if (good) good = R_SUCCEEDED(AM_FinishCiaInstall(to));	// until this the old one is as it was
		else AM_CancelCIAInstall(to);
	}
	aptSetHomeAllowed(true), aptSetSleepAllowed(true);
	amExit();
	return good;
}
