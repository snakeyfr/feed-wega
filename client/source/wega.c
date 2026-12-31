#include "wega.h"
#include "sound.h"
#include "view.h"
#include "plan.h"

// He is built from parts whose places are pixels from the middle of his top lip,
// matching tools/wega.py and tools/model.py. y runs down.
#define PIXEL FX(0.02)			// metres
#define FEET 76				// pixels from his lip to the ground
#define WIDE_OPEN FX(34)		// how far his jaw is down in the portrait
#define TEETH_SHOW FX(14)		// how far it drops before his top teeth come out
#define NECK_Y FX(16)
#define SHOULDER_X FX(22)
#define SHOULDER_Y FX(38)
#define EYE_Y FX(-44)
#define BROW_Y FX(-66)

#define RAD(r) ((int)((r) * 5215.19f))
#define HAND(x, y, z, reach, turn) ((Hand){FX(x), FX(y), FX(z), FX(reach), RAD(turn), 0, ONE})
#define AT_SIDE HAND(6, -4, -8, -0.8, 0.2)
#define ON_CHEEK HAND(0, 0, 0, 1, 0)	// just as in the portrait

static const fx elbow_x[2] = {FX(-34), FX(31)}, elbow_y[2] = {FX(44), FX(46)};
static const fx eye_x[2] = {FX(-13), FX(14)}, brow_x[2] = {FX(-15), FX(16)};

Wega wega;

void wega_reset(void) {
	memset(&wega, 0, sizeof(wega));
	wega.x = LAIR_X;
	wega.z = LAIR_Z;
	wega.room = ROOM_PEN;
	wega.heading = wega.face_heading = DEG(270);
	wega.y = PERCH;
	wega.size = FX(1.75);
	wega.glow = wega.pupil = ONE;
	wega.lid = FX(0.3);
	wega.brow = FX(3);
	wega.hand[0] = wega.hand[1] = AT_SIDE;
}

void wega_mood(Mood mood) {
	if (wega.mood != mood) wega.time = 0;
	wega.mood = mood;
}

void wega_bump(fx amount) { wega.squash_speed += amount; }

void wega_watch(fx x, fx y, fx z) {
	wega.watching = true;
	wega.watch_x = x;
	wega.watch_y = y;
	wega.watch_z = z;
}

static fx pixels(fx n) { return fmul(fmul(n, PIXEL), wega.size); }

void wega_mouth(fx *x, fx *y, fx *z) {
	fx out = pixels(FX(26));
	*x = wega.x + fmul(wave(wega.heading), out);
	*z = wega.z - fmul(cosine(wega.heading), out);
	*y = wega.y + pixels(FX(FEET - 4) - wega.gape * 2 / 5);
}

