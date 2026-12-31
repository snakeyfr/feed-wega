// A shift: Wega's needs, the processor, deliveries, and everything that goes wrong.
#include "online.h"
#include "scene.h"
#include "screens.h"
#include "view.h"
#include "wega.h"

#define PER_SECOND(n) FX((n) / 60.0f)
#define SLOWLY 4				// needs grow on one frame in so many
#define CHECK_TIME (80 * SECOND)
#define ATTACK_TIME (29 * SECOND)		// how long he stays out, unless he is fed
#define RAID_TIME (90 * SECOND)
#define RAID_GAP (12 * 60 * SECOND)		// from one to the next, at the very least
#define SLOTS 8
#define WARNING_TIME (12 * SECOND)		// to get out of the hall
#define CAUGHT_TIME 78
#define BELT_SPEED FX(0.24 / 60)
#define BELT_END (BELT_Z1 - FX(0.75))
#define BELT_GAP FX(0.72)

#ifndef FIRST_EVENT
#define FIRST_EVENT 0			// test builds can ask for one
#endif

Shift shift;
static u32 told[PA_COUNT];		// when each warning was last given

bool wega_loose(void) { return (shift.brain >= BRAIN_WARNING && shift.brain <= BRAIN_HUNT) || (shift.brain == BRAIN_GRAB && shift.event == EVENT_ATTACK); }

int stocked(int source) {
	int n = shift.stock[source];
	for (int i = 0; i < ITEMS; i++) n += shift.items[i].state == ITEM_BELT && source_of(shift.items[i].kind) == source;
	return n;
}

static void warn(int call, int seconds) {
	if (told[call] && frame - told[call] < (u32)seconds * SECOND) return;
	told[call] = frame;
	pa_call(call);
}

// --------------------------------------------------------------- crates
static bool slot_free(int slot) {
	for (int i = 0; i < CRATES; i++) {
		const Crate *c = &shift.crates[i];
		if (c->state != CRATE_NONE && c->state < CRATE_RAMP && length2(c->x - slots[slot][0], c->z - slots[slot][1]) < FX(1.4)) return false;
		if (c->state == CRATE_COMING && c->to_x == slots[slot][0] && c->to_z == slots[slot][1]) return false;
	}
	return length2(player.x - slots[slot][0], player.z - slots[slot][1]) > FX(1.3);
}

static bool add_crate(int kind, bool delivered) {
	int which = -1, slot = -1;
	for (int i = 0; i < SLOTS; i++) if (shift.crates[i].state == CRATE_NONE) which = i;
	for (int i = 0; i < SLOTS && slot < 0; i++) {
		int s = kind == FOOD ? i : (i + 4) % SLOTS;		// food by the cream container, water by the blue one
		if (slot_free(s)) slot = s;
	}
	if (which < 0 || slot < 0) return false;
	Crate *c = &shift.crates[which];
	*c = (Crate){.state = delivered ? CRATE_COMING : CRATE_REST, .kind = kind, .heading = rnd_in(-900, 900), .to_x = slots[slot][0], .to_z = slots[slot][1]};
	c->x = delivered ? kind == FOOD ? CONTAINER_FOOD_X : CONTAINER_WATER_X : c->to_x;
	c->z = delivered ? CONTAINER_Z + which * FX(0.12) : c->to_z;
	return true;
}

static int crates_of(int kind) {
	int n = 0;
	for (int i = 0; i < CRATES; i++) n += shift.crates[i].state && shift.crates[i].kind == kind;
	return n;
}

static bool just_right;				// what you were paid for was the very thing he wanted

void earn(int coins, int xp) {
	just_right = (just_right && shift.cash_time) || (xp == FEED_XP && coins >= WANT_COINS);
	int level = level_of(progress.xp, NULL, NULL);
	progress.xp += xp;
	if (level_of(progress.xp, NULL, NULL) > level) {	// a new level, and something for it
		coins += 10 * (level + 1);
		shift.level_time = 200;
		sfx(SFX_BLIPS, 255, 128);
	}
	progress.coins = mini(60000, progress.coins + coins);
	shift.cash = shift.cash_time ? shift.cash + coins : coins;
	shift.gained = shift.cash_time ? shift.gained + xp : xp;
	shift.cash_time = 70;
	sfx(SFX_COINS, 190, 128);
}

void order_crates(void) {
	if (!shift.truck || shift.truck > 4 * SECOND) shift.truck = 4 * SECOND;
	sfx(SFX_CLICK, 200, 128);
}

CrateState crate_place(fx x, fx z) {
	if (z > RAMP_Z0 - FX(0.75) && z < RAMP_Z1 && absi(x - RAMP_X) < FX(1.35)) return CRATE_RAMP;
	if (z > INTAKE_Z0 && z < INTAKE_Z1 + FX(0.40) && x > INTAKE_X0 && x < INTAKE_X1) return CRATE_INTAKE;
	return length2(x - HOLE_X, z - HOLE_Z) < FX(0.95) ? CRATE_HOLE : CRATE_NONE;
}

bool crate_wanted(const Crate *c) {
	CrateState place = crate_place(c->x, c->z);
	return (place == CRATE_INTAKE && c->kind == FOOD) || (place == CRATE_HOLE && c->kind == WATER);
}

void crushed(void) {
	sfx_from(SFX_CRASH, 170, RAMP_X, RAMP_Z1 + FX(0.6));
	puff(RAMP_X, FX(1.4), RAMP_Z1 + FX(0.4), ICON_CRUMB, 7);
}

