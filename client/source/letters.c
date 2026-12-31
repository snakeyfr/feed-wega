// Lines of text, whatever they are drawn on.
#include "video.h"

int letter_width(char c) { return font_bits[(c < 32 || c > 126 ? '?' - 32 : c - 32) * (FONT_ROWS + 1)]; }

int text_width(const char *text) {
	int w = 0;
	while (*text) w += letter_width(*text++) + 1;
	return w ? w - 1 : 0;
}

void flat_text_centre(int x, int y, const char *text, u16 colour) { flat_text(x - text_width(text) / 2, y, text, colour); }

void low_text(int x, int y, const char *text, int colour, int shadow) {
	if (shadow >= 0) low_print(x + 1, y + 1, text, shadow);
	low_print(x, y, text, colour);
}

void low_text_centre(int x, int y, const char *text, int colour, int shadow) {
	low_text(x - text_width(text) / 2, y, text, colour, shadow);
}

int low_paragraph(int x, int y, int w, const char *text, int colour) {
	char line[64];
	int used = 0;
	while (*text) {
		const char *end = text;
		while (*end && *end != ' ' && *end != '\n') end++;
		int len = mini(end - text, 40);
		int keep = used;
		if (used) line[used++] = ' ';
		if (used + len < (int)sizeof(line)) memcpy(line + used, text, len);
		line[used + len] = 0;
		if (keep && text_width(line) > w) {
			line[keep] = 0;
			low_print(x, y, line, colour);
			y += 11;
			memcpy(line, text, len);
			line[used = len] = 0;
		} else used += len;
		if (*end == '\n') {
			low_print(x, y, line, colour);
			y += 14;
			used = 0;
		}
		text = *end ? end + 1 : end;
	}
	if (used) {
		low_print(x, y, line, colour);
		y += 11;
	}
	return y;
}

