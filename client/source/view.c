#include "view.h"
#include <stdlib.h>

#define NEAR_W 252			// flat things sit just in front of the nearest wall
#define TORCH 27
#ifdef PORT
#define VIEW_WIDE FX(1.00)		// half the width of the view, over how far off it is
#else
#define VIEW_WIDE FX(0.80)
#endif

Camera cam = {.zoom = ONE};
bool torch;
u32 rooms_seen;

typedef struct { s8 r, g, b; } Light;
static Light lights[ROOM_COUNT + 1];
static fx cam_cos, cam_sin;

#ifndef PORT
#define CORNER_WORDS 5			// command, colour, texture place, x-y, z
static Light shown[ROOM_COUNT + 1];
static bool torched[ROOM_COUNT + 1];
static u16 *base;			// the colours the facility was built with
static u16 base_at[sizeof(world_groups) / sizeof(*world_groups)];

// Sends a ready-made list of commands to the 3D hardware.
static void send(const u32 *list, int words) {
	while ((DMA_CR(0) | DMA_CR(1) | DMA_CR(2) | DMA_CR(3)) & DMA_BUSY);
	DMA_SRC(0) = (u32)list;
	DMA_DEST(0) = 0x4000400;
	DMA_CR(0) = DMA_FIFO | words;
	while (DMA_CR(0) & DMA_BUSY);
}

void view_init(void) {
	int count = 0, n = sizeof(world_groups) / sizeof(*world_groups);
	for (int i = 0; i < n; i++) base_at[i] = count, count += world_groups[i].quads * 4;
	base = malloc(count * sizeof(u16));
	for (int i = 0; i < n; i++) {
		const u32 *from = world_mesh + world_groups[i].at + 2;
		for (int k = 0; k < world_groups[i].quads * 4; k++) base[base_at[i] + k] = from[k * CORNER_WORDS + 1];
	}
	light_all(32, 32, 32);
	memset(shown, 0, sizeof(shown));
}
#else
// Lamps, sirens and torches that light up what is around them, each as bright as it is near.
typedef struct { fx x, y, z; float r, g, b, reach; } Shine;
static Shine shines[HW_LIGHTS];
static int shine_count;

void view_init(void) { light_all(32, 32, 32); }

void view_light(fx x, fx y, fx z, u16 colour, fx reach) {
	if (shine_count == HW_LIGHTS) return;
	Shine s = {x, y, z, (colour & 31) / 31.0f, (colour >> 5 & 31) / 31.0f, (colour >> 10 & 31) / 31.0f, reach / 4096.0f};
	shines[shine_count++] = s;
	port_light(x, y, z, s.r, s.g, s.b, s.reach);
}
#endif

// --------------------------------------------------------------- lighting
void light_room(int room, int r, int g, int b) { lights[room] = (Light){r, g, b}; }
void light_all(int r, int g, int b) { for (int i = 0; i <= ROOM_COUNT; i++) light_room(i, r, g, b); }

#ifndef PORT
// Runs as ARM code from fast memory: with the torch on it goes over every corner in sight each frame.
ITCM_CODE MK_NOINLINE __attribute__((target("arm"))) static void recolour(u32 *at, const u16 *from, int corners, Light l, bool near, int cx, int cz) {
	for (; corners--; at += CORNER_WORDS) {
		int c = *from++, extra = 0;
		if (near) {
			int dx = ((s16)at[3] - cx) >> 4, dz = ((s16)at[4] - cz) >> 4;
			extra = TORCH - ((dx * dx + dz * dz) >> 13);
			if (extra < 0) extra = 0;
		}
		int r = (c & 31) * (l.r + extra) >> 5, g = (c >> 5 & 31) * (l.g + extra) >> 5, b = (c >> 10) * (l.b + extra) >> 5;
		at[1] = (r > 31 ? 31 : r) | (g > 31 ? 31 : g) << 5 | (b > 31 ? 31 : b) << 10;
	}
}

