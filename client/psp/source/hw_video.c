// The PSP's picture. As on the Wii one screen has to do for two: the facility fills it, and what is
// on the DS's bottom screen comes up over it when it is needed, or when somebody asks for it.
#include "hw_psp.h"
#include <malloc.h>
#include <math.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <psppower.h>
#include <stdlib.h>
#include <string.h>

#ifdef PIECETEST
#define MOST_CORNERS 100000
#else
#define MOST_CORNERS 30000
#endif
#define AT_ONCE 10920				// squares whose corners 16 bits can count
#ifdef PIECETEST
#define MOST_CUT 30000
#else
#define MOST_CUT 6000				// corners of what had to be cut
#endif
#define TEXTURES 40
#define NEAR 0.04f
#define FAR 20.0f
#define LINE 512
#define OWN (GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_8BIT | GU_VERTEX_32BITF | GU_TRANSFORM_3D)
#define BUILT (GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_NORMAL_8BIT | GU_VERTEX_16BIT | GU_TRANSFORM_3D)

int hw_wide = 339, hw_low_w = 360, hw_low_h = 270;
bool hw_one_screen = true;
Pointer pointer;
bool panel_open;
int panel_part = LOW_NOT;

typedef struct { u8 *data; u32 *colours; u16 w, h, line; u8 levels, bytes; bool repeats, kept; } Sheet;	// bytes: for a dot, 4 are true colours; kept: in memory of its own, not the screen's
typedef struct { char mark[4]; u16 w, h, line, levels; } SheetTop;
static Sheet textures[TEXTURES], picture[2];
static struct { u16 w, h; } sizes[TEXTURES];
static int picture_shown, picture_next;
static u32 __attribute__((aligned(16))) list[65536];
static u16 __attribute__((aligned(16))) order[AT_ONCE * 6];
static HwVertex *corners[2], *cut;
static int filling, cut_used;
static HwCorner *models;
static u32 *paper;
static struct { float x, y, w, h; } panel = {0.95f, 0.7f, 254.1f, 190.6f};	// in 192nds of the height, 128 in the middle
static u8 *spare, *spare_end;			// what the screens leave of the graphics hardware's memory
static u64 began, building;
static void *behind;				// the picture that is being made, in the hardware's own memory
static volatile u64 ended;
static float built, took;
static float reach_x, reach_y;			// how far a corner may be to the side, for each metre ahead
static const ScePspFMatrix4 still = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};

static u64 now(void) { return sceKernelGetSystemTimeWide(); }
static void finished(int id) { ended = now(); }

void video_start(void) {
	sceGuInit();
	sceGuStart(GU_DIRECT, list);
	sceGuDrawBuffer(GU_PSM_8888, (void *)0, LINE);
	sceGuDispBuffer(SCREEN_W, SCREEN_H, (void *)(LINE * SCREEN_H * 4), LINE);
	sceGuDepthBuffer((void *)(LINE * SCREEN_H * 8), LINE);
	sceGuOffset(2048 - SCREEN_W / 2, 2048 - SCREEN_H / 2);
	sceGuViewport(2048, 2048, SCREEN_W, SCREEN_H);
	sceGuDepthRange(65535, 0);
	sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
	sceGuEnable(GU_SCISSOR_TEST);
	sceGuEnable(GU_CLIP_PLANES);
	sceGuShadeModel(GU_SMOOTH);
	sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
	sceGuColor(0xFFFFFFFF);
	sceGuSetMatrix(GU_VIEW, &still);
	sceGuSetMatrix(GU_TEXTURE, &still);
	sceGuClearColor(0xFF000000);
	sceGuClear(GU_COLOR_BUFFER_BIT);
	sceGuFinish();
	sceGuSync(0, 0);
	sceGuSetCallback(GU_CALLBACK_FINISH, finished);
	sceDisplayWaitVblankStart();
	sceGuDisplay(GU_TRUE);
	spare = (u8 *)sceGeEdramGetAddr() + LINE * SCREEN_H * 10, spare_end = (u8 *)sceGeEdramGetAddr() + 0x200000;	// the later models have more, but not for us

	static const u8 two[6] = {0, 1, 2, 0, 2, 3};
	for (int i = 0; i < AT_ONCE * 6; i++) order[i] = i / 6 * 4 + two[i % 6];
	for (int i = 0; i < 2; i++) corners[i] = memalign(64, MOST_CORNERS * sizeof(HwVertex));
	cut = memalign(64, MOST_CUT * sizeof(HwVertex));
	paper = memalign(64, hw_low_w * hw_low_h * 4);
	if (!corners[0] || !corners[1] || !cut || !paper) stop("There is no room for the game in memory.");
	memset(paper, 0, hw_low_w * hw_low_h * 4);
	sceKernelDcacheWritebackAll();
}

