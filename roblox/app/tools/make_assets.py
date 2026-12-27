#!/usr/bin/env python3
"""Roblox 3DSクライアントのアイコン/バナー/音を生成(自作、傾いた四角モチーフ)。"""
import math, os, struct, wave
from PIL import Image, ImageDraw, ImageFont
META = os.path.join(os.path.dirname(__file__), "..", "meta")
FB = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FR = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
def font(p, s):
    try: return ImageFont.truetype(p, s, index=1)
    except Exception: return ImageFont.truetype(p, s)
def tilted_square(d, cx, cy, r, fill=(255, 255, 255), hole=(25, 27, 30)):
    a = math.radians(-12)
    pts = []
    for x, y in [(-r, -r), (r, -r), (r, r), (-r, r)]:
        pts.append((cx + x * math.cos(a) - y * math.sin(a),
                    cy + x * math.sin(a) + y * math.cos(a)))
    d.polygon(pts, fill=fill)
    hr = r * 0.38
    pts = []
    for x, y in [(-hr, -hr), (hr, -hr), (hr, hr), (-hr, hr)]:
        pts.append((cx + x * math.cos(a) - y * math.sin(a),
                    cy + x * math.sin(a) + y * math.cos(a)))
    d.polygon(pts, fill=hole)
def icon():
    img = Image.new("RGB", (48, 48), (25, 27, 30)); d = ImageDraw.Draw(img)
    tilted_square(d, 24, 24, 15)
    img.save(os.path.join(META, "icon.png"))
def banner():
    img = Image.new("RGB", (256, 128), (25, 27, 30)); d = ImageDraw.Draw(img)
    tilted_square(d, 52, 64, 34)
    d.text((104, 28), "Roblox", font=font(FB, 30), fill=(255, 255, 255))
    d.text((106, 72), "3DS用クライアント", font=font(FR, 14), fill=(180, 190, 200))
    d.text((106, 94), "閲覧専用", font=font(FR, 12), fill=(140, 150, 160))
    img.save(os.path.join(META, "banner.png"))
def wav():
    rate = 22050; frames = b""
    for freq, dur in [(523, 0.12), (784, 0.12), (1046, 0.25)]:
        n = int(rate * dur)
        for i in range(n):
            env = 1.0 - i / n
            frames += struct.pack("<h", int(9000 * env * math.sin(2 * math.pi * freq * i / rate)))
    with wave.open(os.path.join(META, "banner.wav"), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(frames)
if __name__ == "__main__":
    os.makedirs(META, exist_ok=True); icon(); banner(); wav(); print("assets generated")