u16 lit(u16 colour, int room, fx x, fx z) {
	Light l = lights[room];
	int extra = 0;
	if (torch) {
		int dx = (x - cam.x) >> 6, dz = (z - cam.z) >> 6;
		if (absi(dx) < 1000 && absi(dz) < 1000) extra = maxi(0, TORCH - ((dx * dx + dz * dz) >> 13));
	}
	int r = (colour & 31) * (l.r + extra) >> 5, g = (colour >> 5 & 31) * (l.g + extra) >> 5, b = (colour >> 10 & 31) * (l.b + extra) >> 5;
	return RGB15(mini(r, 31), mini(g, 31), mini(b, 31));
}
#else
u16 lit(u16 colour, int room, fx x, fx z) {
	Light l = lights[room];
	float r = l.r / 32.0f, g = l.g / 32.0f, b = l.b / 32.0f;
	for (int i = 0; i < shine_count; i++) {
		const Shine *s = &shines[i];
		float dx = (x - s->x) / 4096.0f, dz = (z - s->z) / 4096.0f, k = 1 - (dx * dx + dz * dz) / (s->reach * s->reach);
		if (k > 0) k *= k * 0.8f, r += s->r * k, g += s->g * k, b += s->b * k;
	}
	if (torch) {
		float dx = (x - cam.x) / 4096.0f, dz = (z - cam.z) / 4096.0f, far = sqrtf(dx * dx + dz * dz) + 0.01f, ahead = (dx * cam_sin - dz * cam_cos) / 4096 / far;
		float k = fmaxf(0, 1 - far * far / 200) * fminf(1, fmaxf(0, far < 1 ? 1 : (ahead - 0.75f) * 6)) * 0.85f;
		r += k, g += k * 0.95f, b += k * 0.82f;
	}
	return RGB15(mini((colour & 31) * r, 31), mini((colour >> 5 & 31) * g, 31), mini((colour >> 10 & 31) * b, 31));
}
#endif

// Small things (signs, pictures, screens) come from two sheets, and can be told from the walls by that.
enum { ALL = 3, SHELL = 1, DETAILS = 2 };

static void draw_room(int room, int what) {
#ifdef PORT
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
	Light l = lights[room];
	port_mesh(room, l.r / 32.0f, l.g / 32.0f, l.b / 32.0f);
	if (room != SEWER) port_lamps(room, l.r / 32.0f, l.g / 32.0f, l.b / 32.0f);
#else
	bool stale = torch || torched[room] || memcmp(&lights[room], &shown[room], sizeof(Light));
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_ID(0));
	for (int i = 0; i < world_rooms[room].count; i++) {
		int g = world_rooms[room].first + i;
		if (!(what & (world_groups[g].tex == TEX_PROPS || world_groups[g].tex == TEX_MORE ? DETAILS : SHELL)) && !stale) continue;
		u32 *list = world_mesh + world_groups[g].at;
		int corners = world_groups[g].quads * 4, words = 2 + corners * CORNER_WORDS;
		if (stale) {
			recolour(list + 2, base + base_at[g], corners, lights[room], torch, cam.x >> 2, cam.z >> 2);
			DC_FlushRange(list, words * 4);
		}
		if (!(what & (world_groups[g].tex == TEX_PROPS || world_groups[g].tex == TEX_MORE ? DETAILS : SHELL))) continue;
		use_texture(world_groups[g].tex);
		send(list, words);
	}
	shown[room] = lights[room];
	torched[room] = torch;
#endif
}

// ------------------------------------------------------------ the camera
void view_begin(void) {
	fx wide = fmul(FX(1.299), cam.zoom), tall = fmul(FX(1.732), cam.zoom);
	const m4x4 lens = {{wide, 0, 0, 0, 0, tall, 0, 0, 0, 0, FX(-1.00837), -ONE, 0, 0, FX(-0.12552), 0}};
	glResetMatrixStack();
	glMatrixMode(GL_PROJECTION);
	glLoadMatrix4x4(&lens);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	if (cam.roll) glRotateZi(cam.roll);
	glRotateXi(-cam.pitch);
	glRotateYi(cam.yaw);
	glTranslatef32(-cam.x >> 2, -cam.y >> 2, -cam.z >> 2);
	cam_cos = cosine(cam.yaw);
	cam_sin = wave(cam.yaw);
	rooms_seen = 0;
#ifdef PORT
	shine_count = 0;
	port_view();
	if (torch) port_torch();
#endif
}

