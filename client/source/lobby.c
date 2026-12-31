// Getting online: the Wi-Fi, the list of facilities, accounts and friends.
//
// An account is a name and a secret made up on this console. The secret never leaves it:
// it only signs what the server asks to have signed. Written as sixteen letters and
// numbers it is also the way to have the account back on another console.
#include "crypto.h"
#include "net.h"
#include "online.h"
#ifdef PORT
#include "pack.h"
#endif
#include "screens.h"
#include "server.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>

#define FACILITIES 5
extern bool on_shift;
#define FRIENDS 40
#define ROWS 5					// of friends at a time
#define JOIN_TIME (120 * SECOND)		// link.c gives up before that by itself
#define REFRESH (10 * SECOND)

typedef enum { FRIEND_YES, FRIEND_ASKS, FRIEND_ASKED } Standing;
typedef struct { char name[NAME_LONGEST + 1]; u8 room; Standing standing; } Friend;

bool live_voice = true;
static char page[4096], trouble[180], token[40];
static Friend friends[FRIENDS];
static int friend_count, crowd[FACILITIES], server_version, patch_size;
static char notice[64], news[96], label[16];
static int fed_online;

// --------------------------------------------------------------- the paper
static const Button back_button = {176, 158, 54, 20, "Back"};

static void clean(const char *title) {
	low_clear(0, 0, 256, 192);
	low_text(26, 19, title, UI_RED, -1);
	low_fill(24, 30, 208, 1, UI_RULE);
}

static void idle(void) {
	next_frame();
	stage(WORD_COUNT, 0);
}

// Some words and a few things to do about them. Returns which, or -1 for B.
static int choose(const char *title, const char *text, int count, const char *const *choices) {
	Button b[5];
	clean(title);
	low_paragraph(26, 36, 204, text, UI_INK);
	for (int i = 0; i < count; i++) {
		b[i] = (Button){40, 180 - (count - i) * 23, 176, 20, choices[i]};
		button_draw(&b[i], i ? UI_CREAM : UI_AMBER);
	}
	for (;;) {
		idle();
		if (pen.pressed & KEY_B) return -1;
		for (int i = 0; i < count; i++) if (button_hit(&b[i], i ? 0 : ACCEPT)) return i;
	}
}
#define CHOOSE(title, text, ...) choose(title, text, sizeof((const char *[]){__VA_ARGS__}) / sizeof(char *), (const char *[]){__VA_ARGS__})

static void sorry(void) {
	if (!*trouble) return;
	sfx(SFX_ALARM, 90, 128);
	CHOOSE("Hm.", trouble, "Go on");
	*trouble = 0;
}

// ------------------------------------------------------------ the keyboard
static bool type_in(const char *title, const char *hint, char *text, int most, bool code) {
	static const char *const rows[2][4] = {{"1234567890", "qwertyuiop", "asdfghjkl<", "zxcvbnm_^"}, {"234567", "QWERTYUIOP", "ASDFGHJKL<", "ZXCVBNM"}};
	Button ok = {96, 158, 72, 20, "OK"};
	bool big = true, stale = true;
	int have = strlen(text);
	for (;;) {
		if (stale) {
			char shown[24] = "";
			int at = 0;
			clean(title);
			low_text(26, 34, hint, UI_BROWN, -1);
			low_box(60, 46, 136, 18, UI_WHITE, UI_INK);
			for (int i = 0; i < have; i++) {
				if (code && i && i % 4 == 0) shown[at++] = '-';
				shown[at++] = text[i];
			}
			shown[at] = have < most ? '_' : 0;
			low_text(66, 51, shown, UI_INK, -1);
			for (int r = 0; r < 4; r++)
				for (int c = 0; rows[code][r][c]; c++) {
					char k = rows[code][r][c], label[4] = {k};
					int x = 28 + c * 20 + (r == 3 ? 10 : 0), y = 69 + r * 21;
					if (isalpha(k)) label[0] = big || code ? toupper(k) : k;
					if (k == '<') strcpy(label, "<-");
					if (k == '^') strcpy(label, big ? "aa" : "AA");
					low_box(x, y, 19, 20, k == '<' || k == '^' ? UI_CREAM : UI_WHITE, UI_INK);
					low_text_centre(x + 10, y + 6, label, UI_INK, -1);
				}
			button_draw(&ok, UI_AMBER);
			button_draw(&back_button, UI_CREAM);
			stale = false;
		}
		idle();
		if (button_hit(&back_button, KEY_B)) return false;
		if (have >= 3 && (!code || have == most) && button_hit(&ok, KEY_START)) return true;
		if (!pen.down) continue;
		int r = (pen.y - 69) / 21, c = pen.y < 69 || r > 3 ? -1 : (pen.x - 28 - (r == 3 ? 10 : 0)) / 20;
		if (c < 0 || c >= (int)strlen(rows[code][r]) || pen.x < 28) continue;
		char k = rows[code][r][c];
		sfx(SFX_CLICK, 160, 128);
		stale = true;
		if (k == '<') {
			if (have) text[--have] = 0;
		} else if (k == '^') big = !big;
		else if (have < most) {
			text[have++] = big || code ? toupper(k) : k;
			text[have] = 0;
			if (have == 1) big = false;
		}
	}
}

// -------------------------------------------------------- asking the server
static bool take_page(int *have) {			// true when all of it is here
	NetState s = net_step();
	int n = net_read(page + *have, sizeof(page) - 1 - *have);
	*have += n;
	page[*have] = 0;
	return s == NET_DONE && !n;
}

// Waits for an answer while the stage carries on. False if there was none, or it was no.
static bool ask(const char *doing, const char *format, ...) {
	char path[500];
	va_list args;
	va_start(args, format);
	vsniprintf(path, sizeof(path), format, args);
	va_end(args);
	clean("Online");
	low_text_centre(128, 86, doing, UI_INK, -1);
	button_draw(&back_button, UI_CREAM);
	int have = 0;
	*trouble = *page = 0;
	idle();
	net_call(path, false);
	for (int t = 0;; t++) {
		idle();
		if (t % 20 == 0) {
			low_clear(100, 100, 60, 10);
			low_text(112, 100, &"... ... ..."[t / 20 % 4], UI_INK, -1);
		}
		if (take_page(&have)) break;
		if (net_step() == NET_FAILED) {
			strlcpy(trouble, net_trouble(), sizeof(trouble));
			return false;
		}
		if (button_hit(&back_button, KEY_B)) {
			net_hang_up();
			return false;
		}
	}
	net_hang_up();
	if (strncmp(page, "no ", 3)) return true;
	strlcpy(trouble, page + 3, sizeof(trouble));
	trouble[strcspn(trouble, "\n")] = 0;
	return false;
}