// Into the crusher, over the low wall to the kitchens, or down the hole.
bool crate_ride(Crate *c) {
	int t = ++c->time;
	if (c->state == CRATE_RAMP) {
		c->z += clampi(RAMP_Z0 + FX(0.2) + t * 60 - c->z, -160, 160);
		c->x += (RAMP_X - c->x) / 10;
		c->heading += turn_to(c->heading, TURN / 2) / 10;
		c->y = clampi((c->z - RAMP_Z0 + FX(0.4)) * 3 / 2, 0, FX(0.63));
		if (c->z > RAMP_Z1 && frame % 5 == 0) puff(RAMP_X, FX(1.5), RAMP_Z1 + FX(0.8), c->kind == FOOD ? ICON_CRUMB : ICON_DROP, 2);
		if (c->z < RAMP_Z1 + FX(1.0)) return false;
		crushed();
	} else if (c->state == CRATE_INTAKE) {
		if (t < 40) {					// up and over
			c->y = ease(0, FX(0.98), mini(ONE, t * ONE / 20)) - ease(0, FX(0.98) - BELT_HIGH, maxi(0, t - 28) * ONE / 12);
			c->z += (INTAKE_Z - c->z) / (40 - t);
			c->heading += turn_to(c->heading, 0) / 8;
		} else {
			if (t == 40) sfx_from(SFX_THUD, 220, c->x, c->z);
			c->y = BELT_HIGH;
			c->x += FX(0.7 / 60);
		}
		if (c->x < INTAKE_X1 + FX(0.6)) return false;
	} else {
		if (t <= 26) {					// over the edge, and gone
			c->x += (HOLE_X - c->x) / (27 - t), c->z += (HOLE_Z - c->z) / (27 - t);
			c->y = fmul(wave(t * TURN / 4 / 26), FX(0.55));
		} else c->y -= (t - 26) * 24;
		if (t == 44) sfx_from(SFX_SPLASH, 255, HOLE_X, HOLE_Z), puff(HOLE_X, FX(0.4), HOLE_Z, ICON_DROP, 10);
		if (t < 52) return false;
	}
	c->state = CRATE_NONE;
	return true;
}

void machine_on(void) {
	shift.machine = 45;
	sfx_from(SFX_ICE, 255, MACHINE_X, MACHINE_Z);
	puff(MACHINE_X, FX(0.7), MACHINE_Z - FX(0.3), ICON_DROP, 7);
}

void ice_out(Item *t, fx x, fx z) {		// from inside the wall, through the opening under the sign
	*t = (Item){.state = ITEM_FLYING, .kind = ICE, .aimed = true, .at = -2, .x = CHUTE_X - FX(0.35), .y = FX(1.0), .z = CHUTE_Z, .vx = x, .vz = z, .flight = 30};
	sfx_from(SFX_ICE, 255, CHUTE_X, CHUTE_Z);
	puff(CHUTE_X + FX(0.15), FX(1.0), CHUTE_Z, ICON_DROP, 7);
}

static void crates_step(void) {
	for (int i = 0; i < CRATES; i++) {
		Crate *c = &shift.crates[i];
		if (c->state == CRATE_COMING) {
			fx dx = c->z > CONTAINER_FRONT - FX(0.4) ? 0 : c->to_x - c->x, dz = c->to_z - c->z, far = length2(dx, dz), step = FX(0.06);
			if (far <= step) {
				c->state = CRATE_REST;
				c->x = c->to_x, c->z = c->to_z;
				sfx_from(SFX_THUD, 200, c->x, c->z);
			} else {
				c->x += fmul(divf32(dx, far), step);
				c->z += fmul(divf32(dz, far), step);
			}
		} else if (c->state >= CRATE_RAMP) {
			bool rubbish = c->state == CRATE_RAMP;
			if (crate_ride(c) && !rubbish) shift.stock[c->kind] = mini(shift.hopper, shift.stock[c->kind] + portions(c->kind));
		}
	}
	// More comes when the bay runs down.
	if (!shift.truck && (crates_of(FOOD) < 2 || crates_of(WATER) < 2)) shift.truck = 36 * SECOND;
	if (shift.truck && --shift.truck == 0) {
		bool any = false;
		for (int i = 0; i < 2 && crates_of(FOOD) < 4; i++) any |= add_crate(FOOD, true);
		for (int i = 0; i < 2 && crates_of(WATER) < 3; i++) any |= add_crate(WATER, true);
		if (any) sfx_from_at(SFX_DOOR, 230, CONTAINER_FOOD_X, CONTAINER_Z, 700);
	}
}

// ------------------------------------------------------------- the kitchens
static void kitchens_step(void) {
	if (shift.machine && !--shift.machine) {
		Item *t = spare_item();
		if (t) ice_out(t, CHUTE_X + rnd_in(FX(0.9), FX(1.4)), CHUTE_Z + rnd_in(-FX(0.45), FX(0.45)));
	}
	if (shift.dark) return;
	int on_belt = 0, slot = -1;
	fx last = FX(1000);				// the one that came out last
	for (int i = 0; i < ITEMS; i++) {
		const Item *t = &shift.items[i];
		if (!t->state) slot = i;
		if (t->state == ITEM_BELT) on_belt++, last = mini(last, t->z);
	}
	if (!shift.stock[FOOD] || on_belt >= ON_BELT) shift.making = 0;
	else if (++shift.making >= (has(GEAR_TURBO) ? 5 : 10) * SECOND && slot >= 0 && last > BELT_Z0 + BELT_GAP) {
		shift.making = 0;
		shift.stock[FOOD]--;
		shift.items[slot] = (Item){.state = ITEM_BELT, .kind = rnd_to(4) || shift.want == ICE ? rnd_to(MEALS) : shift.want, .x = BELT_X + rnd_in(-FX(0.15), FX(0.15)), .y = BELT_HIGH, .z = BELT_Z0 - FX(0.2)};
		sfx_from(SFX_STRIPS, 150, BELT_X, BELT_Z0);
	}
	if (shift.event == EVENT_ATTACK || shift.time < 20 * SECOND) return;
	if (stocked(FOOD) < 10) warn(PA_FOOD_LOW, 160);
	if (stocked(WATER) < 8) warn(PA_WATER_LOW, 180);
}

// ---------------------------------------------------------------- Wega eats
static void cheer(fx amount) { shift.happy = clampi(shift.happy + amount, 0, FX(100)); }

void wega_fed(int kind) {
	fx x, y, z;
	wega_mouth(&x, &y, &z);
	puff(x, y, z, kind == ICE ? ICON_DROP : ICON_CRUMB, 7);
	sfx_from(SFX_CRUNCH, 255, x, z);
	wega_bump(FX(0.07));
	if (shift.brain != BRAIN_GRAB) wega.mood = MOOD_CHEW, wega.time = 0;	// then he screams
}

void think_again(void) {
	int was = shift.want;
	shift.want = shift.heat > FX(26) ? ICE : rnd_to(MEALS);
	if (shift.want == was && was != ICE) shift.want = (was + 1) % MEALS;
	shift.want_time = 150 * SECOND;
}

