// Drawing the shift: the facility and everything loose in it.
#include "scene.h"
#include "online.h"
#include "view.h"
#include "wega.h"

#define PUFFS 32

#define TILES 14

static struct { fx x, y, z, vx, vy, vz; u8 icon, life; } puffs[PUFFS];
static struct { fx x, y, z, vy; int turn, life; } tiles[TILES];		// bits of the ceiling

void puff(fx x, fx y, fx z, int icon, int count) {
	for (int i = 0; i < PUFFS && count; i++) {
		if (puffs[i].life) continue;
		puffs[i].x = x, puffs[i].y = y, puffs[i].z = z;
		puffs[i].vx = rnd_in(-110, 110), puffs[i].vy = rnd_in(20, 190), puffs[i].vz = rnd_in(-110, 110);
		puffs[i].icon = icon;
		puffs[i].life = rnd_in(24, 44);
		count--;
	}
}

void debris(fx x, fx z, int count) {
	for (int i = 0; i < TILES && count; i++) {
		if (tiles[i].life) continue;
		tiles[i].x = clampi(x + rnd_in(-FX(2.2), FX(2.2)), FX(-10.6), FX(10.6)), tiles[i].z = clampi(z + rnd_in(-FX(2.2), FX(2.2)), FX(-6.4), FX(6.4));
		tiles[i].y = FX(7.5), tiles[i].vy = -rnd_in(0, 120), tiles[i].turn = rnd_to(TURN);
		tiles[i].life = rnd_in(150, 260);
		count--;
	}
}

// It is cold in there: you can see everybody's breath.
static bool freezing(fx x, fx z) {
	int room = room_at(x, z);
	return room == ROOM_FREEZER || room == ROOM_ICEWAY || room == ROOM_DRAIN || room == ROOM_FEEDER;
}

static void breathe(fx x, fx y, fx z, int yaw, int time) {
	if (time > 44) return;
	const fx out = FX(0.3) + time * 70;
	view_glow(x + fmul(wave(yaw), out), y + time * 24, z - fmul(cosine(yaw), out), FX(0.07) + time * 34, WHITE, 11 * (44 - time) / 44);
}

static void breath(void) {
	if (!player.up && !player.killed && !player.grabbed && freezing(player.x, player.z)) breathe(cam.x, cam.y - FX(0.24), cam.z, cam.yaw, frame % 130);
	if (online) for (int i = 0; i < PEOPLE; i++) {
		const Person *p = &people[i];
		if (p->used && p->seen && !(p->flags & (PERSON_SEWER | PERSON_EATEN | PERSON_UP)) && freezing(p->x, p->z) && sees(room_at(p->x, p->z))) breathe(p->x, FX(1.62), p->z, p->yaw, (frame + i * 37) % 130);
	}
}

void scene_reset(void) {
	memset(puffs, 0, sizeof(puffs));
	memset(tiles, 0, sizeof(tiles));
}

static void lighting(void) {
	torch = shift.dark || player.sewer;
	if (player.sewer) {
		return;
	}
	#define BEAT(fast, down) (progress.calm ? 2048 >> (down) : absi(wave(frame / 4 * 4 * (fast))) >> (down))
	if (shift.dark) light_all(11 + BEAT(130, 10), 3, 3);		// only the red emergency lamps
	else if (shift.event == EVENT_ATTACK || shift.happy < CRITICAL) {
		int beat = 6 + BEAT(260, 8);
		light_all(28 + beat / 2, 14 + beat / 4, 14 + beat / 4);
	} else if (shift.event == EVENT_RAID) {
		int beat = BEAT(190, 9);
		light_all(26 + beat, 25 + beat / 2, 15);
	} else light_all(32, 32, 32);
	#undef BEAT
}

// ------------------------------------------------------------ crates and food
static void drum_draw(const Crate *c, int room) {
	const Part *side = &prop_parts[PROP_WATER_DRUM], *top = &prop_parts[PROP_LID];
	const fx r = FX(0.40), high = FX(1.0);
	u16 colour = lit(WHITE, room, c->x, c->z);
	fx rim[9][2];
	view_push(c->x, c->y, c->z, c->heading, ONE);
	for (int i = 0; i < 9; i++) rim[i][0] = fmul(wave(i * TURN / 8), r), rim[i][1] = fmul(cosine(i * TURN / 8), r);
	for (int i = 0; i < 8; i++) {
		int u = side->x + i % 4 * 16, k = 22 + absi(i - 4) * 2;
		const fx at[4][3] = {{rim[i][0], high, rim[i][1]}, {rim[i][0], 0, rim[i][1]}, {rim[i + 1][0], 0, rim[i + 1][1]}, {rim[i + 1][0], high, rim[i + 1][1]}};
		const s16 uv[4][2] = {{u, side->y}, {u, side->y + side->h}, {u + 16, side->y + side->h}, {u + 16, side->y}};
		u16 shade = RGB15((colour & 31) * k >> 5, (colour >> 5 & 31) * k >> 5, (colour >> 10 & 31) * k >> 5);
		view_quad(TEX_PROPS, at, uv, shade, 31);
	}
	for (int i = 0; i < 6; i += 2) {
		static const u8 fan[3][4] = {{0, 1, 2, 3}, {0, 3, 4, 7}, {4, 5, 6, 7}};
		fx at[4][3];
		s16 uv[4][2];
		for (int k = 0; k < 4; k++) {
			const fx *p = rim[fan[i / 2][k]];
			at[k][0] = p[0], at[k][1] = high, at[k][2] = p[1];
			uv[k][0] = top->x + 8 + (p[0] * 20 >> 12), uv[k][1] = top->y + 8 + (p[1] * 20 >> 12);
		}
		view_quad(TEX_PROPS, at, uv, colour, 31);
	}
	view_pop();
}

static void crates_draw(void) {
	for (int i = 0; i < CRATES; i++) {
		const Crate *c = &shift.crates[i];
		if (c->state == CRATE_NONE) continue;
		int room = room_at(c->x, c->z);
		if (!sees(room)) continue;
		if (c->kind == WATER) drum_draw(c, room);
		else {
			const fx h = CRATE_HALF;
			const Block b = {-h, 0, -h, h, h * 2, h, 0};
			view_push(c->x, c->y, c->z, c->heading, ONE);
			view_block(&b, PROP_CRATE_FOOD, PROP_CRATE_FOOD, PROP_CRATE_TOP, lit(WHITE, room, c->x, c->z), 31);
			view_pop();
		}
		if (c->state == CRATE_REST) view_shadow(c->x, c->z, FX(0.85), 12);
	}
}