void video_stop(void) {
	sceGuSync(0, 0);
	sceGuTerm();
}

// ------------------------------------------------------------- what is drawn
// Pictures of at most 512 by 512, in 256 colours: the most that fits. The chip reads them in small
// blocks, and faster from its own memory, which goes to the first ones: floors and walls.
static int level_line(const Sheet *s, int i) { const int least = 16 / s->bytes; return s->line >> i < least ? least : s->line >> i; }
static int level_size(const Sheet *s, int i) { return level_line(s, i) * s->bytes * ((s->h >> i) + 7 & ~7); }

static void sheet(Sheet *to, const char *name, bool repeats, bool quick) {
	char path[64];
	FILE *f = NULL;
	snprintf(path, sizeof(path), "fine_%s.tex", name);
	if (hw_fast) f = fopen(path, "rb");
	if (!f) f = fopen(path + 5, "rb");
	SheetTop top;
	if (!f || fread(&top, sizeof(top), 1, f) != 1 || memcmp(top.mark, "WPT", 3)) stop("The game's pictures are damaged.");
	int size = 0;
	*to = (Sheet){.w = top.w, .h = top.h, .line = top.line, .levels = top.levels, .repeats = repeats, .bytes = top.mark[3] == '2' ? 4 : 1};
	for (int i = 0; i < top.levels; i++) size += level_size(to, i);
	to->colours = memalign(64, 1024);
	if (quick && spare + size <= spare_end) to->data = spare, spare += size;
	else to->data = memalign(64, size), to->kept = true;
	if (!to->colours || !to->data) stop("There is no room for the pictures in memory.");
	if (fread(to->colours, 1024, 1, f) != 1 || fread(to->data, 1, size, f) != (size_t)size) stop("The game's pictures are damaged.");
	fclose(f);
	sceKernelDcacheWritebackAll();
}

void hw_texture(int tex, const char *name, int w, int h, bool repeats) {
	sizes[tex].w = w, sizes[tex].h = h;
	sheet(&textures[tex], name, repeats, true);
}

bool hw_low_seen(void) { return panel_open; }

void hw_picture(const char *name) {
	static char have[24];				// it is only read again if it is another one
	if (!strcmp(have, name)) return;
	snprintf(have, sizeof(have), "%s", name);
	picture_next = !picture_shown;			// the other may still be on its way to the screen
	free(picture[picture_next].data), free(picture[picture_next].colours);
	sheet(&picture[picture_next], name, false, false);
}

HwCorner *hw_models(int count) { free(models); return models = memalign(64, count * sizeof(HwCorner)); }
void hw_models_ready(int first, int count) { sceKernelDcacheWritebackRange(models + first, count * sizeof(HwCorner)); }
float hw_drawing(void) { return took; }
float hw_building(void) { return built; }
void hw_ease(int level) { }
uint32_t hw_beats(void) { return sceDisplayGetVcount(); }

HwVertex *hw_corners(int *most) {
	filling = !filling;
	*most = MOST_CORNERS;
	return corners[filling];
}

static void squares(int kind, const void *from, int size, int first, int count) {
	const u8 *at = (const u8 *)from + first * size;
	for (count /= 4; count > 0; at += AT_ONCE * 4 * size, count -= AT_ONCE)
		sceGuDrawArray(GU_TRIANGLES, kind | GU_INDEX_16BIT, (count > AT_ONCE ? AT_ONCE : count) * 6, order, at);
}

static u32 clamped(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : v * 255; }
static u32 colour(float r, float g, float b) { return clamped(r) | clamped(g) << 8 | clamped(b) << 16 | 0xFF000000u; }

