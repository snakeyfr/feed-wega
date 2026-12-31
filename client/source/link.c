// The console's own wireless. Everything else goes through net.c.
#include "net.h"
#include "save.h"
#include <dswifi9.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <ctype.h>
#include <wfc.h>
#include <calico/nds/pm.h>
#include <calico/nds/wlmgr.h>

// What Nintendo's own setup keeps in the console is used just as it stands, address and all, the
// way the library does it: that works where our own way of asking does not. The network set up in
// the game comes before it, unless the last time it was the console's that worked.
#define KNOWN_FILE "feed_wega.net"
#define KNOWN_MAGIC 0x31544E46			// "FNT1"

typedef struct { u32 magic; u16 size; u8 lock, how; char name[WLAN_MAX_SSID_LEN]; WlanAuthData auth; } Known;	// how: HOW_ bits; for WPA not the password, only what is worked out from it

enum { HOW_FIXED = 1, HOW_LATER = 2 };		// with an address of our own; the console's own settings go first
static bool ready;
static int tries, waited;			// how many are left, and how long it has been at the same point
static bool named, fixed, reached;		// named: let the library find it by name; fixed: with an address of our own; reached: it let us in
#define TRIES 8
#define ADDRESS_TIME (7 * 60)			// frames
static Known known, trying, console;		// not on the stack: the other processor reads them; console: DS-Online, if it was set up in the console's own settings
static const Known *target;			// the one of those it goes for
static bool any_channel;			// the network doesn't say which it is on
static bool looked, by_hand;			// looked: for the file; by_hand: somebody chose this one just now
static enum { LINK_OFF, LINK_WANTS_LOOK, LINK_LOOKING, LINK_OWN, LINK_CONSOLE } phase;
static WlanBssDesc spots[WLAN_MAX_BSS_ENTRIES], chosen;
static int spot_count;
static const WlanBssScanFilter everything = {.channel_mask = UINT32_MAX, .target_bssid = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}};

// DS-WiFi-Assistant makes a network a DS can join, but some versions of it don't say its name. So
// it is asked for by name, and now and then one without a name is taken to be it.
#define WII_ADDRESS (192 | 168 << 8 | 88 << 16 | 1 << 24)	// what a Wii that runs it calls itself
#define ASSISTANT_SIZE ((int)sizeof(ASSISTANT) - 1)
static const WlanBssScanFilter only_assistant = {.channel_mask = UINT32_MAX, .target_bssid = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, .target_ssid_len = ASSISTANT_SIZE, .target_ssid = ASSISTANT};
static bool assistant;
static int looks;

static bool is_assistant(const char *name, int size) {	// some versions fill the name up with zeros
	if (size < ASSISTANT_SIZE || memcmp(name, ASSISTANT, ASSISTANT_SIZE)) return false;
	for (int i = ASSISTANT_SIZE; i < size; i++) if (name[i]) return false;
	return true;
}
static bool by_name(void) { return assistant && looks % 4 != 3; }

// Asks the console and not the mode it is in: a DSi or 3DS in DS mode is still not a DS. Theirs is
// another make of chip, with half the room on it, and it says so itself as well.
#define DS_CHIP (0x3FE00 >> 3)
MK_NOINLINE bool link_sets_up(void) {
	int make = g_envExtraInfo->nvram_console_type;
	return !isDSiMode() && g_envExtraInfo->nvram_offset_div8 >= DS_CHIP && (!make || make == 0xFF || make == EnvConsoleType_DSLite || make == EnvConsoleType_iQueDS || make == EnvConsoleType_iQueDSLite);
}

static bool wake(void) {
	if (!ready) ready = Wifi_InitDefault(false);
	return ready;
}

// The library keeps to itself why it was turned away, so this listens in on what the other processor
// tells it (the Makefile has the linker send its call here).
static WlMgrEventFn library;
static volatile int why_not;			// 0: heard nothing more of it, 1 and 16: no answer, otherwise what the network said
static int step;				// 1: found it, 2: asked to be let in, 3: let in
static volatile int let_in;			// how many times since the game was started
static void listen_in(void *user, WlMgrEvent event, uptr a, uptr b) {
	if (event == WlMgrEvent_Disconnected) why_not = a;
	else if (event == WlMgrEvent_NewState && a == WlMgrState_Associated) let_in++;
	library(user, event, a, b);
}
void __real_wlmgrSetEventHandler(WlMgrEventFn cb, void *user);
void __wrap_wlmgrSetEventHandler(WlMgrEventFn cb, void *user) {
	library = cb;
	__real_wlmgrSetEventHandler(cb ? listen_in : NULL, user);
}

