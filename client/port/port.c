// The DS's frames, buttons and pen, from whatever this console has.
#include "common.h"

HwInput port_input;
const int hw_icons = TEX_ICONS;
static u32 before;

#ifdef PROFILE
uint32_t prof[P_COUNT], prof_at[P_COUNT], prof_gaps[5];
static uint32_t mix_then[P_COUNT];
void prof_on(int what) { prof_at[what] = hw_ticks(), mix_then[what] = prof[P_MIX]; }
void prof_off(int what) { prof[what] += (uint32_t)hw_ticks() - prof_at[what] - (what == P_MIX ? 0 : prof[P_MIX] - mix_then[what]); }	// without the sound, which comes in between
#endif

void setBrightness(int screens, int level) { port_dark = -level / 16.0f; }

// -------------------------------------------------------------- keeping up
// The game takes sixty steps a second, whatever the picture does. When drawing takes too long some
// pictures are left out, so nobody ever walks through treacle, and then less is drawn.
bool port_idle;
int port_ease;
static float gpu, cpu;				// thousandths of a second for a picture, of late
static u32 shown, stepped;
float port_worst;				// the longest the game itself took

#ifndef EASE
#define EASE -1					// a test build can stay at one level
#endif
#ifdef __PSP__
// It gives up what is finest to keep up sixty pictures a second. Where that is not enough there are thirty,
// evenly, for a good while: some of each would look worse than either.
int hw_due = 1;
static int pace = 1;				// sixtieths of a second for each picture
#define BUSY (pace < 2 ? 14.5f : 29)
#define SKIPS (pace - 1)
#else
#define BUSY 14.5f
#define SKIPS 0
#endif

static void choose(float drawing, float working, bool skipped) {
	static int late, easy, wait = 480;			// wait: how long all has to be easy before trying more
	static u32 raised;
	const bool loading = drawing > 100 || working > 100;
	if (!loading) gpu += (drawing - gpu) / 8, cpu += (working - cpu) / 8, port_worst = fmaxf(port_worst, working);
	if (EASE >= 0 || !shown) {
		port_ease = EASE >= 0 ? EASE : hw_fast ? 1 : 2;
		if (shown++ < 2) hw_ease(port_ease);
		return;
	}
	shown++;
	if (loading) return;
#ifdef __PSP__
	const bool now = drawing > BUSY + 1 || working > BUSY + 1 || skipped;
	late = maxi(0, late + (now ? 1 : -1));		// most of them, for a second or so
	if (late > 40 && port_ease > 1 && pace < 2) {
		pace = 2, late = easy = 0;
		if (raised && shown - raised < 900) wait = mini(wait * 2, 60 * 60 * 5);
		raised = 0;
		return;
	}
	if (pace > 1) {
		easy = gpu < 12.5f && cpu < 13.5f ? easy + 1 : 0;
		if (easy > wait / 4) pace = 1, late = easy = 0, raised = shown;
		else if (late > 60 && port_ease < HW_EASIEST) hw_ease(++port_ease), late = easy = 0;
		return;
	}
	late = mini(late, 90);				// so that it comes down again soon enough
#else
	late = gpu > BUSY || cpu > BUSY || skipped ? late + 1 : 0;
#endif
	// The next level up is about twice the work for the graphics hardware.
	easy = gpu < 6.5f && cpu < 10 ? easy + 1 : 0;
	int to = port_ease;
#ifdef __PSP__
	const int bear = 24, last = 2;			// from there half as many pictures look better than plainer ones
#else
	const int bear = 12, last = HW_EASIEST;
#endif
	if (late > bear && to < last) {
		to++;
		if (raised && shown - raised < 900) wait = mini(wait * 2, 60 * 60 * 5);	// that was too much: not again soon
		raised = 0;
	} else if (easy > wait && to > 0) to--, raised = shown;
	if (to == port_ease) return;
	hw_ease(port_ease = to);
	late = easy = 0;
}

void threadWaitForVBlank(void) {
	static u32 steps, base;
	static u64 since;
	static int left_out;
	OFF(P_STEP)
	if (!port_idle || port_flushed()) {
		HwScene top;
		HwLow low;
#ifdef SLOW						// a test: a console that cannot keep up, on and off
		if (shown > 400 && shown / 200 % 2) for (u64 t = hw_ticks(); hw_ticks() - t < hw_ticks_a_second / 1000 * SLOW;) ;
#endif
		const float worked = since ? (hw_ticks() - since) * 1000.0f / hw_ticks_a_second : 0;
		ON(P_SCENE) port_scene(&top); OFF(P_SCENE)
		ON(P_LOW) port_low(&low); OFF(P_LOW)
#ifdef __PSP__
		hw_due = pace > 1 ? left_out + 1 : 1;	// menus do not leave any out
#endif
		hw_show(&top, &low);
		since = hw_ticks();
		port_frame_begin();
		choose(hw_drawing(), worked + hw_building(), left_out > SKIPS);
		left_out = 0;
	} else left_out++;
	steps++, stepped++;
	int behind = (int)(hw_beats() - base) - (int)steps;
	if (behind > 6 || behind < -1) base = hw_beats() - steps, behind = 0;	// a long stop is not made up for
	port_idle = behind > 0 && left_out < 3;
#ifdef __PSP__
	if (left_out < pace - 1) port_idle = true;
#endif
	port_mic_step();
	ON(P_STEP)
}

// ----------------------------------------------------------------- controls
void scanKeys(void) {
	before = port_input.keys;
	hw_input(&port_input);
}
u32 keysHeld(void) { return port_input.keys; }
u32 keysDown(void) { return port_input.keys & ~before; }
bool touchRead(touchPosition *at) {
	at->px = port_input.x, at->py = port_input.y;
	return port_input.touch;
}

// How it is getting on, for whoever wants to know.
void port_speed(char *to, int size) {
	static u32 then, pictures, before;
	static int rate = 60, pace = 60;
	u32 now = hw_beats();
	if (now - then >= 60) rate = (shown - pictures) * 60 / (now - then), pace = (stepped - before) * 60 / (now - then), then = now, pictures = shown, before = stepped;
	snprintf(to, size, "%d fps of %d  GPU %.1f  CPU %.1f  %dk  L%d %s", rate, pace, gpu, cpu, port_drawn / 1000, port_ease, hw_fast ? "New" : "old");
}