static void use(const Sheet *s) {
	if (!s) {
		sceGuDisable(GU_TEXTURE_2D);
		return;
	}
	sceGuEnable(GU_TEXTURE_2D);
	if (s->bytes == 1) sceGuClutMode(GU_PSM_8888, 0, 255, 0), sceGuClutLoad(32, s->colours);
	sceGuTexMode(s->bytes == 1 ? GU_PSM_T8 : GU_PSM_8888, s->levels - 1, 0, GU_TRUE);
	const u8 *from = s->data;
	for (int i = 0; i < s->levels; from += level_size(s, i++)) sceGuTexImage(i, s->w >> i, s->h >> i, level_line(s, i), from);
	sceGuTexFilter(s->levels > 1 ? GU_LINEAR_MIPMAP_NEAREST : GU_LINEAR, GU_LINEAR);
	sceGuTexLevelMode(GU_TEXTURE_AUTO, -0.5f);
	sceGuTexWrap(s->repeats ? GU_REPEAT : GU_CLAMP, s->repeats ? GU_REPEAT : GU_CLAMP);
	sceGuTexScale(1, 1);
	sceGuTexOffset(0, 0);
}

// Lamps are painted on already. What a torch or an alarm adds is worked out for each corner.
static bool place_lights(const HwScene *s) {
	int on = 0;
	for (int i = HW_LAMPS; i < HW_LIGHTS; i++) {
		const HwLight *l = &s->lights[i];
		if (l->reach <= 0) continue;
		const ScePspFVector3 at = {l->x, l->y, l->z}, ahead = {0, 0, -1};
		sceGuLight(on, l->beam ? GU_SPOTLIGHT : GU_POINTLIGHT, GU_DIFFUSE, &at);
		sceGuLightColor(on, GU_DIFFUSE, colour(l->r, l->g, l->b));
		sceGuLightAtt(on, 1, 0, 5 / (l->reach * l->reach));
		if (l->beam) sceGuLightSpot(on, &ahead, 6, 0.80f);
		on++;
	}
	for (int i = 0; i < 4; i++) i < on ? sceGuEnable(GU_LIGHT0 + i) : sceGuDisable(GU_LIGHT0 + i);
	return on;
}

static void colours(const float *light, bool lit) {	// what is painted on a corner, times this
	if (!lit && (!light || (light[0] > 0.995f && light[1] > 0.995f && light[2] > 0.995f))) {
		sceGuDisable(GU_LIGHTING);
		return;
	}
	sceGuEnable(GU_LIGHTING);
	sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);
	sceGuAmbient(light ? colour(light[0], light[1], light[2]) : 0xFFFFFFFF);
}

static void lens(float tall) {
	ScePspFMatrix4 m = {{tall * 192 / hw_wide, 0, 0, 0}, {0, tall, 0, 0}, {0, 0, (FAR + NEAR) / (NEAR - FAR), -1}, {0, 0, 2 * FAR * NEAR / (NEAR - FAR), 0}};
	sceGuSetMatrix(GU_PROJECTION, &m);
	reach_x = 1700 / (tall * 192 / hw_wide * SCREEN_W / 2), reach_y = 1700 / (tall * SCREEN_H / 2);
}

static void flat_view(void) {			// 256 by 192 in the middle, y going down
	const float w = hw_wide, x0 = 128 - w / 2;
	ScePspFMatrix4 m = {{2 / w, 0, 0, 0}, {0, -2 / 192.0f, 0, 0}, {0, 0, -1, 0}, {-1 - 2 * x0 / w, 1, 0, 1}};
	sceGuSetMatrix(GU_PROJECTION, &m);
}

static void over_all(void) {
	sceGuDisable(GU_DEPTH_TEST);
	sceGuDepthMask(GU_TRUE);
	sceGuDisable(GU_CULL_FACE);
	sceGuDisable(GU_ALPHA_TEST);
	sceGuDisable(GU_LIGHTING);
	sceGuEnable(GU_BLEND);
	sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
	sceGuSetMatrix(GU_MODEL, &still);
}