void wega_update(void) {
	int t = wega.time++, f = frame;
	fx gape = FX(1) + wave(f * 190), lid = FX(0.3), pupil = ONE, brow = FX(3), hop = 0, quick = FX(0.22);
	int frown = 0, tilt = wave(f * 90) / 40, shake = 0;
	Hand hand[2] = {AT_SIDE, AT_SIDE};
	bool blink = f % 197 < 7 || f % 431 < 6;

	switch (wega.mood) {
	case MOOD_CALM:
		break;
	case MOOD_EAGER:
		gape = FX(26) + fmul(wave(f * 900), FX(3));
		lid = 0;
		pupil = FX(1.2);
		brow = FX(1);
		hand[0] = hand[1] = HAND(10, -20, 6, 1, 0.5);
		for (int i = 0; i < 2; i++) hand[i].turn += wave(f * 1300 + i * 5000) / 6;
		break;
	case MOOD_CHEW:
		gape = FX(7) + fmul(wave(t * 4200), FX(7));
		lid = FX(0.5);
		quick = FX(0.6);
		hand[0] = hand[1] = ON_CHEEK;
		if (t >= 14) {
			wega_mood(MOOD_SCREAM);
			feeding_scream();
			wega_bump(FX(0.05));
		}
		break;
	case MOOD_SCREAM:
		gape = WIDE_OPEN + fmul(wave(f * 5200), FX(3));
		lid = brow = 0;
		quick = FX(0.45);
		shake = 1;
		tilt = wave(f * 1500) / 14;
		for (int i = 0; i < 2; i++) {
			hand[i] = ON_CHEEK;
			hand[i].y += fmul(wave(f * 2900 + i * 16000), FX(2));
			hand[i].turn += wave(f * 2300 + i * 9000) / 22;
		}
		if (feeding_scream_over()) wega_mood(MOOD_CALM);
		break;
	case MOOD_HUNGRY:
		gape = FX(9) + fmul(wave(f * 300), FX(5));
		lid = FX(0.15);
		brow = FX(2);
		frown = RAD(-0.24);
		hand[1] = HAND(13, -2, 8, 1, -0.75);	// points at his mouth
		hand[1].turn += wave(f * 700) / 9;
		break;
	case MOOD_RAGE:
		gape = FX(17) + fmul(wave(f * 640), FX(8));
		lid = FX(0.32);
		pupil = FX(0.8);
		brow = FX(7);
		frown = RAD(0.34);
		shake = 1;
		for (int i = 0; i < 2; i++) {
			hand[i] = HAND(10, -18, 12, 1, 0.25);	// beats the air with his fists
			hand[i].y += fmul(wave(f * 1300 + i * 16000), FX(9));
		}
		break;
	case MOOD_ROAR:
		gape = FX(38);
		lid = FX(0.1);
		pupil = FX(0.6);
		brow = FX(6);
		frown = RAD(0.34);
		quick = FX(0.4);
		shake = 2;
		tilt = wave(f * 1700) / 10;
		hand[0] = hand[1] = HAND(16, -30, 4, 1.1, 0.7);
		break;
	case MOOD_WAVE:
		gape = FX(12) + fmul(wave(f * 420), FX(4));
		lid = FX(0.15);
		hand[1] = HAND(13, -18, 6, 1, 0.45);
		hand[1].turn += wave(f * 1500) / 3;
		break;
	case MOOD_LUNGE:
		gape = FX(40);
		lid = FX(0.2);
		pupil = FX(0.8);
		brow = FX(6);
		frown = RAD(0.34);
		quick = FX(0.5);
		shake = 1;
		hand[0] = hand[1] = HAND(4, -6, 34, 1.1, 0.2);
		break;
	case MOOD_HAUL:					// drags himself along the floor, one huge hand after the other
		gape = FX(36) + fmul(wave(f * 1100), FX(6));
		lid = 0;
		pupil = FX(0.6);
		brow = FX(6);
		frown = RAD(0.34);
		quick = FX(0.4);
		shake = 1;
		tilt = wave(wega.stride) / 7;
		for (int i = 0; i < 2; i++) {
			int beat = wega.stride + i * TURN / 2;
			fx up = maxi(0, wave(beat)), on = cosine(beat);	// off the floor for half of each stroke, and swinging forwards
			hand[i] = HAND(20, -13, 46, 1, 0.15);
			hand[i].y -= up * 34;
			hand[i].x += up * 10;
			hand[i].z += -on * 26;
			hand[i].lean = DEG(86) - fmul(up, DEG(70));
			hand[i].size = FX(1.55);
		}
		break;
	case MOOD_STUFFED:
		lid = FX(0.6);
		for (int i = 0; i < 2; i++) {
			hand[i] = HAND(3, 8, 12, 0.85, -1.15);	// rubs his belly
			hand[i].turn += wave(f * 420) / 12;
		}
		break;
	case MOOD_COLD:
		gape = FX(3) + fmul(wave(f * 6000), FX(2));	// his teeth chatter
		lid = FX(0.4);
		brow = 0;
		frown = RAD(-0.2);
		shake = 1;
		hand[0] = hand[1] = HAND(-8, 2, 14, 0.9, -0.5);	// hugs himself
		break;
	case MOOD_HOT:
		gape = FX(20) + fmul(wave(f * 800), FX(6));	// panting
		lid = FX(0.55);
		frown = RAD(-0.2);
		hand[1] = HAND(12, -26, 8, 1, 0.3);		// fans his face
		hand[1].turn += wave(f * 1900) / 5;
		break;
	}
	if (blink && lid > 0) lid = ONE;
	if (wega.tongue) gape = maxi(gape, FX(24) + wave(f * 190) * 2);	// it needs the room
	if (wega.speed) {				// arms swing as he waddles
		wega.stride += wega.speed * 6;
		tilt += wave(wega.stride) / 18;
		if (wega.mood == MOOD_CALM || wega.mood == MOOD_RAGE)
			for (int i = 0; i < 2; i++) hand[i].z += fmul(wave(wega.stride + i * TURN / 2), FX(12));
	}

	wega.gape = ease(wega.gape, gape, quick);
	wega.lid = ease(wega.lid, lid, FX(0.35));
	wega.pupil = ease(wega.pupil, pupil, FX(0.3));
	wega.brow = ease(wega.brow, brow, FX(0.3));
	wega.hop = ease(wega.hop, hop, FX(0.5));
	wega.frown += (frown - wega.frown) / 4;
	wega.tilt += (tilt - wega.tilt) / 4;
	for (int i = 0; i < 2; i++) {
		Hand *h = &wega.hand[i];
		h->x = ease(h->x, hand[i].x, FX(0.25));
		h->y = ease(h->y, hand[i].y, FX(0.25));
		h->z = ease(h->z, hand[i].z, FX(0.25));
		h->reach = ease(h->reach, hand[i].reach, FX(0.25));
		h->turn += (hand[i].turn - h->turn) / 4;
		h->lean += (hand[i].lean - h->lean) / 3;
		h->size = ease(h->size, hand[i].size, FX(0.2));
	}

	// His head and eyes follow whatever he is watching, or wander.
	fx look_x = wega.mood == MOOD_SCREAM ? 0 : fmul(wave(f * 60), FX(3)), look_y = 0;
	int turn = 0;
	if (wega.watching) {
		int off = turn_to(wega.heading, heading_to(wega.watch_x - wega.x, wega.watch_z - wega.z));
		turn = clampi(off, -DEG(38), DEG(38));
		look_x = clampi((turn - off) * 4, FX(-5), FX(5));	// his left is on the right of the screen
		look_y = clampi((wega.y + pixels(FX(120)) - wega.watch_y) * 2, FX(-4), FX(4));
	}
	wega.watching = false;
	int off = turn_to(wega.face_heading, wega.heading + turn);
	wega.face_heading += off / 8;
	wega.look_x = ease(wega.look_x, look_x, FX(0.2));
	wega.look_y = ease(wega.look_y, look_y, FX(0.2));

	// A springy body, and hair that swings after his head.
	wega.squash_speed -= fmul(wega.squash, FX(0.16)) + fmul(wega.squash_speed, FX(0.13));
	wega.squash += wega.squash_speed;
	wega.shake_x = rnd_in(-shake, shake) * FX(0.012);
	wega.shake_y = rnd_in(0, shake) * FX(0.012);
	wega.hair_speed += off / 40 + wega.squash_speed / 2 - wega.hair / 24 - wega.hair_speed / 12;
	wega.hair = clampi(wega.hair + wega.hair_speed, RAD(-0.2), RAD(0.2));
}

