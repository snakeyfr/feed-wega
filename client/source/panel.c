// The bottom screen: a map of the facility, or the control panel in the control room.
#include "online.h"
#include "screens.h"
#include "view.h"
#include "wega.h"

#ifdef __PSP__
#define DEVICE_SHOUT "Square shouts."
#define BUTTON_MAP "Select"
#else
#define BUTTON_MAP "Minus"
#define DEVICE_SHOUT "Y or C shouts."
#endif

typedef enum { SHOW_NOTHING, SHOW_MAP, SHOW_PANEL, SHOW_SEWER, SHOW_EATEN, SHOW_ASK, SHOW_SHOP, SHOW_SETTINGS, SHOW_REPORT } Show;
typedef struct { int x, y, w, h; } Box;

static const Box act = {64, 163, 128, 25}, order_button = {8, 129, 116, 24}, breaker = {132, 129, 116, 24}, talk_button = {8, 160, 240, 24};
static Show showing;
static int seen[12];			// what each part last showed, so that only changes are drawn
static bool asking, tuning, reporting, left, on_air;	// online: the box with the way out, what is behind it, and the PA button held
static int talking, pressed;		// frames until the order button works again

static bool changed(int part, int value) {
	if (seen[part] == value) return false;
	seen[part] = value;
	return true;
}

static bool inside(const Box *b, int x, int y) { return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h; }
static bool hit(const Box *b) { return tapped(b->x, b->y, b->w, b->h); }

static void button(const Box *b, const char *text, int fill, int ink) {
	low_box(b->x, b->y, b->w, b->h, fill, UI_INK);
	low_fill(b->x + 3, b->y + 2, b->w - 6, 1, fill == UI_DARK ? UI_GREY : UI_WHITE);
	low_text_centre(b->x + b->w / 2, b->y + (b->h - 9) / 2, text, ink, -1);
}

void panel_reset(void) {
	showing = SHOW_NOTHING;
	if (talking) talk_stop();
	talking = 0;
	asking = tuning = reporting = left = on_air = false;
}

void panel_ask(void) { asking = !asking && !tuning && !reporting, tuning = reporting = false; }
bool panel_left(void) { return left; }
bool panel_on_air(void) { return on_air; }

bool panel_owns(int x, int y) {
	if (showing == SHOW_ASK || showing == SHOW_SETTINGS || showing == SHOW_REPORT) return true;
	if (showing == SHOW_SHOP) return shop_owns(x, y);
	if (showing == SHOW_MAP) return inside(&act, x, y);
	return showing == SHOW_PANEL && (inside(&order_button, x, y) || inside(&breaker, x, y) || inside(&talk_button, x, y) || talking || on_air);
}

// What the player ought to do next, in a few words.
static const char nothing[] = "Check on him from the observation room", nothing_yet[] = "Reach level 3 to get into administration";
static const char *advice(void) {
	int food = stocked(FOOD), water = stocked(WATER);
	if (player.grabbed) return "Oh dear.";
	if (player.duct) return "Along with the food you go";
	if (player.room == ROOM_WORKS) return "Climb on to the belt to get back in";
	if (player.frozen) return "You are an ice cube. Press anything!";
	if (player.zapped) return "BZZZZZZT!";
	if (player.up) return shift.event == EVENT_ATTACK ? "Best seats in the house" : player.room == ROOM_CONTROL ? "Keep an eye on him" : "The second floor. Nothing can reach you";
	if (player.killed) return "Maltigi got you. Back in a moment...";
	if (shift.event == EVENT_RAID) return player.count ? "One throw stops a Maltigi, the next one kills him" : player.health < HEALTHY / 2 ? "You are badly hurt. Get away from them!" : "MALTIGI RAID! Keep moving!";
	if (shift.event == EVENT_ATTACK) return player.room == ROOM_HALL ? "RUN! Get into a side room!" : "He can't reach in here. Wait.";
	if (shift.loose && !shift.event) {
		static char text[64];
		sniprintf(text, sizeof(text), "A Maltigi got out! He leaves in %d seconds", mini(20, (shift.loose + SECOND - 1) / SECOND));
		return text;
	}
	if (!shift.happy) return "SATISFACTION ZERO! He is about to snap!";
	if (shift.dark) return "Power cut! The breaker is down in the basement";
	if (player.crate >= 0) {
		const Crate *c = &shift.crates[player.crate];
		CrateState place = crate_place(c->x, c->z);
		if (place == CRATE_RAMP) return "The crusher is for rubbish. Let go to crush it";
		if (place && !crate_wanted(c)) return c->kind == FOOD ? "That hole is for water" : "Only food goes on that belt";
		if (shift.stock[c->kind] >= shift.hopper) return "There is no room for any more of that";
		return c->kind == FOOD ? "In the freezer, go right: over the low wall" : "In the freezer, go left: down the hole";
	}
	if (player.count) return player.stack[player.count - 1] == ICE ? "Ice cools him. Drop it on his tongue" : "Drop it on his tongue. Don't step on it!";
	if (shift.machine) return "The ice comes out of the return chute";
	for (int i = 0; i < ITEMS; i++) if (shift.items[i].kind == ICE && shift.items[i].state == ITEM_LANDED && room_at(shift.items[i].x, shift.items[i].z) == ROOM_FREEZER) return "There is ice under the return chute";
	if (food < 10) return "Fetch a food crate from shipping";
	if (water < 8) return "Fetch a water barrel from shipping";
	if (shift.heat > FX(28)) return "He is hot. The ice machine is in the freezer";
	if (food > shift.stock[FOOD]) return "Food is coming along the conveyor belt";
	return cleared() ? nothing : nothing_yet;
}