void view_flat(void) {
	const m4x4 flat = {{NEAR_W * 2, 0, 0, 0, 0, -672, 0, 0, 0, 0, 0, 0, -NEAR_W, NEAR_W, 0, NEAR_W}};
	glMatrixMode(GL_PROJECTION);
	glLoadMatrix4x4(&flat);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	flat_look(WHITE, 31);
}

int view_corners;			// in the last frame; the hardware drops what comes after 6144
bool view_full;				// so little room is left that far-off details are left out

void view_end(void) {
#ifndef PORT
	static int was, spared;			// what leaving the details out was worth, so as not to go back and forth
	view_corners = GFX_VERTEX_RAM_USAGE;
	if (!view_full && view_corners > 5700) view_full = true, was = view_corners, spared = -1;
	else if (view_full && spared < 0) spared = maxi(0, was - view_corners);
	else if (view_full && view_corners + spared < 5500) view_full = false;
#endif
	glFlush(GL_TRANS_MANUALSORT | GL_WBUFFERING);
}

// Looks through each doorway in turn, narrowing the view to what fits through it.
// lo and hi are the edges of the view, as sideways over forwards; down and up are the same for height.
static int look_from;

static void look_into(int room, fx lo, fx hi, fx down, fx up, u32 through) {
	rooms_seen |= 1u << room;
	for (int i = 0; i < DOOR_COUNT; i++) {
		const Door *d = &doors[i];
		if (d->a != room && d->b != room) continue;
		int other = d->a == room ? d->b : d->a;
		if (through >> other & 1) continue;
		// From the hall the rooms upstairs are only lit windows, except from the top of the lift.
		if (room_plan[other].up && !room_plan[room].up && (room == ROOM_HALL || room == ROOM_PEN) && (room != look_from || cam.y < FX(3.5))) continue;
		fx line = d->a == room ? d->line : d->line + WALL_THICK;
		fx across = d->along_z ? cam.x - line : cam.z - line, along = d->along_z ? cam.z : cam.x;
		fx from = lo, to = hi, under = down, over = up;
		if (absi(across) > WALL_THICK * 2 || along < d->from || along > d->to) {
			fx side[2], ahead[2];
			for (int k = 0; k < 2; k++) {
				fx x = (d->along_z ? line : k ? d->to : d->from) - cam.x, z = (d->along_z ? k ? d->to : d->from : line) - cam.z;
				side[k] = fmul(x, cam_cos) + fmul(z, cam_sin);
				ahead[k] = fmul(x, cam_sin) - fmul(z, cam_cos);
			}
			const fx least = FX(0.05);
			if (ahead[0] < least && ahead[1] < least) continue;
			for (int k = 0; k < 2; k++)
				if (ahead[k] < least) {
					side[k] += fmul(side[!k] - side[k], divf32(least - ahead[k], ahead[!k] - ahead[k]));
					ahead[k] = least;
				}
			fx a = divf32(side[0], ahead[0]), b = divf32(side[1], ahead[1]);
			from = maxi(lo, mini(a, b));
			to = mini(hi, maxi(a, b));
			if (from >= to) continue;
			fx near = maxi(mini(ahead[0], ahead[1]), FX(0.2)), far = maxi(ahead[0], ahead[1]) + WALL_THICK;
			under = maxi(under, divf32(d->low - cam.y, d->low < cam.y ? near : far));
			over = mini(over, divf32(d->high - cam.y, d->high > cam.y ? near : far));
			if (under >= over) continue;
		}
		look_into(other, from, to, under, over, through | 1u << other);
	}
}

