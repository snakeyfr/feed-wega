// See folder.h. This runs before anything else of the game does, so it needs nothing of it.
#include "folder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

const char *folder_line(const char *at, FolderFile *f) {
	char *end;
	long size = strtol(at, &end, 10);
	if (end == at || *end++ != ' ' || size < 0 || size > 64 << 20) return NULL;
	f->size = size;
	for (int i = 0; i < 32; i++, end += 2) {
		int a = nibble(end[0]), b = a < 0 ? -1 : nibble(end[1]);
		if (b < 0) return NULL;
		f->print[i] = a << 4 | b;
	}
	if (*end++ != ' ') return NULL;
	size_t n = strcspn(end, "\n");
	if (!n || n >= FOLDER_NAME || end[n] != '\n' || *end == '.') return NULL;
	for (size_t i = 0; i < n; i++) if (!strchr("abcdefghijklmnopqrstuvwxyz0123456789_.", end[i])) return NULL;	// nothing outside this folder
	memcpy(f->name, end, n);
	f->name[n] = 0;
	return end + n + 1;
}

void folder_beside(const char *name, const char *end, char *to, int size) { snprintf(to, size, "%s.%s", name, end); }

// The program is the first to change places. If the console won't let go of it nothing else has
// changed yet, so the old game stays whole: what came for it goes away again.
static int give_up(const char *list) {
	FolderFile f;
	for (const char *at = list; *at && (at = folder_line(at, &f));) {
		char fresh[FOLDER_NAME + 4];
		folder_beside(f.name, "new", fresh, sizeof(fresh));
		remove(fresh);
	}
	remove(FOLDER_GO);
	return FOLDER_REFUSED;
}

int folder_finish(void) {
	FILE *list = fopen(FOLDER_GO, "rb");
	if (!list) return FOLDER_FINE;
	static char text[16384];
	text[fread(text, 1, sizeof(text) - 1, list)] = 0;
	fclose(list);
	int how = FOLDER_DONE;
	FolderFile f;
	for (const char *at = text; at && *at;) {
		if (!(at = folder_line(at, &f))) {		// it was checked before it got this name, so the card has gone bad
			remove(FOLDER_GO);			// or no start would ever get past it
			return FOLDER_STUCK;
		}
		char fresh[FOLDER_NAME + 4], old[FOLDER_NAME + 4];
		folder_beside(f.name, "new", fresh, sizeof(fresh)), folder_beside(f.name, "old", old, sizeof(old));
		const bool here = !access(f.name, F_OK);
		if (access(fresh, F_OK)) {			// it did not change, or this one is done
			if (here) remove(old);
			continue;
		}
		const bool program = !strcmp(f.name, FOLDER_PROGRAM);
		if (program) how = FOLDER_AGAIN;
		if (here) remove(old), rename(f.name, old);
#ifdef __PSP__
		if (rename(fresh, program ? "EBOOT.PBP" : f.name) || !access(fresh, F_OK)) {	// the way a PSP itself writes it
#else
		if (rename(fresh, f.name) || !access(fresh, F_OK)) {	// some consoles say it went well when the running program would not move
#endif
			if (access(f.name, F_OK)) rename(old, f.name);
			return program && !access(f.name, F_OK) ? give_up(text) : FOLDER_STUCK;
		}
		remove(old);
	}
	remove(FOLDER_GO);
	return how;
}
