// The Wii's picture. One screen has to do for two: the facility fills it, and what is on the DS's
// bottom screen comes up over it when it is needed, or when somebody asks for it.
#include "hw_wii.h"
#include <malloc.h>
#include <math.h>
#include <ogc/conf.h>
#include <ogc/tpl.h>
#include <stdlib.h>
#include <string.h>

#define MOST_CORNERS 120000
#define AT_ONCE 65532				// corners that 16 bits can count, a whole number of squares
#define TEXTURES 40
#define NEAR 0.03f
#define FAR 20.0f
#define FIFO (512 * 1024)

int hw_wide = 256, hw_low_w = 600, hw_low_h = 448;
bool hw_one_screen = true;
Pointer pointer;
bool panel_open;
int panel_part = LOW_NOT;

static GXRModeObj *mode;
static void *screens[2];
static int showing;
static HwVertex *corners[2], *low_corners[2];
static int filling, low_filling;
static HwCorner *models;
static GXTexObj textures[TEXTURES], white, picture[2], paper;
static void *picture_data[2];
static u8 *paper_data, white_data[32] ATTRIBUTE_ALIGN(32);
static struct { u16 w, h; } sizes[TEXTURES];
static int picture_shown, picture_next;
static Mtx still;
static struct { float x, y, w, h; } panel = {8, 6, 240, 180};	// in 192nds of the height, 128 in the middle
static u64 began;
static volatile u64 ended;
static float built;

static void finished(void) { ended = gettime(); }
static volatile u32 beats;
static void beat(u32 count) { beats++; }
static bool begun;
static void drawn(void) { if (begun) GX_WaitDrawDone(); }		// waits for the last picture, if there was one

void video_start(void) {
	VIDEO_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
		hw_wide = 340, hw_low_w = 452;
		mode->viWidth = 704, mode->viXOrigin = (VI_MAX_WIDTH_NTSC - 704) / 2;
	}
	VIDEO_Configure(mode);
	for (int i = 0; i < 2; i++) screens[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode)), VIDEO_ClearFrameBuffer(mode, screens[i], COLOR_BLACK);
	VIDEO_SetNextFramebuffer(screens[0]);
	VIDEO_SetBlack(FALSE);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	void *fifo = memalign(32, FIFO);
	memset(fifo, 0, FIFO);
	GX_Init(fifo, FIFO);
	GX_SetCopyClear((GXColor){12, 15, 9, 255}, GX_MAX_Z24);		// as dark as between the tiles, for wherever two of them do not quite meet
	GX_SetViewport(0, 0, mode->fbWidth, mode->efbHeight, 0, 1);
	GX_SetScissor(0, 0, mode->fbWidth, mode->efbHeight);
	u32 lines = GX_SetDispCopyYScale(GX_GetYScaleFactor(mode->efbHeight, mode->xfbHeight));
	GX_SetDispCopySrc(0, 0, mode->fbWidth, mode->efbHeight);
	GX_SetDispCopyDst(mode->fbWidth, lines);
	GX_SetCopyFilter(mode->aa, mode->sample_pattern, GX_TRUE, mode->vfilter);
	GX_SetFieldMode(mode->field_rendering, mode->viHeight == 2 * mode->xfbHeight ? GX_ENABLE : GX_DISABLE);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetDispCopyGamma(GX_GM_1_0);
	GX_SetDrawDoneCallback(finished);
	VIDEO_SetPostRetraceCallback(beat);

	for (int i = 0; i < 2; i++) {
		corners[i] = memalign(32, MOST_CORNERS * sizeof(HwVertex)), low_corners[i] = memalign(32, 1024 * sizeof(HwVertex));
		if (!corners[i] || !low_corners[i]) stop("There is no room for the game in memory.");
	}
	memset(white_data, 255, sizeof(white_data));
	DCFlushRange(white_data, sizeof(white_data));
	GX_InitTexObj(&white, white_data, 4, 4, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
	paper_data = memalign(32, hw_low_w * hw_low_h * 4);
	memset(paper_data, 0, hw_low_w * hw_low_h * 4);
	DCFlushRange(paper_data, hw_low_w * hw_low_h * 4);
	GX_InitTexObj(&paper, paper_data, hw_low_w, hw_low_h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);

	// Two kinds of corner: this frame's own, and what was built beforehand.
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_INDEX16), GX_SetVtxDesc(GX_VA_NRM, GX_INDEX16), GX_SetVtxDesc(GX_VA_CLR0, GX_INDEX16), GX_SetVtxDesc(GX_VA_TEX0, GX_INDEX16);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0), GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_S16, 12);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0), GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_S16, 4);
	for (int f = GX_VTXFMT0; f <= GX_VTXFMT1; f++) GX_SetVtxAttrFmt(f, GX_VA_NRM, GX_NRM_XYZ, GX_S8, 0), GX_SetVtxAttrFmt(f, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
	GX_SetNumChans(1);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
	GX_InvVtxCache();
	GX_InvalidateTexAll();
	guMtxIdentity(still);
}

