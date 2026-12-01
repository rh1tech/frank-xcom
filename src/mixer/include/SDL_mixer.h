/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The part of SDL_mixer 1.2 that OpenXcom uses (src/mixer/mixer.c).
 *
 * Unlike SDL_mixer, a chunk keeps its samples as the WAV had them (8-bit
 * unsigned or 16-bit signed, mono or stereo, any rate) and is resampled while
 * mixing: OpenXcom's sounds are 8-bit mono 11 kHz, and SDL_mixer's
 * conversion to the device format would make them 8 times bigger.
 * Music is the hook only (OpenXcom's Adlib player, the FLC audio): no
 * Mix_Music formats are decoded.
 */
#pragma once
#include "SDL.h"

#define Mix_OpenAudio FMix_OpenAudio
#define Mix_CloseAudio FMix_CloseAudio
#define Mix_QuerySpec FMix_QuerySpec
#define Mix_AllocateChannels FMix_AllocateChannels
#define Mix_ReserveChannels FMix_ReserveChannels
#define Mix_GroupChannel FMix_GroupChannel
#define Mix_GroupChannels FMix_GroupChannels
#define Mix_GroupAvailable FMix_GroupAvailable
#define Mix_LoadWAV_RW FMix_LoadWAV_RW
#define Mix_FreeChunk FMix_FreeChunk
#define Mix_PlayChannel FMix_PlayChannel
#define Mix_HaltChannel FMix_HaltChannel
#define Mix_Playing FMix_Playing
#define Mix_Volume FMix_Volume
#define Mix_FadeOutChannel FMix_FadeOutChannel
#define Mix_SetPosition FMix_SetPosition
#define Mix_LoadMUS FMix_LoadMUS
#define Mix_LoadMUS_RW FMix_LoadMUS_RW
#define Mix_FreeMusic FMix_FreeMusic
#define Mix_PlayMusic FMix_PlayMusic
#define Mix_HaltMusic FMix_HaltMusic
#define Mix_PauseMusic FMix_PauseMusic
#define Mix_ResumeMusic FMix_ResumeMusic
#define Mix_FadeOutMusic FMix_FadeOutMusic
#define Mix_VolumeMusic FMix_VolumeMusic
#define Mix_GetMusicType FMix_GetMusicType
#define Mix_HookMusic FMix_HookMusic
#define Mix_HookMusicFinished FMix_HookMusicFinished

#ifdef __cplusplus
extern "C" {
#endif

#define MIX_MAJOR_VERSION 1
#define MIX_MINOR_VERSION 2
#define MIX_PATCHLEVEL 12
#define MIX_CHANNELS 8
#define MIX_DEFAULT_FREQUENCY 22050
#define MIX_DEFAULT_FORMAT AUDIO_S16SYS
#define MIX_DEFAULT_CHANNELS 2
#define MIX_MAX_VOLUME 128

typedef struct Mix_Chunk {
    int allocated;
    Uint8 *abuf;  /* the samples as the WAV had them */
    Uint32 alen;  /* bytes */
    Uint8 volume; /* 0..128 */
    /* fsdl */
    Uint8 bits;   /* 8: unsigned, 16: signed */
    Uint8 channels;
    Uint32 rate;
    Uint32 frames;
} Mix_Chunk;

typedef enum {
    MUS_NONE,
    MUS_CMD,
    MUS_WAV,
    MUS_MOD,
    MUS_MID,
    MUS_OGG,
    MUS_MP3,
    MUS_MP3_MAD,
    MUS_FLAC,
    MUS_MODPLUG
} Mix_MusicType;

typedef struct _Mix_Music Mix_Music;

int Mix_OpenAudio(int frequency, Uint16 format, int channels, int chunksize);
void Mix_CloseAudio(void);
int Mix_QuerySpec(int *frequency, Uint16 *format, int *channels);
#define Mix_GetError SDL_GetError
#define Mix_SetError SDL_SetError

int Mix_AllocateChannels(int numchans);
int Mix_ReserveChannels(int num);
int Mix_GroupChannel(int which, int tag);
int Mix_GroupChannels(int from, int to, int tag);
int Mix_GroupAvailable(int tag);

Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc);
#define Mix_LoadWAV(file) Mix_LoadWAV_RW(SDL_RWFromFile(file, "rb"), 1)
void Mix_FreeChunk(Mix_Chunk *chunk);

int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops);
int Mix_HaltChannel(int channel);
int Mix_Playing(int channel);
int Mix_Volume(int channel, int volume);
int Mix_FadeOutChannel(int which, int ms);
int Mix_SetPosition(int channel, Sint16 angle, Uint8 distance);

Mix_Music *Mix_LoadMUS(const char *file);
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *rw);
void Mix_FreeMusic(Mix_Music *music);
int Mix_PlayMusic(Mix_Music *music, int loops);
int Mix_HaltMusic(void);
void Mix_PauseMusic(void);
void Mix_ResumeMusic(void);
int Mix_FadeOutMusic(int ms);
int Mix_VolumeMusic(int volume);
Mix_MusicType Mix_GetMusicType(const Mix_Music *music);
void Mix_HookMusic(void (*mix_func)(void *udata, Uint8 *stream, int len), void *arg);
void Mix_HookMusicFinished(void (*music_finished)(void));

/* ---- frank-xcom ---- */

/* Render `frames` stereo frames (left in the low half) at `rate` Hz: the
 * music hook, then the channels on top. Silence when the audio is closed. */
void FMix_Render(uint32_t *out, unsigned frames, unsigned rate);
/* channels playing, for the console */
int FMix_Active(void);
/* a chunk on samples kept elsewhere (the flash): Mix_FreeChunk leaves them */
Mix_Chunk *FMix_ChunkAt(const Uint8 *pcm, Uint32 bytes, int bits, int channels, Uint32 rate);

#ifdef __cplusplus
}
#endif
