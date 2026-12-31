// Turns the pictures of tiles, planks, bricks and slabs into the real thing close to the player:
// every one gets its own edges, worked out from the plain squares that are there already. What
// was made is kept for as long as there is room, so standing still costs nothing. A thread of its own
// makes it, in the time that is left over: the plain ones do until it is ready.
#include "plan.h"
#include <stdlib.h>

typedef struct { float x0, y0, x1, y1; bool flat; } Rect;		// in texture pixels, 32 to a metre
typedef struct { float x, y, hx, hy; bool slant, other; } Bump;
typedef struct { u8 rects, bumps, w, h; float edge, deep; const Rect *rect; const Bump *bump; } Pattern;

static const Rect slabs[] = {{0, 0, 32, 32}}, ribs[] = {{0, 0, 64, 32}}, quarters[] = {{0, 0, 16, 16}},
	panels[] = {{0, 0, 64, 42}, {0, 42, 64, 86}, {0, 86, 64, 92}, {0, 92, 32, 122}, {32, 92, 64, 122}, {0, 122, 64, 128}}, sheets[] = {{0, 0, 64, 64}};
static const Bump treads[] = {{8, 8, 3.9f, 1.3f, true}, {0, 0, 3.9f, 1.3f, true, true}},
	louvres[] = {{32, 18, 16, 1.8f}, {32, 25, 16, 1.8f}, {32, 32, 16, 1.8f}, {32, 39, 16, 1.8f}, {3.5f, 3.5f, 1.6f, 1.6f}, {32, 3.5f, 1.6f, 1.6f}, {60.5f, 3.5f, 1.6f, 1.6f}, {3.5f, 60.5f, 1.6f, 1.6f}, {32, 60.5f, 1.6f, 1.6f}, {60.5f, 60.5f, 1.6f, 1.6f}};
static Rect small[16], boards[12], bricks[8];
static Pattern patterns[TEX_COUNT];

typedef struct { u32 from, count, used; bool never; } Kept;		// used: the last frame it was drawn in; never: too much for this console
static Kept *kept;
static HwCorner *all;
static u32 pool, pool_size, head, clock_now;
#ifdef __PSP__
static Piece *made_pieces;
const Piece *relief_pieces(u32 first) { return made_pieces + (first - pool) / PIECE; }
#define WHOLE(count) (((count) + PIECE - 1) / PIECE * PIECE)
#else
#define WHOLE(count) (count)
#endif
static int groups_count;
static enum { IDLE, COUNT, COUNTED, BUILD, BUILT } volatile job;	// COUNT and BUILD are for the thread to do
static struct { const Pattern *pattern; u32 first, count, from, made; int group; float away; } doing, wish;	// wish: the nearest one that is still plain
float port_near = 1;					// how far away it is done, in fours of metres
float port_far = 1.1f;					// and where the plainer models begin
int port_most = 50000;					// and as many as there may be
int port_drawn;						// corners in the last frame

static void pattern(int tex, int w, int h, int count, const Rect *rect, float edge, float deep) {
	patterns[tex] = (Pattern){.w = w - 1, .h = h - 1, .rects = count, .rect = rect, .edge = edge, .deep = deep * 1.024f};
}

static int maker(void *nothing);
void relief_start(HwCorner *corners, u32 first, u32 room, int groups) {
	all = corners, pool = first, pool_size = room, groups_count = groups;
	kept = calloc(groups, sizeof(Kept));
#ifdef __PSP__
	pool_size = pool_size / PIECE * PIECE, made_pieces = malloc(pool_size / PIECE * sizeof(Piece) + 1);
	if (!made_pieces) pool_size = 0;
#endif
	for (int i = 0; i < 15; i++) small[i] = (Rect){0, i * 8, 8, i < 14 ? i * 8 + 8 : 119};
	small[15] = (Rect){0, 119, 8, 128, true};		// the skirting
	for (int r = 0; r < 6; r++) for (int k = 0; k < 2; k++) {
		float x = (64 - 23 * r % 32) % 32 + k * 32;
		boards[r * 2 + k] = (Rect){x, r * 10.667f, x + 32, r * 10.667f + 10.667f};
	}
	for (int r = 0; r < 2; r++) bricks[r] = (Rect){r * 8, r * 8, r * 8 + 16, r * 8 + 8};
	pattern(TEX_FLOOR, 32, 32, 1, slabs, 0.9f, 8);
	pattern(TEX_WALL, 64, 128, 6, panels, 1.2f, 14);
	pattern(TEX_CEILING, 64, 32, 1, ribs, 2.0f, -28);
	pattern(TEX_BRICK, 16, 16, 2, bricks, 0.9f, 22);
	pattern(TEX_TILE, 8, 128, 16, small, 0.7f, 11);
	pattern(TEX_WOOD, 64, 64, 12, boards, 0.6f, 9);
	pattern(TEX_CHECKER, 16, 16, 1, quarters, 0.5f, 5);
	pattern(TEX_PLATE, 64, 64, 1, sheets, 1.5f, 12);
	patterns[TEX_PLATE].bump = louvres, patterns[TEX_PLATE].bumps = 10;
	pattern(TEX_DIAMOND, 16, 16, 0, NULL, 0, 0);
	patterns[TEX_DIAMOND].bump = treads, patterns[TEX_DIAMOND].bumps = 2;
	wish.group = -1;
	hw_thread(maker, NULL);
}