static void wega_eat(int kind) {
	bool guessed = kind == shift.want;
	shift.fed++;
	earn(guessed ? WANT_COINS : FEED_COINS, FEED_XP);
	if (guessed) cheer(FX(6)), think_again();
	shift.lump = 1;
	if (kind != ICE) {
		bool full = shift.hunger < FX(8);
		cheer(full ? FX(-2) : FX(1.5) + shift.hunger / 20);
		shift.hunger = maxi(0, shift.hunger - FX(10));
	} else {
		bool wanted = shift.heat > FX(16);
		cheer(wanted ? FX(2) : FX(-3));
		shift.heat = maxi(FX(-5), shift.heat - FX(5));
	}
	wega_fed(kind);
	if (shift.event == EVENT_ATTACK) shift.calmed++;
}

fx tongue_at(fx along, fx *x, fx *y, fx *z) {
	fx mx, my, mz;
	wega_mouth(&mx, &my, &mz);
	fx tip = ease(mx, TIP_X, shift.tongue);
	*x = ease(tip, mx, along);
	fx past = clampi(divf32(*x - EDGE_X, maxi(mx - EDGE_X, FX(0.1))), 0, ONE), climb = fmul(fmul(past, past), 3 * ONE - 2 * past);
	*y = FX(0.12) + fmul(my - FX(0.12), climb) - fmul(wave(past * 4), FX(0.75));	// sags over the pit
	*z = ease(TIP_Z, mz, along) + fmul(fmul(wave(frame * 170 + along * 6), wave(along * 4)), FX(0.20));
	return along < FX(0.02) ? FX(0.26) : along < FX(0.07) ? FX(0.56) : FX(0.68) - along * 5 / 16;
}

static void items_step(void) {
	for (int i = 0; i < ITEMS; i++) {
		Item *t = &shift.items[i];
		if (t->state == ITEM_NONE) continue;
		t->time++;
		if (t->state == ITEM_BELT) {			// along to the end, or up behind the one in front
			if (shift.dark) continue;
			fx ahead = BELT_END;
			for (int j = 0; j < ITEMS; j++) if (shift.items[j].state == ITEM_BELT && j != i && shift.items[j].z > t->z) ahead = mini(ahead, shift.items[j].z - BELT_GAP);
			t->z = maxi(t->z, mini(ahead, t->z + BELT_SPEED * (4 + shift.belt) / 4));
			continue;
		}
		if (t->state == ITEM_TONGUE) {			// on its way to him
			fx along = t->time * ONE / RIDE_TIME;
			tongue_at(mini(ONE, along), &t->x, &t->y, &t->z);
			if (along < ONE && shift.tongue > FX(0.3)) continue;
			t->state = ITEM_NONE;
			if (online) wega_fed(t->kind), shift.lump = 1;
			else wega_eat(t->kind);
			continue;
		}
		if (t->state != ITEM_FLYING) continue;
		if (t->aimed) {
			fx mx, my, mz;
			int left = t->flight - t->time;
			if (t->at == -3) mx = RAMP_X, mz = RAMP_Z1 + FX(0.5), my = FX(1.6);
			else if (t->at == -2) mx = t->vx, mz = t->vz, my = FX(0.02) + floor_at(mx, mz, false);	// a spot on the floor
			else if (t->at < 0) wega_mouth(&mx, &my, &mz);
			else mx = shift.raiders[t->at].x, mz = shift.raiders[t->at].z, my = FX(1.1) + floor_at(mx, mz, false);
			if (left <= 0) {
				t->state = t->at == -2 ? ITEM_LANDED : ITEM_NONE;
				if (t->at == -3) crushed();
				else if (t->at == -2) t->x = mx, t->y = my, t->z = mz, sfx_from(SFX_LAND, 120, mx, mz);
				else if (online && t->at < 0) wega_fed(t->kind), shift.lump = 1;
				else if (!online && t->at < 0) wega_eat(t->kind);
				else if (!online) raid_hit(t->at, t->kind);
				continue;
			}
			t->x += (mx - t->x) / (left + 1);
			t->z += (mz - t->z) / (left + 1);
			t->y += (my - t->y) / (left + 1) + left * 7 - t->flight * 2;
			continue;
		}
		t->vy -= 11;
		fx r = FX(0.15);
		if (!can_stand(t->x + t->vx, t->z, r, false)) t->vx = -t->vx / 3;
		if (!can_stand(t->x, t->z + t->vz, r, false)) t->vz = -t->vz / 3;
		if (can_stand(t->x + t->vx, t->z + t->vz, r, false)) t->x += t->vx, t->z += t->vz;
		t->y += t->vy;
		fx floor = floor_at(t->x, t->z, false) + FX(0.02);
		if (t->y < floor) {
			t->y = floor;
			t->state = ITEM_LANDED;
			sfx_from(SFX_LAND, 120, t->x, t->z);
		}
	}
}

// ------------------------------------------------------------- his needs
static void needs_step(void) {
	const int day = shift.day;
	bool grow = shift.time % SLOWLY == 0;
	if (grow && shift.brain != BRAIN_GRAB) {
		shift.hunger = mini(FX(100), shift.hunger + PER_SECOND(0.72) + day * PER_SECOND(0.125));
		fx warm = PER_SECOND(0.135) + day * PER_SECOND(0.025);
		if (has(GEAR_FANS)) warm = warm * 2 / 3;
		if (shift.cooling_out) warm *= 3;
		shift.heat = mini(FX(50), shift.heat + warm);
	}
	int hunger = shift.hunger >> 12, heat = shift.heat >> 12;
	if (--shift.want_time < 0 || (heat > 30 && shift.want != ICE)) think_again();
	if (grow) {
		fx mood = 0;
		if (hunger > 90) mood -= PER_SECOND(1.5);
		else if (hunger > 65) mood -= PER_SECOND(0.7);
		else if (hunger > 40) mood -= PER_SECOND(0.25);
		if (heat > 36 || heat < 2) mood -= PER_SECOND(1.2);
		else if (heat > 28 || heat < 8) mood -= PER_SECOND(0.5);
		cheer(mood ? mood : PER_SECOND(0.1));
	}
	if (shift.brain == BRAIN_HOME) {
		if (heat > 32) warn(PA_TOO_HOT, 180);
		if (heat < 6) warn(PA_TOO_COLD, 180);
		if (shift.happy < FX(30)) warn(PA_SATISFACTION_LOW, 140);
	}
	shift.quiet = shift.event ? 0 : shift.quiet + 1;
	shift.chance = clampi(3 + day * 3 + (100 - (shift.happy >> 12)) * 55 / 100 + shift.quiet / (36 * SECOND) + (hunger > 85 ? 15 : 0), 0, 95);
	shift.misery = shift.happy > 0 ? 0 : shift.misery + 1;
	if (shift.misery > 24 * SECOND && !shift.event) shift.check = 0, shift.chance = 100;	// nobody gets fired, but he does get cross
}

