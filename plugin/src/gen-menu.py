# v7.16 : police du menu (Inter 12 px lissee, masques 4 bits) -> menufont.h
# caracteres : ASCII 32..126 puis 0x80.. = EXTRA
from PIL import Image, ImageDraw, ImageFont
import sys
FR = sys.argv[1] if len(sys.argv) > 1 else 'Inter-Regular.otf'
K = 8; TH = 16; SIZE = 12
EXTRA = 'éèçà‹›↑↓←→○·♪É×'   # ♪ pris dans DejaVu Sans (absent d'Inter)
FB = sys.argv[2] if len(sys.argv) > 2 else 'DejaVuSans.ttf'
chars = [chr(c) for c in range(32, 127)] + list(EXTRA)
f = ImageFont.truetype(FR, SIZE * K)
fb = ImageFont.truetype(FB, SIZE * K)
W, ADV, OFF, DATA = [], [], [], []
for ch in chars:
    ff = fb if ch == '♪' else f
    adv = ff.getlength(ch) / K
    w = int(adv) + 3
    im = Image.new('L', (w * K, TH * K), 0)
    ImageDraw.Draw(im).text((K, TH * K // 2), ch, font=ff, fill=255, anchor='lm')
    m = im.resize((w, TH), Image.LANCZOS)
    px = list(m.tobytes())
    OFF.append(len(DATA)); W.append(w); ADV.append(int(round(adv)))
    for i in range(0, len(px), 2):
        a = px[i] >> 4; b = (px[i + 1] >> 4) if i + 1 < len(px) else 0
        DATA.append(a | (b << 4))
o = ["/* genere par gen-menu.py : police du menu (Inter 12 px, 4 bits) */",
     f"#define MF_N {len(chars)}\n#define MF_TH {TH}",
     "static const unsigned char MF_W[MF_N] = {" + ",".join(map(str, W)) + "};",
     "static const unsigned char MF_ADV[MF_N] = {" + ",".join(map(str, ADV)) + "};",
     "static const unsigned short MF_OFF[MF_N] = {" + ",".join(map(str, OFF)) + "};",
     f"static const unsigned char MF_DATA[{len(DATA)}] = {{" + ",".join(map(str, DATA)) + "};"]
open('menufont.h', 'w').write("\n".join(o) + "\n")
print('ok', len(chars), 'glyphes,', len(DATA), 'octets')