// The chip counts places on the screen up to 4096 and leaves out whatever goes past that. So what
// reaches too far to the side or behind the camera is cut off here first.
static float beyond(const HwVertex *v, int side) {	// how far inside of each edge
	const float ahead = -v->z;
	return side == 0 ? ahead - NEAR * 1.05f : side == 1 ? ahead * reach_x - v->x : side == 2 ? ahead * reach_x + v->x : side == 3 ? ahead * reach_y - v->y : ahead * reach_y + v->y;
}
static inline bool fits(const HwVertex *v) {
	const float ahead = -v->z;
	return ahead > NEAR * 1.05f && fabsf(v->x) < ahead * reach_x && fabsf(v->y) < ahead * reach_y;
}
static void between(HwVertex *to, const HwVertex *a, const HwVertex *b, float k) {
	#define MIX(what) to->what = a->what + (b->what - a->what) * k;
	MIX(x) MIX(y) MIX(z) MIX(u) MIX(v) MIX(r) MIX(g) MIX(b) MIX(a) MIX(n[0]) MIX(n[1]) MIX(n[2])
}
static void trim(const HwVertex *square) {
	HwVertex one[12], other[12], *in = one, *out = other;
	int n = 4;
	memcpy(in, square, 4 * sizeof(HwVertex));
	for (int side = 0; side < 5 && n > 2; side++) {
		int made = 0;
		for (int i = 0; i < n; i++) {
			const HwVertex *a = &in[i], *b = &in[(i + 1) % n];
			const float p = beyond(a, side), q = beyond(b, side);
			if (p >= 0) out[made++] = *a;
			if ((p >= 0) != (q >= 0)) between(&out[made++], a, b, p / (p - q));
		}
		HwVertex *t = in;
		in = out, out = t, n = made;
	}
	if (n < 3 || cut_used + (n - 2) * 3 > MOST_CUT) return;
	for (int i = 1; i + 1 < n; i++) cut[cut_used++] = in[0], cut[cut_used++] = in[i], cut[cut_used++] = in[i + 1];
}

static void careful(const HwVertex *all, int first, int count) {
	const int before = cut_used;
	int from = first;
	for (int i = first; i < first + count; i += 4) {
		const HwVertex *v = all + i;
		if (fits(v) && fits(v + 1) && fits(v + 2) && fits(v + 3)) continue;
		if (i > from) squares(OWN, all, sizeof(HwVertex), from, i - from);
		from = i + 4;
		trim(v);
	}
	if (first + count > from) squares(OWN, all, sizeof(HwVertex), from, first + count - from);
	if (cut_used == before) return;
	sceKernelDcacheWritebackRange(cut + before, (cut_used - before) * sizeof(HwVertex));
	sceGuDrawArray(GU_TRIANGLES, OWN, cut_used - before, NULL, cut + before);
}

static void rect(float x, float y, float w, float h, u8 r, u8 g, u8 b, u8 a) {
	HwVertex *to = sceGuGetMemory(4 * sizeof(HwVertex));
	for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = i > 1 ? x + w : x, .y = i == 1 || i == 2 ? y + h : y, .r = r, .g = g, .b = b, .a = a};
	use(NULL);
	sceGuDrawArray(GU_TRIANGLE_FAN, OWN, 4, NULL, to);
}

