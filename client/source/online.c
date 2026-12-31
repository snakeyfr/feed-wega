// A shift on the server. It sends how things stand eight times a second; in between,
// everything here glides towards the last it said. Only the player moves by itself,
// and tells the server where it went.
#include "net.h"
#include "online.h"
#include "view.h"
#include "wega.h"

#define PROTOCOL 3
#define TICKS(t) ((t) * 15 / 2)			// the server's eighths of a second, in frames
#define MOVE_GAP 12				// frames between telling it where you are
#define KEEP_ALIVE (4 * SECOND)

enum { SEND_MOVE = 1, SEND_ACT, SEND_GEAR, SEND_REPORT = 5 };
enum { HEAR_WELCOME = 1, HEAR_STATE, HEAR_END, HEAR_BYE, HEAR_VOICE, HEAR_NAME, HEAR_NOTED, HEAR_DEVICE, HEAR_BOARD, HEAR_NOTICE };
enum { SAY_PA = 1, SAY_URGENT, SAY_HONK, SAY_LUMP, SAY_SHUTTER, SAY_EATEN, SAY_SNACK, SAY_ICE, SAY_SLOT };

bool online;
Reported reported;
Score scores[3][SCORES];
static int me;
static bool inside, playing, fresh;		// fresh: nothing heard of this shift yet
static const char *why;

static u8 hits, sent[8];
static u32 sent_at, geared;
static int hush_crate, hush_hands;		// frames for which the server may not have heard yet
static int paid, gained;			// this shift, so far
static bool busy;				// Wega has his mouth full
static int wega_yaw, crate_yaw[CRATES], raider_yaw[RAIDERS], crate_user[CRATES];
static s8 item_gen[ITEMS];			// which thing was last in each place, or -1
static u32 item_hidden[ITEMS];			// until this frame: you have just taken it
static bool crate_done[CRATES];			// it has gone in already

// ------------------------------------------------------- reading a message
static const u8 *at;
static int get8(void) { return *at++; }
static int get16(void) { at += 2; return at[-2] | at[-1] << 8; }
static fx get_place(void) { return (s16)get16() * 64; }		// from sixty-fourths of a metre
static int get_yaw(void) { return get8() << 7; }

static bool gone(void) { return player.grabbed || player.killed || player.sewer; }

static void crates_in(void) {
	bool there[CRATES] = {false};
	for (int n = get8(); n--;) {
		int b = get8(), i = b & 15, kind = b >> 4 & 1, state = b >> 5;
		fx x = get_place(), z = get_place();
		int yaw = get_yaw(), user = get8();
		if (i >= CRATES) continue;
		Crate *c = &shift.crates[i];
		there[i] = true;
		if (c->state == CRATE_NONE || c->kind != kind) {
			if (state >= CRATE_RAMP && crate_done[i]) continue;
			*c = (Crate){.kind = kind, .x = x, .z = z, .heading = yaw};
		}
		if (state >= CRATE_RAMP) {
			if (c->state != (CrateState)state) c->time = 0, sfx_from(state == CRATE_RAMP ? SFX_METAL : SFX_SHOVE, 200, c->x, c->z);
		} else {
			crate_done[i] = false;
			if (c->state == CRATE_COMING && state == CRATE_REST) sfx_from(SFX_THUD, 200, x, z);
			c->y = 0;
		}
		c->state = state;
		c->to_x = x, c->to_z = z;
		crate_yaw[i] = yaw;
		crate_user[i] = user;
	}
	for (int i = 0; i < CRATES; i++) if (!there[i] && shift.crates[i].state < CRATE_RAMP) shift.crates[i].state = CRATE_NONE;
}

#define NOBODY 31				// threw it: it came out of the chute or the slot machine

