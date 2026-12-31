// Patches: a whole new copy of the game, from the server on to the SD card. It counts only
// if it was signed with the key that whoever runs the server keeps to themself.
#include "crypto.h"
#include "net.h"
#include "online.h"
#include "patch_key.h"
#include "screens.h"
#include "tape.h"
#ifdef PORT
#include "pack.h"
#ifndef __3DS__
#define IN_A_FOLDER				// the game is many files there: see folder.h
#include "folder.h"
#endif
#define SMALL32(v) small32(v)
#else
#define SMALL32(v) (v)
#endif
#include <stdlib.h>
#include <unistd.h>

#define HEAD 80					// "FEEDWEGA", version, size, signature
#define CHUNK 16384
#ifdef PORT
#ifdef GEKKO
#define PATCH_FILE "/patch_wii.bin"
#define SHELF "/wii/"				// where the server has the files that are in the list
#elif defined __WIIU__
#define PATCH_FILE "/patch_wiiu.bin"
#define SHELF "/wiiu/"
#elif defined __PSP__
#define PATCH_FILE "/patch_psp.bin"
#define SHELF "/psp/"
#else
#define PATCH_FILE "/patch_3ds.bin"
#endif
#define LET_GO(yes) hw_let_go(yes)		// of the pictures and sounds, which are in the same file
#ifdef IN_A_FOLDER
#define NO_WAY "The game can't write to its card. Download version %s where you got this one."
#else
#define NO_WAY "This one can't replace itself. Download version %s where you got it, and put that on the console."
#endif
#else
#define PATCH_FILE "/patch.bin"
#define LET_GO(yes)
#define NO_WAY "The game can't write to its card here. Download version %s where you got this one."
#endif

static const Button later = {88, 152, 80, 22, "Not now"};
static u8 chunk[CHUNK] ALIGN(32);

// ------------------------------------------------------------------ the screen
static void page(const char *line, const char *under) {
	low_clear(0, 0, 256, 192);
	low_box(16, 28, 224, 112, UI_DARK, UI_PURPLE);
	low_text_centre(128, 38, line, UI_WHITE, -1);
	if (under) low_paragraph(28, 56, 200, under, UI_CREAM);
}

static void bar(const char *doing, int done, int of) {
	char text[24];
	int part = of ? (int)((u64)done * 200 / of) : 0;
	low_fill(26, 92, 204, 40, UI_DARK);
	low_text_centre(128, 94, doing, UI_CREAM, -1);
	low_box(26, 106, 204, 20, UI_INK, UI_WHITE);
	low_fill(28, 108, part, 16, UI_PURPLE);
	low_fill(28, 108, part, 4, UI_LILAC);
	sniprintf(text, sizeof(text), "%d%%", part / 2);
	low_text_centre(128, 112, text, UI_WHITE, UI_INK);
}

static void idle(void) {
	next_frame();
	stage(WORD_COUNT, 0);
}

static bool failed(const char *why, const char *half) {
	static const Button on = {88, 152, 80, 22, "Go on"};
	tape_open();
	if (half) remove(half);
	net_hang_up();
	page("The patch was not installed.", why);
	button_draw(&on, UI_AMBER);
	sfx(SFX_ALARM, 90, 128);
	do idle(); while (!button_hit(&on, ACCEPT | KEY_B));
	return false;
}

// Takes something signed from the server into a file, which is closed after it. before and all: how
// much of the whole there is already, for the bar. Or something from a signed list: then it has no
// signature of its own, but has to have this fingerprint. A size of 0 leaves that to what comes.
enum { GOT_IT, STOPPED, LINE_DEAD, CARD_FULL, NOT_PROPER };

