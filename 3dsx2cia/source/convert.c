// 3dsx -> CIA 変換コア(3DS本体上で完結する実装)
//
// 方式:
//  - 3dsxのコード/ロデータ/データセグメントを読み込み、
//    hbloader(Luma loader/3dsx.c)と同じ手順で再配置を適用して
//    CIAのExeFS .code(無圧縮)にする。配置は text=0x00100000 から
//    ページ境界で連続配置(makerom生成CIAと同一レイアウト)。
//  - ExHeaderは広い権限(全SVC、hbloader相当のサービス一覧、
//    FSアクセス全許可)で生成する。
//  - 3dsx内蔵SMDHがあればアイコン/名前として流用、無ければ
//    テンプレートSMDHにファイル名を入れる。バナー/ロゴはテンプレート。
//  - RomFSは3dsx内の生RomFSをIVFCハッシュツリーで包んでNCCHへ入れる。
//  - 証明書チェーン/チケット/TMDはmakerom(-target t)の
//    偽署名テンプレートを流用し、タイトルID・サイズ・ハッシュを
//    差し替える(Lumaの署名パッチ前提。FBIでインストール可能)。
//  - タイトルIDはファイル名のCRC32から一意生成
//    (00040000_00F8xxxx、同じ名前は同じIDになる)。
//
// ライセンス: GPL-3.0-or-later

#include "convert.h"
#include "templates.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

// ---------- SHA-256(自前実装) ----------
typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    size_t buflen;
} sha256_ctx;

static const uint32_t sha_k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};
#define ROR(x,n) (((x)>>(n))|((x)<<(32-(n))))
static void sha256_block(sha256_ctx *c, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i*4]<<24 | (uint32_t)p[i*4+1]<<16 | (uint32_t)p[i*4+2]<<8 | p[i*4+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i-15],7) ^ ROR(w[i-15],18) ^ (w[i-15]>>3);
        uint32_t s1 = ROR(w[i-2],17) ^ ROR(w[i-2],19) ^ (w[i-2]>>10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=c->h[0],b=c->h[1],cc=c->h[2],d=c->h[3],e=c->h[4],f=c->h[5],g=c->h[6],h=c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR(e,6)^ROR(e,11)^ROR(e,25);
        uint32_t ch = (e&f)^(~e&g);
        uint32_t t1 = h+S1+ch+sha_k[i]+w[i];
        uint32_t S0 = ROR(a,2)^ROR(a,13)^ROR(a,22);
        uint32_t maj = (a&b)^(a&cc)^(b&cc);
        uint32_t t2 = S0+maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
    }
    c->h[0]+=a;c->h[1]+=b;c->h[2]+=cc;c->h[3]+=d;c->h[4]+=e;c->h[5]+=f;c->h[6]+=g;c->h[7]+=h;
}
static void sha256_init(sha256_ctx *c) {
    static const uint32_t h0[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(c->h, h0, sizeof(h0)); c->len = 0; c->buflen = 0;
}
static void sha256_update(sha256_ctx *c, const void *data, size_t size) {
    const uint8_t *p = data;
    c->len += size;
    while (size) {
        size_t take = 64 - c->buflen;
        if (take > size) take = size;
        memcpy(c->buf + c->buflen, p, take);
        c->buflen += take; p += take; size -= take;
        if (c->buflen == 64) { sha256_block(c, c->buf); c->buflen = 0; }
    }
}
static void sha256_final(sha256_ctx *c, uint8_t out[32]) {
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80;
    sha256_update(c, &pad, 1);
    pad = 0;
    while (c->buflen != 56) sha256_update(c, &pad, 1);
    uint8_t lenbuf[8];
    for (int i = 0; i < 8; i++) lenbuf[i] = (uint8_t)(bits >> (56 - i*8));
    // lenを数え直さないよう直接処理
    memcpy(c->buf + 56, lenbuf, 8);
    sha256_block(c, c->buf);
    for (int i = 0; i < 8; i++) {
        out[i*4] = c->h[i]>>24; out[i*4+1] = c->h[i]>>16;
        out[i*4+2] = c->h[i]>>8; out[i*4+3] = c->h[i];
    }
}
static void sha256_once(const void *data, size_t size, uint8_t out[32]) {
    sha256_ctx c; sha256_init(&c); sha256_update(&c, data, size); sha256_final(&c, out);
}

// ---------- 補助 ----------
static uint32_t align_up(uint32_t x, uint32_t a) { return (x + a - 1) & ~(a - 1); }
static uint16_t rd16(const uint8_t *p) { return p[0] | (p[1]<<8); }
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1]<<8) | (p[2]<<16) | ((uint32_t)p[3]<<24); }
static void wr16(uint8_t *p, uint16_t v) { p[0]=v; p[1]=v>>8; }
static void wr32(uint8_t *p, uint32_t v) { p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }
static void wr64(uint8_t *p, uint64_t v) { wr32(p,(uint32_t)v); wr32(p+4,(uint32_t)(v>>32)); }
static void wr32be(uint8_t *p, uint32_t v) { p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v; }
static void wr64be(uint8_t *p, uint64_t v) { wr32be(p,(uint32_t)(v>>32)); wr32be(p+4,(uint32_t)v); }
static void wr16be(uint8_t *p, uint16_t v) { p[0]=v>>8; p[1]=v; }

