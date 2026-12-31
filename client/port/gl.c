// The DS's 3D drawing, turned into one list of squares seen from the camera. What never changes
// (the facility, and the parts of Wega) is with the graphics hardware from the start.
#include "plan.h"
#include <stdlib.h>

#define DEEP 32
#define BATCHES 4000
#define FLATS 1500
#define MODELS 300
#define LAMPS 120

typedef struct { float m[12]; } Mat;			// three rows of four
typedef struct { s16 tex; bool solid; HwVertex v[4]; } Flat;

s16 port_wave[4097];
float port_dark = 1;
static Mat stack[DEEP], *now = stack, camera;
static bool lens, flushed = true;			// lens: the projection is being set
static float tall = 1.732f;
static HwVertex *corners;
static int most, used, corner;
static HwBatch firm[BATCHES], sheer[BATCHES], all[BATCHES * 2 + 64];
static HwModel models[MODELS];
static int firm_count, sheer_count, flat_count, all_count, model_count;
static Flat flats[FLATS];
static HwLight lights[HW_LIGHTS];
static float strength[HW_LAMPS];
#ifdef PROFILE
int prof_model[200], prof_parts[4];
float prof_him;
#endif
static bool close;				// what comes next may be right beside the camera; only a PSP minds
static int light_count, meshed;			// meshed: corners in this frame that were built beforehand
static int tex = TEX_NONE, cull, alpha = 31;
static HwVertex next;					// its colour and place in the texture

static struct { u32 first, count; } tables[160];
static int parts;					// of Wega; after them come the same again, simpler
static struct { u32 tex, first, count, far_first, far_count; float x, y, z, reach; } *groups;	// reach: as far as anything in it is from there
static struct { float x, y, z, power; } lamps[LAMPS];
static u32 hung[64], hung_from[64];
#ifdef __WIIU__
#define ROUNDER(much) 4.0f			// how much rounder things are than on the least console, for sharper pictures
#elif defined __PSP__
#define ROUNDER(much) (hw_fast ? 1.2f : 0.5f)
#else
#define ROUNDER(much) (hw_fast ? much : 1)
#endif
bool port_fine;					// the finer models are in

// How much of the lamps each surface reflects.
static const struct { u16 w, h; float shine; } looks[TEX_COUNT + 1] = {
#define SHINE_FLOOR 0.55f
#define SHINE_WALL 0.16f
#define SHINE_CEILING 0.0f
#define SHINE_HAZARD 0.40f
#define SHINE_BRICK 0.10f
#define SHINE_SLUDGE 0.90f
#define SHINE_PLATE 0.60f
#define SHINE_BELT 0.25f
#define SHINE_TILE 0.50f
#define SHINE_WOOD 0.45f
#define SHINE_CARPET 0.0f
#define SHINE_DIAMOND 0.60f
#define SHINE_TONGUE 0.85f
#define SHINE_FLESH 0.80f
#define SHINE_CHECKER 0.60f
#define SHINE_MAT 0.05f
#define SHINE_PROPS 0.18f
#define SHINE_MORE 0.12f
#define SHINE_WEGA 0.30f
#define SHINE_WORDS 0.0f
#define SHINE_ICONS -1.0f
#define SHINE_FONT -1.0f
#define SHINE_GLOW -1.0f
#define X(NAME, format, w, h, ...) {w, h, SHINE_##NAME},
	TEXTURES(X)
#undef X
	{1, 1, 0.15f},
};

static void damaged(void) {
	fprintf(stderr, "The game's files are damaged.\n");
	exit(1);
}

#ifdef __PSP__
// Its graphics hardware takes places in a texture without a sign, so where one repeats they start a bit further on.
static void from_nothing(HwCorner *built, u32 many) {
	for (u32 g = 0; g < many; g++) for (int far = 0; far < 2; far++) {
		HwCorner *c = built + (far ? groups[g].far_first : groups[g].first), *end = c + (far ? groups[g].far_count : groups[g].count);
		const int w = looks[groups[g].tex].w * 16, h = looks[groups[g].tex].h * 16;
		if (groups[g].tex >= TEX_PROPS || (far && groups[g].far_first == groups[g].first)) continue;
		for (; c < end; c += 4) {
			int u = 0, v = 0;
			while (mini(mini(c[0].u, c[1].u), mini(c[2].u, c[3].u)) + u < w / 2) u += w;
			while (mini(mini(c[0].v, c[1].v), mini(c[2].v, c[3].v)) + v < h / 2) v += h;
			for (int i = 0; i < 4; i++) c[i].u += u, c[i].v += v;
		}
	}
}

// And it leaves out squares that reach too far beyond the picture. What could do that goes to the
// others of this frame, seen from the camera, and hw_video.c cuts those to fit. That is a lot of work for
// a PSP, so everything is in pieces of sixteen squares that lie together, each with a ball round it: only
// the few that are right beside the camera are done that way, and what is not in view is left out.
typedef struct { HwCorner c[4]; } Four;
static Piece *pieces;
static u32 (*piece_from)[2];				// of each group, near and far
static struct { u32 first; u16 count; s16 tex; } later[600];	// what is beside the camera, once the rest is in
static int later_count;

