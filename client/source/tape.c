// The music. It is far too long to keep in memory, so it is read off the card a little ahead of
// time: from the game's own file, or straight from the cartridge if that is what it runs from.
#include "tape.h"
#include "tunes.h"
#ifdef PORT
#include "pack.h"
#define SMALL16(v) small16(v)
#else
#define SMALL16(v) (v)
#endif
#ifndef PORT
#include <calico/nds/gbacart.h>
#include <calico/nds/ntrcard.h>
#endif
#include <dirent.h>
#include <fcntl.h>
#include <maxmod9.h>
#include <unistd.h>

#define RING 32				// blocks kept ready: three seconds
#define SILENT 14			// frames for a tune to die away in


static u8 ring[RING][TAPE_BLOCK] ALIGN(32);
static volatile u32 wrote, played, cut;	// blocks so far; a new tune starts at the cut
static volatile int goal;		// how loud it is to be
static int playing = -1, next = -1, at, dying;

static enum { SHUT, ON_CARD, ON_CARTRIDGE } from;
static int file;
#ifndef __PSP__
static u32 start;			// of the music in the game's file
#endif
static u32 where;			// and where reading has got to

// ------------------------------------------------------------ the game's own file
#ifdef PORT
const char *own_file(void) { return hw_own_file(); }

#ifdef __PSP__
// A Memory Stick takes its time, and the game would stand still for as long. So a thread of its own reads
// from it, a good piece at once, and there is always one piece more than is needed.
#define PIECES (16 * TAPE_BLOCK)
static u8 piece[2][PIECES] ALIGN(64);
static volatile u32 piece_at[2] = {~0u, ~0u}, piece_has[2], wanted_at;
static volatile int wanted = -1;	// which of them is on its way

static int reader(void *nothing) {
	for (;; hw_nap()) {
		const int i = wanted;
		if (i < 0) continue;
		const int got = lseek(file, wanted_at, SEEK_SET) == (off_t)wanted_at ? read(file, piece[i], PIECES) : 0;
		piece_has[i] = got < 0 ? 0 : got;
		__sync_synchronize();
		piece_at[i] = wanted_at, wanted = -1;
	}
	return 0;
}

static void ask_for(int i, u32 at) {
	if (wanted >= 0) return;
	piece_at[i] = ~0u, wanted_at = at;
	__sync_synchronize();
	wanted = i;
}

static int fetch(u32 offset, void *to, int size) {	// 1 if it is there, 0 if not yet, -1 if it cannot be had
	static int last;
	const u32 from = offset / PIECES * PIECES;
	for (int i = 0; i < 2; i++) if (piece_at[i] == from) {
		if (offset - from + size > piece_has[i]) return -1;
		memcpy(to, piece[i] + offset - from, size);
		if (piece_at[!i] != from + PIECES && piece_has[i] == PIECES) ask_for(!i, from + PIECES);
		last = i;
		return 1;
	}
	ask_for(!last, from);
	return 0;
}
#else
static bool fetch(u32 offset, void *to, int size) {
	if (offset != where && lseek(file, offset, SEEK_SET) != (off_t)offset) return false;
	where = offset + size;
	return read(file, to, size) == size;
}
#endif
#else
static bool this_game(const char *path) {		// the same header as the one that is running
	char head[512];
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	bool same = fread(head, 1, sizeof(head), f) == sizeof(head) && !memcmp(head, g_envAppNdsHeader, 0x60);
	fclose(f);
	return same;
}

const char *own_file(void) {
	static char rom[250];
	if (*rom) return this_game(rom) ? rom : NULL;
	if (launched_as && strlen(launched_as) < sizeof(rom)) {
		strcpy(rom, launched_as);
		if (this_game(rom)) return rom;
	}
	static const char *const places[] = {"/", "/roms/nds/", "/roms/", "/nds/", "/games/", "/homebrew/"};	// nobody said, so look about
	for (int i = 0; i < 6; i++) {
		DIR *dir = opendir(places[i]);
		if (!dir) continue;
		for (struct dirent *e; (e = readdir(dir));) {
			int n = strlen(e->d_name);
			if (n < 5 || strcasecmp(e->d_name + n - 4, ".nds") || n + strlen(places[i]) >= sizeof(rom)) continue;
			sniprintf(rom, sizeof(rom), "%s%s", places[i], e->d_name);
			if (this_game(rom)) {
				closedir(dir);
				return rom;
			}
		}
		closedir(dir);
	}
	*rom = 0;
	return NULL;
}

