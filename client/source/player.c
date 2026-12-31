// The player: walking, dragging crates, and what is in their hands.
#include "game.h"
#include "online.h"
#include "view.h"
#include "wega.h"

#define BODY FX(0.42)
#define DOWN_TIME 130			// frames on the floor before you come back
#define ARM FX(1.2)			// from the player to the middle of a dragged crate

Player player;

void player_reset(void) {
	memset(&player, 0, sizeof(player));
	player.x = nodes[NODE_SPAWN][0] + rnd_in(-FX(0.6), FX(0.8));
	player.z = nodes[NODE_SPAWN][1] + rnd_in(-FX(0.5), FX(0.5));
	player.rise = floor_at(player.x, player.z, false);
	player.yaw = DEG(90);
	player.crate = -1;
	player.puff = 1000;
	player.health = HEALTHY, player.hurt = 1000;
	player.room = ROOM_HALL;
}

// ------------------------------------------------------------- getting about
bool cleared(void) { return level_of(progress.xp, NULL, NULL) >= ADMIN_LEVEL; }

// The door of administration is shut to beginners. From the inside anybody can leave.
static bool kept_out(fx x, fx z) {
	static u32 told;
	const Door *d = &doors[DOOR_ADMIN];
	if (x < d->from - BODY || x > d->to + BODY || z <= player.z || player.z > d->line || z < d->line - BODY || cleared()) return false;
	if (frame - told > 100) told = frame, shift.refused = 100, sfx(SFX_ALARM, 90, 128);
	return true;
}

static bool crate_fits(int which, fx x, fx z) {
	if (!can_stand(x, z, CRATE_HALF, true)) return false;
	for (int i = 0; i < CRATES; i++) {
		const Crate *c = &shift.crates[i];
		if (i != which && (c->state == CRATE_REST || (c->state == CRATE_HELD && i != player.crate)) && absi(c->x - x) < CRATE_HALF * 2 && absi(c->z - z) < CRATE_HALF * 2) return false;
	}
	return true;
}

bool player_away(void) { return player.sewer || player.climb || player.grabbed || player.killed || player.safe || player.up || player.riding || player.duct || player.room == ROOM_WORKS; }

static bool room_for(fx x, fx z, int yaw) {
	if (player.up) return stand_upstairs(x, z, BODY);
	if (kept_out(x, z)) return false;
	if (!can_stand(x, z, BODY, false)) return false;
	for (int i = 0; i < CRATES; i++) {
		const Crate *c = &shift.crates[i];
		if (c->state != CRATE_REST) continue;
		fx dx = absi(c->x - x), dz = absi(c->z - z), near = CRATE_HALF + FX(0.3);
		if (dx < near && dz < near && maxi(dx, dz) < maxi(absi(c->x - player.x), absi(c->z - player.z))) return false;	// may always back away
	}
	return player.crate < 0 || crate_fits(player.crate, x + fmul(wave(yaw), ARM), z - fmul(cosine(yaw), ARM));
}

static void hold_crate(void) {
	Crate *c = &shift.crates[player.crate];
	c->x = player.x + fmul(wave(player.yaw), ARM);
	c->z = player.z - fmul(cosine(player.yaw), ARM);
	c->heading = player.yaw;
}

