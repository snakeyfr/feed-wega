// Finds things in the HD visuals and audio, which are on the card in a few large parts.
// Each part: "WEGAHD", version, which part, how many things, then name, place and size of each.
#include "pack.h"
#include "hw.h"
#include <stdlib.h>
#include <unistd.h>

typedef struct { char name[24]; u32 at, size; } Thing;
typedef struct { char mark[8]; u32 version, part, count; } Top;

static Thing *things[HD_PARTS + 1];
static int count[HD_PARTS + 1];

void pack_path(int part, bool half, char *to, int size) { sniprintf(to, size, "%shd_%d.%s", hw_saves, part, half ? "new" : "bin"); }

static FILE *part_open(int part, Top *top) {
	char path[80];
	pack_path(part, false, path, sizeof(path));
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	if (!fseek(f, 0, SEEK_END) && ftell(f) == (long)hd_sizes[part - 1] && !fseek(f, 0, SEEK_SET) && fread(top, sizeof(*top), 1, f) == 1
		&& !memcmp(top->mark, "WEGAHD\0", 8) && top->version == HD_VERSION && (int)top->part == part && top->count < 200) return f;
	fclose(f);
	return NULL;
}

bool pack_has(int part) {
	Top top;
	FILE *f = part_open(part, &top);
	if (f) fclose(f);
	return f;
}

bool pack_here(void) {
	for (int i = 1; i <= HD_PARTS; i++) if (!pack_has(i)) return false;
	return HD_PARTS > 0;
}

static bool look(void) {			// once, when the game starts: what comes later is for the next time
	static int found = -1;
	if (found >= 0) return found;
	found = 0;
	if (!pack_here()) return false;
	for (int i = 1; i <= HD_PARTS; i++) {
		Top top;
		FILE *f = part_open(i, &top);
		things[i] = f ? malloc(top.count * sizeof(Thing)) : NULL;
		bool good = things[i] && fread(things[i], sizeof(Thing), top.count, f) == top.count;
		if (f) fclose(f);
		if (!good) return false;
		count[i] = top.count;
	}
	found = 1;
	return true;
}

FILE *pack_file(const char *name, u32 *size) {
#ifdef __WIIU__					// it has all of that next to the game, and nothing to install
	char loose[80];
	sniprintf(loose, sizeof(loose), "%s%s", hw_files, name);
	FILE *own = strcmp(name, "world.bin") ? fopen(loose, "rb") : NULL;
	if (own && size) fseek(own, 0, SEEK_END), *size = ftell(own), rewind(own);
	return own;
#endif
	if (!look()) return NULL;
	for (int i = 1; i <= HD_PARTS; i++) for (int k = 0; k < count[i]; k++) {
		const Thing *t = &things[i][k];
		if (strncmp(t->name, name, sizeof(t->name))) continue;
		char path[80];
		pack_path(i, false, path, sizeof(path));
		FILE *f = fopen(path, "rb");
		if (f && fseek(f, t->at, SEEK_SET)) fclose(f), f = NULL;
		if (size) *size = t->size;
		return f;
	}
	return NULL;
}

void pack_remove(void) {
	char path[80];
	for (int i = 1; i < 20; i++) for (int half = 0; half < 2; half++) {
		pack_path(i, half, path, sizeof(path));
		remove(path);
	}
}
