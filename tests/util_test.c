/* Tests for util/: make -C tests util. Writes under UTIL_TEST_DIR (default ../work/tests/util);
   the PNGs it writes are checked again by check_png.py with Python's own zlib. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../util/ant_util.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char root[512];
static char *at(const char *rel)
{
    static char b[4][1024];
    static int i;
    i = (i + 1) & 3;
    ant_join(b[i], sizeof b[i], root, rel);
    return b[i];
}

static char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long k = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *d = malloc((size_t)k + 1);
    *n = fread(d, 1, (size_t)k, f);
    d[*n] = 0;
    fclose(f);
    return d;
}

static void touch(const char *p) { ant_mkdirs_for(p); FILE *f = fopen(p, "w"); if (f) fclose(f); }

static void paths(void)
{
    char o[256];
    CHECK(ant_join(o, sizeof o, "a/", "/b") && !strcmp(o, "a/b"));
    CHECK(ant_join(o, sizeof o, "/", "x") && !strcmp(o, "/x"));
    CHECK(ant_join(o, sizeof o, "", "x") && !strcmp(o, "x"));
    CHECK(ant_join(o, sizeof o, "a", "") && !strcmp(o, "a"));
    CHECK(!ant_join(o, 4, "abc", "def") && !o[0]);
    CHECK(ant_mkdirs(at("m/n/o")));
    struct stat st;
    CHECK(stat(at("m/n/o"), &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(ant_mkdirs_for(at("p/q/file.txt")) && stat(at("p/q"), &st) == 0);
    CHECK(ant_write_atomic(at("w/deep/file.bin"), "hello", 5));
    size_t n;
    char *d = slurp(at("w/deep/file.bin"), &n);
    CHECK(d && n == 5 && !memcmp(d, "hello", 5));
    free(d);
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.%ld.new", at("w/deep/file.bin"), (long)getpid());
    CHECK(access(tmp, F_OK) != 0);

    /* case-insensitive lookup, exact preferred */
    touch(at("ci/Data/Sub/File.TXT"));
    touch(at("ci/Data/Sub/file.txt"));
    touch(at("ci/Data/Sub/Other.Dat"));
    char want[1100];
    CHECK(ant_find_ci(at("ci"), "data\\SUB//other.dat", o, sizeof o));
    ant_join(want, sizeof want, at("ci"), "Data/Sub/Other.Dat");
    CHECK(!strcmp(o, want));
    CHECK(ant_find_ci(at("ci"), "DATA/sub/file.txt", o, sizeof o));
    ant_join(want, sizeof want, at("ci"), "Data/Sub/file.txt");   /* (the exact spelling wins) */
    CHECK(!strcmp(o, want));
    CHECK(!ant_find_ci(at("ci"), "data/NEW/thing.sav", o, sizeof o));
    ant_join(want, sizeof want, at("ci"), "Data/NEW/thing.sav");   /* (what doesn't exist: as given) */
    CHECK(!strcmp(o, want));
}

static void dirs(void)
{
    char o[1024], want[1024];
    setenv("HOME", at("home"), 1);
    unsetenv("XDG_DATA_HOME"), unsetenv("XDG_CACHE_HOME"), unsetenv("XDG_CONFIG_HOME"), unsetenv("UTEST_USER_DIR");
    CHECK(ant_dir(ANT_DIR_DATA, "game", "UTEST", o, sizeof o));
    ant_join(want, sizeof want, at("home"), ".local/share/game");
    CHECK(!strcmp(o, want));
    CHECK(ant_dir(ANT_DIR_CACHE, "game", NULL, o, sizeof o));
    ant_join(want, sizeof want, at("home"), ".cache/game");
    CHECK(!strcmp(o, want));
    setenv("XDG_CONFIG_HOME", at("xdgconf"), 1);
    CHECK(ant_dir(ANT_DIR_CONFIG, "game", NULL, o, sizeof o));
    ant_join(want, sizeof want, at("xdgconf"), "game");
    CHECK(!strcmp(o, want));
    setenv("UTEST_USER_DIR", at("own"), 1);
    CHECK(ant_dir(ANT_DIR_CACHE, "game", "UTEST", o, sizeof o));
    ant_join(want, sizeof want, at("own"), "cache");
    CHECK(!strcmp(o, want));
    struct stat st;
    CHECK(stat(want, &st) == 0);                   /* made */
    unsetenv("UTEST_USER_DIR"), unsetenv("XDG_CONFIG_HOME"), unsetenv("HOME");
    CHECK(!ant_dir(ANT_DIR_DATA, "game", NULL, o, sizeof o));   /* no HOME: none, not "/.local" */
    CHECK(ant_exe_dir(o, sizeof o) && o[0]);
    char p[64];
    CHECK(!ant_portable(p, sizeof p));             /* (the test binary has no portable.txt) */
}

static double vclock;
static double fake_clock(void) { return vclock; }