void meal_draw(int kind, fx x, fx y, fx z, int heading, fx size, int room) {
	typedef struct { Block b; u16 colour; u8 meal, shape; } Piece;
	#define P(m, s, x0, y0, z0, x1, y1, z1, t, r, g, bl) {{FX(x0), FX(y0), FX(z0), FX(x1), FX(y1), FX(z1), FX(t)}, RGB15(r, g, bl), MEAL_##m, SHAPE_##s}
	static const Piece pieces[] = {				// all of a meal's pieces together
		P(BURGER, DRUM, -.18, 0, -.18, .18, .07, .18, 0, 26, 17, 7), P(BURGER, DRUM, -.20, .07, -.20, .20, .10, .20, 0, 10, 25, 7), P(BURGER, DRUM, -.18, .10, -.18, .18, .16, .18, 0, 13, 6, 3),
		P(BURGER, BOX, -.17, .16, -.17, .17, .18, .17, 0, 31, 24, 5), P(BURGER, DOME, -.18, .18, -.18, .18, .33, .18, .06, 28, 18, 8),
		P(DRUMSTICK, BALL, -.13, 0, -.21, .13, .23, .10, .04, 23, 11, 4), P(DRUMSTICK, ROLL, -.035, .07, .04, .035, .14, .27, 0, 31, 30, 26), P(DRUMSTICK, BALL, -.075, .05, .24, .075, .16, .31, 0, 31, 31, 28),
		P(CAKE, DRUM, -.18, 0, -.18, .18, .11, .18, 0, 30, 21, 13), P(CAKE, DRUM, -.18, .11, -.18, .18, .15, .18, 0, 31, 12, 18), P(CAKE, DRUM, -.18, .15, -.18, .18, .26, .18, 0, 31, 27, 25),
		P(CAKE, BALL, -.045, .25, -.045, .045, .34, .045, .015, 29, 3, 4),
		P(HOTDOG, ROLL, -.11, 0, -.23, -.01, .13, .23, .01, 28, 19, 9), P(HOTDOG, ROLL, .01, 0, -.23, .11, .13, .23, .01, 28, 19, 9), P(HOTDOG, ROLL, -.05, .05, -.27, .05, .16, .27, .015, 27, 8, 4),
		P(HOTDOG, BOX, -.015, .15, -.22, .015, .17, .22, 0, 31, 26, 3),
		P(PIZZA, DRUM, -.22, 0, -.22, .22, .055, .22, .02, 28, 17, 6), P(PIZZA, DRUM, -.18, .05, -.18, .18, .07, .18, 0, 31, 25, 7), P(PIZZA, DRUM, -.12, .065, -.12, -.02, .088, -.02, 0, 27, 6, 4),
		P(PIZZA, DRUM, .03, .065, .02, .13, .088, .12, 0, 27, 6, 4), P(PIZZA, DRUM, -.12, .065, .04, -.03, .088, .13, 0, 27, 6, 4),
		P(DONUT, RING, -.19, 0, -.19, .19, .12, .19, 0, 27, 17, 8), P(DONUT, RING, -.18, .04, -.18, .18, .145, .18, 0, 31, 13, 21),
		P(TACO, ROLL, -.075, 0, -.20, .075, .15, .20, .02, 30, 22, 7), P(TACO, ROLL, -.05, .08, -.18, .05, .19, .18, 0, 11, 25, 7), P(TACO, ROLL, -.03, .13, -.16, .03, .20, .16, 0, 27, 6, 4),
		P(SUSHI, DRUM, -.13, 0, -.13, .13, .17, .13, 0, 3, 6, 5), P(SUSHI, DRUM, -.115, .16, -.115, .115, .18, .115, 0, 31, 31, 29), P(SUSHI, DRUM, -.055, .17, -.055, .055, .195, .055, 0, 31, 15, 8),
		P(SUNDAE, DRUM, -.05, 0, -.05, .05, .05, .05, 0, 20, 26, 30), P(SUNDAE, DRUM, -.13, .05, -.13, .13, .15, .13, 0, 20, 26, 30), P(SUNDAE, BALL, -.13, .09, -.13, .13, .32, .13, .04, 31, 29, 22),
		P(SUNDAE, DOME, -.10, .23, -.10, .10, .33, .10, .03, 12, 6, 3), P(SUNDAE, BALL, -.035, .31, -.035, .035, .38, .035, 0, 29, 3, 4),
		P(FRIES, BOX, -.11, 0, -.07, .11, .17, .07, 0, 27, 4, 4), P(FRIES, BOX, -.10, .10, -.05, -.05, .31, 0, 0, 31, 26, 8), P(FRIES, BOX, -.03, .10, -.04, .02, .35, .01, 0, 31, 25, 7),
		P(FRIES, BOX, .05, .10, -.05, .10, .30, 0, 0, 31, 26, 8), P(FRIES, BOX, 0, .10, 0, .05, .27, .05, 0, 30, 23, 6), P(FRIES, BOX, -.08, .10, .01, -.03, .28, .06, 0, 30, 23, 6),
		P(MELON, BALL, -.19, 0, -.24, .19, .34, .24, .06, 7, 19, 6), P(MELON, BALL, -.05, -.007, -.247, .05, .347, .247, .01, 17, 27, 11),
#ifdef PORT						// where it is round there is room for more stripes
		P(MELON, BALL, -.15, .018, -.215, -.07, .322, .215, 0, 17, 27, 11), P(MELON, BALL, .07, .018, -.215, .15, .322, .215, 0, 17, 27, 11),
#endif
	 P(MELON, ROLL, -.012, .325, -.05, .012, .35, .05, 0, 18, 13, 6),
		P(STEAK, BALL, -.18, 0, -.24, .18, .10, .20, .02, 18, 7, 4), P(STEAK, BALL, -.14, .06, -.19, .14, .115, .14, 0, 23, 10, 7), P(STEAK, ROLL, -.03, .05, .12, .03, .11, .29, 0, 31, 30, 26),
		P(FISH, BALL, -.07, 0, -.22, .07, .18, .15, .02, 14, 21, 28), P(FISH, BOX, -.02, .02, .13, .02, .20, .24, .01, 10, 16, 25), P(FISH, BALL, -.085, .10, -.17, -.05, .135, -.135, 0, 31, 31, 31), P(FISH, BALL, .05, .10, -.17, .085, .135, -.135, 0, 31, 31, 31),
		P(CHEESE, BOX, -.17, 0, -.12, .17, .19, .12, 0, 31, 25, 5), P(CHEESE, BALL, -.12, .165, -.06, -.02, .20, .04, 0, 26, 18, 2), P(CHEESE, BALL, .05, .17, -.02, .13, .20, .06, 0, 26, 18, 2),
		P(APPLE, BALL, -.14, 0, -.14, .14, .26, .14, .03, 29, 4, 4), P(APPLE, ROLL, -.012, .24, -.012, .012, .33, .012, 0, 13, 8, 4), P(APPLE, BALL, .01, .27, -.03, .10, .30, .03, 0, 10, 24, 6),
		P(PANCAKES, DRUM, -.19, 0, -.19, .19, .05, .19, 0, 28, 18, 8), P(PANCAKES, DRUM, -.185, .055, -.185, .185, .105, .185, 0, 29, 19, 8), P(PANCAKES, DRUM, -.19, .11, -.19, .19, .16, .19, 0, 28, 18, 8),
		P(PANCAKES, DRUM, -.12, .157, -.12, .12, .17, .12, 0, 23, 11, 2), P(PANCAKES, BOX, -.045, .165, -.045, .045, .20, .045, 0, 31, 30, 15),
	};
	#undef P
	view_push(x, y, z, heading, size);
	if (kind == ICE) {
		static const Block b = {FX(-.15), 0, FX(-.15), FX(.15), FX(.30), FX(.15), FX(.01)};
		view_block(&b, PROP_ICE, PROP_ICE, PROP_ICE, lit(WHITE, room, x, z), 31);
	} else for (u32 i = 0; i < sizeof(pieces) / sizeof(*pieces); i++)
		if (pieces[i].meal == kind) view_shape(&pieces[i].b, pieces[i].shape, lit(pieces[i].colour, room, x, z));
	view_pop();
}

