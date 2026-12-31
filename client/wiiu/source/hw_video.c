// The Wii U's pictures. The facility fills the television, and the GamePad shows what is on the DS's
// bottom screen. Those who play with something else can have that over the television's picture, and
// the GamePad can show the television's picture as well. Lamps shine on wet floors and metal, and
// torches light things, pixel by pixel: see scene.latte.
#include "hw_wiiu.h"
#include <coreinit/memfrmheap.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memheap.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/display.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/swap.h>
#include <gx2/texture.h>
#include <malloc.h>
#include <math.h>
#include <proc_ui/procui.h>
#include <stdlib.h>
#include <string.h>
#include "shaders.h"

#define MOST_CORNERS 160000
#define LOOSE 4096				// corners for what is put over a picture
#define TEXTURES 40
#define NEAR 0.03f
#define FAR 20.0f
#define COMMANDS 0x400000
#define PAD_W 854
#define PAD_H 480

int hw_wide = 340, hw_low_w = 1024, hw_low_h = 768;	// finer than the GamePad, for its letters to be smooth, and right for a television. (Not 1280 wide: Cemu takes it that nobody rewrites a picture of that width.)
bool hw_one_screen = false;			// that depends on what they play with
Pointer pointer;
bool panel_open, on_gamepad = true, all_on_gamepad;
int panel_part = LOW_NOT;

typedef struct { GX2ColorBuffer colour; GX2Texture as_texture; } Sheet;	// something to draw on
static Sheet tv, pad;
typedef struct { Sheet sheet; GX2DepthBuffer depth; int w, h; } Scene;	// the facility, before it goes to the television
static Scene scene, vast;
static GX2TVRenderMode tv_mode = GX2_TV_RENDER_MODE_WIDE_720P;
static void *tv_scan, *pad_scan;
static uint32_t tv_scan_size, pad_scan_size;
static bool held, running;			// whether the screens are ours at the moment; whether the graphics hardware is
static GX2ContextState *state;
static GX2FetchShader fetch[2];			// for a frame's own corners, and for what was built beforehand
static HwVertex *corners[2], *loose;
static int filling, loose_used;
static HwCorner *models;
static GX2Texture textures[TEXTURES], white, picture[2], paper;
static struct { uint16_t w, h; bool repeats; } sizes[TEXTURES];
static GX2Sampler tiles, sheets, plainly;
static int picture_shown, picture_next, ease;
static struct { float x, y, w, h; } panel = {8, 6, 240, 180};	// in 192nds of the height, 128 in the middle
static OSTime began;
static volatile OSTime ended;
static volatile uint32_t beats;
static float built;

static void beat(GX2EventType type, void *nothing) { beats++; }
static void done(GX2EventType type, void *nothing) { ended = OSGetSystemTime(); }

// ------------------------------------------------------------------ surfaces
static void describe(GX2Surface *s, int w, int h, int levels, GX2SurfaceFormat format, GX2SurfaceUse use, GX2TileMode tile) {
	memset(s, 0, sizeof(*s));
	s->dim = GX2_SURFACE_DIM_TEXTURE_2D, s->width = w, s->height = h, s->depth = 1, s->mipLevels = levels;
	s->format = format, s->use = use, s->tileMode = tile;
	GX2CalcSurfaceSizeAndAlignment(s);
}

static void texture_of(GX2Texture *t) {
	t->viewFirstMip = 0, t->viewNumMips = t->surface.mipLevels, t->viewFirstSlice = 0, t->viewNumSlices = 1;
	t->compMap = 0x00010203;
	GX2InitTextureRegs(t);
}

static void sheet_of(Sheet *s, int w, int h, bool television) {
	memset(s, 0, sizeof(*s));
	describe(&s->colour.surface, w, h, 1, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, television ? GX2_SURFACE_USE_TEXTURE_COLOR_BUFFER_TV : GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER, GX2_TILE_MODE_DEFAULT);
	s->colour.viewNumSlices = 1;
}

static void place(Sheet *s, void *at) {
	s->colour.surface.image = at;
	GX2InitColorBufferRegs(&s->colour);
	s->as_texture.surface = s->colour.surface;
	texture_of(&s->as_texture);
	GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE, at, s->colour.surface.imageSize);
}