void steering(fx *ahead, fx *side, int *turn, int *tilt) {
	static const s16 pens[LOOK_MOST] = {40, 62, 90, 125, 170}, pads[LOOK_MOST] = {170, 230, 300, 390, 500};
	static int last_x, last_y;
	static bool was;
	u32 keys = pen.keys;
	int pads_do = !!(keys & KEY_RIGHT) - !!(keys & KEY_LEFT), shoulders = !!(keys & KEY_R) - !!(keys & KEY_L), look = clampi(progress.look, 1, LOOK_MOST) - 1;
	bool looking = pen.held && !panel_owns(pen.x, pen.y);
	int spin = progress.strafe ? shoulders : pads_do, step = progress.strafe ? pads_do : shoulders;
	*ahead = (!!(keys & KEY_UP) - !!(keys & KEY_DOWN)) * ONE;
	*side = (looking ? clampi(step + spin, -1, 1) : step) * ONE;		// the pen turns, so all of them sidestep
	*turn = looking ? 0 : spin * pads[look], *tilt = 0;
	if (looking && was) *turn = (pen.x - last_x) * pens[look], *tilt = (last_y - pen.y) * pens[look] * 2 / 3;
	last_x = pen.x, last_y = pen.y;
	was = looking;
	if (pen.walk_x || pen.walk_y) {
		*ahead = pen.walk_y;
		if (TWO_STICKS || progress.strafe || looking) *side = pen.walk_x;	// or else this one stick has to turn you as well
		else *turn += fmul(fmul(pen.walk_x, absi(pen.walk_x)), pads[look]);
	}
	if (pen.look_x || pen.look_y) {		// gently near the middle, for aiming
		*turn += fmul((pen.look_x + fmul(pen.look_x, absi(pen.look_x))) / 2, pads[look] * 5 / 4);
		*tilt += fmul((pen.look_y + fmul(pen.look_y, absi(pen.look_y))) / 2, pads[look] * 3 / 4);
	}
	*turn += pen.spin, *tilt += pen.tip;
	fx fast = length2(*ahead, *side);	// no faster aslant
	if (fast > ONE) *ahead = divf32(*ahead, fast), *side = divf32(*side, fast);
}

// The crate is in the way of something: shuffle back or aside, so that it still comes round.
static void swing_wide(int yaw, bool right) {
	const fx step = FX(3.2 / 60), s = fmul(wave(yaw), step), c = fmul(cosine(yaw), step), ax = right ? -c : c, az = right ? -s : s;
	const fx ways[3][2] = {{-s, c}, {ax, az}, {ax - s, az + c}};
	for (int i = 0; i < 3; i++) {
		if (!room_for(player.x + ways[i][0], player.z + ways[i][1], yaw)) continue;
		player.x += ways[i][0], player.z += ways[i][1], player.yaw = yaw;
		return;
	}
}

static void walk(void) {
	u32 keys = pen.keys;
	bool dragging = player.crate >= 0;
	fx ahead, side;
	int turn, tilt;
	steering(&ahead, &side, &turn, &tilt);
	if (tilt) player.pitch = clampi(player.pitch + tilt, -DEG(50), DEG(40));
	else if (ahead && !pen.held && !TWO_STICKS && !pen.walk_y) player.pitch -= player.pitch / 16;
	if (dragging) turn = clampi(turn, -230, 230);
	int yaw = (player.yaw + turn) & (TURN - 1);
	if (!dragging || room_for(player.x, player.z, yaw)) player.yaw = yaw;
	else swing_wide(yaw, turn > 0);

	fx fast = dragging ? has(GEAR_WHEELS) ? FX(3.6 / 60) : FX(2.4 / 60) : has(GEAR_SHOES) ? FX(5.2 / 60) : FX(4.0 / 60);
	bool running = (keys & KEY_B) && !dragging && ahead > ONE / 3 && !player.tired;
	if (running) {
		fast = fast * 3 / 2;
		player.puff -= has(GEAR_SHOES) ? 3 : 4;
		if (player.puff <= 0) player.puff = 0, player.tired = true;
	} else player.puff = mini(1000, player.puff + 3);
	if (player.puff > 350) player.tired = false;
	if (ahead < 0 && !dragging) fast = fast * 3 / 4;
	fx s = wave(player.yaw), c = cosine(player.yaw);
	fx dx = fmul(fmul(s, ahead) + fmul(c, side), fast), dz = fmul(fmul(s, side) - fmul(c, ahead), fast);
	fx from_x = player.x, from_z = player.z;
	if (dx && room_for(player.x + dx, player.z, player.yaw)) player.x += dx;	// each way by itself, to slide along walls
	if (dz && room_for(player.x, player.z + dz, player.yaw)) player.z += dz;
	player.speed = length2(player.x - from_x, player.z - from_z);
	int step = player.stride;
	player.stride = player.speed > 20 ? player.stride + player.speed * 5 : 0;
	if (step / (TURN / 2) != player.stride / (TURN / 2)) sfx_at(SFX_STEP, 90, 128, rnd_in(900, 1150));
	if (dragging) {
		hold_crate();
		if (player.speed && frame % 22 == 0) sfx_at(SFX_DRAG, 120, 128, rnd_in(900, 1100));
	}
	player.up = level_at(player.x, player.z, player.up);
	player.room = room_of(player.x, player.z, player.up);
	player.rise += clampi(floor_at(player.x, player.z, player.up) - player.rise, -FX(0.13), FX(0.13));	// up and down the stairs
}

