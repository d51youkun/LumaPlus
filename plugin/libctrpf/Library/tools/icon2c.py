#!/usr/bin/env python3
"""Convert a PNG icon to the C array CTRPF draws (Icon::DrawImg, CustomIcon).

    icon2c.py <in.png> <out> [--name NAME] [--alpha-bits 2|4|8] [--raw] [--bin]

Standard library only (the PNG decoder is below): 8-bit greyscale, grey + alpha, RGB, RGBA or palette PNGs, not
interlaced.

Output: a C file defining `const unsigned char <NAME>_array[]`, `const int <NAME>_array_length` and
`unsigned char *<NAME>` (NAME defaults to the file name without extension). With --bin, the bare data instead.

Formats (pixels go column by column, x outer and y inner, y from the bottom row up, as the 3DS framebuffer):
  default (packed, CustomIcon::isPacked):
      u8 n                  number of colours of the drawn pixels (alpha > 25)
      u8 bits               alpha bits per pixel (--alpha-bits: 2, 4 or 8)
      u8 palette[n][3]      b, g, r
      alpha                 width * height values of `bits` bits, LSB first, alpha = value * 255 / (2^bits - 1)
      index                 palette index of each drawn pixel, LSB first, in ceil(log2(n)) bits (absent if
                            n <= 1), then one padding byte (indices are read 16 bits at a time)
    Alpha is quantized (lossy), colours are exact. Pixels with alpha <= 25 are not drawn.
  --raw: 4 bytes per pixel, a, b, g, r (CustomIcon without isPacked).
"""
import argparse, pathlib, struct, sys, zlib

VISIBLE = 25  # Icon::DrawImg draws pixels with alpha > 25


def read_png(path):
    """Returns (width, height, rows), rows[y][x] = (r, g, b, a), y = 0 at the top."""
    data = pathlib.Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, idat, palette, trns = 8, b"", None, None
    while pos < len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            w, h, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
        elif ctype == b"PLTE":
            palette = [tuple(chunk[i:i + 3]) for i in range(0, len(chunk), 3)]
        elif ctype == b"tRNS":
            trns = chunk
        elif ctype == b"IDAT":
            idat += chunk
        elif ctype == b"IEND":
            break
    if depth != 8 or interlace:
        raise ValueError(f"{path}: only 8-bit, non-interlaced PNGs are supported")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    raw = zlib.decompress(idat)
    stride = w * channels
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b = prev[i]
            c = prev[i - channels] if i >= channels else 0
            if f == 1:
                line[i] = (line[i] + a) & 0xFF
            elif f == 2:
                line[i] = (line[i] + b) & 0xFF
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 0xFF
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xFF
        prev = line
        row = []
        for x in range(w):
            px = line[x * channels:(x + 1) * channels]
            if color == 6:
                row.append(tuple(px))
            elif color == 2:
                row.append((*px, 255))
            elif color == 4:
                row.append((px[0], px[0], px[0], px[1]))
            elif color == 0:
                row.append((px[0], px[0], px[0], 255))
            else:
                r, g, b = palette[px[0]]
                row.append((r, g, b, trns[px[0]] if trns and px[0] < len(trns) else 255))
        rows.append(row)
    return w, h, rows


def write_png(path, w, h, rows):
    """RGBA, rows[y][x] = (r, g, b, a)."""
    raw = b"".join(b"\0" + bytes(c for px in row for c in px) for row in rows)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    pathlib.Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                                   + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def pixels(w, h, rows):
    """Drawing order: x outer, y inner from the bottom row up (a, b, g, r)."""
    return [(rows[h - 1 - y][x][3], rows[h - 1 - y][x][2], rows[h - 1 - y][x][1], rows[h - 1 - y][x][0])
            for x in range(w) for y in range(h)]


def quant(a, bits):
    L = (1 << bits) - 1
    q = round(a * L / 255)
    return q if q * (255 // L) > VISIBLE else 0


def index_bits(n):
    return 0 if n <= 1 else (n - 1).bit_length()


def packbits(values, width):
    out = bytearray((len(values) * width + 7) // 8)
    pos = 0
    for v in values:
        x = v << (pos & 7)  # may span two bytes
        out[pos >> 3] |= x & 0xFF
        if x >> 8:
            out[(pos >> 3) + 1] |= x >> 8
        pos += width
    return out


def pack(px, bits):
    qs = [quant(p[0], bits) for p in px]
    vis = [p for p, q in zip(px, qs) if q]
    pal = sorted(set(p[1:] for p in vis))
    if len(pal) > 255:
        raise ValueError("more than 255 colours in the drawn pixels")
    idx = {c: i for i, c in enumerate(pal)}
    out = bytearray([len(pal), bits]) + b"".join(bytes(c) for c in pal) + packbits(qs, bits)
    iw = index_bits(len(pal))
    if iw:
        out += packbits([idx[p[1:]] for p in vis], iw) + b"\0"
    return bytes(out)


def unpack(data, npx):
    """Inverse of pack, for the check. (a, b, g, r) per pixel, None when not drawn."""
    n, bits = data[0], data[1]
    L = (1 << bits) - 1
    pal = [tuple(data[2 + 3 * i:5 + 3 * i]) for i in range(n)]
    a0 = 2 + 3 * n
    i0 = a0 + (npx * bits + 7) // 8
    iw = index_bits(n)
    out, ipos = [], 0
    for k in range(npx):
        pos = k * bits
        a = ((data[a0 + (pos >> 3)] >> (pos & 7)) & L) * (255 // L)
        if a > VISIBLE:
            c = 0
            if iw:
                j = i0 + (ipos >> 3)
                c = ((data[j] | (data[j + 1] << 8)) >> (ipos & 7)) & ((1 << iw) - 1)
                ipos += iw
            out.append((a, *pal[c]))
        else:
            out.append(None)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("input")
    ap.add_argument("output")
    ap.add_argument("--name")
    ap.add_argument("--alpha-bits", type=int, default=2, choices=[2, 4, 8])
    ap.add_argument("--raw", action="store_true", help="4-byte a, b, g, r pixels instead of the packed format")
    ap.add_argument("--bin", action="store_true", help="write the bare data instead of a C file")
    a = ap.parse_args()

    w, h, rows = read_png(a.input)
    px = pixels(w, h, rows)
    if a.raw:
        data = b"".join(bytes(p) for p in px)
    else:
        data = pack(px, a.alpha_bits)
        L = (1 << a.alpha_bits) - 1
        expect = [(quant(p[0], a.alpha_bits) * (255 // L), *p[1:]) if quant(p[0], a.alpha_bits) else None for p in px]
        if unpack(data, len(px)) != expect:
            sys.exit(f"{a.input}: packing check failed")
    if a.bin:
        pathlib.Path(a.output).write_bytes(data)
        return
    name = a.name or pathlib.Path(a.input).stem
    fmt = "raw a, b, g, r" if a.raw else f"packed, {a.alpha_bits}-bit alpha"
    rows_c = ",\n".join("\t" + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) for i in range(0, len(data), 16))
    pathlib.Path(a.output).write_text(
        f"// Generated by icon2c.py from {pathlib.Path(a.input).name}: {w}x{h}, {fmt}\n"
        f"static const unsigned char {name}_array[{len(data)}] = {{\n{rows_c}\n}};\n\n"
        f"const int {name}_array_length = {len(data)};\n"
        f"unsigned char *{name} = (unsigned char *){name}_array;\n")


if __name__ == "__main__":
    main()