// --------------------------------------------------------------- events
void tune_now(void) {
	music(player.sewer ? TUNE_SEWER : shift.event == EVENT_ATTACK ? TUNE_ATTACK : shift.event == EVENT_RAID ? TUNE_RAID : TUNE_FACILITY);
}

void event_heard(Event was, Event now) {		// the sound of things going wrong, or right again
	shift.event = now;
	if (was == EVENT_ATTACK) pa_urgent(PA_ATTACK_OVER);
	else if (was == EVENT_RAID) pa_urgent(PA_MALTIGI_OVER);
	else if (was) sfx(SFX_LIGHT, 255, 128);
	if (now == EVENT_ATTACK) sfx(SFX_HORN, 255, 128), pa_urgent(PA_ATTACK);
	else if (now == EVENT_RAID) pa_urgent(PA_MALTIGI_RAID);
	else if (now) sfx(SFX_DARK, 240, 128);
	if (!sewer_inside()) tune_now();
}

static void start_event(Event e) {
	event_heard(EVENT_NONE, e);
	shift.event_time = 0;
	if (e == EVENT_ATTACK) shift.brain = BRAIN_WARNING, shift.brain_time = shift.calmed = 0;
	else if (e == EVENT_POWER) shift.dark = true, pa_call(PA_POWER_OUT);
	else if (e == EVENT_COOLING) shift.cooling_out = true, pa_call(PA_TOO_HOT);
	else if (e == EVENT_RAID) raid_begin(3);
}

void wega_cheer(fx amount) { cheer(amount); }
void wega_provoke(void) {
	if (!shift.event && shift.brain == BRAIN_HOME) start_event(EVENT_ATTACK);
	else cheer(FX(-8));
}

void breaker_reset(void) {
	if (!shift.dark) return;
	shift.dark = false;
	event_heard(shift.event, EVENT_NONE);
	pa_call(PA_POWER_BACK);
	cheer(FX(3));
}

static void warning(void) {				// a yell, and then a whine that climbs as he gets ready
	wega_mood(MOOD_ROAR);
	if (shift.brain_time % (4 * SECOND) == 100) sfx_from(SFX_GROWL, 255, wega.x, wega.z);
	if (shift.brain_time > 5 * SECOND && shift.brain_time % 40 == 0) debris(FX(9.5), rnd_in(-FX(3), FX(3)), 1);
}

static void events_step(void) {
	shift.event_time++;
	if (shift.event == EVENT_COOLING && shift.event_time > 120 * SECOND) {
		shift.cooling_out = false;
		event_heard(shift.event, EVENT_NONE);
	}
	if (shift.raid_wait) shift.raid_wait--;
	if (shift.event == EVENT_RAID) {			// until the last of them is dead, or they have had enough
		bool alive = false;
		for (int i = 0; i < RAIDERS; i++) alive |= shift.raiders[i].state && shift.raiders[i].state != RAID_DIES && !shift.raiders[i].guest;
		if (!alive || shift.event_time > RAID_TIME) {
			event_heard(shift.event, EVENT_NONE);
			shift.check = CHECK_TIME;
			shift.raid_wait = RAID_GAP;
		}
	}
	if (shift.event != EVENT_NONE || player.grabbed) return;
	if (--shift.check > 0) return;
	shift.check = CHECK_TIME;
	if (rnd_to(100) >= shift.chance) return;
	int attack = shift.misery ? 100 : shift.hunger > FX(80) || shift.happy < FX(25) ? 75 : 45;
	if (!shift.raid_wait && !shift.misery && rnd_to(5) == 0) start_event(EVENT_RAID);		// not often
	else start_event(rnd_to(100) < attack ? EVENT_ATTACK : rnd_to(5) < 3 ? EVENT_POWER : EVENT_COOLING);
}

// ---------------------------------------------------------- Wega's mind
// On the attack he hauls himself out of his pit and down the hall, eating whatever he
// can reach. The rest of him stays behind, so he can't get into the rooms at the sides.
#define SURGE FX(2.7 / 60)			// about how fast he drags himself along
#define STROKE (TURN / 2 / 30)			// half a second to a hand
#define HAUL_Y FX(-1.62)			// his feet, so that his chin is on the floor
#define HALL_WEST FX(-9.4)
#define HALL_SIDE FX(4.4)
#define EAT_REACH FX(2.1)

static bool exposed(void) { return !player_away() && player.room == ROOM_HALL; }	// could he get at you?

static void grab_player(void) {
	player_caught(1);
	shift.brain = BRAIN_GRAB;
	shift.brain_time = 0;
	wega_mood(MOOD_LUNGE);
}

void ride_tongue(void) {
	if (online) online_act(ACT_RIDE, 0);
	else shift.brain = BRAIN_GRAB, shift.brain_time = 0;
	sfx(SFX_WHIP, 255, 128);
	player_caught(-RIDE_YOU);
}

void at_home(void) {
	wega.speed = 0;
	int hunger = shift.hunger >> 12;
	if (wega.mood != MOOD_CHEW && wega.mood != MOOD_SCREAM) {
		Mood m = MOOD_CALM;
		if (wega.heat > 8) m = MOOD_HOT;
		else if (wega.heat < 0) m = MOOD_COLD;
		else if (shift.happy < CRITICAL) m = MOOD_RAGE;
		else if (player.room == ROOM_HALL && player.count && !player.sewer) m = MOOD_EAGER;
		else if (hunger > 60) m = MOOD_HUNGRY;
		else if (hunger < 12) m = MOOD_STUFFED;
		wega_mood(m);
		if (hunger > 75 && frame % 500 == 0) sfx_from_at(rnd_to(2) ? SFX_HOWL : SFX_GROWL, 230, wega.x, wega.z, rnd_in(760, 880));
		if (hunger < 20 && frame % 900 == 0) sfx_from_at(SFX_GROWL, 200, wega.x, wega.z, rnd_in(900, 1100));
	}
	if (player.room == ROOM_HALL && !player.sewer) wega_watch(player.x, EYE, player.z);
	else if ((player.up || player.room == ROOM_KITCHEN) && !player.sewer) wega_watch(player.x, EYE + player.rise, player.z);	// he looks in through the windows
	wega.heading = (wega.heading + clampi(turn_to(wega.heading, DEG(270)) / 12, -160, 160)) & (TURN - 1);
}

