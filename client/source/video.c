#include <stdlib.h>
#include "video.h"

static int names[TEX_COUNT], bound, group, alpha;
static u16 tint;

static u8 overlay[256 * 192] ALIGN(32);
static int dirty_from = 192, dirty_to;
static u16 *overlay_vram, *picture_vram;
static const u16 *picture_pal;
static u16 lit_pal[UI_FIRST] ALIGN(32);
static bool pal_dirty, hidden;
static int picture_bg, text_bg;
static int light = -1;

static const struct { const u8 *pixels; const u16 *pal; } pictures[PIC_COUNT] = {
#define X(NAME, name) [PIC_##NAME] = {pic_##name, pic_##name##_pal},
	PICTURES(X)
#undef X
};

// Undoes tools/squeeze.py. Writes two bytes at a time, as video memory needs.
static void unpack(const u8 *from, u16 *to) {
	const u8 *done = (const u8 *)to;
	int size = (from[1] | from[2] << 8 | from[3] << 16), at = 0;
	u32 half = 0;
	from += 4;
	while (at < size) {
		int flags = *from++;
		for (int bit = 0; bit < 8 && at < size; bit++, flags <<= 1) {
			int count = 1, back = 0;
			if (flags & 0x80) count = (from[0] >> 4) + 3, back = ((from[0] & 15) << 8 | from[1]) + 1, from += 2;
			while (count-- && at < size) {
				u32 value = back ? done[at - back] : *from++;
				if (at & 1) to[at >> 1] = half | value << 8;
				else half = value;
				at++;
			}
		}
	}
}

// ------------------------------------------------------------------ set-up
static int size_code(int pixels) { return __builtin_ctz(pixels) - 3; }

void video_init(void) {
	static const struct { u8 format; u16 w, h; int flags; const u8 *data; const u16 *pal; int colours; bool packed; } textures[TEX_COUNT] = {
#define X(NAME, format, w, h, flags, name, colours) {format, w, h, flags, name##_tex, name##_pal, colours, (w) * (h) >= 16384 && format == GL_RGB256},
		TEXTURES(X)
#undef X
	};

	lcdMainOnTop();
	videoSetMode(MODE_0_3D);
	videoSetModeSub(MODE_5_2D);
	vramSetBankA(VRAM_A_TEXTURE);
	vramSetBankB(VRAM_B_TEXTURE);
	vramSetBankC(VRAM_C_SUB_BG);
	vramSetBankD(VRAM_D_TEXTURE);
	vramSetBankI(VRAM_I_SUB_SPRITE);		// just big enough for the icons
	vramSetBankF(VRAM_F_TEX_PALETTE);

	glInit();
	glEnable(GL_TEXTURE_2D | GL_BLEND);
#if ICY >= 7
	glClearColor(31, 0, 31, 31);
#else
	glClearColor(0, 0, 0, 31);
#endif
	glClearPolyID(63);
	glClearDepth(GL_MAX_DEPTH);
	glViewport(0, 0, 255, 191);

	// Big ones first, so that they all find room.
	glGenTextures(TEX_COUNT, names);
	u16 *room = malloc(256 * 256);
	for (int big = 256 * 256; big; big /= 2)
		for (int i = 0; i < TEX_COUNT; i++) {
			if (textures[i].w * textures[i].h != big) continue;
			glBindTexture(0, names[i]);
			if (textures[i].packed) unpack(textures[i].data, room), DC_FlushRange(room, big);
			if (!glTexImage2D(0, 0, textures[i].format, size_code(textures[i].w), size_code(textures[i].h), 0,
					  TEXGEN_OFF | textures[i].flags, textures[i].packed ? (const u8 *)room : textures[i].data))
				sassert(false, "Out of texture memory");
			glColorTableEXT(0, 0, textures[i].colours, 0, 0, textures[i].pal);
		}
	free(room);

	picture_bg = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
	text_bg = bgInitSub(2, BgType_Bmp8, BgSize_B8_256x256, 4, 0);
	bgSetPriority(picture_bg, 3);
	bgSetPriority(text_bg, 1);
	picture_vram = bgGetGfxPtr(picture_bg);
	overlay_vram = bgGetGfxPtr(text_bg);
	dmaFillHalfWords(0, overlay_vram, 256 * 256);
	for (int i = 0; i < UI_COUNT; i++) BG_PALETTE_SUB[UI_FIRST + i] = ui_pal[i];

	oamInit(&oamSub, SpriteMapping_1D_128, false);
	dmaCopy(icons_pal, SPRITE_PALETTE_SUB, 512);
	dmaCopy(icons_obj, SPRITE_GFX_SUB, sizeof(icons_obj));
}

