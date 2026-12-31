#include "tape.h"
#include "screens.h"
#include "net.h"
#include "online.h"
#ifdef PORT
#include "pack.h"
#endif
#include "scene.h"
#include "updates.h"
#include "view.h"
#include "wega.h"

void button_draw(const Button *b, int fill) {
	low_box(b->x, b->y, b->w, b->h, fill, UI_INK);
	low_text_centre(b->x + b->w / 2, b->y + (b->h - 9) / 2, b->text, UI_INK, -1);
}

bool button_hit(const Button *b, u32 keys) {
	if (!tapped(b->x, b->y, b->w, b->h) && !(pen.pressed & keys)) return false;
	sfx(SFX_CLICK, 200, 128);
	return true;
}

// The camera drifts round his pen while the menus are up.
void stage(int word, fx y) {
#ifdef PORT
	port_stage = word == WORD_LOGO ? LOW_OVER : LOW_ALONE;
#endif
	if (online) online_idle();
	wega_update();
	int drift = wave(frame * 26) / 5;
	fx mx, my, mz;
	cam = (Camera){.x = FX(6.9), .y = FX(1.75), .z = LAIR_Z + FX(1.3) + drift, .zoom = ONE};
	wega_mouth(&mx, &my, &mz);
	cam.yaw = heading_to(mx - cam.x, mz - cam.z);
	cam.pitch = word == WORD_LOGO ? -DEG(5) : DEG(3);
	const bool beside = ONE_SCREEN && word == WORD_LOGO;		// the name on the left, and him on the right
	if (beside) cam.yaw -= DEG(17), cam.pitch = -DEG(9);
#ifdef PORT
	if (port_idle) return;
#endif
	view_begin();
	view_rooms(ROOM_HALL);
	scene_props();
	view_flat();
	if (word < WORD_COUNT) flat_word(word, FX(beside ? 62 : 128), y + fmul(wave(frame * 200), FX(2)), word == WORD_LOGO ? ONE_SCREEN ? FX(0.7) : FX(0.74) : ONE);
	view_end();
}

void set_stage(int picture, int tune) {
#ifdef PORT
	sound_room(0, false);
#endif
	torch = false;
	light_all(32, 32, 32);
	wega_reset();
	memset(&shift, 0, sizeof(shift));
	shift.happy = FX(100);
	shift.hopper = STOCK_MOST;
	shift.tongue = ONE;
	wega.tongue = true;
	icons_begin();
	icons_end();
	low_picture(picture);
	if (tune >= 0) music(tune);
	fade_in();
}

#ifdef GEKKO
#define DEVICE_NAME "  Wii"
#elif defined __WIIU__
#define DEVICE_NAME "  Wii U"
#elif defined __PSP__
#define DEVICE_NAME "  PSP"
#elif defined PORT
#define DEVICE_NAME (hw_fast ? "  New 3DS" : "  3DS")
#else
#define DEVICE_NAME (dsi ? "  DSi" : tape_pak ? "  +8 MB" : "")
#endif

