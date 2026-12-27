#!/usr/bin/env python3
"""Webブラウザのアイコン/バナー/音を生成(自作、地球儀+盾モチーフ)。"""
import math, os, struct, wave
from PIL import Image, ImageDraw, ImageFont
META=os.path.join(os.path.dirname(__file__),"..","meta")
FB="/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FR="/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
def font(p,s):
    try: return ImageFont.truetype(p,s,index=1)
    except Exception: return ImageFont.truetype(p,s)
def globe(d,cx,cy,r):
    d.ellipse([cx-r,cy-r,cx+r,cy+r],fill=(66,133,244),outline=(255,255,255),width=max(2,r//14))
    for k in (-0.6,0,0.6):
        d.ellipse([cx-r*abs(k)-r*0.35,cy-r,cx+r*abs(k)+r*0.35,cy+r],outline=(255,255,255),width=max(1,r//18))
    for k in (-0.5,0,0.5):
        d.line([cx-r,cy+k*r,cx+r,cy+k*r],fill=(255,255,255),width=max(1,r//18))
    # 盾(広告ブロック)
    sx,sy,sr=cx+r*0.55,cy+r*0.55,r*0.42
    d.polygon([(sx,sy-sr),(sx+sr*0.8,sy-sr*0.6),(sx+sr*0.8,sy+sr*0.2),(sx,sy+sr),(sx-sr*0.8,sy+sr*0.2),(sx-sr*0.8,sy-sr*0.6)],fill=(52,168,83),outline=(255,255,255))
    d.line([sx-sr*0.35,sy,sx-sr*0.1,sy+sr*0.3],fill=(255,255,255),width=max(2,r//12))
    d.line([sx-sr*0.1,sy+sr*0.3,sx+sr*0.4,sy-sr*0.35],fill=(255,255,255),width=max(2,r//12))
def icon():
    img=Image.new("RGB",(48,48),(20,27,46)); d=ImageDraw.Draw(img)
    globe(d,24,24,19); img.save(os.path.join(META,"icon.png"))
def banner():
    img=Image.new("RGB",(256,128),(20,27,46)); d=ImageDraw.Draw(img)
    globe(d,52,64,40)
    d.text((108,30),"Webブラウザ",font=font(FB,26),fill=(255,255,255))
    d.text((110,72),"広告ブロック内蔵",font=font(FR,13),fill=(170,187,204))
    img.save(os.path.join(META,"banner.png"))
def wav():
    rate=22050; frames=b""
    for freq,dur in [(660,0.12),(880,0.12),(1320,0.25)]:
        n=int(rate*dur)
        for i in range(n):
            env=1.0-i/n
            frames+=struct.pack("<h",int(9000*env*math.sin(2*math.pi*freq*i/rate)))
    with wave.open(os.path.join(META,"banner.wav"),"wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(frames)
if __name__=="__main__":
    os.makedirs(META,exist_ok=True); icon(); banner(); wav(); print("assets generated")
