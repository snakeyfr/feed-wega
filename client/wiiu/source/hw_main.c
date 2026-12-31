// The rest of the Wii U: the GamePad and other controllers, sound, the microphone, threads, the
// internet and the SD card.
#include "hw_wiiu.h"
#include "../../port/folder.h"
#include <coreinit/cache.h>
#include <coreinit/event.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <malloc.h>
#include <math.h>
#include <mic/mic.h>
#include <nn/ac.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sysapp/launch.h>
#include <unistd.h>
#include <vpad/input.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/proc.h>

#define RATE 48000
#define MOMENT 800				// samples in one frame
#define MOMENTS 4
#define HOME "/vol/external01/wiiu/apps/feed_wega"
#define PROGRAM "feed_wega.wuhb"

const char *const hw_files = "", *const hw_saves = "";		// everything is in the game's folder on the SD card
const uint64_t hw_ticks_a_second = 248625000 / 4;
const int hw_device = HW_DEVICE_WIIU;
bool hw_fast = true, hw_two_sticks = true;
const bool hw_ears = true;
static bool card, over;

#ifdef AUTOPLAY
void note(const char *format, ...) {
	char line[256];
	va_list all;
	va_start(all, format);
	vsnprintf(line, sizeof(line), format, all);
	va_end(all);
	FILE *f = fopen("notes.txt", "a");
	if (f) fprintf(f, "%s\n", line), fclose(f);
}
#endif

static bool running(void) {
	if (!over && !WHBProcIsRunning()) over = true;
	return !over;
}

__attribute__((noreturn)) static void say(const char *what, const char *more) {
	NOTE("stopped: %s", what)
	video_stop();
	NOTE("picture closed")
	WHBLogConsoleInit();
	NOTE("text screen open")
	WHBLogConsoleSetColor(0x20103000);
	const char *const lines[] = {"", "", "", "   Feed Wega", "", what, "", more, "", "", "   Press HOME to leave."};
	for (unsigned i = 0; i < sizeof(lines) / sizeof(*lines); i++) WHBLogPrint(lines[i]);
	NOTE("text written")
	while (running()) { WHBLogConsoleDraw(); NOTE("shown") OSSleepTicks(OSMillisecondsToTicks(50)); }
	WHBLogConsoleFree();
	exit(1);
}

void stop(const char *why) {
	char what[128];
	snprintf(what, sizeof(what), "   %s", why);
	say(what, "   Put the whole feed_wega folder into wiiu/apps on the SD card.");
}

static void net_stop(void);
static void the_end(void) {
	static bool once;
	if (once) return;
	once = true;
	sound_stop();
	relief_stop();
	video_stop();
	net_stop();
	KPADShutdown();
	if (!over) SYSLaunchMenu();
	while (running()) OSSleepTicks(OSMillisecondsToTicks(10));
	WHBProcShutdown();
}

void hw_init(void) {
	WHBProcInit();
	card = !chdir(HOME);
#ifdef AUTOPLAY
	remove("notes.txt");
	freopen("notes_shared.txt", "w", stderr);
	setvbuf(stderr, NULL, _IONBF, 0);
#endif
	if (!card) stop("The game's folder is not on the SD card.");
	const int how = folder_finish();		// a patch, if the power went while one was being installed
	NOTE("patch: %d", how)
	if (how == FOLDER_AGAIN) say("   The patch is installed.", "   Start the game again.");
	if (how == FOLDER_STUCK) say("   A patch could not be installed.", "   Copy the feed_wega folder to the SD card again, and delete patch.go there.");
	if (access("world.bin", F_OK)) stop("The game's files are missing.");
	WPADEnableURCC(TRUE);				// Pro Controllers
	KPADInit();
	atexit(the_end);
	video_start();
	NOTE("started")
}