static void gather(Four *all, int count) {		// so that every sixteen lie together
	if (count <= PIECE / 4) return;
	const int half = (count / (PIECE / 4) + 1) / 2 * (PIECE / 4);
	int lo[3] = {99999, 99999, 99999}, hi[3] = {-99999, -99999, -99999}, axis = 0;
	#define SPOT(i, k) ((&all[i].c[0].x)[k] + (&all[i].c[2].x)[k])
	for (int i = 0; i < count; i++) for (int k = 0; k < 3; k++) lo[k] = mini(lo[k], SPOT(i, k)), hi[k] = maxi(hi[k], SPOT(i, k));
	for (int k = 1; k < 3; k++) if (hi[k] - lo[k] > hi[axis] - lo[axis]) axis = k;
	for (int from = 0, to = count - 1; from < to;) {		// the lower half to the front, in any order
		const int mid = SPOT((from + to) / 2, axis);
		int i = from, j = to;
		while (i <= j) {
			while (SPOT(i, axis) < mid) i++;
			while (SPOT(j, axis) > mid) j--;
			if (i <= j) { const Four t = all[i]; all[i++] = all[j], all[j--] = t; }
		}
		if (half <= j) to = j;
		else if (half >= i) from = i;
		else break;
	}
	#undef SPOT
	gather(all, half), gather(all + half, count - half);
}

void piece_round(Piece *p, const HwCorner *c, int count) {
	int lo[3] = {99999, 99999, 99999}, hi[3] = {-99999, -99999, -99999}, most = 0;
	for (int i = 0; i < count; i++) for (int k = 0; k < 3; k++) { const int v = (&c[i].x)[k]; if (v < lo[k]) lo[k] = v; if (v > hi[k]) hi[k] = v; }
	for (int k = 0; k < 3; k++) p->at[k] = (lo[k] + hi[k]) / 2;
	for (int i = 0; i < count; i++) {
		int far = 0;
		for (int k = 0; k < 3; k++) { const int d = ((&c[i].x)[k] - p->at[k]) >> 3; far += d * d; }	// there is room for these in 32 bits
		most = maxi(most, far);
	}
	p->reach = mini(65535, (int)(sqrtf(most) * 8) + 24);
}

static bool in_pieces(HwCorner *built, u32 many) {
	u32 count = 0;
	free(pieces), free(piece_from);
	piece_from = malloc(many * sizeof(*piece_from));
	if (!piece_from) return false;
	for (u32 g = 0; g < many; g++) {
		const bool same = groups[g].far_first == groups[g].first;
		piece_from[g][0] = count, count += (groups[g].count + PIECE - 1) / PIECE;
		piece_from[g][1] = same ? piece_from[g][0] : count;
		if (!same) count += (groups[g].far_count + PIECE - 1) / PIECE;
	}
	pieces = malloc(count * sizeof(Piece));
	if (!pieces) return false;
	for (u32 g = 0; g < many; g++) for (int far = 0; far < 2; far++) {
		if (far && groups[g].far_first == groups[g].first) continue;
		HwCorner *c = built + (far ? groups[g].far_first : groups[g].first);
		const int n = far ? groups[g].far_count : groups[g].count;
		gather((Four *)c, n / 4);
		for (int i = 0; i < n; i += PIECE) piece_round(&pieces[piece_from[g][far] + i / PIECE], c + i, mini(PIECE, n - i));
	}
	return true;
}

// How far to the side a corner may be for each metre ahead, as in hw_video.c.
static float slope_x(void) { return 1700.0f * hw_wide / (tall * 192 * 240); }
static float slope_y(void) { return 1700.0f / (tall * 136); }
static bool risky(float x, float y, float z, float reach) {	// z: ahead
	return z < reach + 0.05f || fabsf(x) + (slope_x() + 0.5f) * reach > slope_x() * z || fabsf(y) + (slope_y() + 0.5f) * reach > slope_y() * z;
}
static HwVertex *more(int count);
static void loose(const HwModel *model, const HwCorner *from, int count) {
	const float *m = model->m, side = hw_wide / 192.0f / tall * 1.02f, high = 1.02f / tall, to_u = 1 / (16.0f * looks[tex].w), to_v = 1 / (16.0f * looks[tex].h);
	const HwCorner *end = from + count;
	const int r = fminf(1, model->light[0]) * 256, g = fminf(1, model->light[1]) * 256, b = fminf(1, model->light[2]) * 256;
	float k[12], turn[12];
	for (int i = 0; i < 12; i++) k[i] = i % 4 == 3 ? m[i] : m[i] / 4096;
	const float grown = 1 / sqrtf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8] + 1e-12f);
	for (int i = 0; i < 12; i++) turn[i] = m[i] * grown;
	for (; from < end; from += 4) {
		float at[4][3];
		int behind = 0, left = 0, right = 0, under = 0, above = 0;
		for (int i = 0; i < 4; i++) {
			const float x = from[i].x, y = from[i].y, z = from[i].z;
			at[i][0] = k[0] * x + k[1] * y + k[2] * z + k[3], at[i][1] = k[4] * x + k[5] * y + k[6] * z + k[7], at[i][2] = k[8] * x + k[9] * y + k[10] * z + k[11];
			const float ahead = -at[i][2];
			behind += ahead < 0.04f, left += at[i][0] < -ahead * side, right += at[i][0] > ahead * side, under += at[i][1] < -ahead * high, above += at[i][1] > ahead * high;
		}
		if (behind == 4 || left == 4 || right == 4 || under == 4 || above == 4) continue;
		HwVertex *to = more(4);
		if (!to) return;
		for (int i = 0; i < 4; i++) {
			const HwCorner *c = from + i;
			to[i] = (HwVertex){.u = c->u * to_u, .v = c->v * to_v, .r = c->r * r >> 8, .g = c->g * g >> 8, .b = c->b * b >> 8, .a = c->a, .x = at[i][0], .y = at[i][1], .z = at[i][2]};
			for (int n = 0; n < 3; n++) to[i].n[n] = turn[n * 4] * c->n[0] + turn[n * 4 + 1] * c->n[1] + turn[n * 4 + 2] * c->n[2];
		}
	}
}
static HwCorner *all_built;