static void logging(void)
{
    enum { CAT_A = 1, CAT_B = 2 };
    static const AntLogCat cats[] = {{"alpha", CAT_A}, {"beta", CAT_B}};
    AntLogDesc d = {.path = at("log/run.log"), .clock = fake_clock};
    CHECK(ant_log_open(&d));
    ant_log_mask = ant_log_parse("alpha,nope", cats, 2);
    CHECK(ant_log_mask == (ANT_LOG_ALWAYS | CAT_A));
    vclock = 1.5;
    ANT_LOG(CAT_A, "one %d", 1);
    ANT_LOG(CAT_B, "hidden");
    for (int i = 0; i < 3; i++)
        ANT_LOG(CAT_A, "same\n");
    vclock = 2;
    for (int i = 0; i < 4; i++)
        ANT_LOG_ONCE(CAT_A, "once");
    ant_logf(ANT_LOG_ALWAYS, "end");
    ant_log_close();
    size_t n;
    char *got = slurp(at("log/run.log"), &n);
    const char *want =
        "    0.000 log: no category \"nope\"\n"
        "    1.500 one 1\n"
        "    1.500 same\n"
        "    2.000 (the line before 2 more times)\n"
        "    2.000 once\n"
        "    2.000 end\n";
    CHECK(got && !strcmp(got, want));
    if (got && strcmp(got, want)) printf("log was:\n%s", got);
    free(got);
    CHECK(ant_log_parse("all", cats, 2) == (ANT_LOG_ALWAYS | CAT_A | CAT_B));
    setenv("UTEST_SOUND_WAV", "x.wav", 1);
    setenv("UTEST_OFF", "off", 1);
    CHECK(!strcmp(ant_env("UTEST", "SOUND_WAV"), "x.wav") && ant_env_on("UTEST", "SOUND_WAV"));
    CHECK(!ant_env_on("UTEST", "OFF") && !ant_env_on("UTEST", "UNSET"));
}

static void png(void)
{
    CHECK(ant_crc32(0, "123456789", 9) == 0xcbf43926u);
    /* 3x2 BGRA with a stride of 16: red, green, blue / white, black, 50% grey with alpha */
    uint8_t px[2][16] = {{0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255},
                         {255, 255, 255, 255, 0, 0, 0, 255, 128, 128, 128, 64}};
    CHECK(ant_png_write(at("png/bgra_alpha.png"), px, 3, 2, 16, ANT_PX_BGRA, ANT_PNG_ALPHA));
    CHECK(ant_png_write(at("png/bgra_rgb.png"), px, 3, 2, 16, ANT_PX_BGRA, 0));
    uint8_t grey[4] = {0, 85, 170, 255};
    CHECK(ant_png_write(at("png/grey.png"), grey, 4, 1, 0, ANT_PX_GREY, 0));
    /* a big one: more than one stored block */
    int w = 300, h = 300;
    uint8_t *big = malloc((size_t)w * h * 3);
    for (int i = 0; i < w * h * 3; i++) big[i] = (uint8_t)(i * 7);
    CHECK(ant_png_write(at("png/big_rgb.png"), big, w, h, 0, ANT_PX_RGB, 0));
    size_t n1, n2;
    uint8_t *a = ant_png_encode(big, w, h, 0, ANT_PX_RGB, 0, &n1), *b = ant_png_encode(big, w, h, 0, ANT_PX_RGB, 0, &n2);
    CHECK(a && b && n1 == n2 && !memcmp(a, b, n1));   /* the same pixels, the same bytes */
    free(a), free(b), free(big);
    CHECK(!ant_png_encode(px, 0, 2, 0, ANT_PX_RGB, 0, &n1));
}

static void *writer(void *w)
{
    int16_t s[2 * 100] = {0};
    for (int i = 0; i < 240; i++) ant_wav_s16(w, s, 100);
    return NULL;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void wav(void)
{
    AntWav *w = ant_wav_open(at("wav/a.wav"), 48000, 2, 0);
    CHECK(w != NULL);
    int16_t s[2 * 1000];
    for (int i = 0; i < 2000; i++) s[i] = (int16_t)(i * 13);
    for (int i = 0; i < 60; i++) ant_wav_s16(w, s, 1000);   /* 1.25 s: the header rewritten once */
    size_t n;
    uint8_t *f = (uint8_t *)slurp(at("wav/a.wav"), &n);
    CHECK(f && !memcmp(f, "RIFF", 4) && !memcmp(f + 8, "WAVEfmt ", 8) && rd32(f + 40) >= 48000u * 4);
    free(f);
    float fl[4] = {2.0f, -2.0f, 0.5f, 0.0f / 0.0f};          /* clamped, rounded, NaN as silence */
    ant_wav_f32(w, fl, 2);
    pthread_t t[2];                                          /* two threads at once */
    pthread_create(&t[0], NULL, writer, w);
    pthread_create(&t[1], NULL, writer, w);
    pthread_join(t[0], NULL);
    pthread_join(t[1], NULL);
    CHECK(ant_wav_secs(w) > 2.24 && ant_wav_secs(w) < 2.26);
    ant_wav_close(w);
    f = (uint8_t *)slurp(at("wav/a.wav"), &n);
    uint32_t frames = 60000 + 2 + 48000;
    CHECK(f && n == 44 + frames * 4 && rd32(f + 40) == frames * 4 && rd32(f + 4) == 36 + frames * 4);
    CHECK(f && rd32(f + 24) == 48000 && f[22] == 2 && f[34] == 16);
    if (f) {
        const uint8_t *c = f + 44 + 60000 * 4;
        int16_t v[4];
        for (int i = 0; i < 4; i++) v[i] = (int16_t)(c[2 * i] | c[2 * i + 1] << 8);
        CHECK(v[0] == 32767 && v[1] == -32767 && v[2] == 16384 && v[3] == 0);
    }
    free(f);
    /* a cap: 0.1 s of mono 8 kHz, however much is sent */
    w = ant_wav_open(at("wav/capped.wav"), 8000, 1, 0.1);
    int16_t m[5000] = {0};
    ant_wav_s16(w, m, 5000);
    CHECK(ant_wav_close_nowait(w, 10));
    ant_wav_close(w);
    f = (uint8_t *)slurp(at("wav/capped.wav"), &n);
    CHECK(f && n == 44 + 800 * 2 && rd32(f + 40) == 1600);
    free(f);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *e = getenv("UTIL_TEST_DIR");
    snprintf(root, sizeof root, "%s", e && *e ? e : "../work/tests/util");
    paths();
    dirs();
    logging();
    png();
    wav();
    printf("%s (%d failed)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