static void items_draw(void) {
#if ICY == 5						// all there is, side by side
	for (int i = 0; i <= MEALS; i++) {
		const fx out = FX(1.9), side = (i % 6) * FX(0.52) - FX(1.3), s = wave(cam.yaw), c = cosine(cam.yaw);
		meal_draw(i, cam.x + fmul(s, out) + fmul(c, side), cam.y + FX(0.32) - (i / 6) * FX(0.52), cam.z - fmul(c, out) + fmul(s, side), cam.yaw + TURN / 2 + DEG(25), FX(1.2), player.room);
	}
#endif
	for (int i = 0; i < ITEMS; i++) {
		const Item *t = &shift.items[i];
		if (!t->state) continue;
		int room = t->state == ITEM_TONGUE ? ROOM_PEN : room_at(t->x, t->z), spin = i * 2300;
		if (!sees(room) && !(t->state == ITEM_TONGUE && sees(ROOM_HALL))) continue;
		if (t->state == ITEM_TONGUE) room = ROOM_HALL;
		if (t->state == ITEM_FLYING) spin = t->time * 900;
		if (t->state != ITEM_TONGUE && t->y < FX(2) && !floor_at(t->x, t->z, false)) view_shadow(t->x, t->z, FX(0.34), 13 - clampi(t->y / 700, 0, 9));
		meal_draw(t->kind, t->x, t->y, t->z, spin, FX(1.15), room);
	}
}

// ------------------------------------------------------------- his tongue
#define LINKS 16

static void tongue_draw(void) {
	if (shift.tongue < FX(0.04) || !(sees(ROOM_HALL) || sees(ROOM_PEN))) return;
	u16 colour = lit(WHITE, ROOM_HALL, FX(9), 0), under = lit(RGB15(4, 11, 20), ROOM_HALL, FX(9), 0);
	fx at[LINKS + 1][3], half[LINKS + 1];
	for (int i = 0; i <= LINKS; i++) half[i] = tongue_at(i * ONE / LINKS, &at[i][0], &at[i][1], &at[i][2]);
	for (int i = 0; i < LINKS; i++) {
		const fx *a = at[i], *b = at[i + 1];
		s16 v = i * 24, w = v + 24;
		for (int side = -1; side < 2; side += 2) {
			fx aw = half[i] * side, bw = half[i + 1] * side, ae = half[i] / 5, be = half[i + 1] / 5;
			const fx top[4][3] = {{a[0], a[1], a[2]}, {a[0], a[1] - ae, a[2] + aw}, {b[0], b[1] - be, b[2] + bw}, {b[0], b[1], b[2]}};
			const s16 uv[4][2] = {{16, v}, {16 + side * 16, v}, {16 + side * 16, w}, {16, w}};
			const fx edge[4][3] = {{a[0], a[1] - ae, a[2] + aw}, {a[0], a[1] - ae * 2 - FX(0.02), a[2] + aw * 3 / 4}, {b[0], b[1] - be * 2 - FX(0.02), b[2] + bw * 3 / 4}, {b[0], b[1] - be, b[2] + bw}};
			view_quad(TEX_TONGUE, top, uv, colour, 31);
			view_quad(TEX_NONE, edge, NULL, under, 31);
		}
	}
}

// ------------------------------------------- the rest of him, stretched out behind
#define BENDS 12
#define ROUND 8

static void body_draw(void) {
	if (wega.x > LAIR_X - FX(2.5) || !(sees(ROOM_HALL) || sees(ROOM_PEN))) return;
	fx at[BENDS + 1][ROUND + 1][3];
	fx s = wave(wega.heading), c = cosine(wega.heading), hx = wega.x - fmul(s, FX(0.5)), hz = wega.z + fmul(c, FX(0.5));
	fx mx = FX(11.6);
	for (int i = 0; i <= BENDS; i++) {
		// From his shoulders along the floor, and over the edge into the pit.
		fx k = i * ONE / BENDS, along = mini(ONE, k * 5 / 4), down = maxi(0, k - FX(0.8)) * 5;
		fx sway = fmul(wave(frame * 260 - k * 5), fmul(wave(along * 4), FX(0.5)));
		fx px = ease(hx, mx, along) + fmul(down, FX(4.5)), pz = ease(hz, 0, fmul(along, along)) + fmul(sway, ONE - down), py = FX(0.62) - fmul(fmul(down, down), FX(4.2));
		fx wide = FX(1.12) + wave(frame * 500 - k * 10) / 20;
		int off = shift.lump ? absi(shift.lump * ONE / 80 - k) : ONE;		// something is on its way down
		if (off < FX(0.13)) wide += fmul(cosine(off * 15), FX(0.65));
		int face = heading_to(mx - hx, -hz);
		for (int j = 0; j <= ROUND; j++) {
			fx out = fmul(wave(j * TURN / ROUND), wide), up = fmul(cosine(j * TURN / ROUND), wide);
			at[i][j][0] = px + fmul(cosine(face), out), at[i][j][1] = py + up, at[i][j][2] = pz + fmul(wave(face), out);
		}
	}
	for (int i = 0; i < BENDS; i++)
		for (int j = 0; j < ROUND; j++) {
			if (j == 3 || j == 4) continue;				// flat on the floor
			const fx *a = at[i][j], *b = at[i + 1][j], *e = at[i + 1][j + 1], *d = at[i][j + 1];
			const fx quad[4][3] = {{a[0], a[1], a[2]}, {d[0], d[1], d[2]}, {e[0], e[1], e[2]}, {b[0], b[1], b[2]}};
			int light = 31 - absi(turn_to(0, j * TURN / ROUND + TURN / ROUND / 2)) * 17 / (TURN / 2) - (i & 1) * 3;
			s16 u = j * 16, v = i * 24;
			const s16 uv[4][2] = {{u, v}, {u + 16, v}, {u + 16, v + 24}, {u, v + 24}};
			view_quad(TEX_FLESH, quad, uv, lit(RGB15(25 * light >> 5, 9 * light >> 5, 31 * light >> 5), ROOM_HALL, a[0], a[2]), 31);
		}
}

// What he is thinking of, in a cloud beside his head.
static void thought_draw(void) {
	if (shift.brain != BRAIN_HOME || shift.dark || !sees(ROOM_PEN) || player.grabbed) return;
	static const s8 blobs[7][3] = {{0, 0, 20}, {-15, -2, 15}, {15, -2, 15}, {-8, 9, 15}, {8, 10, 15}, {-9, -9, 14}, {9, -9, 14}};
	fx x, y, z, bob = wave(frame * 150) / 14;
	wega_mouth(&x, &y, &z);
	x -= FX(0.4), y += FX(2.5) + bob, z += FX(3.0);
	view_icon(ICON_PUFF, x, y - FX(1.35), z - FX(1.45), FX(0.22), WHITE, 31);
	view_icon(ICON_PUFF, x, y - FX(1.00), z - FX(1.05), FX(0.32), WHITE, 31);
	for (int i = 0; i < 7; i++) view_icon(ICON_PUFF, x, y + blobs[i][1] * FX(0.055), z + blobs[i][0] * FX(0.06), blobs[i][2] * FX(0.055), WHITE, 31);
	meal_draw(shift.want, x - FX(0.75), y - FX(0.42), z, TURN / 4 + wave(frame * 200) / 3, FX(3.2), ROOM_COUNT);
}

static void lift_draw(void) {
	if (!sees(ROOM_HALL)) return;
	const Block plate = {(LIFT_X0 - LIFT_X1) / 2 + FX(0.05), -FX(0.06), (LIFT_Z0 - LIFT_Z1) / 2 + FX(0.1), (LIFT_X1 - LIFT_X0) / 2 - FX(0.15), FX(0.04), (LIFT_Z1 - LIFT_Z0) / 2, 0};
	view_push((LIFT_X0 + LIFT_X1) / 2, player.lift, (LIFT_Z0 + LIFT_Z1) / 2, TURN / 2, ONE);
	view_block(&plate, -1, -1, -1, lit(RGB15(21, 12, 7), ROOM_HALL, LIFT_X0, LIFT_Z1), 31);
	view_pop();
}

