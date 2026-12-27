#!/usr/bin/env python3
"""機能無効化のアイコン/バナー/音を生成する(自作素材のみ)。"""
import math, os, struct, wave
from PIL import Image, ImageDraw, ImageFont
META=os.path.join(os.path.dirname(__file__),"..","meta")
FB="/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FR="/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
def font(p,s):
    try: return ImageFont.truetype(p,s,index=1)
    except Exception: return ImageFont.truetype(p,s)
def checker(d,x,y,w,h,cell):
    for j in range(h//cell):
        for i in range(w//cell):
            c=(255,255,255) if (i+j)%2==0 else (20,20,28)
            d.rectangle([x+i*cell,y+j*cell,x+(i+1)*cell-1,y+(j+1)*cell-1],fill=c)
def icon():
    img=Image.new("RGB",(48,48),(29,42,71)); d=ImageDraw.Draw(img)
    d.rectangle([8,8,40,40],outline=(255,138,138),width=4); d.line([12,12,36,36],fill=(255,138,138),width=4); d.line([36,12,12,36],fill=(255,138,138),width=4)
    d.rectangle([4,6,43,29],outline=(127,200,255),width=2)
    d.text((10,32),"無",font=font(FB,13),fill=(255,224,138))
    img.save(os.path.join(META,"icon.png"))
def banner():
    img=Image.new("RGB",(256,128),(20,27,46)); d=ImageDraw.Draw(img)
    d.rectangle([0,96,256,128],fill=(29,42,71))
    d.text((16,18),"機能無効化",font=font(FB,24),fill=(255,255,255))
    d.text((18,54),"システム機能のON/OFF (Luma+用)",font=font(FR,13),fill=(170,187,204))
    img.save(os.path.join(META,"banner.png"))
def wav():
    rate=22050; frames=b""
    for freq,dur in [(659.25,0.12),(880,0.12),(1318.5,0.22)]:
        n=int(rate*dur)
        for i in range(n):
            env=1.0-i/n
            frames+=struct.pack("<h",int(9000*env*math.sin(2*math.pi*freq*i/rate)))
    with wave.open(os.path.join(META,"banner.wav"),"wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(frames)
if __name__=="__main__":
    os.makedirs(META,exist_ok=True); icon(); banner(); wav(); print("assets generated")
