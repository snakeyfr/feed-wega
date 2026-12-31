// The 3DS's screens. The top one is drawn at twice its size and shrunk, both ways if there is time
// for it, or once for each eye when the 3D slider is up. Lamps shine on wet floors and metal, pixel by pixel.
#include "hw_3ds.h"
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <tex3ds.h>
#include "scene_shbin.h"

#define MOST_CORNERS 60000
#define MOST_QUADS 16380			// that 16 bits can count the corners of
#define TEXTURES 40
#define NEAR 0.03f
#define FAR 20.0f
#define EYES 0.028f			// how far apart, with the slider right up: about 11 cm
#define SCREEN 0.85f			// what is this far off seems to be at the screen itself

int hw_wide = 320, hw_low_w = 320, hw_low_h = 240;

static C3D_RenderTarget *once[3], *eyes[2][2], *bottom;	// from the finest to the plainest, all in the same place
static bool deep;			// whether each eye has its own
static int ease, eased = -1;		// what was asked for, and what is set up
static DVLB_s *code;
static shaderProgram_s program;
static int at_projection, at_model, at_pos, at_uv, at_light;
static C3D_AttrInfo floats, shorts;
static C3D_Tex textures[TEXTURES], white, picture[2], paper;
static struct { u16 w, h; } sizes[TEXTURES];
static int picture_shown, picture_next;
static HwCorner *models;
static int model_corners;
static HwVertex *corners[2], *low_corners[2];
static int filling, low_filling;
static u16 *order;
static C3D_LightEnv lamps;
static C3D_Light lights[HW_LIGHTS];
static C3D_LightLut gleam, cone;
static C3D_LightLutDA fades[HW_LIGHTS];
static float faded[HW_LIGHTS];

static float fade(float far, float reach, float nothing) {
	float k = 1 - far * far / (reach * reach);
	return k > 0 ? k * k : 0;
}
static float inside(float c, float nothing) {		// of a torch's beam
	float k = (c - 0.80f) / 0.17f;
	return k <= 0 ? 0 : k >= 1 ? 1 : k * k * (3 - 2 * k);
}

static C3D_RenderTarget *target(int w, int h, void *colour, void *depth) {
	C3D_Tex sheet = {0};
	sheet.data = colour, sheet.fmt = GPU_RGBA8, sheet.width = w, sheet.height = h, sheet.size = w * h * 4;
	C3D_RenderTarget *t = C3D_RenderTargetCreateFromTex(&sheet, GPU_TEXFACE_2D, 0, -1);
	if (t && depth) C3D_FrameBufDepth(&t->frameBuf, depth, GPU_RB_DEPTH24);
	return t;
}

static int coarse(bool two) { return two ? ease > 1 : ease > 2 ? 2 : ease > 0; }

static void outputs(bool two) {
	const u32 how = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8);
	deep = two, eased = ease;
	const int c = coarse(two), shrink = two ? c ? GX_TRANSFER_SCALE_NO : GX_TRANSFER_SCALE_X : c == 2 ? GX_TRANSFER_SCALE_NO : c ? GX_TRANSFER_SCALE_X : GX_TRANSFER_SCALE_XY;
	if (two) {
		for (int i = 0; i < 2; i++) C3D_RenderTargetSetOutput(eyes[c][i], GFX_TOP, i ? GFX_RIGHT : GFX_LEFT, how | GX_TRANSFER_SCALING(shrink));
	} else {
		C3D_RenderTargetSetOutput(NULL, GFX_TOP, GFX_RIGHT, 0);
		C3D_RenderTargetSetOutput(once[c], GFX_TOP, GFX_LEFT, how | GX_TRANSFER_SCALING(shrink));
	}
	gfxSet3D(two);
	C3D_RenderTargetSetOutput(bottom, GFX_BOTTOM, GFX_LEFT, how | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}

static void attributes(C3D_AttrInfo *info, GPU_FORMATS kind, int place) {
	AttrInfo_Init(info);
	AttrInfo_AddLoader(info, 0, kind, place);
	AttrInfo_AddLoader(info, 1, kind, 2);
	AttrInfo_AddLoader(info, 2, GPU_UNSIGNED_BYTE, 4);
	AttrInfo_AddLoader(info, 3, GPU_BYTE, 4);
}