// --------------------------------------------------------- parts that move
static void fans_draw(void) {
	static int turn;
	if (!shift.dark && !shift.cooling_out) turn += has(GEAR_FANS) ? 900 : 480;
	else if (shift.cooling_out && frame % 40 == 0 && sees(ROOM_PEN)) puff(FX(26.6), FX(2.6), frame % 80 ? FX(5.6) : FX(-5.6), ICON_PUFF, 2);
	if (!sees(ROOM_PEN)) return;
	fx s = fmul(wave(turn), FX(1.1)), c = fmul(cosine(turn), FX(1.1)), y = FX(2.85), x = FX(26.82);
	for (int i = -1; i < 2; i += 2) {
		fx z = i * FX(5.6);
		const fx at[4][3] = {{x, y + c - s, z - c - s}, {x, y - c - s, z - c + s}, {x, y - c + s, z + c + s}, {x, y + c + s, z + c - s}};
		view_prop(PROP_FAN, at, lit(WHITE, ROOM_PEN, x, z));
	}
}

static u16 traffic(fx value) {			// green when it is high, red when it is low
	return value > FX(0.55) ? RGB15(8, 28, 10) : value > FX(0.3) ? RGB15(31, 24, 6) : RGB15(31, 7, 5);
}

// A length of belt, rolling towards x1, z1.
static void belt_draw(fx x0, fx z0, fx x1, fx z1, fx wide, int parts, int room, int fast) {
	static int roll;
	static u32 rolled;
	if (rolled != frame && !shift.dark) roll = (roll + 17) & 0xFFF;		// as fast as what lies on it
	rolled = frame;
	const fx y = BELT_HIGH - FX(0.01), dx = (x1 - x0) / parts, dz = (z1 - z0) / parts;
	const fx sx = dx ? 0 : dz > 0 ? wide : -wide, sz = dx ? dx > 0 ? -wide : wide : 0;	// to the left of where it goes
	int step = (absi(dx) + absi(dz)) * 34 >> 12, u = -(roll * fast >> 7);
	for (int i = 0; i < parts; i++) {
		fx ax = x0 + dx * i, az = z0 + dz * i, bx = ax + dx, bz = az + dz;
		const fx at[4][3] = {{ax + sx, y, az + sz}, {ax - sx, y, az - sz}, {bx - sx, y, bz - sz}, {bx + sx, y, bz + sz}};
		const s16 uv[4][2] = {{u + step * i, 0}, {u + step * i, 32}, {u + step * (i + 1), 32}, {u + step * (i + 1), 0}};
		view_quad(TEX_BELT, at, uv, lit(RGB15(25, 25, 25), room, ax, az), 31);
	}
}

// The ice machine's own words, and its button.
static void machine_draw(void) {
	if (!sees(ROOM_ICEWAY) || cam.z > MACHINE_Z || shift.dark) return;
	char text[24];
	bool dry = shift.stock[WATER] < ICE_WATER;
	view_sign(FX(-19.50), FX(2.68), MACHINE_Z - FX(0.03), FX(0.0235), "ICE MACHINE", RGB15(31, 6, 5), -2);
	view_sign(FX(-19.50), FX(2.34), MACHINE_Z - FX(0.03), FX(0.0235), "Water", RGB15(26, 29, 31), -2);
	sniprintf(text, sizeof(text), "%d/%d", shift.stock[WATER], shift.hopper);
	view_sign(FX(-19.50), FX(2.06), MACHINE_Z - FX(0.03), FX(0.034), text, dry ? RGB15(31, 8, 5) : WHITE, -2);
	fx glow = progress.calm ? 0 : wave(frame * 260) / 14;
	view_glow(FX(-19.58), FX(1.24), MACHINE_Z - FX(0.16), FX(0.42) + glow, dry ? RGB15(31, 8, 6) : shift.machine ? RGB15(31, 31, 31) : RGB15(8, 24, 31), 16);
}

static void processor_draw(void) {
	bool busy = false;
	for (int i = 0; i < CRATES && !shift.dark; i++) busy |= shift.crates[i].state == CRATE_RAMP;
	if (sees(ROOM_FEEDER)) belt_draw(INTAKE_X0, INTAKE_Z, INTAKE_X1, INTAKE_Z, FX(0.58), 2, ROOM_FEEDER, 3);
	if (sees(ROOM_WORKS)) belt_draw(FX(-17.4), WORKS_Z, FX(-13.4), WORKS_Z, FX(0.56), 3, ROOM_WORKS, 3);
	machine_draw();
	if (sees(ROOM_CRUSHER)) {
			// a roller all over spikes
		static int turn;
		if (!shift.dark) turn += busy ? 900 : 160;
		const fx y = FX(1.75), z = RAMP_Z1 + FX(1.35), r = FX(0.42), x0 = FX(-5.4), x1 = FX(-2.4);
		for (int i = 0; i < 6; i++) {
			int a = turn + i * TURN / 6, b = a + TURN / 6;
			const fx at[4][3] = {{x1, y + fmul(cosine(a), r), z - fmul(wave(a), r)}, {x1, y + fmul(cosine(b), r), z - fmul(wave(b), r)}, {x0, y + fmul(cosine(b), r), z - fmul(wave(b), r)}, {x0, y + fmul(cosine(a), r), z - fmul(wave(a), r)}};
			int k = 13 + (cosine(a + TURN / 12) + wave(a + TURN / 12)) * 5 / ONE;
			view_quad(TEX_NONE, at, NULL, lit(RGB15(k + 3, k, k + 1), ROOM_CRUSHER, x0, z), 31);
			for (int j = 0; j < 4; j++) {
				fx x = x0 + FX(0.35) + j * FX(0.70) + (i & 1) * FX(0.35), w = FX(0.11), tip = r + FX(0.26);
				if (x > x1 - w) continue;
				const fx spike[4][3] = {{x - w, y + fmul(cosine(a), r), z - fmul(wave(a), r)}, {x + w, y + fmul(cosine(a), r), z - fmul(wave(a), r)}, {x, y + fmul(cosine(a), tip), z - fmul(wave(a), tip)}, {x, y + fmul(cosine(a), tip), z - fmul(wave(a), tip)}};
				view_quad(TEX_NONE, spike, NULL, lit(RGB15(26, 24, 25), ROOM_CRUSHER, x, z), 31);
			}
		}
	}
	if (!sees(ROOM_HALL)) return;
	belt_draw(BELT_X, BELT_Z0 - FX(0.5), BELT_X, BELT_Z1 - FX(0.5), FX(0.65), 4, ROOM_HALL, 1);
	view_glow(RAMP_X, FX(1.5), RAMP_Z1 + FX(0.2), FX(1.3) + (busy ? wave(frame * 700) / 7 : 0), RGB15(31, 5, 4), shift.dark ? 0 : busy ? 12 : 6);
	if (shift.dark) return;
	char text[24];					// how much is left, on the wall over the belt
	int n = stocked(FOOD);
	view_sign(FX(-12.92), FX(4.00), FX(1.72), FX(0.046), "Food Stock", RGB15(31, 31, 30), -1);
	sniprintf(text, sizeof(text), "%d/%d", n, shift.hopper);
	view_sign(FX(-12.92), FX(3.48), FX(0.2) + FX(0.031) * text_width(n ? text : "NONE"), FX(0.062), n ? text : "NONE", n < 10 ? RGB15(31, 8, 5) : WHITE, -1);
}