static void draw_top(const HwScene *s) {
	const bool lit = place_lights(s);
	lens(s->tall);
	int is_flat = 0, is_blend = -1, model = -2, tex = -2, cull = -1;
	for (int k = 0; k < s->count; k++) {
		const HwBatch *b = &s->batches[k];
		if (b->flat && !is_flat) {
			is_flat = 1, is_blend = -1, model = -2;
			flat_view();
			over_all();
		}
		if (!b->flat && is_blend != b->blend) {
			is_blend = b->blend;
			sceGuEnable(GU_DEPTH_TEST);
			sceGuDepthFunc(GU_GEQUAL);
			sceGuDepthMask(is_blend ? GU_TRUE : GU_FALSE);	// true keeps it as it is
			sceGuEnable(GU_ALPHA_TEST);
			sceGuAlphaFunc(GU_GREATER, is_blend ? 0 : 127, 255);
			if (is_blend) sceGuEnable(GU_BLEND), sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
			else sceGuDisable(GU_BLEND);
		}
		if (!b->flat && cull != b->cull) {
			cull = b->cull;
			if (cull == CULL_NONE) sceGuDisable(GU_CULL_FACE);
			else sceGuEnable(GU_CULL_FACE), sceGuFrontFace(cull == CULL_BACK ? GU_CCW : GU_CW);
		}
		const bool new_model = model != b->model, new_tex = tex != b->tex;
		if (new_tex) tex = b->tex, use(tex < 0 ? NULL : &textures[tex]);
		if (new_model) {
			model = b->model;
			if (model < 0) sceGuSetMatrix(GU_MODEL, &still), colours(NULL, lit && !b->flat);
			else {
				const HwModel *m = &s->models[model];
				const float *f = m->m;		// numbers of 16 bits count up to one here, and 4096 of them are ours
				const ScePspFMatrix4 at = {{f[0] * 8, f[4] * 8, f[8] * 8, 0}, {f[1] * 8, f[5] * 8, f[9] * 8, 0}, {f[2] * 8, f[6] * 8, f[10] * 8, 0}, {f[3], f[7], f[11], 1}};
				sceGuSetMatrix(GU_MODEL, &at);
				colours(m->light, lit);
			}
		}
		if ((new_model || new_tex) && tex >= 0) model >= 0 ? sceGuTexScale(2048.0f / sizes[tex].w, 2048.0f / sizes[tex].h) : sceGuTexScale(1, 1);
		if (model >= 0) squares(BUILT, models, sizeof(HwCorner), b->first, b->count);
		else if (b->flat || !b->close) squares(OWN, s->own, sizeof(HwVertex), b->first, b->count);
		else careful(s->own, b->first, b->count);
	}
	over_all();
	flat_view();
	if (s->dark > 0) rect(128 - hw_wide / 2.0f - 1, 0, hw_wide + 2, 192, 0, 0, 0, clamped(s->dark));
}

// ------------------------------------------------------------- the panel
#define UNIT (SCREEN_H / 192.0f)
bool panel_at(float x, float y, int *to_x, int *to_y) {
	const float u = (128 - hw_wide / 2.0f + x / UNIT - panel.x) * 256 / panel.w, v = (y / UNIT - panel.y) * 192 / panel.h;
	*to_x = u < 0 ? 0 : u > 255 ? 255 : u, *to_y = v < 0 ? 0 : v > 191 ? 191 : v;
	return u >= -4 && u < 260 && v >= -4 && v < 196;
}

static void copy_paper(const HwLow *low) {
	if (low->from >= low->to) return;
	const u32 *in = low->paper + low->from * hw_low_w;
	u32 *out = paper + low->from * hw_low_w;
	const int n = (low->to - low->from) * hw_low_w;
	for (int i = 0; i < n; i++) out[i] = __builtin_bswap32(in[i]);
	sceKernelDcacheWritebackRange(out, n * 4);
}

