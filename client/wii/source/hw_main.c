// The rest of the Wii: remotes and controllers, sound, threads, the internet and the SD card.
#include "hw_wii.h"
#include "../../port/folder.h"
#include <fat.h>
#include <malloc.h>
#include <math.h>
#include <network.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <wiiuse/wpad.h>

#define RATE 48000
#define MOMENT 800				// samples in one frame
#define MOMENTS 4
#define HOME "sd:/apps/feed_wega"

const char *const hw_files = "", *const hw_saves = "";		// everything is in the folder it was started from
const uint64_t hw_ticks_a_second = TB_TIMER_CLOCK * 1000ull;
const int hw_device = HW_DEVICE_WII;
bool hw_fast = true, hw_two_sticks = true;
const bool hw_ears = false;
static volatile bool leaving, power_off;
static bool card;

__attribute__((noreturn)) static void say(const char *what, const char *more) {
	fprintf(stderr, "stopped: %s\n", what);
	GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
	void *screen = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	console_init(screen, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(mode);
	VIDEO_SetNextFramebuffer(screen);
	VIDEO_SetBlack(FALSE);
	VIDEO_Flush();
	printf("\n\n\n   Feed Wega\n\n   %s\n\n   %s\n\n   Press HOME to leave (START on a GameCube controller).", what, more);
	WPAD_Init(), PAD_Init();
	for (int i = 0; !leaving && i < 60 * 120; i++) {
		VIDEO_WaitVSync();
		WPAD_ScanPads(), PAD_ScanPads();
		if (WPAD_ButtonsDown(0) & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME) || PAD_ButtonsDown(0) & PAD_BUTTON_START) break;
	}
	exit(1);
}

void stop(const char *why) { say(why, "Put the whole feed_wega folder into the apps folder\n   of the SD card."); }

static bool here(void) { return !access("world.bin", F_OK) || !access(FOLDER_GO, F_OK); }

static void the_end(void) {
	static bool over;
	if (over) return;
	over = true;
	sound_stop();
	relief_stop();
	video_stop();
	WPAD_Shutdown();
	if (card) fatUnmount("sd:"), fatUnmount("usb:");
	if (power_off) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
}

static void on_power(void) { power_off = leaving = true; }
static void on_reset(u32 which, void *nothing) { leaving = true; }
static void on_remote_power(s32 which) { power_off = leaving = true; }

void hw_init(void) {
#ifdef AUTOPLAY
	SYS_STDIO_Report(true);				// so that an emulator can keep it
#endif
	SYS_SetPowerCallback(on_power);
	SYS_SetResetCallback(on_reset);
	VIDEO_Init();
	card = fatInitDefault();
	if (!card) stop("There is no SD card, or it cannot be read.");
	if (!here() && (chdir(HOME) || !here())) chdir("usb:/apps/feed_wega");
	int how = folder_finish();		// a patch, if the power went while one was being installed
	NOTE("patch: %d", how)
	if (how == FOLDER_AGAIN) say("The patch is installed.", "Start the game again.");
	if (how == FOLDER_STUCK) say("A patch could not be installed.", "Copy the feed_wega folder to the SD card again,\n   and delete patch.go there.");
	if (access("world.bin", F_OK)) stop("The game's files are missing.");
	WPAD_Init();
	PAD_Init();
	WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);
	WPAD_SetVRes(WPAD_CHAN_ALL, 640, 480);
	WPAD_SetPowerButtonCallback(on_remote_power);
	video_start();
	atexit(the_end);
	NOTE("started")
}

bool hw_running(void) {
#ifdef STOP_AFTER
	static int frames;
	if (++frames > STOP_AFTER) on_power();		// a test build turns the console off again
#endif
	return !leaving;
}
uint64_t hw_ticks(void) { return gettime(); }
void hw_motion(bool on) { }

// --------------------------------------------------------------- the controls
// The remote points: at the panel it is the pen, and near the edges of the picture it turns you.
// Pads have a second stick for that: Classic Controllers, the Classic Controller Pro and the Wii U
// Pro Controller, which are all the same to the library, and those of the GameCube. While the panel
// is up their sticks move a pen of its own.
static float from_stick(int v, int still, int most) {	// nothing near the middle, and then evenly up to 1
	float a = (abs(v) - still) / (float)(most - still);
	a = a < 0 ? 0 : a > 1 ? 1 : a;
	return v < 0 ? -a : a;
}

