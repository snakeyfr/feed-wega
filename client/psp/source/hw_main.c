// The rest of the PSP: buttons, sound, threads, the internet and the Memory Stick.
#include "hw_psp.h"
#include "../../port/folder.h"
#include <malloc.h>
#include <math.h>
#include <pspaudio.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <psppower.h>
#include <psputility.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

PSP_MODULE_INFO("Feed Wega", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(256);
PSP_HEAP_SIZE_KB(-1536);			// all but what the threads and the Wi-Fi need

#define RATE 44100
#define MOMENT 512				// samples at a time: a little at once, so that no picture has to wait long for it

const char *const hw_files = "", *const hw_saves = "";		// everything is in the folder it was started from
const uint64_t hw_ticks_a_second = 1000000;
const int hw_device = HW_DEVICE_PSP;
bool hw_fast, hw_two_sticks;
const bool hw_ears = false;
static volatile bool leaving;

#ifdef AUTOPLAY
void note(const char *format, ...) {
	static bool begun;
	static char kept[8192];			// written down now and then, as that takes time of its own
	static int have;
	static u64 last;
	va_list all;
	va_start(all, format);
	have += vsnprintf(kept + have, sizeof(kept) - have, format, all);
	va_end(all);
	kept[have++] = '\n';
	if (have < 7000 && sceKernelGetSystemTimeWide() - last < 15000000) return;
	FILE *f = fopen("notes.txt", begun ? "a" : "w");
	begun = true, last = sceKernelGetSystemTimeWide();
	if (f) fwrite(kept, 1, have, f), fclose(f);
	have = 0;
}
#endif

static int on_exit_wanted(int a, int b, void *c) { leaving = true; return 0; }
static int callbacks(SceSize size, void *nothing) {
	sceKernelRegisterExitCallback(sceKernelCreateCallback("leave", on_exit_wanted, NULL));
	sceKernelSleepThreadCB();
	return 0;
}

__attribute__((noreturn)) static void say(const char *what, const char *more) {
	NOTE("stopped: %s", what)
	pspDebugScreenInit();
	pspDebugScreenPrintf("\n\n   Feed Wega\n\n   %s\n\n   %s\n\n   Press START to leave.", what, more);
	for (int i = 0; !leaving && i < 60 * 120; i++) {
		SceCtrlData pad;
		sceDisplayWaitVblankStart();
		sceCtrlPeekBufferPositive(&pad, 1);
		if (pad.Buttons & PSP_CTRL_START) break;
	}
	sceKernelExitGame();
	for (;;) sceKernelSleepThread();
}

void stop(const char *why) { say(why, "Put the whole feed_wega folder into PSP/GAME\n   on the Memory Stick."); }

static void the_end(void) {
	static bool over;
	if (over) return;
	over = true;
	sound_stop();
	relief_stop();
	video_stop();
}

void hw_init(void) {
	int t = sceKernelCreateThread("callbacks", callbacks, 0x11, 0x1000, THREAD_ATTR_USER, NULL);
	if (t >= 0) sceKernelStartThread(t, 0, NULL);
	scePowerSetClockFrequency(333, 333, 166);
	void *much = malloc(30 << 20);			// more than a PSP-1000 has at all
	hw_fast = much;
	free(much);
#ifdef OLDEST					// a test build can pretend
	hw_fast = false;
#endif
	int how = folder_finish();		// a patch, if the power went while one was being installed
	NOTE("patch: %d, %s", how, hw_fast ? "PSP-2000 or newer" : "PSP-1000")
	if (how == FOLDER_AGAIN) say("The patch is installed.", "Start the game again.");
	if (how == FOLDER_STUCK) say("A patch could not be installed.", "Copy the feed_wega folder to the Memory Stick again,\n   and delete patch.go there.");
	if (access("world.bin", F_OK)) stop("The game's files are missing.");
	sceCtrlSetSamplingCycle(0);
	sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
	video_start();
	atexit(the_end);
	NOTE("started")
}

bool hw_running(void) { return !leaving; }
uint64_t hw_ticks(void) { return sceKernelGetSystemTimeWide(); }
void hw_motion(bool on) { }

// --------------------------------------------------------------- the controls
// One stick: it walks and turns, as on the older 3DS. Up and down on the D-pad look up and down.
// Select brings the map up, and then the stick moves a pen over it.
static float from_stick(int v) {		// nothing near the middle, and then evenly up to 1
	float a = (abs(v) - 34) / 80.0f;
	a = a < 0 ? 0 : a > 1 ? 1 : a;
	return v < 0 ? -a : a;
}

void hw_input(HwInput *in) {
	enum { A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, R = 256, L = 512, X = 1024, Y = 2048 };
	static const struct { u32 theirs, ours; } all[] = {
		{PSP_CTRL_CROSS, A}, {PSP_CTRL_CIRCLE, B}, {PSP_CTRL_TRIANGLE, X}, {PSP_CTRL_SQUARE, Y}, {PSP_CTRL_SELECT, SELECT}, {PSP_CTRL_START, START},
		{PSP_CTRL_RIGHT, RIGHT}, {PSP_CTRL_LEFT, LEFT}, {PSP_CTRL_UP, UP}, {PSP_CTRL_DOWN, DOWN}, {PSP_CTRL_RTRIGGER, R}, {PSP_CTRL_LTRIGGER, L},
	};
	static bool swap_held, pen_moved, pressing, was;
	static float pen_x = SCREEN_W / 2, pen_y = SCREEN_H / 2;
	const bool menu = panel_part != LOW_ASIDE && panel_part != LOW_NOT, open = menu || panel_open;
	SceCtrlData pad;
	memset(&pad, 0, sizeof(pad)), pad.Lx = pad.Ly = 128;
	sceCtrlPeekBufferPositive(&pad, 1);
	u32 keys = 0;
	for (unsigned i = 0; i < sizeof(all) / sizeof(*all); i++) if (pad.Buttons & all[i].theirs) keys |= all[i].ours;
	float x = from_stick(pad.Lx - 128), y = -from_stick(pad.Ly - 128), look = 0;
	pointer.on = false;

	// The panel comes up and goes away again. L, R and Select together are for the game.
	bool swap = false;
	if ((keys & (L | R)) != (L | R)) swap = keys & SELECT, keys &= ~SELECT;
	if (swap && !swap_held && panel_part == LOW_ASIDE) panel_open = !panel_open;
	swap_held = swap;
	if (panel_open && !menu && keys & (B | START)) panel_open = false;

	if (!open) {
		pen_x = SCREEN_W / 2, pen_y = SCREEN_H / 2, pen_moved = false;
		if (panel_part == LOW_ASIDE) look = !!(keys & UP) - !!(keys & DOWN), keys &= ~(UP | DOWN);
	} else {
		const float side = hw_low_w / 2 - 4;		// it stays on the panel
		pen_x = fminf(SCREEN_W / 2 + side, fmaxf(SCREEN_W / 2 - side, pen_x + x * fabsf(x) * 6)), pen_y = fminf(SCREEN_H - 6, fmaxf(4, pen_y - y * fabsf(y) * 6));
		if (x || y) pen_moved = true;
		if (keys & (RIGHT | LEFT | UP | DOWN)) pen_moved = false;	// they choose without it
		if (pen_moved || !menu) pointer = (Pointer){true, pen_x, pen_y};
		x = y = 0;
	}

	// While the pen is down it stays down, wherever it goes.
	int at_x, at_y;
	const bool over = pointer.on && open && panel_at(pointer.x, pointer.y, &at_x, &at_y), press = keys & A;
	if (press && !was) pressing = over;
	if (!press || !pointer.on || !open) pressing = false;
	was = press;
	in->touch = pressing;
	if (pressing) in->x = at_x, in->y = at_y;
	if (pressing || panel_open || (menu && pointer.on)) keys &= ~A;	// beside the buttons is nowhere
	if (panel_open) keys &= L | R | SELECT;
	in->keys = keys;
	in->walk_x = x * 4096, in->walk_y = y * 4096, in->look_x = 0, in->look_y = look * 3400;
	in->turn = in->tilt = 0;
}

// ---------------------------------------------------------------------- sound
static void (*filler)(int16_t *, int);
static int channel = -1, mixer = -1, locked = -1, owner, deep;
static volatile bool ending;

static int mix(SceSize size, void *nothing) {
	static s16 __attribute__((aligned(64))) moments[2][MOMENT * 2];
	for (int which = 0; !ending; which = !which) {
		ON(P_MIX) filler(moments[which], MOMENT); OFF(P_MIX)
		sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX, PSP_AUDIO_VOLUME_MAX, moments[which]);
	}
	return 0;
}