// ------------------------------------------------------------- what A will do
static bool holding_food(void) { return player.count && player.stack[player.count - 1] != ICE; }

static bool by_crusher(void) { return player.z > RAMP_Z0 - FX(1.7) && player.z < RAMP_Z0 && absi(player.x - RAMP_X) < FX(1.4) && absi(turn_to(player.yaw, DEG(180))) < DEG(50); }

static bool ahead_of(fx x, fx z, fx reach, int angle, fx *away) {
	fx dx = x - player.x, dz = z - player.z;
	*away = length2(dx, dz);
	return *away < reach && (*away < FX(0.5) || absi(turn_to(player.yaw, heading_to(dx, dz))) < angle);
}

static void choose(void) {
	player.action = ACT_NONE;
	if (player.crate >= 0) {
		player.action = ACT_DROP;
		return;
	}
	if (player.x > LIFT_X0 && player.z < LIFT_Z1 && player.z > LIFT_Z0) player.action = ACT_LIFT;
	if (player.action == ACT_LIFT || player.up) return;	// nothing to carry up there
	fx away, least = FX(100);
	if (player.room == ROOM_WORKS) {
		if (player.z > WORKS_Z0 - FX(1.2) && absi(turn_to(player.yaw, DEG(180))) < DEG(65)) player.action = ACT_CLIMB;
		return;
	}
	if (shift.dark && player.room == ROOM_GENERATOR && ahead_of(BREAKER_X, BREAKER_Z, FX(3), DEG(70), &away)) {
		player.action = ACT_BREAKER;
		return;
	}
	bool raider = false;
	for (int i = 0; i < RAIDERS; i++) {
		const Raider *r = &shift.raiders[i];
		if (r->state != RAID_HUNT && !stunned(r)) continue;
		raider |= ahead_of(r->x, r->z, FX(9), DEG(40), &away) && line_of_sight(player.x, player.z, r->x, r->z);
		if (stunned(r) && ahead_of(r->x, r->z, FX(2.0), DEG(60), &away)) {	// now is the time
			player.action = ACT_SMASH, player.target = i;
			return;
		}
	}
	if (player.count && (raider || wega_loose())) player.action = ACT_THROW;
	else if (player.count && shift.tongue > FX(0.9) && ahead_of(TIP_X, TIP_Z, FX(2.7), DEG(60), &away)) player.action = ACT_FEED;
	else if (!shift.slot && player.z > SLOT_Z - FX(2.0) && absi(player.x - SLOT_X) < FX(1) && ahead_of(SLOT_X, SLOT_Z, FX(2.2), DEG(50), &away)) player.action = ACT_SLOT;
	else if (player.count < hands())
		for (int i = 0; i < ITEMS; i++) {
			const Item *t = &shift.items[i];
			bool belt = t->state == ITEM_BELT;
			if ((belt || t->state == ITEM_LANDED) && ahead_of(t->x, t->z, belt ? FX(2.7) : FX(1.9), DEG(48), &away) && away < least)
				least = away, player.action = belt ? ACT_TAKE : ACT_PICK, player.target = i;
		}
	if (player.action == ACT_NONE && ahead_of(MACHINE_X + FX(0.3), MACHINE_Z, FX(2.2), DEG(50), &away)) player.action = ACT_MACHINE;
	if (player.action == ACT_NONE && !player.count)
		for (int i = 0; i < CRATES; i++)
			if (shift.crates[i].state == CRATE_REST && ahead_of(shift.crates[i].x, shift.crates[i].z, FX(2.3), DEG(48), &away) && away < least)
				least = away, player.action = ACT_GRAB, player.target = i;
	if (player.action == ACT_NONE && player.count) player.action = ACT_PUT;
}

