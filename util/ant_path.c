/* AntTools helpers: paths (ant_util.h). */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#define MKDIR(p) mkdir(p)
#define fsync _commit
#else
#define MKDIR(p) mkdir(p, 0755)
#endif
#include "ant_util.h"

static int is_sep(char c) { return c == '/' || c == '\\'; }

int ant_join(char *out, size_t n, const char *a, const char *b)
{
    if (!n)
        return 0;
    size_t la = a ? strlen(a) : 0;
    while (la > 1 && is_sep(a[la - 1]))
        la--;
    while (b && is_sep(*b))
        b++;
    int sep = b && *b && !is_sep(a[la - (la > 0)]);   /* (a root "/" has its separator) */
    int k = la ? snprintf(out, n, "%.*s%s%s", (int)la, a, sep ? "/" : "", b ? b : "")
               : snprintf(out, n, "%s", b ? b : "");
    if (k < 0 || (size_t)k >= n) {
        out[0] = 0;
        return 0;
    }
    return 1;
}

int ant_mkdirs(const char *dir)
{
    char p[4096];
    if (!dir || !*dir || snprintf(p, sizeof p, "%s", dir) >= (int)sizeof p)
        return 0;
    for (char *s = p + 1; *s; s++)
        if (is_sep(*s)) {
            char c = *s;
            *s = 0;
#ifdef _WIN32
            if (!(s - p == 2 && p[1] == ':'))       /* (not "C:") */
#endif
                MKDIR(p);
            *s = c;
        }
    if (MKDIR(p) != 0 && errno != EEXIST)
        return 0;
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int ant_mkdirs_for(const char *file)
{
    char p[4096];
    if (!file || snprintf(p, sizeof p, "%s", file) >= (int)sizeof p)
        return 0;
    char *s = p + strlen(p);
    while (s > p && !is_sep(s[-1]))
        s--;
    if (s <= p + 1)
        return 1;                                   /* (no folder, or "/") */
    s[-1] = 0;
    return ant_mkdirs(p);
}

int ant_write_atomic(const char *path, const void *data, size_t len)
{
    if (!path || !*path || !ant_mkdirs_for(path))
        return 0;
    char tmp[4200];
    snprintf(tmp, sizeof tmp, "%s.%ld.new", path, (long)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC
#ifdef _WIN32
                  | O_BINARY
#else
                  | O_CLOEXEC
#endif
                  , 0644);
    if (fd < 0)
        return 0;
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, (const char *)data + done, len - done);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            break;
        done += (size_t)w;
    }
    int ok = done == len && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
#ifdef _WIN32
    ok = ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
    ok = ok && rename(tmp, path) == 0;
#endif
    if (!ok)
        unlink(tmp);
    return ok;
}

/* ------------------------------------------------------------------ case-insensitive lookup */
/* one part of a path under dir: exact if it exists, else the first entry equal without regard to
   case; 0 if neither (part is then kept as given) */
static int match_part(const char *dir, const char *part, char *found, size_t n)
{
    char p[4096];
    ant_join(p, sizeof p, dir, part);
    DIR *d = opendir(*dir ? dir : ".");
    if (!d)
        return 0;
    struct dirent *e;
    int hit = 0;
    /* (every entry read, even when the exact name exists: hosts that ignore case answer stat for
       any spelling, and the result must be the same on every host) */
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, part)) {
            snprintf(found, n, "%s", e->d_name);
            hit = 2;
            break;
        }
        if (!hit && !strcasecmp(e->d_name, part)) {
            snprintf(found, n, "%s", e->d_name);
            hit = 1;
        }
    }
    closedir(d);
    return hit;
}

