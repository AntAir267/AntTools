"""check_png.py DIR: every PNG util_test.c wrote, read back with Python's own zlib: signature,
chunk CRCs, IHDR, and the pixels it was given. Exit 1 on any difference."""
import struct, sys, zlib, os

WANT = {
    'bgra_alpha.png': (3, 2, 6, [[255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255],
                                 [255, 255, 255, 255, 0, 0, 0, 255, 128, 128, 128, 64]]),
    'bgra_rgb.png': (3, 2, 2, [[255, 0, 0, 0, 255, 0, 0, 0, 255], [255, 255, 255, 0, 0, 0, 128, 128, 128]]),
    'grey.png': (4, 1, 0, [[0, 85, 170, 255]]),
}


def read(path):
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n', 'signature'
    i, chunks = 8, []
    while i < len(d):
        n, = struct.unpack('>I', d[i:i + 4])
        t, body, crc = d[i + 4:i + 8], d[i + 8:i + 8 + n], struct.unpack('>I', d[i + 8 + n:i + 12 + n])[0]
        assert zlib.crc32(t + body) == crc, 'CRC of ' + t.decode()
        chunks.append((t, body))
        i += 12 + n
    assert chunks[0][0] == b'IHDR' and chunks[-1][0] == b'IEND'
    w, h, depth, ctype = struct.unpack('>IIBB', chunks[0][1][:10])
    raw = zlib.decompress(b''.join(b for t, b in chunks if t == b'IDAT'))
    ch = {0: 1, 2: 3, 6: 4}[ctype]
    row = 1 + w * ch
    assert len(raw) == row * h and depth == 8
    rows = [list(raw[y * row + 1:(y + 1) * row]) for y in range(h)]
    assert all(raw[y * row] == 0 for y in range(h)), 'filter'
    return w, h, ctype, rows


def main():
    d = sys.argv[1]
    bad = 0
    for name in sorted(os.listdir(d)):
        try:
            w, h, ctype, rows = read(os.path.join(d, name))
            if name in WANT:
                assert (w, h, ctype, rows) == WANT[name], 'pixels %r' % ((w, h, ctype, rows),)
            if name == 'big_rgb.png':
                assert (w, h, ctype) == (300, 300, 2)
                flat = [v for r in rows for v in r]
                assert flat == [(i * 7) & 255 for i in range(300 * 300 * 3)], 'big pixels'
            print('png ok  ', name)
        except AssertionError as e:
            print('png FAIL', name, e)
            bad += 1
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
