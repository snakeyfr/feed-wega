// Textures, flat drawing over the 3D view, and the whole of the bottom screen:
// a picture, an overlay for text and gauges, and small icons.
#pragma once
#include "common.h"

#define WHITE RGB15(31, 31, 31)
#define BLACK RGB15(0, 0, 0)

void video_init(void);
void video_vblank(void);		// copies finished work to video memory
void use_texture(int tex);			// a TEX_ number, or TEX_NONE
int next_group(void);			// a new number, so that see-through shapes blend with each other

// Flat drawing in front of the 3D view, in fixed-point pixels, after view_flat().
// Solid things drawn first stay in front; see-through ones always go behind them.
void flat_look(u16 tint, int alpha);	// alpha 1-31; 31 is solid
void flat_part(int tex, const Part *p, fx x, fx y, fx scale);	// centred
void flat_icon(int icon, fx x, fx y, int angle, fx scale);
void flat_word(int word, fx x, fx y, fx scale);
void flat_fill(int x, int y, int w, int h, u16 colour, int alpha);
void flat_glow(fx x, fx y, fx half_w, fx half_h, u16 colour, int alpha);
void flat_text(int x, int y, const char *text, u16 colour);
void flat_text_centre(int x, int y, const char *text, u16 colour);

// Bottom screen: positions are whole pixels, colours are UI_ palette entries.
void low_picture(int picture);
void low_light(int r, int g, int b);	// 0-32 each; dims or tints the picture
void low_clear(int x, int y, int w, int h);
void low_fill(int x, int y, int w, int h, int colour);
void low_box(int x, int y, int w, int h, int fill, int edge);
void low_text(int x, int y, const char *text, int colour, int shadow);	// shadow -1 for none
void low_text_centre(int x, int y, const char *text, int colour, int shadow);
int low_paragraph(int x, int y, int w, const char *text, int colour);	// returns the next free row
int text_width(const char *text);
int letter_width(char c);
void low_print(int x, int y, const char *text, int colour);	// what the ones above are made of

// Icons drawn first appear in front.
void icons_begin(void);
void icons_end(void);
void low_icon(int icon, int x, int y, int angle, fx scale);
