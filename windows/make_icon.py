# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Pack icon pictures into app.ico the way Windows documents it: plain bitmaps up to 64 pixels, PNG above. Usage: make_icon.py out.ico 16.png 20.png ... 256.png (or an existing .ico to repack)"""
import io, struct, sys
from PIL import Image
def frames(p):
    raw = open(p, "rb").read()
    if raw[:4] != b"\0\0\1\0": return [Image.open(io.BytesIO(raw)).convert("RGBA")]
    im = Image.open(io.BytesIO(raw)); return [im.ico.getimage(s).convert("RGBA") for s in sorted(im.info["sizes"])]
def dib(im):
    w, h = im.size; row = (w + 31) // 32 * 4; a = im.tobytes("raw", "BGRA"); al = im.getchannel("A").load(); mask = bytearray(row * h)
    for y in range(h):
        for x in range(w):
            if al[x, h - 1 - y] == 0: mask[y * row + x // 8] |= 0x80 >> x % 8
    px = b"".join(a[y * w * 4:(y + 1) * w * 4] for y in range(h - 1, -1, -1)); return struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, len(px) + len(mask), 0, 0, 0, 0) + px + bytes(mask)
def png(im): b = io.BytesIO(); im.save(b, "PNG", optimize=True); return b.getvalue()
ims = [f for p in sys.argv[2:] for f in frames(p)]; data = [dib(i) if i.size[0] <= 64 else png(i) for i in ims]; off = 6 + 16 * len(ims); head = struct.pack("<HHH", 0, 1, len(ims))
for i, d in zip(ims, data): head += struct.pack("<BBBBHHII", i.size[0] % 256, i.size[1] % 256, 0, 0, 1, 32, len(d), off); off += len(d)
open(sys.argv[1], "wb").write(head + b"".join(data)); print(len(ims), "sizes,", off, "bytes")
