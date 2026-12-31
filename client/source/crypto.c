// SHA-512 and Ed25519, after TweetNaCl (public domain), with its limbs cut to 32 bits so
// that every product is one ARM instruction. Built as ARM code: Thumb has no long multiply.
#include "crypto.h"

// --------------------------------------------------------------- SHA-512
static const u64 K[80] = {
	0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull, 0x3956c25bf348b538ull,
	0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull, 0xd807aa98a3030242ull, 0x12835b0145706fbeull,
	0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull, 0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull,
	0xc19bf174cf692694ull, 0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
	0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull, 0x983e5152ee66dfabull,
	0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull, 0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull,
	0x06ca6351e003826full, 0x142929670a0e6e70ull, 0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull,
	0x53380d139d95b3dfull, 0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
	0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull, 0xd192e819d6ef5218ull,
	0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull, 0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull,
	0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull, 0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull,
	0x682e6ff3d6b2b8a3ull, 0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
	0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull, 0xca273eceea26619cull,
	0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull, 0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull,
	0x113f9804bef90daeull, 0x1b710b35131c471bull, 0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull,
	0x431d67c49c100d4cull, 0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull
};
static const u64 start[8] = {
	0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
	0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull
};

#define ROTATE(x, n) ((x) >> (n) | (x) << (64 - (n)))

static u64 big64(const u8 *p) {
	u64 v = 0;
	for (int i = 0; i < 8; i++) v = v << 8 | p[i];
	return v;
}

static void hash_block(u64 h[8], const u8 *data) {
	u64 w[16], v[8];
	memcpy(v, h, sizeof(v));
	for (int i = 0; i < 16; i++) w[i] = big64(data + i * 8);
	for (int i = 0; i < 80; i++) {
		if (i >= 16) {
			u64 a = w[(i + 1) & 15], b = w[(i + 14) & 15];
			w[i & 15] += w[(i + 9) & 15] + (ROTATE(a, 1) ^ ROTATE(a, 8) ^ a >> 7) + (ROTATE(b, 19) ^ ROTATE(b, 61) ^ b >> 6);
		}
		u64 e = v[4], a = v[0];
		u64 t = v[7] + (ROTATE(e, 14) ^ ROTATE(e, 18) ^ ROTATE(e, 41)) + ((e & v[5]) ^ (~e & v[6])) + K[i] + w[i & 15];
		u64 u = (ROTATE(a, 28) ^ ROTATE(a, 34) ^ ROTATE(a, 39)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
		v[7] = v[6], v[6] = v[5], v[5] = e, v[4] = v[3] + t, v[3] = v[2], v[2] = v[1], v[1] = a, v[0] = t + u;
	}
	for (int i = 0; i < 8; i++) h[i] += v[i];
}

void hash_begin(Hash *s) {
	memcpy(s->h, start, sizeof(start));
	s->have = s->total = 0;
}

void hash_add(Hash *s, const void *data, u32 size) {
	const u8 *from = data;
	s->total += size;
	while (size) {
		if (!s->have && size >= 128) {
			hash_block(s->h, from);
			from += 128, size -= 128;
			continue;
		}
		u32 n = mini(size, 128 - s->have);
		memcpy(s->block + s->have, from, n);
		from += n, size -= n;
		if ((s->have += n) == 128) hash_block(s->h, s->block), s->have = 0;
	}
}

void hash_end(Hash *s, u8 out[64]) {
	u64 bits = s->total * 8;
	s->block[s->have++] = 0x80;
	if (s->have > 112) {
		memset(s->block + s->have, 0, 128 - s->have);
		hash_block(s->h, s->block);
		s->have = 0;
	}
	memset(s->block + s->have, 0, 128 - s->have);
	for (int i = 0; i < 8; i++) s->block[127 - i] = bits >> i * 8;
	hash_block(s->h, s->block);
	for (int i = 0; i < 64; i++) out[i] = s->h[i / 8] >> (56 - i % 8 * 8);
}

void hash_of(u8 out[64], const void *data, u32 size) {
	Hash s;
	hash_begin(&s);
	hash_add(&s, data, size);
	hash_end(&s, out);
}

// The pot: whatever is stirred in changes everything that comes out.
static Hash pot;

void stir(const void *data, u32 size) {
	if (!pot.total) hash_begin(&pot);
	hash_add(&pot, data, size);
}

void random_bytes(u8 *out, int size) {
	u8 all[64];
	Hash s = pot;
	hash_end(&s, all);
	stir(all, sizeof(all));			// so the next lot is different, and says nothing of this one
	hash_of(all, all, sizeof(all));
	memcpy(out, all, size);
}

// --------------------------------------------- numbers modulo 2^255 - 19
typedef s32 gf[16];
static const gf gf0, gf1 = {1},
	D2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406},
	D = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203},
	X = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169},
	Y = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666},
	I = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};