// The rest of the nth line that begins with this word.
static bool line_of(const char *word, int nth, char *out, int most) {
	int n = strlen(word);
	for (const char *at = page; at && *at; at = strchr(at, '\n') ? strchr(at, '\n') + 1 : NULL) {
		if (strncmp(at, word, n) || at[n] != ' ' || nth--) continue;
		strlcpy(out, at + n + 1, mini(most, strcspn(at + n + 1, "\r\n") + 1));
		return true;
	}
	*out = 0;
	return false;
}

static bool understand(void) {				// the lobby page
	char text[96];
	if (strncmp(page, "FEEDWEGA ", 9)) return false;
	line_of("version", 0, text, sizeof(text)), server_version = atoi(text);
	line_of("size", 0, text, sizeof(text)), patch_size = atoi(text);
	line_of("label", 0, label, sizeof(label));
	line_of("news", 0, news, sizeof(news));
	line_of("notice", 0, notice, sizeof(notice));
	line_of("voice", 0, text, sizeof(text)), live_voice = atoi(text);
	line_of("people", 0, text, sizeof(text));
	char *at = text;
	for (int i = 0; i < FACILITIES; i++) crowd[i] = clampi(strtol(at, &at, 10), 0, PEOPLE);
	for (int k = SCORES_EVER; k <= SCORES_TODAY; k += SCORES_TODAY - SCORES_EVER)
		for (int i = 0; i < SCORES; i++) {
			Score *s = &scores[k][i];
			char *space = line_of(k ? "today" : "top", i, text, sizeof(text)) ? strchr(text, ' ') : NULL;
			memset(s, 0, sizeof(*s));
			if (!space) continue;
			*space = 0, s->fed = strtoul(space + 1, NULL, 10);
			strlcpy(s->name, text, sizeof(s->name));
		}
	friend_count = 0;
	static const char *const words[] = {"friend", "asks", "asked"};
	static const u8 order[] = {FRIEND_ASKS, FRIEND_YES, FRIEND_ASKED};
	for (int k = 0; k < 3; k++)
		for (int i = 0; friend_count < FRIENDS && line_of(words[order[k]], i, text, sizeof(text)); i++) {
			Friend *f = &friends[friend_count++];
			char *space = strchr(text, ' ');
			f->room = space ? atoi(space) : 0;
			if (space) *space = 0;
			strlcpy(f->name, text, sizeof(f->name));
			f->standing = order[k];
		}
	if (!strncmp(page, "signedout", 9) || strstr(page, "\nsignedout")) *token = 0;
	return true;
}

bool lobby_friend(const char *name) {
	for (int i = 0; i < friend_count; i++) if (friends[i].standing == FRIEND_YES && !strcasecmp(friends[i].name, name)) return true;
	return false;
}

// ---------------------------------------------------------------- accounts
static const char *hex(char *out, const u8 *in, int size) {
	for (int i = 0; i < size; i++) sniprintf(out + i * 2, 3, "%02x", in[i]);
	return out;
}

static void seed_of(u8 seed[32], const u8 secret[SECRET_SIZE]) {
	u8 all[64], in[12 + SECRET_SIZE] = "FEEDWEGA KEY";
	memcpy(in + 12, secret, SECRET_SIZE);
	hash_of(all, in, sizeof(in));
	memcpy(seed, all, 32);
}

static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

static void code_of(char *out, const u8 secret[SECRET_SIZE]) {		// five bits to a letter
	for (int i = 0; i < 16; i++) {
		int bit = i * 5, two = secret[bit / 8] << 8 | (bit / 8 + 1 < SECRET_SIZE ? secret[bit / 8 + 1] : 0);
		out[i] = letters[two >> (11 - bit % 8) & 31];
	}
	out[16] = 0;
}
static void secret_of(u8 secret[SECRET_SIZE], const char *code) {
	memset(secret, 0, SECRET_SIZE);
	for (int i = 0; i < 80; i++) if ((strchr(letters, code[i / 5]) - letters) >> (4 - i % 5) & 1) secret[i / 8] |= 128 >> i % 8;
}

static int console_kind(void) {				// as in server/src/accounts.js
#ifdef PORT
	return DEVICE == 2 && hw_fast ? 7 : DEVICE;
#else
	return dsi ? 6 : DEVICE;
#endif
}

static void drop_account(void) {
	memset(progress.name, 0, sizeof(progress.name));
	memset(progress.secret, 0, sizeof(progress.secret));
	memset(progress.console, 0, sizeof(progress.console));
	*token = 0;
	friend_count = 0;
	save_write();
}

// Signs what the server says, to show that the account is yours.
static bool prove(const char *how, const char *path, const char *name, const u8 secret[SECRET_SIZE]) {
	char nonce[40], text[96], key_hex[65], sign_hex[129];
	u8 seed[32], key[32], signature[64];
	if (!ask("Signing in", "/account/hello")) return false;
	if (!line_of("nonce", 0, nonce, sizeof(nonce))) return strcpy(trouble, "The server made no sense."), false;
	seed_of(seed, secret);
	sign_public(key, seed);
	idle();
	bool known = false;
	for (int i = 0; i < CONSOLE_SIZE; i++) known |= progress.console[i];
	if (!known) random_bytes(progress.console, CONSOLE_SIZE), save_write();
	int n = sniprintf(text, sizeof(text), "FEEDWEGA %s %s %s", how, name, nonce);
	sign_make(signature, text, n, seed);
	char console[CONSOLE_SIZE * 2 + 1];
	if (!ask("Signing in", "/account/%s?name=%s&key=%s&nonce=%s&sig=%s&dev=%s&on=%d", path, name, hex(key_hex, key, 32), nonce, hex(sign_hex, signature, 64), hex(console, progress.console, CONSOLE_SIZE), console_kind())) {
		if (strstr(page, "\nunlinked")) drop_account();		// from another console
		return false;
	}
	if (!line_of("token", 0, token, sizeof(token))) return strcpy(trouble, "The server made no sense."), false;
	char stats[48], *at = stats;
	line_of("stats", 0, stats, sizeof(stats));
	u32 xp = strtoul(at, &at, 10);
	int coins = strtol(at, &at, 10), had = strtol(at, &at, 10);
	fed_online = strtol(at, &at, 10);
	if (xp > progress.xp) progress.xp = xp, progress.coins = coins, progress.gear = had;	// further on, on another console
	return true;
}

void lobby_keep(void) {
	if (*token) ask("Saving", "/account/save?s=%s&xp=%lu&coins=%d&gear=%d", token, progress.xp, progress.coins, progress.gear);
	save_write();
}

