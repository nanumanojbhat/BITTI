#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Draw the BITTI mark (eight pieces in place, the last one landing) for every platform."""
import glob, os
from PIL import Image, ImageDraw
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
mix = lambda a, b, t: tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(3))
def render(S, bg=True, scale=1.0):
    ss = 8 if S < 128 else 4; N = S * ss; im = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    if bg:
        g = Image.new('RGBA', (1, N)); [g.putpixel((0, y), mix((0x20, 0x2A, 0x46), (0x0D, 0x11, 0x1C), y / (N - 1)) + (255,)) for y in range(N)]
        m = Image.new('L', (N, N), 0); ImageDraw.Draw(m).rounded_rectangle([0, 0, N - 1, N - 1], int(N * .235), fill=255); im.paste(g.resize((N, N)), (0, 0), m)
    d = ImageDraw.Draw(im); small = S <= 24; pad = N * ((.15 if small else .19) + (1 - scale) / 2 * .62); gap = N * (.055 if small else .05) * scale; c = (N - 2 * pad - 2 * gap) / 3
    for y in range(3):
        for x in range(3):
            last = x == y == 2; o = 0 if not last or small else c * .16; col = (0x4A, 0xDE, 0x80) if last else mix((0x9D, 0xB4, 0xFF), (0x47, 0x66, 0xF0), (x + y) / 4)
            a, b = pad + x * (c + gap) + o, pad + y * (c + gap) + o; d.rounded_rectangle([a, b, a + c, b + c], c * .24, fill=col + (255,))
    return im.resize((S, S), Image.LANCZOS)
def ico(p):
    sz = [16, 20, 24, 32, 40, 48, 64, 128, 256]; ims = [render(s) for s in sz]; ims[-1].save(p, format='ICO', sizes=[(s, s) for s in sz], append_images=ims[:-1])
if __name__ == '__main__':
    ico(R + '/windows/app.ico'); ico(R + '/packaging/windows-installer/bitti.ico')
    for p in glob.glob(R + '/android/app/res/mipmap-*/*.png'):
        w = Image.open(p).size[0]; n = os.path.basename(p)
        if 'foreground' in n: render(w, False, .62).save(p, optimize=True)
        elif 'background' in n: Image.new('RGB', (w, w), (0x13, 0x18, 0x27)).save(p)
        elif 'mono' in n: 
            m = render(w, False, .62).split()[3]; Image.merge('RGBA', [Image.new('L', (w, w), 255)] * 3 + [m]).save(p)
        else: render(w).save(p, optimize=True)
    os.makedirs(R + '/docs/img', exist_ok=True); render(512).save(R + '/docs/img/icon.png', optimize=True); render(1024).save('/tmp/mark.png')