static void map_icon(int icon, fx x, fx z, int angle, fx scale, bool up) {
	const RoomPlan *r = &room_plan[room_of(x, z, up)];			// other floors are drawn beside this one
	x += r->map_x, z += r->map_z;
	low_icon(icon, MAP_X + (fmul(x, MAP_SCALE) >> 12), MAP_Y + (fmul(z, MAP_SCALE) >> 12), angle, scale);
}

static void map_step(bool fresh) {
	char text[48];
	if (fresh) memset(seen, -1, sizeof(seen));
	int level = level_of(progress.xp, NULL, NULL), here = online ? people_count : 0;
	if (changed(0, level | here << 10)) {
		low_clear(0, 0, 256, 12);
		low_text(6, 2, online ? "Online" : "Single player", UI_AMBER, UI_INK);
		if (online) sniprintf(text, sizeof(text), "%d of %d here", here, PEOPLE);
		else strcpy(text, "Upgrades are in the shop");
		low_text(250 - text_width(text), 2, text, UI_CREAM, UI_INK);
	}
	const char *words = advice();
	if (changed(1, (int)words + (shift.loose + SECOND - 1) / SECOND)) {
		low_clear(0, 146, 256, 15);
		low_text_centre(128, 149, words, shift.event || shift.loose || !shift.happy ? UI_CORAL : UI_CREAM, UI_INK);
	}
	const char *doing = player.action ? action_name(player.action) : "-";
	if (changed(2, (int)doing)) button(&act, doing, player.action ? UI_AMBER : UI_DARK, player.action ? UI_INK : UI_GREY);
	for (int k = 0; k < 2; k++) {
		int n = stocked(k);
		if (!changed(3 + k, n)) continue;
		int x = k ? 200 : 6;
		low_clear(x, 165, 50, 22);
		low_text(x + 2, 165, k ? "Water" : "Food", UI_CREAM, UI_INK);
		sniprintf(text, sizeof(text), "%d left", n);
		low_text(x + 2, 176, text, n < 10 ? UI_CORAL : UI_GREEN, UI_INK);
	}
	if (shift.dark) low_light(12, 12, 16);
	else if ((shift.event == EVENT_ATTACK || shift.happy < CRITICAL) && ((frame & 16) || progress.calm)) low_light(32, 20, 20);
	else low_light(32, 32, 32);

	icons_begin();
	map_icon(ICON_ME, player.x, player.z, -player.yaw, ONE, player.up);
	if (shift.event == EVENT_ATTACK) map_icon(ICON_ANGRY, wega.x, wega.z, 0, ONE + absi(wave(frame * 500)) / 6, false);
	else map_icon(ICON_WEGA, wega.x, wega.z, 0, ONE, false);
	if (shift.dark && (frame & 32)) map_icon(ICON_ALERT, BREAKER_X - FX(1), BREAKER_Z, 0, ONE, false);
	if (frame & 32) {					// where to go
		if (player.crate >= 0) {
			bool food = shift.crates[player.crate].kind == FOOD;
			map_icon(ICON_ALERT, food ? (INTAKE_X0 + INTAKE_X1) / 2 : HOLE_X, food ? INTAKE_Z : HOLE_Z, 0, ONE, false);
		} else if (stocked(FOOD) < 10) map_icon(ICON_ALERT, CONTAINER_FOOD_X, CONTAINER_Z, 0, ONE, false);
		else if (stocked(WATER) < 8) map_icon(ICON_ALERT, CONTAINER_WATER_X, CONTAINER_Z, 0, ONE, false);
	}
	for (int i = 0; i < CRATES; i++)
		if (shift.crates[i].state) map_icon(shift.crates[i].kind == FOOD ? ICON_FOOD : ICON_WATER, shift.crates[i].x, shift.crates[i].z, 0, ONE, false);
	for (int i = 0; i < PEOPLE && online; i++) {
		const Person *p = &people[i];
		if (p->used && !(p->flags & (PERSON_SEWER | PERSON_EATEN))) map_icon(p->flags & PERSON_SLIME ? ICON_SLIMED : ICON_WORKER, p->x, p->z, 0, p->friendly ? FX(1.5) : ONE, p->flags & PERSON_UP);
	}
	for (int i = 0; i < RAIDERS; i++)
		if (shift.raiders[i].state) map_icon(ICON_MALTIGI, shift.raiders[i].x, shift.raiders[i].z, 0, ONE, false);
	icons_end();

	if (hit(&act) && player.action && !player.killed && !player.grabbed && !player.climb) player_act();
}