static void show_code(void) {
	char code[17], text[320];
	code_of(code, progress.secret);
	sniprintf(text, sizeof(text), "%s, write this down and keep it to yourself:\n\n%.4s - %.4s - %.4s - %.4s\n\nIt is the only way to have your account on another console, or back again if this card is lost.%s",
		progress.name, code, code + 4, code + 8, code + 12, can_save ? "" : "\nThis card can't save, so you will need it next time!");
	CHOOSE("Your code", text, "I have written it down");
}

static bool make_account(void) {
	char name[NAME_LONGEST + 1] = "";
	u8 secret[SECRET_SIZE];
	for (;;) {
		if (!type_in("Pick a name", "Everyone will see it, so not your real one", name, NAME_LONGEST, false)) return false;
		random_bytes(secret, sizeof(secret));
		if (prove("NEW", "new", name, secret)) break;
		if (!*trouble) return false;
		sorry();
	}
	strlcpy(progress.name, name, sizeof(progress.name));
	memcpy(progress.secret, secret, sizeof(secret));
	save_write();
	sfx(SFX_BLIPS, 220, 128);
	show_code();
	lobby_keep();
	return true;
}

static void bring_account(void) {
	char name[NAME_LONGEST + 1] = "", code[17] = "";
	u8 secret[SECRET_SIZE];
	if (!type_in("Your name", "The one you signed up with", name, NAME_LONGEST, false)) return;
	if (!type_in("Your code", "The sixteen letters you wrote down", code, 16, true)) return;
	secret_of(secret, code);
	if (!prove("LOGIN", "login", name, secret)) return;
	line_of("name", 0, progress.name, sizeof(progress.name));
	memcpy(progress.secret, secret, sizeof(secret));
	save_write();
	sfx(SFX_BLIPS, 220, 128);
}

// ------------------------------------------------- the consoles of an account
static bool new_code(void) {				// for when somebody else may know the old one
	char nonce[40], text[320], key_hex[65], sign_hex[129], code[17];
	u8 secret[SECRET_SIZE], seed[32], key[32], signature[64];
	random_bytes(secret, sizeof(secret));
	code_of(code, secret);				// written down first: nothing that goes wrong after that can lock anybody out
	sniprintf(text, sizeof(text), "%s, write down your new code:\n\n%.4s - %.4s - %.4s - %.4s\n\nThe old one stops working, and your other consoles have to sign in again with this one.", progress.name, code, code + 4, code + 8, code + 12);
	if (CHOOSE("A new code", text, "I have it, change it", "Keep the old one") != 0) return false;
	if (!ask("Changing it", "/account/hello")) return false;
	if (!line_of("nonce", 0, nonce, sizeof(nonce))) return strcpy(trouble, "The server made no sense."), false;
	seed_of(seed, secret);
	sign_public(key, seed);
	hex(key_hex, key, 32);
	idle();
	seed_of(seed, progress.secret);
	int n = sniprintf(text, sizeof(text), "FEEDWEGA REKEY %s %s %s", progress.name, key_hex, nonce);
	sign_make(signature, text, n, seed);
	bool done = ask("Changing it", "/account/rekey?s=%s&name=%s&key=%s&nonce=%s&sig=%s", token, progress.name, key_hex, nonce, hex(sign_hex, signature, 64));
	if (!done && strncmp(page, "no ", 3)) {		// no answer: it may have been changed all the same
		char why[sizeof(trouble)];
		strcpy(why, trouble);
		done = prove("LOGIN", "login", progress.name, secret);
		strcpy(trouble, done ? "" : *why ? why : "It was not changed. Your old code still works.");
	}
	if (!done) return false;
	memcpy(progress.secret, secret, sizeof(secret));
	save_write();
	sfx(SFX_BLIPS, 220, 128);
	CHOOSE("A new code", "That is done. Only the new code works now.", "Go on");
	return true;
}

typedef struct { int number, days; bool here; char kind[16]; } Console;

static void consoles_page(void) {
	static const Button fresh = {26, 158, 84, 20, "New code"}, more = {114, 158, 58, 20, "More"};
	static Console all[16];
	int count = 0, from = 0;
	for (bool stale = true;;) {
		if (stale) {
			char text[48];
			sorry();
			if (!ask("Asking which", "/account/devices?s=%s", token)) { sorry(); return; }
			for (count = 0; count < 16 && line_of("device", count, text, sizeof(text)); count++) {
				char *at = text;
				all[count].number = strtol(at, &at, 10), all[count].days = strtol(at, &at, 10), all[count].here = strtol(at, &at, 10);
				strlcpy(all[count].kind, *at ? at + 1 : at, sizeof(all[count].kind));
			}
			if (from >= count) from = 0;
			clean("My consoles");
			for (int i = 0; i < ROWS && from + i < count; i++) {
				const Console *c = &all[from + i];
				low_box(24, 36 + i * 23, 208, 21, c->here ? UI_AMBER : UI_WHITE, UI_INK);
				low_text(32, 43 + i * 23, c->kind, UI_INK, -1);
				if (c->here) strcpy(text, "this one");
				else if (c->days < 2) strcpy(text, c->days < 1 ? "used today" : "used yesterday");
				else sniprintf(text, sizeof(text), "%d days ago", c->days);
				low_text(224 - text_width(text), 43 + i * 23, text, c->here ? UI_INK : UI_BROWN, -1);
			}
			button_draw(&fresh, UI_CREAM);
			if (count > ROWS) button_draw(&more, UI_CREAM);
			button_draw(&back_button, UI_CREAM);
			stale = false;
		}
		idle();
		if (button_hit(&back_button, KEY_B)) return;
		if (count > ROWS && button_hit(&more, 0)) from = from + ROWS < count ? from + ROWS : 0, stale = true;
		if (button_hit(&fresh, 0)) new_code(), stale = true;
		for (int i = 0; i < ROWS && from + i < count && !stale; i++) {
			if (!tapped(24, 36 + i * 23, 208, 21)) continue;
			const Console c = all[from + i];
			char text[200];
			sfx(SFX_CLICK, 200, 128);
			stale = true;
			if (c.here) {
				CHOOSE("This one", "This is the console in front of you. To take it off your account, choose Sign out here on the page before.", "Back");
				continue;
			}
			sniprintf(text, sizeof(text), "%s\nIt will be signed out, and can only come back with your code.", c.kind);
			if (CHOOSE("Unlink it?", text, "No, keep it", "Yes, unlink it") != 1 || !ask("Unlinking it", "/account/unlink?s=%s&n=%d", token, c.number)) continue;
			sfx(SFX_DING, 200, 128);
			if (CHOOSE("Unlinked", "That console is off your account. If somebody else has it, or may know your code, get a new code as well.", "Go on", "Get a new code") == 1) new_code();
		}
	}
}