static void draw_low(const HwLow *low) {
	const bool asked = low->part == LOW_ASIDE && panel_open, there = asked || (low->part != LOW_ASIDE && low->part != LOW_NOT), framed = low->part != LOW_OVER;
	static float up;			// how far it has come, from below
	panel_part = low->part;
	if (low->part != LOW_ASIDE) panel_open = false;
	up = !there ? 0 : low->part == LOW_ASIDE || low->part == LOW_WANTED ? up + (1 - up) * 0.3f : 1;
	if (up > 0.995f) up = 1;
	panel.y = there ? 0.7f + (1 - up) * 190 : 400;
	if (!there) return;

	const int icons = low->corners < 700 ? low->corners : 700;
	HwVertex *to = sceGuGetMemory((icons + 8) * sizeof(HwVertex));
	const u8 r = clamped(low->light[0]), g = clamped(low->light[1]), b = clamped(low->light[2]);
	const Sheet *back = &picture[picture_shown];
	for (int i = 0; i < 8; i++) {
		const int over = (i & 3) > 1, under = (i & 3) == 1 || (i & 3) == 2;
		to[i] = (HwVertex){.x = over * 256, .y = under * 192, .u = over * hw_low_w / 512.0f, .v = under * hw_low_h / 512.0f, .r = i < 4 ? r : 255, .g = i < 4 ? g : 255, .b = i < 4 ? b : 255, .a = 255};
	}
	memcpy(to + 8, low->icons, icons * sizeof(HwVertex));

	if (framed) rect(128 - hw_wide / 2.0f - 1, 0, hw_wide + 2, 192, 0, 0, 0, 150 * up);
	const ScePspFMatrix4 at = {{panel.w / 256, 0, 0, 0}, {0, panel.h / 192, 0, 0}, {0, 0, 1, 0}, {panel.x, panel.y, 0, 1}};
	sceGuSetMatrix(GU_MODEL, &at);
	const int x0 = (panel.x - 128 + hw_wide / 2.0f) * UNIT + 0.5f, y0 = panel.y * UNIT + 0.5f;
	if (y0 < SCREEN_H) sceGuScissor(x0, y0, hw_low_w, y0 + hw_low_h > SCREEN_H ? SCREEN_H - y0 : hw_low_h);	// icons that turn may not stick out
	if (framed && back->data) use(back), squares(OWN, to, sizeof(HwVertex), 0, 4);
	sceGuEnable(GU_TEXTURE_2D);
	sceGuTexMode(GU_PSM_8888, 0, 0, GU_FALSE);
	sceGuTexImage(0, 512, 512, hw_low_w, paper);
	sceGuTexFilter(GU_LINEAR, GU_LINEAR);
	sceGuTexWrap(GU_CLAMP, GU_CLAMP);
	sceGuTexScale(1, 1);
	sceGuTexFlush();
	squares(OWN, to, sizeof(HwVertex), 4, 4);
	use(&textures[hw_icons]);
	if (icons) squares(OWN, to, sizeof(HwVertex), 8, icons);
	if (low->dark > 0) rect(0, 0, 256, 192, 0, 0, 0, clamped(low->dark));
	sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
	sceGuSetMatrix(GU_MODEL, &still);
}

static void draw_pointer(void) {
	if (!pointer.on || panel_part == LOW_NOT || (panel_part == LOW_ASIDE && !panel_open)) return;
	const float x = 128 - hw_wide / 2.0f + pointer.x / UNIT, y = pointer.y / UNIT;
	use(NULL);
	for (int layer = 0; layer < 2; layer++) {			// a square with two corners in one place
		const float grow = layer ? 0 : 1.1f, at[4][2] = {{x - grow * 0.8f, y - grow * 1.9f}, {x - grow * 0.8f, y + 11 + grow * 2}, {x + 3.2f, y + 8.2f + grow * 1.2f}, {x + 8 + grow * 2, y + 7.6f + grow}};
		HwVertex *to = sceGuGetMemory(4 * sizeof(HwVertex));
		for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = at[i][0], .y = at[i][1], .r = layer ? 255 : 20, .g = layer ? 188 : 12, .b = layer ? 56 : 30, .a = 255};
		sceGuDrawArray(GU_TRIANGLE_FAN, OWN, 4, NULL, to);
	}
}

#ifdef PIECETEST			// the same view three times: the new way, the slow and careful way, and the new way again
int piece_test, piece_fault;
void piece_photo(int which) {
	static u32 *shots[3];
	static int kept;
	extern int port_drawn;
	for (int i = 0; i < 3; i++) if (!shots[i]) shots[i] = malloc(SCREEN_W * SCREEN_H * 4);
	sceGuSync(0, 0);
	const u32 *from = (const u32 *)(((u32)sceGeEdramGetAddr() + (u32)behind) | 0x40000000);
	for (int y = 0; y < SCREEN_H; y++) memcpy(shots[which] + y * SCREEN_W, from + y * LINE, SCREEN_W * 4);
	static int drawn[3];
	drawn[which] = port_drawn;
	if (which < 2) return;
	int differ[2] = {0};
	for (int k = 0; k < 2; k++) for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
		const u32 a = shots[0][i], b = shots[k + 1][i];
		int most = 0;
		for (int s = 0; s < 24; s += 8) { const int d = abs((int)(a >> s & 255) - (int)(b >> s & 255)); if (d > most) most = d; }
		differ[k] += most > 24;
	}
	int lit = 0;
	for (int i = 0; i < SCREEN_W * SCREEN_H; i++) lit += (shots[0][i] & 0xf0f0f0) != 0;
	note("piecetest%s: lit %d, %d differ from the careful way, %d from itself; corners %d and %d", piece_fault ? " FAULT" : "", lit, differ[0], differ[1], drawn[0], drawn[1]);
	static int tests;
	const bool fault = piece_fault;
	piece_fault = ++tests % 4 == 3;
	if (!fault && differ[0] > differ[1] + 60 && kept < 8) for (int k = 0; k < 2; k++) {
		char name[24];
		snprintf(name, sizeof(name), "shot%d%c.raw", kept, "ab"[k]);
		FILE *f = fopen(name, "wb");
		if (f) fwrite(shots[k], 4, SCREEN_W * SCREEN_H, f), fclose(f);
		if (k) note("kept as shot%d", kept++);
	}
}
#endif