// A television gets 1080 rows at most. The facility is drawn larger than that and then made smaller,
// which leaves every edge smooth and every tile sharp: 2560 by 1440 is what fits into the fast memory.
// When even that is done in no time it is drawn at 3840 by 2160, in the other memory.
#define VAST_W 3840
#define VAST_H 2160
static bool no_time;
static void describe_scene(Scene *s, int w, int h) {
	s->w = w, s->h = h;
	sheet_of(&s->sheet, w, h, false);
	memset(&s->depth, 0, sizeof(s->depth));
	describe(&s->depth.surface, w, h, 1, GX2_SURFACE_FORMAT_FLOAT_R32, GX2_SURFACE_USE_DEPTH_BUFFER | GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_DEFAULT);
	s->depth.viewNumSlices = 1, s->depth.depthClear = 1;
}
static void place_scene(Scene *s, void *colours, void *depths) {
	place(&s->sheet, colours);
	s->depth.surface.image = depths;
	GX2InitDepthBufferRegs(&s->depth);
	GX2Invalidate(GX2_INVALIDATE_MODE_DEPTH_BUFFER | GX2_INVALIDATE_MODE_CPU, depths, s->depth.surface.imageSize);
}
static void size_scene(void) {
	static const int sizes[HW_EASIEST + 1][2] = {{2560, 1440}, {1920, 1080}, {1280, 720}, {960, 540}};
	const int w = sizes[ease][0], h = sizes[ease][1];
	if (w == scene.w) return;
	void *colours = scene.sheet.colour.surface.image, *depths = scene.depth.surface.image;
	describe_scene(&scene, w, h);
	if (colours) place_scene(&scene, colours, depths);
}
static Scene *which_scene(void) {
	static int calm, late;
	static bool large;
	const float took = hw_drawing();
	if (ease) return calm = 0, large = false, &scene;
	if (large && took > 12 && took < 100) {
		if (++late > 8) large = false, no_time = true;	// and it stays that way
	} else late = 0;
	calm = took < 4 ? calm + 1 : 0;
	if (!large && !no_time && calm > 90) {
		if (!vast.w) {
			describe_scene(&vast, VAST_W, VAST_H);
			void *a = memalign(vast.sheet.colour.surface.alignment, vast.sheet.colour.surface.imageSize), *b = memalign(vast.depth.surface.alignment, vast.depth.surface.imageSize);
			if (!a || !b) return free(a), free(b), no_time = true, &scene;
			GX2Invalidate(GX2_INVALIDATE_MODE_CPU, a, vast.sheet.colour.surface.imageSize);
			place_scene(&vast, a, b);
		}
		large = true;
		NOTE("drawing at %d by %d from now on", VAST_W, VAST_H)
	}
	return large ? &vast : &scene;
}

// The system takes this memory back while its own menu is up, so all of it is fetched again after that.
#define TAG 0x57454741
static uint32_t take_screens(void *nothing) {
	if (held) return 0;
	MEMHeapHandle fast = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1), front = MEMGetBaseHeapHandle(MEM_BASE_HEAP_FG);
	MEMRecordStateForFrmHeap(fast, TAG), MEMRecordStateForFrmHeap(front, TAG);
	tv_scan = MEMAllocFromFrmHeapEx(front, tv_scan_size, 0x1000), pad_scan = MEMAllocFromFrmHeapEx(front, pad_scan_size, 0x1000);
	GX2Surface largest, deepest;
	describe(&largest, 2560, 1440, 1, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER, GX2_TILE_MODE_DEFAULT);
	describe(&deepest, 2560, 1440, 1, GX2_SURFACE_FORMAT_FLOAT_R32, GX2_SURFACE_USE_DEPTH_BUFFER | GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_DEFAULT);
	static void *a, *d;			// these two are only written once a frame, so they needn't be in the fast memory
	if (!a) a = memalign(tv.colour.surface.alignment, tv.colour.surface.imageSize), d = memalign(pad.colour.surface.alignment, pad.colour.surface.imageSize);
	void *b = MEMAllocFromFrmHeapEx(fast, deepest.imageSize, deepest.alignment), *c = MEMAllocFromFrmHeapEx(fast, largest.imageSize, largest.alignment);
	NOTE("fast memory: %u and %u of %u", (unsigned)deepest.imageSize, (unsigned)largest.imageSize, (unsigned)MEMGetAllocatableSizeForFrmHeapEx(fast, 4))
	if (!tv_scan || !pad_scan || !a || !b || !c || !d) stop("There is no room for the picture.");
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU, tv_scan, tv_scan_size), GX2Invalidate(GX2_INVALIDATE_MODE_CPU, pad_scan, pad_scan_size);
	GX2SetTVBuffer(tv_scan, tv_scan_size, tv_mode, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE);
	GX2SetDRCBuffer(pad_scan, pad_scan_size, GX2GetSystemDRCMode(), GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE);
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU, a, tv.colour.surface.imageSize), GX2Invalidate(GX2_INVALIDATE_MODE_CPU, c, largest.imageSize), GX2Invalidate(GX2_INVALIDATE_MODE_CPU, d, pad.colour.surface.imageSize);
	place(&tv, a), place(&pad, d), place_scene(&scene, c, b);
	held = true;
	return 0;
}

static uint32_t leave_screens(void *nothing) {
	if (!held) return 0;
	GX2DrawDone();
	MEMFreeByStateToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1), TAG), MEMFreeByStateToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_FG), TAG);
	held = false;
	return 0;
}