void video_stop(void) {
	drawn();
	GX_AbortFrame();
	GX_Flush();
	VIDEO_SetBlack(TRUE);
	VIDEO_Flush();
}

// ------------------------------------------------------------- what is drawn
static void *sheet(GXTexObj *t, const char *name, bool repeats, bool smooth) {
	char path[64];
	NOTE("picture %s", name)
	snprintf(path, sizeof(path), "%s.tpl", name);
	FILE *f = fopen(path, "rb");
	u8 *all = NULL;
	long size = 0;
	if (f) {
		fseek(f, 0, SEEK_END), size = ftell(f), rewind(f);
		all = memalign(32, (size + 31) & ~31);
		if (all && fread(all, 1, size, f) != (size_t)size) free(all), all = NULL;
		fclose(f);
	}
	const u32 *top = (const u32 *)all;		// a mark, how many, and where; then where its size, kind and place are
	if (!all || size < 64 || top[0] != 0x0020AF30) stop("The game's pictures are damaged, or not where the game is.");
	const u8 *about = all + *(const u32 *)(all + top[2]);
	const u16 h = ((const u16 *)about)[0], w = ((const u16 *)about)[1];
	const u32 kind = ((const u32 *)about)[1], place = ((const u32 *)about)[2];
	const int most = about[0x22];
	u8 *data = all + place;
	if ((u32)data & 31) stop("The game's pictures are damaged.");
	DCFlushRange(all, size);
	const u8 edge = repeats ? GX_REPEAT : GX_CLAMP;
	GX_InitTexObj(t, data, w, h, kind, edge, edge, most > 0);
	GX_InitTexObjLOD(t, most > 0 ? GX_LIN_MIP_LIN : smooth ? GX_LINEAR : GX_NEAR, smooth ? GX_LINEAR : GX_NEAR, 0, most, 0, GX_DISABLE, GX_DISABLE, most > 0 ? GX_ANISO_2 : GX_ANISO_1);
	return all;
}

void hw_texture(int tex, const char *name, int w, int h, bool repeats) {
	sizes[tex].w = w, sizes[tex].h = h;
	sheet(&textures[tex], name, repeats, true);
}

void hw_picture(const char *name) {
	drawn();
	picture_next = !picture_shown;
	free(picture_data[picture_next]);
	picture_data[picture_next] = sheet(&picture[picture_next], name, false, true);
}

HwCorner *hw_models(int count) { return models = memalign(32, count * sizeof(HwCorner)); }
void hw_models_ready(int first, int count) { DCFlushRange(models + first, count * sizeof(HwCorner)); }
float hw_drawing(void) { return ended > began ? ticks_to_microsecs(ended - began) / 1000.0f : 0; }
float hw_building(void) { return built; }
void hw_ease(int level) { }

// A television of fifty pictures a second goes by the clock instead.
u32 hw_beats(void) {
	if (mode && (mode->viTVMode >> 2) == VI_PAL) return ticks_to_microsecs(gettime()) * 60 / 1000000;
	return beats;
}

