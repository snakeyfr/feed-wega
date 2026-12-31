// The way back: down his throat, through his stomach, along the sewer, and up the ladder into the
// red room behind the kitchens' belt.
#include "game.h"
#include "online.h"
#include "view.h"
#include "wega.h"

#define MAP_CELL 17
#define MAP_LEFT 34
#define WADING FX(-0.22)		// the bottom of the channel
#define CLIMB_TIME 250
#define MAP_TOP 22
#define FALL_TIME 165			// as long as the whistle
#define SLIDE_TIME 150
#define TUMBLE 60			// of which this much is still him
#define POOL FX(4.2)			// how far across his stomach is, from the middle
#define DRAIN_WIDE FX(0.75)

static enum { THROAT, STOMACH, SLIDE, PIPE, LADDER } part;
static fx x, z, speed, ground;		// ground: how high what you stand on is
static int yaw, pitch, stride, since;
static u16 explored[SEWER_H];

static int cell_x(fx v) { return divf32(v - SEWER_X, SEWER_CELL) >> 12; }
static int cell_z(fx v) { return divf32(v - SEWER_Z, SEWER_CELL) >> 12; }
static fx middle_x(int c) { return SEWER_X + c * SEWER_CELL + SEWER_CELL / 2; }
static fx middle_z(int r) { return SEWER_Z + r * SEWER_CELL + SEWER_CELL / 2; }
static bool leads(int c, int r) { return c >= 0 && r >= 0 && c < SEWER_W && r < SEWER_H && sewer_plan[r][c] != '#'; }

// The walkways, the grates where tunnels meet, or the bottom of the channel.
static fx ground_at(fx px, fx pz) {
	int c = cell_x(px), r = cell_z(pz);
	fx dx = px - middle_x(c), dz = pz - middle_z(r);
	bool n = leads(c, r - 1), e = leads(c + 1, r), s = leads(c, r + 1), w = leads(c - 1, r), over = absi(dx) < CHANNEL, along = absi(dz) < CHANNEL;
	if (over && along) return n + e + s + w > 2 ? WALKWAY : WADING;
	return (over && (dz < 0 ? n : s)) || (along && (dx < 0 ? w : e)) ? WADING : WALKWAY;
}

void sewer_enter(void) {
	part = THROAT;
	since = stride = pitch = 0;
	player.sewer = true;
	player.health = HEALTHY;
	player.grabbed = 0;
	pa_muffled(true);
	music_stop();
	sfx(SFX_TUMBLE, 255, 128);
	panel_reset();
}

bool sewer_inside(void) { return player.sewer && part < PIPE; }

const char *sewer_hint(void) {
	if (part == STOMACH) return since < 100 ? "You are inside Wega." : "Swim to the hole in the middle";
	return part == PIPE ? "Find the ladder" : NULL;
}

static void into_pipe(void) {
	int from = 'A' + rnd_to(3);
	for (int r = 0; r < SEWER_H; r++)
		for (int c = 0; c < SEWER_W; c++) {
			if (sewer_plan[r][c] != from) continue;
			x = middle_x(c), z = middle_z(r);
			// Face along whichever tunnel leads off.
			yaw = c + 1 < SEWER_W && sewer_plan[r][c + 1] != '#' ? DEG(90) : r + 1 < SEWER_H && sewer_plan[r + 1][c] != '#' ? DEG(180) : c && sewer_plan[r][c - 1] != '#' ? DEG(270) : 0;
		}
	memset(explored, 0, sizeof(explored));
	part = PIPE;
	since = stride = pitch = 0;
	ground = WADING;
	music(TUNE_SEWER);
	sfx(SFX_SPLASH, 255, 128);
	panel_reset();
}

// Out of the manhole in the red room. The only way on is along the kitchens' belt.
static void leave(void) {
	player.sewer = false;
	player.x = MANHOLE_X;
	player.z = MANHOLE_Z + FX(0.95);
	player.up = player.riding = false;
	player.rise = player.duck = 0;
	player.yaw = DEG(180);
	player.pitch = 0;
	player.room = ROOM_WORKS;
	player.climb = 70;
	player.slime = 20 * SECOND;
	pa_muffled(false);
	tune_now();
	sfx(SFX_METAL, 230, 128);
	panel_reset();
}