const char *action_name(Action a) {
	static const char *names[] = {"", "Grab", "Let go", "Take", "Pick up", "Drop on his tongue", "Throw", "Put down", "Reset breaker", "", "", "", "", "", "Pull the lever", "Make ice", "Smash him", "Climb on to the belt"};
	static const char *meals[] = {"Take the burger", "Take the drumstick", "Take the cake", "Take the hot dog", "Take the pizza", "Take the donut", "Take the taco", "Take the sushi", "Take the sundae", "Take the fries", "Take the melon",
		"Take the steak", "Take the fish", "Take the cheese", "Take the apple", "Take the pancakes", "Take the ice"};
	if (a == ACT_DROP && crate_place(shift.crates[player.crate].x, shift.crates[player.crate].z) == CRATE_RAMP) return "Throw it away";
	if (a == ACT_PUT && by_crusher()) return "Throw it away";
	if (a == ACT_MACHINE && shift.stock[WATER] < ICE_WATER) return "Not enough water for ice";
	if (a == ACT_LIFT) return player.up ? "Lift down" : "Lift up to the second floor";
	if (a == ACT_GRAB) return shift.crates[player.target].kind == FOOD ? "Grab the crate" : "Grab the barrel";
	if (a == ACT_TAKE || a == ACT_PICK) return meals[shift.items[player.target].kind];
	if (a == ACT_THROW) return holding_food() ? "Throw food at him" : "Throw ice at him";
	return names[a];
}

static void take(int kind) {
	player.stack[player.count++] = kind;
	sfx(kind == ICE ? SFX_ICE : SFX_GRAB, 190, 128);
}

Item *spare_item(void) {
	int slot = -1;
	for (int i = 0; i < ITEMS; i++) {
		if (shift.items[i].state == ITEM_NONE) return &shift.items[i];
		if (shift.items[i].state == ITEM_LANDED && (slot < 0 || shift.items[i].time > shift.items[slot].time)) slot = i;	// the oldest makes way
	}
	return slot < 0 ? NULL : &shift.items[slot];
}

static void let_fly(Action how) {
	Item *t = spare_item();
	if (!t) return;
	fx tx = wega.x, tz = wega.z, least = FX(100);
	int who = -1;
	for (int i = 0; i < RAIDERS; i++) {		// the nearest Maltigi, if there is one
		const Raider *r = &shift.raiders[i];
		fx far = length2(r->x - player.x, r->z - player.z);
		if (stunned(r)) far += FX(5);			// the others come first
		if ((r->state != RAID_HUNT && !stunned(r)) || far > least || absi(turn_to(player.yaw, heading_to(r->x - player.x, r->z - player.z))) > DEG(44)) continue;
		if (!line_of_sight(player.x, player.z, r->x, r->z)) continue;
		least = far, who = i, tx = r->x, tz = r->z;
	}
	fx dx = tx - player.x, dz = tz - player.z, away = length2(dx, dz);
	*t = (Item){.kind = player.stack[--player.count], .at = -1};
	if (how == ACT_FEED) {				// down onto the end of his tongue
		t->state = ITEM_TONGUE;
		tongue_at(0, &t->x, &t->y, &t->z);
		sfx(SFX_SPLAT, 230, 128);
		return;
	}
	t->state = ITEM_FLYING;
	const fx reach = line_of_sight(player.x, player.z, player.x + fmul(wave(player.yaw), FX(1.1)), player.z - fmul(cosine(player.yaw), FX(1.1))) ? FX(0.95) : FX(0.4);
	t->x = player.x + fmul(wave(player.yaw), reach);
	t->z = player.z - fmul(cosine(player.yaw), reach);
	t->y = EYE - FX(0.5) + player.rise;
	if (how == ACT_PUT && by_crusher()) {
		t->aimed = true, t->at = -3, t->flight = 34;
		sfx(SFX_WHOOSH, 150, 128);
		return;
	}
	if (how == ACT_PUT) {
		t->vx = fmul(wave(player.yaw), FX(0.02));
		t->vz = -fmul(cosine(player.yaw), FX(0.02));
		return;
	}
	if (away < FX(12) && (who >= 0 || (absi(turn_to(player.yaw, heading_to(dx, dz))) < DEG(40) && line_of_sight(player.x, player.z, tx, tz)))) {
		t->aimed = true;
		t->at = who;
		t->flight = clampi(away / FX(0.17), 16, 70);
	}
	t->vx = fmul(wave(player.yaw), FX(0.11));
	t->vz = -fmul(cosine(player.yaw), FX(0.11));
	t->vy = FX(0.05);
	sfx(SFX_WHOOSH, 190, 128);
}

void player_zap(void) {				// it needs looking at
	if (rnd_to(3)) return;
	player.zapped = 75;
	sfx_at(SFX_ALARM, 230, 128, 1500), sfx_at(SFX_METAL, 255, 128, 800);
}