// ------------------------------------------------------------ one plain square
typedef struct {
	const HwCorner *c;
	float u, v, lu, lv;				// its place in the texture, and its size there, which may be negative
	float at[3], du[3], dv[3];			// and in the room, for each pixel of texture
	float light[4][3];
	bool across, turned;				// whether u goes from the first corner to the last; whether to go round the other way
} Square;

static HwCorner *out;					// NULL only counts
static u32 made, most;				// all of these belong to the thread

static bool square(Square *s, const HwCorner *c) {
	float a = (c[3].u - c[0].u) / 16.0f, b = (c[3].v - c[0].v) / 16.0f, d = (c[1].u - c[0].u) / 16.0f, e = (c[1].v - c[0].v) / 16.0f;
	s->c = c;
	s->across = fabsf(a) > fabsf(b);
	int last = s->across ? 3 : 1, down = s->across ? 1 : 3;
	if (!s->across) { float t = a; a = d, d = t, t = b, b = e, e = t; }
	if (fabsf(a) < 0.5f || fabsf(e) < 0.5f || fabsf(b) > 0.1f || fabsf(d) > 0.1f) return false;		// not square on to the texture
	if (abs(c[0].u + c[2].u - c[1].u - c[3].u) > 3 || abs(c[0].v + c[2].v - c[1].v - c[3].v) > 3) return false;
	if (abs(c[0].x + c[2].x - c[1].x - c[3].x) + abs(c[0].y + c[2].y - c[1].y - c[3].y) + abs(c[0].z + c[2].z - c[1].z - c[3].z) > 6) return false;
	s->u = c[0].u / 16.0f, s->v = c[0].v / 16.0f, s->lu = a, s->lv = e;
	const s16 *p = &c[0].x, *q = &c[last].x, *r = &c[down].x;
	for (int k = 0; k < 3; k++) s->at[k] = p[k], s->du[k] = (q[k] - p[k]) / a, s->dv[k] = (r[k] - p[k]) / e;
	const int order[4] = {0, down, 2, last};
	for (int i = 0; i < 4; i++) s->light[i][0] = c[order[i]].r, s->light[i][1] = c[order[i]].g, s->light[i][2] = c[order[i]].b;
	s->turned = (a * e < 0) != !s->across;
	return true;
}

static inline s8 tight(float v) { return v > 127 ? 127 : v < -127 ? -127 : v; }

// A corner at u, v, in by so many 1024ths of a metre, facing a little along u and v.
static void corner(const Square *s, HwCorner *to, float u, float v, float in, float tu, float tv, float bright) {
	float x = u - s->u, y = v - s->v, i = x / s->lu, j = y / s->lv;
	const s8 *n = s->c[0].n;
	float p[3], f[3];
	i = i < 0 ? 0 : i > 1 ? 1 : i, j = j < 0 ? 0 : j > 1 ? 1 : j;
	for (int k = 0; k < 3; k++) p[k] = s->at[k] + s->du[k] * x + s->dv[k] * y - n[k] * in / 127, f[k] = n[k] + (s->du[k] * tu + s->dv[k] * tv) * (127 / 32.0f);	// 32 of those to a pixel's width
	float up = (f[1] - n[1]) * 0.0026f + (f[0] - n[0]) * 0.0011f + (f[2] - n[2]) * 0.0007f, size = tu || tv ? 127 / sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]) : 1;
	bright *= 1 + up;
	float l[3];
	for (int k = 0; k < 3; k++) l[k] = ((s->light[0][k] * (1 - i) + s->light[3][k] * i) * (1 - j) + (s->light[1][k] * (1 - i) + s->light[2][k] * i) * j) * bright, l[k] = l[k] > 255 ? 255 : l[k];
	*to = (HwCorner){.x = lrintf(p[0]), .y = lrintf(p[1]), .z = lrintf(p[2]), .u = lrintf(u * 16), .v = lrintf(v * 16), .r = l[0], .g = l[1], .b = l[2], .a = 255, .n = {tight(f[0] * size), tight(f[1] * size), tight(f[2] * size), 0}};
}