static void smooth(C3D_Tex *t, bool repeats) {
	GPU_TEXTURE_WRAP_PARAM edge = repeats ? GPU_REPEAT : GPU_CLAMP_TO_EDGE;
	C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetFilterMipmap(t, GPU_LINEAR);
	C3D_TexSetWrap(t, edge, edge);
}

static void sheet(C3D_Tex *t, const char *name, bool repeats) {
	char path[64];
	// The sharper one, if they have it. The older models get theirs pressed: it takes no more room
	// than the one that comes with the game. For the others the models still have to fit in after it.
	snprintf(path, sizeof(path), hw_fast ? "%s.t3x" : "%s_old.t3x", name);
	FILE *f = !hw_fast || linearSpaceFree() > (40 << 20) ? pack_file(path, NULL) : NULL;
	Tex3DS_Texture found = f ? Tex3DS_TextureImportStdio(f, t, NULL, false) : NULL;
	if (f) fclose(f);
	if (!found) {
		snprintf(path, sizeof(path), "romfs:/%s.t3x", name);
		f = fopen(path, "rb");
		found = f ? Tex3DS_TextureImportStdio(f, t, NULL, false) : NULL;
		if (f) fclose(f);
	}
	if (!found) stop("The game's pictures are damaged.");
	Tex3DS_TextureFree(found);
	smooth(t, repeats);
}

void video_start(void) {
	gfxInitDefault();
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 6);
	C3D_FrameRate(60);

	// Each half of video memory holds three million bytes, and these just fit.
	void *big = vramMemAlignAt(480 * 800 * 4, 0x80, VRAM_ALLOC_A), *big_depth = vramMemAlignAt(480 * 800 * 3, 0x80, VRAM_ALLOC_A), *low = vramMemAlignAt(240 * 320 * 4, 0x80, VRAM_ALLOC_A);
	once[0] = target(480, 800, big, big_depth), once[1] = target(480, 400, big, big_depth), once[2] = target(240, 400, big, big_depth), bottom = target(240, 320, low, NULL);
	for (int i = 0; i < 2; i++) {
		void *colour = vramMemAlignAt(480 * 400 * 4, 0x80, VRAM_ALLOC_B), *depth = vramMemAlignAt(480 * 400 * 3, 0x80, VRAM_ALLOC_B);
		eyes[0][i] = target(480, 400, colour, depth), eyes[1][i] = target(240, 400, colour, depth);
		if (!colour || !depth) stop("There is no room for the picture.");
	}
	if (!big || !big_depth || !low) stop("There is no room for the picture.");
	outputs(false);

	code = DVLB_ParseFile((u32 *)scene_shbin, scene_shbin_size);
	shaderProgramInit(&program);
	shaderProgramSetVsh(&program, &code->DVLE[0]);
	C3D_BindProgram(&program);
	at_projection = shaderInstanceGetUniformLocation(program.vertexShader, "projection"), at_model = shaderInstanceGetUniformLocation(program.vertexShader, "modelView");
	at_pos = shaderInstanceGetUniformLocation(program.vertexShader, "posScale"), at_uv = shaderInstanceGetUniformLocation(program.vertexShader, "uvScale");
	at_light = shaderInstanceGetUniformLocation(program.vertexShader, "light");
	AttrInfo_Init(&floats);
	AttrInfo_AddLoader(&floats, 0, GPU_FLOAT, 3);
	AttrInfo_AddLoader(&floats, 1, GPU_FLOAT, 2);
	AttrInfo_AddLoader(&floats, 2, GPU_UNSIGNED_BYTE, 4);
	AttrInfo_AddLoader(&floats, 3, GPU_BYTE, 4);
	attributes(&shorts, GPU_SHORT, 4);

	order = linearAlloc(MOST_QUADS * 6 * sizeof(u16));
	for (int i = 0; i < MOST_QUADS; i++) {
		static const u8 two[6] = {0, 1, 2, 0, 2, 3};
		for (int k = 0; k < 6; k++) order[i * 6 + k] = i * 4 + two[k];
	}
	GSPGPU_FlushDataCache(order, MOST_QUADS * 6 * sizeof(u16));
	for (int i = 0; i < 2; i++) {
		corners[i] = linearAlloc(MOST_CORNERS * sizeof(HwVertex)), low_corners[i] = linearAlloc(1024 * sizeof(HwVertex));
		if (!corners[i] || !low_corners[i]) stop("There is no room for the game in memory.");
	}

	C3D_TexInit(&white, 8, 8, GPU_RGBA8);
	memset(white.data, 255, white.size);
	C3D_TexFlush(&white);
	C3D_TexInit(&paper, 512, 256, GPU_RGBA8);
	memset(paper.data, 0, paper.size);
	C3D_TexFlush(&paper);
	C3D_TexSetFilter(&paper, GPU_NEAREST, GPU_NEAREST);

	static const C3D_Material stuff = {{0, 0, 0}, {1, 1, 1}, {1, 1, 1}, {0, 0, 0}, {0, 0, 0}};
	C3D_LightEnvInit(&lamps);
	C3D_LightEnvMaterial(&lamps, &stuff);
	LightLut_Phong(&gleam, 48);
	C3D_LightEnvLut(&lamps, GPU_LUT_D0, GPU_LUTINPUT_NH, false, &gleam);
	C3D_LightEnvClampHighlights(&lamps, true);
	LightLut_FromFunc(&cone, inside, 0, true);
	for (int i = 0; i < HW_LIGHTS; i++) C3D_LightInit(&lights[i], &lamps);
}

