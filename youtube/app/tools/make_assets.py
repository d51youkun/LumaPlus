#!/usr/bin/env python3
"""YouTubeアプリのアイコン/バナー/音を生成(自作、再生ボタン motiff)。"""
import math, os, struct, wave
from PIL import Image, ImageDraw, ImageFont
META=os.path.join(os.path.dirname(__file__),"..","meta")
FB="/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FR="/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
def font(p,s):
    try: return ImageFont.truetype(p,s,index=1)
    except Exception: return ImageFont.truetype(p,s)
def play(d,x,y,w,h):
    d.rounded_rectangle([x,y,x+w,y+h],radius=h//4,fill=(255,0,51))
    cx,cy=x+w//2,y+h//2; r=h//4
    d.polygon([(cx-r//2,cy-r),(cx-r//2,cy+r),(cx+r,cy)],fill=(255,255,255))
def icon():
    img=Image.new("RGB",(48,48),(15,15,15)); d=ImageDraw.Draw(img)
    play(d,4,11,40,26); img.save(os.path.join(META,"icon.png"))
def banner():
    img=Image.new("RGB",(256,128),(15,15,15)); d=ImageDraw.Draw(img)
    play(d,16,34,84,60)
    d.text((112,36),"YouTube",font=font(FB,28),fill=(255,255,255))
    d.text((114,76),"3DSで再生",font=font(FR,14),fill=(170,170,170))
    img.save(os.path.join(META,"banner.png"))
def wav():
    rate=22050; frames=b""
    for freq,dur in [(523,0.12),(659,0.12),(784,0.25)]:
        n=int(rate*dur)
        for i in range(n):
            env=1.0-i/n
            frames+=struct.pack("<h",int(9000*env*math.sin(2*math.pi*freq*i/rate)))
    with wave.open(os.path.join(META,"banner.wav"),"wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(frames)
if __name__=="__main__":
    os.makedirs(META,exist_ok=True); icon(); banner(); wav(); print("assets generated")