// ------------------------------------------------------------------- textures
// The smaller copies are made here, and then the graphics hardware puts it all in the order it likes best.
static void halve(uint8_t *to, int to_pitch, const uint8_t *from, int from_pitch, int w, int h) {
	const int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1, right = w > 1 ? 4 : 0, down = h > 1 ? from_pitch * 4 : 0;
	for (int y = 0; y < nh; y++) {
		const uint8_t *in = from + y * 2 * from_pitch * 4;
		uint8_t *out = to + y * to_pitch * 4;
		for (int x = 0; x < nw; x++, in += 8, out += 4) {
			const uint8_t *four[4] = {in, in + right, in + down, in + right + down};
			int a = 0, c[3] = {0};
			for (int i = 0; i < 4; i++) {		// what cannot be seen has no say in the colour
				const int k = four[i][3] + 1;
				a += k, c[0] += four[i][0] * k, c[1] += four[i][1] * k, c[2] += four[i][2] * k;
			}
			out[0] = c[0] / a, out[1] = c[1] / a, out[2] = c[2] / a, out[3] = (a - 4 + 2) / 4;
		}
	}
}

static void in_order(GX2Texture *t, GX2Surface *rows, int count) {	// from rows of dots to what the hardware likes
	for (int i = 0; i < count; i++) {
		GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, rows[i].image, rows[i].imageSize);
		GX2CopySurface(&rows[i], 0, 0, &t->surface, i, 0);
	}
	GX2DrawDone();
	GX2SetContextState(state);
	GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, t->surface.image, t->surface.imageSize);
	if (t->surface.mipmapSize) GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, t->surface.mipmaps, t->surface.mipmapSize);
}

static void room_for(GX2Surface *s) {
	s->image = memalign(s->alignment, s->imageSize);
	if (s->mipmapSize) s->mipmaps = memalign(s->alignment, s->mipmapSize);
	if (!s->image || (s->mipmapSize && !s->mipmaps)) stop("There is no room for the game in memory.");
}

static void load(GX2Texture *t, const char *name) {
	char path[64];
	NOTE("picture %s", name)
	snprintf(path, sizeof(path), "%s%s.png", hw_files, name);
	int w = 0, h = 0, levels = 1;
	uint8_t *in = unpack_open(path, &w, &h);
	if (!in) stop("The game's pictures are damaged, or not where the game is.");
	while ((w < h ? w : h) >> levels > 8 && levels < 7) levels++;
	GX2Surface rows[12];
	describe(&t->surface, w, h, levels, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_DEFAULT);
	room_for(&t->surface);
	for (int i = 0; i < levels; i++) {
		describe(&rows[i], w, h, 1, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED);
		room_for(&rows[i]);
		if (!i) for (int y = 0; y < h; y++) {
			uint8_t *to = (uint8_t *)rows[0].image + y * rows[0].pitch * 4;
			if (!unpack_row(in + y * (w * 4 + 1), y ? to - rows[0].pitch * 4 : NULL, to, w * 4)) stop("The game's pictures are damaged.");
		} else halve(rows[i].image, rows[i].pitch, rows[i - 1].image, rows[i - 1].pitch, rows[i - 1].width, rows[i - 1].height);
		w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1;
	}
	free(in);
	in_order(t, rows, levels);
	for (int i = 0; i < levels; i++) free(rows[i].image);
	texture_of(t);
}

void hw_texture(int tex, const char *name, int w, int h, bool repeats) {
	sizes[tex].w = w, sizes[tex].h = h, sizes[tex].repeats = repeats;
	load(&textures[tex], name);
}

void hw_picture(const char *name) {
	GX2DrawDone();
	picture_next = !picture_shown;
	free(picture[picture_next].surface.image), free(picture[picture_next].surface.mipmaps);
	load(&picture[picture_next], name);
}

// --------------------------------------------------------------------- start
static void shader_ready(const void *program, uint32_t size) { GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, (void *)program, size); }

