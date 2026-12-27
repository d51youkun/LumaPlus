/* Luma+ built-in screen recording: minimal baseline JPEG encoder
   (4:2:0, standard Huffman tables, integer-only).
   Input: RGB888, width and height multiples of 16.
   GPL-3.0-or-later, same as the rest of Luma+. */

#include <3ds.h>
#include <string.h>
#include "capture_jpeg.h"

static const u8 kZigzag[64] = {
        0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,
        12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
        35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
        58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
    };
static const u8 kLumQ[64] = {
        16,11,10,16,24,40,51,61,12,12,14,19,26,58,60,55,
        14,13,16,24,40,57,69,56,14,17,22,29,51,87,80,62,
        18,22,37,56,68,109,103,77,24,35,55,64,81,104,113,92,
        49,64,78,87,103,121,120,101,72,92,95,98,112,100,103,99
    };
static const u8 kChrQ[64] = {
        17,18,24,47,99,99,99,99,18,21,26,66,99,99,99,99,
        24,26,56,99,99,99,99,99,47,66,99,99,99,99,99,99,
        99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,
        99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99
    };
static const u8 kDcLumBits[16]  = {0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0};
static const u8 kDcLumVal[12]   = {0,1,2,3,4,5,6,7,8,9,10,11};
static const u8 kDcChrBits[16]  = {0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0};
static const u8 kDcChrVal[12]   = {0,1,2,3,4,5,6,7,8,9,10,11};
static const u8 kAcLumBits[16]  = {0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7d};
static const u8 kAcLumVal[162]  = {
        0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
        0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
        0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
        0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
        0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
        0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
        0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
        0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
        0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
        0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
        0xf9,0xfa
    };
static const u8 kAcChrBits[16]  = {0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77};
static const u8 kAcChrVal[162]  = {
        0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
        0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
        0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
        0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
        0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
        0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
        0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
        0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
        0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
        0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
        0xf9,0xfa
    };

typedef struct { u16 code[256]; u8 len[256]; } Huff;

static Huff dcL, acL, dcC, acC;
static bool huffReady = false;

static void BuildHuff(Huff *h, const u8 *bits, const u8 *vals)
{
    memset(h, 0, sizeof(*h));
    u32 code = 0;
    int k = 0;
    for (int l = 1; l <= 16; l++)
    {
        for (int i = 0; i < bits[l - 1]; i++)
        {
            h->code[vals[k]] = (u16)code;
            h->len[vals[k]] = (u8)l;
            k++;
            code++;
        }
        code <<= 1;
    }
}

typedef struct
{
    u8 *out;
    u32 capacity;
    u32 pos;
    u32 bitbuf;
    int bitcnt;
    bool overflow;
} Writer;

static inline void WriterByte(Writer *w, u8 b)
{
    if (w->pos >= w->capacity)
    {
        w->overflow = true;
        return;
    }
    w->out[w->pos++] = b;
}

static void WriterMarker(Writer *w, u8 m) { WriterByte(w, 0xFF); WriterByte(w, m); }
static void WriterU16(Writer *w, u16 v) { WriterByte(w, v >> 8); WriterByte(w, v & 0xFF); }

static inline void WriterBits(Writer *w, u32 code, int len)
{
    w->bitbuf = (w->bitbuf << len) | code;
    w->bitcnt += len;
    while (w->bitcnt >= 8)
    {
        u8 b = (u8)(w->bitbuf >> (w->bitcnt - 8));
        WriterByte(w, b);
        if (b == 0xFF) WriterByte(w, 0x00);
        w->bitcnt -= 8;
    }
    w->bitbuf &= (w->bitcnt ? ((1u << w->bitcnt) - 1) : 0);
}

static void WriterFlush(Writer *w)
{
    if (w->bitcnt) WriterBits(w, (1u << (8 - w->bitcnt)) - 1, 8 - w->bitcnt);
}

static inline int Category(int v)
{
    if (v < 0) v = -v;
    return v ? 32 - __builtin_clz((u32)v) : 0;
}

/* Fast integer FDCT via even/odd decomposition: a_i = x_i + x_{7-i}
 * feeds the even outputs, b_i = x_i - x_{7-i} the odd ones, so a
 * 1D transform takes 22 multiplies instead of the naive 64 (the
 * naive matrix FDCT was the main recording load). Constants are
 * the same 13-bit cosines as before; output is 8192 * Yk where
 * Y0 is scaled by 1/sqrt(2), matching the previous scaling. */