void view_rooms(int room) {
	if (room == SEWER) {
		draw_room(SEWER, ALL);
		return;
	}
	// Looking up or down shows more of what is to the sides.
	fx ahead = maxi(FX(0.12), absi(cosine(cam.pitch)) - fmul(FX(0.58), absi(wave(cam.pitch))));
	fx wide = divf32(VIEW_WIDE, fmul(ahead, cam.zoom));
	look_from = room;
	look_into(room, -wide, wide, -FX(60), FX(60), 1u << room);
#if ICY == 7						// only this room, with green doorways: whatever is pink is a hole in a wall
	rooms_seen = 1u << room;
	for (int i = 0; i < DOOR_COUNT; i++) {
		const Door *d = &doors[i];
		if (d->a != room && d->b != room) continue;
		const fx l = d->a == room ? d->line + 48 : d->line + WALL_THICK - 48, x0 = d->along_z ? l : d->from, x1 = d->along_z ? l : d->to, z0 = d->along_z ? d->from : l, z1 = d->along_z ? d->to : l;
		const fx at[4][3] = {{x0, d->high, z0}, {x0, d->low, z0}, {x1, d->low, z1}, {x1, d->high, z1}};
		view_quad(TEX_NONE, at, NULL, RGB15(0, 31, 0), 31);
	}
#endif
	for (int i = 0; i < ROOM_COUNT; i++) if (rooms_seen >> i & 1) draw_room(i, i == room || !view_full ? ALL : SHELL);
}

// ----------------------------------------------------- things in the view
void view_push(fx x, fx y, fx z, int heading, fx scale) {
	glPushMatrix();
	glTranslatef32(x >> 2, y >> 2, z >> 2);
	glRotateYi(TURN / 2 - heading);
	if (scale != ONE) glScalef32(scale, scale, scale);
}

void view_pop(void) { glPopMatrix(1); }

void view_mesh(int id, bool mirrored) {
#ifdef PORT
	port_part(id, mirrored);
#else
	use_texture(TEX_WEGA);
	glPolyFmt(POLY_ALPHA(31) | (mirrored ? POLY_CULL_FRONT : POLY_CULL_BACK) | POLY_ID(0));
	send(wega_mesh + wega_meshes[id].at, wega_meshes[id].words);
#endif
}

__attribute__((unused)) static u16 dimmed(u16 c, int k) { return RGB15((c & 31) * k >> 5, (c >> 5 & 31) * k >> 5, (c >> 10 & 31) * k >> 5); }

static void style(int alpha) {
	glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_BACK | POLY_ID(alpha < 31 ? next_group() : 0));
}

void view_block(const Block *b, int front, int side, int top, u16 colour, int alpha) {
#ifdef PORT
	static const u8 which[6] = {0, 1, 1, 1, 2, 2};
	const s32 lo[3] = {b->x0 >> 2, b->y0 >> 2, b->z0 >> 2}, hi[3] = {b->x1 >> 2, b->y1 >> 2, b->z1 >> 2};
	const int parts[3] = {front, side, top};
	Look looks[6];
	const float ink[3] = {(colour & 31) * (255 / 31.0f), (colour >> 5 & 31) * (255 / 31.0f), (colour >> 10 & 31) * (255 / 31.0f)};
	for (int f = 0; f < 6; f++) {
		int look = parts[which[f]];
		const Part *p = look < 0 ? NULL : &prop_parts[look];
		looks[f] = p ? (Look){p->x / 256.0f, p->y / 256.0f, p->w / 256.0f, p->h / 256.0f} : (Look){248 / 256.0f, 248 / 256.0f, 0, 0};	// or the white corner
	}
	port_block(lo, hi, b->taper >> 2, looks, ink, alpha);
#else
	// Corners: bit 0 is x, bit 1 is y, bit 2 is z.
	static const struct { u8 corner[4], look, bright; } faces[6] = {
		{{6, 4, 5, 7}, 0, 30}, {{3, 1, 0, 2}, 1, 20}, {{7, 5, 1, 3}, 1, 25}, {{2, 0, 4, 6}, 1, 23}, {{2, 6, 7, 3}, 2, 32}, {{4, 0, 1, 5}, 2, 14},
	};
	s16 at[8][3];
	for (int i = 0; i < 8; i++) {
		fx in = i & 2 ? b->taper : 0;
		at[i][0] = (i & 1 ? b->x1 - in : b->x0 + in) >> 2;
		at[i][1] = (i & 2 ? b->y1 : b->y0) >> 2;
		at[i][2] = (i & 4 ? b->z1 - in : b->z0 + in) >> 2;
	}
	const int looks[3] = {front, side, top};
	style(alpha);
	for (int f = 0; f < 6; f++) {
		int look = looks[faces[f].look];
		const Part *p = look < 0 ? NULL : &prop_parts[look];
		use_texture(p ? TEX_PROPS : TEX_NONE);
		glColor(dimmed(colour, faces[f].bright));
		glBegin(GL_QUADS);
		for (int k = 0; k < 4; k++) {
			const s16 *v = at[faces[f].corner[k]];
			if (p) glTexCoord2t16((p->x + (k > 1 ? p->w : 0)) * 16, (p->y + (k == 1 || k == 2 ? p->h : 0)) * 16);
			glVertex3v16(v[0], v[1], v[2]);
		}
	}
#endif
}