void hw_sound(void (*fill)(int16_t *, int), int *rate) {
	locked = sceKernelCreateSema("sounds", 0, 1, 1, NULL);
	channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, MOMENT, PSP_AUDIO_FORMAT_STEREO);
	if (channel < 0) return;
	filler = fill;
	*rate = RATE;
	mixer = sceKernelCreateThread("mixer", mix, 0x12, 0x8000, THREAD_ATTR_USER | THREAD_ATTR_VFPU, NULL);
	if (mixer >= 0) sceKernelStartThread(mixer, 0, NULL);
}

void sound_stop(void) {
	if (mixer < 0) return;
	ending = true;
	sceKernelWaitThreadEnd(mixer, NULL);
	sceAudioChRelease(channel);
	mixer = -1;
}

void hw_lock(bool on) {				// the same thread may ask more than once
	const int me = sceKernelGetThreadId();
	if (on) {
		if (owner != me) sceKernelWaitSema(locked, 1, NULL), owner = me;
		deep++;
	} else if (!--deep) owner = 0, sceKernelSignalSema(locked, 1);
}

bool hw_mic(bool on) { return false; }
int hw_mic_take(int16_t *out, int most) { return 0; }

// ------------------------------------------------------------------- threads
void hw_nap(void) { sceKernelDelayThread(2000); }