static uint32_t crc32_of(const char *s) {
    uint32_t crc = 0xffffffff;
    for (; *s; s++) {
        crc ^= (uint8_t)tolower((uint8_t)*s);
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ (0xedb88320 & (uint32_t)-(int)(crc & 1));
    }
    return crc ^ 0xffffffff;
}

static void set_err(char *err, size_t errlen, const char *msg) {
    if (err && errlen) snprintf(err, errlen, "%s", msg);
}

typedef struct {
    uint32_t header_size, reloc_hdr_size;
    uint32_t seg_size[3];      // 実サイズ(code/rodata/data全体)
    uint32_t bss_size;
    uint32_t smdh_off, smdh_size;
    uint32_t romfs_off, romfs_size;
    uint32_t file_size;
} dsx_header;

static int parse_header(FILE *f, dsx_header *h, char *err, size_t errlen) {
    uint8_t buf[0x2c];
    fseek(f, 0, SEEK_END);
    long fs = ftell(f);
    if (fs < 0x20) { set_err(err, errlen, "ファイルが小さすぎます"); return -1; }
    h->file_size = (uint32_t)fs;
    fseek(f, 0, SEEK_SET);
    if (fread(buf, 1, 0x20, f) != 0x20) { set_err(err, errlen, "読み込みに失敗しました"); return -1; }
    if (memcmp(buf, "3DSX", 4) != 0) { set_err(err, errlen, "3dsxファイルではありません"); return -1; }
    h->header_size = rd16(buf + 4);
    h->reloc_hdr_size = rd16(buf + 6);
    h->seg_size[0] = rd32(buf + 0x10);
    h->seg_size[1] = rd32(buf + 0x14);
    h->seg_size[2] = rd32(buf + 0x18);
    h->bss_size = rd32(buf + 0x1c);
    h->smdh_off = h->smdh_size = h->romfs_off = h->romfs_size = 0;
    if (h->header_size >= 0x2c && h->file_size >= 0x2c) {
        // 拡張ヘッダ: SMDHオフセット/サイズ、RomFSオフセット
        // (RomFSサイズはファイル末尾まで)
        if (fread(buf + 0x20, 1, 0xc, f) == 0xc) {
            h->smdh_off = rd32(buf + 0x20);
            h->smdh_size = rd32(buf + 0x24);
            h->romfs_off = rd32(buf + 0x28);
            if (h->romfs_off && h->romfs_off < h->file_size)
                h->romfs_size = h->file_size - h->romfs_off;
            else
                h->romfs_off = 0;
        }
    }
    if (h->seg_size[0] == 0 || h->bss_size > h->seg_size[2]) {
        set_err(err, errlen, "3dsxヘッダが壊れています"); return -1;
    }
    uint64_t total = (uint64_t)h->seg_size[0] + h->seg_size[1] + h->seg_size[2];
    if (total > 96u * 1024 * 1024) {
        set_err(err, errlen, "大きすぎて変換できません(96MB超)"); return -1;
    }
    if (h->smdh_off && (h->smdh_off + h->smdh_size > h->file_size || h->smdh_size < 0x36c0))
        h->smdh_off = h->smdh_size = 0;
    return 0;
}

static void base_name(const char *path, char *out, size_t outlen) {
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    snprintf(out, outlen, "%s", name);
    size_t n = strlen(out);
    if (n > 5 && strcasecmp(out + n - 5, ".3dsx") == 0) out[n - 5] = '\0';
}