static void fetcher(GX2FetchShader *f, bool own) {
	static const GX2AttribFormat s16 = GX2_ATTRIB_TYPE_16_16_16_16 | GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_SCALED, s16_two = GX2_ATTRIB_TYPE_16_16 | GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_SCALED;
	const GX2AttribStream four[4] = {
		{0, 0, 0, own ? GX2_ATTRIB_FORMAT_FLOAT_32_32_32 : s16, GX2_ATTRIB_INDEX_PER_VERTEX, 0, 0x00010205, GX2_ENDIAN_SWAP_DEFAULT},
		{1, 0, own ? offsetof(HwVertex, u) : offsetof(HwCorner, u), own ? GX2_ATTRIB_FORMAT_FLOAT_32_32 : s16_two, GX2_ATTRIB_INDEX_PER_VERTEX, 0, 0x00010405, GX2_ENDIAN_SWAP_DEFAULT},
		{2, 0, own ? offsetof(HwVertex, r) : offsetof(HwCorner, r), GX2_ATTRIB_FORMAT_UNORM_8_8_8_8, GX2_ATTRIB_INDEX_PER_VERTEX, 0, 0x00010203, GX2_ENDIAN_SWAP_DEFAULT},
		{3, 0, own ? offsetof(HwVertex, n) : offsetof(HwCorner, n), GX2_ATTRIB_FORMAT_SNORM_8_8_8_8, GX2_ATTRIB_INDEX_PER_VERTEX, 0, 0x00010204, GX2_ENDIAN_SWAP_DEFAULT},
	};
	const uint32_t size = GX2CalcFetchShaderSizeEx(4, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
	void *program = memalign(GX2_SHADER_PROGRAM_ALIGNMENT, size);
	GX2InitFetchShaderEx(f, program, 4, four, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
	shader_ready(program, size);
}

void video_start(void) {
	void *commands = memalign(0x40, COMMANDS);
	uint32_t how[] = {GX2_INIT_CMD_BUF_BASE, (uint32_t)commands, GX2_INIT_CMD_BUF_POOL_SIZE, COMMANDS, GX2_INIT_ARGC, 0, GX2_INIT_ARGV, 0, GX2_INIT_END};
	GX2Init(how);
	running = true;
	int w = 1280, h = 720;
	switch (GX2GetSystemTVScanMode()) {
	case GX2_TV_SCAN_MODE_1080I: case GX2_TV_SCAN_MODE_1080P: tv_mode = GX2_TV_RENDER_MODE_WIDE_1080P, w = 1920, h = 1080; break;
	case GX2_TV_SCAN_MODE_576I: case GX2_TV_SCAN_MODE_480I: case GX2_TV_SCAN_MODE_480P: tv_mode = GX2_TV_RENDER_MODE_WIDE_480P, w = 854, h = 480; break;
	default: break;
	}
	if (GX2GetSystemTVAspectRatio() == GX2_ASPECT_RATIO_4_3) hw_wide = 256;
	uint32_t other;
	GX2CalcTVSize(tv_mode, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE, &tv_scan_size, &other);
	GX2CalcDRCSize(GX2GetSystemDRCMode(), GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE, &pad_scan_size, &other);
	sheet_of(&tv, w, h, true), sheet_of(&pad, PAD_W, PAD_H, true);
	ease = 1;
	size_scene();
	take_screens(NULL);
	ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, take_screens, NULL, 100);
	ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, leave_screens, NULL, 100);

	state = memalign(GX2_CONTEXT_STATE_ALIGNMENT, sizeof(*state));
	GX2SetupContextStateEx(state, TRUE);
	GX2SetContextState(state);
	GX2SetTVScale(w, h), GX2SetDRCScale(PAD_W, PAD_H);
	GX2SetSwapInterval(1);
	GX2SetEventCallback(GX2_EVENT_TYPE_VSYNC, beat, NULL);
	GX2SetEventCallback(GX2_EVENT_TYPE_END_OF_PIPE_INTERRUPT, done, NULL);

	shader_ready(scene_corner_program, sizeof(scene_corner_program)), shader_ready(as_is_program, sizeof(as_is_program)), shader_ready(cut_out_program, sizeof(cut_out_program));
	shader_ready(shiny_program, sizeof(shiny_program)), shader_ready(torch_lit_program, sizeof(torch_lit_program)), shader_ready(smoothed_program, sizeof(smoothed_program));
	fetcher(&fetch[0], true), fetcher(&fetch[1], false);

	for (int i = 0; i < 2; i++) if (!(corners[i] = memalign(0x40, MOST_CORNERS * sizeof(HwVertex)))) stop("There is no room for the game in memory.");
	loose = memalign(0x40, LOOSE * sizeof(HwVertex));
	describe(&white.surface, 8, 8, 1, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED);
	room_for(&white.surface);
	memset(white.surface.image, 255, white.surface.imageSize);
	texture_of(&white);
	describe(&paper.surface, hw_low_w, hw_low_h, 1, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED);
	room_for(&paper.surface);
	memset(paper.surface.image, 0, paper.surface.imageSize);
	texture_of(&paper);
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, white.surface.image, white.surface.imageSize), GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, paper.surface.image, paper.surface.imageSize);

	GX2InitSampler(&tiles, GX2_TEX_CLAMP_MODE_WRAP, GX2_TEX_XY_FILTER_MODE_LINEAR), GX2InitSampler(&sheets, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR), GX2InitSampler(&plainly, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
	GX2InitSamplerXYFilter(&tiles, GX2_TEX_XY_FILTER_MODE_LINEAR, GX2_TEX_XY_FILTER_MODE_LINEAR, GX2_TEX_ANISO_RATIO_16_TO_1), GX2InitSamplerXYFilter(&sheets, GX2_TEX_XY_FILTER_MODE_LINEAR, GX2_TEX_XY_FILTER_MODE_LINEAR, GX2_TEX_ANISO_RATIO_8_TO_1);
	GX2InitSamplerZMFilter(&tiles, GX2_TEX_Z_FILTER_MODE_NONE, GX2_TEX_MIP_FILTER_MODE_LINEAR), GX2InitSamplerZMFilter(&sheets, GX2_TEX_Z_FILTER_MODE_NONE, GX2_TEX_MIP_FILTER_MODE_LINEAR);
	GX2InitSamplerLOD(&tiles, 0, 13, 0), GX2InitSamplerLOD(&sheets, 0, 13, 0);
}