void video_vblank(void) {
	bound = -1;			// a new frame starts with nothing chosen
	group = 1;
	oamUpdate(&oamSub);
	if (pal_dirty) {
		pal_dirty = false;
		DC_FlushRange(lit_pal, sizeof(lit_pal));
		dmaCopy(lit_pal, BG_PALETTE_SUB, sizeof(lit_pal));
	}
	if (dirty_from < dirty_to) {
		int at = dirty_from * 256, size = (dirty_to - dirty_from) * 256;
		DC_FlushRange(overlay + at, size);
		dmaCopy(overlay + at, (u8 *)overlay_vram + at, size);
		dirty_from = 192;
		dirty_to = 0;
	}
	if (hidden) {
		hidden = false;
		bgShow(picture_bg);
		bgShow(text_bg);
	}
}

void use_texture(int tex) {
	if (tex == bound) return;
	bound = tex;
	glBindTexture(0, tex == TEX_NONE ? 0 : names[tex]);
}

int next_group(void) { return group = group % 62 + 1; }

// ------------------------------------------------- flat, over the 3D view
void flat_look(u16 colour, int opacity) {
	tint = colour;
	alpha = clampi(opacity, 1, 31);
}

static void begin(int tex) {
	use_texture(tex);
	int id = alpha < 31 || tex == TEX_GLOW ? next_group() : 0;
	glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(id));
	glColor(tint);
	glBegin(GL_QUADS);
}

static void corner(fx x, fx y, int u, int v) {
	glTexCoord2t16(u * 16, v * 16);
	glVertex3v16(x >> 8, y >> 8, 0);
}

static void rect(int tex, fx x, fx y, fx w, fx h, int u, int v, int uw, int vh) {
	begin(tex);
	corner(x, y, u, v);
	corner(x, y + h, u, v + vh);
	corner(x + w, y + h, u + uw, v + vh);
	corner(x + w, y, u + uw, v);
}

void flat_part(int tex, const Part *p, fx x, fx y, fx scale) {
	rect(tex, x - scale * p->w / 2, y - scale * p->h / 2, scale * p->w, scale * p->h, p->x, p->y, p->w, p->h);
}

void flat_word(int word, fx x, fx y, fx scale) { flat_part(TEX_WORDS, &word_parts[word], x, y, scale); }

void flat_icon(int icon, fx x, fx y, int angle, fx scale) {
	int u = icon % 8 * 32, v = icon / 8 * 32;
	fx c = cosine(angle) * 16, s = wave(angle) * 16;
	c = fmul(c, scale), s = fmul(s, scale);
	begin(TEX_ICONS);
	corner(x - c + s, y - s - c, u, v);
	corner(x - c - s, y - s + c, u, v + 32);
	corner(x + c - s, y + s + c, u + 32, v + 32);
	corner(x + c + s, y + s - c, u + 32, v);
}

void flat_glow(fx x, fx y, fx half_w, fx half_h, u16 colour, int opacity) {
	if (opacity <= 0) return;
	flat_look(colour, opacity);
	rect(TEX_GLOW, x - half_w, y - half_h, half_w * 2, half_h * 2, 0, 0, 64, 64);
	flat_look(WHITE, 31);
}

void flat_fill(int x, int y, int w, int h, u16 colour, int opacity) {
	if (opacity <= 0) return;
	flat_look(colour, opacity);
	rect(TEX_NONE, x * ONE, y * ONE, w * ONE, h * ONE, 0, 0, 0, 0);
	flat_look(WHITE, 31);
}

static inline const u8 *glyph(char c) {
	int i = (u8)c - 32;
	return font_bits + (i < 0 || i > 95 ? '?' - 32 : i) * (FONT_ROWS + 1);
}