static int receive(const char *path, const char *mark, int version, int size, FILE *file, int before, int all, const u8 *print) {
	u8 head[HEAD];
	int headed = print ? HEAD : 0, got = 0, have = 0;
	Hash sum;
	hash_begin(&sum);
	net_call(path, false);
	const bool any = !size;
	if (any) size = CHUNK;				// until its head is here
	for (int t = 0; got < size;) {
		// Take all there is before showing anything.
		NetState s = net_step();
		int n = headed < HEAD ? net_read(head + headed, HEAD - headed) : net_read(chunk + have, mini(CHUNK - have, size - got - have));
		if (headed < HEAD) {
			headed += n;
			if (any && headed == HEAD) {
				u32 much;
				memcpy(&much, head + 12, 4);
				size = all = SMALL32(much);
				if (memcmp(head, mark, 8) || size <= 0 || size > 64 << 20) {
					fclose(file);
					net_hang_up();
					return NOT_PROPER;
				}
			}
		} else have += n;
		if (have == CHUNK || (have && got + have == size)) {
			hash_add(&sum, chunk, have);
			if (fwrite(chunk, 1, have, file) != (size_t)have) {
				fclose(file);
				return CARD_FULL;
			}
			got += have, have = 0;
		}
		if (n && ++t % 8) continue;
		idle();
		bar("Getting it", (before + got + have) / 1024, all / 1024);
		bool stop = button_hit(&later, KEY_B);
		if (stop || s == NET_FAILED || (s == NET_DONE && !n && got < size)) {
			fclose(file);
			net_hang_up();
			return stop ? STOPPED : LINE_DEAD;
		}
	}
	net_hang_up();
	bool good = !fclose(file);

	// The signature covers the version and size as well as every byte.
	u8 message[16 + 64];
	hash_end(&sum, message + 16);
	if (print) return good && !memcmp(message + 16, print, 32) ? GOT_IT : NOT_PROPER;
	memcpy(message, head, 16);
	u32 says[2];
	memcpy(says, head + 8, 8);
	return good && !memcmp(head, mark, 8) && (int)SMALL32(says[0]) == version && (int)SMALL32(says[1]) == size && sign_check(head + 16, message, sizeof(message), patch_key) ? GOT_IT : NOT_PROPER;
}

#ifdef IN_A_FOLDER
// Whether this file is there and is the one from the list. Gives -1 if the player has had enough.
static int same(const char *name, const FolderFile *f, int *done, int all) {
	FILE *file = fopen(name, "rb");
	if (!file) return 0;
	fseek(file, 0, SEEK_END);
	bool good = ftell(file) == f->size;
	rewind(file);
	Hash sum;
	hash_begin(&sum);
	const int most = 1 << 17;
	u8 *some = good ? malloc(most) : NULL, print[64];
	good = !!some;
	for (int at = 0, turn = 0; good && at < f->size; turn++) {
		int n = fread(some, 1, mini(most, f->size - at), file);
		if (n <= 0) good = false;
		else hash_add(&sum, some, n), at += n, *done += n;
		if (turn % 4) continue;
		idle();
		bar("Looking at what is here", *done / 1024, all / 1024);
		if (!button_hit(&later, KEY_B)) continue;
		free(some), fclose(file);
		return -1;
	}
	free(some), fclose(file);
	hash_end(&sum, print);
	return good && !memcmp(print, f->print, 32);
}

// What came so far stays if the line went dead, so that it goes on from there; otherwise it goes.
static void sweep(const char *list) {
	FolderFile f;
	char fresh[FOLDER_NAME + 4];
	for (const char *at = list; at && *at && (at = folder_line(at, &f));) folder_beside(f.name, "new", fresh, sizeof(fresh)), remove(fresh);
	remove(FOLDER_LIST);
}