// One group's pieces: those in view go to the graphics hardware, and those beside the camera are kept for later.
static HwBatch *batch(int model, int first);
static void pieces_out(const HwModel *model, u32 first, u32 count, const Piece *p) {
	const float *m = model->m, high = 1 / tall, side = high * hw_wide / 192, along_y = sqrtf(1 + high * high), along_x = sqrtf(1 + side * side);
	const float grown = sqrtf(fmaxf(fmaxf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8], m[1] * m[1] + m[5] * m[5] + m[9] * m[9]), m[2] * m[2] + m[6] * m[6] + m[10] * m[10])) / 4096;
	const float sx = slope_x(), sy = slope_y();
	float k[12];
	for (int i = 0; i < 12; i++) k[i] = i % 4 == 3 ? m[i] : m[i] / 4096;
	HwBatch *to = NULL;
#ifdef PIECETEST
	extern int piece_test;
	extern int piece_fault;
	if (piece_fault && !piece_test && count > 256) first += 64, count -= 64;		// on purpose, to see that it is noticed
	if (piece_test == 1) { meshed += count, close = true, loose(model, all_built + first, count), close = false; return; }	// everything the slow and careful way
#endif
	for (int n; count; first += n, count -= n, p++) {
		n = count < PIECE ? count : PIECE;
		const float a = p->at[0], b = p->at[1], c = p->at[2], r = p->reach * grown;
		const float z = -(k[8] * a + k[9] * b + k[10] * c + k[11]);
		if (z < -r) continue;
		const float x = fabsf(k[0] * a + k[1] * b + k[2] * c + k[3]), y = fabsf(k[4] * a + k[5] * b + k[6] * c + k[7]);
		if (x - z * side > r * along_x + 0.01f || y - z * high > r * along_y + 0.01f) continue;
		meshed += n;
		if (z < r + 0.05f || x + (sx + 0.5f) * r > sx * z || y + (sy + 0.5f) * r > sy * z) {
			if (later_count < (int)(sizeof(later) / sizeof(*later))) later[later_count].first = first, later[later_count].tex = tex, later[later_count++].count = n;
			continue;
		}
		if (!to || to->first + to->count != (int)first) to = batch(model - models, first);
		if (to) to->count += n;
	}
}
#endif

// What never changes. extra: room for what relief.c makes.
static bool world_load(FILE *f, u32 size, u32 extra) {
	const long from = ftell(f);
	u32 head[4], rooms;
	bool good = false;
	if (fread(head, 4, 4, f) != 4 || memcmp(head, "WEG3", 4) || head[1] > 160 || fread(&rooms, 4, 1, f) != 1 || rooms > 63) goto done;
	fread(hung, 4, rooms, f);
	for (u32 i = 0; i < rooms; i++) hung_from[i + 1] = hung_from[i] + hung[i];
	if (hung_from[rooms] > LAMPS) goto done;
	fread(lamps, 16, hung_from[rooms], f);
	fread(tables, 8, head[1], f);
	parts = (head[1] - (SEWER + 1)) / 2;
	free(groups);
	groups = malloc(head[2] * sizeof(*groups));
	if (!groups || fread(groups, sizeof(*groups), head[2], f) != head[2]) goto done;
	fseek(f, from + size - head[3] * sizeof(HwCorner), SEEK_SET);
	HwCorner *built = hw_models(head[3] + extra);
#ifdef __PSP__
	all_built = built;
#endif
	if (!built || fread(built, sizeof(HwCorner), head[3], f) != head[3]) goto done;
#ifdef __PSP__
	from_nothing(built, head[2]);
	if (!in_pieces(built, head[2])) goto done;
#endif
	hw_models_ready(0, head[3]);
	relief_start(built, head[3], extra, head[2]);
	good = true;
done:
	fclose(f);
	return good;
}

void port_load(void) {
	static const struct { const char *name; bool repeats; } list[TEX_COUNT] = {
#define X(NAME, format, w, h, flags, name, colours) {#name, ((flags) & GL_TEXTURE_WRAP_S) != 0},
		TEXTURES(X)
#undef X
	};
	for (int i = 0; i <= 4096; i++) port_wave[i] = lrintf(sinf(i * (float)M_PI / 2048) * 4096);
	for (int i = 0; i < TEX_COUNT; i++) hw_texture(i, list[i].name, looks[i].w, looks[i].h, list[i].repeats);

	u32 size;
	FILE *f = hw_fast ? pack_file("world.bin", &size) : NULL;	// the older models have no time for more
	if (f && world_load(f, size, 640000)) {
		port_fine = true;
		return;
	}
	char path[64];
#ifdef __PSP__					// the later models have the memory for finer ones
	if (hw_fast && (f = fopen("fine_world.bin", "rb"))) {
		fseek(f, 0, SEEK_END), size = ftell(f), rewind(f);
		if (world_load(f, size, 300000)) return;
	}
#endif
	snprintf(path, sizeof(path), "%sworld.bin", hw_files);
	if (!(f = fopen(path, "rb"))) damaged();
	fseek(f, 0, SEEK_END), size = ftell(f), rewind(f);
#ifdef __WIIU__					// the finer models are its own
	port_fine = true;
#endif
#ifdef __WIIU__
	const u32 room = 1200000;
#elif defined __PSP__				// the first model has no memory for finer ones
	const u32 room = hw_fast ? 200000 : 0;
#else
	const u32 room = port_fine ? 640000 : hw_fast ? 420000 : 130000;
#endif
	if (!world_load(f, size, room)) damaged();
}

void port_use(int which) { tex = which; }

// ---------------------------------------------------------------- matrices
void glMatrixMode(int mode) { lens = mode == GL_PROJECTION; }
void glResetMatrixStack(void) { now = stack; }
void glPushMatrix(void) { if (now < stack + DEEP - 1) now[1] = now[0], now++; }
void glPopMatrix(int count) { now = now - count < stack ? stack : now - count; }
void glLoadMatrix4x4(const m4x4 *m) { if (lens && m->m[5] > 0) tall = m->m[5] / 4096.0f; }
void glLoadIdentity(void) { if (!lens) *now = (Mat){{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}}; }