void video_stop(void) {
	C3D_Fini();
	gfxExit();
}

// ------------------------------------------------------------- what is drawn
void hw_texture(int tex, const char *name, int w, int h, bool repeats) {
	sizes[tex].w = w, sizes[tex].h = h;
	sheet(&textures[tex], name, repeats);
}

void hw_picture(const char *name) {
	picture_next = !picture_shown;			// the other may still be on its way to the screen
	if (picture[picture_next].data) C3D_TexDelete(&picture[picture_next]);
	sheet(&picture[picture_next], name, false);
	C3D_TexSetFilter(&picture[picture_next], GPU_NEAREST, GPU_NEAREST);
}

HwCorner *hw_models(int count) {
	model_corners = count;
	models = linearSpaceFree() > count * sizeof(HwCorner) + (6 << 20) ? linearAlloc(count * sizeof(HwCorner)) : NULL;
	return models;
}
void hw_models_ready(int first, int count) { GSPGPU_FlushDataCache(models + first, count * sizeof(HwCorner)); }
float hw_drawing(void) { return C3D_GetDrawingTime(); }
float hw_building(void) { return C3D_GetProcessingTime(); }
void hw_ease(int level) { ease = level; }
uint32_t hw_beats(void) { return C3D_FrameCounter(0); }

HwVertex *hw_corners(int *most) {
	filling = !filling;
	*most = MOST_CORNERS;
	return corners[filling];
}

// How the colour of a pixel is made up, in up to three steps.
enum { PLAIN = 1, SHINY, LAMPLIT };		// just as it is; with lamps in it; and lit by torches as well
static int making;
static float shining;

