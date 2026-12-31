// Everyone else in the facility.
#include "online.h"
#include "video.h"
#include "view.h"

#define NEAR_ENOUGH 6			// this many are drawn in full
#define NAMED 5				// and this many have their name over them

Person people[PEOPLE];
int people_count;

const char *person_name(int name) {			// server/names.json has the same lists
	static const char *first[] = {"Brave", "Sleepy", "Hungry", "Lucky", "Grumpy", "Speedy", "Slimy", "Jolly", "Tiny", "Mighty", "Sneaky", "Rusty", "Fuzzy", "Salty", "Turbo", "Wobbly"};
	static const char *second[] = {"Pickle", "Noodle", "Waffle", "Turnip", "Biscuit", "Muffin", "Spanner", "Badger", "Otter", "Pigeon", "Walrus", "Potato", "Bucket", "Gherkin", "Dumpling", "Crumpet"};
	static char text[24];
	sniprintf(text, sizeof(text), "%s %s", first[name >> 4 & 15], second[name & 15]);
	return text;
}

const char *person_called(const Person *p) { return *p->called ? p->called : person_name(p->name); }

enum { FAR_OFF, NEARER, CLOSE_BY };

// Someone in a blue T-shirt and green trousers. z is forwards, and the numbers are metres from the feet.
static void person_draw(const Person *p, int detail) {
	static const u16 hairs[] = {RGB15(9, 5, 2), RGB15(4, 3, 3), RGB15(17, 9, 3), RGB15(27, 20, 8), RGB15(20, 7, 2)};
	int room = room_of(p->x, p->z, p->flags & PERSON_UP);
	bool slimed = p->flags & PERSON_SLIME, drags = p->flags & PERSON_DRAGS;
	int held = p->carry >> 5;
	#define SHADE(c, slime) lit(slimed ? slime : (c), room, p->x, p->z)
	u16 skin = SHADE(SKIN, RGB15(18, 25, 6)), shirt = SHADE(SHIRT, RGB15(12, 22, 5)), trousers = SHADE(TROUSERS, RGB15(9, 16, 4)), hair = SHADE(hairs[p->name * 7 % 5], RGB15(7, 13, 3)), shoe = SHADE(RGB15(6, 4, 3), RGB15(5, 9, 2));
	fx y = p->y, swing = p->speed > 40 ? wave(p->stride) / 5 : 0;
	view_push(p->x, y + (p->speed > 40 ? absi(wave(p->stride)) / 28 : 0), p->z, p->yaw, ONE);
	const Block head = {FX(-0.115), FX(1.49), FX(-0.12), FX(0.115), FX(1.75), FX(0.125), FX(0.010)};
	const Block torso = {FX(-0.185), FX(0.92), FX(-0.10), FX(0.185), FX(1.37), FX(0.10), FX(-0.035)};	// broader at the shoulders
	view_block(&torso, PROP_SHIRT, PROP_SHIRT, -1, shirt, 31);
	view_block(&head, PROP_FACE, -1, -1, skin, 31);
	if (detail == FAR_OFF) {			// legs in one piece, and no arms
		const Block legs = {FX(-0.17), 0, FX(-0.10), FX(0.17), FX(0.92), FX(0.10), 0};
		view_block(&legs, -1, -1, -1, trousers, 31);
		view_pop();
		return;
	}
	const Block shoulders = {FX(-0.22), FX(1.37), FX(-0.135), FX(0.22), FX(1.45), FX(0.135), FX(0.07)};
	const Block crown = {FX(-0.13), FX(1.69), FX(-0.14), FX(0.13), FX(1.80), FX(0.14), FX(0.035)};
	view_block(&shoulders, -1, -1, -1, shirt, 31);
	view_block(&crown, -1, -1, -1, hair, 31);
	if (detail == CLOSE_BY) {
		const Block neck = {FX(-0.06), FX(1.42), FX(-0.06), FX(0.06), FX(1.52), FX(0.05), 0};
		const Block nose = {FX(-0.020), FX(1.585), FX(0.11), FX(0.020), FX(1.645), FX(0.152), FX(0.012)};
		const Block back = {FX(-0.124), FX(1.55), FX(-0.14), FX(0.124), FX(1.71), FX(-0.03), 0};
		const Block belt = {FX(-0.188), FX(0.89), FX(-0.108), FX(0.188), FX(0.94), FX(0.108), 0};
		view_block(&neck, -1, -1, -1, skin, 31);
		view_block(&nose, -1, -1, -1, skin, 31);
		view_block(&back, -1, -1, -1, hair, 31);
		view_block(&belt, -1, -1, -1, shoe, 31);
	}
	for (int k = -1; k < 2; k += 2) {
		fx x = k * FX(0.098), z = k * swing, foot = maxi(0, -z) / 5;		// the leg behind bends, and its heel comes up
		if (detail == CLOSE_BY) {
			const Block thigh = {x - FX(0.078), FX(0.46), z * 2 / 5 - FX(0.085), x + FX(0.078), FX(0.91), z * 2 / 5 + FX(0.085), FX(-0.008)};
			const Block shin = {x - FX(0.062), FX(0.07) + foot, z - FX(0.07), x + FX(0.062), FX(0.49), z + FX(0.065), FX(-0.010)};
			const Block shoes = {x - FX(0.07), foot, z - FX(0.09), x + FX(0.07), FX(0.10) + foot, z + FX(0.18), FX(0.012)};
			view_block(&thigh, -1, -1, -1, trousers, 31);
			view_block(&shin, -1, -1, -1, trousers, 31);
			view_block(&shoes, -1, -1, -1, shoe, 31);
		} else {
			const Block leg = {x - FX(0.075), 0, z - FX(0.085), x + FX(0.075), FX(0.92), z + FX(0.095), 0};
			view_block(&leg, -1, -1, -1, trousers, 31);
		}
		fx ax = k * FX(0.275), az = -k * swing;
		if (held || drags) {			// both arms out in front
			fx reach = drags ? FX(0.62) : FX(0.36);
			const Block sleeve = {ax - FX(0.06), FX(1.12), FX(-0.07), ax + FX(0.06), FX(1.41), FX(0.12), 0};
			const Block fore = {ax - FX(0.045), FX(1.05), FX(0.06), ax + FX(0.045), FX(1.15), reach, 0};
			const Block hand = {ax - FX(0.05), FX(1.04), reach, ax + FX(0.05), FX(1.14), reach + FX(0.11), FX(0.01)};
			view_block(&sleeve, -1, -1, -1, shirt, 31);
			view_block(&fore, -1, -1, -1, skin, 31);
			if (detail == CLOSE_BY) view_block(&hand, -1, -1, -1, skin, 31);
			continue;
		}
		bool up = k > 0 && p->waving;
		fx lean = up ? wave(frame * 1300) / 9 : 0;
		const Block sleeve = {ax - FX(0.06), up ? FX(1.34) : FX(1.12), az / 5 - FX(0.07), ax + FX(0.06), up ? FX(1.60) : FX(1.41), az / 5 + FX(0.07), 0};
		const Block fore = {ax - FX(0.045) + lean / 2, up ? FX(1.56) : FX(0.84), az * 3 / 5 - FX(0.05), ax + FX(0.045) + lean / 2, up ? FX(1.84) : FX(1.15), az * 3 / 5 + FX(0.05), up ? 0 : FX(-0.008)};
		const Block hand = {ax - FX(0.05) + lean, up ? FX(1.83) : FX(0.73), az * 4 / 5 - FX(0.055), ax + FX(0.05) + lean, up ? FX(1.96) : FX(0.86), az * 4 / 5 + FX(0.055), FX(0.01)};
		view_block(&sleeve, -1, -1, -1, shirt, 31);
		view_block(&fore, -1, -1, -1, skin, 31);
		if (detail == CLOSE_BY) view_block(&hand, -1, -1, -1, skin, 31);
	}
	view_pop();
	if (held) meal_draw(mini(p->carry & 31, ICE), p->x + fmul(wave(p->yaw), FX(0.46)), y + FX(1.12), p->z - fmul(cosine(p->yaw), FX(0.46)), p->yaw, ONE, room);
	#undef SHADE
}

