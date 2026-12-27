#!/usr/bin/env python3
"""更新ブロックDNSのアイコン/バナー/音を生成する(自作素材のみ、盾+禁止モチーフ)。"""
import math, os, struct, wave
from PIL import Image, ImageDraw, ImageFont
META=os.path.join(os.path.dirname(__file__),"..","meta")
FB="/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FR="/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
def font(p,s):
    try: return ImageFont.truetype(p,s,index=1)
    except Exception: return ImageFont.truetype(p,s)
def shield(d,cx,cy,r):
    # 盾
    pts=[(cx-r*0.78,cy-r*0.85),(cx+r*0.78,cy-r*0.85),(cx+r*0.78,cy-r*0.05),
         (cx+r*0.55,cy+r*0.55),(cx,cy+r*0.95),(cx-r*0.55,cy+r*0.55),(cx-r*0.78,cy-r*0.05)]
    d.polygon(pts,fill=(38,120,200),outline=(170,220,255))
    # 地球(円+経線)
    gr=r*0.46
    d.ellipse([cx-gr,cy-gr*0.95,cx+gr,cy+gr*0.75],fill=(240,248,255),outline=(20,60,110),width=max(1,int(r//18)))
    d.line([cx-gr,cy-gr*0.1,cx+gr,cy-gr*0.1],fill=(20,60,110),width=max(1,int(r//22)))
    d.arc([cx-gr*0.45,cy-gr*0.95,cx+gr*0.45,cy+gr*0.75],0,360,fill=(20,60,110),width=max(1,int(r//22)))
    # 禁止マーク
    br=r*0.62
    w=max(2,int(r//9))
    d.ellipse([cx-br,cy-br*0.95,cx+br,cy+br*0.75],outline=(224,64,64),width=w)
    d.line([cx-br*0.72,cy+br*0.55,cx+br*0.72,cy-br*0.75],fill=(224,64,64),width=w)
def icon():
    img=Image.new("RGB",(48,48),(16,32,58)); d=ImageDraw.Draw(img)
    shield(d,24,23,19)
    img.save(os.path.join(META,"icon.png"))
def banner():
    img=Image.new("RGB",(256,128),(14,26,48)); d=ImageDraw.Draw(img)
    shield(d,50,62,40)
    d.text((98,26),"更新ブロック",font=font(FB,24),fill=(255,255,255))
    d.text((98,56),"DNS",font=font(FB,24),fill=(140,210,255))
    d.text((102,94),"更新のおしらせを止める",font=font(FR,12),fill=(170,195,220))
    img.save(os.path.join(META,"banner.png"))
def wav():
    rate=22050; frames=b""
    for freq,dur in [(660,0.1),(0,0.05),(440,0.18)]:
        n=int(rate*dur)
        for i in range(n):
            env=1.0-i/n if freq else 0
            frames+=struct.pack("<h",int(9000*env*math.sin(2*math.pi*freq*i/rate)) if freq else 0)
    with wave.open(os.path.join(META,"banner.wav"),"wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(frames)
if __name__=="__main__":
    os.makedirs(META,exist_ok=True); icon(); banner(); wav(); print("assets generated")
