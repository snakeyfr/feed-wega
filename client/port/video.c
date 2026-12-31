// What goes over the 3D view, and the bottom screen, on consoles with finer screens than the DS's.
// The game still thinks in the DS's pixels; here they turn into places between the real ones.
#include "video.h"
#include "game.h"
#include <stdlib.h>

#ifdef __WIIU__				// of the letters in font.bin: so many fine pixels to one of the DS's
#define FINE 8
#define TIMES 2					// and how many looks each way at what a pixel covers
#else
#define FINE 4
#define TIMES 4
#endif
#define SHEET_W (256 * FINE)
#define SHEET_H (36 * FINE)
#define ICONS 128

static u16 tint = WHITE;
static int alpha = 31;
static u8 *letters;			// how much of each fine pixel is covered
static u32 *paper;
static int dirty_from, dirty_to;
static float light[3] = {1, 1, 1};
int port_stage = LOW_ALONE;
static HwVertex icons[ICONS * 4];	// drawn first in front, so they are filled in from the end
static int icon_count, group;

void video_init(void) {
	hw_init();
	port_load();
	char path[64];
	snprintf(path, sizeof(path), "%sfont.bin", hw_files);
	letters = malloc(SHEET_W * SHEET_H);
	FILE *f = fopen(path, "rb");
	if (f) fread(letters, SHEET_W, SHEET_H, f), fclose(f);
	paper = calloc(hw_low_w * hw_low_h, 4);
	dirty_from = hw_low_h, dirty_to = 0;
	port_frame_begin();
}

void video_vblank(void) { }
void use_texture(int tex) { port_use(tex); }
int next_group(void) { return ++group; }

// ------------------------------------------------- flat, over the 3D view
void flat_look(u16 colour, int opacity) {
	tint = colour;
	alpha = clampi(opacity, 1, 31);
}

// The view is wider than the DS's: what belongs at the sides moves out to them.
static float shift_for(float x0, float x1) {
	float out = (hw_wide - 256) / 2.0f;
	return x0 < 80 && x1 <= 128 ? -out : x0 >= 180 ? out : 0;
}

static void rect(int tex, float x, float y, float w, float h, float u, float v, float uw, float vh) {
	const float at[4][2] = {{x, y}, {x, y + h}, {x + w, y + h}, {x + w, y}}, uv[4][2] = {{u, v}, {u, v + vh}, {u + uw, v + vh}, {u + uw, v}};
	port_flat(tex, at, tex == TEX_NONE ? NULL : uv, tint, alpha);
}

void flat_part(int tex, const Part *p, fx x, fx y, fx scale) {
	float k = scale / 4096.0f;
	rect(tex, x / 4096.0f - k * p->w / 2, y / 4096.0f - k * p->h / 2, k * p->w, k * p->h, p->x, p->y, p->w, p->h);
}

void flat_word(int word, fx x, fx y, fx scale) { flat_part(TEX_WORDS, &word_parts[word], x, y, scale); }

static void turned(float at[4][2], int icon, float uv[4][2], float x, float y, int angle, fx scale) {
	float c = cosine(angle) * (scale / 4096.0f) / 256, s = wave(angle) * (scale / 4096.0f) / 256;
	const float corners[4][2] = {{x - c + s, y - s - c}, {x - c - s, y - s + c}, {x + c - s, y + s + c}, {x + c + s, y + s - c}};
	int u = icon % 8 * 32, v = icon / 8 * 32;
	memcpy(at, corners, sizeof(corners));
	for (int i = 0; i < 4; i++) uv[i][0] = u + (i > 1 ? 32 : 0), uv[i][1] = v + (i == 1 || i == 2 ? 32 : 0);
}

void flat_icon(int icon, fx x, fx y, int angle, fx scale) {
	float at[4][2], uv[4][2];
	turned(at, icon, uv, x / 4096.0f, y / 4096.0f, angle, scale);
	port_flat(TEX_ICONS, at, uv, tint, alpha);
}

