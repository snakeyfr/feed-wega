// Test builds only: plays the game through the buttons, as a person would.
#ifdef AUTOPLAY
#include "game.h"
#include "online.h"
#include "view.h"
#include "wega.h"

int sewer_heading(int *facing);
int bot_goal;				// for watching from outside
int bot_log[14];

static int stuck;
static bool arrived;

static u32 steer_keys(int facing, int to, bool walk) {
	int off = turn_to(facing, to);
	u32 keys = 0;
	if (off > 260) keys |= KEY_RIGHT;
	if (off < -260) keys |= KEY_LEFT;
	if (walk && absi(off) < DEG(24)) keys |= KEY_UP;
	return keys;
}

static u32 go(fx x, fx z, fx near, bool *there) {
	static fx to_x, to_z;
	static int hold;
	fx radius = FX(0.45);
	if (!hold-- || length2(to_x - player.x, to_z - player.z) < FX(0.3)) steer(player.x, player.z, x, z, radius, &to_x, &to_z), hold = 12;
	*there = length2(x - player.x, z - player.z) < near;
	if (*there) return steer_keys(player.yaw, heading_to(x - player.x, z - player.z), false);
	u32 keys = steer_keys(player.yaw, heading_to(to_x - player.x, to_z - player.z), true);
	stuck = (keys & KEY_UP) && player.speed < 40 ? stuck + 1 : maxi(0, stuck - 2);
	if (stuck > 25) {			// wriggle free
		keys = (frame & 64 ? KEY_R : KEY_L) | KEY_DOWN;
		if (stuck > 60) stuck = 0;
	}
	return keys;
}

static int find_crate(int kind) {
	int best = -1;
	fx least = 0x7FFFFFFF;
	for (int i = 0; i < CRATES; i++) {
		const Crate *c = &shift.crates[i];
		if (c->state != CRATE_REST || c->kind != kind) continue;
		fx far = length2(c->x - player.x, c->z - player.z);
		if (far < least) least = far, best = i;
	}
	return best;
}

#ifdef TOUR
// Walks past everything there is to see, for checking stairs, doors, the lift and the machines.
static u32 tour_keys(void) {
	static const s16 stops[][3] = {				// where to, in decimetres, and whether to press A there
		{-64, -52}, {2, -56}, {2, -82}, {17, -86}, {17, -146}, {42, -146}, {52, -126}, {60, -84}, {99, -84}, {99, -115}, {125, -115}, {137, -122}, {137, -145},
		{137, -122}, {125, -115}, {99, -115}, {99, -60, 1}, {99, -58}, {99, -36}, {70, -42}, {3, -45}, {3, 50}, {3, 78}, {3, 137}, {3, 155}, {38, 157}, {38, 128}, {80, 115},
		{38, 128}, {38, 157}, {3, 157}, {3, 50}, {(SLOT_X * 10) >> 12, ((SLOT_Z * 10) >> 12) - 13, 2}, {40, 54}, {40, 90}, {55, 114}, {55, 130}, {55, 110}, {40, 90}, {40, 54},
		{2, -56}, {2, -82}, {-9, -87}, {-9, -148}, {-9, -172}, {8, -208}, {36, -208}, {78, -208, 3}, {36, -208}, {8, -208}, {-9, -172}, {-9, -148}, {-9, -87}, {2, -82}, {2, -56},
		{-56, -30}, {-89, 52}, {-116, 54}, {-148, 54}, {-152, 34}, {-154, 16}, {-146, -10}, {-146, -24}, {-146, -10}, {-154, 16}, {-201, 17, 2}, {-220, 16}, {-220, -18}, {-220, 16}, {-154, 16}, {-152, 34}, {-148, 54}, {-116, 54}, {-89, 52},
	};
	static int at, waited;
	const int count = sizeof(stops) / sizeof(*stops);
	const int now[14] = {at, player.x * 100 >> 12, player.z * 100 >> 12, player.rise * 100 >> 12, player.room, player.up, player.action, player.riding, shift.slot, player.frozen, shift.dark, stuck, player.sewer, player.speed};
	memcpy(bot_log, now, sizeof(now));
	shift.hunger = FX(20), shift.happy = FX(80), shift.check = 9999;
	progress.xp = maxi(progress.xp, 200);		// into administration too
	if (at == 40 && !shift.dark) shift.event = EVENT_POWER, shift.dark = true;
	if (at >= count || player.riding) return 0;
	fx dx = FX(stops[at][0]) / 10 - player.x, dz = FX(stops[at][1]) / 10 - player.z;
	if (length2(dx, dz) < FX(0.35)) {
		static const int looks[4] = {0, -1, TURN / 2, TURN / 4};
		int look = looks[stops[at][2]];
		if (look >= 0 && stops[at][2] && absi(turn_to(player.yaw, look)) > 400) return steer_keys(player.yaw, look, false);
		if (++waited < (stops[at][2] ? 150 : 2)) return stops[at][2] && waited == 20 ? KEY_A : 0;
		waited = 0, at++;
		return 0;
	}
	stuck = player.speed < 40 ? stuck + 1 : 0;
	return steer_keys(player.yaw, heading_to(dx, dz), true);
}
#endif