static bool folder_run(int version, int size, const char *name) {
	char text[160], fresh[FOLDER_NAME + 4];
	static char list[16384];
	if (!can_save) {
		sniprintf(text, sizeof(text), NO_WAY, name);
		return failed(text, NULL);
	}
	FILE *file = size < (int)sizeof(list) ? fopen(FOLDER_LIST, "wb") : NULL;
	if (!file) return failed("There is no room for it on the card.", NULL);
	sniprintf(text, sizeof(text), PATCH_FILE "?v=%d", version);
	int how = receive(text, "FEEDWEGA", version, size, file, 0, size, NULL);
	*list = 0;
	if (how == GOT_IT && (file = fopen(FOLDER_LIST, "rb"))) list[fread(list, 1, sizeof(list) - 1, file)] = 0, fclose(file);

	// First see what has to come, and then get it.
	FolderFile f;
	int all = 0, looked = 0, need = 0, got = 0, count = 0;
	bool wanted[128] = {false};
	for (const char *at = list; how == GOT_IT && *at; count++) {
		if (!(at = folder_line(at, &f)) || count == 128) how = NOT_PROPER;
		else all += f.size;
		if (!at) break;
	}
	if (how == GOT_IT && !count) how = NOT_PROPER;
	const char *at = list;
	for (int i = 0; how == GOT_IT && i < count; i++) {
		at = folder_line(at, &f);
		folder_beside(f.name, "new", fresh, sizeof(fresh));
#ifdef __PSP__
		if (!hw_fast && !strncmp(f.name, "fine_", 5) && access(f.name, F_OK)) {	// only later models use those, and somebody took them away
			looked += f.size;
			continue;
		}
#endif
		int one = same(f.name, &f, &looked, all);
		if (one == 1) remove(fresh);			// from a patch that was never finished
		else if (!one) {
			one = same(fresh, &f, &looked, all);
			if (!one) wanted[i] = true, need += f.size;
		}
		if (one < 0) how = STOPPED;
	}
	at = list;
	for (int i = 0; how == GOT_IT && i < count; i++) {
		at = folder_line(at, &f);
		if (!wanted[i]) continue;
		folder_beside(f.name, "new", fresh, sizeof(fresh));
		int n = sniprintf(text, sizeof(text), SHELF);
		for (int k = 0; k < 16; k++) n += sniprintf(text + n, sizeof(text) - n, "%02x", f.print[k]);
		strlcat(text, ".bin", sizeof(text));
		how = (file = fopen(fresh, "wb")) ? receive(text, NULL, 0, f.size, file, got, need, f.print) : CARD_FULL;
		if (how != GOT_IT) remove(fresh);
		got += f.size;
	}
	low_clear(80, 150, 96, 26);
	if (how == STOPPED) return false;
	if (how == LINE_DEAD) return failed("The line went dead. The game is as it was. Try again later, and it goes on from there.", NULL);
	if (how != GOT_IT) {
		sweep(list);
		return failed(how == CARD_FULL ? "There is no room for it on the card." : "What came was not a proper patch. The game is as it was.", NULL);
	}

	bar("Installing it", 1, 1);
	idle();
	tape_close();					// the music is one of them
	remove(FOLDER_GO);
	if (rename(FOLDER_LIST, FOLDER_GO)) {
		tape_open();
		sweep(list);
		return failed("The card would not take the new game.", NULL);
	}
	const int put = folder_finish();
	if (put == FOLDER_REFUSED) {
		sniprintf(text, sizeof(text), "The console won't let go of the old game. All is as it was. Download version %s where you got this one.", name);
		return failed(text, NULL);
	}
	const bool stuck = put == FOLDER_STUCK;
	static const Button leave = {88, 152, 80, 22, "Leave"};
	page(stuck ? "It is not all installed yet." : "The patch is installed!", stuck ? "The card is slow to take it. Leave the game and start it again, and it goes on." : "Leave the game now, and start it again.");
	if (!stuck) bar("Done", 1, 1);
	button_draw(&leave, UI_AMBER);
	sfx(stuck ? SFX_ALARM : SFX_BLIPS, stuck ? 90 : 255, 128);
	do idle(); while (!button_hit(&leave, ACCEPT | KEY_B));
	save_write();
	exit(0);					// the old game must not run on
}
#endif

#ifdef __3DS__
static void installing(int done, int of) {
	idle();
	bar("Installing it", done / 1024, of / 1024);
}

// A game with an icon of its own is not a file on the card: the system has to put the new one in.
static bool title_run(int version, const char *name) {
	char fresh[80], text[160];
	sniprintf(fresh, sizeof(fresh), "%spatch.cia", hw_saves);
	FILE *file = fopen(fresh, "wb");
	if (!file) return failed("There is no room for it on the card.", NULL);
	sniprintf(text, sizeof(text), "/patch_3ds_cia.bin?v=%d", version);
	const int how = receive(text, "FEEDWEGA", version, 0, file, 0, 0, NULL);
	low_clear(80, 150, 96, 26);
	if (how == CARD_FULL) return failed("There is no room for it on the card.", fresh);
	if (how == LINE_DEAD) return failed("The line went dead. The game is as it was. Try again later.", fresh);
	if (how == NOT_PROPER) return failed("What came was not a proper patch. The game is as it was.", fresh);
	if (how == STOPPED) {
		remove(fresh);
		return false;
	}

	bar("Installing it", 0, 1);
	idle();
	bool good = (file = fopen(fresh, "rb"));
	if (good) {
		fseek(file, 0, SEEK_END);
		const int size = ftell(file);
		rewind(file);
		tape_close();				// the music is in the old one
		LET_GO(true);
		good = hw_install(file, size, installing);
		fclose(file);
	}
	remove(fresh);
	if (!good) {
		LET_GO(false);
		sniprintf(text, sizeof(text), "The console would not take it. There has to be some room on its card. Or get version %s where you got this one.", name);
		return failed(text, NULL);
	}
	static const Button leave = {88, 152, 80, 22, "Leave"};
	page("The patch is installed!", "Leave the game now, and start it again.");
	bar("Done", 1, 1);
	button_draw(&leave, UI_AMBER);
	sfx(SFX_BLIPS, 255, 128);
	do idle(); while (!button_hit(&leave, ACCEPT | KEY_B));
	save_write();
	exit(0);					// the old game must not run on
}
#endif