int conv_inspect(const char *path, conv_info *info, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) { set_err(err, errlen, "ファイルを開けません"); return -1; }
    dsx_header h;
    int rc = parse_header(f, &h, err, errlen);
    fclose(f);
    if (rc) return rc;
    memset(info, 0, sizeof(*info));
    base_name(path, info->name, sizeof(info->name));
    uint32_t crc = crc32_of(info->name);
    info->unique_id = 0xf8000 + (crc & 0x7fff);
    info->title_id = 0x0004000000000000ULL | ((uint64_t)info->unique_id << 8);
    info->has_smdh = h.smdh_off != 0;
    info->has_romfs = h.romfs_size != 0;
    info->romfs_size = h.romfs_size;
    info->code_size = h.seg_size[0] + h.seg_size[1] + h.seg_size[2];
    return 0;
}

// hbloader相当のサービス一覧
static const char *const services[34] = {
    "APT:U","ac:u","am:net","boss:P","cam:u","cfg:nor","cfg:u","csnd:SND",
    "dsp::DSP","fs:USER","gsp::Lcd","gsp::Gpu","hid:USER","http:C","ir:USER",
    "ir:rst","ir:u","ldr:ro","mic:u","ndm:u","news:s","nim:s","ns:s",
    "nwm::UDS","nwm::EXT","ptm:u","ptm:sysm","pxi:dev","qtm:u","soc:U",
    "ssl:C","y2r:u","nfc:u","mvd:STD"
};
// 依存システムモジュール(UniqueId下位)
static const uint8_t deps[] = {
    0x24,0x15,0x34,0x16,0x26,0x17,0x18,0x27,0x28,0x1a,0x32,0x1b,0x1c,0x1d,
    0x29,0x1e,0x33,0x1f,0x20,0x2b,0x35,0x2c,0x2d,0x21,0x31,0x22,0x37,0x2e,
    0x23,0x2f,0x38,0x2a
};

// UTF-8文字列をUTF-16LEで書き込む(最大bytes、終端含む)
static void write_utf16(uint8_t *dst, size_t bytes, const char *src) {
    memset(dst, 0, bytes);
    size_t pos = 0;
    const uint8_t *s = (const uint8_t *)src;
    while (*s && pos + 2 < bytes) {
        uint32_t cp;
        if (*s < 0x80) { cp = *s++; }
        else if ((*s & 0xe0) == 0xc0 && s[1]) { cp = ((*s & 0x1f) << 6) | (s[1] & 0x3f); s += 2; }
        else if ((*s & 0xf0) == 0xe0 && s[1] && s[2]) { cp = ((*s & 0x0f) << 12) | ((s[1] & 0x3f) << 6) | (s[2] & 0x3f); s += 3; }
        else if ((*s & 0xf8) == 0xf0 && s[1] && s[2] && s[3]) { cp = 0xfffd; s += 4; }
        else { cp = 0xfffd; s++; }
        if (cp > 0xffff) cp = 0xfffd;
        dst[pos] = cp & 0xff; dst[pos + 1] = cp >> 8;
        pos += 2;
    }
}

typedef struct {
    FILE *out;
    sha256_ctx *hash;      // NCCH全体ハッシュ(任意)
    uint64_t written, total;
    conv_progress_cb cb;
    void *user;
    const char *phase;
    int failed;
} writer;

static void w_write(writer *w, const void *data, size_t size) {
    if (w->failed || !size) return;
    if (w->out && fwrite(data, 1, size, w->out) != size) { w->failed = 1; return; }
    if (w->hash) sha256_update(w->hash, data, size);
    w->written += size;
    if (w->cb && w->total) {
        int pct = (int)(w->written * 100 / w->total);
        if (pct > 100) pct = 100;
        w->cb(w->user, pct, w->phase);
    }
}
static void w_pad(writer *w, uint32_t size) {
    static const uint8_t zeros[1024] = {0};
    while (size && !w->failed) {
        uint32_t take = size > sizeof(zeros) ? sizeof(zeros) : size;
        w_write(w, zeros, take);
        size -= take;
    }
}
static void w_align(writer *w, uint32_t align) {
    uint32_t rem = (uint32_t)(w->written % align);
    if (rem) w_pad(w, align - rem);
}