// Up over the edge and flat on his chin.
bool burst(void) {
	fx k = mini(ONE, shift.brain_time * ONE / 34);
	if (shift.brain_time == 1) sfx_from_at(SFX_SCREAM_FEED, 255, wega.x, wega.z, 620);
	wega_mood(MOOD_HAUL);
	wega.x = ease(LAIR_X, FX(9.4), k);
	wega.z = LAIR_Z;
	wega.y = ease(PERCH, HAUL_Y, k) + fmul(wave(k * 4), FX(2.2));
	wega.heading = (wega.heading + turn_to(wega.heading, DEG(270)) / 5) & (TURN - 1);
	if (k < ONE) return false;
	wega.y = HAUL_Y;
	wega.room = ROOM_HALL;
	sfx_from(SFX_BOOM, 255, wega.x, wega.z);
	sfx_from(SFX_SMASH, 255, wega.x, wega.z);
	wega_bump(FX(0.08));
	debris(wega.x - FX(2), wega.z, 8);
	puff(wega.x - FX(1.5), FX(0.5), wega.z, ICON_PUFF, 9);
	return true;
}

// Like letting go of a rubber band.
bool snap_back(void) {
	int t = shift.brain_time;
	if (t == 1) sfx_from(SFX_WHIP, 255, wega.x, wega.z);
	fx k = mini(FX(0.30), t * t * 5), far = LAIR_X - wega.x;
	wega_mood(MOOD_COLD);				// he did not expect it either
	wega.x += fmul(far, k);
	wega.z += fmul(LAIR_Z - wega.z, k);
	wega.y = ease(PERCH, HAUL_Y, clampi(divf32(far, FX(9)), 0, ONE)) + (far > FX(1) ? FX(0.5) : 0);
	if (wega.x > EDGE_X) wega.room = ROOM_PEN;
	if (far > FX(0.25)) return false;
	wega.x = LAIR_X, wega.z = LAIR_Z, wega.y = PERCH;
	wega.room = ROOM_PEN;
	sfx_from(SFX_THUD, 255, wega.x, wega.z);
	sfx_from(SFX_BOOM, 200, wega.x, wega.z);
	wega_bump(FX(0.16));
	wega_mood(MOOD_STUFFED);
	puff(wega.x - FX(2), wega.y + FX(3), wega.z, ICON_PUFF, 9);
	return true;
}

void haul(void) {
	int beat = wega.stride / (TURN / 2);
	wega_mood(MOOD_HAUL);
	wega.y += (HAUL_Y + floor_at(wega.x + wave(wega.heading), wega.z, false) - wega.y) / 8;	// up onto the platform, if need be
	wega.stride += STROKE;
	if (wega.stride / (TURN / 2) != beat) {		// down comes a hand
		fx side = beat & 1 ? FX(1.7) : FX(-1.7), s = wave(wega.heading), c = cosine(wega.heading);
		fx x = wega.x + fmul(s, FX(1.8)) + fmul(c, side), z = wega.z - fmul(c, FX(1.8)) + fmul(s, side);
		sfx_from(SFX_SHOVE, 255, x, z);
		puff(x, FX(0.2), z, ICON_PUFF, 3);
		debris(x + s, z - c, 2);
	}
	if (frame % 200 == 0) sfx_from_at(SFX_SCREAM_FEED, 235, wega.x, wega.z, 620);
	if (frame % 330 == 100) sfx_from_at(SFX_HOWL, 255, wega.x, wega.z, 737);
}

static bool in_hall(fx x, fx z) { return room_at(x, z) == ROOM_HALL; }

static void haul_to(fx x, fx z) {
	z = clampi(z, -HALL_SIDE, HALL_SIDE);
	x = clampi(x, HALL_WEST, FX(9.4));
	fx dx = x - wega.x, dz = z - wega.z, far = length2(dx, dz);
	int to = far > FX(0.4) ? heading_to(dx, dz) : wega.heading;
	to = DEG(270) + clampi(turn_to(DEG(270), to), -DEG(75), DEG(75));	// he has no way of looking behind him
	wega.heading = (wega.heading + clampi(turn_to(wega.heading, to), -300, 300)) & (TURN - 1);
	fx speed = fmul(SURGE + shift.day * FX(0.08 / 60), FX(0.4) + absi(wave(wega.stride)));
	if (far > speed) wega.x += fmul(divf32(dx, far), speed), wega.z += fmul(divf32(dz, far), speed);
	haul();
}

static void swallow(int icon, fx hunger, fx x, fx z) {
	sfx_from(SFX_CRUNCH, 255, x, z);
	puff(x, FX(0.8), z, icon, 6);
	shift.hunger = maxi(0, shift.hunger - hunger);
	shift.lump = 1;
}

static void wega_hunt(void) {
	fx s = wave(wega.heading), c = cosine(wega.heading), mx = wega.x + fmul(s, FX(1.0)), mz = wega.z - fmul(c, FX(1.0));
	fx gx = 0, gz = 0, least = FX(1000), far;
	#define WANTED(px, pz, liking) if ((far = length2((px) - mx, (pz) - mz) - (liking)) < least) least = far, gx = (px), gz = (pz)
	if (exposed()) {
		WANTED(player.x, player.z, FX(6));
		wega_watch(player.x, EYE, player.z);
		if (length2(player.x - mx, player.z - mz) < EAT_REACH) {
			grab_player();
			return;
		}
	}
	for (int i = 0; i < RAIDERS; i++) {
		Raider *r = &shift.raiders[i];
		if (!r->state || !in_hall(r->x, r->z)) continue;
		WANTED(r->x, r->z, FX(3));
		if (length2(r->x - mx, r->z - mz) < EAT_REACH) r->state = RAID_NONE, swallow(ICON_CRUMB, FX(10), r->x, r->z);
	}
	for (int i = 0; i < CRATES; i++) {
		Crate *k = &shift.crates[i];
		if ((k->state != CRATE_REST && k->state != CRATE_HELD) || !in_hall(k->x, k->z)) continue;
		WANTED(k->x, k->z, 0);
		if (length2(k->x - mx, k->z - mz) > EAT_REACH) continue;
		if (k->state == CRATE_HELD) player.crate = -1;
		k->state = CRATE_NONE;
		sfx_from(SFX_CRASH, 255, k->x, k->z);
		swallow(k->kind == FOOD ? ICON_CRUMB : ICON_DROP, FX(10), k->x, k->z);
	}
	for (int i = 0; i < ITEMS; i++) {
		Item *t = &shift.items[i];
		if ((t->state != ITEM_BELT && t->state != ITEM_LANDED) || !in_hall(t->x, t->z)) continue;
		WANTED(t->x, t->z, 0);
		if (length2(t->x - mx, t->z - mz) < FX(2.4)) t->state = ITEM_NONE, swallow(t->kind == ICE ? ICON_DROP : ICON_CRUMB, FX(5), t->x, t->z);
	}
	#undef WANTED
	if (least == FX(1000)) {			// nothing left: sweep the hall, and look in at the windows
		static const fx beat[4][2] = {{FX(-8), FX(3.5)}, {FX(4), FX(4)}, {FX(3), FX(-4)}, {FX(-7), FX(-3.5)}};
		int k = shift.brain_time / 200 & 3;
		bool window = player.room == ROOM_KITCHEN || player.room == ROOM_CONTROL;
		gx = window ? player.x : beat[k][0], gz = window ? HALL_SIDE : beat[k][1];
		if (window) wega_watch(player.x, EYE + player.rise, player.z);
	}
	haul_to(gx, gz);
}