HwVertex *hw_corners(int *most) {
	filling = !filling;
	*most = MOST_CORNERS;
	return corners[filling];
}

static void squares(int format, const void *from, int size, int first, int count) {
	const u8 *at = (const u8 *)from + first * size;
	const bool own = format == GX_VTXFMT0;
	for (; count > 0; at += AT_ONCE * size, count -= AT_ONCE) {
		const int n = count > AT_ONCE ? AT_ONCE : count;
		GX_SetArray(GX_VA_POS, (void *)at, size), GX_SetArray(GX_VA_TEX0, (void *)(at + (own ? offsetof(HwVertex, u) : offsetof(HwCorner, u))), size);
		GX_SetArray(GX_VA_CLR0, (void *)(at + (own ? offsetof(HwVertex, r) : offsetof(HwCorner, r))), size), GX_SetArray(GX_VA_NRM, (void *)(at + (own ? offsetof(HwVertex, n) : offsetof(HwCorner, n))), size);
		GX_Begin(GX_QUADS, format, n);
		for (u32 i = 0; i < (u32)n; i++) wgPipe->U32 = i << 16 | i, wgPipe->U32 = i << 16 | i;
		GX_End();
	}
}

static u8 clamped(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : v * 255; }

// Lamps are painted on already. What a torch or an alarm adds is worked out for each corner.
static int place_lights(const HwScene *s) {
	int on = 0;
	for (int i = HW_LAMPS; i < HW_LIGHTS; i++) {
		const HwLight *l = &s->lights[i];
		if (l->reach <= 0) continue;
		GXLightObj o;
		GX_InitLightPos(&o, l->x, l->y, l->z);
		GX_InitLightColor(&o, (GXColor){clamped(l->r), clamped(l->g), clamped(l->b), 255});
		GX_InitLightDir(&o, 0, 0, -1);
		if (l->beam) GX_InitLightSpot(&o, 34, GX_SP_COS2);
		else GX_InitLightAttnA(&o, 1, 0, 0);
		GX_InitLightAttnK(&o, 1, 0, 5 / (l->reach * l->reach));
		GX_LoadLightObj(&o, 1 << i);
		on |= 1 << i;
	}
	return on;
}

static void colours(const float *light, int lights) {	// what is painted on a corner, times this
	static const float all[3] = {1, 1, 1};
	if (!light) light = all;
	GX_SetChanAmbColor(GX_COLOR0A0, (GXColor){clamped(light[0]), clamped(light[1]), clamped(light[2]), 255});
	GX_SetChanCtrl(GX_COLOR0, GX_ENABLE, GX_SRC_REG, GX_SRC_VTX, lights, lights ? GX_DF_CLAMP : GX_DF_NONE, lights ? GX_AF_SPOT : GX_AF_NONE);
	GX_SetChanCtrl(GX_ALPHA0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);
}

static void scale_texture(float w, float h) {
	Mtx m;
	guMtxScale(m, w, h, 1);
	GX_LoadTexMtxImm(m, GX_TEXMTX0, GX_MTX2x4);
}

static void over_all(void) {
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
}

static void as_it_is(void) {			// corners that are in view already
	GX_LoadPosMtxImm(still, GX_PNMTX0), GX_LoadNrmMtxImm(still, GX_PNMTX0);
	colours(NULL, 0);
	scale_texture(1, 1);
}

// A flat rectangle straight away, without a place of its own in memory.
static int plain_used;
static void rect(float x, float y, float w, float h, u8 r, u8 g, u8 b, u8 a) {
	if (plain_used + 4 > 256) return;
	HwVertex *to = low_corners[low_filling] + 1024 - 256 + plain_used;
	for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = i > 1 ? x + w : x, .y = i == 1 || i == 2 ? y + h : y, .r = r, .g = g, .b = b, .a = a};
	DCFlushRange(to, 4 * sizeof(HwVertex));
	GX_LoadTexObj(&white, GX_TEXMAP0);
	squares(GX_VTXFMT0, low_corners[low_filling], sizeof(HwVertex), 1024 - 256 + plain_used, 4);
	plain_used += 4;
}