static void account_page(void) {
	char text[360];
	for (;;) {
		sorry();
		if (!*progress.name) {
			sniprintf(text, sizeof(text), "You are a guest called %s.\nAn account keeps your name, money and level, and gets you friends and a place on the leaderboards. No password, no email.", person_name(progress.guest));
			switch (CHOOSE("You", text, "Make an account", "I have a code", "Another guest name", "Back")) {
			case 0: make_account(); break;
			case 1: bring_account(); break;
			case 2: progress.guest = rnd(); save_write(); break;
			default: return;
			}
			continue;
		}
		sniprintf(text, sizeof(text), "%s, level %d, with $%d. Fed online: %d.\n", progress.name, level_of(progress.xp, NULL, NULL), progress.coins, fed_online);
		switch (CHOOSE("You", text, "Show my code", "My consoles", "Sign out here", "Delete the account", "Back")) {
		case 0: show_code(); break;
		case 1: consoles_page(); break;
		case 2:
			if (CHOOSE("Sign out?", "To come back you will need your code. Have you written it down?", "Sign out", "No, stay") != 0) break;
			if (*token) ask("Signing out", "/account/unlink?s=%s&n=0", token);		// off the list, if the server can be asked
			*trouble = 0;
			drop_account();
			break;
		case 3:
			if (CHOOSE("Delete it?", "Your name, your friends, and everything the server knows about you will be gone for good.", "No, keep it", "Yes, delete it") == 1
				&& ask("Deleting", "/account/delete?s=%s", token)) drop_account();
			break;
		default: return;
		}
	}
}

// ----------------------------------------------------------------- friends
static bool refresh(void) {
	if (!ask("Asking who is in", "/lobby?d=%d%s%s", DEVICE, *token ? "&s=" : "", token)) return false;
	if (understand()) return true;
	strcpy(trouble, "The server made no sense.");
	return false;
}

static int friend_page(Friend f) {			// a facility to go to, or 0
	char text[120];
	if (f.standing == FRIEND_ASKS) {
		sniprintf(text, sizeof(text), "%s would like to be your friend.", f.name);
		int k = CHOOSE("Friends", text, "Yes, please", "No, thank you", "Back");
		if (k == 0) ask("Telling them", "/account/add?s=%s&name=%s", token, f.name);
		if (k == 1) ask("Telling them", "/account/remove?s=%s&name=%s", token, f.name);
		return 0;
	}
	if (f.standing == FRIEND_ASKED) {
		sniprintf(text, sizeof(text), "%s has not answered yet.", f.name);
		if (CHOOSE("Friends", text, "Back", "Never mind them") == 1) ask("Tearing it up", "/account/remove?s=%s&name=%s", token, f.name);
		return 0;
	}
	if (f.room) sniprintf(text, sizeof(text), "%s is in facility %d.", f.name, f.room);
	else sniprintf(text, sizeof(text), "%s is not online.", f.name);
	int k = f.room ? CHOOSE("Friends", text, "Go there too", "Back", "Remove from my friends") : CHOOSE("Friends", text, "Back", "Remove from my friends");
	if (f.room && k == 0) return f.room;
	if (k == (f.room ? 2 : 1)) ask("Saying goodbye", "/account/remove?s=%s&name=%s", token, f.name);
	return 0;
}

static int friends_page(void) {
	static const Button add = {26, 158, 84, 20, "Add a friend"}, more = {114, 158, 58, 20, "More"};
	int from = 0;
	for (bool stale = true;;) {
		if (stale) {
			char text[40];
			sorry();
			if (!refresh() && *trouble) return 0;
			if (!*token) return 0;
			if (from >= friend_count) from = 0;
			clean("Friends");
			if (!friend_count) low_paragraph(26, 60, 204, "Nobody yet. Add a friend by their account name, and tell them yours.", UI_BROWN);
			for (int i = 0; i < ROWS && from + i < friend_count; i++) {
				const Friend *f = &friends[from + i];
				low_box(24, 36 + i * 23, 208, 21, f->standing == FRIEND_ASKS ? UI_AMBER : UI_WHITE, UI_INK);
				low_text(32, 43 + i * 23, f->name, UI_INK, -1);
				if (f->standing == FRIEND_YES && f->room) sniprintf(text, sizeof(text), "in facility %d", f->room);
				else strcpy(text, f->standing == FRIEND_ASKS ? "wants to be friends" : f->standing == FRIEND_ASKED ? "asked" : "away");
				low_text(224 - text_width(text), 43 + i * 23, text, f->room ? UI_GREEN_D : UI_BROWN, -1);
			}
			button_draw(&add, UI_AMBER);
			if (friend_count > ROWS) button_draw(&more, UI_CREAM);
			button_draw(&back_button, UI_CREAM);
			stale = false;
		}
		idle();
		if (button_hit(&back_button, KEY_B)) return 0;
		if (friend_count > ROWS && button_hit(&more, 0)) from = from + ROWS < friend_count ? from + ROWS : 0, stale = true;
		if (button_hit(&add, 0)) {
			char name[NAME_LONGEST + 1] = "";
			if (type_in("Add a friend", "Their account name", name, NAME_LONGEST, false) && ask("Asking them", "/account/add?s=%s&name=%s", token, name)) sfx(SFX_DING, 200, 128);
			stale = true;
		}
		for (int i = 0; i < ROWS && from + i < friend_count && !stale; i++) {
			if (!tapped(24, 36 + i * 23, 208, 21)) continue;
			sfx(SFX_CLICK, 200, 128);
			int room = friend_page(friends[from + i]);
			if (room) return room;
			stale = true;
		}
	}
}

// ---------------------------------------------------------- top feeders
static void scores_page(void) {
	clean("Top feeders");
	low_text(230 - text_width("Things fed to Wega"), 19, "Things fed to Wega", UI_BROWN, -1);
	for (int k = 0; k < 2; k++) {
		const Score *s = scores[k ? SCORES_TODAY : SCORES_EVER];
		int x = 26 + k * 104;
		low_text(x, 36, k ? "Today" : "All time", UI_INK, -1);
		if (!s->fed) low_text(x, 50, "Nobody yet", UI_BROWN, -1);
		for (int i = 0; i < SCORES && s[i].fed; i++) {
			char text[24];
			int y = 48 + i * 10, colour = score_mine(&s[i]) ? UI_RED : UI_INK;
			sniprintf(text, sizeof(text), "%d", i + 1);
			low_text(x, y, text, UI_BROWN, -1);
			low_text(x + 14, y, s[i].name, colour, -1);
			sniprintf(text, sizeof(text), "%lu", (unsigned long)s[i].fed);
			low_text(x + 98 - text_width(text), y, text, colour, -1);
		}
	}
	low_fill(127, 36, 1, 112, UI_RULE);
	if (!*progress.name) low_paragraph(26, 156, 144, "Make an account to get on here.", UI_BROWN);
	button_draw(&back_button, UI_CREAM);
	do idle(); while (!button_hit(&back_button, KEY_B));
}