static void item_new(Item *t, int state, int kind, fx x, fx z, int target, int from, int flight) {
	*t = (Item){.state = state, .kind = kind, .x = x, .z = z, .y = FX(0.02) + floor_at(x, z, false), .at = -1};
	if (state == ITEM_BELT) {
		t->y = BELT_HIGH;
		if (!fresh && z < BELT_Z0 + FX(0.4)) sfx_from(SFX_STRIPS, 150, x, z);
	} else if (state == ITEM_TONGUE) {
		tongue_at(0, &t->x, &t->y, &t->z);
		sfx_from(SFX_SPLAT, 230, t->x, t->z);
	} else if (state == ITEM_LANDED && kind == ICE && from == NOBODY && !fresh) ice_out(t, x, z);
	else if (state == ITEM_FLYING && from == NOBODY) slot_drop(t, kind, x, z);
	else if (state == ITEM_FLYING) {
		const Person *p = &people[from % PEOPLE];
		bool mine = from == me;
		t->aimed = true;
		t->at = target < RAIDERS ? target : target == RAIDERS ? -1 : room_at(x, z) == ROOM_CRUSHER ? -3 : -2;	// a Maltigi, Wega, the crusher or the floor
		t->vx = x, t->vz = z;
		t->flight = maxi(flight, 8);
		t->x = (mine ? player.x : p->x) + fmul(wave(mine ? player.yaw : p->yaw), FX(0.5));
		t->z = (mine ? player.z : p->z) - fmul(cosine(mine ? player.yaw : p->yaw), FX(0.5));
		t->y = EYE - FX(0.3) + (mine ? player.rise : p->y);
		if (flight > 20) sfx_from(SFX_WHOOSH, 170, t->x, t->z);
	}
}

static void items_in(void) {
	bool there[ITEMS] = {false};
	for (int n = get8(); n--;) {
		int b = get8(), i = b & 31, state = b >> 5, k = get8(), kind = mini(k & 31, ICE), gen = k >> 5;
		fx x = get_place(), z = get_place();
		int a = get8(), flight = get8();
		if (i >= ITEMS) continue;
		Item *t = &shift.items[i];
		there[i] = true;
		if (gen != item_gen[i]) {
			item_gen[i] = gen;
			item_hidden[i] = 0;
			item_new(t, state, kind, x, z, a & 7, a >> 3, flight);
		} else if (frame < item_hidden[i]) t->state = ITEM_NONE;
		else if (state == ITEM_BELT) {
			if (t->state == ITEM_NONE) t->state = state, t->y = BELT_HIGH, t->x = x, t->z = z;
			t->z += (z - t->z) / 4;
		} else if (state == ITEM_LANDED && (t->state != ITEM_FLYING || t->time > t->flight + 30)) t->state = state, t->x = x, t->y = FX(0.02) + floor_at(x, z, false), t->z = z;
	}
	for (int i = 0; i < ITEMS; i++) if (!there[i] && (shift.items[i].state == ITEM_BELT || shift.items[i].state == ITEM_LANDED)) shift.items[i].state = ITEM_NONE;
}

static void raiders_in(void) {
	bool there[RAIDERS] = {false};
	for (int n = get8(); n--;) {
		int b = get8(), i = b & 15, state = b >> 4;
		fx x = get_place(), z = get_place();
		int yaw = get_yaw();
		if (i >= RAIDERS) continue;
		Raider *r = &shift.raiders[i];
		there[i] = true;
		if (!r->state) *r = (Raider){.x = x, .z = z, .heading = yaw};
		if (r->state != state) r->state = state, r->time = 0;
		r->to_x = x, r->to_z = z;
		raider_yaw[i] = yaw;
	}
	for (int i = 0; i < RAIDERS; i++) if (!there[i]) shift.raiders[i].state = RAID_NONE;
}

static void people_in(void) {
	bool there[PEOPLE] = {false};
	people_count = get8();
	for (int n = people_count; n--;) {
		int i = get8() % PEOPLE, name = get8();
		fx x = get_place(), z = get_place();
		int yaw = get_yaw(), flags = get8(), carry = get8();
		Person *p = &people[i];
		if (i == me) continue;
		there[i] = true;
		if (!p->used || length2(x - p->x, z - p->z) > FX(6)) p->x = x, p->z = z, p->yaw = yaw;
		p->used = p->seen = true;
		p->name = name, p->flags = flags, p->carry = carry;
		p->to_x = x, p->to_z = z, p->to_yaw = yaw;
	}
	for (int i = 0; i < PEOPLE; i++) if (!there[i]) people[i].used = false;
}

static void said(int type, int what) {
	const Person *p = &people[what % PEOPLE];
	switch (type) {
	case SAY_PA:
		if (what < PA_COUNT) pa_call(what);
		break;
	case SAY_URGENT:
		if (what < PA_COUNT) pa_urgent(what);
		break;
	case SAY_HONK:
		if (what == me || !p->used) break;
		people[what].waving = 70;
		sfx_from_at(SFX_YELP, 230, p->x, p->z, rnd_in(850, 1250));
		break;
	case SAY_LUMP:
		shift.lump = 1;
		break;
	case SAY_SHUTTER:
		sfx_from_at(SFX_DOOR, 230, CONTAINER_FOOD_X, CONTAINER_Z, 700);
		break;
	case SAY_EATEN:
		if (what == me) break;
		sfx_from(SFX_YELP, 255, p->x, p->z);
		sfx_from(SFX_CHOMP, 255, wega.x, wega.z);
		break;
	case SAY_SNACK:
		wega_snack(what);
		break;
	case SAY_ICE:
		machine_on();
		break;
	case SAY_SLOT:
		slot_pull(what);
		break;
	}
}