u32 bot_keys(void) {
#ifdef TOUR
	return tour_keys();
#endif
	bool there = false, press = frame % 12 == 0;
	int food = stocked(FOOD), water = stocked(WATER), facing;
	const int now[14] = {shift.time / 60, shift.hunger >> 12, shift.happy >> 12, shift.heat >> 12, shift.chance, shift.event, shift.fed, player.killed, shift.deaths,
		food, water, player.count, bot_goal, player.room};
	memcpy(bot_log, now, sizeof(now));
	if (player.grabbed || player.climb || player.killed || player.duct) return 0;
	if (player.sewer) {
		int to = sewer_heading(&facing);
		return steer_keys(facing, to, true);
	}
	if (player.room == ROOM_WORKS) return player.action == ACT_CLIMB ? press ? KEY_A : 0 : steer_keys(player.yaw, DEG(180), true);
	if (player.action == ACT_SMASH && press) return KEY_A;
	u32 keys = 0;
	int to_wega = heading_to(wega.x - player.x, wega.z - player.z);
#if CLUMSY
	if (shift.time % (70 * SECOND) > 48 * SECOND && player.crate < 0 && shift.brain == BRAIN_HOME) {	// goes up to say hello
		bot_goal = 9;
		return go(FX(10), 0, FX(0.3), &there);
	}
#endif
	if (shift.event == EVENT_RAID && !CLUMSY) {		// stand and throw, or keep running
		static const u8 round[] = {NODE_HALL_C, NODE_HALL_W, NODE_FREEZER, NODE_BAY, NODE_HALL_W, NODE_SHOP, NODE_HALL_C, NODE_KITCHEN};
		static int at;
		bot_goal = 8;
		if (player.crate >= 0) return press ? KEY_A : 0;
		if (player.action == ACT_THROW) return press ? KEY_A : 0;
		int node = round[at % 8];
		keys = go(nodes[node][0], nodes[node][1], FX(1.2), &there);
		if (there) at++;
		return keys;
	}
	if (wega_loose() && !CLUMSY) {
		bot_goal = 1;
		if (player.crate >= 0) return press ? KEY_A : 0;
		if (player.count && length2(wega.x - player.x, wega.z - player.z) < FX(8) && line_of_sight(player.x, player.z, wega.x, wega.z) && shift.brain == BRAIN_HUNT) {
			keys = steer_keys(player.yaw, to_wega, false) | KEY_DOWN;
			return absi(turn_to(player.yaw, to_wega)) < DEG(25) && press ? keys | KEY_A : keys;
		}
		int node = player.x < FX(-3) ? NODE_BAY : NODE_KITCHEN;
		return go(nodes[node][0], nodes[node][1], FX(0.8), &there);
	}
	if (player.crate < 0) arrived = false;
	if (player.crate >= 0) {			// over the low wall, or down the hole
		bool meals = shift.crates[player.crate].kind == FOOD;
		int node = meals ? NODE_FEEDER : NODE_DRAIN;
		bot_goal = 2;
		keys = go(nodes[node][0], nodes[node][1], FX(0.4), &there);
		if (there) arrived = true;
		return arrived ? steer_keys(player.yaw, meals ? 0 : heading_to(HOLE_X - player.x, HOLE_Z - player.z), true) : keys;
	}
	if (shift.dark) {
		bot_goal = 3;
		keys = go(BREAKER_X - FX(1.4), BREAKER_Z, FX(0.6), &there);
		if (there) keys = steer_keys(player.yaw, DEG(90), false);
		return player.action == ACT_BREAKER && press ? KEY_A : keys;
	}
	int kind = food < 30 ? FOOD : water < 24 ? WATER : -1;
	int best = -1;
	for (int i = 0; i < ITEMS; i++) {
		const Item *t = &shift.items[i];
		if (t->state == ITEM_BELT && (best < 0 || t->z > shift.items[best].z)) best = i;
	}
	bool full = player.count >= hands() || (player.count && best < 0);
#if ICY == 3					// tries the door of administration, first as a beginner
	if (frame == 500) progress.xp = 200;
	keys = go(FX(0.3), FX(5.6), FX(0.3), &there);
	static bool reached;
	reached |= there;
	return frame > 620 ? 0 : reached ? steer_keys(player.yaw, DEG(180), absi(turn_to(player.yaw, DEG(180))) < DEG(10)) : keys;
#endif
#if ICY == 6					// goes and looks at every leaderboard
	static const struct { s16 x, z, up, yaw; } spots[] = {{-93, -52, 0, 270}, {-80, -52, 0, 270}, {84, -94, 1, 90}, {116, 112, 1, 180}, {70, 194, 1, 90}, {-66, -194, 0, 270}};
	static int looked;
	if (!online && !scores[0][0].fed) {
		static const char *const some[] = {"PizzaKing", "Glorp", "NoodleArm", "SirLicks", "Wumbo_7"};
		for (int i = 0; i < 5; i++) strcpy(scores[0][i].name, some[i]), scores[0][i].fed = 1204 >> i;
		shift.fed = 7;
	}
	int spot = looked++ / 150 % 6;
	if (looked < 60) return 0;
	player.x = spots[spot].x * ONE / 10, player.z = spots[spot].z * ONE / 10, player.up = spots[spot].up, player.yaw = DEG(spots[spot].yaw);
	return 0;
#endif
#if ICY >= 7
	return 0;
#endif
#if ICY == 5
	return 0;
#endif
#if ICY == 4					// pulls the lever, over and over
	keys = go(SLOT_X, SLOT_Z - FX(1.45), FX(0.3), &there);
	if (shift.slot > 6 || shift.loose) return player.z > SLOT_Z - FX(3.4) ? steer_keys(player.yaw, DEG(180), false) | KEY_DOWN : steer_keys(player.yaw, DEG(180), false);	// and steps back to look
	return !there ? keys : player.action == ACT_SLOT ? press ? KEY_A : 0 : steer_keys(player.yaw, DEG(180), false);
#endif
#if ICY == 2					// stands and watches it come out
	if (frame % 90 == 0) machine_on();
	keys = go(FX(-14.3), FX(5.5), FX(0.4), &there);
	return there ? steer_keys(player.yaw, DEG(270), false) : keys;
#endif
#ifdef ICY
	const bool hot = !player.count;			// only here for the ice
#else
	const bool hot = shift.heat > FX(23) && player.count < 2;
#endif
	if (hot && water >= ICE_WATER) {
		bot_goal = 7;
		for (int i = 0; i < ITEMS; i++) {
			const Item *t = &shift.items[i];
			if (t->kind != ICE || t->state != ITEM_LANDED || room_at(t->x, t->z) != ROOM_FREEZER) continue;
			keys = go(t->x + FX(1.2), t->z, FX(0.4), &there);
			return !there ? keys : player.action == ACT_PICK ? press ? KEY_A : 0 : steer_keys(player.yaw, heading_to(t->x - player.x, t->z - player.z), false);
		}
		if (shift.machine) return 0;
		keys = go(FX(-20.1), FX(1.75), FX(0.4), &there);
		return !there ? keys : player.action == ACT_MACHINE ? press ? KEY_A : 0 : steer_keys(player.yaw, DEG(180), false);
	}
	if (!player.count && kind >= 0 && find_crate(kind) >= 0) {
		const Crate *c = &shift.crates[find_crate(kind)];
		bot_goal = 4;
		if (length2(c->x - player.x, c->z - player.z) < FX(1.9)) {
			keys = steer_keys(player.yaw, heading_to(c->x - player.x, c->z - player.z), false);
			return player.action == ACT_GRAB && press ? KEY_A : keys;
		}
		return go(c->x, c->z - FX(1.4), FX(0.3), &there);
	}
	if (full) {
		bot_goal = 5;
		int next = player.stack[player.count - 1];
		keys = go(FX(8.2), FX(0.2), FX(0.6), &there);
		if (!there) return keys;
		keys = steer_keys(player.yaw, heading_to(TIP_X - player.x, TIP_Z - player.z), false);
		bool wants = next == ICE ? shift.heat > FX(17) : shift.hunger > FX(18);
		return !keys && wants && player.action == ACT_FEED && frame % 50 == 0 ? KEY_A : keys;
	}
	bot_goal = 6;
	if (best < 0) return go(nodes[NODE_BELT][0], nodes[NODE_BELT][1], FX(0.6), &there);
	keys = go(BELT_X + FX(1.7), clampi(shift.items[best].z, FX(-2.6), FX(3.2)), FX(0.5), &there);
	if (player.action == ACT_TAKE && there) return press ? KEY_A : 0;
	return there ? steer_keys(player.yaw, DEG(270), false) : keys;
}