// ---------------------------------------------------------- the front page
enum { ROOM_BACK = 0, ROOM_YOU = -1, ROOM_FRIENDS = -2, ROOM_AGAIN = -3, ROOM_SCORES = -4 };

static void rooms_draw(void) {
	char text[64];
	clean("Facilities");
	sniprintf(text, sizeof(text), "Level %d   $%d", level_of(progress.xp, NULL, NULL), progress.coins);
	low_text(230 - text_width(text), 19, text, UI_INK, -1);
	low_text(26, 33, notice, UI_BROWN, -1);
	for (int i = 0; i < FACILITIES; i++) {
		int y = 45 + i * 22, w = crowd[i] * 50 / PEOPLE;
		low_box(24, y, 208, 20, crowd[i] < PEOPLE ? UI_WHITE : UI_PAPER, UI_INK);
		sniprintf(text, sizeof(text), "Facility %d", i + 1);
		low_text(32, y + 6, text, UI_INK, -1);
		for (int k = 0; k < friend_count; k++) {	// one friend's name will do
			if (friends[k].standing != FRIEND_YES || friends[k].room != i + 1) continue;
			low_text(90, y + 6, friends[k].name, UI_GREEN_D, -1);
			break;
		}
		low_fill(144, y + 7, 50, 7, UI_RULE);
		low_fill(144, y + 7, w, 7, crowd[i] < PEOPLE ? UI_GREEN_D : UI_RED_D);
		sniprintf(text, sizeof(text), "%d/%d", crowd[i], PEOPLE);
		low_text(228 - text_width(text), y + 6, text, UI_INK, -1);
	}
}

static int rooms_page(void) {
	char mail[24];
	int asks = 0, have = -1;
	for (int i = 0; i < friend_count; i++) asks += friends[i].standing == FRIEND_ASKS;
	const Button you = {24, 158, 62, 20, *progress.name ? progress.name : "Guest"}, them = {88, 158, 58, 20, mail}, best = {148, 158, 42, 20, "Top 10"}, back = {192, 158, 40, 20, "Back"};
	strcpy(mail, "Friends");
	if (asks) sniprintf(mail, sizeof(mail), "Friends %d", asks);
	rooms_draw();
	button_draw(&you, UI_CREAM);
	button_draw(&them, asks ? UI_AMBER : UI_CREAM);
	button_draw(&best, UI_CREAM);
	button_draw(&back, UI_CREAM);
	for (int t = 1;; t++) {
		idle();
		// Counts change while you are looking.
		if (t % REFRESH == 0 && have < 0) {
			char path[64];
			sniprintf(path, sizeof(path), "/lobby?d=%d%s%s", DEVICE, *token ? "&s=" : "", token);
			net_call(path, false);
			have = 0;
		}
		if (have >= 0 && take_page(&have)) {
			net_hang_up();
			have = -1;
			if (understand()) return ROOM_AGAIN;
		} else if (have >= 0 && net_step() == NET_FAILED) have = -1;
		int go = button_hit(&back, KEY_B) ? ROOM_BACK : button_hit(&best, 0) ? ROOM_SCORES : button_hit(&you, 0) ? ROOM_YOU : button_hit(&them, 0) ? ROOM_FRIENDS : ROOM_AGAIN;
		for (int i = 0; i < FACILITIES; i++) if (tapped(24, 45 + i * 22, 208, 20)) sfx(SFX_CLICK, 200, 128), go = i + 1;
#ifdef AUTOPLAY
		if (t > 60) go = 1;
#endif
		if (go == ROOM_AGAIN) continue;
		if (have >= 0) net_hang_up();
		return go;
	}
}

#ifndef PORT
// --------------------------------------------------------------- the Wi-Fi
#define SPOTS 32
#define SPOT_ROWS 5
#define LOOK_TIME (20 * SECOND)

// A keyboard with everything a password can have on it.
enum { KEY_RUB = 1, KEY_BIG, KEY_SIGNS, KEY_SPACE };
static bool type_password(const char *name, char *text, int most) {
	static const char *const rows[2][4] = {{"1234567890", "qwertyuiop", "asdfghjkl\1", "\2zxcvbnm\3\4"}, {"!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>/\1", "`~?\3\4"}};
	const Button ok = {112, 158, 60, 20, "Join"};
	bool big = false, signs = false, stale = true;
	int have = strlen(text);
	for (;;) {
		if (stale) {
			char shown[40];
			const char *from = text;
			clean("Wi-Fi password");
			sniprintf(shown, sizeof(shown), "for %s", name);
			while (text_width(shown) > 200) shown[strlen(shown) - 1] = 0;
			low_text(26, 34, shown, UI_BROWN, -1);
			low_box(28, 46, 199, 18, UI_WHITE, UI_INK);
			while (text_width(from) > 180) from++;		// the end of it is what you are typing
			low_text(34, 51, from, UI_INK, -1);
			if (have < most) low_text(35 + text_width(from), 51, "_", UI_AMBER, -1);
			for (int r = 0; r < 4; r++)
				for (int c = 0; rows[signs][r][c]; c++) {
					char k = rows[signs][r][c], label[4] = {big ? toupper(k) : k};
					if (k < 5) strcpy(label, k == KEY_RUB ? "<-" : k == KEY_BIG ? big ? "aa" : "AA" : k == KEY_SIGNS ? signs ? "ab" : "#?" : "__");
					low_box(28 + c * 20, 69 + r * 21, 19, 20, k < 5 ? UI_CREAM : UI_WHITE, UI_INK);
					low_text_centre(38 + c * 20, 75 + r * 21, label, UI_INK, -1);
				}
			button_draw(&ok, UI_AMBER);
			button_draw(&back_button, UI_CREAM);
			stale = false;
		}
		idle();
		if (button_hit(&back_button, KEY_B)) return false;
		if (have && button_hit(&ok, KEY_START)) return true;
		if (!pen.down || pen.x < 28 || pen.y < 69) continue;
		int r = (pen.y - 69) / 21, c = (pen.x - 28) / 20;
		if (r > 3 || c >= (int)strlen(rows[signs][r])) continue;
		char k = rows[signs][r][c];
		sfx(SFX_CLICK, 160, 128);
		stale = true;
		if (k == KEY_RUB) {
			if (have) text[--have] = 0;
		} else if (k == KEY_BIG) big = !big;
		else if (k == KEY_SIGNS) signs = !signs;
		else if (have < most) text[have++] = k == KEY_SPACE ? ' ' : big ? toupper(k) : k, text[have] = 0;
	}
}

