/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * SDL_mixer's channels and music hook (include/SDL_mixer.h). The platform
 * calls FMix_Render() for as many frames as its output ring takes, at the
 * output's rate (44.1 kHz on HDMI). Each source is
 * resampled there by linear interpolation: the chunks from their own rate,
 * the hook (the Adlib player) from the rate Mix_OpenAudio asked for.
 *
 * The rendering runs on core 1 (src/port/main.cpp), the API on core 0: one
 * lock, recursive (the hook may restart its music from inside the render),
 * that never masks interrupts (core 1's video IRQ must always run).
 */

#include "SDL_mixer.h"

#include <math.h>

#if PICO_ON_DEVICE
#include "pico.h"
#include "hardware/sync.h"

static volatile int lock_owner = -1, lock_depth;

static void mix_lock(void) {
    int me = (int)get_core_num();
    if (lock_owner == me) {
        lock_depth++;
        return;
    }
    spin_lock_t *sl = spin_lock_instance(PICO_SPINLOCK_ID_OS2);
    for (;;) {
        spin_lock_unsafe_blocking(sl);
        if (lock_owner < 0) {
            lock_owner = me;
            lock_depth = 1;
            spin_unlock_unsafe(sl);
            return;
        }
        spin_unlock_unsafe(sl);
        tight_loop_contents();
    }
}

static void mix_unlock(void) {
    if (--lock_depth == 0) {
        __dmb();
        lock_owner = -1;
    }
}
#else
#include <pthread.h>
static pthread_mutex_t mix_mutex;
static pthread_once_t mix_once = PTHREAD_ONCE_INIT;
static void mix_mutex_init(void) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&mix_mutex, &a);
}
static void mix_lock(void) {
    pthread_once(&mix_once, mix_mutex_init);
    pthread_mutex_lock(&mix_mutex);
}
static void mix_unlock(void) { pthread_mutex_unlock(&mix_mutex); }
#endif

static void mix_unlock_at_exit(int *unused) {
    (void)unused;
    mix_unlock();
}
/* held to the end of the enclosing block */
#define LOCKED() \
    mix_lock();  \
    int mix_locked_ __attribute__((cleanup(mix_unlock_at_exit), unused)) = 0

#define MAX_CHANNELS 32
#define HOOK_BLOCK 256 /* frames asked from the hook at a time */

typedef struct {
    Mix_Chunk *chunk;
    Uint32 pos, frac;  /* source frame, 16-bit fraction */
    int loops;         /* -1: for ever */
    int volume;        /* 0..128 */
    int tag;           /* group, -1: none */
    int gain_l, gain_r; /* 0..256: Mix_SetPosition */
    Uint32 fade_total, fade_left; /* output frames; 0: no fade */
} channel_t;

static channel_t channels[MAX_CHANNELS];
static int num_channels = MIX_CHANNELS, reserved;
static int is_open;

/* the hook: its format, and a block of its output as stereo 16-bit */
static int hook_rate = MIX_DEFAULT_FREQUENCY, hook_channels = 2;
static Uint16 hook_format = AUDIO_S16SYS;
static void (*hook_fn)(void *, Uint8 *, int);
static void *hook_arg;
static int music_paused, music_volume = MIX_MAX_VOLUME;
static Sint16 hook_buf[(HOOK_BLOCK + 1) * 2];
static Uint8 hook_raw[HOOK_BLOCK * 2 * 2];
static int hook_have;  /* frames in hook_buf (one more kept for interpolation) */
static Uint32 hook_pos, hook_frac;

/* ---- open, channels, groups ----------------------------------------- */