// ------------------------------------------------------------ switching on
// The name comes up out of the dark with the chime of the PA, and then he swallows it.
void boot_screen(void) {
	enum { LANDED = 12, EATEN = 92, GONE = 106 };
	low_picture(PIC_TITLE);
	low_fill(0, 0, 256, 192, UI_INK);
	low_text_centre(128, 92, "Don't cross the ring", UI_LILAC, -1);
#ifdef PORT
	port_stage = LOW_NOT;
#endif
	fade_in();
	for (int t = 0; t < GONE + 6; t++) {
		next_frame();
#ifndef AUTOPLAY
		if (t > 6 && (pen.pressed || pen.down)) break;
#endif
		if (t == LANDED - 4) sfx(SFX_CHIME, 255, 128);
		if (t == EATEN - 4) sfx(SFX_GULP, 255, 128);
		// A little too large and back again; at the end it gets longer, and down it goes.
		fx size = t < LANDED ? ONE * t / LANDED : t < LANDED + 10 ? ONE + wave((t - LANDED) * 1638) / 9 : ONE, y = FX(96);
		if (t >= EATEN) {
			int k = clampi(t - EATEN, 0, GONE - EATEN) * ONE / (GONE - EATEN);
			k = fmul(k, k);
			size = ONE - k, y += fmul(k, FX(70));
		}
		cam = (Camera){.zoom = ONE};
		view_begin();
		view_flat();
		if (size > ONE / 16) flat_word(WORD_LOGO, FX(128), y, fmul(size, FX(0.95)));
		if (ONE_SCREEN && t < EATEN) flat_text_centre(128, 168, "Don't cross the ring", RGB15(24, 18, 31));
		int glow = clampi(t < EATEN ? t - 4 : (GONE - t) * 2, 0, 20) + (t >= LANDED && t < LANDED + 10 ? LANDED + 10 - t : 0);
		flat_glow(FX(128), FX(96), FX(150), FX(100), RGB15(17, 8, 27), glow);
		view_end();
	}
	fade_out();
}

// ------------------------------------------------------------------- title
static void title_draw(const Button *b, int count) {
	char text[40];
	low_clear(0, 0, 256, 192);
	for (int i = 0; i < count; i++) if (b[i].text) button_draw(&b[i], i ? UI_CREAM : UI_AMBER);
	sniprintf(text, sizeof(text), "Level %d", level_of(progress.xp, NULL, NULL));
	const int top = ONE_SCREEN ? 3 : 14;
	low_text(248 - text_width(text), top, text, UI_CREAM, UI_INK);
	low_fill(0, 179, 256, 13, UI_DARK);
	low_text_centre(128, 182, "Inspired by the game Feed Maltigi on Roblox", UI_CREAM, -1);
	sniprintf(text, sizeof(text), "Version %s%s", VERSION_NAME, DEVICE_NAME);
	low_text(8, top, text, UI_TEAL, UI_INK);
}

int title_screen(void) {
	const Button first[6] = {{26, 122, 100, 24, "Single player"}, {130, 122, 100, 24, "Online"}, {137, 150, 46, 24, "Update"}, {10, 150, 56, 24, "Settings"}, {69, 150, 65, 24, "Update log"}, {186, 150, 60, 24, "Feedback"}};
	set_stage(PIC_TITLE, TUNE_TITLE);
	title_draw(first, 6);
	for (int t = 0;; t++) {
		next_frame();
		int act = t % 900;
		if (act == 40) wega_mood(MOOD_WAVE);
		if (act == 300) wega_mood(MOOD_HUNGRY);
		if (act == 520) wega_mood(MOOD_EAGER);
		if (act == 660) wega_mood(MOOD_CALM);
		wega_watch(cam.x, cam.y, cam.z);
		stage(WORD_LOGO, ONE_SCREEN ? FX(64) : FX(150));
		bool on = button_hit(&first[1], 0);
#ifdef PLAY_ONLINE
		on |= t > 3;
#endif
		bool check = !on && button_hit(&first[2], 0);
		bool tune = !on && !check && button_hit(&first[3], 0);
		bool log = !on && !check && !tune && button_hit(&first[4], 0);
		bool say = !on && !check && !tune && !log && button_hit(&first[5], 0);
		if (!on && !check && !tune && !log && !say && !button_hit(&first[0], ACCEPT)) continue;
		fade_out();
		return on ? TITLE_ONLINE : check ? TITLE_UPDATE : tune ? TITLE_SETTINGS : log ? TITLE_LOG : say ? TITLE_FEEDBACK : TITLE_ALONE;
	}
}

