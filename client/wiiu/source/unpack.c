// Reads PNG pictures: red, green, blue and how solid, eight bits each, as ffmpeg writes them. They
// take a fifth of the room on the card that way, and come off it five times as fast.
#include "hw_wiiu.h"
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

// ------------------------------------------------------------------- inflate
#define FAST 10
typedef struct { uint16_t quick[1 << FAST]; uint16_t many[16], first[16], start[16], sorted[288]; } Codes;	// quick: sign << 4 | length, by the next ten bits; the rest is for longer ones

typedef struct { const uint8_t *in, *end; uint64_t bits; int have; } Bits;

static inline void fill(Bits *b) { while (b->have <= 56) b->bits |= (uint64_t)(b->in < b->end ? *b->in++ : 0) << b->have, b->have += 8; }
static inline uint32_t take(Bits *b, int n) { uint32_t v = b->bits & ((1u << n) - 1); b->bits >>= n, b->have -= n; return v; }

static bool codes(Codes *c, const uint8_t *lengths, int count) {
	memset(c, 0, sizeof(*c));
	for (int i = 0; i < count; i++) c->many[lengths[i]]++;
	c->many[0] = 0;
	uint32_t code = 0, at = 0;
	for (int n = 1; n < 16; n++) {
		code = (code + c->many[n - 1]) << 1;
		c->first[n] = code, c->start[n] = at, at += c->many[n];
		if (code + c->many[n] > 1u << n) return false;
	}
	uint16_t next[16];
	memcpy(next, c->first, sizeof(next));
	for (int i = 0; i < count; i++) {
		const int n = lengths[i];
		if (!n) continue;
		const uint32_t mine = next[n]++;
		c->sorted[c->start[n] + mine - c->first[n]] = i;
		if (n > FAST) continue;
		uint32_t back = 0;
		for (int k = 0; k < n; k++) back |= (mine >> k & 1) << (n - 1 - k);
		for (; back < 1u << FAST; back += 1u << n) c->quick[back] = i << 4 | n;
	}
	return true;
}

static inline int sign(Bits *b, const Codes *c) {
	const uint32_t q = c->quick[b->bits & ((1 << FAST) - 1)];
	if (q) { take(b, q & 15); return q >> 4; }
	uint32_t code = 0;
	for (int n = 1; n < 16; n++) {
		code = code << 1 | take(b, 1);
		if (code - c->first[n] < c->many[n]) return c->sorted[c->start[n] + code - c->first[n]];
	}
	return -1;
}