static void make(int how, float shine) {
	if (how == making && shine == shining) return;
	making = how, shining = shine;
	C3D_LightEnvBind(how == PLAIN ? NULL : &lamps);
	C3D_TexEnv *e = C3D_GetTexEnv(0);
	C3D_TexEnvInit(e);
	if (how == LAMPLIT) {
		C3D_TexEnvSrc(e, C3D_RGB, GPU_PRIMARY_COLOR, GPU_FRAGMENT_PRIMARY_COLOR, 0);
		C3D_TexEnvFunc(e, C3D_RGB, GPU_ADD);
		C3D_TexEnvSrc(e, C3D_Alpha, GPU_PRIMARY_COLOR, 0, 0);
	} else C3D_TexEnvSrc(e, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
	e = C3D_GetTexEnv(1);
	C3D_TexEnvInit(e);
	C3D_TexEnvSrc(e, C3D_Both, GPU_PREVIOUS, GPU_TEXTURE0, 0);
	C3D_TexEnvFunc(e, C3D_Both, GPU_MODULATE);
	e = C3D_GetTexEnv(2);
	C3D_TexEnvInit(e);
	if (how != PLAIN) {
		u32 k = shine * 255;
		C3D_TexEnvSrc(e, C3D_RGB, GPU_FRAGMENT_SECONDARY_COLOR, GPU_CONSTANT, GPU_PREVIOUS);
		C3D_TexEnvFunc(e, C3D_RGB, GPU_MULTIPLY_ADD);
		C3D_TexEnvColor(e, k | k << 8 | k << 16 | 255u << 24);
	}
}

static void put(int id, float x, float y, float z, float w) { C3D_FVUnifSet(GPU_VERTEX_SHADER, id, x, y, z, w); }

static void as_it_is(void) {			// corners that are in view already
	put(at_model, 1, 0, 0, 0), put(at_model + 1, 0, 1, 0, 0), put(at_model + 2, 0, 0, 1, 0);
	put(at_pos, 1, 1, 1, 1), put(at_uv, 1, -1, 0, 1), put(at_light, 1, 1, 1, 1);
}

static void squares(const void *from, int size, int first, int count) {
	for (; count > 0; first += MOST_QUADS * 4, count -= MOST_QUADS * 4) {
		C3D_BufInfo *info = C3D_GetBufInfo();
		BufInfo_Init(info);
		BufInfo_Add(info, (const u8 *)from + first * size, size, 4, 0x3210);
		int n = count > MOST_QUADS * 4 ? MOST_QUADS * 4 : count;
		C3D_DrawElements(GPU_TRIANGLES, n / 4 * 6, C3D_UNSIGNED_SHORT, order);
	}
}

static void place_lights(const HwScene *s) {
	for (int i = 0; i < HW_LIGHTS; i++) {
		const HwLight *l = &s->lights[i];
		C3D_LightEnable(&lights[i], l->reach > 0);
		if (l->reach <= 0) continue;
		if (faded[i] != l->reach) {
			faded[i] = l->reach;
			LightLutDA_Create(&fades[i], fade, 0, l->reach, l->reach, 0);
			C3D_LightDistAttn(&lights[i], &fades[i]);
			C3D_LightDistAttnEnable(&lights[i], true);
		}
		C3D_FVec at = FVec4_New(l->x, l->y, l->z, 1);
		C3D_LightPosition(&lights[i], &at);
		C3D_LightAmbient(&lights[i], 0, 0, 0);
		if (i < HW_LAMPS) C3D_LightDiffuse(&lights[i], 0, 0, 0);
		else C3D_LightDiffuse(&lights[i], l->r, l->g, l->b);
		C3D_LightSpecular0(&lights[i], l->r, l->g, l->b);
		C3D_LightSpecular1(&lights[i], 0, 0, 0);
		if (l->beam) C3D_LightSpotLut(&lights[i], &cone), C3D_LightSpotDir(&lights[i], 0, 0, -1);
		C3D_LightSpotEnable(&lights[i], l->beam);
	}
}

static void veil(float dark, float x0, float x1) {	// over all of a screen
	static HwVertex *four;
	if (dark <= 0) return;
	if (!four) four = linearAlloc(17 * 4 * sizeof(HwVertex) * 2);
	int step = dark * 16 + 0.5f;
	HwVertex *to = four + (step + (x0 < 0 ? 17 : 0)) * 4;
	for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = i > 1 ? x1 : x0, .y = i == 1 || i == 2 ? 192 : 0, .a = step * 255 / 16};
	GSPGPU_FlushDataCache(to, 4 * sizeof(HwVertex));
	C3D_TexBind(0, &white);
	make(PLAIN, 0);
	squares(to, sizeof(HwVertex), 0, 4);
}

static void over_all(void) {
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
}

// Which way a batch is made. Turning the lamps on again sends all their tables once more, so solid
// things that shine go first and the dull ones after them: it is off and on once in a picture.
static int way(const HwBatch *b, bool lit, float dull) {
	return b->shine < 0 || b->blend ? PLAIN : b->model >= 0 && lit ? LAMPLIT : b->shine >= dull ? SHINY : PLAIN;
}