// A Wii that runs the assistant turns away (with a 10) who doesn't say that they can do with a short
// preamble, which a DS can. The library only says so if the network did, so it is said here (the
// Makefile has the linker send the library's call here too), and to any router that turned it away
// for that: they say 19, or 10 for anything they miss.
#define SHORT_PREAMBLE (1 << 5)
void __real_wlmgrAssociate(const WlanBssDesc *to, const WlanAuthData *auth);
void __wrap_wlmgrAssociate(const WlanBssDesc *to, const WlanAuthData *auth) {
	if (is_assistant(to->ssid, to->ssid_len) || why_not == 19 || why_not == 10) ((WlanBssDesc *)to)->ieee_caps |= SHORT_PREAMBLE;
	__real_wlmgrAssociate(to, auth);
}

// Nintendo's chip has a list of places, four for the assistant, and says 19 when none is left. A place
// does not seem to come free when the DS hangs up, only when the assistant is started again. So the DS
// takes as few as it can: with an address of its own from the start, as waiting for one and asking
// again takes two, and it stays on between two games.
#define NO_PLACE 19
MK_NOINLINE bool link_wii_full(void) { return why_not == NO_PLACE && step == 2 && is_assistant(chosen.ssid, chosen.ssid_len); }
MK_NOINLINE int link_times(void) { return let_in; }

MK_NOINLINE int link_step(int *why) {
	if (why) *why = why_not;
	return step;
}

// None at all is a kind that the library does not know, and not an open network.
static int best_lock(const WlanBssDesc *b) { return b->auth_mask ? 31 - __builtin_clz(b->auth_mask) : WlanBssAuthType_WPA2_PSK_AES; }

static bool look_step(void) {			// true once spots is filled
	unsigned n = 0;
	if (phase == LINK_WANTS_LOOK && wfcGetStatus() == WfcStatus_Disconnected && wfcBeginScan(by_name() ? &only_assistant : &everything)) phase = LINK_LOOKING;	// it may still be hanging up
	else if (phase == LINK_LOOKING) {
		const WlanBssDesc *list = wfcGetScanBssList(&n);
		if (!list) {
			if (wfcGetStatus() == WfcStatus_Disconnected) phase = LINK_WANTS_LOOK;
			return false;
		}
		spot_count = 0, looks++;
		WlanBssDesc nameless = {0};
		for (unsigned i = 0; i < n && i < WLAN_MAX_BSS_ENTRIES; i++) {	// each name once, the strongest first
			const WlanBssDesc *b = &list[i];
			if (b->ssid_len > WLAN_MAX_SSID_LEN) continue;
			if (!b->ssid_len || !b->ssid[0]) {
				if (best_lock(b) < WlanBssAuthType_WPA_PSK_TKIP && (!nameless.channel || b->rssi > nameless.rssi)) nameless = *b;
				continue;
			}
			int at = 0;
			while (at < spot_count && !(spots[at].ssid_len == b->ssid_len && !memcmp(spots[at].ssid, b->ssid, b->ssid_len))) at++;
			if (at < spot_count && spots[at].rssi >= b->rssi) continue;
			if (at == spot_count) spot_count++;
			for (; at && spots[at - 1].rssi < b->rssi; at--) spots[at] = spots[at - 1];
			spots[at] = *b;
		}
		for (int i = 0; i < spot_count; i++) {
			if (!is_assistant(spots[i].ssid, spots[i].ssid_len)) continue;
			WlanBssDesc it = spots[i];
			for (; i; i--) spots[i] = spots[i - 1];
			spots[0] = it, nameless.channel = 0;
			break;
		}
		if (assistant && nameless.channel) {
			for (int i = mini(spot_count++, WLAN_MAX_BSS_ENTRIES - 1); i; i--) spots[i] = spots[i - 1];
			spot_count = mini(spot_count, WLAN_MAX_BSS_ENTRIES);
			nameless.ssid_len = ASSISTANT_SIZE;
			memcpy(nameless.ssid, ASSISTANT, ASSISTANT_SIZE);
			spots[0] = nameless;
		}
		return true;
	}
	return false;
}

