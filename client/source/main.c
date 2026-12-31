// Feed Wega: keep him fed, keep him cool, and don't get too close.
#include "crypto.h"
#include "game.h"
#include "online.h"
#include "screens.h"
#include "tape.h"
#include "view.h"
#include "wega.h"
#include <stdlib.h>
#include <time.h>

Input pen;
u32 frame;
bool dsi;
const char *launched_as;
bool mirrored;

static int dark = 16, dark_goal = 16;	// 16 is black
static u32 seed = 0x61676557;

bool on_shift;				// a game is on, and not a menu
#ifdef AUTOPLAY
u32 bot_keys(void);
void menu_test(void);
#endif

u32 rnd(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

// A B X Y for the D-pad, and the other way round.
static u32 other_hand(u32 keys) {
	static const u16 pairs[4][2] = {{KEY_X, KEY_UP}, {KEY_B, KEY_DOWN}, {KEY_Y, KEY_LEFT}, {KEY_A, KEY_RIGHT}};
	u32 out = keys & ~(KEY_X | KEY_B | KEY_Y | KEY_A | KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT);
	for (int i = 0; i < 4; i++) out |= (keys & pairs[i][0] ? pairs[i][1] : 0) | (keys & pairs[i][1] ? pairs[i][0] : 0);
	return out;
}

void next_frame(void) {
	if (!pmMainLoop()) {			// also sleeps while the lid is shut
#ifdef PORT
		save_write();
#endif
		exit(0);
	}
	threadWaitForVBlank();
	video_vblank();
	frame++;
	if (dark != dark_goal) {
		dark += dark < dark_goal ? 1 : -1;
		setBrightness(3, -dark);
	}

	scanKeys();
	bool was = pen.held;
	touchPosition at;
	pen.held = touchRead(&at);
	pen.keys = keysHeld() & ~KEY_TOUCH;
	pen.pressed = keysDown() & ~KEY_TOUCH;
#ifdef PORT
	pen.walk_x = port_input.walk_x, pen.walk_y = port_input.walk_y, pen.look_x = port_input.look_x, pen.look_y = port_input.look_y;
	pen.spin = port_input.turn, pen.tip = port_input.tilt;
	hw_motion(progress.motion);
#endif
	if (mirrored) pen.keys = other_hand(pen.keys), pen.pressed = other_hand(pen.pressed);
	if (pen.held) pen.x = at.px, pen.y = at.py;
	pen.down = pen.held && !was;
	pen.up = !pen.held && was;
	if (pen.down || pen.pressed) {			// the player's timing shuffles the luck
		seed = (seed ^ frame * 2654435761u) | 1;
		u64 now[2] = {tickGetCount(), (u64)pen.pressed << 32 | pen.x << 16 | pen.y};
		stir(now, sizeof(now));
	}
#ifdef MENUTEST
	menu_test();
#elif defined AUTOPLAY && !defined PADTEST
	pen.held = pen.down = false;
	pen.keys = on_shift ? bot_keys() | (online && frame / 200 % 4 == 0 ? KEY_X : 0) : 0;
	pen.pressed = on_shift ? pen.keys : frame % 90 == 0 ? KEY_A : 0;
#endif
	sound_step();
}

void fade_out(void) {
	dark_goal = 16;
	while (dark != dark_goal) next_frame();
}

void fade_in(void) {
	dark = 16;
	dark_goal = 0;
}

static void work(void) {
	if (!progress.xp) how_screen();
	on_shift = true;
	shift_play();
	on_shift = false;
}

int main(int argc, char **argv) {
	if (argc > 0) launched_as = argv[0];
	setBrightness(3, -16);
	dsi = isDSiMode();
	if (dsi) setCpuClock(true);
#ifdef FORCE_DSI
	dsi = true;
#endif
	video_init();
	world_init();
	view_init();
	sound_init();
	save_load();
	tape_open();
	time_t clock = time(NULL);
	stir(&clock, sizeof(clock));
#if !defined ICY && !defined HDTEST
	boot_screen();
#endif
#if HDTEST == 2
	settings_screen();
#elif HDTEST == 3
	update_check();
#elif defined HDTEST
	hd_page();
#endif
	for (;;) {
		int go = title_screen();
		if (go == TITLE_ONLINE) lobby();
		else if (go == TITLE_UPDATE) update_check();
		else if (go == TITLE_SETTINGS) settings_screen();
		else if (go == TITLE_LOG) log_screen();
		else if (go == TITLE_FEEDBACK) feedback_page();
		else work();
	}
}