void video_stop(void) {
	if (!running) return;
	if (held) GX2DrawDone(), leave_screens(NULL);
	running = false;
	GX2Shutdown();
}

// ------------------------------------------------------------- what is drawn
static int models_count;
HwCorner *hw_models(int count) { return models_count = count, models = memalign(0x40, count * sizeof(HwCorner)); }
void hw_models_ready(int first, int count) { GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, models + first, count * sizeof(HwCorner)); }
float hw_drawing(void) { return ended > began ? OSTicksToMicroseconds(ended - began) / 1000.0f : 0; }
float hw_building(void) { return built; }
void hw_ease(int level) { ease = level; }
uint32_t hw_beats(void) { return beats; }

HwVertex *hw_corners(int *most) {
	filling = !filling;
	*most = MOST_CORNERS;
	return corners[filling];
}

static void corner(int at, float x, float y, float z, float w) { float v[4] = {x, y, z, w}; GX2SetVertexUniformReg(at * 4, 4, v); }
static void rows3(int at, const float *m) { GX2SetVertexUniformReg(at * 4, 12, m); }

static const void *drawn_from;
static bool drawn_own;
static void squares(bool own, const void *from, int first, int count) {
	if (drawn_from != from || drawn_own != own) {
		const uint32_t size = own ? sizeof(HwVertex) : sizeof(HwCorner);
		GX2SetFetchShader(&fetch[own ? 0 : 1]);
		GX2SetAttribBuffer(0, own ? (from == loose ? LOOSE : MOST_CORNERS) * size : models_count * size, size, from);
		drawn_from = from, drawn_own = own;
	}
	GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS, count, first, 1);
}

static const GX2Texture *bound;
static void with(const GX2Texture *t, const GX2Sampler *s) {
	if (bound == t) return;
	bound = t;
	GX2SetPixelTexture(t, 0);
	GX2SetPixelSampler(s, 0);
}

enum { PLAIN, HOLES, SHINY, LAMPLIT };		// just as it is; without what cannot be seen; with lamps in it; and lit by torches as well
static int making;				// -1 for none yet
static float shining;
static void make(int how, float shine) {
	static const GX2PixelShader *const all[] = {&as_is, &cut_out, &shiny, &torch_lit};
	if (making != how) GX2SetPixelShader(all[how]), shining = -1;
	making = how;
	if (how == PLAIN || shining == shine) return;
	const float v[4] = {shine, 0.4985f};
	GX2SetPixelUniformReg(0, 4, v);
	shining = shine;
}

static void aim(const Sheet *at, const GX2DepthBuffer *deep) {
	const int w = at->colour.surface.width, h = at->colour.surface.height;
	GX2SetColorBuffer(&at->colour, GX2_RENDER_TARGET_0);
	if (deep) GX2SetDepthBuffer(deep);
	GX2SetViewport(0, 0, w, h, 0, 1);
	GX2SetScissor(0, 0, w, h);
}

static void as_it_is(void) {			// corners that are in view already
	static const float still[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
	rows3(0, still);
	corner(3, 1, 1, 1, 1), corner(8, 1, 1, 0, 0), corner(9, 1, 1, 1, 1);
}

static void over_all(void) {
	GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
	GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
	GX2SetColorControl(GX2_LOGIC_OP_COPY, 0xFF, FALSE, TRUE);
}

static void flat_view(float left, float top, float w, float h) {	// what is in here fills the picture
	corner(4, 2 / w, 0, 0, -1 - left * 2 / w), corner(5, 0, -2 / h, 0, 1 + top * 2 / h), corner(6, 0, 0, 0, 0), corner(7, 0, 0, 0, 1);
}
static void tv_view(float scale) { flat_view(128 - hw_wide / 2 / scale, 96 - 96 / scale, hw_wide / scale, 192 / scale); }

static HwVertex *four(int count) {			// room for some corners that go over a picture; they are drawn by the next loosely()
	if (loose_used + count > LOOSE) loose_used = 0;
	return loose + loose_used;
}
static void loosely(int count) {
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, loose + loose_used, count * sizeof(HwVertex));
	squares(true, loose, loose_used, count);
	loose_used += count;
}