#ifdef PORT
// Would a name lie across one nearer by? If not, its place is taken from now on.
static bool name_fits(const Person *p, fx pixel, const char *text, bool first) {
	static struct { fx x, y, w, h; } taken[NAMED];
	static int count;
	if (first) count = 0;
	fx s = wave(cam.yaw), c = cosine(cam.yaw), dx = p->x - cam.x, dz = p->z - cam.z, front = maxi(fmul(dx, s) - fmul(dz, c), FX(0.3));
	fx x = divf32(fmul(dx, c) + fmul(dz, s), front), y = divf32(FX(2.18) + p->y - cam.y, front), w = divf32(pixel * text_width(text) / 2, front), h = divf32(pixel * 10, front);
	for (int i = 0; i < count; i++) if (absi(x - taken[i].x) < w + taken[i].w && absi(y - taken[i].y) < h + taken[i].h) return false;
	if (count < NAMED) taken[count].x = x, taken[count].y = y, taken[count].w = w, taken[count++].h = h;
	return true;
}
#else
// On so coarse a screen letters out in the room are a mess, so names are laid over the picture.
typedef struct { const Person *p; fx away; } Label;
static Label labels[NAMED];
static int label_count;

void people_names(void) {
	static struct { s16 x, y, w, h; } taken[NAMED];
	int count = 0;
	for (int k = 0; k < label_count; k++) {
		const Person *p = labels[k].p;
		const bool second = labels[k].away < FX(6);
		char text[40], rank[12];
		int x, y;
		if (!view_point(p->x, FX(2.05) + p->y, p->z, &x, &y) || x < 4 || x > 252 || y > 150) continue;
		if (p->flags & PERSON_UP ? !player.up : player.up || !line_of_sight(cam.x, cam.z, p->x, p->z)) continue;
		sniprintf(text, sizeof(text), "%s%s", person_called(p), p->talking ? " )))" : "");
		sniprintf(rank, sizeof(rank), "Level %d", p->level);
		const int icon = progress.unmarked || !p->device ? 0 : 15, w = text_width(text) + icon, h = second ? 20 : 10;
		x = clampi(x - w / 2, 3, 253 - w), y = maxi(y - h, 14);
		bool free = true;
		for (int i = 0; i < count; i++) free &= x > taken[i].x + taken[i].w + 3 || taken[i].x > x + w + 3 || y > taken[i].y + taken[i].h || taken[i].y > y + h;
		if (!free) continue;
		taken[count].x = x, taken[count].y = y, taken[count].w = w, taken[count++].h = h;
		if (icon) flat_device(x, y, p->device);
		flat_text(x + icon, y, text, p->friendly ? RGB15(12, 31, 12) : p->talking ? RGB15(31, 28, 10) : WHITE);
		if (second) flat_text_centre(x + w / 2, y + 10, rank, RGB15(20, 25, 31));
	}
	label_count = 0;
}
#endif