bool hw_running(void) {
#ifdef STOP_AFTER
	static int frames;
	if (++frames > STOP_AFTER) return false;
#endif
	return running();
}
uint64_t hw_ticks(void) { return OSGetSystemTime(); }
void hw_motion(bool on) { }

// --------------------------------------------------------------- the controls
// With the GamePad everything is as on the DS: the map and the menus are in your hands, and the pen
// is a finger. Press its right stick in and it shows the television's picture instead. With anything
// else Minus brings the map up on the television. A Wii Remote points: at the panel it is the pen,
// and near the edges of the picture it turns you. Sticks move a pen of their own over the panel.
enum { A = 1, B = 2, MINUS = 4, PLUS = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, R = 256, L = 512, X = 1024, Y = 2048 };
typedef struct { uint32_t theirs, ours; } Pair;
static uint32_t ours(const Pair *pairs, int count, uint32_t held) {
	uint32_t keys = 0;
	for (int i = 0; i < count; i++) if (held & pairs[i].theirs) keys |= pairs[i].ours;
	return keys;
}
#define OURS(from, held) ours(from, sizeof(from) / sizeof(*from), held)

static float still(float v) {			// nothing near the middle, and then evenly up to 1
	float a = (fabsf(v) - 0.14f) / 0.8f;
	a = !(a > 0) ? 0 : a > 1 ? 1 : a;
	return v < 0 ? -a : a;
}
static float from_edge(float v) { float a = (fabsf(v) - 0.3f) / 0.6f; a = a < 0 ? 0 : a > 1 ? 1 : a; return v < 0 ? -a : a; }

typedef struct {
	uint32_t keys;
	float walk_x, walk_y, look_x, look_y;
	bool there, touch, flip;		// flip: what the GamePad shows
	float x, y;				// where it is touched, in 854ths and 480ths
} Hands;

static void gamepad(Hands *h) {
	static const Pair pairs[] = {
		{VPAD_BUTTON_A, A}, {VPAD_BUTTON_B, B}, {VPAD_BUTTON_X, X}, {VPAD_BUTTON_Y, Y}, {VPAD_BUTTON_MINUS, MINUS}, {VPAD_BUTTON_PLUS, PLUS}, {VPAD_BUTTON_RIGHT, RIGHT}, {VPAD_BUTTON_LEFT, LEFT},
		{VPAD_BUTTON_UP, UP}, {VPAD_BUTTON_DOWN, DOWN}, {VPAD_BUTTON_R, R}, {VPAD_BUTTON_L, L}, {VPAD_BUTTON_ZR, A}, {VPAD_BUTTON_ZL, B},
	};
	static VPADStatus s;
	VPADReadError wrong = VPAD_READ_SUCCESS;
	VPADStatus now;
	if (VPADRead(VPAD_CHAN_0, &now, 1, &wrong) > 0 && wrong == VPAD_READ_SUCCESS) s = now;
	else if (wrong == VPAD_READ_INVALID_CONTROLLER) return;	// it is switched off or too far away
	h->there = true;
	h->keys = OURS(pairs, s.hold);
	h->flip = s.hold & VPAD_BUTTON_STICK_R;
	h->walk_x = still(s.leftStick.x), h->walk_y = still(s.leftStick.y), h->look_x = still(s.rightStick.x), h->look_y = still(s.rightStick.y);
	VPADTouchData at;
	VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &at, &s.tpNormal);
	h->touch = at.touched && at.validity == VPAD_VALID;
	h->x = at.x, h->y = at.y;
}