bool patch_run(int version, int size, const char *name, const char *news) {
	page("A patch will be installed.", news);
	low_text_centre(128, 78, "You need it to play online.", UI_LILAC, -1);
	bar("Starting in a moment", 0, 1);
	button_draw(&later, UI_CREAM);
	sfx(SFX_CHIME, 150, 128);
	for (int t = 0; t < 4 * SECOND; t++) {
		idle();
		if (button_hit(&later, KEY_B)) return false;
	}
#ifdef IN_A_FOLDER
	return folder_run(version, size, name);
#else
	char fresh[260], old[260], text[160];
	const char *rom = can_save ? own_file() : NULL;
#ifdef __3DS__
	if (!rom && can_save && hw_installed()) return title_run(version, name);
#endif
	if (!rom) {
		sniprintf(text, sizeof(text), NO_WAY, name);
		return failed(text, NULL);
	}
	sniprintf(fresh, sizeof(fresh), "%s.new", rom);
	sniprintf(old, sizeof(old), "%s.old", rom);
	FILE *file = fopen(fresh, "wb");
	if (!file) return failed("There is no room for it on the card.", NULL);

	sniprintf(text, sizeof(text), PATCH_FILE "?v=%d", version);
	int how = receive(text, "FEEDWEGA", version, size, file, 0, size, NULL);
	low_clear(80, 150, 96, 26);
	if (how == CARD_FULL) return failed("There is no room for it on the card.", fresh);
	if (how == LINE_DEAD) return failed("The line went dead. The game is as it was. Try again later.", fresh);
	if (how == NOT_PROPER) return failed("What came was not a proper patch. The game is as it was.", fresh);
	if (how == STOPPED) {
		remove(fresh);
		return false;
	}

	bar("Installing it", 1, 1);
	idle();
	tape_close();					// the music is in there
	LET_GO(true);
	remove(old);
	if (rename(rom, old)) { LET_GO(false); }
	if (!access(rom, F_OK)) return failed("The card would not let go of the old game.", fresh);
	if (rename(fresh, rom)) {
		rename(old, rom);
		LET_GO(false);
		return failed("The card would not take the new game.", fresh);
	}
	remove(old);
	page("The patch is installed!", "Turn the console off and on again, and start the game as you always do.");
	bar("Done", 1, 1);
	sfx(SFX_BLIPS, 255, 128);
	for (;;) idle();				// the old game must not run on
#endif
}

#if defined PORT && HD_PARTS
// The HD visuals and audio, one part after another. What is already there does not come again.
bool hd_run(void) {
	const char *why = NULL;
	int all = 0, before = 0;
	for (int i = 0; i < HD_PARTS; i++) all += hd_sizes[i];
	page("Installing HD visuals and audio", "This takes some minutes. If you stop, it goes on from there the next time.");
	Button halt = later;
	halt.text = "Stop";
	button_draw(&halt, UI_CREAM);
	for (int part = 1; part <= HD_PARTS && !why; before += hd_sizes[part++ - 1]) {
		char fresh[80], good[80], text[48];
		if (pack_has(part)) continue;
		pack_path(part, true, fresh, sizeof(fresh)), pack_path(part, false, good, sizeof(good));
		FILE *file = fopen(fresh, "wb");
		sniprintf(text, sizeof(text), "/hd_3ds_%d.bin?v=%d", part, HD_VERSION);
		int how = file ? receive(text, "WEGAPACK", HD_VERSION * 16 + part, hd_sizes[part - 1], file, before, all, NULL) : CARD_FULL;
		if (how == GOT_IT) remove(good);
		if (how == GOT_IT && !rename(fresh, good)) continue;
		remove(fresh);
		if (how == STOPPED) return false;
		why = how == LINE_DEAD ? "The line went dead. Try again, and it goes on from there." : how == NOT_PROPER ? "What came was not right. Get the newest version of the game first, then try again." : "There is no room for it on the card.";
	}
	if (why) {
		page("It is not all there yet.", why);
		sfx(SFX_ALARM, 90, 128);
	} else {
		page("HD visuals and audio are installed!", "You see and hear them the next time you start the game.");
		bar("Done", 1, 1);
		sfx(SFX_BLIPS, 255, 128);
	}
	static const Button on = {88, 152, 80, 22, "Go on"};
	button_draw(&on, UI_AMBER);
	do idle(); while (!button_hit(&on, ACCEPT | KEY_B));
	return !why;
}
#endif