static void set(gf r, const gf a) { memcpy(r, a, sizeof(gf)); }

static void carry(s64 o[16]) {
	for (int i = 0; i < 16; i++) {
		o[i] += 1LL << 16;
		s64 c = o[i] >> 16;
		if (i < 15) o[i + 1] += c - 1;
		else o[0] += 38 * (c - 1);
		o[i] -= c << 16;
	}
}

static void swap_if(gf p, gf q, int b) {
	s32 mask = ~(b - 1);
	for (int i = 0; i < 16; i++) {
		s32 t = mask & (p[i] ^ q[i]);
		p[i] ^= t, q[i] ^= t;
	}
}

static void pack_number(u8 *o, const gf n) {
	s64 t[16], m[16];
	for (int i = 0; i < 16; i++) t[i] = n[i];
	carry(t), carry(t), carry(t);
	for (int j = 0; j < 2; j++) {
		m[0] = t[0] - 0xFFED;
		for (int i = 1; i < 15; i++) m[i] = t[i] - 0xFFFF - (m[i - 1] >> 16 & 1), m[i - 1] &= 0xFFFF;
		m[15] = t[15] - 0x7FFF - (m[14] >> 16 & 1);
		int b = m[15] >> 16 & 1;
		m[14] &= 0xFFFF;
		if (!b) memcpy(t, m, sizeof(t));
	}
	for (int i = 0; i < 16; i++) o[2 * i] = t[i], o[2 * i + 1] = t[i] >> 8;
}

static void unpack_number(gf o, const u8 *n) {
	for (int i = 0; i < 16; i++) o[i] = n[2 * i] | n[2 * i + 1] << 8;
	o[15] &= 0x7FFF;
}

static bool differ(const gf a, const gf b) {
	u8 c[32], d[32];
	pack_number(c, a), pack_number(d, b);
	return memcmp(c, d, 32);
}
static int odd(const gf a) {
	u8 d[32];
	pack_number(d, a);
	return d[0] & 1;
}