static bool fetch(u32 offset, void *to, int size) {
	if (from == ON_CARTRIDGE) return ntrcardRomRead(-1, offset, to, size);
	if (offset != where && lseek(file, offset, SEEK_SET) != (off_t)offset) return false;
	where = offset + size;
	return read(file, to, size) == size;
}

// ------------------------------------------------- the Memory Expansion Pak
// Eight megabytes in the GBA slot of a DS or DS Lite. All of the music fits in there. It is brought
// over a bit at a time while there is nothing better to do, and then the card is left alone.
#define PAK ((vu16 *)0x09000000)
#define PAK_SIZE (8 << 20)
#define PAK_LOCK (*(vu16 *)0x08240000)
bool tape_pak;
static u32 paked, whole;			// how much of the music is in it, and how much there is

static bool pak_works(void) {			// nothing else in that slot remembers what it is told
	static const u32 spots[] = {0, 2, PAK_SIZE / 4, PAK_SIZE / 2 - 2, PAK_SIZE - 2};
	for (int turn = 0; turn < 2; turn++) {
		for (int i = 0; i < 5; i++) PAK[spots[i] / 2] = turn ? 0xA5C1 ^ i << 4 : 0x5A1C ^ i << 8;
		for (int i = 0; i < 5; i++) if (PAK[spots[i] / 2] != (turn ? 0xA5C1 ^ i << 4 : 0x5A1C ^ i << 8)) return false;
	}
	return true;
}

static void pak_find(void) {
	if (isDSiMode() || !gbacartOpen()) return;	// it may hold the card that the game is on
	gbacartSetTiming(GBA_WAIT_ROM_MASK, GBA_WAIT_ROM_N_10 | GBA_WAIT_ROM_S_6);
	PAK_LOCK = 1;
	for (unsigned i = 0; i < sizeof(tape_tunes) / sizeof(*tape_tunes); i++) whole = maxi(whole, (tape_tunes[i].first + tape_tunes[i].count) * TAPE_BLOCK);
	if (whole <= PAK_SIZE && pak_works()) {
		tape_pak = true;
		return;
	}
	PAK_LOCK = 0;
	gbacartClose();
}

static void pak_copy(volatile void *to, const volatile void *from, int size) {	// it only takes two bytes at once
	vu16 *out = to;
	const vu16 *in = from;
	for (size /= 2; size--;) *out++ = *in++;
}

static bool pak_step(void) {			// false if the card is gone
	static u8 some[TAPE_BLOCK] ALIGN(32);
	if (!tape_pak || paked == whole) return true;
	if (!fetch(start + paked, some, TAPE_BLOCK)) return false;
	pak_copy((vu8 *)PAK + paked, some, TAPE_BLOCK);
	paked += TAPE_BLOCK;
	return true;
}

static bool tape_fetch(u32 offset, void *to) {
	if (offset + TAPE_BLOCK > paked) return fetch(start + offset, to, TAPE_BLOCK);
	pak_copy(to, (vu8 *)PAK + offset, TAPE_BLOCK);
	return true;
}

static bool found(void) {			// the music is the only file inside the game's
	u32 head[4];
	where = ~0u;
	return g_envAppNdsHeader->fat_size >= 8 && fetch(g_envAppNdsHeader->fat_rom_offset, &start, 4)
		&& fetch(start, head, sizeof(head)) && !memcmp(head, "WEGATAPE", 8) && head[2] == TAPE_MARK;
}
#endif

// ---------------------------------------------------------------- playing it
static s32 moves[89 << 4];		// for each step size and code: how far the wave goes, and the next step size

static void work_out(void) {
	static const s8 shifts[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
	static const u16 steps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190,
		209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272,
		2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
		18500, 20350, 22385, 24623, 27086, 29794, 32767};
	for (int i = 0; i < 89; i++) for (int code = 0; code < 16; code++) {
		int s = steps[i], far = (s >> 3) + (code & 1 ? s >> 2 : 0) + (code & 2 ? s >> 1 : 0) + (code & 4 ? s : 0);
		moves[i << 4 | code] = (code & 8 ? -far : far) * 2048 + (clampi(i + shifts[code & 7], 0, 88) << 4);
	}
}

