#!/usr/bin/env python3
"""Gothic 3 compiled texture (.ximg) -> .dds (and .png if Pillow is installed).

Layout (reverse-engineered):
  char[8] "GENOMFLE", u16 1, u32 stringTableOffset
  u16 ?, u32 dataSize, u64 FILETIME, u16 ?, u16 ?, u16 ?
  char[5] "G3IMG", u16 version (2), u16 ?
  u32 width, u32 height, u32 ?, u32 crc?, u32 ?, u32 ?
  char[4] fourCC ("DXT1" / "DXT3" / "DXT5"), u32 ?, u32 pixelDataSize, u32 ?
  pixel data: all mip levels, largest first (same as DDS)
  string table (0xDEADBEEF, empty)
"""
import struct, sys, os

BLOCK = {b'DXT1': 8, b'DXT3': 16, b'DXT5': 16}


def read_ximg(path):
    d = path if isinstance(path, (bytes, bytearray)) else open(path, 'rb').read()
    assert d[:8] == b'GENOMFLE', 'not GENOMFLE'
    p = d.find(b'G3IMG')
    assert p > 0, 'no G3IMG header'
    w, h = struct.unpack_from('<II', d, p + 9)
    fourcc = d[p + 33:p + 37]
    size = struct.unpack_from('<I', d, p + 41)[0]
    assert fourcc in BLOCK, f'unsupported format {fourcc!r}'
    # (Fix 1821) size is floor(top * 4/3), a few bytes less than stored: the levels of 4x4 and less take a whole block each
    whole, a, b = 0, w, h
    while True:
        whole += max(1, (a + 3) // 4) * max(1, (b + 3) // 4) * BLOCK[fourcc]
        if a == 1 and b == 1: break
        a, b = max(1, a // 2), max(1, b // 2)
    top = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * BLOCK[fourcc]
    if size > top and whole > size and p + 49 + whole + 9 <= len(d): size = whole
    data = d[p + 49:p + 49 + size]
    assert len(data) == size
    # count mip levels contained in data
    bs, mips, total, mw, mh = BLOCK[fourcc], 0, 0, w, h
    # keep only mips that fully fit
    levels = []
    while True:
        lvl = max(1, (mw + 3) // 4) * max(1, (mh + 3) // 4) * bs
        if total + lvl > size: break
        total += lvl; mips += 1; levels.append(lvl)
        if mw == 1 and mh == 1: break
        mw, mh = max(1, mw // 2), max(1, mh // 2)
    # stored from the smallest level to the largest; DDS wants the largest first
    out, src = bytearray(), total
    for lvl in levels:
        src -= lvl
        out += data[src:src + lvl]
    return dict(width=w, height=h, format=fourcc.decode(), mips=mips, data=bytes(out))


def dds_bytes(img):
    w, h, f = img['width'], img['height'], img['format'].encode()
    top = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * BLOCK[f]
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000 | (0x20000 if img['mips'] > 1 else 0)
    caps = 0x1000 | ((0x8 | 0x400000) if img['mips'] > 1 else 0)
    hdr = struct.pack('<4sIIIIIII44x', b'DDS ', 124, flags, h, w, top, 0, img['mips'])
    hdr += struct.pack('<II4s20x', 32, 0x4, f)        # pixel format
    hdr += struct.pack('<IIII4x', caps, 0, 0, 0)
    return hdr + img['data']


if __name__ == '__main__':
    for path in sys.argv[1:]:
        img = read_ximg(path)
        base = os.path.splitext(path)[0]
        open(base + '.dds', 'wb').write(dds_bytes(img))
        msg = f"{path}: {img['width']}x{img['height']} {img['format']}, {img['mips']} mips -> {base}.dds"
        try:
            from PIL import Image
            Image.open(base + '.dds').save(base + '.png'); msg += ', .png'
        except ImportError:
            pass
        print(msg)