static void turn_and_go(fx fast, fx *dx, fx *dz) {
	fx ahead, side;
	int turn, tilt;
	steering(&ahead, &side, &turn, &tilt);
	yaw = (yaw + clampi(turn, -700, 700)) & (TURN - 1);
	pitch = tilt ? clampi(pitch + tilt, -DEG(45), DEG(45)) : ahead && !pen.held && !TWO_STICKS && !pen.walk_y ? pitch - pitch / 16 : pitch;
	fx s = wave(yaw), c = cosine(yaw);
	*dx = fmul(fmul(s, ahead) + fmul(c, side), fast), *dz = fmul(fmul(s, side) - fmul(c, ahead), fast);
}

static void stomach_step(void) {
	fx dx, dz;
	turn_and_go(FX(1.5 / 60), &dx, &dz);
	// Everything goes round and round, and in the end down.
	fx far = maxi(length2(x, z), 40), round = FX(0.55 / 60), in = since > 7 * SECOND ? FX(1.2 / 60) : 0;
	x += dx - fmul(divf32(z, far), round) - fmul(divf32(x, far), in);
	z += dz + fmul(divf32(x, far), round) - fmul(divf32(z, far), in);
	far = length2(x, z);
	if (far > POOL - FX(0.5)) x = fmul(divf32(x, far), POOL - FX(0.5)), z = fmul(divf32(z, far), POOL - FX(0.5));
	stride += dx || dz ? 420 : 160;
	if (since % 47 == 10) sfx_at(SFX_BUBBLE, 150, rnd_to(256), rnd_in(700, 1300));
	if (since % 190 == 60) sfx_at(SFX_GROWL, 220, 128, rnd_in(850, 1050));
	if ((dx || dz) && frame % 40 == 0) sfx_at(SFX_SQUISH, 110, 128, rnd_in(850, 1150));
	if (since > 60 && far < DRAIN_WIDE) {
		part = SLIDE;
		since = 0;
		sfx(SFX_GULP, 255, 128);
	}
}

void sewer_step(void) {
	since++;
	if (part == THROAT) {
		if (since < FALL_TIME) return;
		part = STOMACH;
		since = 0;
		x = 0, z = FX(3.2), yaw = 0;
		sfx(SFX_SPLASH, 255, 128);
		sfx_at(SFX_GROWL, 190, 128, 1200);
		return;
	}
	if (part == STOMACH) {
		stomach_step();
		return;
	}
	if (part == SLIDE) {
		if (since == TUMBLE) sfx(SFX_TUMBLE, 255, 128);
		if (since > SLIDE_TIME) into_pipe();
		return;
	}

	if (part == LADDER) {
		if (since % 25 == 12) sfx_at(SFX_METAL, 90, since % 50 < 25 ? 90 : 166, rnd_in(1300, 1600));
		if (since > CLIMB_TIME) leave();
		return;
	}

	fx dx, dz, from_x = x, from_z = z, r = FX(0.45);
	bool wet = ground < 0;
	turn_and_go(wet ? FX(2.6 / 60) : FX(3.8 / 60), &dx, &dz);
	if (sewer_open(x + dx, z, r)) x += dx;
	if (sewer_open(x, z + dz, r)) z += dz;
	speed = length2(x - from_x, z - from_z);
	int before = stride / (TURN / 2);
	stride = speed > 20 ? stride + speed * 5 : 0;
	if (stride && stride / (TURN / 2) != before) {
		if (wet) sfx_at(SFX_SQUISH, 120, before & 1 ? 100 : 156, rnd_in(1200, 1500));
		else sfx_at(SFX_STEP, 130, before & 1 ? 100 : 156, rnd_in(850, 1150));
	}
	if (rnd_to(260) == 0) sfx_at(SFX_DRIP, 90, rnd_to(256), rnd_in(800, 1200));
	fx to = ground_at(x, z);
	if (to < 0 && ground > 0) sfx_at(SFX_SPLASH, 90, 128, 1500);
	ground += clampi(to - ground, -FX(0.05), FX(0.05));

	int cx = cell_x(x), cz = cell_z(z);
	for (int j = -1; j < 2; j++)
		for (int i = -1; i < 2; i++) if (cz + j >= 0 && cz + j < SEWER_H) explored[cz + j] |= 1 << (cx + i);
	if (sewer_plan[cz][cx] == 'X' && x > middle_x(cx) + FX(0.35) && absi(z - middle_z(cz)) < FX(1.1)) {	// on to the ladder
		part = LADDER;
		since = 0;
		sfx(SFX_GRAB, 200, 128);
	}
}