static void flat_view(float scale) {		// 256 by 192 in the middle
	Mtx44 flat;
	guOrtho(flat, 96 - 96 / scale, 96 + 96 / scale, 128 - hw_wide / 2 / scale, 128 + hw_wide / 2 / scale, -1, 1);
	GX_LoadProjectionMtx(flat, GX_ORTHOGRAPHIC);
}

#define SAFE 0.93f				// how much of the picture every television shows
static void draw_top(const HwScene *s) {
	Mtx44 lens;
	const int lights = place_lights(s);
	guPerspective(lens, 2 * atanf(1 / s->tall) * (float)(180 / M_PI), hw_wide / 192.0f, NEAR, FAR);
	GX_LoadProjectionMtx(lens, GX_PERSPECTIVE);
	int is_flat = 0, is_blend = -1, model = -2, tex = -2, cull = -1;
	for (int k = 0; k < s->count; k++) {
		const HwBatch *b = &s->batches[k];
		if (b->flat && !is_flat) {
			is_flat = 1, is_blend = -1;
			flat_view(SAFE);
			over_all();
		}
		if (!b->flat && is_blend != b->blend) {
			is_blend = b->blend;
			GX_SetZMode(GX_TRUE, GX_LEQUAL, is_blend ? GX_FALSE : GX_TRUE);
			GX_SetAlphaCompare(GX_GREATER, is_blend ? 0 : 127, GX_AOP_AND, GX_ALWAYS, 0);
			GX_SetZCompLoc(GX_FALSE);
			GX_SetBlendMode(is_blend ? GX_BM_BLEND : GX_BM_NONE, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
		}
		if (!b->flat && cull != b->cull) cull = b->cull, GX_SetCullMode(cull == CULL_NONE ? GX_CULL_NONE : cull == CULL_BACK ? GX_CULL_FRONT : GX_CULL_BACK);	// it calls the other side the front
		const bool new_model = model != b->model, new_tex = tex != b->tex;
		if (new_tex) tex = b->tex, GX_LoadTexObj(tex < 0 ? &white : &textures[tex], GX_TEXMAP0);
		if (new_model) {
			model = b->model;
			if (model < 0) as_it_is();
			else {
				const HwModel *m = &s->models[model];
				Mtx at, turn;
				memcpy(at, m->m, sizeof(at));
				GX_LoadPosMtxImm(at, GX_PNMTX0);
				if (!guMtxInverse(at, turn)) guMtxCopy(at, turn);
				else guMtxTranspose(turn, turn);
				GX_LoadNrmMtxImm(turn, GX_PNMTX0);
				colours(m->light, lights);
			}
		}
		if (model >= 0 && (new_model || new_tex)) tex >= 0 ? scale_texture(1.0f / sizes[tex].w, 1.0f / sizes[tex].h) : scale_texture(1, 1);
		if (model < 0) squares(GX_VTXFMT0, s->own, sizeof(HwVertex), b->first, b->count);
		else squares(GX_VTXFMT1, models, sizeof(HwCorner), b->first, b->count);
	}
	as_it_is();
	over_all();
	flat_view(1);
	if (s->dark > 0) rect(128 - hw_wide / 2, 0, hw_wide, 192, 0, 0, 0, clamped(s->dark));
}

// ------------------------------------------------------------- the panel
bool panel_at(float x, float y, int *to_x, int *to_y) {
	const float u = (128 - hw_wide / 2 + x * hw_wide / 640 - panel.x) * 256 / panel.w, v = (y * 192 / 480 - panel.y) * 192 / panel.h;
	*to_x = u < 0 ? 0 : u > 255 ? 255 : u, *to_y = v < 0 ? 0 : v > 191 ? 191 : v;
	return u >= -4 && u < 260 && v >= -4 && v < 196;
}

static void copy_paper(const HwLow *low) {	// the chip keeps it in squares of four by four, alpha and red apart from green and blue
	if (low->from >= low->to) return;
	const int from = low->from >> 2, to = (low->to + 3) >> 2;
	for (int row = from; row < to; row++) {
		u8 *out = paper_data + row * hw_low_w * 16;
		for (int x = 0; x < hw_low_w; x += 4, out += 64) for (int y = 0; y < 4; y++) {
			const u32 *in = low->paper + (row * 4 + y) * hw_low_w + x;
			for (int i = 0; i < 4; i++) {
				const u32 c = in[i];
				u8 *at = out + (y * 4 + i) * 2;
				at[0] = c, at[1] = c >> 24, at[32] = c >> 16, at[33] = c >> 8;
			}
		}
	}
	DCFlushRange(paper_data + from * hw_low_w * 16, (to - from) * hw_low_w * 16);
}

static void draw_low(const HwLow *low) {
	const bool asked = low->part == LOW_ASIDE && panel_open, there = asked || (low->part != LOW_ASIDE && low->part != LOW_NOT), framed = low->part != LOW_OVER;
	static float up;			// how far it has come, from below
	panel_part = low->part;
	if (low->part != LOW_ASIDE) panel_open = false;
	up = !there ? 0 : low->part == LOW_ASIDE || low->part == LOW_WANTED ? up + (1 - up) * 0.3f : 1;
	panel.y = there ? 6 + (1 - up) * 190 : 400;
	if (!there) return;

	HwVertex *to = low_corners[low_filling];
	const u8 r = clamped(low->light[0]), g = clamped(low->light[1]), b = clamped(low->light[2]);
	for (int i = 0; i < 8; i++) {
		const int over = (i & 3) > 1, under = (i & 3) == 1 || (i & 3) == 2;
		to[i] = (HwVertex){over * 256, under * 192, 0, over, under, i < 4 ? r : 255, i < 4 ? g : 255, i < 4 ? b : 255, 255};
	}
	const int icons = low->corners < 700 ? low->corners : 700;
	memcpy(to + 8, low->icons, icons * sizeof(HwVertex));
	DCFlushRange(to, (icons + 8) * sizeof(HwVertex));

	if (framed) {
		rect(128 - hw_wide / 2, 0, hw_wide, 192, 0, 0, 0, 110 * up);
		rect(panel.x - 1.5f, panel.y - 1.5f, panel.w + 3, panel.h + 3, 36, 22, 60, 255);
	}
	Mtx at;
	guMtxScale(at, panel.w / 256, panel.h / 192, 1);
	guMtxTransApply(at, at, panel.x, panel.y, 0);
	GX_LoadPosMtxImm(at, GX_PNMTX0);
	const float units = 640.0f / hw_wide;		// icons that turn may not stick out
	if (panel.y < 188) GX_SetScissor((panel.x - 128 + hw_wide / 2) * units, panel.y * 2.5f, panel.w * units, (panel.y + panel.h > 192 ? 192 - panel.y : panel.h) * 2.5f);
	if (framed && picture_data[picture_shown]) GX_LoadTexObj(&picture[picture_shown], GX_TEXMAP0), squares(GX_VTXFMT0, to, sizeof(HwVertex), 0, 4);
	GX_LoadTexObj(&paper, GX_TEXMAP0);
	squares(GX_VTXFMT0, to, sizeof(HwVertex), 4, 4);
	GX_LoadTexObj(&textures[hw_icons], GX_TEXMAP0);
	if (icons) squares(GX_VTXFMT0, to, sizeof(HwVertex), 8, icons);
	if (low->dark > 0) rect(0, 0, 256, 192, 0, 0, 0, clamped(low->dark));
	GX_SetScissor(0, 0, mode->fbWidth, mode->efbHeight);
	GX_LoadPosMtxImm(still, GX_PNMTX0);
}

static void draw_pointer(void) {
	if (!pointer.on || panel_part == LOW_NOT) return;
	const float x = 128 - hw_wide / 2 + pointer.x * hw_wide / 640, y = pointer.y * 0.4f;
	const bool on = panel_part != LOW_ASIDE || panel_open;		// an arrow for the panel, and a small cross over the facility
	if (!on) {
		rect(x - 3.4f, y - 0.9f, 6.8f, 1.8f, 0, 0, 0, 160), rect(x - 0.9f, y - 3.4f, 1.8f, 6.8f, 0, 0, 0, 160);
		rect(x - 2.9f, y - 0.4f, 5.8f, 0.8f, 255, 255, 255, 255), rect(x - 0.4f, y - 2.9f, 0.8f, 5.8f, 255, 255, 255, 255);
		return;
	}
	for (int layer = 0; layer < 2; layer++) {			// a square with two corners in one place
		const float grow = layer ? 0 : 1.1f, at[4][2] = {{x - grow * 0.8f, y - grow * 1.9f}, {x - grow * 0.8f, y + 11 + grow * 2}, {x + 3.2f, y + 8.2f + grow * 1.2f}, {x + 8 + grow * 2, y + 7.6f + grow}};
		if (plain_used + 4 > 256) return;
		HwVertex *to = low_corners[low_filling] + 1024 - 256 + plain_used;
		for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = at[i][0], .y = at[i][1], .r = layer ? 255 : 20, .g = layer ? 188 : 12, .b = layer ? 56 : 30, .a = 255};
		DCFlushRange(to, 4 * sizeof(HwVertex));
		GX_LoadTexObj(&white, GX_TEXMAP0);
		squares(GX_VTXFMT0, low_corners[low_filling], sizeof(HwVertex), 1024 - 256 + plain_used, 4);
		plain_used += 4;
	}
}