// Swing round to face it, and take hold if there is room to stand.
void player_hold(int which) {
	Crate *c = &shift.crates[which];
	int yaw = heading_to(c->x - player.x, c->z - player.z) & (TURN - 1);
	player.crate = which;
	c->state = CRATE_HELD;
	player.yaw = yaw;
	fx x = c->x - fmul(wave(yaw), ARM), z = c->z + fmul(cosine(yaw), ARM);
	if (room_for(x, z, yaw)) player.x = x, player.z = z;
	else if (!online && !room_for(player.x, player.z, yaw)) {
		c->state = CRATE_REST;
		player.crate = -1;
		sfx(SFX_ALARM, 70, 128);
		return;
	}
	hold_crate();
	sfx(SFX_GRAB, 220, 128);
}

void player_act(void) { player_do(player.action, player.target); }

void player_do(Action a, int target) {
	if (a == ACT_CLIMB) {
		player.duct = 1;
		player.action = ACT_NONE;
		sfx(SFX_GRAB, 220, 128);
		return;
	}
	CrateState place = player.crate >= 0 ? crate_place(shift.crates[player.crate].x, shift.crates[player.crate].z) : CRATE_NONE;
	if (a == ACT_DROP && (place == CRATE_INTAKE || place == CRATE_HOLE)) {	// the other thing belongs here
		sfx(SFX_ALARM, 90, 128);
		return;
	}
	if (a == ACT_LIFT) {
		player.up = !player.up;
		player.riding = true;
		sfx(SFX_DOOR, 220, 128);
		return;
	}
	if (online) {
		online_act(a, target);			// the server decides, and shows everyone
		return;
	}
	switch (a) {
	case ACT_SLOT:
		slot_pull(slot_roll());
		break;
	case ACT_GRAB:
		player_hold(target);
		break;
	case ACT_DROP:
		shift.crates[player.crate].state = place == CRATE_RAMP ? CRATE_RAMP : CRATE_REST;
		shift.crates[player.crate].time = 0;
		player.crate = -1;
		sfx(SFX_BOOM, 70, 128);
		break;
	case ACT_TAKE:
	case ACT_PICK:
		shift.items[target].state = ITEM_NONE;
		take(shift.items[target].kind);
		break;
	case ACT_FEED:
	case ACT_THROW:
	case ACT_PUT:
		let_fly(a);
		break;
	case ACT_HONK:
		sfx_at(SFX_YELP, 220, 128, rnd_in(850, 1250));
		break;
	case ACT_ORDER:
		order_crates();
		break;
	case ACT_MACHINE:
		if (shift.stock[WATER] < ICE_WATER || shift.dark) {
			sfx(SFX_ALARM, 90, 128);
			break;
		}
		if (shift.machine) break;
		shift.stock[WATER] -= ICE_WATER;
		machine_on();
		break;
	case ACT_SMASH:
		raid_hit(target, FOOD);
		sfx(SFX_SHOVE, 230, 128);
		break;
	case ACT_BREAKER:
		breaker_reset();
		player_zap();
		break;
	default:
		break;
	}
	choose();
}

// Two ways to come to a silly end, and neither of them lasts.
static bool stiff(void) {
	if (player.zapped) {
		player.zapped--;
		return true;
	}
	if (player.frozen) {
		player.frozen = maxi(0, player.frozen - (pen.pressed || pen.down ? 14 : 1));	// shiver to get out sooner
		if (!player.frozen) sfx(SFX_ICE, 255, 128), puff(player.x, FX(1.2), player.z, ICON_DROP, 9);
		return true;
	}
	bool inside = player.room == ROOM_KITCHEN && absi(player.x - DRYER_X) < FX(0.7) && player.z > DRYER_Z - FX(0.3);
	if (inside && !player.dried) {			// the human freeze dryer does what it says
		player.frozen = 4 * SECOND;
		player.pitch = 0;
		sfx(SFX_ICE, 255, 128);
		puff(player.x, FX(1.6), player.z, ICON_PUFF, 9);
	}
	player.dried = inside;
	if (player.frozen) return true;
	bool chilly = player.room == ROOM_FREEZER || player.room == ROOM_FEEDER || player.room == ROOM_ICEWAY || player.room == ROOM_DRAIN;
	player.cold = chilly ? player.cold + 1 : maxi(0, player.cold - 4);
	if (player.cold > 75 * SECOND) {
		player.cold = 0;
		player.frozen = 5 * SECOND;
		sfx(SFX_ICE, 255, 128);
	}
	return false;
}