typedef struct { uint8_t r, g, b, a; } Colour;
static void piece(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Colour c) {
	HwVertex *to = four(4);
	for (int i = 0; i < 4; i++) {
		const bool right = i > 1, under = i == 1 || i == 2;
		to[i] = (HwVertex){.x = right ? x + w : x, .y = under ? y + h : y, .u = right ? u1 : u0, .v = under ? v1 : v0, .r = c.r, .g = c.g, .b = c.b, .a = c.a};
	}
	loosely(4);
}
static void rect(float x, float y, float w, float h, Colour c) { with(&white, &plainly), piece(x, y, w, h, 0, 0, 1, 1, c); }

static uint8_t clamped(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : v * 255; }

// Lamps are painted on already, so they only shine. Torches and alarms light things as well.
static bool place_lights(const HwScene *s) {
	float c[18][4] = {{0}};
	bool lit = false;
	for (int i = 0; i < HW_LIGHTS; i++) {
		const HwLight *l = &s->lights[i];
		const bool on = l->reach > 0, torch = i >= HW_LAMPS;
		const int k = torch ? i - HW_LAMPS : i, at = torch ? 10 : 1;
		if (k > 2) continue;
		c[at][k] = l->x, c[at + 1][k] = l->y, c[at + 2][k] = l->z, c[at + 3][k] = on ? 1 / (l->reach * l->reach) : 1;
		if (on) c[at + 4][k] = l->r, c[at + 5][k] = l->g, c[at + 6][k] = l->b;
		if (torch) c[17][k] = l->beam ? 0 : 1, lit |= on;
	}
	GX2SetPixelUniformReg(4, 17 * 4, c[1]);
	return lit;
}

static void draw_top(const HwScene *s, const Scene *on) {
	aim(&on->sheet, &on->depth);
	GX2SetVertexShader(&scene_corner);
	making = -1, bound = NULL, drawn_from = NULL;
	const bool lit = place_lights(s);
	const float dull = ease > 2 ? 0.35f : 0.02f;	// what shines less than that is not worth the time
	corner(4, s->tall * 192 / hw_wide, 0, 0, 0), corner(5, 0, s->tall, 0, 0), corner(6, 0, 0, (FAR + NEAR) / (NEAR - FAR), 2 * FAR * NEAR / (NEAR - FAR)), corner(7, 0, 0, -1, 0);
	int is_flat = 0, is_blend = -1, model = -2, tex = -2, cull = -1;
	for (int k = 0; k < s->count; k++) {
		const HwBatch *b = &s->batches[k];
		if (b->flat && !is_flat) {
			is_flat = 1;
			tv_view(0.95f);				// not every television shows all of it
			over_all();
		}
		if (!b->flat && is_blend != b->blend) {
			is_blend = b->blend;
			GX2SetDepthOnlyControl(TRUE, !is_blend, GX2_COMPARE_FUNC_LEQUAL);
			GX2SetColorControl(GX2_LOGIC_OP_COPY, is_blend ? 0xFF : 0, FALSE, TRUE);
		}
		if (!b->flat && cull != b->cull) cull = b->cull, GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, cull == CULL_FRONT, cull == CULL_BACK);
		const bool new_model = model != b->model, new_tex = tex != b->tex;
		if (new_tex) tex = b->tex, with(tex < 0 ? &white : &textures[tex], tex >= 0 && sizes[tex].repeats ? &tiles : &sheets);
		if (new_model) {
			model = b->model;
			if (model < 0) as_it_is();
			else {
				const HwModel *m = &s->models[model];
				rows3(0, m->m);
				corner(3, 1 / 4096.0f, 1 / 4096.0f, 1 / 4096.0f, 1), corner(9, m->light[0], m->light[1], m->light[2], 1);
			}
		}
		if (model >= 0 && (new_model || new_tex) && tex >= 0) corner(8, 1.0f / (16 * sizes[tex].w), 1.0f / (16 * sizes[tex].h), 0, 0);
		make(b->blend || b->flat ? PLAIN : b->shine < 0 ? HOLES : model >= 0 && lit ? LAMPLIT : b->shine >= dull ? SHINY : HOLES, b->shine < dull ? 0 : b->shine);
		if (model < 0) squares(true, s->own, b->first, b->count);
		else squares(false, models, b->first, b->count);
	}
	as_it_is();
	over_all();
	make(PLAIN, 0);
	tv_view(1);
	if (s->dark > 0) rect(128 - hw_wide / 2, 0, hw_wide, 192, (Colour){0, 0, 0, clamped(s->dark)});
}