static void state_in(void) {
	int hit = get8(), hit_kind = get8(), crate = get8() - 1, count = get8(), stack = get16() | get16() << 16, pay = get16(), xp = get16(), snap = get8();
	fx x = get_place(), z = get_place();
	int health = get8() * HEALTHY / 100;

	if (pay > paid || xp > gained) earn(maxi(0, pay - paid), maxi(0, xp - gained));
	paid = pay, gained = xp;

	int day = get8(), flags = get8(), time = TICKS(get16());
	shift.day = day;
	if (absi(shift.time - time) > 30) shift.time = time;
	shift.hunger = get8() * ONE;
	shift.happy = get8() * ONE;
	shift.heat = (get8() - 20) * ONE;
	shift.chance = get8();
	shift.check = get8() * SECOND;
	int event = get8();
	shift.event_time = TICKS(get16());
	if ((int)shift.event != event) {
		if (fresh && event != EVENT_RAID && event != EVENT_ATTACK) shift.event = event;
		else event_heard(shift.event, event);
	}
	shift.dark = flags & 1;
	shift.cooling_out = flags & 2;
	shift.belt = flags >> 4;
	shift.stock[FOOD] = get8();
	shift.stock[WATER] = get8();
	shift.hopper = maxi(1, get8());
	shift.want = get8();
	int brain = get8();
	get16();
	if ((int)shift.brain != brain) shift.brain = brain, shift.brain_time = 0;
	shift.goal_x = get_place(), shift.goal_z = get_place();
	wega_yaw = get_yaw();
	busy = get8();

	people_in();
	crates_in();
	items_in();
	raiders_in();
	for (int n = get8(); n--;) {
		int type = get8();
		said(type, get8());
	}
	fresh = false;

	if (!hush_hands && !gone()) {
		if (count > player.count) sfx((stack >> (count - 1) * 5 & 31) == ICE ? SFX_ICE : SFX_GRAB, 190, 128);
		player.count = mini(count, 5);
		for (int i = 0; i < player.count; i++) player.stack[i] = mini(stack >> i * 5 & 31, ICE);
	}
	if (!hush_crate && !gone() && crate != player.crate) {
		if (crate >= 0 && crate < CRATES) player_hold(crate);
		else player.crate = -1;
	}
	if (snap && !gone() && !player.climb && !player.up && !player.riding) player.x = x, player.z = z;
	if (!gone() && health != player.health) player_bitten(0, health);
	if (hit != hits) {
		hits = hit;
		if (!gone() && (hit_kind & 15) == 1) player_caught(1);
		else if (!gone() && (hit_kind & 15) == 2) player_killed(hit_kind >> 4 & 3);
	}
}

static void named(int size) {
	Person *p = &people[at[0] % PEOPLE];
	int n = clampi(size - 3, 0, NAME_LONGEST);
	p->level = at[1];
	memcpy(p->called, at + 2, n);
	p->called[n] = 0;
	p->friendly = n && lobby_friend(p->called);
	muted &= ~(1 << at[0] % PEOPLE);
}

bool score_mine(const Score *s) { return !strcmp(s->name, online ? *progress.name ? progress.name : person_name(progress.guest) : *progress.name ? progress.name : "You"); }

static void board_in(const u8 *end) {
	int which = get8() ? SCORES_HERE : SCORES_EVER, count = get8();
	if (which == SCORES_HERE) memset(scores[which], 0, sizeof(scores[which]));
	for (int i = 0; i < count && at < end; i++) {
		int n = get8();
		if (n > 15 || at + n + 4 > end || i >= SCORES) return;
		Score *s = &scores[which][i];
		memcpy(s->name, at, n), s->name[n] = 0, at += n;
		s->fed = get16(), s->fed |= (u32)get16() << 16;
	}
}