// ------------------------------------------------------------- the update log
void log_screen(void) {
	const Button older = {26, 156, 62, 22, "Older"}, newer = {92, 156, 62, 22, "Newer"}, back = {168, 156, 62, 22, "Back"};
	const int count = sizeof(updates) / sizeof(*updates);
	set_stage(PIC_BOARD, TUNE_SHOP);
	for (int at = 0;;) {
		char text[48];
		low_clear(0, 0, 256, 192);
		sniprintf(text, sizeof(text), "Version %s", updates[at].name);
		low_text(26, 19, text, UI_RED, -1);
		low_text(230 - text_width(updates[at].date), 19, updates[at].date, UI_BROWN, -1);
		low_fill(24, 30, 208, 1, UI_RULE);
		low_paragraph(26, 36, 204, updates[at].lines, UI_INK);
		if (at + 1 < count) button_draw(&older, UI_CREAM);
		if (at) button_draw(&newer, UI_CREAM);
		button_draw(&back, UI_AMBER);
		for (int turn = 0; !turn; at += turn) {
			next_frame();
			stage(WORD_COUNT, 0);
			if (button_hit(&back, KEY_B)) { fade_out(); return; }
			if (at + 1 < count && button_hit(&older, KEY_RIGHT)) turn = 1;
			else if (at && button_hit(&newer, KEY_LEFT)) turn = -1;
		}
	}
}

// ------------------------------------------------------------ the first time
void how_screen(void) {
	Button go = {72, 156, 112, 22, "Go in"};
	set_stage(PIC_BOARD, TUNE_SHOP);
	low_text_centre(128, 19, "How to feed Wega", UI_RED, -1);
	low_fill(40, 30, 176, 1, UI_RULE);
	char text[640];
	sniprintf(text, sizeof(text), "%s%s", "Drag things from shipping to the freezer. Food crates go right, over the low wall. Water barrels go left, down the hole.\n"
		"Food comes out on the belt in the hall, and ice out of the return chute. Drop it all on the end of Wega's tongue, but never step on it. The crusher is only for rubbish.\n",
#ifdef GEKKO
		"Left stick: walk.  Right stick, or point: look."
		"\nA: grab, drop.  B: run.  Minus: map and shop."
#elif defined __PSP__
		"Stick: walk, turn.  L R: sidestep.\nUp, down: look.  X: grab, drop."
		"\nO: run.  Select: map and shop."
#elif defined __WIIU__
		"Left stick: walk.  Right stick, or touch: look."
		"\nA: grab, drop.  B: run.  The map is on the GamePad."
#elif defined PORT
		TWO_STICKS ? "Circle Pad: walk.  C-stick or pen: look round.\nA or ZR: grab, take, drop.  B or ZL: run." : "Circle Pad: walk and turn.  L R: sidestep.\nPen: look round.  A: grab, take, drop.  B: run."
#else
		"D-pad: walk and turn.  L R: sidestep.\nPen: look round.  A: grab, take, drop."
#endif
		);
	low_paragraph(24, 34, 208, text, UI_INK);
	button_draw(&go, UI_AMBER);
	do {
		next_frame();
		stage(WORD_COUNT, 0);
	} while (!button_hit(&go, ACCEPT));
	fade_out();
}

// ---------------------------------------------------------------- settings
enum { SET_MUSIC, SET_SOUNDS, SET_SPEECH, SET_LOOK, SET_PAD, SET_HAND, SET_VOICES, SET_FLASH, SET_SHAKE, SET_DEVICES, SET_MOTION, SET_HD, SETTINGS_ALL };
#ifdef PORT
#ifdef __3DS__
#define SETTINGS (HD_PARTS && wifi_too ? SETTINGS_ALL : SET_HD)
#else
#define SETTINGS SET_MOTION
#endif
#define SET_TOP 32
#define SET_HIGH 11
#else
#define SETTINGS SET_MOTION			// a DS cannot tell which way it is held
#define SET_TOP 32
#define SET_HIGH 13
#endif

static bool wifi_too;				// there is a way to the Wi-Fi from here: not in the middle of a game
static bool hd_wanted;