void flat_text(int x, int y, const char *text, u16 colour) {
	flat_look(colour, 31);
	for (; *text; text++) {
		int i = clampi((u8)*text - 32, 0, 95), w = *glyph(*text);
		if (*text != ' ') rect(TEX_FONT, (x - 1) * ONE, (y - 1) * ONE, (w + 2) * ONE, 11 * ONE, i % 32 * 8, i / 32 * 12, w + 2, 11);
		x += w + 1;
	}
	flat_look(WHITE, 31);
}

void flat_device(int x, int y, int device) {
	if (device < 1 || device > (int)(sizeof(device_inks) / sizeof(*device_inks))) return;
	flat_look(device_inks[device - 1], 31);
	rect(TEX_FONT, (x - 1) * ONE, (y - 1) * ONE, 13 * ONE, 11 * ONE, (device - 1) * 16, DEVICE_ROW, 13, 11);
	flat_look(WHITE, 31);
}

// ----------------------------------------------------------- bottom screen
void low_picture(int picture) {
	bgHide(picture_bg);			// until its colours and the text over it are ready
	bgHide(text_bg);
	hidden = true;
	unpack(pictures[picture].pixels, picture_vram);
	picture_pal = pictures[picture].pal;
	light = -1;
	low_light(32, 32, 32);
	low_clear(0, 0, 256, 192);
}

void low_light(int r, int g, int b) {
	int want = r | g << 8 | b << 16;
	if (want == light) return;
	light = want;
	for (int i = 0; i < UI_FIRST; i++) {
		int c = picture_pal[i];
		lit_pal[i] = ((c & 31) * r >> 5) | ((c >> 5 & 31) * g >> 5) << 5 | ((c >> 10 & 31) * b >> 5) << 10;
	}
	pal_dirty = true;
}

static void touch_rows(int from, int to) {
	dirty_from = mini(dirty_from, clampi(from, 0, 192));
	dirty_to = maxi(dirty_to, clampi(to, 0, 192));
}

void low_fill(int x, int y, int w, int h, int colour) {
	int x1 = clampi(x + w, 0, 256), y1 = clampi(y + h, 0, 192);
	x = clampi(x, 0, 256);
	y = clampi(y, 0, 192);
	if (x >= x1 || y >= y1) return;
	for (int row = y; row < y1; row++) memset(overlay + row * 256 + x, colour, x1 - x);
	touch_rows(y, y1);
}

void low_clear(int x, int y, int w, int h) { low_fill(x, y, w, h, 0); }

void low_box(int x, int y, int w, int h, int fill, int edge) {
	low_fill(x + 1, y, w - 2, h, edge);
	low_fill(x, y + 1, w, h - 2, edge);
	low_fill(x + 2, y + 2, w - 4, h - 4, fill);
}

void low_print(int x, int y, const char *text, int colour) {
	for (; *text; text++) {
		const u8 *g = glyph(*text);
		for (int row = 0; row < FONT_ROWS; row++) {
			if ((u32)(y + row) >= 192) continue;
			for (int bits = g[row + 1], px = x; bits; bits >>= 1, px++)
				if ((bits & 1) && (u32)px < 256) overlay[(y + row) * 256 + px] = colour;
		}
		x += *g + 1;
	}
	touch_rows(y, y + FONT_ROWS);
}

// ------------------------------------------------------------------ icons
static int sprite, matrix;

void icons_begin(void) { sprite = matrix = 0; }

void icons_end(void) {
	for (int i = sprite; i < SPRITE_COUNT; i++) oamClearSprite(&oamSub, i);
}

void low_icon(int icon, int x, int y, int angle, fx scale) {
	int half = 16, slot = -1;
	if ((angle || scale != ONE) && matrix < 32) {
		slot = matrix++;
		half = 32;
		int inverse = divf32(ONE, maxi(scale, 200)) >> 4;	// the hardware wants it the other way up
		oamRotateScale(&oamSub, slot, angle, inverse, inverse);
	}
	if (sprite >= SPRITE_COUNT || x <= -half || x >= 256 + half || y <= -half || y >= 192 + half) return;
	oamSet(&oamSub, sprite++, x - half, y - half, 0, 0, SpriteSize_32x32, SpriteColorFormat_256Color,
	       (u8 *)SPRITE_GFX_SUB + icon * 1024, slot, slot >= 0, false, false, false, false);
}
