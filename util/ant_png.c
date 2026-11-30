/* AntTools helpers: PNG writing (ant_util.h). The PNG and zlib formats are written here from their
   specifications (RFC 2083, RFC 1950/1951): stored blocks by default, zlib's deflate with
   -DANT_PNG_ZLIB. Filter 0 on every row, so the bytes depend only on the pixels. */
#include <stdlib.h>
#include <string.h>
#ifdef ANT_PNG_ZLIB
#include <zlib.h>
#endif
#include "ant_util.h"

static uint32_t crc_table[256];
static int crc_ready;

uint32_t ant_crc32(uint32_t crc, const void *data, size_t n)
{
    if (!__atomic_load_n(&crc_ready, __ATOMIC_ACQUIRE)) {   /* (the same table if two threads race) */
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
        __atomic_store_n(&crc_ready, 1, __ATOMIC_RELEASE);
    }
    const uint8_t *p = data;
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

typedef struct { uint8_t *p; size_t n, cap; int bad; } Buf;

static void put(Buf *b, const void *d, size_t n)
{
    if (b->bad || !n)
        return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->n + n)
            cap *= 2;
        uint8_t *q = realloc(b->p, cap);
        if (!q) {
            b->bad = 1;
            return;
        }
        b->p = q, b->cap = cap;
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}

static void be32(uint8_t *o, uint32_t v) { o[0] = v >> 24, o[1] = v >> 16, o[2] = v >> 8, o[3] = (uint8_t)v; }

static void chunk(Buf *b, const char *type, const uint8_t *d, size_t n)
{
    uint8_t h[8];
    be32(h, (uint32_t)n);
    memcpy(h + 4, type, 4);
    put(b, h, 8);
    put(b, d, n);
    uint32_t c = ant_crc32(ant_crc32(0, type, 4), d, n);
    be32(h, c);
    put(b, h, 4);
}

/* the image's rows, each a filter byte (0) and the pixels in the PNG's order */
static uint8_t *rows(const uint8_t *px, int w, int h, int stride, int fmt, int alpha, int *bpp, size_t *len)
{
    int in = fmt == ANT_PX_RGBA || fmt == ANT_PX_BGRA ? 4 : fmt == ANT_PX_GREY ? 1 : 3;
    int out = fmt == ANT_PX_GREY ? 1 : alpha && in == 4 ? 4 : 3;
    int bgr = fmt == ANT_PX_BGRA || fmt == ANT_PX_BGR;
    if (!stride)
        stride = w * in;
    size_t row = 1 + (size_t)w * out;
    uint8_t *r = malloc(row * h);
    if (!r)
        return NULL;
    for (int y = 0; y < h; y++) {
        const uint8_t *s = px + (size_t)y * stride;
        uint8_t *d = r + row * y;
        *d++ = 0;
        for (int x = 0; x < w; x++, s += in) {
            if (out == 1) { *d++ = s[0]; continue; }
            *d++ = s[bgr ? 2 : 0];
            *d++ = s[1];
            *d++ = s[bgr ? 0 : 2];
            if (out == 4) *d++ = s[3];
        }
    }
    *bpp = out;
    *len = row * h;
    return r;
}

uint8_t *ant_png_encode(const void *px, int w, int h, int stride, int fmt, int flags, size_t *len)
{
    if (!px || w <= 0 || h <= 0 || fmt < ANT_PX_RGBA || fmt > ANT_PX_GREY)
        return NULL;
    int bpp;
    size_t raw_n;
    uint8_t *raw = rows(px, w, h, stride, fmt, flags & ANT_PNG_ALPHA, &bpp, &raw_n);
    if (!raw)
        return NULL;
    Buf b = {0};
    put(&b, "\x89PNG\r\n\x1a\n", 8);
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)w);
    be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8;                                    /* bits per channel */
    ihdr[9] = bpp == 1 ? 0 : bpp == 3 ? 2 : 6;      /* grey, RGB, RGBA */
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(&b, "IHDR", ihdr, 13);
    Buf z = {0};
#ifdef ANT_PNG_ZLIB
    uLongf zn = compressBound(raw_n);
    z.p = malloc(zn);
    if (z.p && compress2(z.p, &zn, raw, raw_n, 6) == Z_OK)
        z.n = zn;
    else
        z.bad = 1;
#else
    /* zlib stream of stored blocks: header, blocks of up to 65535 bytes, Adler-32 */
    put(&z, "\x78\x01", 2);
    uint32_t a = 1, s2 = 0;
    for (size_t i = 0; i < raw_n; i++) {
        a = (a + raw[i]) % 65521;
        s2 = (s2 + a) % 65521;
    }
    size_t off = 0;
    do {
        size_t k = raw_n - off > 65535 ? 65535 : raw_n - off;
        uint8_t hd[5] = {(uint8_t)(off + k == raw_n), (uint8_t)k, (uint8_t)(k >> 8), (uint8_t)~k, (uint8_t)(~k >> 8)};
        put(&z, hd, 5);
        put(&z, raw + off, k);
        off += k;
    } while (off < raw_n);
    uint8_t ad[4];
    be32(ad, s2 << 16 | a);
    put(&z, ad, 4);
#endif
    free(raw);
    if (!z.bad)
        chunk(&b, "IDAT", z.p, z.n);
    free(z.p);
    chunk(&b, "IEND", NULL, 0);
    if (b.bad || z.bad) {
        free(b.p);
        return NULL;
    }
    *len = b.n;
    return b.p;
}

int ant_png_write(const char *path, const void *px, int w, int h, int stride, int fmt, int flags)
{
    size_t n;
    uint8_t *png = ant_png_encode(px, w, h, stride, fmt, flags, &n);
    if (!png)
        return 0;
    int ok = ant_write_atomic(path, png, n);
    free(png);
    return ok;
}