static bool waiting(const char *title, const char *words, int t) {	// false if you would rather not
	if (!t) {
		clean(title);
		low_text_centre(128, 80, words, UI_INK, -1);
		button_draw(&back_button, UI_CREAM);
	}
	idle();
	if (t % 20 == 0) {
		low_clear(100, 96, 60, 10);
		low_text(112, 96, &"... ... ..."[t / 20 % 4], UI_INK, -1);
	}
	return !button_hit(&back_button, KEY_B);
}

static void spots_draw(const Spot *spots, int count, int from, int at) {
	clean("Wi-Fi setup");
	if (!count) low_paragraph(26, 70, 204, "There are no networks in reach. Go closer to the router and look again.", UI_INK);
	for (int r = 0; r < SPOT_ROWS && from + r <= count; r++) {
		if (from + r == count) {
			low_box(24, 34 + r * 24, 208, 23, count == at ? UI_AMBER : UI_CREAM, UI_INK);
			low_text(30, 37 + r * 24, count ? "None of these?" : "No luck?", UI_INK, -1);
			low_text(30, 46 + r * 24, "Go through a Wii or a computer", UI_BROWN, -1);
			break;
		}
		const Spot *s = &spots[from + r];
		int y = 34 + r * 24;
		bool can = s->lock < 2;
		char name[34];
		strcpy(name, s->name);
		while (text_width(name) > 150) name[strlen(name) - 1] = 0;
		low_box(24, y, 208, 23, from + r == at ? UI_AMBER : UI_CREAM, UI_INK);
		low_text(30, y + 3, name, can ? UI_INK : UI_GREY, -1);
		low_text(30, y + 12, !can ? "Too new for a DS" : !strcmp(s->name, ASSISTANT) ? "DS-WiFi-Assistant" : s->lock ? "Needs its password" : "Open to everyone", can ? UI_BROWN : UI_GREY, -1);
		for (int b = 0; b < 4; b++) low_fill(204 + b * 6, y + 15 - b * 3, 4, 3 + b * 3, b <= s->bars ? can ? UI_GREEN_D : UI_GREY : UI_RULE);
	}
}

enum { JOINED, LOOK_ON, STAY };

// Which step of joining it is at, so that somebody whose DS stops at one can say which.
static void join_words(int y, bool first) {
	static const char *const words[4] = {"Looking for it", "Found it", "Asking to be let in", "Getting an address"};
	static int shown;
	int step = link_step(NULL);
	if (!first && step == shown) return;
	shown = step;
	low_clear(40, y, 176, 10);
	low_text_centre(128, y, words[step], UI_BROWN, -1);
}

#define WII_FULL "The Wii has no place left. Earlier tries still hold them. Press HOME on the Wii, start DS-WiFi-Assistant again, then try again."
static const char *join_code(const char *words) {
	static char text[256];
	int why, step = link_step(&why);
	sniprintf(text, sizeof(text), "%s (Code %d-%d-%d)", words, step, why, link_times());
	return text;
}
static bool turned_away(void) {			// it did answer, and the answer was no
	int why, step = link_step(&why);
	return step == 2 && why > 1 && why != 16;
}

static int join_spot(int which, const Spot *s) {
	static char key[65];
	*key = 0;
	for (bool more = true; more;) {
		if (s->lock && !type_password(s->name, key, 64)) break;
		waiting("Wi-Fi setup", "Joining", 0);
		bool begun = link_join(which, key);
		if (!begun && s->lock) {
			sfx(SFX_ALARM, 90, 128);
			more = CHOOSE("Hm.", "That can't be the password. With WEP it has 5 or 13 letters and numbers, or 10 or 26 if they are only 0-9 and A-F.", "Type it again", "Back") == 0;
			continue;
		}
		int joined = 0;
		for (int t = 0; begun && !joined && t < JOIN_TIME; t++) {
			if (!waiting("Wi-Fi setup", "Joining", t)) break;
			join_words(112, !t);
			joined = link_joined();
			if (joined < 0 && t < 120) joined = 0;		// it takes a moment to get going
		}
		if (joined == 1) {
			memset(key, 0, sizeof(key));
			link_remember();
			sfx(SFX_BLIPS, 220, 128);
			CHOOSE("Joined", !can_save ? "That worked. There is nowhere to save it, so it has to be set up again next time." : !strcmp(s->name, ASSISTANT) ? "That worked. Leave DS-WiFi-Assistant running while you play. This console looks for it by itself from now on." : "That worked. This console will use this network from now on.", "Go on");
			return JOINED;
		}
		link_end();
		sfx(SFX_ALARM, 90, 128);
		if (s->lock) more = CHOOSE("It didn't let us in", join_code("The password may be wrong, or the router too far away."), "Type it again", "Back") == 0;
		else if (!strcmp(s->name, ASSISTANT)) more = CHOOSE("No luck with the Wii", join_code(link_reached() ? "The Wii let this DS in but gave it no address. Press HOME there and start DS-WiFi-Assistant again." : link_wii_full() ? WII_FULL : turned_away() ? "The Wii heard this DS but turned it away. Please tell us this code on the game's itch.io page." : "It is on the air but doesn't answer. Press HOME on the Wii, start DS-WiFi-Assistant again, and put the DS next to it."), "Try again", "Back") == 0;
		else more = CHOOSE("It didn't let us in", join_code(link_reached() ? "The network let this DS in but gave it no address. It may help to start the router again." : "This DS asked eight times. The router may be too far away, or only let in what it knows. If Nintendo WFC Setup in an online DS game works, Feed Wega uses that too."), "Try again", "Back") == 0;
		if (!more) return LOOK_ON;
	}
	memset(key, 0, sizeof(key));
	return STAY;
}

// For whoever has only networks a DS is too old for: DS-WiFi-Assistant makes one it can join.
static bool assistant_page(void) {
	static Spot found[2];
	for (;;) {
		clean("Through a Wii");
		low_paragraph(26, 36, 204, "A Wii with a LAN adapter can bring this DS online.\n1. On the Wii, get DS-WiFi-Assistant from github.com/quatric and start it.\n2. Leave it running, close to the DS.\n3. Wait here. The DS finds it by itself.\nIt also runs on a Mac or a Raspberry Pi.", UI_INK);
		low_text(26, 142, "Looking for " ASSISTANT, UI_BROWN, -1);
		button_draw(&back_button, UI_CREAM);
		link_look(true);
		for (int t = 0, count;; t++) {
			idle();
			if (t % 20 == 0) {
				low_clear(28 + text_width("Looking for " ASSISTANT), 142, 30, 10);
				low_text(28 + text_width("Looking for " ASSISTANT), 142, &"... ... ..."[t / 20 % 4], UI_BROWN, -1);
			}
			if (button_hit(&back_button, KEY_B)) return false;
			if ((count = link_found(found, 1)) < 0) continue;
			if (count && !strcmp(found[0].name, ASSISTANT) && found[0].lock < 2) break;
			link_look(true);
		}
		if (join_spot(0, &found[0]) == JOINED) return true;
	}
}