static void add(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void sub(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }

static MK_NOINLINE void mul(gf o, const gf a, const gf b) {
	s64 t[31] = {0};
	for (int i = 0; i < 16; i++) {
		s32 k = a[i];
		s64 *to = t + i;
		for (int j = 0; j < 16; j++) to[j] += (s64)k * b[j];
	}
	for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
	carry(t), carry(t);
	for (int i = 0; i < 16; i++) o[i] = t[i];
}
static void sqr(gf o, const gf a) { mul(o, a, a); }

static void power(gf o, const gf in, int top, u64 skip) {		// every bit of the exponent is set but those in skip
	gf c;
	set(c, in);
	for (int a = top; a >= 0; a--) {
		sqr(c, c);
		if (a > 63 || !(skip >> a & 1)) mul(c, c, in);
	}
	set(o, c);
}
static void invert(gf o, const gf i) { power(o, i, 253, 1 << 2 | 1 << 4); }
static void root_power(gf o, const gf i) { power(o, i, 250, 1 << 1); }

// ----------------------------------------------------- points on the curve
static void point_add(gf p[4], gf q[4]) {
	gf a, b, c, d, t, e, f, g, h;
	sub(a, p[1], p[0]), sub(t, q[1], q[0]), mul(a, a, t);
	add(b, p[0], p[1]), add(t, q[0], q[1]), mul(b, b, t);
	mul(c, p[3], q[3]), mul(c, c, D2);
	mul(d, p[2], q[2]), add(d, d, d);
	sub(e, b, a), sub(f, d, c), add(g, d, c), add(h, b, a);
	mul(p[0], e, f), mul(p[1], h, g), mul(p[2], g, f), mul(p[3], e, h);
}

static void pack_point(u8 *r, gf p[4]) {
	gf tx, ty, zi;
	invert(zi, p[2]);
	mul(tx, p[0], zi), mul(ty, p[1], zi);
	pack_number(r, ty);
	r[31] ^= odd(tx) << 7;
}

static void times(gf p[4], gf q[4], const u8 *s) {
	set(p[0], gf0), set(p[1], gf1), set(p[2], gf1), set(p[3], gf0);
	for (int i = 255; i >= 0; i--) {
		int b = s[i / 8] >> (i & 7) & 1;
		for (int k = 0; k < 4; k++) swap_if(p[k], q[k], b);
		point_add(q, p);
		point_add(p, p);
		for (int k = 0; k < 4; k++) swap_if(p[k], q[k], b);
	}
}

static void times_base(gf p[4], const u8 *s) {
	gf q[4];
	set(q[0], X), set(q[1], Y), set(q[2], gf1), mul(q[3], X, Y);
	times(p, q, s);
}

static bool unpack_minus(gf r[4], const u8 p[32]) {
	gf t, chk, num, den, den2, den4, den6;
	set(r[2], gf1);
	unpack_number(r[1], p);
	sqr(num, r[1]), mul(den, num, D), sub(num, num, r[2]), add(den, r[2], den);
	sqr(den2, den), sqr(den4, den2), mul(den6, den4, den2), mul(t, den6, num), mul(t, t, den);
	root_power(t, t);
	mul(t, t, num), mul(t, t, den), mul(t, t, den), mul(r[0], t, den);
	sqr(chk, r[0]), mul(chk, chk, den);
	if (differ(chk, num)) mul(r[0], r[0], I);
	sqr(chk, r[0]), mul(chk, chk, den);
	if (differ(chk, num)) return false;
	if (odd(r[0]) == p[31] >> 7) sub(r[0], gf0, r[0]);
	mul(r[3], r[0], r[1]);
	return true;
}

// ------------------------------------------ numbers modulo the curve's order
static const u8 L[32] = {0xED, 0xD3, 0xF5, 0x5C, 0x1A, 0x63, 0x12, 0x58, 0xD6, 0x9C, 0xF7, 0xA2, 0xDE, 0xF9, 0xDE, 0x14, [31] = 0x10};

static void mod_order(u8 *r, s64 x[64]) {
	s64 c;
	for (int i = 63; i >= 32; i--) {
		c = 0;
		int j;
		for (j = i - 32; j < i - 12; j++) {
			x[j] += c - 16 * x[i] * L[j - (i - 32)];
			c = (x[j] + 128) >> 8;
			x[j] -= c << 8;
		}
		x[j] += c;
		x[i] = 0;
	}
	c = 0;
	for (int j = 0; j < 32; j++) {
		x[j] += c - (x[31] >> 4) * L[j];
		c = x[j] >> 8;
		x[j] &= 255;
	}
	for (int j = 0; j < 32; j++) x[j] -= c * L[j];
	for (int i = 0; i < 32; i++) {
		x[i + 1] += x[i] >> 8;
		r[i] = x[i];
	}
}
static void reduce(u8 r[64]) {
	s64 x[64];
	for (int i = 0; i < 64; i++) x[i] = r[i];
	memset(r, 0, 64);
	mod_order(r, x);
}

static void hash_three(u8 out[64], const u8 *a, const u8 *b, const void *data, u32 size) {
	Hash s;
	hash_begin(&s);
	hash_add(&s, a, 32);
	if (b) hash_add(&s, b, 32);
	hash_add(&s, data, size);
	hash_end(&s, out);
	reduce(out);
}

static void expand(u8 d[64], const u8 seed[32]) {
	hash_of(d, seed, 32);
	d[0] &= 248;
	d[31] = (d[31] & 127) | 64;
}

void sign_public(u8 key[32], const u8 seed[32]) {
	u8 d[64];
	gf p[4];
	expand(d, seed);
	times_base(p, d);
	pack_point(key, p);
}

void sign_make(u8 signature[64], const void *data, u32 size, const u8 seed[32]) {
	u8 d[64], r[64], h[64], key[32];
	s64 x[64] = {0};
	gf p[4];
	sign_public(key, seed);
	expand(d, seed);
	hash_three(r, d + 32, NULL, data, size);
	times_base(p, r);
	pack_point(signature, p);
	hash_three(h, signature, key, data, size);
	for (int i = 0; i < 32; i++) x[i] = r[i];
	for (int i = 0; i < 32; i++) for (int j = 0; j < 32; j++) x[i + j] += (s64)h[i] * d[j];
	mod_order(signature + 32, x);
}

bool sign_check(const u8 signature[64], const void *data, u32 size, const u8 key[32]) {
	u8 h[64], r[32], s[32];
	gf p[4], q[4];
	if (signature[63] & 224 || !unpack_minus(q, key)) return false;
	hash_three(h, signature, key, data, size);
	times(p, q, h);
	memcpy(s, signature + 32, 32);
	times_base(q, s);
	point_add(p, q);
	pack_point(r, p);
	return !memcmp(r, signature, 32);
}