int Mix_OpenAudio(int frequency, Uint16 format, int nch, int chunksize) {
    LOCKED();
    (void)chunksize;
    if (frequency < 4000 || frequency > 96000) return Mix_SetError("Mix_OpenAudio: %d Hz", frequency);
    if (format != AUDIO_S16SYS && format != AUDIO_S8 && format != AUDIO_U8)
        return Mix_SetError("Mix_OpenAudio: format 0x%x", format);
    hook_rate = frequency;
    hook_format = format;
    hook_channels = nch == 1 ? 1 : 2;
    hook_have = 0;
    hook_pos = hook_frac = 0;
    if (!is_open) {
        for (int i = 0; i < MAX_CHANNELS; i++) {
            channels[i].volume = MIX_MAX_VOLUME;
            channels[i].tag = -1;
            channels[i].gain_l = channels[i].gain_r = 256;
        }
    }
    is_open = 1;
    return 0;
}

void Mix_CloseAudio(void) {
    LOCKED();
    for (int i = 0; i < MAX_CHANNELS; i++) channels[i].chunk = NULL;
    hook_fn = NULL;
    is_open = 0;
}

int Mix_QuerySpec(int *frequency, Uint16 *format, int *nch) {
    LOCKED();
    if (frequency) *frequency = hook_rate;
    if (format) *format = hook_format;
    if (nch) *nch = hook_channels;
    return is_open;
}

int Mix_AllocateChannels(int n) {
    LOCKED();
    if (n < 0) return num_channels;
    if (n > MAX_CHANNELS) n = MAX_CHANNELS;
    for (int i = n; i < num_channels; i++) channels[i].chunk = NULL;
    num_channels = n;
    return n;
}

int Mix_ReserveChannels(int num) {
    LOCKED();
    reserved = num < 0 ? 0 : (num > num_channels ? num_channels : num);
    return reserved;
}

int Mix_GroupChannel(int which, int tag) {
    LOCKED();
    if (which < 0 || which >= num_channels) return 0;
    channels[which].tag = tag;
    return 1;
}

int Mix_GroupChannels(int from, int to, int tag) {
    LOCKED();
    int n = 0;
    for (int i = from; i <= to; i++) n += Mix_GroupChannel(i, tag);
    return n;
}

int Mix_GroupAvailable(int tag) {
    LOCKED();
    for (int i = 0; i < num_channels; i++)
        if ((tag == -1 || channels[i].tag == tag) && !channels[i].chunk) return i;
    return -1;
}

/* ---- chunks --------------------------------------------------------- */

static Uint32 le32(const Uint8 *p) { return (Uint32)p[0] | (Uint32)p[1] << 8 | (Uint32)p[2] << 16 | (Uint32)p[3] << 24; }
static Uint16 le16(const Uint8 *p) { return (Uint16)(p[0] | p[1] << 8); }

Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc) {
    Mix_Chunk *c = NULL;
    Uint8 h[12];
    if (!src) return NULL;
    if (SDL_RWread(src, h, 1, 12) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        Mix_SetError("not a WAV");
        goto out;
    }
    int bits = 0, nch = 0;
    Uint32 rate = 0;
    for (;;) {
        Uint8 ck[8];
        if (SDL_RWread(src, ck, 1, 8) != 8) {
            Mix_SetError("WAV: no data");
            goto out;
        }
        Uint32 len = le32(ck + 4);
        if (!memcmp(ck, "fmt ", 4)) {
            Uint8 f[16];
            if (len < 16 || SDL_RWread(src, f, 1, 16) != 16) goto out;
            if (le16(f) != 1) {
                Mix_SetError("WAV: not PCM");
                goto out;
            }
            nch = le16(f + 2);
            rate = le32(f + 4);
            bits = le16(f + 14);
            if (len > 16) SDL_RWseek(src, (int)((len - 16 + 1) & ~1u), RW_SEEK_CUR);
        } else if (!memcmp(ck, "data", 4)) {
            if (!rate || (bits != 8 && bits != 16) || (nch != 1 && nch != 2)) {
                Mix_SetError("WAV: %d bits, %d channels", bits, nch);
                goto out;
            }
            c = (Mix_Chunk *)calloc(1, sizeof(Mix_Chunk));
            Uint8 *buf = (Uint8 *)malloc(len ? len : 1);
            if (!c || !buf) {
                free(c);
                free(buf);
                c = NULL;
                Mix_SetError("out of memory");
                goto out;
            }
            int got = SDL_RWread(src, buf, 1, (int)len);
            if (got < 0) got = 0;
            c->allocated = 1;
            c->abuf = buf;
            c->alen = (Uint32)got;
            c->volume = MIX_MAX_VOLUME;
            c->bits = (Uint8)bits;
            c->channels = (Uint8)nch;
            c->rate = rate;
            c->frames = (Uint32)got / (Uint32)(bits / 8 * nch);
            goto out;
        } else {
            SDL_RWseek(src, (int)((len + 1) & ~1u), RW_SEEK_CUR);
        }
    }
out:
    if (freesrc) SDL_RWclose(src);
    return c;
}