bool wifi_page(void) {
	static Spot spots[SPOTS];
	const Button again = {26, 158, 84, 20, "Look again"}, down = {114, 158, 58, 20, "More"};
	for (;;) {
		int count = -1, from = 0, at = 0;
		link_look(false);
		for (int t = 0; count < 0 && t < LOOK_TIME; t++) {
			if (!waiting("Wi-Fi setup", "Looking for networks", t)) return false;
			count = link_found(spots, SPOTS);
		}
		if (count < 0) count = 0;
		const int rows = count + 1;			// the last one is the way through a Wii
		for (bool stale = true, look = false; !look;) {
			if (stale) {
				spots_draw(spots, count, from, at);
				button_draw(&again, UI_CREAM);
				if (rows > SPOT_ROWS) button_draw(&down, UI_CREAM);
				button_draw(&back_button, UI_CREAM);
				stale = false;
			}
			idle();
			if (button_hit(&back_button, KEY_B)) return false;
			if (button_hit(&again, KEY_Y)) look = true;
			int go = -1, was = at;
			if (rows > SPOT_ROWS && button_hit(&down, KEY_X)) at = from + SPOT_ROWS < rows ? from + SPOT_ROWS : 0, from = at;
			at = clampi(at + !!(pen.pressed & KEY_DOWN) - !!(pen.pressed & KEY_UP), 0, rows - 1);
			from = clampi(from, at - SPOT_ROWS + 1, at);
			stale |= at != was;
			if (pen.pressed & KEY_A) go = at;
			for (int r = 0; r < SPOT_ROWS && from + r < rows; r++) if (tapped(24, 34 + r * 24, 208, 23)) go = at = from + r;
			if (go < 0) continue;
			stale = true;
			sfx(SFX_CLICK, 200, 128);
			bool through = go == count;
			if (!through && spots[go].lock == 2) {
				through = CHOOSE("Too new for a DS", "This network uses WPA. A DS only knows open networks and WEP. An open guest network on your router works, or a Wii in between.", "Use a Wii", "Back") == 0;
				if (!through) continue;
			}
			if (through) {
				if (assistant_page()) return true;
				look = true;
				continue;
			}
			int how = join_spot(go, &spots[go]);
			if (how == JOINED) return true;
			look = how == LOOK_ON;
		}
	}
}
#endif

static bool join_wifi(void) {
	if (net_joined() == 1) return true;
	for (;;) {
		bool can = net_begin();
		clean("Online");
		low_text_centre(128, 80, "Joining your Wi-Fi", UI_INK, -1);
		button_draw(&back_button, UI_CREAM);
#ifndef PORT
		const bool ours = link_sets_up();
		const Button setup = {26, 158, 96, 20, "Wi-Fi setup"};
		if (ours) button_draw(&setup, UI_CREAM);
#endif
		for (int t = 0; can && t < JOIN_TIME; t++) {
			idle();
			if (t % 20 == 0) {
				low_clear(100, 96, 60, 10);
				low_text(112, 96, &"... ... ..."[t / 20 % 4], UI_INK, -1);
			}
			int joined = net_joined();
#ifndef PORT
			join_words(112, !t);
#endif
			if (joined == 1) return true;
			if (joined < 0 && t > 120) break;
			if (button_hit(&back_button, KEY_B)) return false;
#ifndef PORT
			if (ours && button_hit(&setup, KEY_SELECT)) {
				if (wifi_page()) return true;
				break;
			}
#endif
		}
#ifdef PORT
		if (CHOOSE("No Wi-Fi", "This console is not online. Set up a connection in its own settings, and stand near the router.", "Try again", "Back")) return false;
#else
		if (!ours) {
			if (CHOOSE("No Wi-Fi", "This console is not online. Set up a connection in its System Settings, under Internet, and stand near the router.", "Try again", "Back")) return false;
			continue;
		}
		int then = CHOOSE("No Wi-Fi", link_wii_full() ? join_code(WII_FULL) : link_step(NULL) ? join_code("The network this DS knows is here, but it did not get on it. You can try again or choose another one.")
			: link_wants_wii() ? "This DS is set up for " ASSISTANT ", and that is not on the air. Start DS-WiFi-Assistant on the Wii and leave it running, or choose another network." : "This DS has not joined any Wi-Fi. Choose a network here. Or set it up in any online DS game (Nintendo WFC Setup): Feed Wega uses that too.", "Set up Wi-Fi", "Try again", "Back");
		if (then == 0 && wifi_page()) return true;
		if (then < 0 || then == 2) return false;
#endif
	}
}

#ifdef PORT
#define EARS_TIP "Drop food on the end of his tongue, and never step on it."
#else
#define EARS_TIP "Hold X to talk to people near you. Y shouts."
#endif

static bool walk_in(int facility) {
	static const char *const tips[] = {
		EARS_TIP, "Never say your real name or where you live.", "Somebody mean? Press START to mute or report them.",
		"Side rooms are safe when Wega attacks.", "The lift by his pit goes to the cafe upstairs.", "Be kind. Everyone here is a real person.",
	};
	char title[24];
	sniprintf(title, sizeof(title), "Facility %d", facility);
	clean(title);
	low_text_centre(128, 76, "Knocking on the door", UI_INK, -1);
	low_text_centre(128, 112, tips[rnd_to(6)], UI_BROWN, -1);
	button_draw(&back_button, UI_CREAM);
	online_enter(facility, token);
	for (;;) {
		idle();
		int in = online_waiting();
		if (in > 0) return true;
		if (in < 0) {
			strlcpy(trouble, online_why(), sizeof(trouble));
			return false;
		}
		if (button_hit(&back_button, KEY_B)) return false;
	}
}

static void play(int facility) {
	if (walk_in(facility)) {
		fade_out();
		online = true;
		on_shift = true;
		if (shift_play() == SHIFT_LOST) strlcpy(trouble, online_why() ? online_why() : "", sizeof(trouble));
		on_shift = false;
		online = false;
		set_stage(PIC_BOARD, TUNE_SHOP);
	}
	online_leave();
	char keep[sizeof(trouble)];
	strcpy(keep, trouble);
	lobby_keep();
	if (*keep) strcpy(trouble, keep);
}

