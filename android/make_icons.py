# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
import sys, os
R=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..')
sys.path.insert(0,R+'/windows')
from PIL import Image, ImageDraw
exec(open(R+'/windows/make_icon.py').read().split("sizes=")[0])
D=R+'/android/app/res/'
for name,s in [('mdpi',48),('hdpi',72),('xhdpi',96),('xxhdpi',144),('xxxhdpi',192)]:
    render(s).save(D+'mipmap-%s/ic_launcher.png'%name)
# status-bar icon: white 3x3 grid on transparent
S=96; ss=4; N=S*ss; img=Image.new('RGBA',(N,N),(0,0,0,0)); d=ImageDraw.Draw(img)
pad=N*0.12; gap=N*0.07; cell=(N-2*pad-2*gap)/3
for yy in range(3):
    for xx in range(3):
        x0=pad+xx*(cell+gap); y0=pad+yy*(cell+gap); d.rounded_rectangle([x0,y0,x0+cell,y0+cell],radius=cell*0.22,fill=(255,255,255,255))
img.resize((S,S),Image.LANCZOS).save(D+'drawable/ic_stat.png')
print('icons ok')