void view_shape(const Block *b, int shape, u16 colour) {
#ifdef PORT
	if (shape != SHAPE_BOX) {
		const s32 lo[3] = {b->x0 >> 2, b->y0 >> 2, b->z0 >> 2}, hi[3] = {b->x1 >> 2, b->y1 >> 2, b->z1 >> 2};
		float c[3];
		for (int k = 0; k < 3; k++) c[k] = (colour >> k * 5 & 31) * 255 / 31.0f;
		port_round(lo, hi, shape, c);
		return;
	}
#else
	if (shape == SHAPE_RING) {			// four sides round a hole
		fx w = (b->x1 - b->x0) / 3;
		const Block parts[4] = {{b->x0, b->y0, b->z0, b->x1, b->y1, b->z0 + w}, {b->x0, b->y0, b->z1 - w, b->x1, b->y1, b->z1}, {b->x0, b->y0, b->z0 + w, b->x0 + w, b->y1, b->z1 - w}, {b->x1 - w, b->y0, b->z0 + w, b->x1, b->y1, b->z1 - w}};
		for (int i = 0; i < 4; i++) view_block(&parts[i], -1, -1, -1, colour, 31);
		return;
	}
#endif
	view_block(b, -1, -1, -1, colour, 31);
}

static void facing(int tex, int u, int v, int size_uv, fx x, fx y, fx z, fx size) {
	fx rx = fmul(cam_cos, size), rz = fmul(cam_sin, size);
	use_texture(tex);
	glBegin(GL_QUADS);
	for (int k = 0; k < 4; k++) {
		int right = k > 1, low = k == 1 || k == 2;
		glTexCoord2t16((u + right * size_uv) * 16, (v + low * size_uv) * 16);
		glVertex3v16((right ? x + rx : x - rx) >> 2, (low ? y - size : y + size) >> 2, (right ? z + rz : z - rz) >> 2);
	}
}

void view_icon(int icon, fx x, fx y, fx z, fx size, u16 colour, int alpha) {
	style(clampi(alpha, 1, 31));
	glColor(colour);
	facing(TEX_ICONS, icon % 8 * 32, icon / 8 * 32, 32, x, y, z, size);
}

void view_glow(fx x, fx y, fx z, fx size, u16 colour, int alpha) {
	if (alpha <= 0) return;
	glPolyFmt(POLY_ALPHA(mini(alpha, 31)) | POLY_CULL_NONE | POLY_ID(next_group()));
	glColor(colour);
	facing(TEX_GLOW, 0, 0, 64, x, y, z, size);
}

void view_quad(int tex, const fx at[4][3], const s16 uv[4][2], u16 colour, int alpha) {
	use_texture(tex);
	glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(alpha < 31 || tex == TEX_GLOW ? next_group() : 0));
	glColor(colour);
	glBegin(GL_QUADS);
	for (int k = 0; k < 4; k++) {
		if (uv) glTexCoord2t16(uv[k][0] * 16, uv[k][1] * 16);
		glVertex3v16(at[k][0] >> 2, at[k][1] >> 2, at[k][2] >> 2);
	}
}

void view_prop(int prop, const fx at[4][3], u16 colour) {
	const Part *p = &prop_parts[prop];
	const s16 uv[4][2] = {{p->x, p->y}, {p->x, p->y + p->h}, {p->x + p->w, p->y + p->h}, {p->x + p->w, p->y}};
	view_quad(TEX_PROPS, at, uv, colour, 31);
}