static void hear(void) {
	static u8 message[1536];
	static const char *const reasons[] = {
		"The server closed the door.", "That facility is full. Try another.", "You were away for too long.",
		"This game is too old. Please get the patch.", "Too many people are playing from your address.", "You came in from another console.",
		"You were reported, and can't play online for now.", "The person who runs the server sent you out.",
		"The server saw you do something that can't be done. Come in again.",
	};
	for (int size; (size = net_read(message, sizeof(message))) > 0;) {
		at = message + 1;
		switch (message[0]) {
		case HEAR_WELCOME:
			me = message[2] % PEOPLE;
			inside = true;
			break;
		case HEAR_STATE:
			if (playing) state_in();
			break;
		case HEAR_BYE:
			why = reasons[message[1] < 9 ? message[1] : 0];
			break;
		case HEAR_VOICE:
			if (playing) voices_hear(message[1], message[2], message + 4, size - 4);
			break;
		case HEAR_NAME:
			named(size);
			break;
		case HEAR_DEVICE:
			if (size >= 3) people[message[1] % PEOPLE].device = message[2];
			break;
		case HEAR_BOARD:
			if (size >= 3) board_in(message + size);
			break;
		case HEAR_NOTICE: {
			char words[64];
			strlcpy(words, (const char *)at, mini(size, sizeof(words)));
			if (playing) pa_bulletin(words);
			break;
		}
		case HEAR_NOTED:
			if (reported == REPORT_SENDING) reported = message[1] <= REPORT_ENOUGH ? (Reported)message[1] : REPORT_FAILED;
			break;
		}
	}
	NetState state = net_step();
	if (!why && (state == NET_FAILED || state == NET_OFF)) why = net_trouble();
}

// ----------------------------------------------------------------- talking
static void tell(int flags) {
	int x = player.x >> 6, z = player.z >> 6;
	u8 out[8] = {SEND_MOVE, x, x >> 8, z, z >> 8, player.yaw >> 7, flags, hits};
	bool urgent = out[6] != sent[6] || out[7] != sent[7], moved = memcmp(out, sent, sizeof(out));
	if (!urgent && frame - sent_at < (moved ? MOVE_GAP : KEEP_ALIVE)) return;
	if (!net_send(out, sizeof(out))) return;
	memcpy(sent, out, sizeof(sent));
	sent_at = frame;
}

void online_report(int who, const Person *p, int reason) {
	u8 out[4 + NAME_LONGEST] = {SEND_REPORT, who, reason, p->name};
	int n = strlen(p->called);
	memcpy(out + 4, p->called, n);
	reported = net_send(out, 4 + n) ? REPORT_SENDING : REPORT_FAILED;
}

static void show_gear(void) {
	u32 now = progress.gear | level_of(progress.xp, NULL, NULL) << 8 | !progress.deaf << 16;
	if (now == geared) return;
	u8 out[4] = {SEND_GEAR, now, now >> 16, now >> 8};
	if (net_send(out, sizeof(out))) geared = now;
}

void online_act(Action a, int target) {
	int x = player.x >> 6, z = player.z >> 6;
	u8 out[8] = {SEND_ACT, a, target, x, x >> 8, z, z >> 8, player.yaw >> 7};
	if (!net_send(out, sizeof(out))) return;
	switch (a) {					// what is sure to happen can be shown at once
	case ACT_DROP:
		if (player.crate >= 0) {
			Crate *c = &shift.crates[player.crate];
			c->state = crate_place(c->x, c->z) == CRATE_RAMP ? CRATE_RAMP : CRATE_REST;
			c->time = 0;
		}
		player.crate = -1;
		hush_crate = 40;
		sfx(SFX_BOOM, 70, 128);
		break;
	case ACT_TAKE:
	case ACT_PICK:
		shift.items[target].state = ITEM_NONE;
		item_hidden[target] = frame + 45;
		break;
	case ACT_FEED:
	case ACT_THROW:
	case ACT_PUT:
		if (player.count) player.count--;
		hush_hands = 30;
		break;
	case ACT_SMASH:
		sfx(SFX_SHOVE, 230, 128);
		break;
	case ACT_HONK:
		sfx_at(SFX_YELP, 220, 128, rnd_in(850, 1250));
		break;
	case ACT_BREAKER:
		player_zap();
		break;
	default:
		break;
	}
}