static float from_edge(float v) { float a = (fabsf(v) - 0.3f) / 0.6f; a = a < 0 ? 0 : a > 1 ? 1 : a; return v < 0 ? -a : a; }

static float middle(const struct joystick_t *s, bool up) {	// the library gives a direction and how far
	const float v = s->mag * (up ? cosf(s->ang * (float)(M_PI / 180)) : sinf(s->ang * (float)(M_PI / 180)));
	return isnan(v) ? 0 : v;
}

#ifdef PADTEST
// A test: somebody with a Pro Controller, who walks and looks, opens the map, moves the pen and presses.
static void pad_test(u32 *keys, float *walk_x, float *walk_y, float *look_x, float *look_y, bool *sticks) {
	extern bool on_shift;
	static int t;
	*sticks = true;
	if (!on_shift) {			// a stick to the button and A, and D-pad and A
		static int m;
		if (++m % 90 > 84) *keys |= 1;
		return;
	}
	t++;
	if (t < 120) *walk_y = 1;
	else if (t < 200) *look_x = 0.7f;
	else if (t < 260) *look_y = 0.5f, *walk_x = -1;
	if (t == 300 || t == 480) *keys |= 4;
	if (t > 300 && t < 340) *walk_x = 0.6f, *look_y = -0.6f;
	if (t > 500 && t < 520) *keys |= 8;
	if (t > 560 && t < 575) *walk_x = 0.6f;
	if (t > 640 && t < 645) *keys |= 1;
	if (t > 700 && t < 722) *walk_y = -0.85f;		// down to Done, which saves
	if (t > 780 && t < 785) *keys |= 1;
	if (t % 40 == 0) NOTE("pad test %d: part %d open %d, pen %d %d", t, panel_part, panel_open, (int)pointer.x, (int)pointer.y)
}
#endif