// Yellow arrows on the floor, from whoever has hold of a crate to where it belongs.
static void trail_draw(void) {
	static fx way[10][2];
	static int points, kind = -1;
	if (player.crate < 0 || player.sewer) {
		kind = -1;
		return;
	}
	const Crate *held = &shift.crates[player.crate];
	bool food = held->kind == FOOD;
	const fx gx = food ? FX(-14.65) : HOLE_X, gz = food ? INTAKE_Z1 : HOLE_Z;
	if (kind != held->kind || frame % 24 == 0) points = way_to(player.x, player.z, food ? NODE_FEEDER : NODE_DRAIN, way, 9), kind = held->kind;
	fx px = player.x, pz = player.z, along = FX(1.3) + (int)(frame * FX(1.1 / 60) % FX(1.3)), left = FX(12);
	fx dx = 0, dz = 0;
	for (int i = 0; i <= points && left > 0; i++) {
		fx tx = i < points ? way[i][0] : gx, tz = i < points ? way[i][1] : gz;
		dx = tx - px, dz = tz - pz;
		fx far = length2(dx, dz);
		if (far < FX(0.1)) continue;
		dx = divf32(dx, far), dz = divf32(dz, far);
		for (; along < far && left > 0; along += FX(1.3), left -= FX(1.3)) {
			fx x = px + fmul(dx, along), z = pz + fmul(dz, along);
			if (length2(x - gx, z - gz) < FX(0.6)) break;
			int room = room_at(x, z);
			if (!sees(room)) continue;
			const fx y = FX(0.06), w = FX(0.42), b = FX(0.30), t = FX(0.26);		// two slanting strokes
			#define SPOT(a, s) x + fmul(dx, a) - fmul(dz, s), y, z + fmul(dz, a) + fmul(dx, s)
			const fx right[4][3] = {{SPOT(t, 0)}, {SPOT(t - b, 0)}, {SPOT(-b, w)}, {SPOT(0, w)}}, left_[4][3] = {{SPOT(t, 0)}, {SPOT(0, -w)}, {SPOT(-b, -w)}, {SPOT(t - b, 0)}};
			#undef SPOT
			view_quad(TEX_NONE, right, NULL, RGB15(31, 27, 3), 31);
			view_quad(TEX_NONE, left_, NULL, RGB15(31, 25, 2), 31);
		}
		along = maxi(0, along - far);
		px = tx, pz = tz;
	}
	if (sees(food ? ROOM_FEEDER : ROOM_DRAIN)) view_icon(ICON_ALERT, gx, FX(1.55) + (progress.calm ? 0 : absi(wave(frame * 380)) / 8), food ? INTAKE_Z : gz, FX(0.24), WHITE, 31);
}

// The dark way behind the wall that the belt takes from the kitchens to the hall.
static void duct_draw(void) {
	const fx x0 = FX(-13.42), xi = FX(-12.92), x1 = FX(-11.56), z0 = FX(-6.24), zi = FX(-4.92), z1 = HATCH_Z - FX(0.02), y0 = BELT_HIGH - FX(0.03), y1 = FX(1.77);
	#define WALL(ax, az, bx, bz, k0, k1) { \
		const fx at[4][3] = {{ax, y1, az}, {ax, y0, az}, {bx, y0, bz}, {bx, y1, bz}}; \
		view_quad(TEX_NONE, at, NULL, RGB15(k0, k0, k0), 31); }
	#define FLAT(ax, az, bx, bz, y, up, k) { \
		const fx at[4][3] = {{ax, y, up ? az : bz}, {ax, y, up ? bz : az}, {bx, y, up ? bz : az}, {bx, y, up ? az : bz}}; \
		view_quad(TEX_NONE, at, NULL, RGB15(k, k, k), 31); }
	WALL(x0, z0, x1, z0, 3, 3)
	WALL(x1, z0, x1, zi, 3, 3)
	WALL(x1, zi, x1, z1, 5, 5)
	WALL(xi, zi, x0, zi, 2, 2)
	WALL(xi, z1, xi, zi, 5, 5)
	FLAT(x0, z0, x1, zi, y1, false, 2)
	FLAT(xi, zi, x1, z1, y1, false, 4)
	FLAT(x0, z0, x1, zi, y0, true, 3)
	#undef WALL
	#undef FLAT
	belt_draw(x0, WORKS_Z, BELT_X, WORKS_Z, FX(0.56), 2, ROOM_COUNT, 3);
	belt_draw(BELT_X, WORKS_Z, BELT_X, z1, FX(0.60), 2, ROOM_COUNT, 3);
}


// Snow comes down all through the hall, round whoever is looking.
static void snow_draw(void) {
	static bool room_for = true;
	room_for = view_corners < (room_for ? 5300 : 4900);
	if (!sees(ROOM_HALL) || !room_for) return;
	const fx across = FX(9);
	for (int i = 0; i < 14; i++) {
		u32 seed = i * 2654435761u;
		int fall = frame * (14 + i % 5 * 3) + (seed >> 9 & 0x7FFF);
		fx x = (seed >> 3 & 0x3FFFF) % across + wave(frame * 60 + i * 5000) / 5, z = (seed >> 13) % across, y = FX(6.6) - fall % FX(6.6);
		x = cam.x - across / 2 + (((x - cam.x + across / 2) % across + across) % across);		// the same few flakes everywhere
		z = cam.z - across / 2 + (((z - cam.z + across / 2) % across + across) % across);
		if (x < FX(-12.8) || x > FX(10.8) || absi(z) > FX(6.8)) continue;
		view_glow(x, y, z, FX(0.055), WHITE, 24);
	}
}

// Who has fed him the most, on the boards here and there: ever, and in this facility right now.
static const Board hung[BOARDS] = {BOARD_LIST};
static void boards_draw(void) {
	if (shift.dark) return;
	Score mine = {.fed = shift.fed};
	if (!online) strcpy(mine.name, *progress.name ? progress.name : "You");
	for (int i = 0; i < BOARDS; i++) {
		const Board *b = &hung[i];
		const int dx = b->run / 2, dz = b->run & 1 ? b->run : 0;
		const fx away = length2(b->x + b->wide * dx / 2 - cam.x, b->z + b->wide * dz / 2 - cam.z);
#ifdef PORT
		if (away > FX(16) || !sees(b->room)) continue;
#else
		if (away > FX(6.5) || !sees(b->room)) continue;
#endif
		const int which = b->room == ROOM_HALL ? i & 1 : frame / (8 * SECOND) & 1;
		const Score *s = scores[which];
		if (!online && which) s = &mine;
		const fx step = b->tall * 5 / 46, size = mini(step / 10, b->wide / 104), edge = b->wide * 5 / 64;
		const char *head = which ? "In here now" : "All time";
		const fx in = (b->wide - size * text_width(head)) / 2;
		view_sign(b->x + in * dx, b->y - b->tall * 13 / 46, b->z + in * dz, size, head, RGB15(18, 21, 24), b->run);
		for (int k = 0; k < (s == &mine ? 1 : 5); k++) {
			char text[24];
			const fx y = b->y - b->tall * 18 / 46 - step * k;
			const u16 colour = s[k].fed && score_mine(&s[k]) ? RGB15(31, 25, 6) : k ? RGB15(25, 27, 28) : WHITE;
			if (!s[k].fed) {
				const char *none = k ? NULL : which ? "Nobody has fed him yet" : online ? "Nobody yet" : "Play online to get on here";
				const fx fine = none ? mini(size, b->wide * 9 / 10 / text_width(none)) : 0;
				if (none) view_sign(b->x + edge * dx, y, b->z + edge * dz, fine, none, RGB15(20, 22, 24), b->run);
				break;
			}
			sniprintf(text, sizeof(text), "%d %s", k + 1, s[k].name);
			view_sign(b->x + edge * dx, y, b->z + edge * dz, size, text, colour, b->run);
			sniprintf(text, sizeof(text), s[k].fed < 100000 ? "%lu" : "%luk", (unsigned long)(s[k].fed < 100000 ? s[k].fed : s[k].fed / 1000));
			const fx far = b->wide - edge - size * text_width(text);
			view_sign(b->x + far * dx, y, b->z + far * dz, size, text, colour, b->run);
		}
	}
}