void lobby(void) {
	set_stage(PIC_BOARD, TUNE_SHOP);
	*token = *trouble = 0;
	if (!progress.guest) progress.guest = rnd() | 1;
	bool in = join_wifi();
	if (in && *progress.name && !prove("LOGIN", "login", progress.name, progress.secret)) sorry();
	for (bool stale = true; in;) {
		sorry();
		if (stale && !refresh()) {
			if (CHOOSE("No answer", *trouble ? trouble : "The server was not asked.", "Try again", "Back")) break;
			*trouble = 0;
			continue;
		}
		stale = false;
		if (server_version > GAME_VERSION && patch_size) {		// everybody online has the same game
			patch_run(server_version, patch_size, label, news);
			break;
		}
		int go = rooms_page();
		if (go == ROOM_BACK) break;
		if (go == ROOM_YOU) account_page(), stale = true;
		if (go == ROOM_SCORES) scores_page(), stale = true;
		if (go == ROOM_FRIENDS) {
			if (!*token && CHOOSE("Friends", "You need an account to have friends. It needs no password and no email.", "Make an account", "Back") == 0) make_account();
			go = *token ? friends_page() : 0;
			stale = true;
		}
		if (go > 0) play(go), stale = true;
	}
	net_end();
	fade_out();
}

// -------------------------------------------------------------- feedback
#define WORDS 120
#define KEYS_TOP 78
static bool write_words(char *text) {			// like type_in, for a few lines
	static const char *const rows[4] = {"1234567890", "qwertyuiop", "asdfghjkl<", "zxcvbnm,.?"};
	const Button space = {26, 158, 66, 20, "Space"}, ok = {96, 158, 76, 20, "Send"};
	int have = strlen(text);
	for (bool stale = true;;) {
		if (stale) {
			char shown[WORDS + 2];
			clean("Feedback");
			sniprintf(shown, sizeof(shown), "%d left", WORDS - have);
			low_text(230 - text_width(shown), 19, shown, UI_BROWN, -1);
			low_box(24, 33, 208, 43, UI_WHITE, UI_INK);
			sniprintf(shown, sizeof(shown), "%s%s", text, have < WORDS ? "_" : "");
			low_paragraph(28, 36, 200, shown, UI_INK);
			for (int r = 0; r < 4; r++) for (int c = 0; c < 10; c++) {
				char label[4] = {rows[r][c]};
				if (*label == '<') strcpy(label, "<-");
				low_box(28 + c * 20, KEYS_TOP + r * 19, 19, 18, *label == '<' ? UI_CREAM : UI_WHITE, UI_INK);
				low_text_centre(38 + c * 20, KEYS_TOP + 5 + r * 19, label, UI_INK, -1);
			}
			button_draw(&space, UI_CREAM);
			button_draw(&ok, have >= 3 ? UI_AMBER : UI_CREAM);
			button_draw(&back_button, UI_CREAM);
			stale = false;
		}
		idle();
		if (button_hit(&back_button, KEY_B)) return false;
		if (have >= 3 && button_hit(&ok, KEY_START)) return true;
		char k = button_hit(&space, KEY_SELECT) ? ' ' : 0;
		if (!k && pen.down && pen.x >= 28 && pen.x < 228 && pen.y >= KEYS_TOP && pen.y < KEYS_TOP + 76) k = rows[(pen.y - KEYS_TOP) / 19][(pen.x - 28) / 20], sfx(SFX_CLICK, 160, 128);
		if (!k) continue;
		stale = true;
		const bool begins = !have || (have > 1 && text[have - 1] == ' ' && strchr(".?", text[have - 2]));	// a new sentence
		if (k == '<') have = maxi(have - 1, 0);
		else if (have < WORDS && !(k == ' ' && (!have || text[have - 1] == ' '))) text[have++] = begins ? toupper(k) : k;
		text[have] = 0;
	}
}

void feedback_page(void) {
	static const char *const kinds[] = {"An idea", "Something is broken", "I like it", "Something else"};
	static char words[WORDS + 1];			// kept until it was sent
	set_stage(PIC_BOARD, TUNE_SHOP);
	*token = *trouble = 0;
	const char *choices[5] = {kinds[0], kinds[1], kinds[2], kinds[3], "Back"};
	int kind = choose("Feedback", "Tell whoever makes Feed Wega what you think. Leave out your real name.", 5, choices);
	if (kind >= 0 && kind < 4 && write_words(words) && join_wifi()) {
		char sent[WORDS * 3 + 1], *to = sent;
		for (const char *from = words; *from; from++) {
			if (*from == '?') strcpy(to, "%3F"), to += 3;
			else *to++ = *from == ' ' ? '+' : *from;
		}
		*to = 0;
		if (ask("Sending it", "/account/feedback?d=%d&v=%d&k=%d&t=%s", DEVICE, GAME_VERSION, kind, sent)) {
			*words = 0;
			sfx(SFX_BLIPS, 220, 128);
			CHOOSE("Thank you!", "Your feedback was sent, and it will be read.", "Back");
		} else sorry();
	}
	net_end();
	fade_out();
}

void update_check(void) {			// from the title
	char text[96];
	set_stage(PIC_BOARD, TUNE_SHOP);
	*token = *trouble = 0;
	if (join_wifi()) {
		if (!refresh()) CHOOSE("No answer", *trouble ? trouble : "The server was not asked.", "Back");
		else if (server_version > GAME_VERSION && patch_size) patch_run(server_version, patch_size, label, news);
		else {
			sniprintf(text, sizeof(text), "You have the newest version of Feed Wega: version %s.", VERSION_NAME);
			CHOOSE("Up to date", text, "Back");
		}
		*trouble = 0;
	}
	net_end();
	fade_out();
}

#if defined PORT && HD_PARTS
void hd_page(void) {				// from the settings
	char text[200];
	int size = 0;
	for (int i = 0; i < HD_PARTS; i++) size += hd_sizes[i] / 1000000 + 1;
	set_stage(PIC_BOARD, TUNE_SHOP);
	if (pack_here()) {
		sniprintf(text, sizeof(text), "They are installed, and take up %d MB on the SD card. Without them the game uses its own, plainer files.", size);
		if (CHOOSE("HD visuals and audio", text, "Keep them", "Remove them") == 1) {
			pack_remove();
			CHOOSE("HD visuals and audio", "They are gone. If the game was using them, turn it off and on again now.", "Turn it off");
			exit(0);
		}
	} else if (hw_card_free() < size + 20) {
		sniprintf(text, sizeof(text), "They take up %d MB, and there is not enough room on the SD card. There are %d MB free.", size, hw_card_free());
		CHOOSE("HD visuals and audio", text, "Back");
	} else {
		sniprintf(text, sizeof(text), "%s and sound that is not squeezed. They take up %d MB on the SD card and some minutes to get.", hw_fast ? "Finer models, sharper pictures," : "Sharper pictures", size);
		if (CHOOSE("HD visuals and audio", text, "Install", "Not now") == 0 && join_wifi()) hd_run();
		net_end();
	}
	fade_out();
}
#endif