static u8 *level_for(int row) { return row == SET_MUSIC ? &progress.music : row == SET_SOUNDS ? &progress.sounds : row == SET_SPEECH ? &progress.speech : row == SET_LOOK ? &progress.look : NULL; }
static bool *switch_for(int row) {
	return row == SET_PAD ? &progress.strafe : row == SET_HAND ? &progress.lefty : row == SET_VOICES ? &progress.deaf : row == SET_FLASH ? &progress.calm : row == SET_SHAKE ? &progress.steady : row == SET_DEVICES ? &progress.unmarked : &progress.motion;
}

static void setting_draw(int row, bool chosen) {
	const char *const names[] = {"Music", "Sounds", "Announcements", "Turning speed", DEVICE == 1 ? "D-pad left and right" : TWO_STICKS ? "D-pad left and right" : "Pad left and right", "Left-handed buttons", "Voice chat", "Flashing lights", "Shaking", "Show others' consoles", "Turn by moving the console", "Install HD visuals and audio"};
	static const char *const words[][2] = {{"turn", "sidestep"}, {"off", "on"}, {"on", "off"}, {"on", "off"}, {"on", "off"}, {"on", "off"}, {"off", "on"}};
	int y = SET_TOP + row * SET_HIGH;
	low_clear(22, y, 212, SET_HIGH);
	if (chosen) low_fill(22, y, 212, SET_HIGH - 1, UI_CREAM);
	low_text(27, y + (SET_HIGH - 9) / 2 + 1, names[row], UI_INK, -1);
	const u8 *level = level_for(row);
	if (level) {
		for (int i = 0; i < LOUDEST; i++) low_box(152 + i * 15, y + 1, 13, SET_HIGH - 3, i < *level ? UI_AMBER : UI_WHITE, UI_INK);
		return;
	}
#ifdef PORT
	const char *word = row == SET_HD ? pack_here() ? "installed" : "install" : words[row - SET_PAD][*switch_for(row)];
#else
	const char *word = words[row - SET_PAD][*switch_for(row)];
#endif
	low_box(168, y, 59, SET_HIGH - 1, UI_WHITE, UI_INK);
	low_text_centre(198, y + (SET_HIGH - 9) / 2, word, UI_INK, -1);
}

#ifndef PORT
static const Button wifi_button = {28, 165, 96, 16, "Wi-Fi setup"};
#endif

bool settings_step(bool fresh, bool buttons) {
#ifdef PORT
	static const Button done = {88, 165, 80, 16, "Done"};
#else
	const Button done = {wifi_too ? 146 : 88, 165, 80, 16, "Done"};
#endif
	static int at;
	int was = at, row = -1, to = -1;			// to: a level, if one was tapped
	if (fresh) {
		at = was = buttons ? 0 : -1;
		icons_begin();
		icons_end();
		low_picture(PIC_BOARD);
		low_light(32, 32, 32);
		low_text(26, 19, "Settings", UI_RED, -1);
		low_fill(24, 30, 208, 1, UI_RULE);
		for (int i = 0; i < SETTINGS; i++) setting_draw(i, i == at);
		button_draw(&done, UI_AMBER);
#ifndef PORT
		if (wifi_too) button_draw(&wifi_button, UI_CREAM);
#endif
	}
	int step = 0;
	if (buttons) {
		at = clampi(at + !!(pen.pressed & KEY_DOWN) - !!(pen.pressed & KEY_UP), 0, SETTINGS - 1);
		step = !!(pen.pressed & (KEY_RIGHT | KEY_A)) - !!(pen.pressed & KEY_LEFT);
		if (step) row = at;
	}
	for (int i = 0; i < SETTINGS; i++) {
		if (!tapped(22, SET_TOP + i * SET_HIGH, 212, SET_HIGH)) continue;
		row = i;
		if (buttons) at = i;
		if (pen.x >= 150) to = clampi((pen.x - 150) / 15 + 1, 1, LOUDEST);
	}
	if (row >= 0) {
		u8 *level = level_for(row);
		int least = row == SET_LOOK ? 1 : 0;
		if (level && to >= 0) *level = to == 1 && *level == 1 ? least : to;		// tap the first again for silence
		else if (level && step) *level = clampi(*level + step, least, LOUDEST);
		else if (row == SET_HD) hd_wanted = true;
		else if (!level) *switch_for(row) = !*switch_for(row);
		sfx(row == SET_SPEECH ? SFX_CHIME : SFX_CLICK, 200, 128);
	}
	if (row >= 0) setting_draw(row, row == at);
	if (at != was) setting_draw(was, false), setting_draw(at, true);
	if (!button_hit(&done, buttons ? KEY_B | KEY_START : 0)) return false;
	save_write();
	return true;
}