// ------------------------------------------------------- the DS's bottom screen
bool panel_at(float x, float y, int *to_x, int *to_y) {
	const float u = (128 - hw_wide / 2 + x * hw_wide / 640 - panel.x) * 256 / panel.w, v = (y * 192 / 480 - panel.y) * 192 / panel.h;
	*to_x = u < 0 ? 0 : u > 255 ? 255 : u, *to_y = v < 0 ? 0 : v > 191 ? 191 : v;
	return u >= -4 && u < 260 && v >= -4 && v < 196;
}

static void copy_paper(const HwLow *low) {
	if (low->from >= low->to) return;
	uint8_t *at = paper.surface.image;
	const int row = paper.surface.pitch * 4;
	for (int y = low->from; y < low->to; y++) memcpy(at + y * row, low->paper + y * hw_low_w, hw_low_w * 4);
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, at + low->from * row, (low->to - low->from) * row);
}

static void low_things(const HwLow *low, bool with_picture, float x, float y, float w, float h) {	// where they go in the view as it is
	const Colour light = {clamped(low->light[0]), clamped(low->light[1]), clamped(low->light[2]), 255}, all = {255, 255, 255, 255};
	if (with_picture && picture[picture_shown].surface.image) with(&picture[picture_shown], &sheets), piece(x, y, w, h, 0, 0, 1, 1, light);
	with(&paper, &plainly), piece(x, y, w, h, 0, 0, 1, 1, all);
	const int icons = low->corners < 1400 ? low->corners : 1400;
	const float m[12] = {w / 256, 0, 0, x, 0, h / 192, 0, y, 0, 0, 1, 0};
	rows3(0, m);
	if (icons) {
		HwVertex *to = four(icons);
		memcpy(to, low->icons, icons * sizeof(HwVertex));
		with(&textures[hw_icons], &sheets);
		loosely(icons);
	}
	if (low->dark > 0) rect(0, 0, 256, 192, (Colour){0, 0, 0, clamped(low->dark)});
	as_it_is();
}

static void draw_panel(const HwLow *low) {
	const bool asked = low->part == LOW_ASIDE && panel_open, there = hw_one_screen && (asked || (low->part != LOW_ASIDE && low->part != LOW_NOT)), framed = low->part != LOW_OVER;	// or else they have it in their hands
	static float up;			// how far it has come, from below
	panel_part = low->part;
	if (low->part != LOW_ASIDE) panel_open = false;
	up = !there ? 0 : low->part == LOW_ASIDE || low->part == LOW_WANTED ? up + (1 - up) * 0.3f : 1;
	panel.y = there ? 6 + (1 - up) * 190 : 400;
	if (!there || panel.y > 188) return;
	if (framed) {
		rect(128 - hw_wide / 2, 0, hw_wide, 192, (Colour){0, 0, 0, 110 * up});
		rect(panel.x - 1.5f, panel.y - 1.5f, panel.w + 3, panel.h + 3, (Colour){36, 22, 60, 255});
	}
	const int w = tv.colour.surface.width, h = tv.colour.surface.height;
	const float across = (float)w / hw_wide, down = h / 192.0f;		// icons that turn may not stick out
	GX2SetScissor((panel.x - 128 + hw_wide / 2) * across, panel.y * down, panel.w * across, (panel.y + panel.h > 192 ? 192 - panel.y : panel.h) * down);
	low_things(low, framed, panel.x, panel.y, panel.w, panel.h);
	GX2SetScissor(0, 0, w, h);
}

static void draw_pointer(void) {
	if (!pointer.on || panel_part == LOW_NOT) return;
	const float x = 128 - hw_wide / 2 + pointer.x * hw_wide / 640, y = pointer.y * 0.4f;
	const bool on = panel_part != LOW_ASIDE || panel_open;		// an arrow for the panel, and a small cross over the facility
	const Colour dark = {0, 0, 0, 160}, light = {255, 255, 255, 255};
	if (!on) {
		rect(x - 3.4f, y - 0.9f, 6.8f, 1.8f, dark), rect(x - 0.9f, y - 3.4f, 1.8f, 6.8f, dark);
		rect(x - 2.9f, y - 0.4f, 5.8f, 0.8f, light), rect(x - 0.4f, y - 2.9f, 0.8f, 5.8f, light);
		return;
	}
	with(&white, &plainly);
	for (int layer = 0; layer < 2; layer++) {			// a square with two corners in one place
		const float grow = layer ? 0 : 1.1f, at[4][2] = {{x - grow * 0.8f, y - grow * 1.9f}, {x - grow * 0.8f, y + 11 + grow * 2}, {x + 3.2f, y + 8.2f + grow * 1.2f}, {x + 8 + grow * 2, y + 7.6f + grow}};
		HwVertex *to = four(4);
		for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = at[i][0], .y = at[i][1], .r = layer ? 255 : 20, .g = layer ? 188 : 12, .b = layer ? 56 : 30, .a = 255};
		loosely(4);
	}
}

