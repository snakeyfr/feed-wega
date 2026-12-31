// The part of the DS's sound library that the game uses. mixer.c does the work.
#pragma once
#include <nds.h>

typedef u32 mm_word; typedef void *mm_addr; typedef u32 mm_sfxhand;
typedef enum { MM_STREAM_16BIT_STEREO } mm_stream_formats;
typedef struct { u32 loop_start, length; u8 format, repeat_mode; u16 base_rate; const void *data; } mm_ds_sample;	// length in words; format 1 is 16 bits, 2 IMA ADPCM
typedef struct { union { u32 id; const mm_ds_sample *sample; }; u16 rate; mm_sfxhand handle; u8 volume, panning; } mm_sound_effect;
typedef struct { int unused; } mm_ds_system;
typedef struct { u32 sampling_rate, buffer_length; mm_word (*callback)(mm_word, mm_addr, mm_stream_formats); mm_stream_formats format; } mm_stream;

void mmInit(mm_ds_system *);
mm_sfxhand mmEffectEx(const mm_sound_effect *);
void mmEffectCancel(mm_sfxhand);
void mmEffectVolume(mm_sfxhand, int volume);
void mmStreamOpen(mm_stream *);