typedef struct { int (*what)(void *); void *arg; } Job;
static int run(SceSize size, void *which) {
	const Job job = *(Job *)which;
	job.what(job.arg);
	return sceKernelExitDeleteThread(0);
}
void hw_thread(int (*what)(void *), void *arg) {	// after the game itself: they get the time it leaves
	Job job = {what, arg};
	int t = sceKernelCreateThread("helper", run, 0x28, 0x10000, THREAD_ATTR_USER | THREAD_ATTR_VFPU, NULL);
	if (t >= 0) sceKernelStartThread(t, sizeof(job), &job);
}

// --------------------------------------------------------------- the internet
static volatile int joined;			// 1 yes, 0 not yet, -1 no
static volatile bool joining;

static int join(void *nothing) {		// asking takes seconds, so not where the game would have to wait
	static bool begun;
	int state = 0;
	if (!begun) {
		sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON);
		sceUtilityLoadNetModule(PSP_NET_MODULE_INET);
		if (sceNetInit(128 * 1024, 42, 4096, 42, 4096) < 0 || sceNetInetInit() < 0 || sceNetResolverInit() < 0 || sceNetApctlInit(8192, 48) < 0) goto no;
		begun = true;
	}
	if (sceNetApctlConnect(1) < 0) goto no;		// the first one in the PSP's own settings
	for (int i = 0; i < 40; i++) {
		if (sceNetApctlGetState(&state) < 0) goto no;
		if (state == PSP_NET_APCTL_STATE_GOT_IP) {
			joined = 1, joining = false;
			return 0;
		}
		if (!state && i > 3) goto no;
		sceKernelDelayThread(500000);
	}
no:
	joined = -1, joining = false;
	return 0;
}

bool hw_net(bool on) {
	if (!on || joining) return true;
	if (joined == 1) {				// it goes when the PSP sleeps
		int state = 0;
		if (sceNetApctlGetState(&state) >= 0 && state == PSP_NET_APCTL_STATE_GOT_IP) return true;
	}
	joined = 0, joining = true;
	hw_thread(join, NULL);
	return true;
}
int hw_net_joined(void) { return joined; }

// ----------------------------------------------------------- the Memory Stick
bool hw_card(void) { return true; }

int hw_card_free(void) {
	struct { u32 clusters, free, sectors_free, sector, per_cluster; } info, *to = &info;
	return sceIoDevctl("ms0:", 0x02425818, &to, sizeof(to), NULL, 0) < 0 ? 0 : (u64)info.free * info.sector * info.per_cluster / 1000000;
}

const char *hw_own_file(void) { return NULL; }
void hw_let_go(bool yes) { }