static void begin_flat(const Sheet *at) {
	aim(at, NULL);
	GX2SetVertexShader(&scene_corner);
	making = -1, bound = NULL, drawn_from = NULL;
	as_it_is();
	over_all();
	make(PLAIN, 0);
}

static void draw_pad(const HwLow *low) {
	begin_flat(&pad);
	flat_view(0, 0, PAD_W, PAD_H);
	if (all_on_gamepad) {
		GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE, tv.colour.surface.image, tv.colour.surface.imageSize);
		with(&tv.as_texture, &plainly), piece(0, 0, PAD_W, PAD_H, 0, 0, 1, 1, (Colour){255, 255, 255, 255});
		return;
	}
	const float side = (PAD_W - 640) / 2;		// beside it the same picture goes on, larger and darker
	if (picture[picture_shown].surface.image) with(&picture[picture_shown], &sheets), piece(0, 0, PAD_W, PAD_H, 0, 0.125f, 1, 0.875f, (Colour){44, 40, 56, 255});
	else rect(0, 0, PAD_W, PAD_H, (Colour){14, 10, 22, 255});
	rect(side - 3, 0, 646, PAD_H, (Colour){36, 22, 60, 255});
	GX2SetScissor(side, 0, 640, PAD_H);
	low_things(low, true, side, 0, 640, PAD_H);
}

#ifdef AUTOPLAY
#ifndef SHOT_EVERY
#define SHOT_EVERY 120
#endif
extern int port_drawn, port_ease;
extern float port_worst;
void port_speed(char *to, int size);
static void video_note(int batches) {		// a test build says how long things take
	static uint32_t count;
	if (++count % SHOT_EVERY && count > 3) return;
	char speed[64];
	port_speed(speed, sizeof(speed));
	NOTE("frame %u [%s] ease %d, worst %.1f, %d batches, %d corners, memory %u KB, free of the console %u KB", (unsigned)count, speed, port_ease, port_worst, batches, port_drawn, (unsigned)mallinfo().uordblks / 1024, (unsigned)MEMGetTotalFreeSizeForExpHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM2)) / 1024)
	port_worst = 0;
}
#else
#define video_note(batches) ((void)0)
#endif

void hw_show(const HwScene *top, const HwLow *low) {
	static bool any;
	for (int i = 0; any && i < 20; i++) {		// until the last picture is up
		uint32_t asked, shown;
		OSTime a, b;
		GX2GetSwapStatus(&asked, &shown, &a, &b);
		if (shown >= asked) break;
		GX2WaitForVsync();
	}
	video_note(top->count);
	began = OSGetSystemTime();
	loose_used = 0;
	picture_shown = picture_next;
	size_scene();
	Scene *on = which_scene();
	copy_paper(low);
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, (void *)top->own, top->corners * sizeof(HwVertex));

	// Where a wall with real grooves meets a plain one there is a gap as thin as a hair: what shows
	// through is the colour of what is between tiles, and not black.
	float behind[3] = {0};
	if (top->count && top->batches[0].model >= 0) for (int i = 0; i < 3; i++) behind[i] = 0.16f * fminf(1, top->models[top->batches[0].model].light[i]);
	GX2ClearColor(&on->sheet.colour, behind[0], behind[1] * 0.93f, behind[2] * 0.85f, 1);
	GX2ClearDepthStencilEx(&on->depth, 1, 0, GX2_CLEAR_FLAGS_BOTH);
	GX2SetContextState(state);
	GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
	GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
	draw_top(top, on);
	begin_flat(&tv);
	tv_view(1);
	GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE, on->sheet.colour.surface.image, on->sheet.colour.surface.imageSize);
	GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
	const float dots[2][4] = {{1.0f / on->w, 1.0f / on->h}, {0.299f, 0.587f, 0.114f}};
	if (on == &vast) making = -1, make(PLAIN, 0);		// four of its dots to each of the television's are smooth already
	else GX2SetPixelShader(&smoothed), GX2SetPixelUniformReg(0, 8, dots);
	with(&on->sheet.as_texture, &plainly), piece(128 - hw_wide / 2, 0, hw_wide, 192, 0, 0, 1, 1, (Colour){255, 255, 255, 255});
	GX2SetColorControl(GX2_LOGIC_OP_COPY, 0xFF, FALSE, TRUE);
	making = -1, make(PLAIN, 0);
	draw_panel(low);
	draw_pointer();
	draw_pad(low);
	GX2CopyColorBufferToScanBuffer(&tv.colour, GX2_SCAN_TARGET_TV);
	GX2CopyColorBufferToScanBuffer(&pad.colour, GX2_SCAN_TARGET_DRC);
	GX2SwapScanBuffers();
	GX2Flush();
	if (!any) GX2SetTVEnable(TRUE), GX2SetDRCEnable(TRUE);
	any = true;
	built = OSTicksToMicroseconds(OSGetSystemTime() - began) / 1000.0f;
}
