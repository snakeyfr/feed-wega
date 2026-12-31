// Fingerprints (SHA-512) and signatures (Ed25519). Signatures show that an account is
// yours without its secret ever leaving the console, and that a patch is a real one.
#pragma once
#include "common.h"

typedef struct { u64 h[8]; u8 block[128]; u32 have; u64 total; } Hash;

void hash_begin(Hash *s);
void hash_add(Hash *s, const void *data, u32 size);
void hash_end(Hash *s, u8 out[64]);
void hash_of(u8 out[64], const void *data, u32 size);

void sign_public(u8 key[32], const u8 seed[32]);
void sign_make(u8 signature[64], const void *data, u32 size, const u8 seed[32]);
void stir(const void *data, u32 size);			// anything hard to guess, into the pot
void random_bytes(u8 *out, int size);			// up to 64, out of it
bool sign_check(const u8 signature[64], const void *data, u32 size, const u8 key[32]);