#ifdef MENUTEST
// Taps its way through the pause menu: every way into the settings, which must change nothing by itself.
void menu_test(void) {
	extern bool on_shift;
	static const struct { short at, x, y; } taps[] = {
		{200, 128, 94}, {290, 128, 173},		// Settings, near its top; Done
		{340, 128, 110}, {430, 128, 173},		// near its bottom
		{480, 128, 102}, {570, 198, 0},			// its middle; then the switch for left-handers, on purpose
		{660, 198, 0}, {750, 128, 173}, {800, 128, 72},	// and back; Done; Go on
	};
	static int t;
	t += on_shift;
	pen.held = pen.down = pen.up = false;
	pen.keys = 0, pen.pressed = on_shift ? (t == 150 ? KEY_START : 0) : frame % 90 == 0 ? KEY_A : 0;
	for (unsigned i = 0; i < sizeof(taps) / sizeof(taps[0]); i++) {
		if (t < taps[i].at || t > taps[i].at + 5) continue;
#ifdef PORT
		const int hand = 92;
#else
		const int hand = 103;
#endif
		pen.x = taps[i].x, pen.y = taps[i].y ? taps[i].y : hand;
		pen.down = t == taps[i].at, pen.held = t < taps[i].at + 5, pen.up = !pen.held;
	}
}
#endif
#endif