// What the screens in the observation room are showing. run says which wall, as in view_sign.
static void bar_draw(fx x, fx y, fx z, fx long_, fx tall, fx value, u16 colour, int run) {
	int dx = run / 2, dz = run & 1 ? run : 0;
	fx wide = fmul(long_, clampi(value, 0, ONE));
	const fx back[4][3] = {{x, y, z}, {x, y - tall, z}, {x + long_ * dx, y - tall, z + long_ * dz}, {x + long_ * dx, y, z + long_ * dz}};
	const fx nx = dz * 60, nz = dx * 60;		// a little nearer to whoever is reading it
	const fx bar[4][3] = {{x - nx, y, z + nz}, {x - nx, y - tall, z + nz}, {x + wide * dx - nx, y - tall, z + wide * dz + nz}, {x + wide * dx - nx, y, z + wide * dz + nz}};
	view_quad(TEX_NONE, back, NULL, RGB15(5, 6, 6), 31);
	if (wide > 40) view_quad(TEX_NONE, bar, NULL, colour, 31);
}

static void monitors_draw(void) {
	if (!sees(ROOM_CONTROL) || shift.dark) return;
	char text[24];
	const u16 plain = RGB15(26, 29, 28);
	fx happy = shift.happy / 100, hunger = shift.hunger / 100;
	if (cam.z > FX(8.1)) {
		view_sign(FX(5.15), FX(7.54), FX(8.12), FX(0.026), "SATISFACTION", plain, 2);
		sniprintf(text, sizeof(text), "%d%%", (int)(shift.happy >> 12));
		view_sign(FX(8.10), FX(7.54), FX(8.12), FX(0.026), text, traffic(happy), 2);
		bar_draw(FX(5.15), FX(7.24), FX(8.12), FX(3.70), FX(0.17), happy, traffic(happy), 2);
		const fx y = UPSTAIRS + FX(1.90), x = FX(10.84), z = FX(7.72);
		view_sign(x, y, z, FX(0.021), "HUNGER", plain, 2);
		bar_draw(x, y - FX(0.21), z, FX(1.42), FX(0.12), hunger, traffic(ONE - hunger), 2);
		for (int k = 0; k < 2; k++) {
			sniprintf(text, sizeof(text), "%s %d", k ? "WATER" : "FOOD", stocked(k));
			view_sign(x, y - FX(0.40) - k * FX(0.33), z, FX(0.019), text, plain, 2);
			bar_draw(x, y - FX(0.59) - k * FX(0.33), z, FX(1.42), FX(0.09), stocked(k) * ONE / shift.hopper, k ? RGB15(8, 20, 31) : RGB15(31, 18, 6), 2);
		}
		// His temperature: a tall strip from blue to red, and a mark that slides up it.
		static const u16 tones[6] = {RGB15(8, 12, 31), RGB15(6, 24, 30), RGB15(8, 28, 10), RGB15(28, 28, 6), RGB15(31, 17, 4), RGB15(31, 5, 4)};
		const fx low = UPSTAIRS + FX(1.0), step = FX(0.27), left = FX(12.95);
		for (int i = 0; i < 6; i++) {
			const fx at[4][3] = {{left, low + step * (i + 1), z}, {left, low + step * i, z}, {left + FX(0.24), low + step * i, z}, {left + FX(0.24), low + step * (i + 1), z}};
			view_quad(TEX_NONE, at, NULL, tones[i], 31);
		}
		fx mark = low + fmul(step * 6, clampi(shift.heat / 50, 0, ONE));
		const fx arrow[4][3] = {{FX(12.74), mark + FX(0.08), z + 40}, {FX(12.74), mark - FX(0.08), z + 40}, {left + FX(0.02), mark, z + 40}, {left + FX(0.02), mark, z + 40}};
		view_quad(TEX_NONE, arrow, NULL, WHITE, 31);
		sniprintf(text, sizeof(text), "%dC", (int)(shift.heat >> 12));
		view_sign(FX(12.78), FX(7.16), z, FX(0.022), text, wega.heat ? RGB15(31, 7, 5) : WHITE, 2);
	}
	const fx x = FX(2.10), y = UPSTAIRS + FX(1.90);
	view_sign(x, y, FX(11.24), FX(0.019), "Power Stability", plain, -1);
	bar_draw(x, y - FX(0.26), FX(11.22), FX(1.44), FX(0.24), shift.event ? ONE / 3 : ONE - shift.chance * ONE / 300, RGB15(8, 28, 10), -1);
	view_sign(x, y, FX(13.09), FX(0.019), "Event Possibility", plain, -1);
	sniprintf(text, sizeof(text), "%d%%", shift.chance);
	view_sign(x, y - FX(0.24), FX(12.68), FX(0.040), shift.event ? "NOW" : text, traffic(shift.event ? 0 : ONE - shift.chance * ONE / 70), -1);
	if (cam.z < FX(13.9)) {
		view_sign(FX(5.86), UPSTAIRS + FX(2.14), FX(13.92), FX(0.019), "Food Stock", WHITE, -2);
		sniprintf(text, sizeof(text), "%d/%d", stocked(FOOD), shift.hopper);
		view_sign(FX(5.80), UPSTAIRS + FX(1.80), FX(13.92), FX(0.030), text, WHITE, -2);
	}
}

// Seen from below, the rooms upstairs are just lit windows.
static void windows_draw(void) {
	for (int i = 0; i < DOOR_COUNT; i++) {
		const Door *d = &doors[i];
		if (!d->window || room_plan[d->a].up == room_plan[d->b].up) continue;
		int below = room_plan[d->a].up ? d->b : d->a, above = d->a + d->b - below;
		if (!sees(below) || sees(above)) continue;
		fx at = below == d->a ? d->line + WALL_THICK - 40 : d->line + 40;
		if (below == d->a ? cam.z > at : cam.z < at) continue;
		u16 dim = above == ROOM_CONTROL ? RGB15(3, 5, 4) : above == ROOM_CLINIC ? RGB15(19, 18, 15) : RGB15(13, 14, 9);
		fx lamp = d->high - (d->high - d->low) / 4;
		const fx more = FX(0.03), from = d->from - more, to = d->to + more, low = d->low - more, high = d->high + more;	// a little under the frame
		const fx wall[4][3] = {{from, lamp, at}, {from, low, at}, {to, low, at}, {to, lamp, at}}, top[4][3] = {{from, high, at}, {from, lamp, at}, {to, lamp, at}, {to, high, at}};
		view_quad(TEX_NONE, wall, NULL, lit(dim, below, d->from, at), 31);
		view_quad(TEX_NONE, top, NULL, lit(above == ROOM_CONTROL ? RGB15(9, 4, 4) : RGB15(24, 24, 19), below, d->from, at), 31);
	}
}

