// Maltigi raids: a few of them climb in and go for whoever they can find. Their bites wear you
// down bit by bit. Something thrown at one stops him for a while, and the next thing kills him.
#include "online.h"
#include "view.h"
#include "wega.h"

#define WIDE FX(0.35)
#define REACH FX(1.25)
#define RISE_TIME 60
#define FALL_TIME 24				// frames to fall flat on his back
#define DIE_TIME 130
#define BITE_TIME 45
#define LEAVE_TIME 60

// Up out of the hole in the cold store, out from between the containers, and out of the pot.
static const u8 ways_in[RAIDERS] = {NODE_DRAIN, NODE_BAY_S, NODE_KITCHEN, NODE_SHOP};

void raid_begin(int count) {
	for (int i = 0; i < count; i++) {
		Raider *r = &shift.raiders[i];
		*r = (Raider){.state = RAID_RISE, .x = nodes[ways_in[i]][0], .z = nodes[ways_in[i]][1], .heading = rnd_to(TURN)};
		r->to_x = r->x, r->to_z = r->z;
	}
}

void raid_hit(int who, int kind) {
	Raider *r = &shift.raiders[who];
	if (r->state != RAID_HUNT && !stunned(r)) return;
	r->state = stunned(r) ? RAID_DIES : kind == ICE ? RAID_FROZEN : RAID_EATS;
	r->time = 0;
}

void raid_step(void) {
	bool open = !player_away();
	for (int i = 0; i < RAIDERS; i++) {
		Raider *r = &shift.raiders[i];
		if (!r->state) continue;
		r->time++;
		bool going = r->state == RAID_DIES || r->state == RAID_LEAVES;
		if (r->guest) {				// only let out for a while
			if (!going && r->state != RAID_RISE && !--r->guest) r->state = RAID_LEAVES, r->time = 0;
		} else if (shift.event != EVENT_RAID && !going && shift.quiet > i * 30) r->state = RAID_DIES, r->time = 0;	// it was too much for them
		switch (r->state) {
		case RAID_RISE:
			if (r->time > RISE_TIME) r->state = RAID_HUNT, r->time = 0;
			break;
		case RAID_HUNT: {
			fx gx = player.x, gz = player.z, speed = FX(2.3 / 60) + i * FX(0.12 / 60) + shift.day * FX(0.05 / 60);
			if (!open) {				// nobody about: look round
				static const u8 beat[] = {NODE_HALL_W, NODE_BAY, NODE_SHOP, NODE_FREEZER, NODE_HALL_C, NODE_KITCHEN};
				int k = beat[(r->time / 400 + i * 2) % 6];
				gx = nodes[k][0], gz = nodes[k][1];
			} else if (length2(gx - r->x, gz - r->z) < REACH && line_of_sight(r->x, r->z, gx, gz)) {
				r->heading = (r->heading + turn_to(r->heading, heading_to(gx - r->x, gz - r->z)) / 5) & (TURN - 1);
				if (r->time % BITE_TIME || player.hurt < BITE_TIME / 2) break;
				sfx_from_at(SFX_CHOMP, 200, r->x, r->z, 1500);
				player_bitten(i, player.health - HEALTHY / 16);
				if (player.killed) r->state = RAID_KILL, r->time = 0, shift.deaths++;
				break;
			}
			if ((r->time + i * 5) % 14 == 0) steer(r->x, r->z, gx, gz, WIDE, &r->to_x, &r->to_z);
			fx dx = r->to_x - r->x, dz = r->to_z - r->z, far = length2(dx, dz);
			if (far < FX(0.1)) break;
			r->heading = (r->heading + clampi(turn_to(r->heading, heading_to(dx, dz)), -800, 800)) & (TURN - 1);
			speed = mini(speed, far);
			dx = fmul(divf32(dx, far), speed), dz = fmul(divf32(dz, far), speed);
			for (int j = 0; j < i; j++) {		// not all in one place
				fx ox = r->x - shift.raiders[j].x, oz = r->z - shift.raiders[j].z, gap = length2(ox, oz);
				if (shift.raiders[j].state && gap < FX(0.9) && gap > 40) dx += fmul(divf32(ox, gap), speed / 2), dz += fmul(divf32(oz, gap), speed / 2);
			}
			if (can_stand(r->x + dx, r->z + dz, FX(0.25), false)) r->x += dx, r->z += dz;
			break;
		}
		case RAID_EATS:
			if (r->time > 7 * SECOND) r->state = RAID_HUNT, r->time = 0;
			break;
		case RAID_FROZEN:
			if (r->time > 10 * SECOND) r->state = RAID_HUNT, r->time = 0;
			break;
		case RAID_KILL:
			if (r->time > 4 * SECOND) r->state = RAID_HUNT, r->time = 0;
			break;
		case RAID_DIES:
			if (r->time > DIE_TIME) r->state = RAID_NONE;
			break;
		case RAID_LEAVES:
			if (r->time > LEAVE_TIME) r->state = RAID_NONE;
			break;
		default:
			break;
		}
	}
}