void glTranslatef32(s32 x, s32 y, s32 z) {
	float *m = now->m, a = x / 4096.0f, b = y / 4096.0f, c = z / 4096.0f;
	for (int r = 0; r < 12; r += 4) m[r + 3] += m[r] * a + m[r + 1] * b + m[r + 2] * c;
}
void glScalef32(s32 x, s32 y, s32 z) {
	float *m = now->m;
	for (int r = 0; r < 12; r += 4) m[r] *= x / 4096.0f, m[r + 1] *= y / 4096.0f, m[r + 2] *= z / 4096.0f;
}
static void turn(int angle, int a, int b) {		// column a towards column b
	float *m = now->m, t = angle * ((float)M_PI * 2 / 32768), s = sinf(t), c = cosf(t);
	for (int r = 0; r < 12; r += 4) {
		float p = m[r + a], q = m[r + b];
		m[r + a] = p * c + q * s, m[r + b] = q * c - p * s;
	}
}
void glRotateXi(int angle) { turn(angle, 1, 2); }
void glRotateYi(int angle) { turn(angle, 2, 0); }
void glRotateZi(int angle) { turn(angle, 0, 1); }

// ----------------------------------------------------------------- squares
static inline u8 wide(int c) { return c << 3 | c >> 2; }

void glPolyFmt(u32 format) {
	cull = format & POLY_CULL_NONE ? CULL_NONE : format & POLY_CULL_FRONT ? CULL_FRONT : CULL_BACK;
	alpha = format >> 16 & 31;
	next.a = alpha * 255 / 31;
}
void glColor(u16 c) { next.r = wide(c & 31), next.g = wide(c >> 5 & 31), next.b = wide(c >> 10 & 31); }
void glTexCoord2t16(int u, int v) { next.u = u / (16.0f * looks[tex].w), next.v = v / (16.0f * looks[tex].h); }
void glBegin(int what) { corner = 0; }


static HwBatch *batch(int model, int first) {		// one like the last, or a new one
	bool blend = alpha < 31 || tex == TEX_GLOW || tex == TEX_FONT || tex == TEX_ICONS;	// those have soft edges
	HwBatch *list = blend ? sheer : firm;
	int *n = blend ? &sheer_count : &firm_count;
	s16 which = tex == TEX_NONE ? -1 : tex;
	HwBatch *b = *n ? &list[*n - 1] : NULL;
	if (b && b->tex == which && b->cull == cull && b->model == model && b->close == close && b->first + b->count == first) return b;
	if (*n == BATCHES) return NULL;
	b = &list[(*n)++];
	*b = (HwBatch){.tex = which, .model = model, .cull = cull, .blend = blend, .close = close, .shine = looks[tex].shine, .first = first};
	return b;
}

static HwVertex *more(int count) {			// room for some squares that all look alike
	if (!corners || used + count > most) return NULL;
	HwBatch *b = batch(-1, used);
	if (!b) return NULL;
	b->count += count;
	used += count;
	return corners + used - count;
}

static inline void place(HwVertex *v, float x, float y, float z) {
	const float *m = now->m;
	v->x = m[0] * x + m[1] * y + m[2] * z + m[3];
	v->y = m[4] * x + m[5] * y + m[6] * z + m[7];
	v->z = m[8] * x + m[9] * y + m[10] * z + m[11];
}

static inline void face(HwVertex *v, float x, float y, float z) {	// from any length
	float k = 127 / sqrtf(x * x + y * y + z * z + 1e-12f);
	v->n[0] = x * k, v->n[1] = y * k, v->n[2] = z * k, v->n[3] = 0;
}

void glVertex3v16(int x, int y, int z) {
	static HwVertex four[4];
	four[corner] = next;
	place(&four[corner], x / 4096.0f, y / 4096.0f, z / 4096.0f);
	if (++corner < 4) return;
	corner = 0;
#ifdef __PSP__
	const float sx = slope_x(), sy = slope_y();
	for (int i = 0; i < 4 && !close; i++) close = four[i].z > -0.05f || fabsf(four[i].x) > -four[i].z * sx || fabsf(four[i].y) > -four[i].z * sy;
#endif
	HwVertex *to = more(4);
	close = false;
	if (!to) return;
	float ax = four[2].x - four[0].x, ay = four[2].y - four[0].y, az = four[2].z - four[0].z, bx = four[3].x - four[1].x, by = four[3].y - four[1].y, bz = four[3].z - four[1].z;
	float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
	if (nx * four[0].x + ny * four[0].y + nz * four[0].z > 0) nx = -nx, ny = -ny, nz = -nz;	// towards the camera
	for (int i = 0; i < 4; i++) face(&four[i], nx, ny, nz);
	memcpy(to, four, sizeof(four));
}

