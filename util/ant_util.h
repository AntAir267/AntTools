/* AntTools helpers: PNG and WAV writers, logging, paths. Four files, each usable alone:
 *   ant_path.c   the user/cache/config folder (XDG, Windows, macOS, portable mode, an env
 *                override), mkdir -p, joining, case-insensitive lookup of game files, atomic writes
 *   ant_log.c    categories, a file and stderr, timestamps (a virtual clock in tests), repeated
 *                lines collapsed, log-once; <PREFIX>_<NAME> environment variables
 *   ant_png.c    PNG screenshots: RGBA/BGRA/RGB/BGR/grey, any stride, written atomically; stored
 *                (no library) or deflated with zlib when built with -DANT_PNG_ZLIB -lz
 *   ant_wav.c    a WAV recording: 16-bit PCM, any rate and channel count, from s16 or float;
 *                the header kept current so a killed run still plays; locked; a 4 GB cap
 * (ant_png.c and ant_wav.c write through ant_path.c's helpers; link it with them.)
 *
 * Merged from what the toolkits each wrote (2026-11-30 survey): AntiStatic's LOG categories,
 * logfile rule and resolve_ci; AntStation's dependency-free PNG and repeated-line collapse; Ant2DS's
 * endian-safe WAV header; AntBox's save-folder rules, portable mode, fold_case and WAV recorder.
 * Written fresh here (standard formats), so no other project's notice applies. Unlicense. */
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* ================================================================== paths (ant_path.c) */
enum { ANT_DIR_DATA, ANT_DIR_CACHE, ANT_DIR_CONFIG };
/* the folder for kind, made if missing (mkdir -p); 0 if none could be had (no HOME, say).
 *   <env_prefix>_USER_DIR set: that folder (DATA; CACHE and CONFIG are "cache" and "config" in it)
 *   portable: portable.txt or a data/ folder beside the program (beside $APPIMAGE in an
 *             AppImage): data/, data/cache, data/config
 *   Linux:    $XDG_DATA_HOME|~/.local/share, $XDG_CACHE_HOME|~/.cache, $XDG_CONFIG_HOME|~/.config
 *             + /<name>
 *   Windows:  %APPDATA%\<name>; cache %LOCALAPPDATA%\<name>\cache; config %APPDATA%\<name>
 *   macOS:    ~/Library/Application Support/<name>; ~/Library/Caches/<name>
 * Separators are '/' (Windows takes them). */
int ant_dir(int kind, const char *name, const char *env_prefix, char *out, size_t n);
int ant_portable(char *dir, size_t n);                    /* 1 and data/'s path when portable */
int ant_exe_dir(char *out, size_t n);                     /* the program's folder ($APPIMAGE's) */

int ant_mkdirs(const char *dir);                          /* mkdir -p; 0 on failure */
int ant_mkdirs_for(const char *file);                     /* the folders a file goes in */
/* a/b with one separator; 0 if it doesn't fit (out is then "") */
int ant_join(char *out, size_t n, const char *a, const char *b);
/* rel under base, each part matched without regard to case (game files from discs and Windows
   installs): an exact match is preferred; parts that don't exist are kept as given (a file
   about to be made). Doubled separators and backslashes are taken. 1 if the whole path exists. */
int ant_find_ci(const char *base, const char *rel, char *out, size_t n);
/* data written to path through a temporary file of this process's own, synced and renamed over
   (the old file or the new one, never half). Its folders are made. 1 written. */
int ant_write_atomic(const char *path, const void *data, size_t len);

/* ================================================================== logging (ant_log.c) */
/* Categories are the toolkit's own bits (AntiStatic's LOG_API, LOG_FILE...); ANT_LOG_ALWAYS is
   always on. ANT_LOG(cat, ...) costs one test when cat is off. */
#define ANT_LOG_ALWAYS 0x40000000u
extern uint32_t ant_log_mask;
#define ANT_LOG(cat, ...) do { if (ant_log_mask & (cat)) ant_logf((cat), __VA_ARGS__); } while (0)
/* once per call site (a warning that would repeat every frame) */
#define ANT_LOG_ONCE(cat, ...) do { static int ant_once_; if ((ant_log_mask & (cat)) && \
    !__atomic_exchange_n(&ant_once_, 1, __ATOMIC_RELAXED)) ant_logf((cat), __VA_ARGS__); } while (0)

typedef struct {
    const char *path;            /* a log file (folders made); NULL: stderr only */
    int stderr_all;              /* with a file: everything on stderr too (else ANT_LOG_ALWAYS only) */
    double (*clock)(void);       /* seconds for the stamp (a virtual clock in --test runs); NULL:
                                    since ant_log_open, monotonic */
    int (*thread)(void);         /* a thread number for the stamp; NULL: none */
    int no_stamp;                /* lines as given */
} AntLogDesc;
int ant_log_open(const AntLogDesc *d);                    /* 0 if the file couldn't be opened (stderr then) */
void ant_logf(uint32_t cat, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void ant_vlogf(uint32_t cat, const char *fmt, va_list ap);
void ant_log_close(void);
/* "api,file,sound" or "all" against the toolkit's names: the bits (plus ANT_LOG_ALWAYS);
   unknown names are logged and skipped */
typedef struct { const char *name; uint32_t bit; } AntLogCat;
uint32_t ant_log_parse(const char *list, const AntLogCat *cats, int ncats);
/* <prefix>_<name> from the environment ("MCLR", "SOUND_WAV" -> MCLR_SOUND_WAV); NULL unset */
const char *ant_env(const char *prefix, const char *name);
int ant_env_on(const char *prefix, const char *name);     /* set and not "", "0", "off", "no" */

/* ================================================================== PNG (ant_png.c) */
enum { ANT_PX_RGBA, ANT_PX_BGRA, ANT_PX_RGB, ANT_PX_BGR, ANT_PX_GREY };
#define ANT_PNG_ALPHA 1          /* keep alpha (RGBA/BGRA in): else RGB out */
/* w x h pixels at px, stride bytes per row (0: packed), written atomically (folders made).
   The bytes depend only on the pixels, so hashes of shots compare run to run. 1 written. */
int ant_png_write(const char *path, const void *px, int w, int h, int stride, int fmt, int flags);
/* the same PNG into memory (malloc'd; *len its size); NULL on failure */
uint8_t *ant_png_encode(const void *px, int w, int h, int stride, int fmt, int flags, size_t *len);
uint32_t ant_crc32(uint32_t crc, const void *data, size_t n);   /* (zlib's; 0 to start) */

/* ================================================================== WAV (ant_wav.c) */
typedef struct AntWav AntWav;
/* a recording at path: 16-bit PCM, rate Hz, channels (1, 2, 6...). max_secs > 0: it stops there
   (a test's cap). The header is rewritten every second of audio and at close, so a run that is
   killed leaves a file that plays. Thread-safe. NULL if it can't be made. */
AntWav *ant_wav_open(const char *path, int rate, int channels, double max_secs);
void ant_wav_s16(AntWav *w, const int16_t *frames, int count);        /* count frames, interleaved */
void ant_wav_f32(AntWav *w, const float *frames, int count);          /* -1..1, clamped and rounded */
double ant_wav_secs(const AntWav *w);                                 /* recorded so far */
void ant_wav_close(AntWav *w);
/* from a watchdog or signal path: closes only if the lock comes within wait_ms; 1 closed */
int ant_wav_close_nowait(AntWav *w, int wait_ms);