#ifdef AUTOPLAY
extern int port_drawn;
extern float port_worst;
void port_speed(char *to, int size);
static void video_note(int batches) {
	static u32 count;
	if (count++ % 60) return;
	char speed[64];
	port_speed(speed, sizeof(speed));
	note("%u [%s] worst %.1f, corners %d in %d, cut %d, memory used %d KB, spare graphics memory %d KB, list %d KB", count, speed, port_worst, port_drawn, batches, cut_used, mallinfo().uordblks / 1024, (int)(spare_end - spare) / 1024, sceGuCheckList() / 1024);
	port_worst = 0;
#ifdef PROFILE
	static const char *const names[P_COUNT] = {"mix", "step", "draw", "mesh", "loose", "block", "scene", "low", "build", "sync", "blank"};
	static u32 then, beats;
	const u32 at = now(), shown = sceDisplayGetVcount();
	char line[300];
	int n = snprintf(line, sizeof(line), "   %u beats, of %u us:", shown - beats, at - then);
	for (int i = 0; i < P_COUNT; i++) n += snprintf(line + n, sizeof(line) - n, " %s %u", names[i], prof[i]), prof[i] = 0;
	extern uint32_t prof_gaps[5];
	extern int prof_parts[4];
	extern float prof_him;
	note("ready made %d, made now %d, him at %.2f", prof_parts[0], prof_parts[1], prof_him);
	note("%s gaps %u %u %u %u changes %u", line, prof_gaps[0], prof_gaps[1], prof_gaps[2], prof_gaps[3], prof_gaps[4]);
	memset(prof_gaps, 0, sizeof(prof_gaps));
	then = now(), beats = sceDisplayGetVcount();
#endif
}
#else
#define video_note(batches) ((void)0)
#endif

void hw_show(const HwScene *top, const HwLow *low) {
	// The last picture was made while the game went on. Now it goes up.
	static bool any;
	ON(P_SYNC) sceGuSync(0, 0); OFF(P_SYNC)
	if (any && ended > began) took = (ended - began) / 1000.0f;
	ON(P_BLANK)
	static u32 last;
	do sceDisplayWaitVblankStart(); while (sceDisplayGetVcount() - last < (u32)hw_due);
	const u32 beat = sceDisplayGetVcount();
	OFF(P_BLANK)
	if (!(beat & 127) && scePowerGetCpuClockFrequencyInt() < 300) scePowerSetClockFrequency(333, 333, 166);	// it may have been asleep
#ifdef PROFILE
	extern uint32_t prof_gaps[5];
	static u32 gap;
	const u32 was = gap;
	gap = beat - last, prof_gaps[gap > 4 ? 3 : gap - 1]++, prof_gaps[4] += gap != was;
#endif
	last = beat;
	ON(P_BUILD)
	if (any) behind = sceGuSwapBuffers();
	any = true;
	building = now();
	cut_used = 0;
	picture_shown = picture_next;
	ON(P_BLOCK) copy_paper(low); OFF(P_BLOCK)
	sceKernelDcacheWritebackAll();			// quicker than going through all of the corners
	sceGuStart(GU_SEND, list);
	sceGuDrawBufferList(GU_PSM_8888, behind, LINE);
	sceGuClearColor(0xFF000000);
	sceGuClearDepth(0);
	sceGuDepthMask(GU_FALSE);
	sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
	if (top->count) draw_top(top);
	else over_all(), flat_view();
	draw_low(low);
	draw_pointer();
	video_note(top->count);
	sceGuFinish();
	began = now();
	sceGuSendList(GU_TAIL, list, NULL);	// all at once: a word to the system for each part of it took longer
	OFF(P_BUILD)
	built = (now() - building) / 1000.0f;
}