void port_mesh(int which, float r, float g, float b) {
	if (model_count == MODELS) return;
#ifdef __PSP__
	later_count = 0;
#endif
	ON(P_MESH)
	HwModel *m = &models[model_count++];
	memcpy(m->m, now->m, sizeof(m->m));
	m->light[0] = r, m->light[1] = g, m->light[2] = b;
	const float high = 1 / tall, side = high * hw_wide / 192, along_y = sqrtf(1 + high * high), along_x = sqrtf(1 + side * side);
	for (u32 i = 0; i < tables[which].count; i++) {
		const u32 g = tables[which].first + i;
		const float reach = groups[g].reach, *at = m->m;
		u32 first = groups[g].first, count = groups[g].count;
		if (reach < 50) {				// leave out what is not in view
			float x = at[0] * groups[g].x + at[1] * groups[g].y + at[2] * groups[g].z + at[3], y = at[4] * groups[g].x + at[5] * groups[g].y + at[6] * groups[g].z + at[7], z = -(at[8] * groups[g].x + at[9] * groups[g].y + at[10] * groups[g].z + at[11]);
			if (z < -reach || fabsf(x) - z * side > reach * along_x + 0.03f || fabsf(y) - z * high > reach * along_y + 0.03f) continue;
			const float away = sqrtf(x * x + y * y + z * z) - reach;
			const bool full = meshed + (int)count > port_most * 3 / 4;	// the nearest rooms come first
#ifdef __PSP__
			const bool over = meshed > port_most;	// then not even what is all round you can be fine
#else
			const bool over = false;
#endif
			if (away > port_far || (full && (away > 0.25f || over))) first = groups[g].far_first, count = groups[g].far_count;
			else if (away < port_near && !full) {
				u32 finer, many;
				if (relief_find(g, groups[g].tex, away, first, count, &finer, &many) && meshed + (int)many < port_most) first = finer, count = many;
			}
		}
		tex = groups[g].tex;
#ifdef __PSP__
		pieces_out(m, first, count, first == groups[g].first ? pieces + piece_from[g][0] : first == groups[g].far_first ? pieces + piece_from[g][1] : relief_pieces(first));
#else
		meshed += count;
		HwBatch *to = batch(model_count - 1, first);
		if (to) to->count += count;
#endif
	}
#ifdef __PSP__
	ON(P_LOOSE)
	close = true;
	for (int i = 0; i < later_count; i++) tex = later[i].tex, loose(m, all_built + later[i].first, later[i].count);
	close = false;
	OFF(P_LOOSE)
#endif
	OFF(P_MESH)
}
void port_part(int id, bool mirrored) {			// of Wega, in the colour chosen last
	glPolyFmt(POLY_ALPHA(31) | (mirrored ? POLY_CULL_FRONT : POLY_CULL_BACK));
#ifdef PROFILE
	prof_him = now->m[11];
#endif
#ifdef __PSP__
	static const float plain[2][HW_EASIEST + 1] = {{1.0f, 0.8f, 0.5f, 0}, {1.4f, 1.0f, 0.6f, 0}};	// the finest of him is more than all of the room round him
	if (now->m[11] < -plain[hw_fast][port_ease]) id += parts;
#else
	if (now->m[11] < (hw_fast ? -2.2f : -1.0f)) id += parts;
#endif
	port_mesh((SEWER + 1) + id, next.r / 255.0f, next.g / 255.0f, next.b / 255.0f);
}

// ------------------------------------------------------------------ blocks
// A block with rounded edges: each face is a grid whose outer rows go round the edge, and the
// finer the grid the rounder. The same grid makes the round shapes.
static const s8 out[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};		// as in view_block
static const struct { u8 u, v; bool back_u, back_v; } ways[6] = {{0, 1, 0, 1}, {0, 1, 1, 1}, {2, 1, 1, 1}, {2, 1, 0, 1}, {0, 2, 0, 0}, {0, 2, 0, 1}};
#define SOFT 3						// rows round an edge at most
#define SIDE (2 * SOFT + 2)

static void grid(HwVertex *to, const HwVertex *from, int w, int h, bool turned) {
	for (int j = 0; j + 1 < h; j++) for (int i = 0; i + 1 < w; i++, to += 4) {
		const HwVertex *a = from + j * w + i;
		to[0] = a[0], to[turned ? 3 : 1] = a[w], to[2] = a[w + 1], to[turned ? 1 : 3] = a[1];
	}
}

// Is any of a ball in view? The two eyes of a picture with depth are a little beside the camera.
static bool in_view(float x, float y, float z, float reach) {
	static float for_tall, high, side, along_x, along_y;
	if (for_tall != tall) for_tall = tall, high = 1 / tall, side = high * hw_wide / 192, along_y = sqrtf(1 + high * high), along_x = sqrtf(1 + side * side);
	return -z > -reach && fabsf(x) + z * side < reach * along_x + 0.03f && fabsf(y) + z * high < reach * along_y + 0.03f;
}

// All that is the same for every block, for each roundness: which way each spot of each face looks.
typedef struct { float d[3], glow; u8 at; } Way;		// at: which corner of the block it belongs to
static Way every_way[SOFT + 1][6][SIDE * SIDE];
static void find_ways(void) {
	static const float bright[6] = {30 / 32.0f, 20 / 32.0f, 25 / 32.0f, 23 / 32.0f, 1, 14 / 32.0f};
	static const u8 side_f[3][2] = {{3, 2}, {5, 4}, {1, 0}};		// which face is on the low and the high side each way
	for (int soft = 0; soft <= SOFT; soft++) for (int f = 0; f < 6; f++) {
		const int n = 2 * soft + 2, k = out[f][0] ? 0 : out[f][1] ? 1 : 2, p = (k + 1) % 3, q = (k + 2) % 3;
		float bend[SIDE];			// how far round each row faces, from -1 to 1
		for (int i = 0; i < n; i++) bend[i] = soft ? i <= soft ? -tanf((float)M_PI / 4 * (soft - i) / soft) : tanf((float)M_PI / 4 * (i - soft - 1) / soft) : 0;
		Way *w = every_way[soft][f];
		for (int j = 0; j < n; j++) for (int i = 0; i < n; i++, w++) {
			float *d = w->d;
			d[k] = out[f][k], d[p] = bend[i], d[q] = bend[j];
			const float one = 1 / sqrtf(1 + d[p] * d[p] + d[q] * d[q]);
			w->glow = 0;
			for (int c = 0; c < 3; c++) d[c] *= one, w->glow += bright[side_f[c][d[c] > 0]] * d[c] * d[c];
			w->at = (out[f][k] > 0) << k | (i > soft) << p | (j > soft) << q;
		}
	}
}