static void attack_over(void) {
	shift.brain = BRAIN_SNAP;
	shift.brain_time = 0;
	event_heard(shift.event, EVENT_NONE);
	shift.check = CHECK_TIME;
	if (shift.happy < FX(45)) shift.happy = FX(45);	// that did him good
}

// Online the server says where he is and what he is up to; this makes it look right.
void wega_follow(int heading, bool busy) {
	static bool done;
	if (++shift.brain_time == 1) done = false;
	switch (shift.brain) {
	case BRAIN_WARNING:
		warning();
		break;
	case BRAIN_BURST:
		if (!done) done = burst();
		break;
	case BRAIN_HUNT:
		if (absi(wega.y - HAUL_Y) > FX(1) || wega.room != ROOM_HALL) wega.x = shift.goal_x, wega.z = shift.goal_z, wega.y = HAUL_Y, wega.room = ROOM_HALL;	// came in half way through
		wega.x += (shift.goal_x - wega.x) / 9;
		wega.z += (shift.goal_z - wega.z) / 9;
		if (player.grabbed || wega.mood == MOOD_SCREAM || wega.mood == MOOD_CHEW) break;
		wega.heading = (wega.heading + turn_to(wega.heading, heading) / 8) & (TURN - 1);
		if (!busy) haul();
		break;
	case BRAIN_SNAP:
		if (!done) done = snap_back();
		break;
	default:
		if (wega.room == ROOM_HALL) snap_back();
		else at_home();
	}
}

void wega_snack(bool crate) {			// something that was lying about
	swallow(crate ? ICON_DROP : ICON_CRUMB, 0, wega.x + fmul(wave(wega.heading), FX(1.0)), wega.z - fmul(cosine(wega.heading), FX(1.0)));
	if (crate) sfx_from(SFX_CRASH, 255, wega.x, wega.z);
}

static void wega_step(void) {
	shift.brain_time++;
	switch (shift.brain) {
	case BRAIN_HOME:
		at_home();
		break;

	case BRAIN_WARNING:
		warning();
		if (shift.brain_time > WARNING_TIME) shift.brain = BRAIN_BURST, shift.brain_time = 0;
		break;

	case BRAIN_BURST:
		if (burst()) shift.brain = BRAIN_HUNT, shift.brain_time = 0;
		break;

	case BRAIN_HUNT:
		if (wega.mood == MOOD_CHEW || wega.mood == MOOD_SCREAM) break;	// somebody threw him a snack
		if (shift.event_time > ATTACK_TIME || shift.calmed >= 3) attack_over();
		else wega_hunt();
		break;

	case BRAIN_GRAB:
		if (player.grabbed >= CAUGHT_TIME) {
			shift.deaths++;
			shift.hunger = maxi(0, shift.hunger - FX(25));
			shift.lump = 1;
			player.count = 0;
			sewer_enter();
			wega_mood(MOOD_CALM);
			shift.brain = shift.event == EVENT_ATTACK ? BRAIN_HUNT : BRAIN_HOME;
			shift.brain_time = 0;
		}
		break;

	case BRAIN_SNAP:
		if (snap_back()) shift.brain = BRAIN_HOME, shift.brain_time = 0;
		break;
	}
}

// What goes on the same way whether the shift is run here or on the server.
static void shared_step(void) {
	int heat = shift.heat >> 12;
	wega.heat = heat > 28 ? (heat - 28) * 2 : heat < 8 ? (heat - 8) * 2 : 0;
	wega.glow = ease(wega.glow, shift.happy > FX(50) ? ONE : 0, FX(0.1));

	if (shift.lump && ++shift.lump > 90) shift.lump = 0;
	if (shift.cash_time) shift.cash_time--;
	if (shift.level_time) shift.level_time--;
	bool out = shift.brain == BRAIN_HOME || (shift.brain == BRAIN_GRAB && shift.event != EVENT_ATTACK);
	shift.tongue = clampi(shift.tongue + (out ? 90 : -260), 0, ONE);
	wega.tongue = shift.tongue > FX(0.1);

	if (player.grabbed) {					// face to face
		if (player.grabbed > 0 && wega.x < EDGE_X) {
			int to = heading_to(player.x - wega.x, player.z - wega.z);
			wega.heading = (wega.heading + turn_to(wega.heading, to) / 4) & (TURN - 1);
			wega.face_heading = wega.heading;
		}
		if (++player.grabbed == 0) player.grabbed = 1;
		wega_mood(player.grabbed < -20 ? MOOD_EAGER : MOOD_LUNGE);
		if (player.grabbed == 8) sfx_at(SFX_HOWL, 255, 128, 737);
		if (player.grabbed == 38) sfx(SFX_CHOMP, 255, 128);
		if (player.grabbed == 66) sfx(SFX_GULP, 255, 128);	// after a moment of silence
	}
	raid_animate();
	slot_step();
	if (player.killed) player_down();
	if (player.hurt < 1000) player.hurt++;
	if (!online && player.hurt > 6 * SECOND && player.health < HEALTHY && !player.killed) player.health++;
	siren(shift.event == EVENT_ATTACK || shift.happy < CRITICAL);
}