typedef struct { float u, v, in; } Spot;

static void face(const Square *s, Spot a, Spot b, Spot c, Spot d, float tu, float tv, float deep) {
	made += 4;
	if (!out || made > most) return;
	const Spot *four[4] = {&a, &b, &c, &d};
	for (int i = 0; i < 4; i++) {
		const Spot *p = four[s->turned ? 3 - i : i];
		corner(s, out + i, p->u, p->v, p->in, tu, tv, deep && p->in == deep ? 0.72f : 1);
	}
	out += 4;
}

static void rect(const Square *s, float u0, float v0, float u1, float v1, const Rect *r, float du, float dv, float e, float deep) {
	const float x0 = r->x0 + du, y0 = r->y0 + dv, x1 = r->x1 + du, y1 = r->y1 + dv;
	if (x1 <= u0 + 0.02f || x0 >= u1 - 0.02f || y1 <= v0 + 0.02f || y0 >= v1 - 0.02f) return;
	if (r->flat) {
		float p = fmaxf(x0, u0), q = fminf(x1, u1), m = fmaxf(y0, v0), n = fminf(y1, v1);
		face(s, (Spot){p, m}, (Spot){p, n}, (Spot){q, n}, (Spot){q, m}, 0, 0, 0);
		if (y0 > v0 - 0.02f) face(s, (Spot){p, m, deep}, (Spot){p, m}, (Spot){q, m}, (Spot){q, m, deep}, 0, -1, deep);	// what is next to it is set back a little
		if (y1 < v1 + 0.02f) face(s, (Spot){p, n}, (Spot){p, n, deep}, (Spot){q, n, deep}, (Spot){q, n}, 0, 1, deep);
		return;
	}
	const float a = x0 + e, b = y0 + e, c = x1 - e, d = y1 - e;
	if (x0 >= u0 - 0.02f && x1 <= u1 + 0.02f && y0 >= v0 - 0.02f && y1 <= v1 + 0.02f) {	// all of it is here
		face(s, (Spot){a, b}, (Spot){a, d}, (Spot){c, d}, (Spot){c, b}, 0, 0, 0);
		face(s, (Spot){x0, y0, deep}, (Spot){x0, y1, deep}, (Spot){a, d}, (Spot){a, b}, -1, 0, deep);
		face(s, (Spot){c, b}, (Spot){c, d}, (Spot){x1, y1, deep}, (Spot){x1, y0, deep}, 1, 0, deep);
		face(s, (Spot){x0, y0, deep}, (Spot){a, b}, (Spot){c, b}, (Spot){x1, y0, deep}, 0, -1, deep);
		face(s, (Spot){a, d}, (Spot){x0, y1, deep}, (Spot){x1, y1, deep}, (Spot){c, d}, 0, 1, deep);
		return;
	}
	const float xs[4] = {x0, a, c, x1}, ys[4] = {y0, b, d, y1};
	for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
		float p = fmaxf(xs[i], u0), q = fminf(xs[i + 1], u1), m = fmaxf(ys[j], v0), n = fminf(ys[j + 1], v1);
		if (q - p < 0.02f || n - m < 0.02f) continue;
		#define IN(x, y) (deep * (1 - fminf(1, fmaxf(0, fminf(fminf(x - x0, x1 - x), fminf(y - y0, y1 - y)) / e))))
		face(s, (Spot){p, m, IN(p, m)}, (Spot){p, n, IN(p, n)}, (Spot){q, n, IN(q, n)}, (Spot){q, m, IN(q, m)}, i - 1, j - 1, deep);
		#undef IN
	}
}