#ifdef AUTOPLAY
#ifndef SHOT_EVERY
#define SHOT_EVERY 120
#endif
extern int port_drawn;
static int port_batches;
void port_speed(char *to, int size);
extern float port_worst;
// A test build keeps pictures of itself on the card, and says how long things take.
static void video_note(void) {
	static u32 count;
	if (count < 4) NOTE("frame %u, %d batches, %d corners", count, port_batches, port_drawn)
	if (++count % SHOT_EVERY) return;
	char path[32], speed[64];
	snprintf(path, sizeof(path), "shots/%04u.raw", count / SHOT_EVERY);
	FILE *f = fopen(path, "wb");
	if (f) fwrite(MEM_K1_TO_K0(screens[showing]), 2, mode->fbWidth * mode->xfbHeight, f), fclose(f);
	f = fopen("shots/times.txt", "a");
	port_speed(speed, sizeof(speed));
	if (f) fprintf(f, "%u [%s] worst %.1f, corners %d, free %u and %u KB, and %u KB of what was taken; in use by name %u KB\n", count, speed, port_worst, port_drawn, SYS_GetArena1Size() / 1024, SYS_GetArena2Size() / 1024, (unsigned)mallinfo().fordblks / 1024, (unsigned)mallinfo().uordblks / 1024), fclose(f);
	port_worst = 0;
}
#else
#define video_note() ((void)0)
#endif

void hw_show(const HwScene *top, const HwLow *low) {
	// The last picture was made while the game went on. Now it goes up.
	static bool any;
	if (any) {
		drawn();
		showing = !showing;
		VIDEO_SetNextFramebuffer(screens[showing]);
		VIDEO_Flush();
		video_note();
	}
	VIDEO_WaitVSync();
	any = true;
	began = gettime();
#ifdef AUTOPLAY
	port_batches = top->count;
#endif
	low_filling = !low_filling, plain_used = 0;
	picture_shown = picture_next;
	copy_paper(low);
	DCFlushRange((void *)top->own, top->corners * sizeof(HwVertex));
	GX_InvVtxCache();
	GX_InvalidateTexAll();
	if (top->count) draw_top(top);
	else as_it_is(), over_all(), flat_view(1);
	draw_low(low);
	draw_pointer();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetColorUpdate(GX_TRUE);
	GX_CopyDisp(screens[!showing], GX_TRUE);
	GX_SetDrawDone();
	begun = true;
	built = ticks_to_microsecs(gettime() - began) / 1000.0f;
}