void port_block(const s32 lo[3], const s32 hi[3], s32 taper, const Look faces[6], const float ink[3], int opacity) {
	float a[3], b[3], size[3], least = 1e9f, in = taper / 4096.0f, reach = 0;
	for (int k = 0; k < 3; k++) {
		a[k] = lo[k] / 4096.0f, b[k] = hi[k] / 4096.0f, size[k] = b[k] - a[k];
		least = fminf(least, size[k]);
	}
	const float *m = now->m;
	const float grown = fmaxf(fmaxf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8], m[1] * m[1] + m[5] * m[5] + m[9] * m[9]), m[2] * m[2] + m[6] * m[6] + m[10] * m[10]), scale = sqrtf(grown);
	HwVertex mid;
	place(&mid, (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2);
	reach = (sqrtf(size[0] * size[0] + size[1] * size[1] + size[2] * size[2]) / 2 + fabsf(in) * 1.5f) * scale;
	if (!in_view(mid.x, mid.y, mid.z, reach)) return;
	float away = -mid.z, edge = fminf(least * 0.28f, 0.016f);
	if (away < 0.05f) away = 0.05f;
	float seen = edge * tall * 120 / away * ROUNDER(1.6f) * (port_ease > 2 ? 0.35f : port_ease > 1 ? 0.6f : 1);	// how many pixels the rounding is, more or less
	int soft = edge < 0.0004f || seen < 0.7f ? 0 : seen < 2.2f ? 1 : seen < 5 ? 2 : hw_fast ? 3 : 2, n = 2 * soft + 2;
	if (!soft) edge = 0;

	// The eight corners, or rather where the rounding of each has its middle; narrower towards the top.
	float at[8][3], lean[8][3];			// lean: how far each is along each way the block goes, as seen from the camera
	for (int c = 0; c < 8; c++) {
		const float up = c & 2 ? (size[1] - edge) / size[1] : size[1] > 0 ? edge / size[1] : 0, narrow = in * (size[1] > 0 ? up : 0);
		const float x = c & 1 ? b[0] - edge - narrow : a[0] + edge + narrow, y = c & 2 ? b[1] - edge : a[1] + edge, z = c & 4 ? b[2] - edge - narrow : a[2] + edge + narrow;
		for (int r = 0; r < 3; r++) at[c][r] = m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3];
		for (int k = 0; k < 3; k++) lean[c][k] = m[k] * at[c][0] + m[4 + k] * at[c][1] + m[8 + k] * at[c][2];
	}
	// Leave out the faces that look away, their rounded edges too.
	const float spare = scale * (0.04f + (in && size[1] > 0 ? fabsf(in) / size[1] * (fabsf(mid.x) + fabsf(mid.y) + fabsf(mid.z) + reach) : 0));
	int show = 0, count = 0;
	for (int f = 0; f < 6; f++) {
		const int k = out[f][0] ? 0 : out[f][1] ? 1 : 2, p = (k + 1) % 3, q = (k + 2) % 3;
		bool any = false;
		for (int c = 0; c < 8 && !any; c++) {
			if ((c >> k & 1) != (out[f][k] > 0)) continue;
			const float over_p = c >> p & 1 ? lean[c][p] : -lean[c][p], over_q = c >> q & 1 ? lean[c][q] : -lean[c][q];
			any = out[f][k] * lean[c][k] + (soft ? fminf(0, over_p) + fminf(0, over_q) : 0) < spare;
		}
		if (any) show |= 1 << f, count++;
	}
	tex = TEX_PROPS, cull = CULL_BACK, alpha = opacity;
#ifdef __PSP__
	close = risky(mid.x, mid.y, -mid.z, reach);
#endif
	HwVertex *to = count ? more(count * (n - 1) * (n - 1) * 4) : NULL;
	close = false;
	if (!to) return;
	if (!every_way[0][0][0].glow) find_ways();
	const u8 see = opacity * 255 / 31;
	const float long_n = 127 / scale;
	for (int f = 0; f < 6; f++) {
		if (!(show >> f & 1)) continue;
		static HwVertex net[SIDE * SIDE];
		const Look *look = &faces[f];
		const bool plain = !look->w && !look->h;
		const int u = ways[f].u, w = ways[f].v;
		const float around_u = size[u] > 0 ? edge / size[u] : 0, around_v = size[w] > 0 ? edge / size[w] : 0;
		HwVertex *v = net;
		for (const Way *y = every_way[soft][f], *end = y + n * n; y < end; y++, v++) {
			const float *d = y->d, *c = at[y->at];
			const float nx = m[0] * d[0] + m[1] * d[1] + m[2] * d[2], ny = m[4] * d[0] + m[5] * d[1] + m[6] * d[2], nz = m[8] * d[0] + m[9] * d[1] + m[10] * d[2];
			v->x = c[0] + nx * edge, v->y = c[1] + ny * edge, v->z = c[2] + nz * edge;
			v->n[0] = nx * long_n, v->n[1] = ny * long_n, v->n[2] = nz * long_n, v->n[3] = 0;
			v->r = ink[0] * y->glow, v->g = ink[1] * y->glow, v->b = ink[2] * y->glow, v->a = see;
			if (plain) v->u = look->u, v->v = look->v;
			else {
				const float s = (y->at >> u & 1 ? 1 - around_u : around_u) + d[u] * around_u, t = (y->at >> w & 1 ? 1 - around_v : around_v) + d[w] * around_v;
				v->u = look->u + look->w * (ways[f].back_u ? 1 - s : s), v->v = look->v + look->h * (ways[f].back_v ? 1 - t : t);
			}
		}
		grid(to, net, n, n, out[f][f < 2 ? 2 : f < 4 ? 0 : 1] > 0), to += (n - 1) * (n - 1) * 4;
	}
}

