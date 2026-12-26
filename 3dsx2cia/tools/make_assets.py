#!/usr/bin/env python3
"""3dsx→CIA変換のアイコン(48x48)/バナー(256x128)/バナー音を生成する。"""
import math
import os
import struct
import wave

from PIL import Image, ImageDraw, ImageFont

META = os.path.join(os.path.dirname(__file__), "..", "meta")
FONT_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"


def font(path, size):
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


def box(d, x, y, s, label, fill, fsize):
    d.rounded_rectangle([x - s, y - s * 0.72, x + s, y + s * 0.72],
                        radius=max(2, int(s * 0.28)), fill=fill)
    f = font(FONT_BOLD, fsize)
    bbox = d.textbbox((0, 0), label, font=f)
    d.text((x - (bbox[2] - bbox[0]) / 2, y - (bbox[3] - bbox[1]) / 2 - bbox[1]),
           label, font=f, fill=(255, 255, 255))


def arrow(d, x1, x2, y, w):
    d.line([(x1, y), (x2 - w, y)], fill=(255, 224, 138), width=max(2, int(w * 0.55)))
    d.polygon([(x2 - w, y - w * 0.75), (x2, y), (x2 - w, y + w * 0.75)],
              fill=(255, 224, 138))


def make_icon():
    img = gradient(48, 48, (29, 42, 71), (14, 19, 32))
    d = ImageDraw.Draw(img)
    box(d, 13, 24, 10, "3dsx", (61, 169, 252), 8)
    arrow(d, 24, 31, 24, 4)
    box(d, 38, 24, 8, "CIA", (46, 204, 143), 8)
    img.save(os.path.join(META, "icon.png"))


def make_banner():
    img = gradient(256, 128, (29, 42, 71), (14, 19, 32))
    d = ImageDraw.Draw(img)
    box(d, 40, 52, 30, "3dsx", (61, 169, 252), 17)
    arrow(d, 74, 104, 52, 10)
    box(d, 138, 52, 28, "CIA", (46, 204, 143), 19)
    d.text((24, 92), "3dsx→CIA変換", font=font(FONT_BOLD, 24),
           fill=(255, 255, 255))
    img.save(os.path.join(META, "banner.png"))


def make_wav():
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