static inline int clip(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

#ifdef PORT
#define decode fill
// With the HD audio each tune is a file of its own, just as it was recorded.
#define FINE_RATE 32728
#define FINE_BLOCK 4096
static u8 *fine;				// room for blocks of that size, or NULL
static FILE *reel;
static u32 reel_from, reel_size, reel_at;

static bool reel_open(int tune) {
	char name[24];
	if (reel) fclose(reel);
	sniprintf(name, sizeof(name), "tune%d.pcm", tune);
	reel = pack_file(name, &reel_size);
	if (reel) reel_from = ftell(reel), reel_at = 0;
	return reel;
}

static bool reel_fetch(u8 *to) {		// one block; the end of a tune goes on into its beginning
	for (int need = FINE_BLOCK; need;) {
		int n = mini(need, reel_size - reel_at);
		if (n <= 0 || fread(to, 1, n, reel) != (size_t)n) return false;
		to += n, need -= n;
		if ((reel_at += n) == reel_size && fseek(reel, reel_from, SEEK_SET)) return false;
		if (reel_at == reel_size) reel_at = 0;
	}
	return true;
}

static mm_word fine_fill(mm_word count, mm_addr to, mm_stream_formats format) {
	static int spot, loud;
	static const s16 *block;
	s16 *out = to;
	for (int need = count; need;) {
		if (!block || spot == FINE_BLOCK / 4) {
			if (block) played++;
			block = NULL, spot = 0;
			if ((s32)(cut - played) > 0) played = cut, loud = goal;
			if (played == wrote) {
				memset(out, 0, need * 4);
				break;
			}
			block = (const s16 *)(fine + played % RING * FINE_BLOCK);
		}
		int n = mini(mini(need, FINE_BLOCK / 4 - spot), 8);
		if (loud != goal) loud += loud < goal ? 1 : -1;
		const s16 *in = block + spot * 2;
		for (int i = 0; i < n * 2; i++) *out++ = in[i] * loud >> 8;
		spot += n, need -= n;
	}
	return count;
}
#endif
// Called on a thread of its own whenever the sound hardware wants more.
ITCM_CODE static mm_word decode(mm_word count, mm_addr to, mm_stream_formats format) {
	static int left, right, i, j, spot, end, loud;
	static const u8 *block;
	s16 *out = to;
	for (int need = count; need;) {
		if (spot == end) {
			if (block) played++;
			block = NULL;
			spot = end = 0;
			if ((s32)(cut - played) > 0) played = cut, loud = goal;
			if (played == wrote) {
				memset(out, 0, need * 4);
				break;
			}
			block = ring[played % RING];
			left = (s16)SMALL16(((u16 *)block)[0]), right = (s16)SMALL16(((u16 *)block)[1]);
			i = block[4] << 4, j = block[5] << 4;
			spot = 8, end = 8 + SMALL16(((u16 *)block)[3]);
		}
		int n = mini(mini(need, end - spot), 8);
		if (loud != goal) loud += loud < goal ? 1 : -1;		// eight moments at a time, so that nothing clicks
		int l = left, r = right, a = i, b = j, v = loud;
		const u8 *in = block + spot;
		spot += n;
		need -= n;
		do {
			int codes = *in++, m = moves[a | (codes & 15)], w = moves[b | codes >> 4];
			l = clip(l + (m >> 11)), a = m & 0x7F0;
			r = clip(r + (w >> 11)), b = w & 0x7F0;
			*out++ = l * v >> 8;
			*out++ = r * v >> 8;
		} while (--n);
		left = l, right = r, i = a, j = b;
	}
	return count;
}

#ifndef PORT
// The DS plays each sample until the next one is due, which sounds rough for anything that is not
// at its own rate. So the music is worked out at that rate, on a curve through what is on the tape.
#define OWN_RATE 32728				// 33513982 / 1024
#define STEP ((u32)(TAPE_RATE * 65536ull / OWN_RATE))
#define AT_ONCE 128
static s16 curve[64][4];

static void curves(void) {
	for (int i = 0; i < 64; i++) {			// in 4096ths, with i as 64ths
		int f = i, g = f * f, h = g * f;
		curve[i][0] = (-h + 128 * g - 4096 * f) / 128;
		curve[i][2] = (-3 * h + 256 * g + 4096 * f) / 128;
		curve[i][3] = (h - 64 * g) / 128;
		curve[i][1] = 4096 - curve[i][0] - curve[i][2] - curve[i][3];
	}
}

ITCM_CODE static mm_word fill(mm_word count, mm_addr to, mm_stream_formats format) {
	static s16 raw[(AT_ONCE + 8) * 2] ALIGN(4);
	static u32 part;
	static int kept;
	s16 *out = to;
	for (int need = count; need;) {
		int n = mini(need, AT_ONCE), last = (part + (n - 1) * STEP) >> 16;
		const u32 to_part = part + n * STEP;
		const int end = to_part >> 16;
		if (last + 4 > kept) decode(last + 4 - kept, raw + kept * 2, format), kept = last + 4;
		need -= n;
		for (u32 at = part; n--; at += STEP) {
			const s16 *s = raw + (at >> 16) * 2, *w = curve[at >> 10 & 63];
			int a = w[0], b = w[1], c = w[2], d = w[3];
			*out++ = clip((s[0] * a + s[2] * b + s[4] * c + s[6] * d) >> 12);
			*out++ = clip((s[1] * a + s[3] * b + s[5] * c + s[7] * d) >> 12);
		}
		part = to_part & 0xFFFF;
		kept -= end;
		for (int i = 0; i < kept * 2; i++) raw[i] = raw[i + end * 2];
	}
	return count;
}
#endif

void tape_open(void) {
	static bool ready;
	if (from) return;
	if (!ready) work_out();
#ifdef PORT
	if (!ready && reel_open(0)) fine = malloc(RING * FINE_BLOCK);
	if (fine) {
		from = ON_CARD, file = -1;
		if (ready) return;
		ready = true;
		mm_stream stream = {.sampling_rate = FINE_RATE, .buffer_length = 2048, .callback = fine_fill, .format = MM_STREAM_16BIT_STEREO};
		mmStreamOpen(&stream);
		return;
	}
	char path[64];
	sniprintf(path, sizeof(path), "%smusic.bin", hw_files);
	if ((file = open(path, O_RDONLY)) < 0) return;
	from = ON_CARD, where = ~0u;
#ifdef __PSP__
	if (!ready) hw_thread(reader, NULL);
#endif
#else
	if (!launched_as && ntrcardOpen()) {		// an emulator, most likely
		from = ON_CARTRIDGE;
		if (ntrcardGetMode() != NtrCardMode_Main || !found()) from = SHUT, ntrcardClose();
	}
	if (!from) {
		const char *path = own_file();
		if (!path || (file = open(path, O_RDONLY)) < 0) return;
		from = ON_CARD;
		if (!found()) {
			tape_close();
			return;
		}
	}
#endif
	if (ready) return;
	ready = true;
#ifdef PORT
	mm_stream stream = {.sampling_rate = TAPE_RATE, .buffer_length = 2048, .callback = fill, .format = MM_STREAM_16BIT_STEREO};
#else
	curves();
	pak_find();
	mm_stream stream = {.sampling_rate = OWN_RATE, .buffer_length = 3072, .callback = fill, .format = MM_STREAM_16BIT_STEREO};
#endif
	mmStreamOpen(&stream);
}

void tape_close(void) {
#ifdef __PSP__
	while (wanted >= 0) hw_nap();
	piece_at[0] = piece_at[1] = ~0u;
#endif
	if (from == ON_CARD && file >= 0) close(file);
#ifdef PORT
	if (reel) fclose(reel), reel = NULL;
#endif
#ifndef PORT
	if (from == ON_CARTRIDGE) ntrcardClose();
#endif
	from = SHUT;
	cut = wrote;
	playing = -1;
}

void tape_play(int tune) { next = tune; }

void tape_step(int loud) {
	if (!from) return;
	if (next != playing) {
		goal = 0;
		if (playing >= 0 && ++dying < SILENT) return;
		dying = at = 0;
		playing = next;
		cut = wrote;
#ifdef PORT
		if (fine && playing >= 0 && !reel_open(playing)) {
			tape_close();
			return;
		}
#endif
	}
	goal = loud;
	if (playing < 0) return;
	u32 has = wrote - ((s32)(cut - played) > 0 ? cut : played);
	for (int most = has < RING / 2 ? 2 : 1; most && wrote - played < RING; most--) {
#ifdef PORT
		if (fine) {
			if (!reel_fetch(fine + wrote % RING * FINE_BLOCK)) {
				tape_close();
				return;
			}
			__sync_synchronize();
			wrote++;
			continue;
		}
#endif
#ifdef __PSP__
		const int got = fetch((tape_tunes[playing].first + at) * TAPE_BLOCK, ring[wrote % RING], TAPE_BLOCK);
		if (!got) return;
		if (got < 0) {
#elif defined PORT
		if (!fetch(start + (tape_tunes[playing].first + at) * TAPE_BLOCK, ring[wrote % RING], TAPE_BLOCK)) {
#else
		if (!tape_fetch((tape_tunes[playing].first + at) * TAPE_BLOCK, ring[wrote % RING])) {
#endif
			tape_close();			// somebody took the card out
			return;
		}
		if (++at == tape_tunes[playing].count) at = 0;
		__sync_synchronize();		// the block before the count, where there is more than one processor
		wrote++;
	}
#ifndef PORT
	if (has > RING / 2 && !pak_step()) tape_close();
#endif
}