void view_shadow(fx x, fx z, fx size, int alpha) {
	const fx y = FX(0.045), at[4][3] = {{x - size, y, z - size}, {x - size, y, z + size}, {x + size, y, z + size}, {x + size, y, z - size}};
	static const s16 uv[4][2] = {{0, 0}, {0, 64}, {64, 64}, {64, 0}};
	view_quad(TEX_GLOW, at, uv, BLACK, alpha);
}

static void letter(char c, const fx at[4][3], u16 colour) {
	int i = clampi((u8)c - 32, 0, 95), w = font_bits[i * (FONT_ROWS + 1)], u = i % 32 * 8 + 1, v = i / 32 * 12 + 1;
	const s16 uv[4][2] = {{u, v}, {u, v + 9}, {u + w, v + 9}, {u + w, v}};
	view_quad(TEX_FONT, at, uv, colour, 31);
}

void view_sign(fx x, fx y, fx z, fx size, const char *text, u16 colour, int run) {
	int dx = run / 2, dz = run & 1 ? run : 0;
	for (; *text; text++) {
		int w = letter_width(*text);
		fx wide = size * w, low = y - size * 9;
		const fx at[4][3] = {{x, y, z}, {x, low, z}, {x + wide * dx, low, z + wide * dz}, {x + wide * dx, y, z + wide * dz}};
		if (*text != ' ') letter(*text, at, colour);
		x += size * (w + 1) * dx;
		z += size * (w + 1) * dz;
	}
}

bool view_point(fx x, fx y, fx z, int *to_x, int *to_y) {
	fx dx = x - cam.x, dy = y - cam.y, dz = z - cam.z, ps = wave(cam.pitch), pc = cosine(cam.pitch), rs = wave(cam.roll), rc = cosine(cam.roll);
	fx side = fmul(dx, cam_cos) + fmul(dz, cam_sin), level = fmul(dx, cam_sin) - fmul(dz, cam_cos), front = fmul(level, pc) + fmul(dy, ps), up = fmul(dy, pc) - fmul(level, ps);
	if (front < FX(0.3)) return false;
	*to_x = 128 + (int)(((s64)(fmul(side, rc) - fmul(up, rs)) * fmul(FX(1.299), cam.zoom) / front * 128) >> 12);
	*to_y = 96 - (int)(((s64)(fmul(side, rs) + fmul(up, rc)) * fmul(FX(1.732), cam.zoom) / front * 96) >> 12);
	return true;
}

void view_device(fx x, fx y, fx z, fx size, int before, int device) {
	if (device < 1 || device > (int)(sizeof(device_inks) / sizeof(*device_inks))) return;
	const int u = (device - 1) * 16, v = DEVICE_ROW;
	const fx from = -size * before / 2 - size * 15, to = from + size * 13, low = y - size * 10, high = y + size;
	const fx x0 = x + fmul(cam_cos, from), z0 = z + fmul(cam_sin, from), x1 = x + fmul(cam_cos, to), z1 = z + fmul(cam_sin, to);
	const fx at[4][3] = {{x0, high, z0}, {x0, low, z0}, {x1, low, z1}, {x1, high, z1}};
	const s16 uv[4][2] = {{u, v}, {u, v + 11}, {u + 13, v + 11}, {u + 13, v}};
	view_quad(TEX_FONT, at, uv, device_inks[device - 1], 31);
}

void view_name(fx x, fx y, fx z, fx size, const char *text, u16 colour) {
	fx along = -size * text_width(text) / 2;
	for (; *text; text++) {
		int w = letter_width(*text);
		fx to = along + size * w, low = y - size * 9;
		const fx x0 = x + fmul(cam_cos, along), z0 = z + fmul(cam_sin, along), x1 = x + fmul(cam_cos, to), z1 = z + fmul(cam_sin, to);
		const fx at[4][3] = {{x0, y, z0}, {x0, low, z0}, {x1, low, z1}, {x1, y, z1}};
		if (*text != ' ') letter(*text, at, colour);
		along = to + size;
	}
}
