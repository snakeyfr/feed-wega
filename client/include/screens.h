// The title, and what else is not the facility itself.
#pragma once
#include "game.h"
#include "video.h"

#define ACCEPT (KEY_A | KEY_START)

typedef struct { int x, y, w, h; const char *text; } Button;

void button_draw(const Button *b, int fill);
bool button_hit(const Button *b, u32 keys);	// tapped, or one of these keys pressed
void set_stage(int picture, int tune);		// the bottom screen's picture, with the camera on his pen
void stage(int word, fx y);			// a frame of it, with a WORD_ or WORD_COUNT for none

void boot_screen(void);				// when the game starts
enum { TITLE_ALONE, TITLE_ONLINE, TITLE_UPDATE, TITLE_SETTINGS, TITLE_LOG, TITLE_FEEDBACK };
int title_screen(void);
void how_screen(void);
void log_screen(void);				// the first time only
void settings_screen(void);			// from the title
#ifndef PORT
bool wifi_page(void);				// choose a network and type its password; true once joined
#endif
bool settings_step(bool fresh, bool buttons);	// a frame of it on the bottom screen; true once you are done
void shop_step(bool fresh);			// the bottom screen in the shop
bool shop_owns(int x, int y);