static int shown_batches;
extern int port_drawn;
extern float port_near;
extern float port_worst;
void port_speed(char *to, int size);
static void draw_top(const HwScene *s, C3D_RenderTarget *to, float apart) {
	C3D_Mtx lens, flat;
	shown_batches = s->count;
	const float aspect = hw_wide / 192.0f, angle = 2 * atanf(1 / s->tall);
#if ICY >= 7
	C3D_RenderTargetClear(to, C3D_CLEAR_ALL, 0xFF00FFFF, 0);
#else
	C3D_RenderTargetClear(to, C3D_CLEAR_ALL, 0x000000FF, 0);
#endif
	C3D_FrameDrawOn(to);
	if (apart) Mtx_PerspStereoTilt(&lens, angle, aspect, NEAR, FAR, apart, SCREEN, false);
	else Mtx_PerspTilt(&lens, angle, aspect, NEAR, FAR, false);
	Mtx_OrthoTilt(&flat, 128 - hw_wide / 2, 128 + hw_wide / 2, 192, 0, -1, 1, false);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, at_projection, &lens);
	making = 0;
	bool lit = false;			// by a torch or the like
	for (int i = HW_LAMPS; i < HW_LIGHTS; i++) lit |= s->lights[i].reach > 0;
	const float dull = ease > 2 ? 2 : ease > 1 ? 0.35f : 0.05f;	// what shines less than that is not worth the time
	int is_flat = 0, is_blend = -1, model = -2, tex = -2, cull = -1;
	int solid = 0;
	while (solid < s->count && !s->batches[solid].blend && !s->batches[solid].flat) solid++;
	for (int k = 0; k < solid + s->count; k++) {		// the solid ones are gone through twice
		const HwBatch *b = &s->batches[k < solid ? k : k - solid];
		const int how = way(b, lit, dull);
		if (k < solid * 2 && (how == PLAIN) != (k >= solid)) continue;
		if (b->flat && !is_flat) {
			is_flat = 1, is_blend = -1;
			C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, at_projection, &flat);
			over_all();
		}
		if (!b->flat && is_blend != b->blend) {
			is_blend = b->blend;
			C3D_DepthTest(true, GPU_GREATER, is_blend ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
			C3D_AlphaTest(true, GPU_GREATER, is_blend ? 0 : 127);
			if (is_blend) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
			else C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
		}
		if (!b->flat && cull != b->cull) cull = b->cull, C3D_CullFace(cull == CULL_NONE ? GPU_CULL_NONE : cull == CULL_BACK ? GPU_CULL_BACK_CCW : GPU_CULL_FRONT_CCW);
		bool new_model = model != b->model, new_tex = tex != b->tex;
		if (new_tex) tex = b->tex, C3D_TexBind(0, tex < 0 ? &white : &textures[tex]);
		if (new_model) {
			model = b->model;
			if (model < 0) as_it_is(), C3D_SetAttrInfo(&floats);
			else {
				const HwModel *m = &s->models[model];
				for (int r = 0; r < 3; r++) put(at_model + r, m->m[r * 4], m->m[r * 4 + 1], m->m[r * 4 + 2], m->m[r * 4 + 3]);
				put(at_pos, 1 / 4096.0f, 1 / 4096.0f, 1 / 4096.0f, 1), put(at_light, m->light[0], m->light[1], m->light[2], 1);
				C3D_SetAttrInfo(&shorts);
			}
		}
		if (model >= 0 && (new_model || new_tex) && tex >= 0) put(at_uv, 1.0f / (16 * sizes[tex].w), -1.0f / (16 * sizes[tex].h), 0, 1);
		make(how, b->shine < dull ? 0 : b->shine);
		if (model < 0) squares(s->own, sizeof(HwVertex), b->first, b->count);
		else squares(models, sizeof(HwCorner), b->first, b->count);
	}
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, at_projection, &flat);
	as_it_is();
	C3D_SetAttrInfo(&floats);
	over_all();
	veil(s->dark, 128 - hw_wide / 2, 128 + hw_wide / 2);
}

static inline u32 spread(u32 v) { return (v & 1) | (v & 2) << 1 | (v & 4) << 2; }

static void draw_bottom(const HwLow *low) {
	C3D_Mtx flat;
	if (low->from < low->to) {			// the chip keeps its sheets in little squares of eight by eight
		static u8 inside_x[8], inside_y[8];
		if (!inside_x[1]) for (int i = 0; i < 8; i++) inside_x[i] = spread(i), inside_y[i] = spread(i) << 1;
		for (int y = low->from; y < low->to; y++) {
			const u32 *from = low->paper + y * hw_low_w;
			u32 *row = (u32 *)paper.data + (y >> 3) * 512 * 8;
			for (int x = 0; x < hw_low_w; x++) row[(x >> 3) * 64 + inside_x[x & 7] + inside_y[y & 7]] = from[x];
		}
		GSPGPU_FlushDataCache((u32 *)paper.data + (low->from >> 3) * 512 * 8, (((low->to + 7) >> 3) - (low->from >> 3)) * 512 * 32);
	}
	HwVertex *to = low_corners[low_filling = !low_filling];
	const u8 r = low->light[0] * 255, g = low->light[1] * 255, b = low->light[2] * 255;
	for (int i = 0; i < 8; i++) {
		int right = (i & 3) > 1, under = (i & 3) == 1 || (i & 3) == 2;
		to[i] = (HwVertex){right * 256, under * 192, 0, right * 320 / 512.0f, under * 240 / 256.0f, i < 4 ? r : 255, i < 4 ? g : 255, i < 4 ? b : 255, 255};
	}
	memcpy(to + 8, low->icons, low->corners * sizeof(HwVertex));
	GSPGPU_FlushDataCache(to, (low->corners + 8) * sizeof(HwVertex));

	C3D_RenderTargetClear(bottom, C3D_CLEAR_COLOR, 0x000000FF, 0);
	C3D_FrameDrawOn(bottom);
	Mtx_OrthoTilt(&flat, 0, 256, 192, 0, -1, 1, false);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, at_projection, &flat);
	making = 0;
	as_it_is();
	C3D_SetAttrInfo(&floats);
	over_all();
	make(PLAIN, 0);
	if (picture[picture_shown].data) C3D_TexBind(0, &picture[picture_shown]), squares(to, sizeof(HwVertex), 0, 4);
	C3D_TexBind(0, &paper);
	squares(to, sizeof(HwVertex), 4, 4);
	C3D_TexBind(0, &textures[hw_icons]);
	if (low->corners) squares(to, sizeof(HwVertex), 8, low->corners);
	veil(low->dark, 0, 256);
}