// Two ways to be let in, one after the other. The library's own, as with what Nintendo's setup keeps:
// it looks for the name by itself and asks every router that has it. And ours, which goes for the one
// that was seen: for those that don't say their name.
static const Known *with;
static bool to_wii(void) { return !with->lock && is_assistant(chosen.ssid, chosen.ssid_len); }
static bool connect_now(void) {
	static const u8 usual[3] = {1, 6, 11};
	waited = 0, step = maxi(step, 2);
	if (to_wii() && !reached) fixed = tries % 4 != 2;	// the other way as well, for one that wants to give the address itself
	if (any_channel) chosen.channel = usual[tries % 3];
	const bool too_new = with->lock > WlanBssAuthType_WEP_128;
	if (too_new || (!named && !fixed && tries % 2 == 0)) return wfcBeginConnect(&chosen, with->lock ? &with->auth : NULL);
	static WfcConnSlot slot;
	memset(&slot, 0, sizeof(slot));
	memcpy(slot.ssid, chosen.ssid, slot.ssid_len = chosen.ssid_len);
	slot.wep_mode = with->lock;
	memcpy(slot.wep_keys[0], with->auth.wep_key, with->lock == WlanBssAuthType_WEP_40 ? WLAN_WEP_40_LEN : with->lock == WlanBssAuthType_WEP_104 ? WLAN_WEP_104_LEN : with->lock ? WLAN_WEP_128_LEN : 0);
	if (fixed) {				// 192.168.88.100 to 199
		slot.ipv4_addr = 192 | 168 << 8 | 88 << 16 | (u32)(100 + g_envExtraInfo->wlmgr_macaddr[5] % 100) << 24;
		slot.ipv4_gateway = slot.ipv4_dns[0] = WII_ADDRESS;
		slot.ipv4_subnet = 24;
	}
	wfcClearConnSlots();
	return wfcLoadSlot(&slot) && wfcBeginAutoConnect();
}

static bool connect_to(const WlanBssDesc *to, const Known *how) {
	chosen = *to, with = how;
	chosen.auth_type = how->lock;
	any_channel = !chosen.channel;
	named = reached = false, fixed = how->how & HOW_FIXED;
	tries = TRIES - 1, step = 1, why_not = 0;
	if (!connect_now()) return false;
	phase = LINK_OWN;
	return true;
}

// The library asks to be let in once, and one word lost on the way would be the end of it. So this
// asks again; and as the Wii shouts the address it gives to everyone at once, which a DS can miss,
// and always makes the same network, the DS then takes an address there by itself.
static bool on_its_way(void) {			// false once there is no more to try
	WfcStatus s = wfcGetStatus();
	const bool wii = to_wii();
	if (wlmgrGetState() == WlMgrState_Associated) {		// after one try without an address the library says "acquiring" too early
		reached = true, step = 3;
		if (wii && !fixed && ++waited > ADDRESS_TIME) fixed = true, waited = 0, tries = maxi(tries, 4), Wifi_DisconnectAP();
		return true;
	}
	if (s != WfcStatus_Disconnected) return true;
	if (!tries || (wii && why_not == NO_PLACE && tries < TRIES - 1)) return false;	// asking on is no use then
	if (++waited < 20) return true;
	tries--;
	if (wii && tries == TRIES / 2 - 1 && !fixed) named = true;	// perhaps it was the wrong one, or has moved
	connect_now();
	return true;
}

MK_NOINLINE bool link_reached(void) { return reached; }
MK_NOINLINE bool link_wants_wii(void) { return target && is_assistant(target->name, target->size); }
MK_NOINLINE bool link_in_fours(void) {
	if (!ready) return false;
	struct in_addr gate;
	wfcGetIPConfig(&gate, NULL, NULL, NULL);
	return gate.s_addr == WII_ADDRESS;
}

// The assistant's own steps have you type DS-Online into the console's settings. If the library gets
// nowhere with that it is taken from there, and gets the same patience as one chosen here.
static void read_console(void) {
	static WfcConnSlot slot ALIGN(32);
	console.magic = 0;
	for (int i = 0; i < 3; i++) {
		if (!pmReadNvram(&slot, g_envExtraInfo->nvram_offset_div8 * 8 - (4 - i) * sizeof(slot), sizeof(slot))) continue;
		if (slot.conn_type != WfcConnType_WepNormal || slot.wep_mode != WfcWepMode_Open || svcGetCRC16(0, &slot, offsetof(WfcConnSlot, crc16)) != slot.crc16) continue;
		if (is_assistant(slot.ssid, strnlen(slot.ssid, sizeof(slot.ssid)))) console = (Known){.magic = KNOWN_MAGIC, .size = ASSISTANT_SIZE, .name = ASSISTANT};
	}
}