// What is turned on a lathe: an outline, out from the middle and up, once round.
void port_round(const s32 lo[3], const s32 hi[3], int shape, const float colour[3]) {
	enum { BALL = 1, DOME, DRUM, ROLL, RING };
	#define AROUND 24
	#define ALONG 13
	static HwVertex net[(AROUND + 1) * ALONG];
	float mid[3], half[3];
	for (int k = 0; k < 3; k++) mid[k] = (lo[k] + hi[k]) / 8192.0f, half[k] = (hi[k] - lo[k]) / 8192.0f;
	int up = shape == ROLL && half[2] > half[1] ? 2 : 1, p = up == 1 ? 2 : 0, q = up == 1 ? 0 : 1;		// which way its middle line goes
	const float *m = now->m, wide = fmaxf(half[p], half[q]);
	HwVertex centre;
	place(&centre, mid[0], mid[1], mid[2]);
	const float grown = fmaxf(fmaxf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8], m[1] * m[1] + m[5] * m[5] + m[9] * m[9]), m[2] * m[2] + m[6] * m[6] + m[10] * m[10]);
	const float reach = sqrtf(grown * (half[0] * half[0] + half[1] * half[1] + half[2] * half[2]));
	if (!in_view(centre.x, centre.y, centre.z, reach)) return;
	float away = fmaxf(0.05f, -centre.z), seen = wide * tall * 120 / away * ROUNDER(1.5f) * (port_ease > 2 ? 0.5f : 1);
	int around = seen > 14 ? 24 : seen > 5 ? 16 : 8, along = 0;
	float r[ALONG], h[ALONG], nr[ALONG], nh[ALONG];
	#define SPOT(a, b, c, d) (r[along] = (a), h[along] = (b), nr[along] = (c), nh[along++] = (d))
	if (shape == BALL || shape == RING) {
		int parts = shape == RING ? around / 2 : around / 2 > 8 ? 10 : around / 2 > 4 ? 8 : 5;
		for (int i = 0; i <= parts; i++) {
			float t = (shape == RING ? 2 : 1) * (float)M_PI * i / parts, s = sinf(t), c = cosf(t);
			if (shape == RING) SPOT(0.68f + 0.32f * s, -c, s, -c);
			else SPOT(s, -c, s, -c);
		}
	} else if (shape == DOME) {
		SPOT(0, -1, 0, -1), SPOT(0.94f, -1, 0, -1), SPOT(1, -0.8f, 1, 0);
		for (int i = 1; i <= 6; i++) SPOT(cosf(i * (float)M_PI / 12), -0.8f + 1.8f * sinf(i * (float)M_PI / 12), cosf(i * (float)M_PI / 12), sinf(i * (float)M_PI / 12));
	} else if (shape == DRUM) {
		float e = fminf(0.2f, half[up] * 0.5f / wide), f = fminf(0.5f, e * wide / half[up]);
		SPOT(0, -1, 0, -1), SPOT(1 - e, -1, 0, -1), SPOT(1 - e * 0.3f, -1 + f * 0.3f, 0.7f, -0.7f), SPOT(1, -1 + f, 1, 0), SPOT(1, 1 - f, 1, 0), SPOT(1 - e * 0.3f, 1 - f * 0.3f, 0.7f, 0.7f), SPOT(1 - e, 1, 0, 1), SPOT(0, 1, 0, 1);
	} else {
		float e = fminf(1, wide / half[up]);
		for (int k = -1; k < 2; k += 2) for (int i = 0; i < 5; i++) {
			float t = (k < 0 ? 4 - i : i) * (float)M_PI / 8, c = cosf(t), s = sinf(t) * k;
			SPOT(c, (1 - e) * k + e * s, c, s);
		}
	}
	#undef SPOT
	tex = TEX_PROPS, cull = CULL_BACK, alpha = 31;
#ifdef __PSP__
	close = risky(centre.x, centre.y, -centre.z, reach);
#endif
	HwVertex *to = more(around * (along - 1) * 4), *v = net;
	close = false;
	if (!to) return;
	static float circle[AROUND + 1][2];
	if (!circle[0][0]) for (int i = 0; i <= AROUND; i++) circle[i][0] = cosf(i * 2 * (float)M_PI / AROUND), circle[i][1] = sinf(i * 2 * (float)M_PI / AROUND);
	const int stride = AROUND / around;
	const float over_p = 1 / half[p], over_q = 1 / half[q], over_up = 1 / (shape == DRUM || shape == ROLL ? wide : half[up]);
	float ways_p[3], ways_q[3], ways_up[3];			// half the thing, each way it goes, as seen from the camera
	for (int k = 0; k < 3; k++) ways_p[k] = m[k * 4 + p] * half[p], ways_q[k] = m[k * 4 + q] * half[q], ways_up[k] = m[k * 4 + up] * half[up];
	for (int j = 0; j < along; j++) {
		const float x = centre.x + ways_up[0] * h[j], y = centre.y + ways_up[1] * h[j], z = centre.z + ways_up[2] * h[j];
		for (int i = 0; i <= around; i++, v++) {
			const float *t = circle[i * stride], a = r[j] * t[0], b = r[j] * t[1];
			float n[3];
			n[up] = nh[j] * over_up, n[p] = nr[j] * t[0] * over_p, n[q] = nr[j] * t[1] * over_q;
			const float size = 1 / sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] + 1e-9f), light = 0.74f + (0.26f * n[1] + 0.09f * n[2] + 0.05f * n[0]) * size;
			v->x = x + ways_p[0] * a + ways_q[0] * b, v->y = y + ways_p[1] * a + ways_q[1] * b, v->z = z + ways_p[2] * a + ways_q[2] * b;
			v->u = v->v = 252 / 256.0f;
			v->r = fminf(255, colour[0] * light), v->g = fminf(255, colour[1] * light), v->b = fminf(255, colour[2] * light), v->a = 255;
			face(v, m[0] * n[0] + m[1] * n[1] + m[2] * n[2], m[4] * n[0] + m[5] * n[1] + m[6] * n[2], m[8] * n[0] + m[9] * n[1] + m[10] * n[2]);
		}
	}
	grid(to, net, around + 1, along, true);
}