void flat_glow(fx x, fx y, fx half_w, fx half_h, u16 colour, int opacity) {
	if (opacity <= 0) return;
	flat_look(colour, opacity);
	float k = hw_wide / 256.0f, w = half_w / 4096.0f * k, h = half_h / 4096.0f;
	rect(TEX_GLOW, 128 + (x / 4096.0f - 128) * k - w, y / 4096.0f - h, w * 2, h * 2, 0, 0, 64, 64);
	flat_look(WHITE, 31);
}

void flat_fill(int x, int y, int w, int h, u16 colour, int opacity) {
	if (opacity <= 0) return;
	flat_look(colour, opacity);
	if (w >= 256) {				// all across, and past the edges, as televisions do not agree on where those are
		const int more = h >= 192 ? 12 : 0;
		rect(TEX_NONE, 128 - hw_wide * 0.55f, y - more, hw_wide * 1.1f, h + 2 * more, 0, 0, 0, 0);
	}
	else rect(TEX_NONE, x + shift_for(x, x + w), y, w, h, 0, 0, 0, 0);
	flat_look(WHITE, 31);
}

void flat_text(int x, int y, const char *text, u16 colour) {
	flat_look(colour, 31);
	float across = x + shift_for(x, x + text_width(text));
	for (; *text; text++) {
		int i = clampi((u8)*text - 32, 0, 95), w = letter_width(*text);
		if (*text != ' ') rect(TEX_FONT, across - 1, y - 1, w + 2, 11, i % 32 * 8, i / 32 * 12, w + 2, 11);
		across += w + 1;
	}
	flat_look(WHITE, 31);
}

// ----------------------------------------------------------- bottom screen
static u32 full(int colour) {			// a UI_ number as red, green, blue and all there
	if (colour < UI_FIRST) return 0;
	u32 c = ui_pal[colour - UI_FIRST], r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
	return (r << 3 | r >> 2) << 24 | (g << 3 | g >> 2) << 16 | (b << 3 | b >> 2) << 8 | 255;
}

static void touch_rows(int from, int to) {
	dirty_from = mini(dirty_from, clampi(from, 0, hw_low_h));
	dirty_to = maxi(dirty_to, clampi(to, 0, hw_low_h));
}

static inline void dab(u32 *at, u32 colour, u32 much) {	// much: 0 to 255
	u32 old = *at, a = old & 255;
	if (!much) return;
	if (much == 255) { *at = colour; return; }
	u32 left = a * (255 - much) / 255, all = much + left, out = all;
	for (int s = 8; s < 32; s += 8) out |= ((colour >> s & 255) * much + (old >> s & 255) * left) / all << s;
	*at = out;
}

static int across(int x) { return (x * hw_low_w + 128) / 256; }
static int along(int y) { return (y * hw_low_h + 96) / 192; }

void low_picture(int picture) {
	static const char *const names[PIC_COUNT] = {
#define X(NAME, name) [PIC_##NAME] = "pic_" #name,
		PICTURES(X)
#undef X
	};
	hw_picture(names[picture]);
	low_light(32, 32, 32);
	low_clear(0, 0, 256, 192);
}

void low_light(int r, int g, int b) { light[0] = r / 32.0f, light[1] = g / 32.0f, light[2] = b / 32.0f; }

void low_fill(int x, int y, int w, int h, int colour) {
	int x0 = across(clampi(x, 0, 256)), x1 = across(clampi(x + w, 0, 256)), y0 = along(clampi(y, 0, 192)), y1 = along(clampi(y + h, 0, 192));
	u32 c = full(colour);
	if (x0 >= x1 || y0 >= y1) return;
	for (int row = y0; row < y1; row++) for (u32 *at = paper + row * hw_low_w + x0, *end = at + x1 - x0; at < end; at++) *at = c;
	touch_rows(y0, y1);
}

void low_clear(int x, int y, int w, int h) { low_fill(x, y, w, h, 0); }