static int console_tries;
#define CONSOLE_TRIES 3
#define CONSOLE_ADDRESS_TIME (20 * 60)
static void ask_console(void) {
	phase = LINK_CONSOLE, waited = 0;
	Wifi_AutoConnect();
}

static void go_for(const Known *k) {
	target = k, looks = 0;
	assistant = is_assistant(k->name, k->size);
	phase = LINK_WANTS_LOOK;
}

static enum { BY_KNOWN = 1, BY_CONSOLE = 2, BY_WII = 4 } left;	// what is still to be tried
static bool next_one(void) {
	if (left & BY_KNOWN && !(left & BY_CONSOLE && known.how & HOW_LATER)) left &= ~BY_KNOWN, go_for(&known);
	else if (left & BY_WII) left &= ~BY_WII, go_for(&console);	// before the library, which would take a place each time it waits for an address
	else if (link_wii_full()) return false;
	else if (left & BY_CONSOLE) left &= ~BY_CONSOLE, target = NULL, console_tries = CONSOLE_TRIES - 1, ask_console();
	else return false;
	return true;
}

static void keep(void) {
	FILE *f = can_save ? fopen(KNOWN_FILE, "wb") : NULL;
	if (!f) return;
	fwrite(&known, sizeof(known), 1, f);
	fclose(f);
}

MK_NOINLINE bool link_begin(void) {
	if (!wake()) return false;
	if (!looked && link_sets_up()) {
		looked = true;
		FILE *f = can_save ? fopen(KNOWN_FILE, "rb") : NULL;
		if (f) {
			if (fread(&known, sizeof(known), 1, f) != 1 || known.magic != KNOWN_MAGIC || known.size > WLAN_MAX_SSID_LEN || known.lock > WlanBssAuthType_WPA2_PSK_AES) known.magic = 0;
			fclose(f);
		}
	}
	read_console();
	by_hand = false, step = 0, why_not = 0;
	target = NULL, phase = LINK_OFF;
	wfcLoadFromNvram();
	left = (known.magic ? BY_KNOWN : 0) | (wfcGetNumSlots() ? BY_CONSOLE : 0) | (console.magic && !(known.magic && is_assistant(known.name, known.size)) ? BY_WII : 0);
	return next_one();
}

MK_NOINLINE int link_joined(void) {
	WfcStatus s = wfcGetStatus();
	if (phase == LINK_WANTS_LOOK || phase == LINK_LOOKING) {
		if (!look_step()) return 0;
		int at = 0;
		while (at < spot_count && (assistant ? !is_assistant(spots[at].ssid, spots[at].ssid_len) : spots[at].ssid_len != target->size || memcmp(spots[at].ssid, target->name, target->size))) at++;
		if (at < spot_count && connect_to(&spots[at], target)) return 0;
		if (assistant && looks < (left ? 4 : 12)) {
			phase = LINK_WANTS_LOOK;
			return 0;
		}
	} else if (s == WfcStatus_Connected) {
		if (phase == LINK_CONSOLE && known.magic && !(known.how & HOW_LATER)) known.how |= HOW_LATER, keep();
		return 1;
	} else if (phase == LINK_CONSOLE) {
		if (s != WfcStatus_Disconnected) {
			if (wlmgrGetState() != WlMgrState_Associated) waited = 0;
			else if (++waited > CONSOLE_ADDRESS_TIME) waited = 0, Wifi_DisconnectAP();	// and on to the next of the three
			return 0;
		}
		if (console_tries) {
			if (++waited > 30) console_tries--, ask_console();
			return 0;
		}
	} else if (phase == LINK_OWN && on_its_way()) return 0;
	else if (phase != LINK_OWN || by_hand) return -1;
	return next_one() ? 0 : -1;		// away from home, perhaps
}

static bool useful;				// the server was reached this way
MK_NOINLINE void link_end(void) {
	if (ready && !(useful && wfcGetStatus() == WfcStatus_Connected && link_in_fours())) Wifi_DisconnectAP();
	phase = LINK_OFF;
}

MK_NOINLINE void link_look(bool most_of_all) {
	if (!wake()) return;
	assistant = most_of_all;
	if (wfcGetStatus() != WfcStatus_Disconnected) Wifi_DisconnectAP();
	phase = LINK_WANTS_LOOK;
}