#ifdef AUTOPLAY
#ifndef SHOT_EVERY
#define SHOT_EVERY 120
#endif
// A test build keeps pictures of itself on the card, and says how long things take.
static void video_note(void) {
	static u32 count;
	static float cpu, gpu, worst;
	float now = C3D_GetProcessingTime(), chip = C3D_GetDrawingTime();
	cpu += now, gpu += chip;
	if (now > worst) worst = now;
	static u8 *copy;
	static int size;
	FILE *f;
	if (++count % SHOT_EVERY == SHOT_EVERY - 1) {		// copied by the graphics hardware in one go: the emulator muddles them otherwise
		if (!copy) copy = linearAlloc(806400);
		size = 0;
		for (int side = 0; copy && side < (deep ? 3 : 2); side++) {
			int n = (side == 1 ? 320 : 400) * 720;
			GX_RequestDma((u32 *)gfxGetFramebuffer(side == 1 ? GFX_BOTTOM : GFX_TOP, side == 2 ? GFX_RIGHT : GFX_LEFT, NULL, NULL), (u32 *)(copy + size), n);
			size += n;
		}
	}
	if (count % SHOT_EVERY) return;
	char path[64];
	snprintf(path, sizeof(path), "sdmc:/shots/%04lu.raw", count / SHOT_EVERY);
	f = fopen(path, "wb");
	if (f) fwrite(copy, 1, size, f), fclose(f);
	f = fopen("sdmc:/shots/times.txt", "a");
	char speed[64];
	port_speed(speed, sizeof(speed));
	if (f) fprintf(f, "[%s] worst %.1f ", speed, port_worst), port_worst = 0, fprintf(f, "%lu: processor %.1f ms (worst %.1f), graphics %.1f ms, commands %.0f%%, fast %d, free %lu KB, memory used %lu of %lu KB, corners %d in %d, near %.2f\n", count, cpu / SHOT_EVERY, worst, gpu / SHOT_EVERY, C3D_GetCmdBufUsage() * 100, hw_fast, linearSpaceFree() / 1024, (u32)(osGetMemRegionUsed(MEMREGION_APPLICATION) - linearSpaceFree() - envGetHeapSize() + mallinfo().uordblks) / 1024, (u32)osGetMemRegionSize(MEMREGION_APPLICATION) / 1024, port_drawn, shown_batches, port_near), fclose(f);
	cpu = gpu = worst = 0;
}
#else
#define video_note() ((void)0)
#endif

void hw_show(const HwScene *top, const HwLow *low) {
#ifdef SLIDER
	float slider = SLIDER;
#else
	float slider = osGet3DSliderState();
#endif
	bool two = slider > 0.02f;
	GSPGPU_FlushDataCache(top->own, top->corners * sizeof(HwVertex));
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	video_note();
	if (two != deep || ease != eased) outputs(two);
	picture_shown = picture_next;
	place_lights(top);
	if (top->count) {
		if (two) for (int i = 0; i < 2; i++) draw_top(top, eyes[coarse(true)][i], (i ? 1 : -1) * slider * EYES / 2);
		else draw_top(top, once[coarse(false)], 0);
	}
	draw_bottom(low);
	C3D_FrameEnd(0);
}