static void Fdct1D(const s32 *x, s32 *out)
{
    s32 a0 = x[0] + x[7], a1 = x[1] + x[6], a2 = x[2] + x[5], a3 = x[3] + x[4];
    s32 b0 = x[0] - x[7], b1 = x[1] - x[6], b2 = x[2] - x[5], b3 = x[3] - x[4];
    s32 s = a0 + a3, t = a1 + a2, p = a0 - a3, q = a1 - a2;
    out[0] = 5793 * (s + t);
    out[4] = 5793 * (s - t);
    out[2] = 7568 * p + 3135 * q;
    out[6] = 3135 * p - 7568 * q;
    out[1] = 8035 * b0 + 6811 * b1 + 4551 * b2 + 1596 * b3;
    out[3] = 6811 * b0 - 1596 * b1 - 8035 * b2 - 4551 * b3;
    out[5] = 4551 * b0 - 8035 * b1 + 1596 * b2 + 6811 * b3;
    out[7] = 1596 * b0 - 4551 * b1 + 6811 * b2 - 8035 * b3;
}

static void EncodeBlock(Writer *w, const s16 *blk, const u32 *qinv,
                        const Huff *dc, const Huff *ac, int *predDc)
{
    s32 tmp[64];
    int coef[64];
    for (int y = 0; y < 8; y++)
    {
        s32 in[8], out[8];
        for (int i = 0; i < 8; i++) in[i] = blk[y * 8 + i];
        Fdct1D(in, out);
        for (int u = 0; u < 8; u++)
            tmp[y * 8 + u] = (out[u] + (1 << 8)) >> 9;
    }
    for (int x = 0; x < 8; x++)
    {
        s32 in[8], out[8];
        for (int i = 0; i < 8; i++) in[i] = tmp[i * 8 + x];
        Fdct1D(in, out);
        for (int v = 0; v < 8; v++)
        {
            /* out[v] is DCT*8*8192; quantize: coef = out/(8192*8*q) */
            int idx = v * 8 + x;
            s32 t = (out[v] + (1 << 16)) >> 17;
            coef[idx] = (int)((t * (s32)qinv[idx] + (1 << 19)) >> 20);
        }
    }
    int zz[64];
    for (int i = 0; i < 64; i++) zz[i] = coef[kZigzag[i]];

    int diff = zz[0] - *predDc;
    *predDc = zz[0];
    int cat = Category(diff);
    WriterBits(w, dc->code[cat], dc->len[cat]);
    if (cat)
    {
        int v = diff < 0 ? diff - 1 : diff;
        WriterBits(w, (u32)v & ((1u << cat) - 1), cat);
    }
    int run = 0;
    for (int i = 1; i < 64; i++)
    {
        if (zz[i] == 0) { run++; continue; }
        while (run > 15) { WriterBits(w, ac->code[0xF0], ac->len[0xF0]); run -= 16; }
        int c = Category(zz[i]);
        int sym = (run << 4) | c;
        WriterBits(w, ac->code[sym], ac->len[sym]);
        int v = zz[i] < 0 ? zz[i] - 1 : zz[i];
        WriterBits(w, (u32)v & ((1u << c) - 1), c);
        run = 0;
    }
    if (run) WriterBits(w, ac->code[0x00], ac->len[0x00]);
}