// Everyone gets a lift of their own, and it waits for them wherever they are.
static bool riding(void) {
	fx to = player.up ? UPSTAIRS : 0;
	player.lift += clampi(to - player.lift, -FX(4.3 / 110), FX(4.3 / 110));
	if (!player.riding) return false;
	player.rise = player.lift;
	player.speed = player.stride = 0;
	if (frame % 34 == 0) sfx_at(SFX_DRAG, 80, 128, 600);
	if (player.lift == to) player.riding = false, sfx(SFX_DING, 230, 128), sfx(SFX_THUD, 130, 128);
	return true;
}

// From the red room behind the wall on to the kitchens' belt, along it, and out by the counter.
static void duct_step(void) {
	static const struct { fx x, z, high, duck, fast; int yaw; } legs[] = {
		{0, WORKS_Z, BELT_HIGH, FX(1.02), FX(1.5 / 60), DEG(90)}, {BELT_X, WORKS_Z, BELT_HIGH, FX(1.02), FX(1.25 / 60), DEG(90)},
		{BELT_X, HATCH_Z, BELT_HIGH, FX(1.02), FX(1.1 / 60), DEG(180)}, {BELT_X, FX(-1.6), BELT_HIGH, FX(0.85), FX(1.1 / 60), DEG(160)},
		{FX(-10.35), FX(-0.2), 0, 0, FX(2.0 / 60), DEG(110)},
	};
	int k = player.duct - 1;
	fx x = k ? legs[k].x : clampi(player.x, FX(-16.6), FX(-14.6)), dx = x - player.x, dz = legs[k].z - player.z, far = length2(dx, dz), fast = legs[k].fast;
	if (far > fast) player.x += fmul(divf32(dx, far), fast), player.z += fmul(divf32(dz, far), fast);
	else player.x = x, player.z = legs[k].z, player.duct++;
	player.rise += clampi(legs[k].high - player.rise, -FX(0.03), FX(0.03));
	player.duck += clampi(legs[k].duck - player.duck, -FX(0.03), FX(0.03));
	player.yaw = (player.yaw + clampi(turn_to(player.yaw, legs[k].yaw), -420, 420)) & (TURN - 1);
	player.pitch -= player.pitch / 12;
	player.stride += 300;
	player.speed = 0;
	player.room = room_of(player.x, player.z, false);
	if (frame % 40 == 0) sfx_at(SFX_DRAG, 90, 128, rnd_in(900, 1100));
	if (player.duct <= (int)(sizeof(legs) / sizeof(*legs))) return;
	player.duct = player.stride = 0;
	player.rise = player.duck = 0;
	player.safe = 4 * SECOND;
	sfx(SFX_THUD, 200, 128);
}

static u32 honked;

void player_step(void) {
	if (player.grabbed || player.killed) return;
	if (player.safe) player.safe--;
	if (player.climb) {
		player.climb--;
		return;
	}
	if (player.duct) {
		duct_step();
		return;
	}
	if (stiff() || riding()) return;
	walk();
	choose();
	if (pen.pressed & KEY_A) player_act();
	else if ((pen.pressed & KEY_B) && player.crate >= 0) player_act();
	if ((pen.pressed & (online && EARS ? KEY_Y : KEY_X | KEY_Y)) && frame - honked > 25) honked = frame, player_do(ACT_HONK, 0);
	if (player.slime) player.slime--;

	// Food over the low wall and water over the hole: they go in by themselves.
	if (player.crate >= 0 && !online) {
		Crate *c = &shift.crates[player.crate];
		if (crate_wanted(c) && shift.stock[c->kind] < shift.hopper) {
			c->state = crate_place(c->x, c->z);
			c->time = 0;
			player.crate = -1;
			sfx(SFX_SHOVE, 200, 128);
			earn(stock_coins(c->kind), stock_xp(c->kind));
			choose();
		}
	}

	// A step too far, and you are standing on his tongue.
	if (shift.tongue > FX(0.9) && player.x > TIP_X + FX(0.35) && absi(player.z - TIP_Z) < FX(0.62) && player.crate < 0 && !wega_loose()) ride_tongue();
}