static void bar(int part, int y, int value, int most, int colour, const char *text) {
	int w = clampi(value * 146 / most, 0, 146);
	if (!changed(part, w | colour << 8 | value << 16)) return;
	low_clear(12, y, 146, 14);
	low_fill(12, y + 2, w, 10, colour);
	low_text(16, y + 3, text, UI_WHITE, UI_INK);
}

static int traffic(int value) { return value > 55 ? UI_GREEN_D : value > 30 ? UI_AMBER_D : UI_RED_D; }

static void gauges_step(bool fresh) {
	char text[32];
	if (fresh) {
		memset(seen, -1, sizeof(seen));
		icons_begin();
		icons_end();
	}
	low_light(shift.dark ? 9 : 32, shift.dark ? 9 : 32, shift.dark ? 13 : 32);
	int happy = shift.happy >> 12, hunger = shift.hunger >> 12, heat = shift.heat >> 12;
	if (shift.dark) {
		if (changed(0, 1000)) {
			low_clear(0, 0, 256, 192);
			low_text_centre(85, 21, "NO POWER", UI_CORAL, -1);
		}
	} else {
		if (seen[0] == 1000) low_clear(0, 0, 256, 192), memset(seen, -1, sizeof(seen));
		seen[0] = 0;
		sniprintf(text, sizeof(text), "%d%%  %s", happy, happy > 75 ? "delighted" : happy > 50 ? "content" : happy > 30 ? "grumpy" : happy ? "FURIOUS" : "ZERO! FEED HIM!");
		bar(1, 18, happy, 100, traffic(happy), text);
		sniprintf(text, sizeof(text), "%d%%  %s", hunger, hunger > 85 ? "STARVING" : hunger > 60 ? "hungry" : hunger > 25 ? "peckish" : "full");
		bar(2, 48, hunger, 100, traffic(100 - hunger), text);
		sniprintf(text, sizeof(text), "%d C  %s", heat, heat > 36 ? "BOILING" : heat > 28 ? "too hot" : heat < 8 ? "too cold" : "just right");
		bar(3, 78, heat, 50, heat > 28 ? UI_RED_D : heat < 8 ? UI_BLUE_D : UI_GREEN_D, text);

		int odds = shift.event ? 100 : shift.chance;
		if (changed(4, odds | shift.event << 8)) {
			static const char *names[] = {"", "ATTACK!", "NO POWER", "FANS DOWN", "RAID!"};
			low_clear(176, 18, 70, 44);
			for (int i = 0; i < 14; i++) low_fill(178 + i * 5, 48, 3, 11, i * 100 / 14 >= odds ? UI_DARK : i < 5 ? UI_GREEN : i < 9 ? UI_AMBER : UI_RED);
			sniprintf(text, sizeof(text), "%d%%", odds);
			low_text_centre(211, 24, shift.event ? names[shift.event] : text, odds > 60 ? UI_CORAL : odds > 30 ? UI_AMBER : UI_GREEN, -1);
			low_text_centre(211, 36, shift.event ? "happening now" : odds > 60 ? "very likely" : odds > 30 ? "could happen" : "unlikely", UI_GREY, -1);
		}
		int left = shift.event ? -1 : (shift.check + 59) / 60;
		if (changed(5, left + 1)) {
			low_clear(176, 78, 70, 14);
			sniprintf(text, sizeof(text), "%d s", left);
			low_text_centre(211, 81, left < 0 ? "---" : text, left >= 0 && left < 6 ? UI_CORAL : UI_CREAM, -1);
		}
		for (int k = 0; k < 2; k++) {
			int n = stocked(k);
			if (!changed(6 + k, n)) continue;
			low_clear(k ? 92 : 10, 108, 68, 12);
			low_fill(k ? 94 : 12, 110, mini(n, shift.hopper) * 64 / shift.hopper, 8, k ? UI_BLUE : UI_AMBER);
			if (!n) low_text(k ? 96 : 14, 110, "EMPTY", UI_CORAL, -1);
		}
		int here = online ? people_count : 1;
		if (changed(8, here)) {
			low_clear(176, 108, 70, 12);
			if (online) sniprintf(text, sizeof(text), "%d of %d", here, PEOPLE);
			else sniprintf(text, sizeof(text), "just you");
			low_text_centre(211, 110, text, UI_GREEN, -1);
		}
	}
	if (changed(9, shift.dark)) button(&breaker, shift.dark ? "Breaker: basement" : "Breaker OK", UI_DARK, shift.dark ? UI_CORAL : UI_GREY);
	if (pressed) pressed--;
	if (changed(10, pressed > 0)) button(&order_button, pressed ? "Sent" : "ORDER CRATES", pressed ? UI_DARK : UI_CORAL, pressed ? UI_GREY : UI_INK);
	if (online) {
		int state = !live_voice || progress.deaf || !EARS ? 1 : on_air ? 3 : 2;
		if (changed(11, state)) button(&talk_button, state == 1 ? EARS ? "Voices are off" : "The more he is satisfied, the safer you are." : on_air ? "ON AIR - everyone can hear you" : "Hold to talk to everyone", state == 1 ? UI_DARK : on_air ? UI_RED : UI_CREAM, state == 1 ? UI_GREY : on_air ? UI_WHITE : UI_INK);
		if (hit(&talk_button) && !shift.dark && state != 1) on_air = true;
		if (!pen.held || shift.dark) on_air = false;
	} else if (EARS) {
		int state = talking ? 2 + talk_level() : 1;
		if (changed(11, state)) {
			button(&talk_button, talking ? "ON AIR - let go to announce it" : "Hold to talk on the PA", talking ? UI_RED : UI_CREAM, talking ? UI_WHITE : UI_INK);
			for (int i = 0; i < 16 && talking; i++) low_fill(18 + i * 14, 180, 10, 2, i < talk_level() ? UI_WHITE : UI_RED_D);
		}
	} else if (changed(11, 1)) low_text_centre(128, 168, "The more he is satisfied, the safer you are.", UI_CREAM, UI_INK);

	if (hit(&order_button) && !pressed && !shift.dark) {
		pressed = 20 * SECOND;
		player_do(ACT_ORDER, 0);
	}
	if (EARS && !online && !shift.dark) {
		if (hit(&talk_button) && !talking && talk_start()) talking = 1;
		else if (talking && (!pen.held || ++talking > TALK_LONGEST)) {
			talking = 0;
			talk_stop();
		}
	}
}