// Administration's door: two halves that slide apart for whoever may go in.
static void door_draw(void) {
	static int open;				// 0 to 256
	static u32 moved;
	const Door *d = &doors[DOOR_ADMIN];
	const fx mid = (d->from + d->to) / 2, half = (d->to - d->from) / 2, z = d->line + WALL_THICK / 2;
	bool wanted = !player.up && length2(player.x - mid, player.z - z) < (player.z > z ? FX(3) : cleared() ? FX(2.6) : 0);
	if (online) for (int i = 0; i < PEOPLE; i++) wanted |= people[i].used && people[i].y < FX(2) && length2(people[i].x - mid, people[i].z - z) < (people[i].z > z ? FX(2.4) : people[i].level >= ADMIN_LEVEL ? FX(2) : 0);
	for (int i = 0; i < RAIDERS; i++) wanted |= shift.raiders[i].state && length2(shift.raiders[i].x - mid, shift.raiders[i].z - z) < FX(1.6);
	if (frame - moved > 30) open = wanted ? 256 : 0;
	else if (wanted != (open > 128) && (open == 0 || open == 256)) sfx_from_at(SFX_DOOR, 130, mid, z, 1300);
	open = clampi(open + (wanted ? 14 : -14), 0, 256);
	moved = frame;
	if (!sees(ROOM_HALL) && !sees(ROOM_ADMIN)) return;
	bool hall = cam.z < z;
	const int room = hall ? ROOM_HALL : ROOM_ADMIN;
	const fx at = hall ? z - FX(0.05) : z + FX(0.05), left = half * (256 - open) >> 8, top = d->high, low = 0, band = FX(1.05);
	if (left > FX(0.02)) for (int s = -1; s < 2; s += 2) {
		const fx b = mid + s * half, w = s * (half * 32 >> 12), u = s * (half * 32 >> 12) - s * (left * 32 >> 12);
		const fx up[4][3] = {{b, top, at}, {b, band + FX(0.16), at}, {mid + s * (half - left), band + FX(0.16), at}, {mid + s * (half - left), top, at}};
		const fx down[4][3] = {{b, band, at}, {b, low, at}, {mid + s * (half - left), low, at}, {mid + s * (half - left), band, at}};
		const fx stripe[4][3] = {{b, band + FX(0.16), at}, {b, band, at}, {mid + s * (half - left), band, at}, {mid + s * (half - left), band + FX(0.16), at}};
		const s16 uv[4][2] = {{w, 0}, {w, 44}, {u, 44}, {u, 0}}, across[4][2] = {{w * 2, 0}, {w * 2, 8}, {u * 2, 8}, {u * 2, 0}};
		view_quad(TEX_WALL, up, uv, lit(RGB15(20, 23, 24), room, mid, at), 31);
		view_quad(TEX_WALL, down, uv, lit(RGB15(16, 19, 20), room, mid, at), 31);
		view_quad(TEX_HAZARD, stripe, across, lit(RGB15(29, 29, 29), room, mid, at), 31);
	}
	if (hall && !open && !shift.dark) {
		char text[16];
		sniprintf(text, sizeof(text), "LEVEL %d", ADMIN_LEVEL);
		view_sign(mid, FX(1.78), at - FX(0.02), FX(0.017), text, cleared() ? RGB15(8, 31, 10) : RGB15(31, 8, 5), -2);
	}
}

static void pot_draw(void) {				// something is always cooking
	if (!sees(ROOM_KITCHEN)) return;
	const fx x = POT_X, z = POT_Z, r = FX(0.96), s = FX(0.68), y = FX(1.14) + wave(frame * 240) / 60;
	const fx at[3][4][3] = {{{x - s, y, z - s}, {x - r, y, z}, {x - s, y, z + s}, {x, y, z + r}}, {{x - s, y, z - s}, {x, y, z + r}, {x + s, y, z + s}, {x, y, z - r}}, {{x, y, z - r}, {x + s, y, z + s}, {x + r, y, z}, {x + s, y, z - s}}};
	for (int i = 0; i < 3; i++) view_quad(TEX_NONE, at[i], NULL, lit(RGB15(31, 15, 3), ROOM_KITCHEN, x, z), 31);
	view_glow(x, y + FX(0.4), z, FX(1.3) + wave(frame * 500) / 12, RGB15(31, 15, 3), 9);
	if (frame % 34 == 0) puff(x + rnd_in(-FX(0.6), FX(0.6)), y + FX(0.1), z + rnd_in(-FX(0.6), FX(0.6)), ICON_PUFF, 1);
}

static void tiles_draw(void) {
	for (int i = 0; i < TILES; i++) {
		if (!tiles[i].life) continue;
		tiles[i].life--;
		bool falling = tiles[i].y > FX(0.03);
		if (falling) {
			tiles[i].vy -= 9;
			tiles[i].y += tiles[i].vy;
			tiles[i].turn += 350;
			if (tiles[i].y <= FX(0.03)) tiles[i].y = FX(0.03), sfx_from_at(SFX_CRASH, 110, tiles[i].x, tiles[i].z, rnd_in(1000, 1500)), puff(tiles[i].x, FX(0.1), tiles[i].z, ICON_PUFF, 1);
		}
		if (!sees(ROOM_HALL)) continue;
		fx s = fmul(wave(tiles[i].turn), FX(0.55)), c = fmul(cosine(tiles[i].turn), FX(0.55)), tip = falling ? wave(tiles[i].turn * 2) / 6 : 0, x = tiles[i].x, y = tiles[i].y, z = tiles[i].z;
		const fx top[4][3] = {{x - c, y + tip, z - s}, {x - s, y - tip, z + c}, {x + c, y - tip, z + s}, {x + s, y + tip, z - c}}, under[4][3] = {{x + s, y + tip, z - c}, {x + c, y - tip, z + s}, {x - s, y - tip, z + c}, {x - c, y + tip, z - s}};
		u16 colour = lit(RGB15(26, 26, 23), ROOM_HALL, x, z);
		view_quad(TEX_NONE, top, NULL, colour, 31);
		if (falling) view_quad(TEX_NONE, under, NULL, colour, 31);
	}
}

static void puffs_draw(void) {
	for (int i = 0; i < PUFFS; i++) {
		if (!puffs[i].life) continue;
		puffs[i].life--;
		puffs[i].x += puffs[i].vx, puffs[i].y += puffs[i].vy, puffs[i].z += puffs[i].vz;
		puffs[i].vy -= puffs[i].icon == ICON_PUFF ? -1 : 9;
		if (puffs[i].y < 0 && puffs[i].x < EDGE_X) puffs[i].life = 0;
		if (!player.sewer) view_icon(puffs[i].icon, puffs[i].x, puffs[i].y, puffs[i].z, FX(0.18), WHITE, 31);
	}
}

#ifdef PORT
// Lights that move, blink or glow, on consoles that can work them out for every pixel. Only the three
// that matter most where you stand are used.
static struct { fx x, y, z, reach; u16 colour; int much; } glows[24];
static int glow_count;

static void shine(fx x, fx y, fx z, u16 colour, fx reach, int much) {	// much: 0 to 256
	fx far = length2(x - cam.x, z - cam.z);
	much = much * clampi((reach + FX(9) - far) >> 4, 0, 256) >> 8;		// comes and goes gently as you walk
	if (much <= 8 || glow_count == 24) return;
	glows[glow_count].x = x, glows[glow_count].y = y, glows[glow_count].z = z, glows[glow_count].reach = reach, glows[glow_count].much = much;
	glows[glow_count++].colour = RGB15((colour & 31) * much >> 8, (colour >> 5 & 31) * much >> 8, (colour >> 10 & 31) * much >> 8);
}

static void lights_on(void) {
	for (int left = torch ? 2 : 3; left--;) {
		int best = -1;
		for (int i = 0; i < glow_count; i++) if (glows[i].much > 0 && (best < 0 || glows[i].much > glows[best].much)) best = i;
		if (best < 0) break;
		view_light(glows[best].x, glows[best].y, glows[best].z, glows[best].colour, glows[best].reach);
		glows[best].much = 0;
	}
	glow_count = 0;
}