int conv_convert(const char *in_path, const char *out_path,
                 conv_progress_cb cb, void *user, char *err, size_t errlen) {
    conv_info info;
    if (conv_inspect(in_path, &info, err, errlen)) return -1;
    FILE *in = fopen(in_path, "rb");
    if (!in) { set_err(err, errlen, "ファイルを開けません"); return -1; }
    dsx_header h;
    if (parse_header(in, &h, err, errlen)) { fclose(in); return -1; }

    uint8_t *segs[3] = {0, 0, 0};
    uint8_t *icon = NULL, *l2hash = NULL, *l1hash = NULL, *masterhash = NULL;
    FILE *out = NULL;
    int rc = -1;
    uint32_t seg_pages_size[3], seg_addr[3];
    for (int i = 0; i < 3; i++) seg_pages_size[i] = align_up(h.seg_size[i], 0x1000);
    seg_addr[0] = 0x100000;
    seg_addr[1] = seg_addr[0] + seg_pages_size[0];
    seg_addr[2] = seg_addr[1] + seg_pages_size[1];
    uint32_t load_data = h.seg_size[2] - h.bss_size;

    if (cb) cb(user, 0, "読み込み中");
    // セグメント読み込み
    uint32_t reloc_hdr[3][2];
    fseek(in, h.header_size, SEEK_SET);
    for (int i = 0; i < 3; i++) {
        uint8_t b[8] = {0};
        if (h.reloc_hdr_size > 8) { set_err(err, errlen, "対応していない3dsx形式です"); goto done; }
        if (fread(b, 1, h.reloc_hdr_size, in) != h.reloc_hdr_size) { set_err(err, errlen, "読み込みに失敗しました"); goto done; }
        reloc_hdr[i][0] = rd32(b); reloc_hdr[i][1] = rd32(b + 4);
    }
    for (int i = 0; i < 3; i++) {
        segs[i] = calloc(1, seg_pages_size[i] ? seg_pages_size[i] : 0x1000);
        if (!segs[i]) { set_err(err, errlen, "メモリ不足です"); goto done; }
        uint32_t load = (i == 2) ? load_data : h.seg_size[i];
        if (load && fread(segs[i], 1, load, in) != load) { set_err(err, errlen, "読み込みに失敗しました"); goto done; }
    }
    // 再配置(hbloaderと同じ手順)
    if (cb) cb(user, 5, "再配置中");
    {
        uint32_t offsets[2] = {seg_pages_size[0], seg_pages_size[0] + seg_pages_size[1]};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 2; j++) {
                uint32_t n = reloc_hdr[i][j];
                uint32_t p = 0;
                for (uint32_t k = 0; k < n; k++) {
                    uint8_t e[4];
                    if (fread(e, 1, 4, in) != 4) { set_err(err, errlen, "再配置情報が壊れています"); goto done; }
                    p += rd16(e);
                    uint32_t patch = rd16(e + 2);
                    for (uint32_t m = 0; m < patch; m++, p++) {
                        if (p * 4 + 4 > seg_pages_size[i]) { set_err(err, errlen, "再配置情報が壊れています"); goto done; }
                        uint32_t orig = rd32(segs[i] + p * 4);
                        uint32_t subtype = orig >> 28;
                        uint32_t off = orig & 0x0fffffff;
                        uint32_t addr;
                        if (off < offsets[0]) addr = seg_addr[0] + off;
                        else if (off < offsets[1]) addr = seg_addr[1] + off - offsets[0];
                        else addr = seg_addr[2] + off - offsets[1];
                        uint32_t val;
                        if (j == 0) {
                            if (subtype != 0) { set_err(err, errlen, "対応していない再配置形式です"); goto done; }
                            val = addr;
                        } else {
                            val = addr - (seg_addr[i] + p * 4);
                            if (subtype == 1) val &= 0x7fffffff;
                            else if (subtype != 0) { set_err(err, errlen, "対応していない再配置形式です"); goto done; }
                        }
                        wr32(segs[i] + p * 4, val);
                    }
                }
            }
        }
    }
    // アイコン(SMDH)
    icon = malloc(0x36c0);
    if (!icon) { set_err(err, errlen, "メモリ不足です"); goto done; }
    if (h.smdh_off) {
        fseek(in, h.smdh_off, SEEK_SET);
        if (fread(icon, 1, 0x36c0, in) != 0x36c0 || memcmp(icon, "SMDH", 4) != 0) {
            h.smdh_off = 0;
        }
    }
    if (!h.smdh_off) {
        memcpy(icon, tpl_icon, 0x36c0);
        for (int t = 0; t < 16; t++) {
            uint8_t *base = icon + 0x08 + t * 0x200;
            write_utf16(base, 0x40, info.name);
            write_utf16(base + 0x40, 0x80, info.name);
        }
    }
    // RomFS IVFCハッシュ
    uint32_t romfs_ivfc_size = 0, l2size = 0, l1size = 0, mhsize = 0;
    if (h.romfs_size) {
        if (cb) cb(user, 10, "RomFS変換中");
        l2size = align_up(h.romfs_size, 0x1000) / 0x1000 * 0x20;
        l1size = align_up(l2size, 0x1000) / 0x1000 * 0x20;
        mhsize = align_up(l1size, 0x1000) / 0x1000 * 0x20;
        l2hash = malloc(l2size); l1hash = malloc(l1size); masterhash = malloc(mhsize);
        if (!l2hash || !l1hash || !masterhash) { set_err(err, errlen, "メモリ不足です"); goto done; }
        uint8_t *blk = malloc(0x1000);
        if (!blk) { set_err(err, errlen, "メモリ不足です"); goto done; }
        fseek(in, h.romfs_off, SEEK_SET);
        uint32_t remain = h.romfs_size;
        for (uint32_t o = 0; o < l2size; o += 0x20) {
            memset(blk, 0, 0x1000);
            uint32_t take = remain > 0x1000 ? 0x1000 : remain;
            if (take && fread(blk, 1, take, in) != take) { free(blk); set_err(err, errlen, "RomFS読み込みに失敗しました"); goto done; }
            remain -= take;
            sha256_once(blk, 0x1000, l2hash + o);
        }
        for (uint32_t o = 0; o < l1size; o += 0x20) {
            memset(blk, 0, 0x1000);
            uint32_t src = (o / 0x20) * 0x1000;
            if (src < l2size) memcpy(blk, l2hash + src, l2size - src > 0x1000 ? 0x1000 : l2size - src);
            sha256_once(blk, 0x1000, l1hash + o);
        }
        for (uint32_t o = 0; o < mhsize; o += 0x20) {
            memset(blk, 0, 0x1000);
            uint32_t src = (o / 0x20) * 0x1000;
            if (src < l1size) memcpy(blk, l1hash + src, l1size - src > 0x1000 ? 0x1000 : l1size - src);
            sha256_once(blk, 0x1000, masterhash + o);
        }
        free(blk);
        romfs_ivfc_size = 0x1000 + align_up(h.romfs_size, 0x1000)
                        + align_up(l1size, 0x1000) + align_up(l2size, 0x1000);
    }

    // サイズ計算
    uint32_t code_size = seg_pages_size[0] + seg_pages_size[1] + align_up(load_data, 0x1000);
    struct { const char *name; const uint8_t *data; uint32_t size; } exefs_files[4];
    exefs_files[0].name = ".code"; exefs_files[0].data = NULL; exefs_files[0].size = code_size;
    exefs_files[1].name = "banner"; exefs_files[1].data = tpl_banner; exefs_files[1].size = sizeof(tpl_banner);
    exefs_files[2].name = "icon"; exefs_files[2].data = icon; exefs_files[2].size = 0x36c0;
    exefs_files[3].name = "logo"; exefs_files[3].data = tpl_logo; exefs_files[3].size = sizeof(tpl_logo);
    uint32_t exefs_body = 0;
    for (int i = 0; i < 4; i++) exefs_body += align_up(exefs_files[i].size, 0x200);
    uint32_t exefs_size = 0x200 + exefs_body;
    uint32_t ncch_size = 0xa00 + exefs_size + romfs_ivfc_size;

    // ExHeader
    uint8_t exhdr[0x800];
    memset(exhdr, 0, sizeof(exhdr));
    uint8_t *sci = exhdr, *aci = exhdr + 0x200;
    for (int i = 0; i < 8 && info.name[i]; i++)
        sci[i] = (uint8_t)info.name[i] >= 0x20 && (uint8_t)info.name[i] < 0x7f ? info.name[i] : '_';
    sci[0x0d] = 2;               // SDアプリ、無圧縮
    wr16(sci + 0x0e, 1);         // remaster version
    wr32(sci + 0x10, seg_addr[0]); wr32(sci + 0x14, seg_pages_size[0] / 0x1000); wr32(sci + 0x18, h.seg_size[0]);
    wr32(sci + 0x1c, 0x80000);   // スタック
    wr32(sci + 0x20, seg_addr[1]); wr32(sci + 0x24, seg_pages_size[1] / 0x1000); wr32(sci + 0x28, h.seg_size[1]);
    wr32(sci + 0x30, seg_addr[2]); wr32(sci + 0x34, align_up(load_data, 0x1000) / 0x1000); wr32(sci + 0x38, load_data);
    wr32(sci + 0x3c, h.bss_size);
    for (size_t i = 0; i < sizeof(deps); i++)
        wr64(sci + 0x40 + i * 8, 0x0004013000000002ULL | ((uint64_t)deps[i] << 8));
    wr64(sci + 0x1c8, info.title_id);   // jump id
    memcpy(aci, tpl_aci, 0x200);
    wr64(aci, info.title_id);
    aci[0x0c] = 3; aci[0x0d] = 0; aci[0x0e] = 4; aci[0x0f] = 0x30; // 804MHz+L2等
    wr32(aci + 0x48, 0x3fffff);         // FSアクセス全許可
    aci[0x4c] = aci[0x4d] = aci[0x4e] = 0;
    aci[0x4f] = h.romfs_size ? 0 : 1;   // no_romfs
    for (int i = 0; i < 34; i++) {
        memset(aci + 0x50 + i * 8, 0, 8);
        size_t sl = strlen(services[i]);
        if (sl > 8) sl = 8;
        memcpy(aci + 0x50 + i * 8, services[i], sl);
    }
    {
        static const uint8_t arm9desc[16] = {0xff,0x03,0,0,0,0,0,0,0,0,0,0,0,0,0,0x02};
        memcpy(aci + 0x1f0, arm9desc, 16);
    }
    memcpy(exhdr + 0x400, tpl_accessdesc_sig, 0x200);
    memcpy(exhdr + 0x600, aci, 0x200);
    exhdr[0x600 + 0x0e] = 5; exhdr[0x600 + 0x0f] = 0x18;  // makeromと同じ差分

    // ExeFSヘッダ
    uint8_t exefs_hdr[0x200];
    memset(exefs_hdr, 0, sizeof(exefs_hdr));
    {
        uint32_t foff = 0;
        for (int i = 0; i < 4; i++) {
            memcpy(exefs_hdr + i * 16, exefs_files[i].name, strlen(exefs_files[i].name));
            wr32(exefs_hdr + i * 16 + 8, foff);
            wr32(exefs_hdr + i * 16 + 12, exefs_files[i].size);
            foff += align_up(exefs_files[i].size, 0x200);
            uint8_t hash[32];
            if (i == 0) {
                sha256_ctx c; sha256_init(&c);
                sha256_update(&c, segs[0], seg_pages_size[0]);
                sha256_update(&c, segs[1], seg_pages_size[1]);
                sha256_update(&c, segs[2], align_up(load_data, 0x1000));
                sha256_final(&c, hash);
            } else {
                sha256_once(exefs_files[i].data, exefs_files[i].size, hash);
            }
            memcpy(exefs_hdr + 0x200 - 32 * (i + 1), hash, 32);
        }
    }
    // IVFCヘッダ
    uint8_t ivfc_hdr[0x5c];
    memset(ivfc_hdr, 0, sizeof(ivfc_hdr));
    if (h.romfs_size) {
        memcpy(ivfc_hdr, "IVFC", 4);
        wr32(ivfc_hdr + 4, 0x10000);
        wr32(ivfc_hdr + 8, mhsize);
        uint32_t l2off = align_up(l1size, 0x1000);
        uint32_t l3off = l2off + align_up(l2size, 0x1000);
        wr64(ivfc_hdr + 0x0c, 0);       wr64(ivfc_hdr + 0x14, l1size);       wr32(ivfc_hdr + 0x1c, 12);
        wr64(ivfc_hdr + 0x24, l2off);   wr64(ivfc_hdr + 0x2c, l2size);       wr32(ivfc_hdr + 0x34, 12);
        wr64(ivfc_hdr + 0x3c, l3off);   wr64(ivfc_hdr + 0x44, h.romfs_size); wr32(ivfc_hdr + 0x4c, 12);
        wr32(ivfc_hdr + 0x54, 0x5c);
    }
    // NCCHヘッダ
    uint8_t ncch_hdr[0x200];
    memset(ncch_hdr, 0, sizeof(ncch_hdr));
    memcpy(ncch_hdr, tpl_ncch_sig, 0x100);
    memcpy(ncch_hdr + 0x100, "NCCH", 4);
    wr32(ncch_hdr + 0x104, ncch_size / 0x200);
    wr64(ncch_hdr + 0x108, info.title_id);
    memcpy(ncch_hdr + 0x110, "00", 2);
    wr16(ncch_hdr + 0x112, 2);
    wr64(ncch_hdr + 0x118, info.title_id);
    {
        uint32_t crc = crc32_of(info.name);
        char prod[17];
        snprintf(prod, sizeof(prod), "CTR-P-C%c%c%c",
                 'A' + (crc % 26), 'A' + ((crc >> 5) % 26), 'A' + ((crc >> 10) % 26));
        memcpy(ncch_hdr + 0x150, prod, strlen(prod));
    }
    sha256_once(exhdr, 0x400, ncch_hdr + 0x160);
    wr32(ncch_hdr + 0x180, 0x400);
    {
        static const uint8_t flags[8] = {0,0,0,0,0x01,0x02,0x00,0x07};
        memcpy(ncch_hdr + 0x188, flags, 8);
    }
    wr32(ncch_hdr + 0x1a0, 0xa00 / 0x200);
    wr32(ncch_hdr + 0x1a4, exefs_size / 0x200);
    wr32(ncch_hdr + 0x1a8, 1);
    sha256_once(exefs_hdr, 0x200, ncch_hdr + 0x1c0);
    if (h.romfs_size) {
        wr32(ncch_hdr + 0x1b0, (0xa00 + exefs_size) / 0x200);
        wr32(ncch_hdr + 0x1b4, romfs_ivfc_size / 0x200);
        wr32(ncch_hdr + 0x1b8, 1);
        // RomFSスーパーブロック(先頭0x200)ハッシュ
        sha256_ctx c; sha256_init(&c);
        sha256_update(&c, ivfc_hdr, sizeof(ivfc_hdr));
        uint8_t zeros[0x200] = {0};
        sha256_update(&c, zeros, 4);
        sha256_update(&c, masterhash, mhsize);
        uint32_t done = sizeof(ivfc_hdr) + 4 + mhsize;
        if (done < 0x200) sha256_update(&c, zeros, 0x200 - done);
        sha256_final(&c, ncch_hdr + 0x1e0);
    }

    // NCCH全体をハッシュ計算しながら書き出すための共通処理
    // (まずハッシュだけ計算し、TMDを作ってから本書き込み)
    uint8_t ncch_hash[32];
    for (int pass = 0; pass < 2; pass++) {
        writer w;
        memset(&w, 0, sizeof(w));
        w.cb = cb; w.user = user;
        w.phase = pass == 0 ? "ハッシュ計算中" : "書き込み中";
        w.total = ncch_size;
        sha256_ctx hc;
        if (pass == 0) { sha256_init(&hc); w.hash = &hc; }
        else {
            out = fopen(out_path, "wb");
            if (!out) { set_err(err, errlen, "出力ファイルを作れません(ciaフォルダを確認)"); goto done; }
            // CIAヘッダ+証明書+チケット+TMD
            uint32_t meta_size = 0x400 + 0x36c0;
            uint8_t cia_hdr[0x2020];
            memset(cia_hdr, 0, sizeof(cia_hdr));
            wr32(cia_hdr, 0x2020);
            wr32(cia_hdr + 8, sizeof(tpl_cert));
            wr32(cia_hdr + 0xc, sizeof(tpl_ticket));
            wr32(cia_hdr + 0x10, sizeof(tpl_tmd));
            wr32(cia_hdr + 0x14, meta_size);
            wr64(cia_hdr + 0x18, ncch_size);
            cia_hdr[0x20] = 0x80;
            writer hw; memset(&hw, 0, sizeof(hw)); hw.out = out;
            w_write(&hw, cia_hdr, sizeof(cia_hdr));
            w_write(&hw, tpl_cert, sizeof(tpl_cert)); w_align(&hw, 64);
            uint8_t ticket[sizeof(tpl_ticket)];
            memcpy(ticket, tpl_ticket, sizeof(ticket));
            wr64be(ticket + 0x1dc, info.title_id);
            w_write(&hw, ticket, sizeof(ticket)); w_align(&hw, 64);
            uint8_t tmd[sizeof(tpl_tmd)];
            memcpy(tmd, tpl_tmd, sizeof(tmd));
            wr64be(tmd + 0x18c, info.title_id);
            wr16be(tmd + 0x180 + 0x5c, 0x0400);  // バージョン1.0.0
            uint32_t chunk_off = 0x180 + 0x984;
            wr32be(tmd + chunk_off, crc32_of(info.name));
            wr64be(tmd + chunk_off + 8, ncch_size);
            memcpy(tmd + chunk_off + 16, ncch_hash, 32);
            sha256_once(tmd + chunk_off, 0x30, tmd + 0x180 + 0x88);
            sha256_once(tmd + 0x180 + 0x84, 0x900, tmd + 0x180 + 0x64);
            w_write(&hw, tmd, sizeof(tmd)); w_align(&hw, 64);
            if (hw.failed) { set_err(err, errlen, "書き込みに失敗しました(空き容量を確認)"); goto done; }
            w.out = out;
            w.total = ncch_size + meta_size;
        }
        w_write(&w, ncch_hdr, sizeof(ncch_hdr));
        w_write(&w, exhdr, sizeof(exhdr));
        w_write(&w, exefs_hdr, sizeof(exefs_hdr));
        w_write(&w, segs[0], seg_pages_size[0]);
        w_write(&w, segs[1], seg_pages_size[1]);
        w_write(&w, segs[2], align_up(load_data, 0x1000));
        for (int i = 1; i < 4; i++) {
            w_write(&w, exefs_files[i].data, exefs_files[i].size);
            w_pad(&w, align_up(exefs_files[i].size, 0x200) - exefs_files[i].size);
        }
        if (h.romfs_size) {
            w_write(&w, ivfc_hdr, sizeof(ivfc_hdr));
            w_pad(&w, 4);
            w_write(&w, masterhash, mhsize);
            w_pad(&w, 0x1000 - (sizeof(ivfc_hdr) + 4 + mhsize));
            // RomFS本体をストリーム
            fseek(in, h.romfs_off, SEEK_SET);
            uint8_t *buf = malloc(0x8000);
            if (!buf) { set_err(err, errlen, "メモリ不足です"); goto done; }
            uint32_t remain = h.romfs_size;
            while (remain && !w.failed) {
                uint32_t take = remain > 0x8000 ? 0x8000 : remain;
                if (fread(buf, 1, take, in) != take) { w.failed = 1; break; }
                w_write(&w, buf, take);
                remain -= take;
            }
            free(buf);
            w_pad(&w, align_up(h.romfs_size, 0x1000) - h.romfs_size);
            w_write(&w, l1hash, l1size);
            w_pad(&w, align_up(l1size, 0x1000) - l1size);
            w_write(&w, l2hash, l2size);
            w_pad(&w, align_up(l2size, 0x1000) - l2size);
        }
        if (w.failed) { set_err(err, errlen, "書き込みに失敗しました(空き容量を確認)"); goto done; }
        if (pass == 0) {
            sha256_final(&hc, ncch_hash);
        } else {
            // メタデータ(依存リスト+アイコン)
            uint8_t meta[0x400];
            memset(meta, 0, sizeof(meta));
            for (size_t i = 0; i < sizeof(deps); i++)
                wr64(meta + i * 8, 0x0004013000000002ULL | ((uint64_t)deps[i] << 8));
            w_write(&w, meta, sizeof(meta));
            w_write(&w, icon, 0x36c0);
            if (w.failed) { set_err(err, errlen, "書き込みに失敗しました(空き容量を確認)"); goto done; }
        }
    }
    if (out && fclose(out) != 0) { out = NULL; set_err(err, errlen, "書き込みに失敗しました"); goto done; }
    out = NULL;
    if (cb) cb(user, 100, "完了");
    rc = 0;
done:
    if (out) fclose(out);
    if (rc != 0) remove(out_path);
    for (int i = 0; i < 3; i++) free(segs[i]);
    free(icon); free(l2hash); free(l1hash); free(masterhash);
    fclose(in);
    return rc;
}
