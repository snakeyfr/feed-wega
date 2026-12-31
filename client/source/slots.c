// The slot machine in the hall. Three alike do what the picture on them says, and two alike
// pay for the next go. Online the server says where the reels stop, and everybody sees it.
#include "online.h"
#include "view.h"

#define SPIN_TIME 124				// frames until the last reel has stopped
#define SHOW_TIME 230
#define TRAY_Y FX(0.32)				// the black opening at the bottom
#define OUT_Z (SLOT_Z - FX(0.85))		// where whoever crawls out of it stands up
#define VISIT (20 * SECOND)

enum { REEL_WEGA, REEL_MALTIGI, REEL_FOOD, REEL_ICE, REEL_ANGRY, REEL_FACES };

int slot_roll(void) {				// three alike more often than you would think
#if ICY == 4					// a test build gets each of them in turn
	static int turn = 1;
	return (turn = (turn + 1) % REEL_FACES) * 31;
#endif
	if (!rnd_to(4)) return rnd_to(REEL_FACES) * 31;
	return rnd_to(REEL_FACES * REEL_FACES * REEL_FACES);
}

void slot_pull(int faces) {			// a digit from 0 to 4 for each reel
	for (int i = 0; i < 3; i++) shift.reels[i] = faces % REEL_FACES, faces /= REEL_FACES;
	shift.slot = 1;
	sfx_from(SFX_METAL, 230, SLOT_X, SLOT_Z);
}

int slot_won(void) {				// which picture there are three of, or -1
	const u8 *r = shift.reels;
	return shift.slot >= SPIN_TIME && r[0] == r[1] && r[1] == r[2] ? r[0] : -1;
}

void slot_drop(Item *t, int kind, fx x, fx z) {		// out of the tray, to land there
	*t = (Item){.state = ITEM_FLYING, .kind = kind, .aimed = true, .at = -2, .x = SLOT_X + (x - SLOT_X) / 3, .y = TRAY_Y, .z = SLOT_Z - FX(0.05), .vx = x, .vz = z, .flight = 34};
	sfx_from(kind == ICE ? SFX_ICE : SFX_WHOOSH, 200, SLOT_X, SLOT_Z);
}

bool slot_visitor(const Raider *r) {		// whether this one is climbing out of it
	return r->state == RAID_RISE && absi(r->x - SLOT_X) < FX(0.3) && absi(r->z - OUT_Z) < FX(0.3);
}

static void let_out(void) {			// a Maltigi, for a while
	for (int i = RAIDERS - 1; i >= 0; i--) {
		if (shift.raiders[i].state) continue;
		shift.raiders[i] = (Raider){.state = RAID_RISE, .x = SLOT_X, .z = OUT_Z, .to_x = SLOT_X, .to_z = OUT_Z, .guest = VISIT};
		return;
	}
}

static void prize(void) {			// offline; the server hands them out itself
	const u8 *r = shift.reels;
	int won = slot_won();
	if (won == REEL_WEGA) earn(50, 25), wega_cheer(FX(15));
	else if (won == REEL_MALTIGI) let_out();
	else if (won == REEL_ANGRY) wega_provoke();
	else if (won >= 0) for (int i = -1; i < 2; i++) {
		Item *t = spare_item();
		if (t) slot_drop(t, won == REEL_ICE ? ICE : rnd_to(MEALS), SLOT_X + i * FX(0.75), SLOT_Z - rnd_in(FX(1.2), FX(1.7)));
	} else if (r[0] == r[1] || r[1] == r[2] || r[0] == r[2]) earn(2, 0);
}

void slot_step(void) {				// the reels stop one after another
	if (shift.loose) shift.loose--;
	if (!shift.slot) return;
	int t = ++shift.slot;
	if (t < SPIN_TIME - 4 && t % 7 == 0) sfx_from(SFX_CLICK, 80, SLOT_X, SLOT_Z);
	if (t == 60 || t == 90 || t == 120) sfx_from(SFX_CLICK, 255, SLOT_X, SLOT_Z);
	if (t == SPIN_TIME) {
		int won = slot_won();
		const u8 *r = shift.reels;
		if (won >= 0) {
			sfx_from(SFX_BLIPS, 255, SLOT_X, SLOT_Z);
			if (won == REEL_WEGA) sfx_from(SFX_COINS, 255, SLOT_X, SLOT_Z);
			else if (won == REEL_ANGRY) sfx_from(SFX_GROWL, 255, SLOT_X, SLOT_Z);
			puff(SLOT_X, FX(1.2), SLOT_Z - FX(0.3), ICON_SPARK, 14);
			if (won == REEL_MALTIGI) shift.loose = VISIT + SECOND;
		} else if (r[0] == r[1] || r[1] == r[2] || r[0] == r[2]) sfx_from(SFX_COINS, 160, SLOT_X, SLOT_Z);
		else sfx_from_at(SFX_ALARM, 170, SLOT_X, SLOT_Z, 620);
		if (!online) prize();
	}
	if (t > SHOW_TIME) shift.slot = 0;
}

static const u8 reel_icons[REEL_FACES] = {ICON_WEGA, ICON_MALTIGI, ICON_FOOD, ICON_DROP, ICON_ANGRY};

void slot_draw(void) {				// what is on the reels
	int won = slot_won();
	for (int i = 0; i < 3; i++) {
		int still = 60 + i * 30, turning = shift.slot && shift.slot < still, icon = reel_icons[turning ? (frame / 3 + i * 2) % REEL_FACES : shift.reels[i]];
		fx x = SLOT_X + FX(0.49) - i * FX(0.49), y = FX(1.27) + (turning ? (frame % 3 - 1) * FX(0.14) : 0), z = SLOT_Z - FX(0.015), h = FX(0.19);
		if (won >= 0) h += absi(wave(frame * 700 + i * 5000)) / 90;
		const fx at[4][3] = {{x + h, y + h, z}, {x + h, y - h, z}, {x - h, y - h, z}, {x - h, y + h, z}};
		int u = icon % 8 * 32, v = icon / 8 * 32;
		const s16 uv[4][2] = {{u, v}, {u, v + 32}, {u + 32, v + 32}, {u + 32, v}};
		view_quad(TEX_ICONS, at, uv, WHITE, 31);
	}
	if (won < 0) return;				// lamps run along the top of it
	static const u16 lamp[2] = {RGB15(31, 25, 6), RGB15(31, 8, 6)};
	for (int i = 0; i < 6; i++) if (progress.calm || (i + frame / 8) % 2) view_glow(SLOT_X + FX(0.75) - i * FX(0.3), FX(2.02), SLOT_Z - FX(0.06), FX(0.16), lamp[i & 1], 22);
}