MK_NOINLINE int link_found(Spot *to, int most) {
	if (!ready) return 0;
	if (!look_step()) return -1;
	phase = LINK_OFF;
	int n = spot_count < most ? spot_count : most;
	for (int i = 0; i < n; i++) {
		int lock = best_lock(&spots[i]);
		memset(to[i].name, 0, sizeof(to[i].name));
		memcpy(to[i].name, spots[i].ssid, spots[i].ssid_len);
		to[i].bars = wlanCalcSignalStrength(spots[i].rssi);
		to[i].lock = !lock ? 0 : lock < WlanBssAuthType_WPA_PSK_TKIP ? 1 : 2;
	}
	return n;
}

static int hex(char c) { return isdigit((u8)c) ? c - '0' : isxdigit((u8)c) ? tolower((u8)c) - 'a' + 10 : -1; }

static bool from_hex(u8 *to, const char *key, int size) {
	for (int i = 0; i < size; i++) {
		if (hex(key[i * 2]) < 0 || hex(key[i * 2 + 1]) < 0) return false;
		to[i] = hex(key[i * 2]) << 4 | hex(key[i * 2 + 1]);
	}
	return true;
}

MK_NOINLINE bool link_join(int which, const char *key) {
	if (which < 0 || which >= spot_count) return false;
	const WlanBssDesc *b = &spots[which];
	int size = strlen(key), lock = best_lock(b);
	trying = (Known){.magic = KNOWN_MAGIC, .size = b->ssid_len, .lock = lock};
	memcpy(trying.name, b->ssid, b->ssid_len);
	if (lock >= WlanBssAuthType_WPA_PSK_TKIP) {
		if (size == 64 ? !from_hex(trying.auth.wpa_psk, key, 32) : size < 8 || size > 63 || !wfcDeriveWpaKey(&trying.auth, b->ssid, b->ssid_len, key, size)) return false;
	} else if (lock) {
		static const u8 sizes[3] = {WLAN_WEP_40_LEN, WLAN_WEP_104_LEN, WLAN_WEP_128_LEN};
		int kind = -1;
		for (int i = 0; i < 3; i++) {
			if (size == sizes[i]) kind = i, memcpy(trying.auth.wep_key, key, size);
			else if (size == sizes[i] * 2 && from_hex(trying.auth.wep_key, key, sizes[i])) kind = i;
		}
		if (kind < 0) return false;
		trying.lock = WlanBssAuthType_WEP_40 + kind;
	}
	by_hand = true;
	return connect_to(b, &trying);
}

MK_NOINLINE void link_remember(void) {
	trying.how = fixed ? HOW_FIXED : 0;
	known = trying, looked = true;
	keep();
}

MK_NOINLINE int link_call(const char *host, int port, const char *request, int size) {
	useful = false;
	struct hostent *found = gethostbyname(host);
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0) return -2;
	struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
	if (found && found->h_addr_list[0]) memcpy(&to.sin_addr, found->h_addr_list[0], 4);
	else to.sin_addr.s_addr = inet_addr(SERVER_SPARE);
	if (connect(s, (struct sockaddr *)&to, sizeof(to)) < 0) {
		closesocket(s);
		if (!link_in_fours() || (s = socket(AF_INET, SOCK_STREAM, 0)) < 0) return -2;
		to.sin_addr.s_addr = inet_addr(SERVER_SPARE);	// a Wii in between can miss the first knock
		if (connect(s, (struct sockaddr *)&to, sizeof(to)) < 0) {
			closesocket(s);
			return -2;
		}
	}
	for (int sent = 0; sent < size;) {
		int n = send(s, request + sent, size - sent, 0);
		if (n <= 0) {
			closesocket(s);
			return -2;
		}
		sent += n;
	}
	int now = 1;
	ioctl(s, FIONBIO, &now);
	useful = true;
	return s;
}

MK_NOINLINE int link_take(int s, void *to, int most) {
	int n = recv(s, to, most, 0);
	return n > 0 ? n : n < 0 && errno == EWOULDBLOCK ? 0 : -1;
}

MK_NOINLINE int link_give(int s, const void *data, int size) {
	int n = send(s, data, size, 0);
	return n > 0 ? n : n < 0 && errno == EWOULDBLOCK ? 0 : -1;
}

MK_NOINLINE void link_close(int s) {
	shutdown(s, 0);
	closesocket(s);
}