// ------------------------------------------------------------------ lights
static void light_at(HwLight *l, float x, float y, float z) {
	const float *m = camera.m;
	x /= 4, y /= 4, z /= 4;
	l->x = m[0] * x + m[1] * y + m[2] * z + m[3], l->y = m[4] * x + m[5] * y + m[6] * z + m[7], l->z = m[8] * x + m[9] * y + m[10] * z + m[11];
}

void port_view(void) { ON(P_DRAW) camera = *now; }			// everything so far is where the camera is

void port_lamps(int room, float r, float g, float b) {	// the nearest few make things shine
	for (u32 i = 0; i < hung[room]; i++) {
		const int at = hung_from[room] + i;
		HwLight l = {.reach = 3.2f};
		light_at(&l, lamps[at].x, lamps[at].y, lamps[at].z);
		float far = sqrtf(l.x * l.x + l.y * l.y + (l.z + 0.8f) * (l.z + 0.8f)), k = 1.25f - far / 3.2f;	// how much it counts; it comes and goes gently
		k = (k > 1 ? 1 : k) * fminf(1, lamps[at].power * 0.8f);
		if (k <= 0) continue;
		int to = 0;
		for (int n = 1; n < HW_LAMPS; n++) if (strength[n] < strength[to]) to = n;
		if (k <= strength[to]) continue;
		strength[to] = k;
		l.r = r * k, l.g = g * k, l.b = b * k * 0.94f;
		lights[to] = l;
	}
}

void port_light(s32 x, s32 y, s32 z, float r, float g, float b, float reach) {
	if (light_count == HW_LIGHTS) return;
	HwLight l = {.r = r, .g = g, .b = b, .reach = reach / 4};
	light_at(&l, x / 4096.0f, y / 4096.0f, z / 4096.0f);
	if (l.z < reach / 4) lights[light_count++] = l;		// not if it is all behind you
}

void port_torch(void) {
	if (light_count < HW_LIGHTS) lights[light_count++] = (HwLight){.x = 0.03f, .y = -0.05f, .z = 0.02f, .r = 1, .g = 0.95f, .b = 0.82f, .reach = 4, .beam = true};
}

// -------------------------------------------------------------- flat things
void port_flat(int which, const float at[4][2], const float uv[4][2], u16 c, int opacity) {
	if (flat_count == FLATS) return;
	Flat *f = &flats[flat_count++];
	f->tex = which == TEX_NONE ? -1 : which;
	f->solid = opacity == 31 && which != TEX_GLOW;
	for (int i = 0; i < 4; i++)
		f->v[i] = (HwVertex){.x = at[i][0], .y = at[i][1], .u = uv ? uv[i][0] / looks[which].w : 0, .v = uv ? uv[i][1] / looks[which].h : 0, .r = wide(c & 31), .g = wide(c >> 5 & 31), .b = wide(c >> 10 & 31), .a = opacity * 255 / 31};
}

// ------------------------------------------------------------------ a frame
void glFlush(int how) { OFF(P_DRAW) flushed = true; }
bool port_flushed(void) { return flushed; }

void port_frame_begin(void) {
	if (!flushed) return;				// nothing was drawn: the last one stays up
	flushed = false;
	corners = hw_corners(&most);
#ifdef PROFILE
	prof_parts[0] = meshed, prof_parts[1] = used;
#endif
	meshed = used = firm_count = sheer_count = flat_count = model_count = 0;
	memset(lights, 0, sizeof(lights));
	memset(strength, 0, sizeof(strength));
	light_count = HW_LAMPS;
	relief_frame();
}

static void flat_out(const Flat *f) {
	if (used + 4 > most) return;
	HwBatch *b = all_count ? &all[all_count - 1] : NULL;
	if (!b || !b->flat || b->tex != f->tex) {
		if (all_count == BATCHES * 2 + 64) return;
		b = &all[all_count++];
		*b = (HwBatch){.tex = f->tex, .model = -1, .blend = true, .flat = true, .shine = -1, .first = used};
	}
	memcpy(corners + used, f->v, sizeof(f->v));
	b->count += 4, used += 4;
}

// Solid things first, then what can be seen through. Over them the flat ones: on the DS the first
// solid one is in front and see-through ones are behind all of those, so they go on back to front.
void port_scene(HwScene *to) {
	static HwScene last;
	if (flushed && corners) {
		memcpy(all, firm, firm_count * sizeof(HwBatch));
		memcpy(all + firm_count, sheer, sheer_count * sizeof(HwBatch));
		all_count = firm_count + sheer_count;
		for (int i = 0; i < flat_count; i++) if (!flats[i].solid) flat_out(&flats[i]);
		for (int i = flat_count; i--;) if (flats[i].solid) flat_out(&flats[i]);
		last = (HwScene){.batches = all, .own = corners, .models = models, .count = all_count, .corners = used, .tall = tall};
		memcpy(last.lights, lights, sizeof(lights));
		port_drawn = 0;
		for (int i = 0; i < all_count; i++) port_drawn += all[i].count;
	}
	*to = last;
	to->dark = port_dark;
}