void raid_animate(void) {
	static fx last_x[RAIDERS], last_z[RAIDERS];
	static u8 was[RAIDERS];
	static u32 screamed;
	for (int i = 0; i < RAIDERS; i++) {
		Raider *r = &shift.raiders[i];
		if (r->state != was[i]) {			// noises as they change what they are at
			if (slot_visitor(r)) sfx_from_at(SFX_HOWL, 255, r->x, r->z, 1200), puff(r->x, FX(0.4), SLOT_Z - FX(0.2), ICON_PUFF, 8);
			else if (r->state == RAID_RISE) sfx_from(SFX_METAL, 255, r->x, r->z), puff(r->x, FX(0.3), r->z, ICON_PUFF, 6);
			if (r->state == RAID_EATS) sfx_from(SFX_CRUNCH, 255, r->x, r->z), puff(r->x, FX(1.1), r->z, ICON_CRUMB, 7);
			if (r->state == RAID_FROZEN) sfx_from(SFX_ICE, 255, r->x, r->z), puff(r->x, FX(1.2), r->z, ICON_DROP, 7);
			if (r->state == RAID_KILL) sfx_from_at(SFX_HOWL, 255, r->x, r->z, 1500);
			if (r->state == RAID_LEAVES) sfx_from_at(SFX_HOWL, 230, r->x, r->z, 1700), puff(r->x, FX(0.3), r->z, ICON_PUFF, 9);
			if (r->state == RAID_DIES || r->state == RAID_LEAVES) shift.loose = shift.event == EVENT_RAID ? shift.loose : 0;
			if (r->state == RAID_DIES) {
				if (frame - screamed > 40) sfx_from_at(SFX_MALTIGI_DIES, 255, r->x, r->z, 1024), screamed = frame;
				puff(r->x, FX(1.2), r->z, was[i] == RAID_FROZEN ? ICON_DROP : ICON_CRUMB, 9);
			}
			was[i] = r->state;
		}
		if (!r->state) continue;
		if (r->state == RAID_DIES && r->time == FALL_TIME) sfx_from(SFX_THUD, 255, r->x, r->z);
		if (r->state == RAID_DIES && r->time == DIE_TIME - 4) puff(r->x, FX(0.4), r->z, ICON_PUFF, 9);
		r->speed = length2(r->x - last_x[i], r->z - last_z[i]);
		last_x[i] = r->x, last_z[i] = r->z;
		if (r->speed > FX(1)) r->speed = 0;
		int step = r->stride / (TURN / 2);
		r->stride += r->speed * 6;
		if (r->stride / (TURN / 2) != step) sfx_from_at(SFX_STEP, 210, r->x, r->z, rnd_in(700, 820));
		if (r->state == RAID_HUNT && (frame + i * 197) % 590 == 0) sfx_from_at(SFX_HOWL, 200, r->x, r->z, 1300 + i * 90);
	}
}

// ------------------------------------------------------------------ drawing
static void spike(fx x0, fx y0, fx x1, fx y1, fx x2, fx y2, u16 colour) {	// a flat three-cornered tuft of hair
	const fx at[4][3] = {{x0, y0, -FX(0.05)}, {x1, y1, -FX(0.05)}, {x2, y2, -FX(0.12)}, {x2, y2, -FX(0.12)}};
	view_quad(TEX_NONE, at, NULL, colour, 31);
}