Mix_Chunk *FMix_ChunkAt(const Uint8 *pcm, Uint32 bytes, int bits, int channels, Uint32 rate) {
    if ((bits != 8 && bits != 16) || (channels != 1 && channels != 2) || !rate) return NULL;
    Mix_Chunk *c = (Mix_Chunk *)calloc(1, sizeof(Mix_Chunk));
    if (!c) return NULL;
    c->allocated = 0;
    c->abuf = (Uint8 *)pcm;
    c->alen = bytes;
    c->volume = MIX_MAX_VOLUME;
    c->bits = (Uint8)bits;
    c->channels = (Uint8)channels;
    c->rate = rate;
    c->frames = bytes / (Uint32)(bits / 8 * channels);
    return c;
}

void Mix_FreeChunk(Mix_Chunk *chunk) {
    LOCKED();
    if (!chunk) return;
    for (int i = 0; i < MAX_CHANNELS; i++)
        if (channels[i].chunk == chunk) channels[i].chunk = NULL;
    if (chunk->allocated) free(chunk->abuf);
    free(chunk);
}

/* ---- playing -------------------------------------------------------- */

int Mix_PlayChannel(int ch, Mix_Chunk *chunk, int loops) {
    LOCKED();
    if (!is_open) return Mix_SetError("audio not open");
    if (!chunk || !chunk->frames) return Mix_SetError("no chunk");
    if (ch < 0) {
        for (int i = reserved; i < num_channels; i++)
            if (!channels[i].chunk) {
                ch = i;
                break;
            }
        if (ch < 0) return Mix_SetError("no free channel");
    }
    if (ch >= num_channels) return Mix_SetError("no channel %d", ch);
    channel_t *c = &channels[ch];
    c->chunk = chunk;
    c->pos = c->frac = 0;
    c->loops = loops;
    c->fade_total = c->fade_left = 0;
    c->gain_l = c->gain_r = 256;
    return ch;
}

int Mix_HaltChannel(int ch) {
    LOCKED();
    for (int i = 0; i < num_channels; i++)
        if (ch < 0 || ch == i) channels[i].chunk = NULL;
    return 0;
}

int Mix_Playing(int ch) {
    LOCKED();
    if (ch >= 0) return ch < num_channels && channels[ch].chunk != NULL;
    int n = 0;
    for (int i = 0; i < num_channels; i++) n += channels[i].chunk != NULL;
    return n;
}

int FMix_Active(void) { return Mix_Playing(-1); }

int Mix_Volume(int ch, int volume) {
    LOCKED();
    if (ch < 0) {
        int sum = 0;
        for (int i = 0; i < num_channels; i++) {
            sum += channels[i].volume;
            if (volume >= 0) channels[i].volume = volume > MIX_MAX_VOLUME ? MIX_MAX_VOLUME : volume;
        }
        return num_channels ? sum / num_channels : 0;
    }
    if (ch >= num_channels) return 0;
    int old = channels[ch].volume;
    if (volume >= 0) channels[ch].volume = volume > MIX_MAX_VOLUME ? MIX_MAX_VOLUME : volume;
    return old;
}

static unsigned out_rate_seen = 44100;