// -------------------------------------------------------------- drawing
static void overlay_draw(void) {
	view_flat();
	const char *words = pa_caption();
	if (player.grabbed > 62) flat_word(WORD_EATEN, FX(128), FX(92), ONE);
	else if (player.killed > 40) flat_word(WORD_GOTYOU, FX(128), FX(92), FX(1.5));
	else if (!player.sewer && ((shift.event == EVENT_RAID && shift.event_time < 200) || (shift.event == EVENT_ATTACK && shift.brain == BRAIN_WARNING))) {
		flat_word(shift.event == EVENT_RAID ? WORD_RAID : WORD_ATTACK, FX(128), FX(52) + rnd_in(-1, 1) * ONE, ONE);
		flat_fill(0, 34, 256, 36, BLACK, 19);
	}
	else if (player.action && !player.sewer && !player.climb && !player.grabbed) {
		char text[48];
		sniprintf(text, sizeof(text), "%s: %s", progress.lefty ? "Right" : BUTTON_A, action_name(player.action));
		flat_text_centre(128, 176, text, WHITE);
	}
	if (player.sewer && sewer_hint()) flat_text_centre(128, 176, sewer_hint(), RGB15(22, 30, 12));
	bool hurting = !player.sewer && !player.grabbed && !player.duct && (shift.event == EVENT_RAID || player.health < HEALTHY);
	if (hurting) {		// how much more of them you can take
		int left = player.health * 60 / HEALTHY;
		flat_text(6, 158, "Health", WHITE);
		if (left) flat_fill(7, 170, left, 5, player.hurt < 12 ? WHITE : left > 30 ? RGB15(8, 27, 9) : left > 14 ? RGB15(31, 23, 5) : RGB15(31, 6, 5), 31);
		flat_fill(6, 169, 62, 7, BLACK, 22);
	}
	if (player.puff < 1000 && !player.sewer && !player.grabbed && !player.killed) {	// what is left of your breath
		flat_fill(88, 187, player.puff * 80 / 1000, 3, player.tired ? RGB15(31, 9, 4) : RGB15(10, 29, 6), 31);
		flat_fill(87, 186, 82, 5, BLACK, 18);
	}
	if (!player.sewer && !player.grabbed && !player.killed) {		// money on the left, level on the right
		char text[24];
		int done, need, level = level_of(progress.xp, &done, &need);
		sniprintf(text, sizeof(text), "$%d", progress.coins);
		flat_text(6, 180, text, RGB15(14, 31, 10));
		sniprintf(text, sizeof(text), "Level %d", level);
		flat_text(250 - text_width(text), 177, text, WHITE);
		if (done) flat_fill(204, 188, done * 46 / need, 2, RGB15(12, 24, 31), 31);
		flat_fill(203, 187, 48, 4, BLACK, 20);
		if (shift.level_time) {
			sniprintf(text, sizeof(text), "LEVEL %d!", level);
			flat_text_centre(128, 96 - mini(20, 200 - shift.level_time), text, (frame & 8) || progress.calm ? RGB15(31, 28, 6) : WHITE);
			if (level == ADMIN_LEVEL) flat_text_centre(128, 108 - mini(20, 200 - shift.level_time), "Administration is open to you now", WHITE);
		}
	}
	if (cleared()) shift.refused = 0;
	if (shift.refused) {
		char text[48];
		shift.refused--;
		sniprintf(text, sizeof(text), "Administration is for level %d and up", ADMIN_LEVEL);
		flat_text_centre(128, 140, text, RGB15(31, 14, 8));
	}
	if (online) voices_draw(hurting ? 146 : 164);
	if (player.frozen || player.zapped) flat_text_centre(128, 176, player.frozen ? "Frozen solid! Wiggle!" : "BZZZZZT!", RGB15(18, 29, 31));
	if (shift.cash_time && !player.sewer) {
		char text[40];
		sniprintf(text, sizeof(text), "+$%d  +%d XP%s", shift.cash, shift.gained, just_right && !shift.level_time ? "  Just what he wanted!" : "");
		flat_text_centre(128, 120 + shift.cash_time / 3, text, RGB15(31, 26, 6));
	}
	if (words) {
		// Long ones go on two lines, split near the middle.
		char line[2][80] = {"", ""};
		int w = text_width(words), cut = 0, length = strlen(words);
		if (w > 236) for (int i = 1; i < length; i++) if (words[i] == ' ' && absi(i * 2 - length) < absi(cut * 2 - length)) cut = i;
		strlcpy(line[0], words, sizeof(line[0]));
		if (cut) {
			line[0][cut] = 0;
			strlcpy(line[1], words + cut + 1, sizeof(line[1]));
			w = maxi(text_width(line[0]), text_width(line[1]));
			flat_text_centre(128, 18, line[1], RGB15(31, 27, 12));
		}
		flat_text_centre(128, 7, line[0], RGB15(31, 27, 12));
		flat_fill(122 - w / 2, 3, w + 12, cut ? 27 : 16, BLACK, 20);
	}
	bool urgent;
	const char *hint = ONE_SCREEN && !words && !player.grabbed ? panel_hint(&urgent) : NULL;
	if (hint) {			// what others read on their bottom screen
		flat_text_centre(128, 7, hint, urgent ? RGB15(31, 16, 12) : RGB15(29, 28, 22));
		flat_fill(123 - text_width(hint) / 2, 3, text_width(hint) + 10, 15, BLACK, 15);
	}
	if (player.grabbed > 38) flat_fill(0, 0, 256, 192, BLACK, mini(31, (player.grabbed - 38) * 10));
	if (player.frozen) flat_fill(0, 0, 256, 192, RGB15(12, 24, 31), 17);
	if (player.zapped) flat_fill(0, 0, 256, 192, (frame & 4) && !progress.calm ? RGB15(31, 31, 12) : RGB15(8, 12, 31), 13);
	if (player.hurt < 20 && !player.killed && !player.sewer) {		// ouch
		int a = progress.calm ? 7 : 16 - player.hurt * 3 / 4;
		flat_glow(0, FX(96), FX(90), FX(170), RGB15(31, 0, 0), a);
		flat_glow(FX(256), FX(96), FX(90), FX(170), RGB15(31, 0, 0), a);
	}
	int black;
	if (sewer_black(&black)) flat_fill(0, 0, 256, 192, BLACK, black);
	if ((shift.event == EVENT_ATTACK || shift.happy < CRITICAL) && !player.sewer && !player.grabbed) {
		int a = progress.calm ? 7 : 5 + (absi(wave(frame * 260)) >> 9);
		flat_glow(0, FX(96), FX(60), FX(150), RGB15(31, 2, 2), a);
		flat_glow(FX(256), FX(96), FX(60), FX(150), RGB15(31, 2, 2), a);
	}
	if (player.killed > 40) flat_fill(0, 0, 256, 192, RGB15(12, 0, 0), mini(28, (player.killed - 40) * 2));
	if (player.safe && !player.sewer) {			// in a bubble
		int a = mini(13, 3 + player.safe / 12);
		flat_glow(0, FX(96), FX(110), FX(190), RGB15(8, 18, 31), a);
		flat_glow(FX(256), FX(96), FX(110), FX(190), RGB15(8, 18, 31), a);
		flat_glow(FX(128), 0, FX(190), FX(60), RGB15(8, 18, 31), a);
	}
	if (player.slime) flat_glow(FX(128), FX(200), FX(190), FX(80), RGB15(14, 28, 4), mini(16, player.slime / 20));
#ifndef PORT
	if (online) people_names();
#else
	static bool curious;			// L, R and SELECT together: how fast it all goes
	static u32 was;
	if ((pen.keys & (KEY_L | KEY_R | KEY_SELECT)) == (KEY_L | KEY_R | KEY_SELECT)) {
		if (frame - was > 5) curious = !curious;
		was = frame;
	}
	if (curious) {
		char speed[64];
		port_speed(speed, sizeof(speed));
		flat_text_centre(128, 34, speed, WHITE);
	}
#endif
}

