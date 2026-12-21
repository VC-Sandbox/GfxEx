#!/usr/bin/env python3
# Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only
"""extract_shaders.py <module.dll> <outdir> - find compiled Direct3D 9 shaders (vs/ps 1.x-3.0 token streams with
a CTAB comment) inside a DLL's data and write each to <outdir>/<kind>_<offset>.bin, plus index.txt.

Used for Mypal 78's xul.dll: its Direct3D 9 compositor ships precompiled shaders (LayerManagerD3D9Shaders) and
stops at the first one the runtime refuses, so the live log never shows the whole set."""
import os, struct, sys

def walk(d, o):
    """length in DWORDs of the token stream at byte offset o, or 0"""
    n, major = 1, (struct.unpack_from('<I', d, o)[0] >> 8) & 0xFF
    while n < 16384 and o + 4 * n + 4 <= len(d):
        tok = struct.unpack_from('<I', d, o + 4 * n)[0]
        op = tok & 0xFFFF
        if tok == 0x0000FFFF:
            return n + 1
        if op == 0xFFFE:
            n += 1 + ((tok >> 16) & 0x7FFF); continue
        if major >= 2:
            n += 1 + ((tok >> 24) & 0x0F); continue
        if op == 0x51:
            n += 6; continue
        n += 1
        while o + 4 * n + 4 <= len(d) and struct.unpack_from('<I', d, o + 4 * n)[0] & 0x80000000:
            n += 1
    return 0

def main():
    path, out = sys.argv[1], sys.argv[2]
    d = open(path, 'rb').read()
    os.makedirs(out, exist_ok=True)
    found = []
    for ver, kind in ((0xFFFF0000, 'ps'), (0xFFFE0000, 'vs')):
        for minor_major in (0x0101, 0x0102, 0x0103, 0x0104, 0x0200, 0x0201, 0x0300):
            pat = struct.pack('<I', ver | minor_major)
            o = d.find(pat)
            while o != -1:
                if o % 4 == 0 and o + 12 <= len(d):
                    t1, t2 = struct.unpack_from('<II', d, o + 4)
                    if (t1 & 0xFFFF) == 0xFFFE and t2 == 0x42415443:          # comment holding 'CTAB'
                        n = walk(d, o)
                        if n:
                            found.append((o, kind, minor_major, d[o:o + 4 * n]))
                o = d.find(pat, o + 4)
    found.sort()
    with open(os.path.join(out, 'index.txt'), 'w') as ix:
        for o, kind, mm, blob in found:
            name = '%s%d%d_%08x.bin' % (kind, mm >> 8, mm & 0xFF, o)
            open(os.path.join(out, name), 'wb').write(blob)
            ix.write('%s %d tokens\n' % (name, len(blob) // 4))
    print('%d shaders: %s' % (len(found), ', '.join('%s%d_%d' % (k, mm >> 8, mm & 0xFF) for _, k, mm, _ in found[:60])))

main()
