/* AntTools helpers: WAV recording (ant_util.h). RIFF/WAVE, PCM 16-bit, little-endian whatever the
   host; the header rewritten every second of audio and at close. */
#define _GNU_SOURCE
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include "ant_util.h"

#define MAX_DATA 0xffffffd3u            /* the RIFF size field's limit, less the header */

struct AntWav {
    pthread_mutex_t lock;
    FILE *f;
    int rate, channels;
    uint64_t frames, max_frames, since_header;
};

static void le16(uint8_t *o, uint32_t v) { o[0] = (uint8_t)v, o[1] = (uint8_t)(v >> 8); }
static void le32(uint8_t *o, uint32_t v) { le16(o, v & 0xffff), le16(o + 2, v >> 16); }

/* the 44-byte header at the start, the file position kept (lock held) */
static void header(AntWav *w)
{
    uint64_t bytes = w->frames * (uint64_t)w->channels * 2;
    uint32_t data = bytes > MAX_DATA ? MAX_DATA : (uint32_t)bytes;
    uint8_t h[44];
    memcpy(h, "RIFF", 4);
    le32(h + 4, 36 + data);
    memcpy(h + 8, "WAVEfmt ", 8);
    le32(h + 16, 16);
    le16(h + 20, 1);                                /* PCM */
    le16(h + 22, (uint32_t)w->channels);
    le32(h + 24, (uint32_t)w->rate);
    le32(h + 28, (uint32_t)(w->rate * w->channels * 2));
    le16(h + 32, (uint32_t)(w->channels * 2));
    le16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    le32(h + 40, data);
    long pos = ftell(w->f);
    fseek(w->f, 0, SEEK_SET);
    fwrite(h, 1, 44, w->f);
    fseek(w->f, pos < 44 ? 44 : pos, SEEK_SET);
    fflush(w->f);
    w->since_header = 0;
}

AntWav *ant_wav_open(const char *path, int rate, int channels, double max_secs)
{
    if (!path || rate <= 0 || channels <= 0 || channels > 32 || !ant_mkdirs_for(path))
        return NULL;
    AntWav *w = calloc(1, sizeof *w);
    if (!w)
        return NULL;
    w->f = fopen(path, "wb");
    if (!w->f) {
        free(w);
        return NULL;
    }
    pthread_mutex_init(&w->lock, NULL);
    w->rate = rate, w->channels = channels;
    uint64_t cap = MAX_DATA / (2u * (unsigned)channels);
    w->max_frames = max_secs > 0 && max_secs * rate < (double)cap ? (uint64_t)(max_secs * rate) : cap;
    header(w);
    return w;
}

/* count frames of 16-bit samples (lock held) */
static void put_s16(AntWav *w, const int16_t *s, int count)
{
    if (!w->f || count <= 0)
        return;
    if (w->frames + (uint64_t)count > w->max_frames)
        count = (int)(w->max_frames - w->frames);
    if (count <= 0)
        return;
    size_t n = (size_t)count * w->channels;
    uint8_t buf[4096];
    for (size_t i = 0; i < n;) {
        size_t k = 0;
        for (; i < n && k + 2 <= sizeof buf; i++, k += 2)
            le16(buf + k, (uint16_t)s[i]);
        fwrite(buf, 1, k, w->f);
    }
    w->frames += (uint64_t)count;
    w->since_header += (uint64_t)count;
    if (w->since_header >= (uint64_t)w->rate || w->frames >= w->max_frames)
        header(w);
}

void ant_wav_s16(AntWav *w, const int16_t *frames, int count)
{
    if (!w)
        return;
    pthread_mutex_lock(&w->lock);
    put_s16(w, frames, count);
    pthread_mutex_unlock(&w->lock);
}

void ant_wav_f32(AntWav *w, const float *frames, int count)
{
    if (!w || count <= 0)
        return;
    int16_t s[1024];
    int per = (int)(sizeof s / sizeof *s) / w->channels;
    pthread_mutex_lock(&w->lock);
    for (int done = 0; done < count;) {
        int k = count - done < per ? count - done : per;
        for (int i = 0; i < k * w->channels; i++) {
            float v = frames[(size_t)done * w->channels + i];
            v = v != v ? 0 : v > 1 ? 1 : v < -1 ? -1 : v;   /* (NaN: silence) */
            s[i] = (int16_t)lrintf(v * 32767.0f);
        }
        put_s16(w, s, k);
        done += k;
    }
    pthread_mutex_unlock(&w->lock);
}

double ant_wav_secs(const AntWav *w)
{
    return w ? (double)__atomic_load_n(&w->frames, __ATOMIC_RELAXED) / w->rate : 0;
}

static void finish(AntWav *w)
{
    if (w->f) {
        header(w);
        fclose(w->f);
        w->f = NULL;
    }
}

void ant_wav_close(AntWav *w)
{
    if (!w)
        return;
    pthread_mutex_lock(&w->lock);
    finish(w);
    pthread_mutex_unlock(&w->lock);
    pthread_mutex_destroy(&w->lock);
    free(w);
}

int ant_wav_close_nowait(AntWav *w, int wait_ms)
{
    if (!w)
        return 1;
    for (int t = 0;; t++) {
        if (pthread_mutex_trylock(&w->lock) == 0) {
            finish(w);                              /* (the object stays: another thread may still hold it) */
            pthread_mutex_unlock(&w->lock);
            return 1;
        }
        if (t >= wait_ms)
            return 0;
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
}