static void maltigi_draw(const Raider *r, int who) {
	int room = room_at(r->x, r->z);
	if (!sees(room)) return;
	bool ice = r->state == RAID_FROZEN, chase = r->state == RAID_HUNT || r->state == RAID_KILL;
	#define TINT(c) lit(ice ? RGB15(((c) & 31) / 3 + 5, ((c) >> 5 & 31) / 2 + 12, ((c) >> 10 & 31) / 3 + 21) : (c), room, r->x, r->z)
	u16 plain = TINT(WHITE), gold = TINT(RGB15(28, 18, 4)), dark = TINT(RGB15(5, 3, 2)), hair = TINT(RGB15(4, 2, 1));
	bool crawls = slot_visitor(r);			// out of the slot machine: small, flat and headfirst to begin with
	fx rise = mini(ONE, r->time * ONE / RISE_TIME), sink = crawls ? 0 : r->state == RAID_RISE ? ONE - rise : r->state == RAID_LEAVES ? rise : 0, down = r->state == RAID_DIES ? mini(ONE, r->time * ONE / FALL_TIME) : 0;
	fx swing = ice ? 0 : wave(r->stride) / 5, bob = r->speed > 40 ? absi(wave(r->stride)) / 22 : 0;
	fx floor = floor_at(r->x, r->z, false);
	bool whole = !view_full && length2(r->x - cam.x, r->z - cam.z) < FX(10);
	int shake = r->state == RAID_KILL && r->time < 60 ? rnd_in(-90, 90) : 0, sway = ice ? 0 : wave(r->stride) / 14;
	down = fmul(down, down);			// faster and faster, till he is flat on his back
	if (!sink && !floor && !crawls) view_shadow(r->x, r->z, FX(0.6), 14);
	view_push(r->x + shake, floor + bob - fmul(sink, FX(2.3)) + fmul(down, FX(0.26)), r->z, r->heading + sway, FX(1.12));
	if (crawls) {
		fx in = ONE - rise, size = ease(FX(0.30), ONE, rise);
		glTranslatef32(0, fmul(in, FX(0.30)), -fmul(in, FX(0.95)));
		glRotateXi(fmul(in, TURN / 5));
		glScalef32(size, size, size);
	}
	if (down) glRotateXi(-fmul(down, TURN / 4));
	for (int k = -1; k < 2; k += 2) {
		fx x = k * FX(0.12), z = k * swing;
		const Block leg = {x - FX(0.08), 0, z - FX(0.09), x + FX(0.08), FX(0.50), z + FX(0.12), 0};
		view_block(&leg, -1, -1, -1, dark, 31);
		if (chase) {					// reaching for you
			fx up = wave(frame * 900 + k * 9000 + who * 5000) / 16;
			const Block arm = {k * FX(0.30) - FX(0.07), FX(0.88) + up, 0, k * FX(0.30) + FX(0.07), FX(1.02) + up, FX(0.70), 0};
			const Block claw = {k * FX(0.29) - FX(0.10), FX(0.84) + up, FX(0.68), k * FX(0.29) + FX(0.10), FX(1.06) + up, FX(0.90), FX(0.04)};
			view_block(&arm, PROP_MALT_ARM, PROP_MALT_ARM, PROP_MALT_ARM, plain, 31);
			if (whole) view_block(&claw, PROP_MALT_ARM, PROP_MALT_ARM, PROP_MALT_ARM, plain, 31);
		} else {					// both hands to his cheeks
			const Block arm = {k * FX(0.37) - FX(0.07), FX(0.62), -FX(0.05), k * FX(0.37) + FX(0.07), FX(1.52), FX(0.17), FX(0.02)};
			view_block(&arm, PROP_MALT_ARM, PROP_MALT_ARM, -1, plain, 31);
		}
		const fx s = k * ONE;
		spike(fmul(s, FX(0.24)), FX(1.66), fmul(s, FX(0.24)), FX(1.44), fmul(s, FX(0.62)), FX(1.86), hair);
		if (whole) spike(fmul(s, FX(0.24)), FX(1.52), fmul(s, FX(0.24)), FX(1.26), fmul(s, FX(0.68)), FX(1.56), hair);
		spike(fmul(s, FX(0.24)), FX(1.36), fmul(s, FX(0.24)), FX(1.12), fmul(s, FX(0.60)), FX(1.24), hair);
	}
	const Block coat = {-FX(0.30), FX(0.42), -FX(0.19), FX(0.30), FX(1.02), FX(0.19), FX(0.07)};
	const Block head = {-FX(0.27), FX(0.92), -FX(0.24), FX(0.27), FX(1.70), FX(0.24), FX(0.035)};
	const Block fez = {-FX(0.215), FX(1.66), -FX(0.20), FX(0.215), FX(2.00), FX(0.20), FX(0.035)};
	const Block tassel = {-FX(0.25), FX(1.76), FX(0.02), -FX(0.20), FX(1.98), FX(0.08), 0};
	view_block(&coat, -1, -1, -1, dark, 31);
	view_block(&head, -1, -1, -1, gold, 31);
	static const fx face[4][3] = {{-FX(0.235), FX(1.70), FX(0.212)}, {-FX(0.27), FX(0.92), FX(0.247)}, {FX(0.27), FX(0.92), FX(0.247)}, {FX(0.235), FX(1.70), FX(0.212)}};
	view_prop(PROP_MALT_FACE, face, plain);
	view_block(&fez, PROP_MALT_FEZ, PROP_MALT_FEZ, PROP_MALT_FEZ, plain, 31);
	if (whole) view_block(&tassel, -1, -1, -1, plain, 31);
	// The nose: four sides meeting at a point.
	static const fx rim[4][3] = {{0, FX(1.48), FX(0.23)}, {-FX(0.15), FX(1.24), FX(0.24)}, {0, FX(1.12), FX(0.24)}, {FX(0.15), FX(1.24), FX(0.24)}};
	static const u16 shades[4] = {RGB15(31, 27, 11), RGB15(24, 16, 3), RGB15(22, 14, 3), RGB15(30, 24, 8)};
	for (int i = 0; i < 4; i++) {
		const fx *a = rim[i], *b = rim[(i + 1) % 4];
		const fx at[4][3] = {{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {0, FX(1.25), FX(0.60)}, {0, FX(1.25), FX(0.60)}};
		view_quad(TEX_NONE, at, NULL, TINT(shades[i]), 31);
	}
	fx loll = ice ? 0 : wave(frame * 700 + who * 8000) / 20;
	const fx tongue[4][3] = {{-FX(0.09), FX(1.04), FX(0.25)}, {-FX(0.13) + loll, FX(0.74), FX(0.46)}, {FX(0.13) + loll, FX(0.74), FX(0.46)}, {FX(0.09), FX(1.04), FX(0.25)}};
	view_quad(TEX_NONE, tongue, NULL, TINT(RGB15(31, 15, 15)), 31);
	view_pop();
	if (ice) {						// in a block of it
		const Block block = {-FX(0.48), 0, -FX(0.42), FX(0.48), FX(2.2), FX(0.62), FX(0.03)};
		view_push(r->x, floor, r->z, r->heading, FX(1.05));
		view_block(&block, PROP_ICE, PROP_ICE, PROP_ICE, lit(WHITE, room, r->x, r->z), 11);
		view_pop();
	} else if (!sink && !down) {				// eyes that shine in the dark
		fx s = wave(r->heading), c = cosine(r->heading), y = floor + bob + FX(1.60);
		for (int k = -1; k < 2; k += 2) view_glow(r->x + fmul(s, FX(0.34)) + fmul(c, k * FX(0.135)), y, r->z - fmul(c, FX(0.34)) + fmul(s, k * FX(0.135)), FX(0.17), RGB15(31, 21, 18), 17);
	}
	#undef TINT
}

void raid_draw(void) {
	for (int i = 0; i < RAIDERS; i++) if (shift.raiders[i].state) maltigi_draw(&shift.raiders[i], i);
}