static void others(Hands *h, bool *sticks) {
	static const Pair remote[] = {
		{WPAD_BUTTON_A, A}, {WPAD_BUTTON_B, B}, {WPAD_BUTTON_MINUS | WPAD_BUTTON_1, MINUS}, {WPAD_BUTTON_PLUS, PLUS}, {WPAD_BUTTON_RIGHT, RIGHT}, {WPAD_BUTTON_LEFT, LEFT}, {WPAD_BUTTON_UP, UP}, {WPAD_BUTTON_DOWN, DOWN}, {WPAD_BUTTON_2, X},
	}, nunchuk[] = {{WPAD_NUNCHUK_BUTTON_Z, B}, {WPAD_NUNCHUK_BUTTON_C, Y}}, pro[] = {		// a Classic Controller has the same numbers
		{WPAD_PRO_BUTTON_A, A}, {WPAD_PRO_BUTTON_B, B}, {WPAD_PRO_BUTTON_X, X}, {WPAD_PRO_BUTTON_Y, Y}, {WPAD_PRO_BUTTON_MINUS, MINUS}, {WPAD_PRO_BUTTON_PLUS, PLUS}, {WPAD_PRO_BUTTON_RIGHT, RIGHT}, {WPAD_PRO_BUTTON_LEFT, LEFT},
		{WPAD_PRO_BUTTON_UP, UP}, {WPAD_PRO_BUTTON_DOWN, DOWN}, {WPAD_PRO_TRIGGER_R, R}, {WPAD_PRO_TRIGGER_L, L}, {WPAD_PRO_TRIGGER_ZR, A}, {WPAD_PRO_TRIGGER_ZL, B},
	};
	static KPADStatus last[4];
	pointer.on = false;
	for (int who = 0; who < 4; who++) {
		KPADStatus now;
		KPADError wrong = KPAD_ERROR_OK;
		if (KPADReadEx(who, &now, 1, &wrong) > 0 && wrong == KPAD_ERROR_OK) last[who] = now;
		else if (wrong != KPAD_ERROR_NO_SAMPLES) {
			memset(&last[who], 0, sizeof(last[who])), last[who].extensionType = WPAD_EXT_DEV_NOT_FOUND;
			continue;
		}
		const KPADStatus *s = &last[who];
		const int kind = s->extensionType;
		if (kind == WPAD_EXT_DEV_NOT_FOUND || kind == WPAD_EXT_BALANCE_BOARD || kind == WPAD_EXT_UNKNOWN) continue;
		h->there = true;
		if (kind == WPAD_EXT_PRO_CONTROLLER) {
			h->keys |= OURS(pro, s->pro.hold);
			h->walk_x += still(s->pro.leftStick.x), h->walk_y += still(s->pro.leftStick.y), h->look_x += still(s->pro.rightStick.x), h->look_y += still(s->pro.rightStick.y);
			*sticks = true;
			continue;
		}
		h->keys |= OURS(remote, s->hold);
		if (kind == WPAD_EXT_CLASSIC || kind == WPAD_EXT_MPLUS_CLASSIC) {
			h->keys |= OURS(pro, s->classic.hold);
			h->walk_x += still(s->classic.leftStick.x), h->walk_y += still(s->classic.leftStick.y), h->look_x += still(s->classic.rightStick.x), h->look_y += still(s->classic.rightStick.y);
			*sticks = true;
			continue;
		}
		if (kind == WPAD_EXT_NUNCHUK || kind == WPAD_EXT_MPLUS_NUNCHUK) h->keys |= OURS(nunchuk, s->nunchuk.hold), h->walk_x += still(s->nunchuk.stick.x), h->walk_y += still(s->nunchuk.stick.y);
		if (!pointer.on && s->posValid) pointer = (Pointer){true, (s->pos.x + 1) * 320, (s->pos.y + 1) * 240};
	}
}