int Mix_FadeOutChannel(int which, int ms) {
    LOCKED();
    int n = 0;
    for (int i = 0; i < num_channels; i++) {
        channel_t *c = &channels[i];
        if ((which < 0 || which == i) && c->chunk) {
            c->fade_total = c->fade_left = (Uint32)((unsigned)ms * out_rate_seen / 1000u) + 1;
            n++;
        }
    }
    return n;
}

/* angle: 0 ahead, 90 right, 270 left; distance 0 (near) .. 255 */
int Mix_SetPosition(int ch, Sint16 angle, Uint8 distance) {
    LOCKED();
    if (ch < 0 || ch >= num_channels) return 0;
    float a = (float)angle * 3.14159265f / 180.0f;
    float pan = sinf(a); /* -1 left .. 1 right */
    float near = 1.0f - (float)distance / 255.0f;
    channels[ch].gain_l = (int)(256.0f * near * (pan > 0 ? 1.0f - pan : 1.0f));
    channels[ch].gain_r = (int)(256.0f * near * (pan < 0 ? 1.0f + pan : 1.0f));
    return 1;
}

/* ---- music: the hook only ------------------------------------------- */

Mix_Music *Mix_LoadMUS(const char *file) {
    (void)file;
    Mix_SetError("music files are not played here (Adlib only)");
    return NULL;
}
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *rw) { return Mix_LoadMUS(rw ? "" : NULL); }
void Mix_FreeMusic(Mix_Music *music) { (void)music; }
int Mix_PlayMusic(Mix_Music *music, int loops) {
    (void)music;
    (void)loops;
    return Mix_SetError("no music");
}
int Mix_HaltMusic(void) { return 0; }
void Mix_PauseMusic(void) { music_paused = 1; }
void Mix_ResumeMusic(void) { music_paused = 0; }
int Mix_FadeOutMusic(int ms) {
    (void)ms;
    return 0;
}
int Mix_VolumeMusic(int volume) {
    LOCKED();
    int old = music_volume;
    if (volume >= 0) music_volume = volume > MIX_MAX_VOLUME ? MIX_MAX_VOLUME : volume;
    return old;
}
Mix_MusicType Mix_GetMusicType(const Mix_Music *music) {
    (void)music;
    return MUS_NONE;
}
void Mix_HookMusic(void (*fn)(void *, Uint8 *, int), void *arg) {
    LOCKED();
    hook_fn = fn;
    hook_arg = arg;
    hook_have = 0;
    hook_pos = hook_frac = 0;
}
void Mix_HookMusicFinished(void (*fn)(void)) { (void)fn; }

/* one more block from the hook into hook_buf, after the last frame kept */
static void hook_refill(void) {
    int bps = hook_format == AUDIO_S16SYS ? 2 : 1;
    int len = HOOK_BLOCK * hook_channels * bps;
    memset(hook_raw, hook_format == AUDIO_U8 ? 0x80 : 0, (size_t)len);
    if (hook_fn && !music_paused) hook_fn(hook_arg, hook_raw, len);
    /* keep the last frame: interpolation runs across the blocks */
    if (hook_have) {
        hook_buf[0] = hook_buf[(hook_have - 1) * 2];
        hook_buf[1] = hook_buf[(hook_have - 1) * 2 + 1];
        hook_have = 1;
    }
    for (int i = 0; i < HOOK_BLOCK; i++) {
        int l, r;
        if (bps == 2) {
            const Sint16 *s = (const Sint16 *)hook_raw;
            l = s[i * hook_channels];
            r = s[i * hook_channels + hook_channels - 1];
        } else if (hook_format == AUDIO_U8) {
            l = (hook_raw[i * hook_channels] - 128) << 8;
            r = (hook_raw[i * hook_channels + hook_channels - 1] - 128) << 8;
        } else {
            l = (Sint8)hook_raw[i * hook_channels] << 8;
            r = (Sint8)hook_raw[i * hook_channels + hook_channels - 1] << 8;
        }
        hook_buf[hook_have * 2] = (Sint16)l;
        hook_buf[hook_have * 2 + 1] = (Sint16)r;
        hook_have++;
    }
}

