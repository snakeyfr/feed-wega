#include "save.h"
#include <fat.h>
#include <stddef.h>

#define MAGIC_1 0x31444546			// "FED1", before there were levels and accounts
#define MAGIC_2 0x32444546			// "FED2", before there were settings
#define MAGIC_3 0x33444546			// "FED3", before there were other consoles
#define MAGIC_4 0x34444546			// "FED4", before an account knew its consoles
#define MAGIC 0x35444546			// "FED5"
#define SAVE_FILE "feed_wega.sav"

typedef struct { u32 magic; u8 day, finished, gear, spare; u16 coins, best; u32 sum; } Progress1;
typedef struct { u32 magic; u8 day, finished, gear, guest; u16 coins, best; u32 xp; bool deaf; char name[NAME_LONGEST + 1]; u8 secret[SECRET_SIZE]; u32 sum; } Progress2;
typedef struct {
	u32 magic; u8 day, finished, gear, guest; u16 coins, best; u32 xp; bool deaf; u8 music, sounds, speech, look; bool strafe, lefty, calm, steady;
	char name[NAME_LONGEST + 1]; u8 secret[SECRET_SIZE]; u32 sum;
} Progress3;
typedef struct {					// as it is now up to there
	u32 magic; u8 day, finished, gear, guest; u16 coins, best; u32 xp; bool deaf; u8 music, sounds, speech, look; bool strafe, lefty, calm, steady, unmarked, motion;
	char name[NAME_LONGEST + 1]; u8 secret[SECRET_SIZE]; u32 sum;
} Progress4;
_Static_assert(offsetof(Progress4, secret) == offsetof(Progress, secret), "an older save would be read wrong");

Progress progress = {.magic = MAGIC, .day = 1, .music = LOUDEST, .sounds = LOUDEST, .speech = LOUDEST, .look = 3};
bool can_save;

static u32 checksum(const void *p, size_t size) {
	const u8 *bytes = p;
	u32 sum = 5381;
	for (size_t i = 0; i < size; i++) sum = sum * 33 + bytes[i];
	return sum;
}

void save_load(void) {
	can_save = fatInitDefault();
	if (!can_save) return;
	FILE *file = fopen(SAVE_FILE, "rb");
	if (!file) return;
	Progress p = {0};
	size_t got = fread(&p, 1, sizeof(p), file);
	fclose(file);
	if (got == sizeof(p) && p.magic == MAGIC && p.sum == checksum(&p, offsetof(Progress, sum)) && p.day >= 1 && p.day <= 5) {
		progress = p;
		progress.name[NAME_LONGEST] = 0;
	} else if (got == sizeof(Progress4) && p.magic == MAGIC_4) {
		Progress4 old;
		memcpy(&old, &p, sizeof(old));
		if (old.sum != checksum(&old, offsetof(Progress4, sum)) || old.day < 1 || old.day > 5) return;
		memcpy(&progress, &old, offsetof(Progress, console));
		progress.magic = MAGIC, progress.name[NAME_LONGEST] = 0;
	} else if (got == sizeof(Progress3) && p.magic == MAGIC_3) {
		Progress3 old;
		memcpy(&old, &p, sizeof(old));
		if (old.sum != checksum(&old, offsetof(Progress3, sum)) || old.day < 1 || old.day > 5) return;
		progress.day = old.day, progress.finished = old.finished, progress.gear = old.gear, progress.coins = old.coins, progress.best = old.best;
		progress.guest = old.guest, progress.xp = old.xp, progress.deaf = old.deaf;
		progress.music = old.music, progress.sounds = old.sounds, progress.speech = old.speech, progress.look = old.look;
		progress.strafe = old.strafe, progress.lefty = old.lefty, progress.calm = old.calm, progress.steady = old.steady;
		memcpy(progress.name, old.name, NAME_LONGEST);
		memcpy(progress.secret, old.secret, SECRET_SIZE);
	} else if (got == sizeof(Progress2) && p.magic == MAGIC_2) {
		Progress2 old;
		memcpy(&old, &p, sizeof(old));
		if (old.sum != checksum(&old, offsetof(Progress2, sum)) || old.day < 1 || old.day > 5) return;
		progress.day = old.day, progress.finished = old.finished, progress.gear = old.gear, progress.coins = old.coins, progress.best = old.best;
		progress.guest = old.guest, progress.xp = old.xp, progress.deaf = old.deaf;
		memcpy(progress.name, old.name, NAME_LONGEST);
		memcpy(progress.secret, old.secret, SECRET_SIZE);
	} else if (got == sizeof(Progress1) && p.magic == MAGIC_1) {
		Progress1 old;
		memcpy(&old, &p, sizeof(old));
		if (old.sum != checksum(&old, offsetof(Progress1, sum)) || old.day < 1 || old.day > 5) return;
		progress.day = old.day, progress.finished = old.finished, progress.gear = old.gear, progress.coins = old.coins, progress.best = old.best;
	}
}

static void put(Progress *p) {
	p->sum = checksum(p, offsetof(Progress, sum));
	FILE *file = fopen(SAVE_FILE, "wb");
	if (!file) return;
	fwrite(p, sizeof(*p), 1, file);
	fclose(file);
}

#ifdef __PSP__
// In the middle of a game nobody should have to wait for a Memory Stick, so a thread writes it.
static volatile bool putting;
static Progress copy;
static int put_copy(void *nothing) {
	put(&copy);
	putting = false;
	return 0;
}
void save_soon(void) {
	if (!can_save || putting) return;
	copy = progress, putting = true;
	hw_thread(put_copy, NULL);
}
#else
void save_soon(void) { save_write(); }
#endif

void save_write(void) {
	if (!can_save) return;
#ifdef __PSP__
	while (putting) hw_nap();
#endif
	put(&progress);
}

int level_of(u32 xp, int *done, int *need) {
	int level = 1, next = 60;
	for (; xp >= (u32)next && level < 99; next += 20) xp -= next, level++;
	if (done) *done = mini(xp, next);
	if (need) *need = next;
	return level;
}