static void rounded(int x0, int y0, int x1, int y1, float r, u32 colour) {
	for (int y = maxi(y0, 0); y < mini(y1, hw_low_h); y++) for (int x = maxi(x0, 0); x < mini(x1, hw_low_w); x++) {
		float dx = fmaxf(fmaxf(x0 + r - (x + 0.5f), x + 0.5f - (x1 - r)), 0), dy = fmaxf(fmaxf(y0 + r - (y + 0.5f), y + 0.5f - (y1 - r)), 0);
		float in = dx > 0 && dy > 0 ? r - sqrtf(dx * dx + dy * dy) + 0.5f : 1;
		dab(paper + y * hw_low_w + x, colour, in >= 1 ? 255 : in <= 0 ? 0 : (u32)(in * 255));
	}
	touch_rows(y0, y1);
}

void low_box(int x, int y, int w, int h, int fill, int edge) {
	int x0 = across(x), y0 = along(y), x1 = across(x + w), y1 = along(y + h), line = maxi(1, hw_low_h * 3 / 2 / 192);
	float r = fminf(mini(x1 - x0, y1 - y0) * 0.3f, hw_low_h / 40.0f);
	if (!full(edge)) low_clear(x, y, w, h);
	rounded(x0, y0, x1, y1, r, full(edge));
	rounded(x0 + line, y0 + line, x1 - line, y1 - line, fmaxf(r - line, 0), full(fill));
}

void low_print(int x, int y, const char *text, int colour) {
	const float wide = hw_low_w / 256.0f, high = hw_low_h / 192.0f, du = FINE / wide, dv = FINE / high;
	const u32 ink = full(colour);
	for (; *text; text++) {
		int i = clampi((u8)*text - 32, 0, 95), w = letter_width(*text) * FINE, h = FONT_ROWS * FINE;
		const u8 *from = letters + (i / 32 * 12 + 1) * FINE * SHEET_W + (i % 32 * 8 + 1) * FINE;
		float left = x * wide, top = y * high;
		int x1 = mini(hw_low_w, ceilf(left + w / du)), y1 = mini(hw_low_h, ceilf(top + h / dv));
		if (*text != ' ') for (int py = maxi(0, (int)top); py < y1; py++) for (int px = maxi(0, (int)left); px < x1; px++) {
			int sum = 0;			// a few looks at what this pixel covers
			for (int k = 0; k < TIMES; k++) {
				int v = (int)((py - top + (k + 0.5f) / TIMES) * dv + 16) - 16;
				if (v < 0 || v >= h) continue;
				for (int l = 0; l < TIMES; l++) {
					int u = (int)((px - left + (l + 0.5f) / TIMES) * du + 16) - 16;
					if (u >= 0 && u < w) sum += from[v * SHEET_W + u];
				}
			}
			dab(paper + py * hw_low_w + px, ink, mini(255, sum * 18 / (16 * TIMES * TIMES)));	// a little heavier, to read well
		}
		x += w / FINE + 1;
	}
	touch_rows(y * high, (y + FONT_ROWS) * high + 1);
}

// ------------------------------------------------------------------ icons
void icons_begin(void) { icon_count = 0; }
void icons_end(void) { }

void low_icon(int icon, int x, int y, int angle, fx scale) {
	float at[4][2], uv[4][2];
	if (icon_count == ICONS) return;
	HwVertex *to = icons + (ICONS - ++icon_count) * 4;
	turned(at, icon, uv, x, y, -angle, scale);	// a DS turns its icons the other way
	for (int i = 0; i < 4; i++) to[i] = (HwVertex){.x = at[i][0], .y = at[i][1], .u = uv[i][0] / 256, .v = uv[i][1] / 64, .r = 255, .g = 255, .b = 255, .a = 255};
}

void port_low(HwLow *out) {
	extern bool on_shift;
	if (on_shift) port_stage = LOW_ALONE;
	*out = (HwLow){.part = !on_shift ? port_stage : panel_aside() ? LOW_ASIDE : LOW_WANTED, .paper = paper, .from = dirty_from, .to = dirty_to, .icons = icons + (ICONS - icon_count) * 4, .corners = icon_count * 4, .light = {light[0], light[1], light[2]}, .dark = port_dark};
	dirty_from = hw_low_h, dirty_to = 0;
}