// Online everything goes on behind this.
static void ask_step(bool fresh) {
	static const Box stay = {28, 33, 200, 20}, leave = {28, 56, 200, 20}, tune = {28, 82, 200, 20}, voices = {28, 105, 200, 20}, mute = {28, 128, 200, 20};
	if (fresh) {
		memset(seen, -1, sizeof(seen));
		icons_begin();
		icons_end();
		low_text_centre(128, 20, "Everything goes on without you!", UI_INK, -1);
		button(&stay, "Stay", UI_AMBER, UI_INK);
		button(&leave, "Leave the facility", UI_CREAM, UI_INK);
		button(&tune, "Settings", UI_CREAM, UI_INK);
		button(&mute, "Mute or report someone", UI_CREAM, UI_INK);
		low_text_centre(128, 155, !live_voice ? "Voice chat is switched off today." : EARS ? "Hold X to talk to people near you." : "You hear people near you.", UI_INK, -1);
		low_text_centre(128, 168, EARS ? "Y shouts." : DEVICE_SHOUT, UI_INK, -1);
	}
	if (changed(0, progress.deaf)) button(&voices, progress.deaf ? "Voices: off" : "Voices: on", progress.deaf ? UI_DARK : UI_CREAM, progress.deaf ? UI_GREY : UI_INK);
	if (hit(&stay)) asking = false, sfx(SFX_CLICK, 200, 128);
	else if (hit(&leave)) left = true, sfx(SFX_CLICK, 200, 128);
	else if (hit(&tune)) tuning = true, asking = false, sfx(SFX_CLICK, 200, 128);
	else if (hit(&voices)) progress.deaf = !progress.deaf, save_write(), sfx(SFX_CLICK, 200, 128);
	else if (hit(&mute)) reporting = true, asking = false, sfx(SFX_CLICK, 200, 128);
}