#ifdef PADTEST
extern bool on_shift;
// A test: somebody with a Pro Controller, who walks and looks, opens the map, moves the pen and
// presses; and then somebody with the GamePad, who does it with a finger, and turns its picture round.
static void pad_test(Hands *pad, Hands *pro, bool *sticks) {
	static int t;
	*sticks = true;
	pro->there = pad->there = true;
	if (!on_shift) {
		static int m;
		if (++m % 90 > 84) pro->keys |= A;
		return;
	}
	t++;
	if (t < 120) pro->walk_y = 1;
	else if (t < 200) pro->look_x = 0.7f;
	else if (t < 260) pro->look_y = 0.5f, pro->walk_x = -1;
	if (t == 300 || t == 480) pro->keys |= MINUS;
	if (t > 300 && t < 340) pro->walk_x = 0.6f, pro->look_y = -0.6f;
	if (t > 600 && t < 700) pad->walk_y = 1;
	if (t > 700 && t < 760) pad->touch = true, pad->x = 300 + (t - 700) * 3, pad->y = 240;
	if (t == 800) pad->flip = true;
	if (t > 820 && t < 900) pad->look_x = -0.7f;
	if (t == 920) pad->keys |= MINUS;
	if (t == 1100) pad->flip = true;
	if (t > 1200 && t < 1220) pad->keys |= PLUS;
	if (t % 40 == 0) NOTE("pad test %d: part %d open %d, gamepad %d all %d, pen %d %d", t, panel_part, panel_open, on_gamepad, all_on_gamepad, (int)pointer.x, (int)pointer.y)
}
#endif

static bool used(const Hands *h) { return h->keys || h->touch || h->flip || h->walk_x || h->walk_y || h->look_x || h->look_y; }

void hw_input(HwInput *in) {
	static bool swap_held, flip_held, pen_moved, no_pointer;	// no_pointer: whoever plays used sticks last, so a remote on the table does not count
	static float pen_x = 320, pen_y = 240;
	Hands pad = {0}, other = {0};
	bool sticks = false;
	gamepad(&pad);
	others(&other, &sticks);
#ifdef PADTEST
	pad_test(&pad, &other, &sticks);
#endif
	if (used(&other)) on_gamepad = false;
	if (used(&pad) || !other.there) on_gamepad = true;
	if (pad.flip && !flip_held) all_on_gamepad = !all_on_gamepad;
	flip_held = pad.flip;

	const bool menu = panel_part != LOW_ASIDE && panel_part != LOW_NOT, quiet = on_gamepad && !all_on_gamepad;	// quiet: the panel is not on the television for them
	hw_one_screen = !quiet;
	uint32_t keys = pad.keys | other.keys;
	float walk_x = pad.walk_x + other.walk_x, walk_y = pad.walk_y + other.walk_y, look_x = pad.look_x + other.look_x, look_y = pad.look_y + other.look_y;
	in->turn = in->tilt = 0;
	#define FULL(v) ((v) > 1 ? 4096 : (v) < -1 ? -4096 : (int)((v) * 4096))
	if (quiet) {
		panel_open = false;
		pointer.on = false;
		swap_held = keys & MINUS;
		if (menu) {			// the stick chooses as well
			if (walk_y > 0.6f) keys |= UP;
			if (walk_y < -0.6f) keys |= DOWN;
			if (walk_x > 0.6f) keys |= RIGHT;
			if (walk_x < -0.6f) keys |= LEFT;
		}
		static bool on_it;		// a finger that came down beside the panel stays beside it
		static bool was;
		const float x = (pad.x - 107) * 0.4f, y = pad.y * 0.4f;
		if (pad.touch && !was) on_it = x > -4 && x < 260;
		was = pad.touch;
		in->touch = pad.touch && on_it;
		if (in->touch) in->x = x < 0 ? 0 : x > 255 ? 255 : x, in->y = y < 0 ? 0 : y > 191 ? 191 : y;
		in->keys = keys;
		in->walk_x = FULL(walk_x), in->walk_y = FULL(walk_y), in->look_x = FULL(look_x), in->look_y = FULL(look_y);
		return;
	}

	if (on_gamepad) sticks = true, pointer = (Pointer){pad.touch, pad.x * 640 / 854, pad.y};
	if (pointer.on && other.keys && !(walk_x || walk_y || look_x || look_y)) no_pointer = false;
	if (sticks && (look_x || look_y || (walk_x && !pointer.on))) no_pointer = true;
	if (no_pointer && sticks && !on_gamepad) pointer.on = false;

	// The panel comes up and goes away again. L, R and Minus together are for the game.
	const bool open = menu || panel_open;
	bool swap = false;
	if ((keys & (L | R)) != (L | R)) swap = keys & MINUS, keys &= ~MINUS;
	if (swap && !swap_held && panel_part == LOW_ASIDE) panel_open = !panel_open;
	swap_held = swap;
	if (panel_open && !menu && keys & (B | PLUS)) panel_open = false;

	const bool pointing = pointer.on;
	if (!open) pen_x = 320, pen_y = 240, pen_moved = false;
	else {
		const float x = look_x + walk_x, y = look_y + walk_y;
		if (!pointing && sticks) {
			const float side = 115 * 640.0f / hw_wide;		// it stays on the panel
			pen_x = fminf(320 + side, fmaxf(320 - side, pen_x + x * fabsf(x) * 11)), pen_y = fminf(450, fmaxf(24, pen_y - y * fabsf(y) * 11));
			if (x || y) pen_moved = true;
			if (keys & (RIGHT | LEFT | UP | DOWN)) pen_moved = false;	// they choose without it
			if (pen_moved || !menu) pointer = (Pointer){true, pen_x, pen_y};
		}
		walk_x = walk_y = look_x = look_y = 0;
	}

	// While the pen is down it stays down, wherever it goes.
	static bool pressing, was;
	int x, y;
	const bool over_it = pointer.on && open && panel_at(pointer.x, pointer.y, &x, &y), press = keys & A || (on_gamepad && pad.touch);
	if (press && !was) pressing = over_it;
	if (!press || !pointer.on || !open) pressing = false;
	was = press;
	in->touch = pressing;
	if (pressing) in->x = x, in->y = y;
	if (pressing || panel_open || (menu && pointer.on)) keys &= ~A;	// beside the buttons is nowhere
	if (panel_open) keys &= L | R | MINUS;
	if (pointing && !open && !on_gamepad) look_x += from_edge(pointer.x / 320 - 1), look_y -= from_edge(pointer.y / 240 - 1);
	if (on_gamepad && !open) pointer.on = false;
	in->keys = keys;
	in->walk_x = FULL(walk_x), in->walk_y = FULL(walk_y), in->look_x = FULL(look_x), in->look_y = FULL(look_y);
}