int ant_find_ci(const char *base, const char *rel, char *out, size_t n)
{
    char cur[4096], part[512], found[512];
    snprintf(cur, sizeof cur, "%s", base && *base ? base : ".");
    int all = 1;
    const char *s = rel ? rel : "";
    while (*s) {
        while (is_sep(*s))
            s++;
        if (!*s)
            break;
        size_t k = 0;
        while (s[k] && !is_sep(s[k]))
            k++;
        snprintf(part, sizeof part, "%.*s", (int)k, s);
        s += k;
        if (!strcmp(part, "."))
            continue;
        if (all && match_part(cur, part, found, sizeof found))
            snprintf(part, sizeof part, "%s", found);
        else
            all = 0;                                /* (from here on as given: not there yet) */
        char next[4096];
        if (!ant_join(next, sizeof next, cur, part))
            return 0;
        snprintf(cur, sizeof cur, "%s", next);
    }
    snprintf(out, n, "%s", cur);
    return all;
}

/* ------------------------------------------------------------------ where things go */
int ant_exe_dir(char *out, size_t n)
{
    char p[4096] = "";
    const char *appimage = getenv("APPIMAGE");
    if (appimage && *appimage)
        snprintf(p, sizeof p, "%s", appimage);
    else {
#ifdef _WIN32
        DWORD k = GetModuleFileNameA(NULL, p, sizeof p);
        if (!k || k >= sizeof p)
            return 0;
        for (char *c = p; *c; c++)
            if (*c == '\\') *c = '/';
#elif defined(__APPLE__)
        return 0;                                   /* (portable mode is Linux and Windows only) */
#else
        ssize_t k = readlink("/proc/self/exe", p, sizeof p - 1);
        if (k <= 0)
            return 0;
        p[k] = 0;
#endif
    }
    char *slash = strrchr(p, '/');
    if (!slash)
        return 0;
    *slash = 0;
    snprintf(out, n, "%s", p);
    return 1;
}

int ant_portable(char *dir, size_t n)
{
    char exe[4096], probe[4200];
    struct stat st;
    if (!ant_exe_dir(exe, sizeof exe))
        return 0;
    ant_join(probe, sizeof probe, exe, "portable.txt");
    int on = stat(probe, &st) == 0;
    ant_join(probe, sizeof probe, exe, "data");
    on = on || (stat(probe, &st) == 0 && S_ISDIR(st.st_mode));
    if (on)
        snprintf(dir, n, "%s", probe);
    return on;
}

static int from_env(const char *var, const char *tail, const char *name, char *out, size_t n)
{
    const char *v = getenv(var);
    if (!v || !*v)
        return 0;
    char t[4096];
    ant_join(t, sizeof t, v, tail);
    return ant_join(out, n, t, name);
}

int ant_dir(int kind, const char *name, const char *env_prefix, char *out, size_t n)
{
    static const char *const sub[3] = {"", "cache", "config"};
    char base[4096] = "";
    char key[200];
    snprintf(key, sizeof key, "%s_USER_DIR", env_prefix ? env_prefix : "");
    const char *own = env_prefix && *env_prefix ? getenv(key) : NULL;
    if (own && *own)
        ant_join(base, sizeof base, own, sub[kind]);
    else if (ant_portable(base, sizeof base))
        ant_join(base, sizeof base, base, sub[kind]);
    else {
#ifdef _WIN32
        if (kind == ANT_DIR_CACHE) {
            if (!from_env("LOCALAPPDATA", "", name, base, sizeof base))
                return 0;
            ant_join(base, sizeof base, base, "cache");
        } else if (!from_env("APPDATA", "", name, base, sizeof base))
            return 0;
        for (char *c = base; *c; c++)
            if (*c == '\\') *c = '/';
#else
        const char *home = getenv("HOME");
#ifdef __APPLE__
        if (!home || !*home)
            return 0;
        char t[4096];
        ant_join(t, sizeof t, home, kind == ANT_DIR_CACHE ? "Library/Caches" : "Library/Application Support");
        ant_join(base, sizeof base, t, name);
#else
        static const char *const xdg[3] = {"XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME"};
        static const char *const dflt[3] = {".local/share", ".cache", ".config"};
        if (!from_env(xdg[kind], "", name, base, sizeof base)) {
            if (!home || !*home)
                return 0;
            if (!from_env("HOME", dflt[kind], name, base, sizeof base))
                return 0;
        }
#endif
#endif
    }
    if (!base[0] || !ant_mkdirs(base))
        return 0;
    snprintf(out, n, "%s", base);
    return strlen(base) < n;
}