static void let_go(void) {
	player.action = ACT_NONE;
	player.frozen = player.zapped = player.cold = 0;
	if (player.crate >= 0 && !online) shift.crates[player.crate].state = CRATE_REST;
	player.crate = -1;
}

void player_bitten(int by, int most) {
	most = maxi(0, most);
	if (most >= player.health) {
		player.health = most;
		return;
	}
	player.health = most;
	player.hurt = 0;
	sfx_at(SFX_CHOMP, 210, 128, rnd_in(1350, 1650));
	if (!most && !online) player_killed(by);
}

void player_killed(int by) {
	player.killed = 1;
	player.killer = by;
	let_go();
	sfx(SFX_YELP, 255, 128);
}

// On your feet again, at whichever place is furthest from trouble.
static void respawn(void) {
	static const u8 spots[] = {NODE_SPAWN, NODE_KITCHEN, NODE_BAY, NODE_SHOP};
	fx most = -1;
	int best = 0;
	for (int k = 0; k < 4; k++) {
		fx least = FX(1000);
		for (int i = 0; i < RAIDERS; i++)
			if (shift.raiders[i].state) least = mini(least, length2(shift.raiders[i].x - nodes[spots[k]][0], shift.raiders[i].z - nodes[spots[k]][1]));
		if (least > most) most = least, best = spots[k];
	}
	player.x = nodes[best][0];
	player.z = nodes[best][1];
	player.room = room_at(player.x, player.z);
	player.up = player.riding = false;
	player.rise = floor_at(player.x, player.z, false);
	player.pitch = player.killed = player.count = player.frozen = player.zapped = 0;
	player.health = HEALTHY, player.hurt = 1000;
	player.safe = 3 * SECOND;
	sfx(SFX_DING, 200, 128);
}

void player_down(void) {
	if (player.killed == 2) sfx(SFX_THUD, 255, 128);
	if (++player.killed > DOWN_TIME) respawn();
}

void player_caught(int from) {
	player.eye = EYE + player.rise;
	player.grabbed = from;
	let_go();
	sfx(SFX_YELP, 255, 128);
}

// ------------------------------------------------------------- seeing
void player_camera(void) {
	cam = (Camera){.x = player.x, .y = EYE + player.rise - player.duck, .z = player.z, .yaw = player.yaw, .pitch = player.pitch, .zoom = ONE};
	if (player.stride) {
		cam.y += absi(wave(player.stride)) / 24;
		cam.roll = wave(player.stride) / 60;
	}
	if (player.duct) cam.y += wave(player.stride) / 40, cam.roll = wave(player.stride / 2) / 40;
	if (player.climb) {				// up through the manhole
		fx up = player.climb * ONE / 70;
		cam.y -= fmul(up, FX(1.9));
		cam.pitch += fmul(up, DEG(40));
	}
	if (player.killed) {				// face to face with him, then flat on your back
		const Raider *r = &shift.raiders[player.killer];
		fx k = mini(ONE, player.killed * ONE / 9), fall = clampi((player.killed - 26) * ONE / 22, 0, ONE);
		cam.yaw = player.yaw + fmul(turn_to(player.yaw, heading_to(r->x - player.x, r->z - player.z)), k);
		cam.y = ease(EYE, FX(0.35), fmul(fall, fall)) + player.rise;
		cam.pitch = ease(player.pitch, 0, k) + fmul(DEG(28), fall);
		cam.roll = fmul(DEG(24), fall) + (player.killed < 26 && !progress.steady ? rnd_in(-160, 160) : 0);
		return;
	}
	if (player.grabbed < 0) {			// along his tongue, sitting down
		fx k = (player.grabbed + RIDE_YOU) * ONE / RIDE_YOU, x, y, z;
		tongue_at(fmul(k, FX(0.94)), &x, &y, &z);
		player.x = x, player.z = z;
		cam.x = x, cam.z = z;
		cam.y = player.eye = y + ease(EYE, FX(0.75), mini(ONE, k * 5));
		player.yaw = cam.yaw = (player.yaw + turn_to(player.yaw, DEG(90)) / 8) & (TURN - 1);
		player.pitch = cam.pitch = player.pitch + (DEG(8) - player.pitch) / 8;
		cam.roll = wave(frame * 700) / 14;
		return;
	}
	if (player.grabbed) {
		// He turns you round to face him, and in you go.
		fx mx, my, mz, k = mini(player.grabbed * ONE / 14, ONE), in = clampi((player.grabbed - 16) * ONE / 26, 0, ONE);
		wega_mouth(&mx, &my, &mz);
		int to = heading_to(mx - player.x, mz - player.z);
		fx flat = length2(mx - player.x, mz - player.z);
		cam.yaw = player.yaw + fmul(turn_to(player.yaw, to), k);
		cam.pitch = player.pitch + fmul(clampi(angle_of(my - player.eye, maxi(flat, FX(0.3))), -DEG(40), DEG(50)) - player.pitch, k);
		in = fmul(in, in);
		cam.y = player.eye;
		cam.x = ease(cam.x, mx, in);
		cam.y = ease(cam.y, my, in);
		cam.z = ease(cam.z, mz, in);
		if (!progress.steady) cam.roll = rnd_in(-120, 120);
	}
}