// ---------------------------------------------------------------------- sound
// Two voices play a ring of four moments, one for each ear, and the mixer stays ahead of them.
static void (*filler)(int16_t *, int);
static int16_t *ears[2];
static AXVoice *voices[2];
static OSEvent wanted;
static OSMutex lock;
static OSThread mixer;
static uint8_t mixer_stack[65536] __attribute__((aligned(16)));
static volatile bool ending;
static bool mixing;

static void every_so_often(void) {		// every three thousandths of a second
	static bool playing;
	if (!playing) playing = true, AXSetVoiceState(voices[0], AX_VOICE_STATE_PLAYING), AXSetVoiceState(voices[1], AX_VOICE_STATE_PLAYING);
	OSSignalEvent(&wanted);
}

static void fill(int which) {
	static int16_t both[MOMENT * 2];
	filler(both, MOMENT);
	int16_t *left = ears[0] + which * MOMENT, *right = ears[1] + which * MOMENT;
	for (int i = 0; i < MOMENT; i++) left[i] = both[i * 2], right[i] = both[i * 2 + 1];
	DCStoreRange(left, MOMENT * 2), DCStoreRange(right, MOMENT * 2);
#ifdef AUTOPLAY
	static int16_t *heard;			// what it sounded like, for checking
	static int much;
	if (!heard) heard = malloc(14 * RATE * 4);
	if (heard && much >= 0 && much + MOMENT <= 14 * RATE) memcpy(heard + much * 2, both, MOMENT * 4), much += MOMENT;
	else if (heard && much > 0) {
		FILE *f = fopen("sound.raw", "wb");
		if (f) fwrite(heard, 4, much, f), fclose(f);
		much = -1;
	}
#endif
}