static void bump(const Square *s, const Bump *b, float u, float v) {		// a little stud, standing out
	Spot o[4], t[4];
	static const s8 way[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
	const float k = b->slant ? 0.7071f : 1, m = b->slant ? b->other ? -0.7071f : 0.7071f : 0, up = b->slant ? -7 : -12;
	for (int i = 0; i < 4; i++) {
		float x = way[i][0] * b->hx, y = way[i][1] * b->hy, p = way[i][0] * (b->hx - 0.9f), q = way[i][1] * b->hy * 0.4f;
		o[i] = (Spot){u + x * k - y * m, v + x * m + y * k, 0}, t[i] = (Spot){u + p * k - q * m, v + p * m + q * k, up};
	}
	face(s, t[0], t[1], t[2], t[3], 0, 0, 0);
	face(s, o[0], o[1], t[1], t[0], -k, -m, 0);
	face(s, o[1], o[2], t[2], t[1], -m, k, 0);
	face(s, o[2], o[3], t[3], t[2], k, m, 0);
	face(s, o[3], o[0], t[0], t[3], m, -k, 0);
}

static void plain(const HwCorner *c) {
	made += 4;
	if (out && made <= most) memcpy(out, c, 4 * sizeof(HwCorner)), out += 4;
}

// Whether another square of these begins where this edge is.
static bool next_to(const HwCorner *all, int count, const HwCorner *me, const HwCorner *a, const HwCorner *b) {
	#define SAME(p, q) (abs((p)->x - (q)->x) + abs((p)->y - (q)->y) + abs((p)->z - (q)->z) < 4)
	for (const HwCorner *c = all; c < all + count; c += 4) {
		if (c == me || c[0].n[0] != me->n[0] || c[0].n[1] != me->n[1] || c[0].n[2] != me->n[2]) continue;
		for (int i = 0; i < 4; i++) if (SAME(a, &c[(i + 1) & 3]) && SAME(b, &c[i])) return true;
	}
	#undef SAME
	return false;
}

// Closes the ends of the grooves at the edges, or what is behind the wall shows through them.
static void ends(const Square *s, const HwCorner *all, int count, float u0, float v0, float u1, float v1, float deep) {
	const float mid_u = (u0 + u1) / 2, mid_v = (v0 + v1) / 2;
	for (int i = 0; i < 4; i++) {
		const HwCorner *a = &s->c[i], *b = &s->c[(i + 1) & 3];
		if (next_to(all, count, s->c, a, b)) continue;
		const float u = (a->u + b->u) / 32.0f, v = (a->v + b->v) / 32.0f;
		if (abs(a->u - b->u) < abs(a->v - b->v)) {
			if (u < mid_u) face(s, (Spot){u0, v0}, (Spot){u0, v1}, (Spot){u0, v1, deep}, (Spot){u0, v0, deep}, 0, 0, deep);
			else face(s, (Spot){u1, v0, deep}, (Spot){u1, v1, deep}, (Spot){u1, v1}, (Spot){u1, v0}, 0, 0, deep);
		} else {
			if (v < mid_v) face(s, (Spot){u0, v0}, (Spot){u0, v0, deep}, (Spot){u1, v0, deep}, (Spot){u1, v0}, 0, 0, deep);
			else face(s, (Spot){u0, v1, deep}, (Spot){u0, v1}, (Spot){u1, v1}, (Spot){u1, v1, deep}, 0, 0, deep);
		}
	}
}

static void work(const Pattern *p, const HwCorner *c, int count) {
	const int w = p->w + 1, h = p->h + 1, squares = count;
	const HwCorner *const first = c;
	for (; count > 0; count -= 4, c += 4) {
		Square s;
		if (!square(&s, c)) {
			plain(c);
			continue;
		}
		float u0 = fminf(s.u, s.u + s.lu), u1 = fmaxf(s.u, s.u + s.lu), v0 = fminf(s.v, s.v + s.lv), v1 = fmaxf(s.v, s.v + s.lv);
		if (!p->rects) plain(c);
		else ends(&s, first, squares, u0, v0, u1, v1, p->deep);
		for (int j = floorf(v0 / h) - 1; j * h < v1; j++) for (int i = floorf(u0 / w) - 1; i * w < u1; i++) {
			for (int k = 0; k < p->rects; k++) rect(&s, u0, v0, u1, v1, &p->rect[k], i * w, j * h, p->edge, p->deep);
			for (int k = 0; k < p->bumps; k++) {
				float u = p->bump[k].x + i * w, v = p->bump[k].y + j * h;
				if (u >= u0 && u < u1 && v >= v0 && v < v1) bump(&s, &p->bump[k], u, v);
			}
		}
	}
}

static volatile bool closing, closed;
void relief_stop(void) {				// the thread may not outlive the game
	if (!kept) return;
	closing = true;
	for (int i = 0; i < 1000 && !closed; i++) hw_nap();
	hw_nap();
}

static int maker(void *nothing) {
	for (; !closing; hw_nap()) {
		if (job == COUNT) {
			out = NULL, made = 0;
			work(doing.pattern, all + doing.first, doing.count);
			doing.made = made;
			__sync_synchronize();
			job = COUNTED;
		} else if (job == BUILD) {
			most = doing.made, out = all + pool + doing.from, made = 0;
			work(doing.pattern, all + doing.first, doing.count);
#ifdef __PSP__
			for (u32 i = 0; i < doing.made; i += PIECE) piece_round(&made_pieces[(doing.from + i) / PIECE], all + pool + doing.from + i, mini(PIECE, doing.made - i));
#endif
			__sync_synchronize();
			job = BUILT;
		}
	}
	closed = true;
	return 0;
}

// ------------------------------------------------------------- keeping them
static bool room_for(u32 size) {
	if (head + size > pool_size) head = 0;
	for (int i = 0; i < groups_count; i++) {
		Kept *o = &kept[i];
		if (!o->count || o->from >= head + size || o->from + o->count <= head) continue;
		if (clock_now - o->used < 4) return false;	// it may still be on its way to the screen
		o->count = 0;
	}
	return true;
}

static void hand_over(void) {				// what the thread did, and what it is to do next
	if (job == COUNTED) {
		if (doing.made > pool_size / 3 || doing.made > (hw_fast ? 40000 : 12000)) kept[doing.group].never = true, job = IDLE;
		else if (!doing.made) kept[doing.group].never = true, job = IDLE;
		else if (room_for(WHOLE(doing.made))) {
			doing.from = head, head += WHOLE(doing.made);
			__sync_synchronize();
			job = BUILD;
		}
	} else if (job == BUILT) {
		hw_models_ready(pool + doing.from, doing.made);
		kept[doing.group].from = doing.from, kept[doing.group].count = doing.made, kept[doing.group].used = clock_now;
		job = IDLE;
	}
	if (job == IDLE && wish.group >= 0) {
		doing = wish;
		__sync_synchronize();
		job = COUNT;
	}
	wish.group = -1;
}

void relief_frame(void) {				// a little at a time, and no more than the graphics hardware keeps up with
	static float slow;
	clock_now++;
	hand_over();
	slow += (hw_drawing() - slow) / 16;
	static const float reach[] = {1, 0.8f, 0.55f, 0.3f}, share[] = {1, 0.8f, 0.6f, 0.45f};
#ifdef __WIIU__
	const float furthest = 4.5f * reach[port_ease], plain = 8;
	const int limit = 300000 * share[port_ease];		// corners in a frame, everything included
#elif defined __PSP__
	const float furthest = (hw_fast ? 1.5f : 0.3f) * reach[port_ease], plain = hw_fast ? 1.6f : 0.8f;
	const int limit = (hw_fast ? 24000 : 17000) * share[port_ease];	// of those in view
#else
	const float furthest = (hw_fast ? 2.6f : 1.5f) * reach[port_ease], plain = port_fine ? 4.0f : hw_fast ? 2.6f : 1.1f;
	const int limit = (port_fine ? 140000 : hw_fast ? 100000 : 56000) * share[port_ease];
#endif
	port_most = limit;
#ifdef __PSP__
	const float most = 9, least = 7;		// the processor needs some of each picture's time first
#else
	const float most = 12.5f, least = 9.5f;
#endif
	if (slow > most || port_drawn > limit) {
		if (port_near < 0.8f) port_far = fmaxf(plain * 0.6f, port_far * 0.98f);
		port_near = fmaxf(0.3f, port_near * 0.97f);
	} else if (slow < least && port_drawn < limit * 4 / 5) {
		if (port_far < plain) port_far = fminf(plain, port_far * 1.01f);
		else port_near = port_near > furthest ? port_near * 0.98f : fminf(furthest, port_near * 1.01f);
	}
}

// Where the finer version of a group is, or false if the plain one has to do.
bool relief_find(int group, int tex, float away, u32 first, u32 count, u32 *from, u32 *many) {
	const Pattern *p = tex < TEX_COUNT ? &patterns[tex] : NULL;
	Kept *k = &kept[group];
	if (!p || !(p->rects | p->bumps) || !pool_size || k->never) return false;
	if (!k->count) {
		if (wish.group < 0 || away < wish.away) wish.pattern = p, wish.first = first, wish.count = count, wish.group = group, wish.away = away;
		return false;
	}
	k->used = clock_now;
	*from = pool + k->from, *many = k->count;
	return true;
}