void hw_input(HwInput *in) {
	enum { A = 1, B = 2, MINUS = 4, PLUS = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, R = 256, L = 512, X = 1024, Y = 2048 };
	static const struct { u32 theirs, ours; } on_remote[] = {
		{WPAD_BUTTON_A, A}, {WPAD_BUTTON_B, B}, {WPAD_BUTTON_MINUS, MINUS}, {WPAD_BUTTON_PLUS, PLUS}, {WPAD_BUTTON_RIGHT, RIGHT}, {WPAD_BUTTON_LEFT, LEFT}, {WPAD_BUTTON_UP, UP}, {WPAD_BUTTON_DOWN, DOWN}, {WPAD_BUTTON_2, X},
	}, on_nunchuk[] = {{WPAD_NUNCHUK_BUTTON_Z, B}, {WPAD_NUNCHUK_BUTTON_C, Y}}, on_classic[] = {
		{WPAD_CLASSIC_BUTTON_A, A}, {WPAD_CLASSIC_BUTTON_B, B}, {WPAD_CLASSIC_BUTTON_X, X}, {WPAD_CLASSIC_BUTTON_Y, Y}, {WPAD_CLASSIC_BUTTON_MINUS, MINUS}, {WPAD_CLASSIC_BUTTON_PLUS, PLUS}, {WPAD_CLASSIC_BUTTON_RIGHT, RIGHT}, {WPAD_CLASSIC_BUTTON_LEFT, LEFT},
		{WPAD_CLASSIC_BUTTON_UP, UP}, {WPAD_CLASSIC_BUTTON_DOWN, DOWN}, {WPAD_CLASSIC_BUTTON_FULL_R, R}, {WPAD_CLASSIC_BUTTON_FULL_L, L}, {WPAD_CLASSIC_BUTTON_ZL, B},
	}, on_pad[] = {
		{PAD_BUTTON_A, A}, {PAD_BUTTON_B, B}, {PAD_BUTTON_X, X}, {PAD_BUTTON_Y, Y}, {PAD_BUTTON_START, PLUS}, {PAD_BUTTON_RIGHT, RIGHT}, {PAD_BUTTON_LEFT, LEFT}, {PAD_BUTTON_UP, UP}, {PAD_BUTTON_DOWN, DOWN}, {PAD_TRIGGER_R, R}, {PAD_TRIGGER_L, L},
	};
	static bool swap_held, pen_moved, on_pads;		// on_pads: whoever plays used one of those last, so a remote that lies about does not count
	static float pen_x = 320, pen_y = 240;
	#define TAKE(from, held) for (unsigned i = 0; i < sizeof(from) / sizeof(*from); i++) if ((held) & from[i].theirs) keys |= from[i].ours;
	const bool menu = panel_part != LOW_ASIDE && panel_part != LOW_NOT, open = menu || panel_open;
	WPAD_ScanPads();
	const u32 pads = PAD_ScanPads(), pad = pads & 1 ? PAD_ButtonsHeld(0) : 0;
	u32 keys = 0;
	bool swap = pad & PAD_TRIGGER_Z, sticks = pads & 1;
	float walk_x = 0, walk_y = 0, look_x = 0, look_y = 0;
	if (sticks) walk_x = from_stick(PAD_StickX(0), 14, 72), walk_y = from_stick(PAD_StickY(0), 14, 72), look_x = from_stick(PAD_SubStickX(0), 14, 66), look_y = from_stick(PAD_SubStickY(0), 14, 66);
	TAKE(on_pad, pad)
	if (pad) on_pads = true;
	pointer.on = false;
	for (int who = 0; who < WPAD_MAX_WIIMOTES; who++) {	// a Pro Controller counts as one of them
		u32 kind;
		if (WPAD_Probe(who, &kind) != WPAD_ERR_NONE) continue;
		const u32 held = WPAD_ButtonsHeld(who);
		expansion_t more;
		WPAD_Expansion(who, &more);
		TAKE(on_remote, held)
		if (more.type == EXP_CLASSIC) {
			TAKE(on_classic, held)
			walk_x += from_edge(middle(&more.classic.ljs, false)), walk_y += from_edge(middle(&more.classic.ljs, true));
			look_x += from_edge(middle(&more.classic.rjs, false)), look_y += from_edge(middle(&more.classic.rjs, true));
			sticks = true;
			if (held) on_pads = true;
			if (held & WPAD_CLASSIC_BUTTON_HOME) leaving = true;
		} else if (more.type == EXP_NUNCHUK) {
			TAKE(on_nunchuk, held)
			if (held) on_pads = false;
			walk_x += from_edge(middle(&more.nunchuk.js, false)), walk_y += from_edge(middle(&more.nunchuk.js, true));
		}
		if (more.type == EXP_NONE && held) on_pads = false;
		swap |= !!(held & WPAD_BUTTON_1);
		if (held & WPAD_BUTTON_HOME) leaving = true;
		ir_t ir;
		WPAD_IR(who, &ir);
		if (!pointer.on && ir.valid && more.type != EXP_CLASSIC) pointer = (Pointer){true, ir.x, ir.y};
	}
#ifdef PADTEST
	pad_test(&keys, &walk_x, &walk_y, &look_x, &look_y, &sticks);
	on_pads = true;
#endif
	if (sticks && !pointer.on && (walk_x || walk_y || look_x || look_y)) on_pads = true;
	if (on_pads && sticks) pointer.on = false;

	// The panel comes up and goes away again. L, R and Minus together are for the game.
	if ((keys & (L | R)) != (L | R)) swap |= keys & MINUS, keys &= ~MINUS;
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
	const bool over = pointer.on && open && panel_at(pointer.x, pointer.y, &x, &y), press = keys & A;
	if (press && !was) pressing = over;
	if (!press || !pointer.on || !open) pressing = false;
	was = press;
	in->touch = pressing;
	if (pressing) in->x = x, in->y = y;
	if (pressing || panel_open || (menu && pointer.on)) keys &= ~A;	// beside the buttons is nowhere
	if (panel_open) keys &= L | R | MINUS;
	if (pointing && !open) look_x += from_edge(pointer.x / 320 - 1), look_y -= from_edge(pointer.y / 240 - 1);
	in->keys = keys;
	#define FULL(v) ((v) > 1 ? 4096 : (v) < -1 ? -4096 : (int)((v) * 4096))
	in->walk_x = FULL(walk_x), in->walk_y = FULL(walk_y), in->look_x = FULL(look_x), in->look_y = FULL(look_y);
	in->turn = in->tilt = 0;
}

// ---------------------------------------------------------------------- sound
static void (*filler)(int16_t *, int);
static s16 *moments[MOMENTS];
static volatile u32 made, given;
static sem_t wanted;
static mutex_t lock;
static lwp_t mixer = LWP_THREAD_NULL;
static volatile bool ending;
static u8 mixer_stack[32768] ATTRIBUTE_ALIGN(32);