// A soft tube to fall down, with a camera that tumbles.
static void tube_draw(u16 colour, fx fast, bool tumble) {
	#define SIDES 8
	#define RINGS 12
	static const fx gap = FX(1.1);
	fx along = since * fast, start = along - along % gap;
	fx ring[RINGS + 1][SIDES + 1][3];
	cam = (Camera){.x = fmul(wave(along * 2), FX(0.45)), .y = fmul(wave(along * 3 / 2), FX(0.4)), .z = -along, .zoom = ONE};
	cam.roll = tumble ? since * 210 : wave(since * 300) / 7;
	cam.pitch = wave(along * 3 / 2 + 5000) / 9;
	cam.yaw = wave(along * 2 + 5000) / 8;
	for (int i = 0; i <= RINGS; i++) {
		fx d = start + (i - 2) * gap, wide = FX(1.25) + fmul(wave(d * 3 - since * 260), tumble ? FX(0.22) : FX(0.05));
		for (int k = 0; k <= SIDES; k++) {
			ring[i][k][0] = fmul(wave(d * 2), FX(0.45)) + fmul(wave(k * TURN / SIDES), wide);
			ring[i][k][1] = fmul(wave(d * 3 / 2), FX(0.4)) + fmul(cosine(k * TURN / SIDES), wide);
			ring[i][k][2] = -d;
		}
	}
	for (int i = 0; i < RINGS; i++) {
		int light = maxi(2, 31 - i * 3), v = (start / gap + i) * 20 & 31;
		u16 shade = RGB15((colour & 31) * light >> 5, (colour >> 5 & 31) * light >> 5, (colour >> 10 & 31) * light >> 5);
		for (int k = 0; k < SIDES; k++) {
			const fx *a = ring[i][k], *b = ring[i + 1][k], *c = ring[i + 1][k + 1], *d = ring[i][k + 1];
			const fx at[4][3] = {{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {c[0], c[1], c[2]}, {d[0], d[1], d[2]}};
			const s16 uv[4][2] = {{k * 16, v}, {k * 16, v + 20}, {k * 16 + 16, v + 20}, {k * 16 + 16, v}};
			view_quad(TEX_FLESH, at, uv, shade, 31);
		}
	}
}

static void stomach_draw(void) {
	#define SEGMENTS 10
	static const fx wall[5][2] = {{FX(4.25), 0}, {FX(4.9), FX(1.3)}, {FX(4.1), FX(2.9)}, {FX(2.2), FX(3.9)}, {FX(0.5), FX(4.3)}};
	int sink = maxi(0, 30 - since);
	cam = (Camera){.x = x, .y = FX(0.80) + wave(frame * 260) / 26 - sink * 70, .z = z, .yaw = yaw, .zoom = ONE};
	cam.pitch = -DEG(7) + wave(frame * 190) / 50;
	cam.roll = wave(frame * 150) / 24;
	light_all(27, 30, 15);
	view_begin();
	for (int r = 0; r < 4; r++)
		for (int k = 0; k < SEGMENTS; k++) {
			#define BEAT(i, k) (FX(1) + wave(frame * 210 + (k) % SEGMENTS * 9000 + (i) * 6000) / 28)
			#define AT(i, k) fmul(fmul(wave((k) * TURN / SEGMENTS), wall[i][0]), BEAT(i, k)), wall[i][1], fmul(fmul(cosine((k) * TURN / SEGMENTS), wall[i][0]), BEAT(i, k))
			const fx at[4][3] = {{AT(r + 1, k)}, {AT(r, k)}, {AT(r, k + 1)}, {AT(r + 1, k + 1)}};
			#undef AT
			const s16 uv[4][2] = {{k * 32, r * 24 + 24}, {k * 32, r * 24}, {k * 32 + 32, r * 24}, {k * 32 + 32, r * 24 + 24}};
			view_quad(TEX_FLESH, at, uv, RGB15(24 - r * 4, 26 - r * 4, 6 - r), 31);
		}
	// The pool turns slowly round the way out.
	int spin = frame * 40;
	for (int k = 0; k < SEGMENTS; k++) {
		int a = k * TURN / SEGMENTS + spin, b = a + TURN / SEGMENTS;
		const fx in = DRAIN_WIDE, out = FX(4.5);
		#define AT(r, a, y) fmul(wave(a), r), y, fmul(cosine(a), r)
		const fx at[4][3] = {{AT(in, a, 0)}, {AT(out, a, FX(0.08))}, {AT(out, b, FX(0.08))}, {AT(in, b, 0)}};
		const fx hole[4][3] = {{AT(FX(0.35), a, -FX(0.5))}, {AT(in, a, 0)}, {AT(in, b, 0)}, {AT(FX(0.35), b, -FX(0.5))}};
		#undef AT
		const s16 uv[4][2] = {{0, 0}, {-8, 72}, {40, 72}, {32, 0}};
		view_quad(TEX_FLESH, at, uv, k & 1 ? RGB15(6, 21, 5) : RGB15(5, 18, 5), 31);
		view_quad(TEX_NONE, hole, NULL, RGB15(2, 7, 2), 31);
	}
	// What else he has had today.
	for (int k = 0; k < 7; k++) {
		int a = k * TURN / 7 + frame * (24 + k * 3);
		fx far = FX(1.5) + k * FX(0.35), px = fmul(wave(a), far), pz = fmul(cosine(a), far), up = wave(frame * 300 + k * 7000) / 24;
		if (length2(px - x, pz - z) < FX(0.7)) continue;
		if (k == 2 || k == 6) {
			const Block box = {-FX(0.4), 0, -FX(0.4), FX(0.4), FX(0.8), FX(0.4), 0}, fez = {-FX(0.22), 0, -FX(0.22), FX(0.22), FX(0.34), FX(0.22), FX(0.04)};
			int prop = k == 2 ? PROP_CRATE_FOOD : PROP_MALT_FEZ;
			view_push(px, up - (k == 2 ? FX(0.35) : FX(0.05)), pz, a * 2, ONE);
			view_block(k == 2 ? &box : &fez, prop, prop, k == 2 ? PROP_CRATE_TOP : prop, RGB15(20, 24, 9), 31);
			view_pop();
		} else meal_draw(k % MEALS, px, up - FX(0.08), pz, a * 2, FX(1.3), ROOM_HALL);
	}
	view_glow(0, FX(0.2), 0, FX(1.5) + wave(frame * 200) / 12, RGB15(12, 31, 8), 14);
	for (int k = 0; k < 8; k++) {
		int age = (frame + k * 23) % 90;
		fx px = fmul(wave(k * 5000 + 900), FX(2.6)), pz = fmul(cosine(k * 7700), FX(2.9));
		if (length2(px - x, pz - z) > FX(0.6)) view_icon(ICON_STINK, px, age * FX(0.012), pz, FX(0.12) + age * 5, RGB15(22, 27, 9), maxi(1, 26 - age / 4));
	}
}

void sewer_draw(void) {
#if ICY == 9						// all over the place, close to the walls: whatever is pink is a hole
	static int turn_no;
	static fx tx, tz;
	if (turn_no++ % 6 == 0) do tx = rnd_in(middle_x(0), middle_x(SEWER_W - 1)), tz = rnd_in(middle_z(0), middle_z(SEWER_H - 1)); while (!sewer_open(tx, tz, FX(0.45)) || sewer_open(tx, tz, FX(0.6)));
	cam = (Camera){.x = tx, .z = tz, .y = EYE + ground_at(tx, tz), .yaw = (turn_no % 6) * TURN / 6 + turn_no / 6 * 700, .pitch = (turn_no % 3 - 1) * DEG(24), .zoom = ONE};
	if (turn_no / 6 % 6 == 5) for (int r = 0; r < SEWER_H; r++) for (int c = 0; c < SEWER_W; c++) if (sewer_plan[r][c] == 'X') cam.x = middle_x(c) + FX(1.05), cam.z = middle_z(r), cam.y = rnd_in(FX(2), SEWER_HIGH + SHAFT - FX(0.75)), cam.pitch = rnd_in(-DEG(30), DEG(34));
	view_begin();
	view_rooms(SEWER);
	return;
#endif
	if (part == THROAT || part == SLIDE) {
		torch = false;
		view_begin();
		if (part == THROAT) tube_draw(RGB15(31, 7, 9), mini(FX(0.13), FX(0.04) + since * 6), true);
		else if (since < TUMBLE) tube_draw(RGB15(25, 27, 6), FX(0.15), true);
		else tube_draw(RGB15(7, 27, 7), FX(0.19), false);
		return;
	}
	if (part == STOMACH) {
		torch = false;
		stomach_draw();
		return;
	}
	if (part == LADDER) {					// hand over hand, all the way to the top
		fx px = middle_x(cell_x(x)) + FX(1.05), pz = middle_z(cell_z(z)), k = mini(ONE, maxi(0, since - 14) * ONE / (CLIMB_TIME - 20)), near = mini(ONE, since * ONE / 14);
		cam = (Camera){.x = ease(x, px, near), .z = ease(z, pz, near), .yaw = yaw + fmul(turn_to(yaw, DEG(90)), near), .zoom = ONE};
		cam.y = EYE + ease(ground, WALKWAY, near) + fmul(k, SEWER_HIGH + SHAFT - EYE - FX(0.75)) + absi(wave(since * TURN / 50)) / 30;
		cam.pitch = pitch + fmul(DEG(34) - pitch, near) - fmul(k, DEG(14));
		cam.roll = fmul(near, wave(since * TURN / 100) / 34);
	} else {
		int fall = maxi(0, 34 - since);
		cam = (Camera){.x = x, .y = EYE + ground + fall * fall * 2, .z = z, .yaw = yaw, .pitch = pitch - fall * 60, .zoom = ONE};
		if (stride) cam.y += absi(wave(stride)) / 26, cam.roll = wave(stride) / 64;
	}
	torch = true;
	light_all(15, 17, 14);
	view_begin();
	view_rooms(SEWER);
	for (int r = 0, lit_up = 0; r < SEWER_H; r++)	// the lamps on the ladder, and whatever that is in the water
		for (int c = 0; c < SEWER_W && lit_up < 2; c++) {
			fx px = middle_x(c), pz = middle_z(r);
			if (sewer_plan[r][c] == '#' || sewer_plan[r][c] == '.' || length2(px - cam.x, pz - cam.z) > FX(10)) continue;
			if (sewer_plan[r][c] == 'X') view_light(px + FX(1.5), FX(2.4), pz, RGB15(31, 9, 5), FX(6));
			else view_light(px, FX(0.9), pz, RGB15(7, 28, 6), FX(6));
			lit_up++;
		}
	for (int r = 0; r < SEWER_H; r++)
		for (int c = 0; c < SEWER_W; c++) {
			fx px = middle_x(c), pz = middle_z(r), away = length2(px - cam.x, pz - cam.z);
			if (sewer_plan[r][c] == '#' || away > FX(15)) continue;
			if (sewer_plan[r][c] == 'X') {		// the lamps in the shaft
				for (int i = 0; i < 3; i++) {
					static const fx up[3] = {FX(2.55), FX(5.3), FX(8.3)};
					fx beat = progress.calm ? 0 : wave(frame * 160 + i * 9000) / 14;
					for (int k = -1; k < 2; k += 2) view_glow(px + FX(1.85), up[i], pz + k * FX(0.93), FX(0.75) + beat, RGB15(31, 12, 8), 15);
				}
			} else if (sewer_plan[r][c] != '.') view_glow(px, FX(1.1), pz, FX(1.7), RGB15(9, 31, 8), 7);
			else if ((r * 5 + c * 3) % 7 == 0 && away > FX(1.8)) {
				fx up = (frame * 14 + c * 900) % FX(1.5);
				view_icon(ICON_STINK, px, up, pz, FX(0.24), RGB15(16, 26, 8), 1 + (FX(1.5) - up) * 18 / FX(1.5));
			}
		}
}

bool sewer_black(int *how) {				// the last of the climb, before the red room
	*how = part == LADDER ? clampi((since - CLIMB_TIME + 18) * 2, 0, 31) : 0;
	return player.sewer && *how;
}

// The bottom screen shows only what has been crawled past.
void sewer_map(bool fresh) {
	static u16 drawn[SEWER_H];
	if (fresh) memset(drawn, 0, sizeof(drawn));
	for (int r = 0; r < SEWER_H; r++) {
		u16 extra = explored[r] & ~drawn[r];
		if (!extra) continue;
		drawn[r] = explored[r];
		for (int c = 0; c < SEWER_W; c++) {
			if (!(extra >> c & 1)) continue;
			bool open = sewer_plan[r][c] != '#';
			low_fill(MAP_LEFT + c * MAP_CELL, MAP_TOP + r * MAP_CELL, MAP_CELL, MAP_CELL, open ? UI_GREEN_D : UI_BROWN);
			if (open) low_fill(MAP_LEFT + c * MAP_CELL + 1, MAP_TOP + r * MAP_CELL + 6, MAP_CELL - 2, 5, UI_SLIME);
			else low_fill(MAP_LEFT + c * MAP_CELL, MAP_TOP + r * MAP_CELL + 8, MAP_CELL, 1, UI_INK);
		}
	}
	icons_begin();
	low_icon(ICON_ME, MAP_LEFT + (int)((s64)(x - SEWER_X) * MAP_CELL / SEWER_CELL), MAP_TOP + (int)((s64)(z - SEWER_Z) * MAP_CELL / SEWER_CELL), -yaw, ONE);
	for (int r = 0; r < SEWER_H; r++)
		for (int c = 0; c < SEWER_W; c++)
			if (sewer_plan[r][c] == 'X' && ((explored[r] >> c & 1) || (frame & 32))) low_icon(ICON_EXIT, MAP_LEFT + c * MAP_CELL + 8, MAP_TOP + r * MAP_CELL + 8, 0, ONE);
	icons_end();
}

#ifdef AUTOPLAY
// Finds the way out for the test player: which way to head next.
int sewer_heading(int *facing) {
	static u8 far[SEWER_H][SEWER_W];
	if (!far[1][1])
		for (int pass = 0; pass < 60; pass++)
			for (int r = 1; r < SEWER_H - 1; r++)
				for (int c = 1; c < SEWER_W - 1; c++) {
					if (sewer_plan[r][c] == '#') continue;
					int best = sewer_plan[r][c] == 'X' ? 1 : 255;
					const int near[4] = {far[r - 1][c], far[r + 1][c], far[r][c - 1], far[r][c + 1]};
					for (int k = 0; k < 4; k++) if (near[k] && near[k] + 1 < best) best = near[k] + 1;
					if (best < 255) far[r][c] = best;
				}
	if (part < PIPE) {
		*facing = yaw;
		return heading_to(-x, -z);
	}
	*facing = yaw;
	if (part == LADDER) return yaw;
	int c = cell_x(x), r = cell_z(z), to_c = c, to_r = r;
	if (sewer_plan[r][c] == 'X') return heading_to(middle_x(c) + FX(2) - x, middle_z(r) - z);
	for (int k = 0; k < 4; k++) {
		int nc = c + (k == 0) - (k == 1), nr = r + (k == 2) - (k == 3);
		if (far[nr][nc] && far[nr][nc] < far[to_r][to_c]) to_c = nc, to_r = nr;
	}
	return heading_to(middle_x(to_c) - x, middle_z(to_r) - z);
}
#endif