// ----------------------------------------------------------------- drawing
// Shifts, turns and stretches in his own pixels, 64 mesh units to one.
static void push(fx x, fx y, fx z, int angle, fx wide, fx tall) {
	glPushMatrix();
	glTranslatef32(x >> 6, y >> 6, z >> 6);
	if (angle) glRotateZi(angle);
	if (wide != ONE || tall != ONE) glScalef32(wide, tall, ONE);
}

static void put(int id, fx x, fx y, fx z, int angle, fx wide, fx tall) {
	push(x, y, z, angle, wide, tall);
	view_mesh(id, (wide < 0) != (tall < 0));
	glPopMatrix(1);
}

static u16 tint(int extra) {
	int r = 31, g = 31, b = 31;
	if (wega.mood == MOOD_RAGE || wega.mood == MOOD_LUNGE || wega.mood == MOOD_ROAR || wega.mood == MOOD_HAUL) g = 23, b = 21;
	if (wega.heat > 0) g -= wega.heat / 4, b -= wega.heat / 3;
	if (wega.heat < 0) r += wega.heat / 3, g += wega.heat / 8;
	return lit(RGB15(clampi(r + extra, 0, 31), clampi(g + extra, 0, 31), clampi(b + extra, 0, 31)), wega.room, wega.x, wega.z);
}

static fx hand_x(int side) { return elbow_x[side] + (side ? wega.hand[1].x : -wega.hand[0].x); }
static fx hand_y(int side) { return elbow_y[side] + wega.hand[side].y; }

// The upper arm stretches from his shoulder to wherever the elbow has gone.
static void sleeve(int side) {
	fx x0 = side ? SHOULDER_X : -SHOULDER_X, dx = hand_x(side) - x0, dy = hand_y(side) - SHOULDER_Y, dz = wega.hand[side].z;
	fx flat = maxi(sqrtf32(fmul(dx, dx) + fmul(dy, dy)), ONE), length = maxi(sqrtf32(fmul(flat, flat) + fmul(dz, dz)), ONE);
	glPushMatrix();
	glTranslatef32(x0 >> 6, SHOULDER_Y >> 6, 0);
	glRotateZi(-angle_of(dx, dy));
	glTranslatef32(0, 0, FX(13) >> 6);
	glRotateXi(angle_of(dz, flat));
	glScalef32(ONE, length / 14, ONE);
	glTranslatef32(0, 0, -FX(13) >> 6);
	view_mesh(WEGA_SLEEVE, false);
	glPopMatrix(1);
}

static void eye(int side) {
	fx mirror = side ? -ONE : ONE, look = side ? -wega.look_x : wega.look_x;
	push(eye_x[side], EYE_Y, 0, 0, mirror, ONE);
	#define LOOK(id, x, y, z, angle, size) \
		push(x, y, z, angle, size, size), view_mesh(id, side), glPopMatrix(1)
	LOOK(WEGA_EYE, 0, 0, 0, 0, ONE);
	LOOK(WEGA_IRIS, FX(3.4) + look, FX(1.6) + wega.look_y, 0, 0, wega.pupil);
	glColor(tint(0));
	if (wega.lid > FX(0.93)) LOOK(WEGA_SHUT, 0, 0, 0, 0, ONE);
	else if (wega.lid > FX(0.03)) LOOK(WEGA_LID, 0, FX(-17) + wega.lid * 20, FX(0.4), wega.frown, ONE);
	#undef LOOK
	glPopMatrix(1);
}