/* ---- the mix -------------------------------------------------------- */

static inline int clip16(int v) { return v < -32768 ? -32768 : (v > 32767 ? 32767 : v); }

/* frame i of a chunk, both channels as 16-bit */
static inline void chunk_frame(const Mix_Chunk *k, Uint32 i, int *l, int *r) {
    if (k->bits == 8) {
        const Uint8 *p = k->abuf + i * k->channels;
        *l = (p[0] - 128) << 8;
        *r = (p[k->channels - 1] - 128) << 8;
    } else {
        const Sint16 *p = (const Sint16 *)k->abuf + i * k->channels;
        *l = p[0];
        *r = p[k->channels - 1];
    }
}

void FMix_Render(uint32_t *out, unsigned frames, unsigned rate) {
    LOCKED();
    static int acc[2 * 256];
    out_rate_seen = rate;
    while (frames) {
        unsigned n = frames > 256 ? 256 : frames;
        memset(acc, 0, sizeof(int) * 2 * n);
        if (is_open && hook_fn) {
            Uint32 step = (Uint32)(((uint64_t)hook_rate << 16) / rate);
            int vol = music_volume;
            for (unsigned i = 0; i < n; i++) {
                while (hook_have < 2 || hook_pos + 1 >= (Uint32)hook_have) {
                    if (hook_have >= 2) hook_pos -= (Uint32)(hook_have - 1);
                    hook_refill();
                }
                int f = (int)(hook_frac >> 1); /* 15 bits */
                const Sint16 *a = &hook_buf[hook_pos * 2];
                int l = a[0] + (((a[2] - a[0]) * f) >> 15);
                int r = a[1] + (((a[3] - a[1]) * f) >> 15);
                acc[i * 2] += l * vol >> 7;
                acc[i * 2 + 1] += r * vol >> 7;
                hook_frac += step;
                hook_pos += hook_frac >> 16;
                hook_frac &= 0xffff;
            }
        }
        for (int c = 0; is_open && c < num_channels; c++) {
            channel_t *ch = &channels[c];
            Mix_Chunk *k = ch->chunk;
            if (!k) continue;
            Uint32 step = (Uint32)(((uint64_t)k->rate << 16) / rate);
            int vol = k->volume * ch->volume; /* 0..16384 */
            int gl = vol * ch->gain_l >> 8, gr = vol * ch->gain_r >> 8;
            for (unsigned i = 0; i < n; i++) {
                if (ch->pos >= k->frames) {
                    if (ch->loops == 0) {
                        ch->chunk = NULL;
                        break;
                    }
                    if (ch->loops > 0) ch->loops--;
                    ch->pos = 0;
                }
                int l0, r0, l1, r1;
                chunk_frame(k, ch->pos, &l0, &r0);
                if (ch->pos + 1 < k->frames)
                    chunk_frame(k, ch->pos + 1, &l1, &r1);
                else
                    l1 = l0, r1 = r0;
                int f = (int)(ch->frac >> 1);
                int l = l0 + (((l1 - l0) * f) >> 15);
                int r = r0 + (((r1 - r0) * f) >> 15);
                int fl = gl, fr = gr;
                if (ch->fade_total) {
                    fl = (int)((int64_t)gl * ch->fade_left / ch->fade_total);
                    fr = (int)((int64_t)gr * ch->fade_left / ch->fade_total);
                    if (!--ch->fade_left) {
                        ch->chunk = NULL;
                        break;
                    }
                }
                acc[i * 2] += l * fl >> 14;
                acc[i * 2 + 1] += r * fr >> 14;
                ch->frac += step;
                ch->pos += ch->frac >> 16;
                ch->frac &= 0xffff;
            }
        }
        for (unsigned i = 0; i < n; i++)
            out[i] = (uint16_t)clip16(acc[i * 2]) | (uint32_t)(uint16_t)clip16(acc[i * 2 + 1]) << 16;
        out += n;
        frames -= n;
    }
}
