#!/usr/bin/env python3
"""アプリストアのアイコン(48x48)/バナー(256x128)/バナー音を生成する。"""
import math
import os
import struct
import wave

from PIL import Image, ImageDraw, ImageFont

META = os.path.join(os.path.dirname(__file__), "..", "meta")
FONT_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"


def font(path, size):
    # TTCの日本語フェイス(index指定。環境により順序が違う場合は0でも可読)
    try:
        return ImageFont.truetype(path, size, index=1)
    except Exception:
        return ImageFont.truetype(path, size)


def gradient(w, h, top, bottom):
    img = Image.new("RGB", (w, h), top)
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / max(1, h - 1)
        d.line([(0, y), (w, y)],
               fill=tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)))
    return img


def star(d, cx, cy, r, fill):
    pts = []
    for i in range(10):
        ang = -math.pi / 2 + i * math.pi / 5
        rad = r if i % 2 == 0 else r * 0.45
        pts.append((cx + rad * math.cos(ang), cy + rad * math.sin(ang)))
    d.polygon(pts, fill=fill)


def bag(d, cx, cy, s):
    """買い物袋。s=半幅"""
    # 持ち手
    d.arc([cx - s * 0.45, cy - s * 1.05, cx + s * 0.45, cy - s * 0.1],
          start=180, end=360, fill=(255, 224, 138), width=max(2, int(s * 0.16)))
    # 袋本体(台形)
    d.polygon([(cx - s, cy - s * 0.45), (cx + s, cy - s * 0.45),
               (cx + s * 0.82, cy + s * 0.95), (cx - s * 0.82, cy + s * 0.95)],
              fill=(61, 169, 252))
    d.polygon([(cx - s, cy - s * 0.45), (cx + s, cy - s * 0.45),
               (cx + s * 0.94, cy - s * 0.05), (cx - s * 0.94, cy - s * 0.05)],
              fill=(127, 200, 255))
    star(d, cx, cy + s * 0.38, s * 0.42, (255, 255, 255))


def make_icon():
    img = gradient(48, 48, (29, 42, 71), (14, 19, 32))
    d = ImageDraw.Draw(img)
    bag(d, 24, 25, 14)
    img.save(os.path.join(META, "icon.png"))


def make_banner():
    img = gradient(256, 128, (29, 42, 71), (14, 19, 32))
    d = ImageDraw.Draw(img)
    for (x, y, r) in [(18, 16, 3), (238, 22, 4), (222, 104, 3), (30, 108, 2)]:
        star(d, x, y, r, (255, 224, 138))
    bag(d, 52, 66, 30)
    d.text((96, 34), "アプリストア", font=font(FONT_BOLD, 27), fill=(255, 255, 255))
    d.text((98, 72), "洋平の自作アプリストア", font=font(FONT_REG, 13),
           fill=(170, 187, 204))
    img.save(os.path.join(META, "banner.png"))


def make_wav():
    # 短い上昇チャイム(22050Hz mono 16bit)
    rate = 22050
    notes = [(880, 0.12), (1174.66, 0.12), (1567.98, 0.22)]
    frames = b""
    for freq, dur in notes:
        n = int(rate * dur)
        for i in range(n):
            env = 1.0 - i / n
            v = int(9000 * env * math.sin(2 * math.pi * freq * i / rate))
            frames += struct.pack("<h", v)
    with wave.open(os.path.join(META, "banner.wav"), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(frames)


if __name__ == "__main__":
    os.makedirs(META, exist_ok=True)
    make_icon()
    make_banner()
    make_wav()
    print("assets generated in", os.path.normpath(META))