void people_draw(void) {
	u8 order[PEOPLE];
	fx away[PEOPLE];
	int n = 0;
	static int room_for = 24;		// people, and in what detail, going by how full the last frame was
	if (view_corners > 5400) room_for = maxi(3, room_for - 2);
	else if (view_corners < 4600 && room_for < 24) room_for++;
	for (int i = 0; i < PEOPLE; i++) {
		const Person *p = &people[i];
		if (!p->used || !p->seen || p->flags & (PERSON_SEWER | PERSON_EATEN) || !sees(room_of(p->x, p->z, p->flags & PERSON_UP))) continue;
		fx dx = p->x - cam.x, dz = p->z - cam.z, far = length2(dx, dz);
		if (far < FX(0.45)) continue;							// in your face
		if (far > FX(1.5) && fmul(dx, wave(cam.yaw)) - fmul(dz, cosine(cam.yaw)) < 0) continue;	// behind you
		int at = n++;
		for (; at && away[at - 1] > far; at--) away[at] = away[at - 1], order[at] = order[at - 1];
		away[at] = far;
		order[at] = i;
	}
#ifndef PORT
	label_count = 0;
#endif
	int whole = clampi(room_for / 3, 1, NEAR_ENOUGH), named = clampi(room_for / 4, 1, NAMED);
#ifdef PORT
	bool first = true;
#endif
	for (int k = 0; k < mini(n, room_for); k++) {
		const Person *p = &people[order[k]];
		person_draw(p, k >= whole || away[k] > FX(16) ? FAR_OFF : k < whole / 2 + 1 && away[k] < FX(7) ? CLOSE_BY : NEARER);
		if (k < NEAR_ENOUGH && absi(p->y) < 400) view_shadow(p->x, p->z, FX(0.5), 13);
		if (k >= named || away[k] > FX(9)) continue;
#ifndef PORT
		labels[label_count++] = (Label){p, away[k]};
#else
		fx size = clampi(away[k] / 3, FX(0.35), ONE);			// no bigger on the screen than from three metres
		char text[40];
		sniprintf(text, sizeof(text), "%s%s", person_called(p), p->talking ? " )))" : "");
		if (!name_fits(p, fmul(size, FX(0.018)), text, first)) continue;
		first = false;
		view_name(p->x, FX(2.18) + p->y, p->z, fmul(size, FX(0.018)), text, p->friendly ? RGB15(12, 31, 12) : p->talking ? RGB15(31, 28, 10) : WHITE);
		if (!progress.unmarked) view_device(p->x, FX(2.18) + p->y, p->z, fmul(size, FX(0.018)), text_width(text), p->device);
		if (k >= named - 2 || away[k] > FX(6)) continue;
		sniprintf(text, sizeof(text), "Level %d", p->level);
		view_name(p->x, FX(2.18) + p->y - fmul(size, FX(0.19)), p->z, fmul(size, FX(0.012)), text, RGB15(20, 25, 31));
#endif
	}
}