u32 CaptureJpeg_Encode(const u8 *rgb, int width, int height, int quality,
                       u8 *out, u32 outCapacity)
{
    if (!rgb || !out || width % 16 || height % 16) return 0;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    int scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    u8 lumQ[64], chrQ[64];
    u32 lumInv[64], chrInv[64];
    for (int i = 0; i < 64; i++)
    {
        int a = (kLumQ[i] * scale + 50) / 100;
        lumQ[i] = a < 1 ? 1 : (a > 255 ? 255 : a);
        lumInv[i] = (u32)((1u << 20) / ((u32)lumQ[i] * 4));
        int b = (kChrQ[i] * scale + 50) / 100;
        chrQ[i] = b < 1 ? 1 : (b > 255 ? 255 : b);
        chrInv[i] = (u32)((1u << 20) / ((u32)chrQ[i] * 4));
    }
    if (!huffReady)
    {
        BuildHuff(&dcL, kDcLumBits, kDcLumVal);
        BuildHuff(&acL, kAcLumBits, kAcLumVal);
        BuildHuff(&dcC, kDcChrBits, kDcChrVal);
        BuildHuff(&acC, kAcChrBits, kAcChrVal);
        huffReady = true;
    }

    Writer w = { out, outCapacity, 0, 0, 0, false };
    WriterMarker(&w, 0xD8); // SOI
    WriterMarker(&w, 0xE0); WriterU16(&w, 16); // APP0 JFIF
    const char *jfif = "JFIF\0";
    for (int i = 0; i < 5; i++) WriterByte(&w, jfif[i]);
    WriterByte(&w, 1); WriterByte(&w, 1); WriterByte(&w, 0);
    WriterU16(&w, 1); WriterU16(&w, 1); WriterByte(&w, 0); WriterByte(&w, 0);
    for (int t = 0; t < 2; t++) // DQT
    {
        WriterMarker(&w, 0xDB); WriterU16(&w, 67); WriterByte(&w, t);
        const u8 *q = t ? chrQ : lumQ;
        for (int i = 0; i < 64; i++) WriterByte(&w, q[kZigzag[i]]);
    }
    WriterMarker(&w, 0xC0); WriterU16(&w, 17); WriterByte(&w, 8); // SOF0
    WriterU16(&w, (u16)height); WriterU16(&w, (u16)width); WriterByte(&w, 3);
    WriterByte(&w, 1); WriterByte(&w, 0x22); WriterByte(&w, 0); // Y 2x2
    WriterByte(&w, 2); WriterByte(&w, 0x11); WriterByte(&w, 1);
    WriterByte(&w, 3); WriterByte(&w, 0x11); WriterByte(&w, 1);
    struct { const u8 *bits; const u8 *vals; int n; u8 id; } dhts[4] = {
        {kDcLumBits, kDcLumVal, 12, 0x00}, {kAcLumBits, kAcLumVal, 162, 0x10},
        {kDcChrBits, kDcChrVal, 12, 0x01}, {kAcChrBits, kAcChrVal, 162, 0x11}
    };
    for (int i = 0; i < 4; i++)
    {
        WriterMarker(&w, 0xC4); WriterU16(&w, (u16)(19 + dhts[i].n)); WriterByte(&w, dhts[i].id);
        for (int j = 0; j < 16; j++) WriterByte(&w, dhts[i].bits[j]);
        for (int j = 0; j < dhts[i].n; j++) WriterByte(&w, dhts[i].vals[j]);
    }
    WriterMarker(&w, 0xDA); WriterU16(&w, 12); WriterByte(&w, 3); // SOS
    WriterByte(&w, 1); WriterByte(&w, 0x00);
    WriterByte(&w, 2); WriterByte(&w, 0x11);
    WriterByte(&w, 3); WriterByte(&w, 0x11);
    WriterByte(&w, 0); WriterByte(&w, 63); WriterByte(&w, 0);

    int predY = 0, predCb = 0, predCr = 0;
    /* 4:2:0 MCU = 16x16: Y,Y,Y,Y,Cb,Cr (25% fewer DCTs than 4:2:2,
       which keeps recording load off the foreground title).
       Integer YCbCr (BT.601, 8-bit). */
    for (int my = 0; my < height; my += 16)
        for (int mx = 0; mx < width; mx += 16)
        {
            for (int by = 0; by < 2; by++)
                for (int bx = 0; bx < 2; bx++)
                {
                    s16 blk[64];
                    for (int y = 0; y < 8; y++)
                    {
                        const u8 *p = rgb + ((my + by * 8 + y) * width + mx + bx * 8) * 3;
                        for (int x = 0; x < 8; x++, p += 3)
                            blk[y * 8 + x] = (s16)(((77 * p[0] + 150 * p[1] + 29 * p[2] + 128) >> 8) - 128);
                    }
                    EncodeBlock(&w, blk, lumInv, &dcL, &acL, &predY);
                }
            for (int comp = 0; comp < 2; comp++)
            {
                s16 blk[64];
                for (int y = 0; y < 8; y++)
                {
                    const u8 *p = rgb + ((my + y * 2) * width + mx) * 3;
                    const u8 *q = p + width * 3;
                    for (int x = 0; x < 8; x++, p += 6, q += 6)
                    {
                        int r = p[0] + p[3] + q[0] + q[3];
                        int g = p[1] + p[4] + q[1] + q[4];
                        int b = p[2] + p[5] + q[2] + q[5];
                        blk[y * 8 + x] = comp == 0
                            ? (s16)(((-43 * r - 85 * g + 128 * b + 512) >> 10))
                            : (s16)(((128 * r - 107 * g - 21 * b + 512) >> 10));
                    }
                }
                EncodeBlock(&w, blk, chrInv, &dcC, &acC, comp == 0 ? &predCb : &predCr);
            }
        }
    WriterFlush(&w);
    WriterMarker(&w, 0xD9); // EOI
    return w.overflow ? 0 : w.pos;
}