void settings_screen(void) {
	set_stage(PIC_BOARD, -1);
#ifdef PORT
	wifi_too = true;
#else
	wifi_too = link_sets_up();
#endif
	for (bool fresh = true; !settings_step(fresh, true);) {
		next_frame();
		stage(WORD_COUNT, 0);
		fresh = false;
#ifndef PORT
		if (!wifi_too || !button_hit(&wifi_button, KEY_SELECT)) continue;
		save_write();
		wifi_page();
		net_end();
		fresh = true;
#elif HD_PARTS
		if (!hd_wanted) continue;
		hd_wanted = false;
		save_write();
		fade_out();
		hd_page();
		set_stage(PIC_BOARD, -1);
		fresh = true;
#endif
	}
	wifi_too = false;
	fade_out();
}

// ------------------------------------------- the shop, on the bottom screen
static const struct { const char *name, *use; int price; } gear[GEAR_COUNT] = {
	[GEAR_WHEELS] = {"Trolley wheels", "You drag crates much faster", 70},
	[GEAR_SHOES] = {"Running shoes", "You walk faster than he does", 80},
	[GEAR_TRAY] = {"Big tray", "Carry five things, not three", 90},
	[GEAR_TURBO] = {"Turbo kitchens", "Food comes out twice as fast", 85},
	[GEAR_FANS] = {"Better fans", "He heats up more slowly", 75},
};

static void shop_draw(void) {
	char text[24];
	low_clear(0, 0, 256, 192);
	low_text(24, 19, "Shop", UI_RED, -1);
	sniprintf(text, sizeof(text), "You have $%d", progress.coins);
	low_text(228 - text_width(text), 19, text, UI_INK, -1);
	for (int i = 0; i < GEAR_COUNT; i++) {
		int y = 34 + i * 23;
		bool afford = progress.coins >= gear[i].price;
		low_fill(24, y - 2, 206, 1, UI_RULE);
		low_text(26, y, gear[i].name, UI_INK, -1);
		low_text(26, y + 10, gear[i].use, UI_BROWN, -1);
		if (has(i)) low_text(198, y + 5, "Yours", UI_BROWN, -1);
		else {
			sniprintf(text, sizeof(text), "$%d", gear[i].price);
			low_box(196, y, 34, 18, afford ? UI_AMBER : UI_PAPER, afford ? UI_INK : UI_GREY);
			low_text_centre(213, y + 5, text, afford ? UI_INK : UI_GREY, -1);
		}
	}
}

bool shop_owns(int x, int y) { return y > 32 && y < 33 + GEAR_COUNT * 23 && x > 24 && x < 232; }

void shop_step(bool fresh) {			// while you stand in the shop; the game goes on
	static int shown;
	int now = progress.coins | progress.gear << 16;
	if (fresh) icons_begin(), icons_end();
	if (fresh || now != shown) {
		shop_draw();
		low_text_centre(128, 160, "Tap something to buy it", UI_BROWN, -1);
		shown = now;
	}
	for (int i = 0; i < GEAR_COUNT; i++) {
		if (has(i) || !tapped(24, 33 + i * 23, 208, 22)) continue;
		if (progress.coins < gear[i].price) {
			sfx(SFX_ALARM, 90, 128);
			continue;
		}
		progress.coins -= gear[i].price;
		progress.gear |= 1 << i;
		save_write();
		sfx(SFX_COINS, 230, 128);
	}
}