static void lights_place(int room) {
	bool alarm = shift.event == EVENT_ATTACK || shift.happy < CRITICAL;
	int turn = progress.calm ? 0 : frame * 420, flicker = progress.calm ? 220 : 200 + wave(frame * 900) / 160 + rnd_in(-14, 14);
	const RoomPlan *r = &room_plan[room];
	fx mx = (r->x0 + r->x1) / 2, mz = (r->z0 + r->z1) / 2, half = mini(r->x1 - r->x0, r->z1 - r->z0) / 3;
	if (alarm || shift.dark) for (int k = 0; k < (shift.dark ? 1 : 2); k++) {	// red lamps going round under the ceiling
		int a = turn + k * TURN / 2;
		shine(mx + fmul(wave(a), half * (r->x1 - r->x0 > half * 4 ? 2 : 1)), r->high - FX(0.8), mz + fmul(cosine(a), half), RGB15(31, 4, 2), maxi(FX(6), half * 3), shift.dark ? 150 : 256);
	}
	if (shift.event == EVENT_ATTACK && shift.brain != BRAIN_WARNING) shine(wega.x, wega.y + FX(2.6), wega.z, RGB15(31, 27, 12), FX(6), 230);	// his eyes
	for (int i = 0; i < RAIDERS; i++) if (shift.raiders[i].state && shift.raiders[i].state != RAID_DIES) {
		const Raider *m = &shift.raiders[i];
		shine(m->x + fmul(wave(m->heading), FX(0.7)), FX(1.6), m->z - fmul(cosine(m->heading), FX(0.7)), m->state == RAID_FROZEN ? RGB15(9, 22, 31) : RGB15(31, 12, 5), FX(3.4), 200);
	}
	if (!shift.dark) {
		if (sees(ROOM_CRUSHER) || room == ROOM_HALL) shine(RAMP_X, FX(1.6), RAMP_Z0 + FX(1.6), RGB15(31, 7, 3), FX(4), 170);
		if (room == ROOM_ICEWAY || room == ROOM_DRAIN || room == ROOM_FREEZER) shine(FX(-19.58), FX(1.5), MACHINE_Z - FX(0.7), RGB15(8, 22, 31), FX(3.6), 180), shine(HOLE_X, FX(0.7), HOLE_Z, RGB15(6, 20, 31), FX(3.2), 130);
		if (room == ROOM_CONTROL) shine(FX(6.5), UPSTAIRS + FX(1.7), FX(8.6), RGB15(8, 24, 31), FX(3.6), 130);
	}
	if (room == ROOM_KITCHEN) shine(POT_X, FX(1.7), POT_Z, RGB15(31, 15, 4), FX(4), flicker);
	if (room == ROOM_BASEMENT || room == ROOM_GENERATOR) shine(BREAKER_X - FX(0.6), FX(-2), BREAKER_Z, shift.dark ? RGB15(31, 6, 2) : RGB15(31, 18, 5), FX(3.4), shift.dark ? flicker : 150);
	if (player.zapped) shine(cam.x, cam.y, cam.z, RGB15(20, 26, 31), FX(5), rnd_in(60, 256));
	lights_on();
}
#endif

void scene_props(void) {			// shared with the title screen
	windows_draw();
	fans_draw();
	processor_draw();
	tongue_draw();
	wega_draw();
}

#if ICY == 9
#define ICY_SEWER true
#else
#define ICY_SEWER false
#endif

void scene_draw(void) {
	if (player.sewer || ICY_SEWER) {
#ifdef PORT
		sound_room(30, true);
#endif
		sewer_draw();
		return;
	}
	player_camera();
#if ICY == 7 || ICY == 8
	static int turn_no;
	static fx px, pz;
	static int proom = -1, spot = 0;
	if (turn_no++ % 6 == 0) {			// the next place right by a wall
		for (bool found = false; !found;) {
			if (proom < 0 || ++spot >= 10) spot = 0, proom = (proom + 1) % ROOM_COUNT;
			const RoomPlan *p = &room_plan[proom];
			for (int tries = 0; tries < 60 && !found; tries++) {
				const int side = rnd() & 3;
				px = side == 0 ? p->x0 : side == 1 ? p->x1 : rnd_in(p->x0, p->x1), pz = side == 2 ? p->z0 : side == 3 ? p->z1 : rnd_in(p->z0, p->z1);
				for (int k = 0; k < 24 && !found; k++) {
					found = room_of(px, pz, p->up) == proom && px > p->x0 + FX(0.4) && px < p->x1 - FX(0.4) && pz > p->z0 + FX(0.4) && pz < p->z1 - FX(0.4) && (p->up ? stand_upstairs(px, pz, FX(0.42)) : can_stand(px, pz, FX(0.42), false));
					if (!found) px += clampi((p->x0 + p->x1) / 2 - px, -FX(0.06), FX(0.06)), pz += clampi((p->z0 + p->z1) / 2 - pz, -FX(0.06), FX(0.06));
				}
			}
		}
	}
	cam = (Camera){.x = px, .z = pz, .y = floor_at(px, pz, room_plan[proom].up) + FX(1.55), .yaw = (turn_no % 6) * TURN / 6 + spot * 700, .pitch = (turn_no % 3 - 1) * DEG(22), .zoom = ONE};
	lighting();
	view_begin();
	view_rooms(proom);
#if ICY == 8						// everything as in the game: pink is where there is nothing at all
	windows_draw();
	door_draw();
#endif
	return;
#endif
	if (!progress.steady && shift.event == EVENT_ATTACK && shift.brain >= BRAIN_BURST && length2(wega.x - cam.x, wega.z - cam.z) < FX(12)) cam.y += rnd_in(-90, 90), cam.roll += rnd_in(-40, 40);
	if (player.zapped && !progress.steady) cam.x += rnd_in(-200, 200), cam.y += rnd_in(-200, 200);
	if (player.frozen && !progress.steady) cam.roll += rnd_in(-60, 60);
	lighting();
	view_begin();
	// At the top of the lift you are not in a room upstairs any more, but high up in the hall.
	const bool on_lift = player.up && cam.x > LIFT_X0 && cam.x < LIFT_X1 && cam.z > LIFT_Z0 - FX(0.2) && cam.z < LIFT_Z1;
	const int from = on_lift ? ROOM_HALL : room_of(cam.x, cam.z, player.up);
	view_rooms(from);
#ifdef PORT
	const int room = from;
	const RoomPlan *p = &room_plan[room];
	lights_place(room);
	sound_room((p->x1 - p->x0 + p->z1 - p->z0) / 2 / ONE, room != ROOM_SHOP && room != ROOM_LOUNGE && room != ROOM_DOCTOR);
#endif
	windows_draw();
	fans_draw();
	if (player.duct && cam.x > FX(-13.5) && cam.z < HATCH_Z + FX(0.3)) duct_draw();
	door_draw();
	processor_draw();
	trail_draw();
	if (sees(ROOM_HALL) && cam.z < SLOT_Z && !shift.dark) slot_draw();
	crates_draw();
	items_draw();
	tongue_draw();
	if (online) people_draw();
	raid_draw();
	if (player.grabbed < 50) {
		body_draw();
		wega_draw();
		thought_draw();
		lift_draw();
		if (shift.event == EVENT_ATTACK && shift.brain != BRAIN_WARNING) wega_eyes();
	}
	tiles_draw();
	boards_draw();
	monitors_draw();
	pot_draw();
	player_draw();
	snow_draw();
	breath();
	puffs_draw();
}