static void next_moment(void) {		// the last one has just begun: this comes after it
	static s16 quiet[MOMENT * 2] ATTRIBUTE_ALIGN(32);
	if (given != made) AUDIO_InitDMA((u32)moments[given++ % MOMENTS], MOMENT * 4);
	else AUDIO_InitDMA((u32)quiet, MOMENT * 4);
	LWP_SemPost(wanted);
}

static void *mix(void *nothing) {
	while (!ending) {
		while (made - given < MOMENTS - 2) {		// one is playing, and one is up next
			s16 *to = moments[made % MOMENTS];
			filler(to, MOMENT);
#ifdef AUTOPLAY
			static s16 *heard;			// what it sounded like, for checking
			static int much;
			if (!heard) heard = malloc(14 * RATE * 4);
			if (heard && much >= 0 && much + MOMENT <= 14 * RATE) memcpy(heard + much * 2, to, MOMENT * 4), much += MOMENT;
			else if (heard && much > 0) {
				FILE *f = fopen("shots/sound.raw", "wb");
				if (f) fwrite(heard, 4, much, f), fclose(f);
				much = -1;
			}
#endif
			for (u32 *both = (u32 *)to, i = 0; i < MOMENT; i++) both[i] = both[i] << 16 | both[i] >> 16;	// the right one goes first here
			DCFlushRange(to, MOMENT * 4);
			made++;
		}
		LWP_SemWait(wanted);
	}
	return NULL;
}

void hw_sound(void (*fill)(int16_t *, int), int *rate) {
	LWP_MutexInit(&lock, true);
	LWP_SemInit(&wanted, 0, 1000);
	filler = fill;
	*rate = RATE;
	for (int i = 0; i < MOMENTS; i++) moments[i] = memalign(32, MOMENT * 4);
	AUDIO_Init(NULL);
	AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
	AUDIO_RegisterDMACallback(next_moment);
	LWP_CreateThread(&mixer, mix, NULL, mixer_stack, sizeof(mixer_stack), 100);
	next_moment();
	AUDIO_StartDMA();
}

void sound_stop(void) {
	if (mixer == LWP_THREAD_NULL) return;
	AUDIO_StopDMA();
	AUDIO_RegisterDMACallback(NULL);
	ending = true;
	LWP_SemPost(wanted);
	LWP_JoinThread(mixer, NULL);
	mixer = LWP_THREAD_NULL;
}

void hw_lock(bool on) {
	if (on) LWP_MutexLock(lock);
	else LWP_MutexUnlock(lock);
}

bool hw_mic(bool on) { return false; }			// the remote has none
int hw_mic_take(int16_t *out, int most) { return 0; }

// ------------------------------------------------------------------- threads
void hw_nap(void) { usleep(2000); }

static struct { int (*what)(void *); void *arg; lwp_t t; volatile enum { FREE, BUSY, DONE } state; } threads[8];

static void *run(void *which) {
	const int i = (int)which;
	threads[i].what(threads[i].arg);
	threads[i].state = DONE;
	return NULL;
}
void hw_thread(int (*what)(void *), void *arg) {
	for (int i = 0; i < 8; i++) {
		if (threads[i].state == DONE) LWP_JoinThread(threads[i].t, NULL), threads[i].state = FREE;	// what one leaves behind goes when the next is needed
		if (threads[i].state != FREE) continue;
		threads[i].what = what, threads[i].arg = arg, threads[i].state = BUSY;
		if (LWP_CreateThread(&threads[i].t, run, (void *)i, NULL, 65536, 40)) threads[i].state = FREE;
		return;
	}
}

// --------------------------------------------------------------- the internet
static volatile int joined;			// 1 yes, 0 not yet, -1 no
static volatile bool joining;

static int join(void *nothing) {		// asking takes seconds, so not where the game would have to wait
	for (int i = 0; i < 4; i++) {
		if (net_init() >= 0 && net_gethostip()) {
			joined = 1, joining = false;
			return 0;
		}
		usleep(500000);
	}
	joined = -1, joining = false;
	return 0;
}

bool hw_net(bool on) {
	if (!on || joined == 1 || joining) return true;
	joined = 0, joining = true;
	hw_thread(join, NULL);
	return true;
}

int hw_net_joined(void) { return joined; }

// ---------------------------------------------------------------- the SD card
bool hw_card(void) { return card; }

int hw_card_free(void) {
	struct statvfs s;
	return statvfs(".", &s) ? 0 : (u64)s.f_bfree * s.f_frsize / 1000000;
}

const char *hw_own_file(void) { return NULL; }
void hw_let_go(bool yes) { }