static bool inflate(const uint8_t *in, size_t size, uint8_t *out, size_t room) {	// true if it is just that much
	static const uint16_t far[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
	static const uint16_t many[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
	static const uint8_t extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
	static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
	static Codes words, places;
	Bits b = {in + 2, in + size + 8};	// after zlib's two bytes; there is always more in the file than this, so it may look ahead
	uint8_t *at = out, *const end = out + room;
	for (bool last = false; !last;) {
		fill(&b);
		last = take(&b, 1);
		const int kind = take(&b, 2);
		uint8_t lengths[320] = {0};
		if (kind == 0) {
			take(&b, b.have & 7);
			const uint32_t n = take(&b, 16);
			take(&b, 16);
			while (b.have > 0) b.in--, b.have -= 8;	// back to whole bytes
			b.bits = 0, b.have = 0;
			if (n > (size_t)(end - at) || b.in > b.end || n > (size_t)(b.end - b.in)) return false;
			memcpy(at, b.in, n), at += n, b.in += n;
			continue;
		}
		if (kind == 3) return false;
		if (kind == 1) {
			for (int i = 0; i < 288; i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
			codes(&words, lengths, 288);
			memset(lengths, 5, 30);
			codes(&places, lengths, 30);
		} else {
			const int nw = take(&b, 5) + 257, np = take(&b, 5) + 1, nl = take(&b, 4) + 4;
			for (int i = 0; i < nl; i++) fill(&b), lengths[order[i]] = take(&b, 3);
			if (!codes(&places, lengths, 19)) return false;
			memset(lengths, 0, sizeof(lengths));
			for (int i = 0; i < nw + np;) {
				fill(&b);
				const int s = sign(&b, &places);
				if (s < 0) return false;
				if (s < 16) { lengths[i++] = s; continue; }
				const int what = s == 16 ? i ? lengths[i - 1] : 0 : 0, times = s == 16 ? 3 + take(&b, 2) : s == 17 ? 3 + take(&b, 3) : 11 + take(&b, 7);
				if (i + times > nw + np) return false;
				memset(lengths + i, what, times), i += times;
			}
			if (!codes(&places, lengths + nw, np) || !codes(&words, lengths, nw)) return false;
		}
		for (;;) {
			fill(&b);
			int s = sign(&b, &words);
			if (s < 256) {
				if (s < 0 || at == end) return false;
				*at++ = s;
				continue;
			}
			if (s == 256) break;
			if ((s -= 257) > 28) return false;
			const int n = many[s] + take(&b, extra[s]);
			fill(&b);
			const int d = sign(&b, &places);
			if (d < 0 || d > 29) return false;
			const uint32_t back = far[d] + take(&b, d < 2 ? 0 : d / 2 - 1);
			if (back > (size_t)(at - out) || n > end - at) return false;
			const uint8_t *from = at - back;
			if (back >= (uint32_t)n) memcpy(at, from, n), at += n;
			else for (int i = 0; i < n; i++) *at++ = *from++;
		}
	}
	return at == end;
}

// ----------------------------------------------------------------------- PNG
static uint32_t big(const uint8_t *p) { return p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

uint8_t *unpack_open(const char *path, int *w, int *h) {	// all rows with the byte in front of each that says how it was written, or NULL
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	rewind(f);
	uint8_t *file = size > 57 ? memalign(0x40, size) : NULL, *out = NULL;
	if (file && fread(file, 1, size, f) == (size_t)size && !memcmp(file, "\x89PNG\r\n\x1a\n", 8) && !memcmp(file + 24, "\x08\x06\0\0\0", 5)) {
		*w = big(file + 16), *h = big(file + 20);
		long have = 0;			// the pieces are pushed together at the front
		for (long at = 8; at + 12 <= size;) {
			const uint32_t n = big(file + at);
			if (n > (uint32_t)(size - at - 12)) break;
			if (!memcmp(file + at + 4, "IDAT", 4)) memmove(file + have, file + at + 8, n), have += n;
			at += 12 + n;
		}
		if (*w > 0 && *h > 0 && *w <= 4096 && *h <= 4096 && have > 6) {
			const size_t all = (size_t)(*w * 4 + 1) * *h;
			out = malloc(all);
			if (out && !inflate(file, have, out, all)) free(out), out = NULL;
		}
	}
	free(file);
	fclose(f);
	return out;
}

bool unpack_row(const uint8_t *from, const uint8_t *above, uint8_t *to, int bytes) {	// above: the row before it, as it came out, or NULL
	const int how = *from++;
	switch (how) {
	case 0: memcpy(to, from, bytes); break;
	case 1:
		memcpy(to, from, 4);
		for (int i = 4; i < bytes; i++) to[i] = from[i] + to[i - 4];
		break;
	case 2:
		if (!above) memcpy(to, from, bytes);
		else for (int i = 0; i < bytes; i++) to[i] = from[i] + above[i];
		break;
	case 3:
		for (int i = 0; i < bytes; i++) to[i] = from[i] + (((i > 3 ? to[i - 4] : 0) + (above ? above[i] : 0)) >> 1);
		break;
	case 4:
		for (int i = 0; i < bytes; i++) {
			const int a = i > 3 ? to[i - 4] : 0, b = above ? above[i] : 0, c = i > 3 && above ? above[i - 4] : 0;
			const int p = abs(b - c), q = abs(a - c), r = abs(a + b - 2 * c);
			to[i] = from[i] + (p <= q && p <= r ? a : q <= r ? b : c);
		}
		break;
	default: return false;
	}
	return true;
}