// ------------------------------------------------------------- frame by frame
static void glide(void) {
	for (int i = 0; i < CRATES; i++) {
		Crate *c = &shift.crates[i];
		if (!c->state || i == player.crate) continue;
		if (c->state >= CRATE_RAMP) {
			if (crate_ride(c)) crate_done[i] = true;
			continue;
		}
		const Person *p = &people[crate_user[i] % PEOPLE];
		if (c->state == CRATE_HELD && crate_user[i] < PEOPLE && p->used) {	// goes with whoever has hold of it
			c->x += (p->x + fmul(wave(p->yaw), FX(1.2)) - c->x) / 4;
			c->z += (p->z - fmul(cosine(p->yaw), FX(1.2)) - c->z) / 4;
			c->heading = p->yaw;
			if (p->speed > 40 && (frame + i * 5) % 22 == 0) sfx_from(SFX_DRAG, 100, c->x, c->z);
			continue;
		}
		c->x += (c->to_x - c->x) / 8;
		c->z += (c->to_z - c->z) / 8;
		c->heading += turn_to(c->heading, crate_yaw[i]) / 8;
	}
	for (int i = 0; i < RAIDERS; i++) {
		Raider *r = &shift.raiders[i];
		if (!r->state) continue;
		r->time++;
		r->x += (r->to_x - r->x) / 8;
		r->z += (r->to_z - r->z) / 8;
		r->heading = (r->heading + turn_to(r->heading, raider_yaw[i]) / 6) & (TURN - 1);
	}
	for (int i = 0; i < PEOPLE; i++) {
		Person *p = &people[i];
		if (!p->used) continue;
		fx was_x = p->x, was_z = p->z;
		p->x += (p->to_x - p->x) / 9;
		p->z += (p->to_z - p->z) / 9;
		p->yaw = (p->yaw + turn_to(p->yaw, p->to_yaw) / 6) & (TURN - 1);
		p->speed = length2(p->x - was_x, p->z - was_z);
		p->stride = p->speed > 40 ? p->stride + p->speed * 5 : 0;
		fx to = floor_at(p->x, p->z, p->flags & PERSON_UP);
		bool lift = p->x > LIFT_X0 - FX(0.2) && p->z < LIFT_Z1 + FX(0.2);
		p->y += lift ? clampi(to - p->y, -FX(4.3 / 110), FX(4.3 / 110)) : clampi((to - p->y) / 3, -FX(0.3), FX(0.3));
		if (p->flags & PERSON_TALK) p->talking = 20;
		if (p->waving) p->waving--;
		if (p->talking) p->talking--;
	}
}

static int flags_now(void) {
	int f = 0;
	if (player.sewer) f |= PERSON_SEWER;
	if (player.climb || player.duct || player.room == ROOM_WORKS) f |= PERSON_CLIMB;
	if (player.up) f |= PERSON_UP;
	if (player.grabbed || player.killed) f |= PERSON_EATEN;
	if (player.crate >= 0) f |= PERSON_DRAGS;
	if (player.slime) f |= PERSON_SLIME;
	if (voices_on_air()) f |= PERSON_TALK;
	return f;
}

void online_step(void) {
	if (hush_crate) hush_crate--;
	if (hush_hands) hush_hands--;
	if (shift.machine) shift.machine--;
	hear();
	glide();
	wega_follow(wega_yaw, busy);
	if (player.grabbed >= 78) {			// swallowed
		player.count = 0;
		shift.lump = 1;
		sewer_enter();
	}
	voices_step(((pen.keys & KEY_X) || panel_on_air()) && live_voice && EARS, panel_on_air());
	show_gear();
	tell(flags_now());
}

void online_idle(void) {
	hear();
	show_gear();
	tell(PERSON_AWAY);
}

// ------------------------------------------------------------ coming and going
void online_enter(int facility, const char *token) {
	char path[120];
	memset(people, 0, sizeof(people));
	inside = playing = false;
	why = NULL;
	hits = paid = gained = people_count = 0;
	geared = 0;
	last_heard = -1;
	sniprintf(path, sizeof(path), "/play/%d?name=%d&gear=%d&lv=%d&p=%d&d=%d%s%s", facility, progress.guest, progress.gear, level_of(progress.xp, NULL, NULL), PROTOCOL, DEVICE, *token ? "&s=" : "", token);
	voices_reset();
	net_call(path, true);
}

int online_waiting(void) {
	hear();
	return why ? -1 : inside;
}

void online_begin(void) {
	playing = fresh = true;
	busy = false;
	hush_crate = hush_hands = 0;
	memset(sent, 0, sizeof(sent));
	memset(item_gen, -1, sizeof(item_gen));
	memset(item_hidden, 0, sizeof(item_hidden));
	memset(crate_done, 0, sizeof(crate_done));
	wega_yaw = DEG(270);
}

void online_stop(void) {
	if (!playing) return;
	playing = false;
	voices_step(false, false);
}

void online_leave(void) {
	playing = inside = false;
	voices_reset();
	net_hang_up();
}

const char *online_why(void) { return why; }