static int mix(int argc, void *argv) {
	int playing = 0, ahead = 1;			// ahead: how many are ready, with the one that plays
	while (!ending) {
		AXVoiceOffsets at;
		AXGetVoiceOffsets(voices[0], &at);
		const int now = at.currentOffset / MOMENT % MOMENTS, gone = (now - playing + MOMENTS) % MOMENTS;
		playing = now, ahead = ahead > gone ? ahead - gone : 1;
		for (; ahead < MOMENTS - 1; ahead++) fill((playing + ahead) % MOMENTS);
		OSWaitEvent(&wanted);
	}
	return 0;
}

void hw_sound(void (*fill)(int16_t *, int), int *rate) {
	OSInitMutex(&lock);
	OSInitEvent(&wanted, FALSE, OS_EVENT_MODE_AUTO);
	filler = fill;
	AXInitParams how = {.renderer = AX_INIT_RENDERER_48KHZ, .pipeline = AX_INIT_PIPELINE_SINGLE};
	AXInitWithParams(&how);
	for (int i = 0; i < 2; i++) {
		ears[i] = memalign(0x40, MOMENTS * MOMENT * 2);
		memset(ears[i], 0, MOMENTS * MOMENT * 2);
		DCStoreRange(ears[i], MOMENTS * MOMENT * 2);
		AXVoice *v = voices[i] = AXAcquireVoice(31, NULL, NULL);
		if (!v) return;
		AXVoiceBegin(v);
		AXSetVoiceType(v, 0);
		AXVoiceVeData loud = {.volume = 0x8000};
		AXSetVoiceVe(v, &loud);
		AXVoiceDeviceMixData mix[6];
		memset(mix, 0, sizeof(mix));
		mix[i].bus[0].volume = 0x8000;
		AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, mix), AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 0, mix);
		AXSetVoiceSrcRatio(v, (float)RATE / AXGetInputSamplesPerSec());
		AXSetVoiceSrcType(v, AXGetInputSamplesPerSec() == RATE ? AX_VOICE_SRC_TYPE_NONE : AX_VOICE_SRC_TYPE_LINEAR);
		AXVoiceOffsets where = {.dataType = AX_VOICE_FORMAT_LPCM16, .loopingEnabled = AX_VOICE_LOOP_ENABLED, .loopOffset = 0, .endOffset = MOMENTS * MOMENT - 1, .currentOffset = 0, .data = ears[i]};
		AXSetVoiceOffsets(v, &where);
		AXVoiceEnd(v);
	}
	*rate = RATE;
	mixing = true;
	OSCreateThread(&mixer, mix, 0, NULL, mixer_stack + sizeof(mixer_stack), sizeof(mixer_stack), 8, OS_THREAD_ATTRIB_AFFINITY_CPU2);
	OSSetThreadName(&mixer, "mixer");
	OSResumeThread(&mixer);
	AXRegisterAppFrameCallback(every_so_often);
}

void sound_stop(void) {
	if (!mixing) return;
	mixing = false;
	ending = true;
	AXDeregisterAppFrameCallback(every_so_often);
	OSSignalEvent(&wanted);
	OSJoinThread(&mixer, NULL);
	for (int i = 0; i < 2; i++) AXSetVoiceState(voices[i], AX_VOICE_STATE_STOPPED), AXFreeVoice(voices[i]);
	AXQuit();
}

void hw_lock(bool on) {
	if (on) OSLockMutex(&lock);
	else OSUnlockMutex(&lock);
}

// ------------------------------------------------------------- the microphone
#define EAR 0x2800				// samples in the ring that the system writes to, 32000 a second
static MICHandle ear = -1;
static MICWorkMemory ear_ring;
static bool listening;