static void draw(void) {
#ifdef PORT
	if (port_idle) return;
#endif
	scene_draw();
	overlay_draw();
	view_end();
}

// ----------------------------------------------------------------- playing
bool on_pause;
static bool paused(void) {				// true to give up
	bool quit = false;
	on_pause = true;
	icons_begin();
	icons_end();
	siren(false);
	static const Button on = {64, 60, 128, 24, "Go on"}, tune = {64, 90, 128, 24, "Settings"}, home = {64, 120, 128, 24, "Go home"};
	for (bool box = true, tuning = false, fresh = false;;) {
		if (box) {
			low_box(48, 34, 160, 122, UI_DARK, UI_CREAM);
			low_text_centre(128, 43, "Paused", UI_AMBER, UI_INK);
			button_draw(&on, UI_AMBER);
			button_draw(&tune, UI_CREAM);
			button_draw(&home, UI_CREAM);
			box = false;
		}
		next_frame();
		if (!tuning) {					// before drawing: whoever called this draws the last frame
			if (button_hit(&on, KEY_START | KEY_A)) break;
			if (button_hit(&home, 0)) { quit = true; break; }
			if (button_hit(&tune, 0)) tuning = fresh = true, pen.down = false;	// it is not for what comes up in that place
		}
		draw();
		if (!tuning) continue;
		if (settings_step(fresh, true)) {
			tuning = false, box = true;
#ifdef PORT
			pen.pressed = 0, pen.down = false;		// that was for the settings
			panel_reset();				// and the box comes back over what was there before
			panel_step();
			icons_begin();
			icons_end();
#else
			low_picture(PIC_BOARD);
#endif
		}
		fresh = false;
	}
	panel_reset();
	on_pause = false;
	return quit;

}

static void begin(void) {
	const int day = HOW_HARD;
	memset(&shift, 0, sizeof(shift));
	memset(told, 0, sizeof(told));
	scene_reset();
	shift.day = day;
	shift.hunger = FX(30) + day * FX(3);
	shift.happy = FX(72);
	shift.heat = FX(18);
	shift.hopper = STOCK_MOST;
	shift.reels[1] = 1, shift.reels[2] = 3;
	shift.raid_wait = RAID_GAP / 2;
	think_again();
	shift.check = 180 * SECOND;
	player_reset();
	if (!online) {
		shift.stock[FOOD] = 20;
		shift.stock[WATER] = 16;
		for (int i = 0; i < 3; i++) add_crate(FOOD, false);
		for (int i = 0; i < 2; i++) add_crate(WATER, false);
	} else online_begin();
	wega_reset();
	wega.size = WEGA_BIG;
	shift.tongue = ONE;
	pa_silence();
	pa_muffled(false);
	siren(false);
#if FIRST_EVENT
	shift.check = 1 << 30;
	if (FIRST_EVENT == 4) shift.happy = FX(8), shift.hunger = FX(85);
#endif
}

// Goes on until you leave: nothing here is ever over.
Outcome shift_play(void) {
	Outcome outcome = SHIFT_QUIT;
	u32 kept = progress.xp;
	begin();
	panel_reset();
	music(TUNE_FACILITY);
	fade_in();
	for (;;) {
		mirrored = progress.lefty;
		next_frame();
		if (online) {				// nobody can stop the clock for twenty people
			if (pen.pressed & KEY_START) panel_ask();
			if (panel_left()) break;
		} else if ((pen.pressed & KEY_START) && !player.grabbed && !player.killed && paused()) break;
		shift.time++;
		if (online) {
			online_step();
			if (online_why()) {
				outcome = SHIFT_LOST;
				break;
			}
		}
#if FIRST_EVENT && FIRST_EVENT != 4
		if (shift.time % (60 * SECOND) == 12 * SECOND && !shift.event) start_event(FIRST_EVENT == 5 ? EVENT_RAID : FIRST_EVENT);
#endif
		if (!online) {
			needs_step();
			events_step();
			crates_step();
			kitchens_step();
			wega_step();
			raid_step();
		}
		items_step();
		if (player.sewer) sewer_step();
		else player_step();
		shared_step();
		wega_update();
		draw();
#ifdef PIECETEST
		if (frame % 40 == 0) {
			extern int piece_test;
			void piece_photo(int which);
			for (int i = 0; i < 3; i++) threadWaitForVBlank(), piece_test = i, port_idle = false, draw(), threadWaitForVBlank(), piece_photo(i);
			piece_test = 0;
			draw();
		}
#endif
		panel_step();
		if (shift.time % (60 * SECOND) == 0 && progress.xp != kept) save_soon(), kept = progress.xp;	// in case it is just switched off
	}
	mirrored = false;
	fade_out();
	pa_silence();
	siren(false);
	torch = false;
	light_all(32, 32, 32);
	online_stop();
	save_write();
	return outcome;
}
