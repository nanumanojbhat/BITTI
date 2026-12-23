# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
from PIL import Image, ImageDraw
def lerp(a,b,t): return tuple(int(a[i]+(b[i]-a[i])*t) for i in range(3))
def render(S):
    ss=4; N=S*ss
    img=Image.new('RGBA',(N,N),(0,0,0,0))
    # diagonal gradient #5B7CFA -> #7C4DFF
    grad=Image.new('RGBA',(N,N))
    c1=(0x5B,0x7C,0xFA); c2=(0x7C,0x4D,0xFF); px=grad.load()
    for y in range(N):
        for x in range(N):
            t=(x+y)/(2*N-2); px[x,y]=lerp(c1,c2,t)+(255,)
    mask=Image.new('L',(N,N),0); ImageDraw.Draw(mask).rounded_rectangle([0,0,N-1,N-1],radius=int(N*0.22),fill=255)
    img.paste(grad,(0,0),mask)
    d=ImageDraw.Draw(img)
    pad=N*0.2; gap=N*0.06; cell=(N-2*pad-2*gap)/3
    for yy in range(3):
        for xx in range(3):
            i=yy*3+xx; x0=pad+xx*(cell+gap); y0=pad+yy*(cell+gap)
            col=(255,255,255,235)
            if i==8: col=(0x3D,0xD6,0x8C,255)
            elif i in (5,7): col=(255,255,255,72)
            d.rounded_rectangle([x0,y0,x0+cell,y0+cell],radius=cell*0.22,fill=col)
    return img.resize((S,S),Image.LANCZOS)
sizes=[16,20,24,32,40,48,64,128,256]
imgs=[render(s) for s in sizes]
imgs[-1].save('app.ico',format='ICO',sizes=[(s,s) for s in sizes],append_images=imgs[:-1])
imgs[-1].save('icon_preview.png')