void player_draw(void) {
	if (player.grabbed || player.climb || player.killed || player.duct) return;
#ifndef PORT						// nobody wants to see their own hands there
	const u16 skin = lit(SKIN, player.room, player.x, player.z), sleeve = lit(SHIRT, player.room, player.x, player.z);
#endif
	fx s = wave(cam.yaw), c = cosine(cam.yaw), bob = player.stride ? wave(player.stride) / 90 : 0;
	if (player.crate >= 0) {			// arms out to the crate
#ifndef PORT
		view_push(cam.x, 0, cam.z, cam.yaw, ONE);
		for (int k = -1; k < 2; k += 2) {
			const Block upper = {k * FX(0.32) - FX(0.062), FX(0.97), FX(0.20), k * FX(0.32) + FX(0.062), FX(1.10), FX(0.42), 0};
			const Block arm = {k * FX(0.32) - FX(0.047), FX(0.98), FX(0.40), k * FX(0.32) + FX(0.047), FX(1.08), FX(0.72), 0};
			const Block hand = {k * FX(0.32) - FX(0.06), FX(0.97), FX(0.70), k * FX(0.32) + FX(0.06), FX(1.07), FX(0.88), FX(0.012)};
			const Block thumb = {k * FX(0.255) - FX(0.018), FX(1.01), FX(0.72), k * FX(0.255) + FX(0.018), FX(1.06), FX(0.82), 0};
			view_block(&hand, -1, -1, -1, skin, 31);
			view_block(&thumb, -1, -1, -1, skin, 31);
			view_block(&arm, -1, -1, -1, skin, 31);
			view_block(&upper, -1, -1, -1, sleeve, 31);
		}
		view_pop();
#endif
		return;
	}
	if (!player.count) return;
#ifndef PORT
	view_push(cam.x + fmul(s, FX(0.80)), cam.y - FX(0.55) + bob - cam.pitch / 9, cam.z - fmul(c, FX(0.80)), cam.yaw + TURN / 2, ONE);
	for (int k = -1; k < 2; k += 2) {
		const Block hand = {k * FX(0.17) - FX(0.05), FX(-0.05), FX(-0.05), k * FX(0.17) + FX(0.05), FX(0.10), FX(0.13), FX(0.01)};
		view_block(&hand, -1, -1, -1, skin, 31);
		const Block thumb = {k * FX(0.115) - FX(0.017), FX(0.05), FX(-0.04), k * FX(0.115) + FX(0.017), FX(0.115), FX(0.04), 0};
		view_block(&thumb, -1, -1, -1, skin, 31);
	}
	view_pop();
#endif
	// Up to three side by side, and the rest on top.
	for (int i = 0; i < player.count; i++) {
		int row = mini(player.count, 3), k = i % 3;
		fx side = i < 3 ? (k * 2 - row + 1) * FX(0.115) : (k * 2 - 1) * FX(0.10), y = cam.y - FX(0.47) + bob - cam.pitch / 9 + (i < 3 ? 0 : FX(0.16)), out = FX(0.84);
		meal_draw(player.stack[i], cam.x + fmul(s, out) + fmul(c, side), y, cam.z - fmul(c, out) + fmul(s, side), cam.yaw + TURN / 2, FX(0.62), player.room);
	}
}