bool hw_mic(bool on) {
	if (!on) {
		if (listening) MICClose(ear);
		return listening = false;
	}
	if (ear < 0) {
		if (!ear_ring.sampleBuffer) ear_ring = (MICWorkMemory){.sampleMaxCount = EAR, .sampleBuffer = memalign(0x40, EAR * 2)};
		MICError wrong = MIC_ERROR_OK;
		ear = MICInit(MIC_INSTANCE_0, 0, &ear_ring, &wrong);
		if (wrong != MIC_ERROR_OK) ear = -1;
	}
	return listening = ear >= 0 && MICOpen(ear) == MIC_ERROR_OK;
}

int hw_mic_take(int16_t *out, int most) {
	static int sum, count, phase;			// each of ours is the middle of about four of theirs
	MICStatus s;
	if (!listening || MICGetStatus(ear, &s) != MIC_ERROR_OK || s.availableData <= 0) return 0;
	const int16_t *ring = ear_ring.sampleBuffer;
	int n = 0, taken = 0;
	for (; taken < s.availableData && n < most; taken++) {
		sum += ring[(s.bufferPos + taken) % EAR], count++;
		if ((phase += 8182) < 32000) continue;
		phase -= 32000;
		out[n++] = sum / count;
		sum = count = 0;
	}
	MICSetDataConsumed(ear, taken);
	return n;
}

// ------------------------------------------------------------------- threads
void hw_nap(void) { OSSleepTicks(OSMillisecondsToTicks(2)); }

static struct { OSThread t; int (*what)(void *); void *arg, *stack; volatile enum { FREE, BUSY, DONE } state; } threads[8];

static int run(int which, void *nothing) {
	threads[which].what(threads[which].arg);
	threads[which].state = DONE;
	return 0;
}
void hw_thread(int (*what)(void *), void *arg) {
	for (int i = 0; i < 8; i++) {
		if (threads[i].state == DONE) OSJoinThread(&threads[i].t, NULL), threads[i].state = FREE;
		if (threads[i].state != FREE) continue;
		if (!threads[i].stack) threads[i].stack = memalign(16, 65536);
		threads[i].what = what, threads[i].arg = arg, threads[i].state = BUSY;
		if (!threads[i].stack || !OSCreateThread(&threads[i].t, run, i, NULL, (uint8_t *)threads[i].stack + 65536, 65536, 20, OS_THREAD_ATTRIB_AFFINITY_CPU0)) threads[i].state = FREE;
		else OSResumeThread(&threads[i].t);
		return;
	}
}

// --------------------------------------------------------------- the internet
// The game's sockets are the console's own; see port/link.c.
void socket_lib_init(void);
void socket_lib_finish(void);
void __init_wut_socket(void) { }		// the library would do it for sockets of its own
void __fini_wut_socket(void) { }
static OSTime asked;
static bool online;
static void net_stop(void) { if (online) ACFinalize(), socket_lib_finish(); }
bool hw_net(bool on) {
	if (on && !online) {
		online = true;
		socket_lib_init();
		ACInitialize();
		ACConnectAsync();
	}
	if (on && !asked) asked = OSGetSystemTime();
	if (!on) asked = 0;
	return true;
}

int hw_net_joined(void) {			// 1 yes, 0 not yet, -1 no
	BOOL yes = FALSE;
	if (!online) return 0;
	if (NNResult_IsSuccess(ACIsApplicationConnected(&yes)) && yes) return 1;
	return OSTicksToSeconds(OSGetSystemTime() - asked) < 12 ? 0 : -1;
}

// ---------------------------------------------------------------- the SD card
bool hw_card(void) { return card; }

int hw_card_free(void) {
	struct statvfs s;
	return statvfs(".", &s) ? 0 : (uint64_t)s.f_bfree * s.f_frsize / 1000000;
}

const char *hw_own_file(void) { return NULL; }
void hw_let_go(bool yes) { }
