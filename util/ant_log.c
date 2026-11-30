/* AntTools helpers: logging and environment variables (ant_util.h). */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "ant_util.h"

uint32_t ant_log_mask = ANT_LOG_ALWAYS;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *file;
static AntLogDesc desc;
static double t0;
static char last[512];          /* the line before, for collapsing repeats */
static unsigned repeats;
static uint32_t last_cat;

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

int ant_log_open(const AntLogDesc *d)
{
    pthread_mutex_lock(&lock);
    desc = d ? *d : (AntLogDesc){0};
    t0 = now();
    if (file)
        fclose(file);
    file = NULL;
    int ok = 1;
    if (desc.path && *desc.path) {
        ant_mkdirs_for(desc.path);
        file = fopen(desc.path, "w");
        ok = file != NULL;
    }
    desc.path = NULL;                               /* (not kept: the caller's string) */
    pthread_mutex_unlock(&lock);
    if (!ok)
        fprintf(stderr, "log: cannot write %s: on stderr only\n", d->path);
    return ok;
}

/* one finished line to where it goes (lock held) */
static void emit(uint32_t cat, const char *line)
{
    if (file) {
        fputs(line, file);
        fflush(file);
    }
    if (!file || desc.stderr_all || (cat & ANT_LOG_ALWAYS))
        fputs(line, stderr);
}

static void stamp(char *buf, size_t n)
{
    buf[0] = 0;
    if (desc.no_stamp)
        return;
    double t = desc.clock ? desc.clock() : now() - t0;
    if (desc.thread)
        snprintf(buf, n, "%9.3f [%d] ", t, desc.thread());
    else
        snprintf(buf, n, "%9.3f ", t);
}

static void flush_repeats(void)
{
    if (repeats) {
        char st[64], line[160];
        stamp(st, sizeof st);
        snprintf(line, sizeof line, "%s(the line before %u more time%s)\n", st, repeats, repeats == 1 ? "" : "s");
        emit(last_cat, line);
        repeats = 0;
    }
}

void ant_vlogf(uint32_t cat, const char *fmt, va_list ap)
{
    char msg[2048];
    vsnprintf(msg, sizeof msg, fmt, ap);
    size_t k = strlen(msg);
    while (k && msg[k - 1] == '\n')                 /* (one newline, whether given or not) */
        msg[--k] = 0;
    pthread_mutex_lock(&lock);
    if (!strncmp(msg, last, sizeof last - 1) && k < sizeof last - 1 && last_cat == cat) {
        repeats++;                                  /* the same line again: counted, said once */
        pthread_mutex_unlock(&lock);
        return;
    }
    flush_repeats();
    snprintf(last, sizeof last, "%.*s", (int)sizeof last - 1, msg);
    last_cat = cat;
    char st[64], line[sizeof st + sizeof msg + 2];
    stamp(st, sizeof st);
    snprintf(line, sizeof line, "%s%s\n", st, msg);
    emit(cat, line);
    pthread_mutex_unlock(&lock);
}

void ant_logf(uint32_t cat, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ant_vlogf(cat, fmt, ap);
    va_end(ap);
}

void ant_log_close(void)
{
    pthread_mutex_lock(&lock);
    flush_repeats();
    last[0] = 0;
    if (file)
        fclose(file);
    file = NULL;
    pthread_mutex_unlock(&lock);
}

uint32_t ant_log_parse(const char *list, const AntLogCat *cats, int ncats)
{
    uint32_t m = ANT_LOG_ALWAYS;
    if (!list)
        return m;
    char *copy = strdup(list), *save = NULL;
    for (char *t = strtok_r(copy, ", \t", &save); t; t = strtok_r(NULL, ", \t", &save)) {
        int hit = 0;
        if (!strcasecmp(t, "all")) {
            for (int i = 0; i < ncats; i++)
                m |= cats[i].bit;
            hit = 1;
        }
        for (int i = 0; i < ncats && !hit; i++)
            if (!strcasecmp(t, cats[i].name)) {
                m |= cats[i].bit;
                hit = 1;
            }
        if (!hit)
            ant_logf(ANT_LOG_ALWAYS, "log: no category \"%s\"", t);
    }
    free(copy);
    return m;
}

const char *ant_env(const char *prefix, const char *name)
{
    char k[256];
    if (prefix && *prefix)
        snprintf(k, sizeof k, "%s_%s", prefix, name);
    else
        snprintf(k, sizeof k, "%s", name);
    return getenv(k);
}

int ant_env_on(const char *prefix, const char *name)
{
    const char *v = ant_env(prefix, name);
    return v && *v && strcmp(v, "0") && strcasecmp(v, "off") && strcasecmp(v, "no") && strcasecmp(v, "false");
}