static void head(void) {
	fx shut = WIDE_OPEN - wega.gape;
	glPushMatrix();
	glTranslatef32(0, NECK_Y >> 6, 0);
	if (wega.tilt) glRotateZi(wega.tilt);
	int turn = turn_to(wega.heading, wega.face_heading);
	if (turn) glRotateYi(-turn);
	glTranslatef32(0, -NECK_Y >> 6, 0);

	u16 skin = tint(0);
	glColor(skin);
	put(WEGA_HAIRL, FX(-30), FX(-50), 0, -wega.hair, ONE, ONE);
	put(WEGA_HAIRR, FX(30), FX(-50), 0, wega.hair, ONE, ONE);
	put(WEGA_EAR, 0, 0, 0, 0, -ONE, ONE);
	put(WEGA_EAR, 0, 0, 0, 0, ONE, ONE);
	if (wega.gape > FX(3)) put(WEGA_MOUTH, 0, 0, 0, 0, ONE, (wega.gape - FX(2)) / 31);
	put(WEGA_JAW, 0, -shut, 0, 0, ONE, ONE);
	put(WEGA_TEETH, 0, mini(0, wega.gape - TEETH_SHOW), 0, 0, ONE, ONE);
	glColor(tint(8));				// his eyes catch the light
	eye(0);
	glColor(tint(8));
	eye(1);
	glColor(skin);
	put(WEGA_HEAD, 0, 0, 0, 0, ONE, ONE);
	for (int side = 0; side < 2; side++)
		put(WEGA_BROW, brow_x[side], BROW_Y + wega.brow, 0, side ? -wega.frown : wega.frown, side ? -ONE : ONE, ONE);
	put(WEGA_CAP, 0, -wega.hop, 0, 0, ONE, ONE);
	put(WEGA_MOUSTACHE, 0, FX(-12) + shut / 32, 0, wega.mood == MOOD_CHEW ? wave(wega.time * 4200) / 14 : 0, ONE, ONE);
	put(WEGA_NOSE, 0, FX(-25) + shut / 32, 0, 0, ONE, ONE);
	if (wega.glow > FX(0.1)) {			// the badge shines when he is happy
		glColor(WHITE);
		put(WEGA_LAMP, 0, -wega.hop, 0, 0, ONE, ONE);
	}
	glPopMatrix(1);
}

void wega_draw(void) {
	if (!sees(wega.room)) return;
	fx bob = wega.speed ? absi(wave(wega.stride)) / 18 : 0;
	fx scale = fmul(fmul(PIXEL >> 2, wega.size), ONE) * 64;		// one pixel is 64 mesh units

	glPushMatrix();
	glTranslatef32((wega.x + wega.shake_x) >> 2, (wega.y + bob + wega.shake_y + pixels(fmul(FX(FEET), ONE + wega.squash))) >> 2, wega.z >> 2);
	glRotateYi(TURN / 2 - wega.heading);
	fx wide = fmul(scale, ONE - wega.squash), tall = fmul(scale, ONE + wega.squash);
	glScalef32(wide, -tall, wide);

	glColor(tint(0));
	put(WEGA_BODY, 0, 0, 0, wega.speed ? -wave(wega.stride) / 30 : 0, ONE, ONE);
	sleeve(0);
	sleeve(1);
	head();
	glColor(tint(0));
	for (int side = 0; side < 2; side++) {
		const Hand *h = &wega.hand[side];
		glPushMatrix();
		glTranslatef32(hand_x(side) >> 6, hand_y(side) >> 6, h->z >> 6);
		if (h->lean) glRotateXi(-h->lean);
		if (h->turn) glRotateZi(side ? h->turn : -h->turn);
		glScalef32(h->size, fmul(h->reach, h->size), h->size);
		view_mesh(WEGA_GLOVEL + side, h->reach < 0);
		glPopMatrix(1);
	}
	glPopMatrix(1);
}

void wega_eyes(void) {
	if (!sees(wega.room)) return;
	fx s = wave(wega.face_heading), c = cosine(wega.face_heading), out = pixels(FX(24)), side = pixels(FX(15)), y = wega.y + pixels(FX(FEET) - EYE_Y);
	for (int k = -1; k < 2; k += 2)
		view_glow(wega.x + fmul(s, out) + fmul(c, k * side), y, wega.z - fmul(c, out) + fmul(s, k * side), FX(1.1) + wave(frame * 2100) / 7, RGB15(31, 28, 13), 20);
}