void panel_step(void) {
	Show want = tuning ? SHOW_SETTINGS : reporting ? SHOW_REPORT : asking ? SHOW_ASK : sewer_inside() ? SHOW_EATEN : player.sewer ? SHOW_SEWER : player.grabbed > 44 ? SHOW_EATEN : player.room == ROOM_CONTROL ? SHOW_PANEL : player.room == ROOM_SHOP && !shift.event ? SHOW_SHOP : SHOW_MAP;
#ifdef __PSP__
	// The map only comes up when somebody asks for it. Until then nobody has to wait for it to be drawn.
	static bool stale;
	if (!hw_low_seen() && want != SHOW_ASK && want != SHOW_SETTINGS && want != SHOW_REPORT) {
		showing = want, stale = true, on_air = false;
		if (pressed) pressed--;
		return;
	}
	if (stale) showing = SHOW_NOTHING, stale = false;
#endif
	bool fresh = want != showing;
	if (fresh) {
		static const u8 pictures[] = {PIC_BOARD, PIC_PLAN, PIC_PANEL, PIC_SEWER, PIC_EATEN, PIC_BOARD, PIC_BOARD, PIC_BOARD, PIC_BOARD};
		on_air = false;
		if (talking) talking = 0, talk_stop();
		showing = want;
		low_picture(pictures[want]);
	}
	if (want == SHOW_MAP) map_step(fresh);
	else if (want == SHOW_PANEL) gauges_step(fresh);
	else if (want == SHOW_ASK) ask_step(fresh);
	else if (want == SHOW_SETTINGS) {
		if (settings_step(fresh, false)) tuning = false;
	} else if (want == SHOW_REPORT) {
		if (report_step(fresh)) reporting = false;
	}
	else if (want == SHOW_SHOP) shop_step(fresh);
	else if (want == SHOW_SEWER) sewer_map(fresh);
	else if (fresh) {
		icons_begin();
		icons_end();
	}
}

bool panel_aside(void) { return !on_pause && showing != SHOW_ASK && showing != SHOW_SETTINGS && showing != SHOW_REPORT; }

const char *panel_hint(bool *urgent) {
	*urgent = shift.event || shift.loose || !shift.happy;
	if (showing == SHOW_SHOP) return BUTTON_MAP ": see what there is to buy";
	if (showing == SHOW_PANEL && !shift.event) return BUTTON_MAP ": the control panel";
	if (showing != SHOW_MAP && showing != SHOW_PANEL) return NULL;
	const char *words = advice();
	return words != nothing && words != nothing_yet ? words : shift.time < 12 * SECOND ? BUTTON_MAP ": the map" : NULL;
}
