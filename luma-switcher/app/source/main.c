// Luma Switcher
// Luma+ と本家Luma3DS の boot.firm を切り替えるファイル切り替えツール。
//
// 公式Lumaのboot.firmは同梱・再配布しない。公式配布元からその場で
// ダウンロードするか、ユーザーが自分でSDに置いた
// ファイルだけを使う:
//   sdmc:/LumaSwitcher/luma-plus/boot.firm  (Luma+用スロット)
//   sdmc:/LumaSwitcher/luma/boot.firm       (本家Luma用スロット)
//
// 現在判定: SDルート boot.firm と CTRNANDルート /boot.firm のSHA256を
// 各スロットと比較して「Luma+ / 本家Luma / 不明」を表示する。
// 切り替え: 現在のSD/CTRNAND boot.firmを LumaSwitcher/backup/ へ
// 日時付きでバックアップしてから、両方を tmp→rename で置き換え、
// 読み戻しSHA256で検証する。失敗時はバックアップからロールバックする。
//
// CTGP-7等の判定回避・公式ビルド偽装はしない。あくまで、ユーザーが
// 置いたboot.firmファイルを差し替えるだけのツールである。
//
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <jansson.h>
#include <minizip/unzip.h>
#include <malloc.h>
#include <mbedtls/sha256.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define APP_VERSION "1.1.1"
#define BASE_DIR    "sdmc:/LumaSwitcher"
#define SLOT_PLUS   BASE_DIR "/luma-plus/boot.firm"
#define SLOT_LUMA   BASE_DIR "/luma/boot.firm"
#define BACKUP_DIR  BASE_DIR "/backup"
#define SD_FIRM     "sdmc:/boot.firm"
#define SD_TMP      "sdmc:/boot.firm.tmp"
#define SD_BAK      "sdmc:/boot.firm.bak"
#define FIRM_MIN    (100 * 1024)
#define FIRM_MAX    (4 * 1024 * 1024)

// メインスレッドのスタックを拡大する(libctru既定32KB対策)。
u32 __stacksize__ = 512 * 1024;

// ---------- UI基盤 (mk7mod流用) ----------
static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;

#define COL_BG     C2D_Color32(0x14, 0x1B, 0x2E, 0xFF)
#define COL_BG2    C2D_Color32(0x0E, 0x13, 0x20, 0xFF)
#define COL_HEAD   C2D_Color32(0x1D, 0x2A, 0x47, 0xFF)
#define COL_SEL    C2D_Color32(0x2A, 0x4A, 0x7A, 0xFF)
#define COL_ACCENT C2D_Color32(0x7F, 0xC8, 0xFF, 0xFF)
#define COL_TEXT   C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define COL_GRAY   C2D_Color32(0xAA, 0xBB, 0xCC, 0xFF)
#define COL_YELLOW C2D_Color32(0xFF, 0xE0, 0x8A, 0xFF)
#define COL_GREEN  C2D_Color32(0x8A, 0xE8, 0x9A, 0xFF)
#define COL_RED    C2D_Color32(0xFF, 0x8A, 0x8A, 0xFF)
#define COL_PURPLE C2D_Color32(0xC8, 0x9A, 0xFF, 0xFF)

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static float text_width(float scale, const char *str) {
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&text, scale, scale, &w, &h);
    return w;
}

// 幅に収まるよう末尾を切る(UTF-8境界を守る)
static void draw_text_fit(float x, float y, float scale, u32 color,
                          const char *str, float maxW) {
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", str);
    while (buf[0] && text_width(scale, buf) > maxW) {
        size_t n = strlen(buf);
        n--;
        while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80) n--;
        buf[n] = '\0';
    }
    draw_text(x, y, scale, color, buf);
}

// ---------- 状態 ----------
typedef struct {
    bool exists;
    bool valid;          // FIRMマジック+サイズ範囲OK
    long size;
    char sha[65];
    char problem[80];    // validでない理由(日本語)
} FirmInfo;

static FirmInfo slotPlus, slotLuma;  // スロット
static FirmInfo curSd, curNand;      // 現在のSD/CTRNAND boot.firm

static char statusLines[4][160];
static float dlProgress = -1.0f;
static char dlLabel[128] = "";
static int statusCount = 0;
static bool rebootReady = false; // 切り替え完了後、Aで即再起動

static void set_status(const char *fmt, ...) {
    char buf[640];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    statusCount = 0;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save);
         line && statusCount < 4;
         line = strtok_r(NULL, "\n", &save)) {
        snprintf(statusLines[statusCount], sizeof(statusLines[0]), "%s", line);
        statusCount++;
    }
}

// 前方宣言(描画は状態判定の後で定義)
static void draw(void);
static void draw_confirm(bool toPlus);

// ---------- ファイル補助 ----------
static bool exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static void mkdir_p(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 6; *p; p++) { // "sdmc:/" の後から
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

// SDへの書き込みを確定させる(確定しないと旧boot.firmで起動し得る)
static void sd_commit(void) {
    FS_Archive archive;
    if (R_SUCCEEDED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC,
                                       fsMakePath(PATH_EMPTY, "")))) {
        FSUSER_ControlArchive(archive, ARCHIVE_ACTION_COMMIT_SAVE_DATA,
                              NULL, 0, NULL, 0);
        FSUSER_CloseArchive(archive);
    }
    svcSleepThread(200 * 1000 * 1000LL); // 200ms
}

static void sha256_hex_mem(const void *data, size_t size, char hex[65]) {
    u8 hash[32];
    mbedtls_sha256((const unsigned char *)data, size, hash, 0);
    for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", hash[i]);
    hex[64] = '\0';
}

// ファイルのSHA256(hex)を計算する。失敗時はfalse。(updater流用)
static bool file_sha256_hex(const char *path, char hex[65], long *sizeOut) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    u8 *buf = malloc(32768);
    if (!buf) { fclose(f); mbedtls_sha256_free(&sha); return false; }
    size_t n;
    long total = 0;
    while ((n = fread(buf, 1, 32768, f)) > 0) {
        mbedtls_sha256_update(&sha, buf, n);
        total += (long)n;
    }
    bool ok = !ferror(f);
    free(buf);
    fclose(f);
    u8 hash[32];
    mbedtls_sha256_finish(&sha, hash);
    mbedtls_sha256_free(&sha);
    if (!ok) return false;
    for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", hash[i]);
    hex[64] = '\0';
    if (sizeOut) *sizeOut = total;
    return true;
}

// CTRNAND側 /boot.firm (ルート) のサイズとSHA256(hex)を取得する。
// 無ければfalse。(updater流用)
static bool ctrnand_firm_info(char hex[65], long *sizeOut) {
    FS_Archive archive;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_NAND_CTR_FS,
                                    fsMakePath(PATH_EMPTY, ""))))
        return false;
    Handle handle;
    Result res = FSUSER_OpenFile(&handle, archive,
                                 fsMakePath(PATH_ASCII, "/boot.firm"),
                                 FS_OPEN_READ, 0);
    if (R_FAILED(res)) { FSUSER_CloseArchive(archive); return false; }
    u64 size = 0;
    FSFILE_GetSize(handle, &size);
    bool ok = size > 0 && size <= 8 * 1024 * 1024;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    u8 *buf = ok ? malloc(32768) : NULL;
    if (!buf) ok = false;
    u64 off = 0;
    while (ok && off < size) {
        u32 want = (u32)((size - off > 32768) ? 32768 : (size - off));
        u32 read = 0;
        if (R_FAILED(FSFILE_Read(handle, &read, off, buf, want)) || read != want)
            ok = false;
        else {
            mbedtls_sha256_update(&sha, buf, read);
            off += read;
        }
    }
    free(buf);
    FSFILE_Close(handle);
    FSUSER_CloseArchive(archive);
    u8 hash[32];
    mbedtls_sha256_finish(&sha, hash);
    mbedtls_sha256_free(&sha);
    if (!ok) return false;
    for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", hash[i]);
    hex[64] = '\0';
    if (sizeOut) *sizeOut = (long)size;
    return true;
}

// CTRNAND /boot.firm をメモリへ読む。無ければNULL。
static u8 *ctrnand_read_mem(long *sizeOut) {
    FS_Archive archive;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_NAND_CTR_FS,
                                    fsMakePath(PATH_EMPTY, ""))))
        return NULL;
    Handle handle;
    Result res = FSUSER_OpenFile(&handle, archive,
                                 fsMakePath(PATH_ASCII, "/boot.firm"),
                                 FS_OPEN_READ, 0);
    if (R_FAILED(res)) { FSUSER_CloseArchive(archive); return NULL; }
    u64 size = 0;
    FSFILE_GetSize(handle, &size);
    u8 *data = NULL;
    if (size > 0 && size <= 8 * 1024 * 1024) {
        data = malloc(size);
        u32 read = 0;
        if (!data ||
            R_FAILED(FSFILE_Read(handle, &read, 0, data, (u32)size)) ||
            read != size) {
            free(data);
            data = NULL;
        } else if (sizeOut) {
            *sizeOut = (long)size;
        }
    }
    FSFILE_Close(handle);
    FSUSER_CloseArchive(archive);
    return data;
}

// SD上のファイルをメモリへ読む。失敗時はNULL。
static u8 *read_file_mem(const char *path, long *sizeOut) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > 8 * 1024 * 1024) { fclose(f); return NULL; }
    u8 *data = malloc(size);
    if (!data || fread(data, 1, size, f) != (size_t)size) {
        free(data);
        fclose(f);
        return NULL;
    }
    fclose(f);
    if (sizeOut) *sizeOut = size;
    return data;
}

// メモリ内容をSDへ tmp→rename で書く(既存は .bak 退避してから置換、
// 失敗時は .bak から戻す)。dst.tmp / dst.bak を使う。
static bool write_sd_atomic(const char *dst, const u8 *data, long size,
                            char *err, size_t errSize) {
    char tmp[560], bak[560];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    snprintf(bak, sizeof(bak), "%s.bak", dst);
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", dst);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; mkdir_p(dir); }

    FILE *out = fopen(tmp, "wb");
    if (!out) {
        snprintf(err, errSize, "SDへ書き込めませんでした (空き容量を確認)");
        return false;
    }
    bool ok = fwrite(data, 1, size, out) == (size_t)size;
    if (fflush(out) != 0) ok = false;
    if (fclose(out) != 0) ok = false;
    if (!ok) {
        unlink(tmp);
        snprintf(err, errSize, "SDへの書き込みに失敗しました");
        return false;
    }
    // tmpを読み戻して検証してから置換する
    char wantHex[65], gotHex[65];
    long gotSize = 0;
    sha256_hex_mem(data, size, wantHex);
    if (!file_sha256_hex(tmp, gotHex, &gotSize) ||
        gotSize != size || strcmp(gotHex, wantHex) != 0) {
        unlink(tmp);
        snprintf(err, errSize, "書き込んだファイルの検証に失敗しました");
        return false;
    }
    unlink(bak);
    bool hadOld = rename(dst, bak) == 0;
    if (rename(tmp, dst) != 0) {
        if (hadOld) rename(bak, dst);
        unlink(tmp);
        snprintf(err, errSize, "%s の置換に失敗しました", dst);
        return false;
    }
    unlink(bak);
    sd_commit();
    // 置換後の読み戻し検証
    if (!file_sha256_hex(dst, gotHex, &gotSize) ||
        gotSize != size || strcmp(gotHex, wantHex) != 0) {
        snprintf(err, errSize, "%s の置換を確認できませんでした", dst);
        return false;
    }
    return true;
}

// SDルート boot.firm を直接上書きする(v1.1.1)。
// rename置換だと古いディレクトリエントリが残り、起動側が旧ファイルを
// 読む場合があるため、既存ファイルへその場で書き込む方式にした。
static bool write_sd_direct(const char *dst, const u8 *data, long size,
                            char *err, size_t errSize) {
    FILE *out = fopen(dst, "wb");
    if (!out) {
        snprintf(err, errSize, "SDへ書き込めませんでした (空き容量を確認)");
        return false;
    }
    bool ok = fwrite(data, 1, size, out) == (size_t)size;
    if (fflush(out) != 0) ok = false;
    if (fclose(out) != 0) ok = false;
    if (!ok) {
        snprintf(err, errSize, "SDへの書き込みに失敗しました");
        return false;
    }
    unlink(SD_TMP);
    unlink(SD_BAK);
    sd_commit();
    char wantHex[65], gotHex[65];
    long gotSize = 0;
    sha256_hex_mem(data, size, wantHex);
    if (!file_sha256_hex(dst, gotHex, &gotSize) ||
        gotSize != size || strcmp(gotHex, wantHex) != 0) {
        snprintf(err, errSize, "%s の置換を確認できませんでした", dst);
        return false;
    }
    return true;
}

// CTRNANDルート /boot.firm を直接上書きし、commit後に
// 読み戻しSHA256で検証する。(updaterのupdate_ctrnand流用・汎用化)
static bool write_ctrnand(const u8 *data, long size,
                          char *err, size_t errSize) {
    FS_Archive archive;
    Result res = FSUSER_OpenArchive(&archive, ARCHIVE_NAND_CTR_FS,
                                    fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(res)) {
        snprintf(err, errSize, "CTRNANDを開けませんでした (0x%08lX)",
                 (unsigned long)res);
        return false;
    }
    // v1.1.1: rename置換ではなく既存ファイルへ直接上書きする。
    // 無ければ新規作成する。
    Handle handle;
    res = FSUSER_OpenFile(&handle, archive,
                          fsMakePath(PATH_ASCII, "/boot.firm"),
                          FS_OPEN_WRITE, 0);
    if (R_FAILED(res)) {
        res = FSUSER_OpenFile(&handle, archive,
                              fsMakePath(PATH_ASCII, "/boot.firm"),
                              FS_OPEN_CREATE | FS_OPEN_WRITE, 0);
    }
    if (R_FAILED(res)) {
        FSUSER_CloseArchive(archive);
        snprintf(err, errSize, "CTRNANDへ書き込めませんでした (0x%08lX)",
                 (unsigned long)res);
        return false;
    }
    res = FSFILE_SetSize(handle, (u64)size);
    u32 written = 0;
    if (R_SUCCEEDED(res))
        res = FSFILE_Write(handle, &written, 0, data, (u32)size, FS_WRITE_FLUSH);
    FSFILE_Close(handle);
    // 旧方式の残骸を掃除してから確定する
    FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/boot.firm.tmp"));
    FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/boot.firm.bak"));
    FSUSER_ControlArchive(archive, ARCHIVE_ACTION_COMMIT_SAVE_DATA,
                          NULL, 0, NULL, 0);
    FSUSER_CloseArchive(archive);
    if (R_FAILED(res) || written != (u32)size) {
        snprintf(err, errSize, "CTRNANDへの書き込みに失敗しました (0x%08lX)",
                 (unsigned long)res);
        return false;
    }
    // 読み戻してSHA256が一致するか検証する
    char wantHex[65], gotHex[65];
    long gotSize = 0;
    sha256_hex_mem(data, size, wantHex);
    if (!ctrnand_firm_info(gotHex, &gotSize) ||
        gotSize != size || strcmp(gotHex, wantHex) != 0) {
        snprintf(err, errSize, "CTRNANDのboot.firm置換を確認できませんでした");
        return false;
    }
    return true;
}

// CTRNAND /boot.firm を消す(元々無かった状態へのロールバック用)
static bool delete_ctrnand_firm(void) {
    FS_Archive archive;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_NAND_CTR_FS,
                                    fsMakePath(PATH_EMPTY, ""))))
        return false;
    Result res = FSUSER_DeleteFile(archive,
                                   fsMakePath(PATH_ASCII, "/boot.firm"));
    FSUSER_ControlArchive(archive, ARCHIVE_ACTION_COMMIT_SAVE_DATA,
                          NULL, 0, NULL, 0);
    FSUSER_CloseArchive(archive);
    return R_SUCCEEDED(res);
}

// ---------- boot.firm検証・現在判定 ----------
// スロット/現在ファイルの情報を集める。valid判定は
// 先頭"FIRM"マジック + サイズ100KB〜4MB。
static void inspect_sd_firm(const char *path, FirmInfo *info) {
    memset(info, 0, sizeof(*info));
    struct stat st;
    if (stat(path, &st) != 0) {
        snprintf(info->problem, sizeof(info->problem), "未配置");
        return;
    }
    info->exists = true;
    info->size = (long)st.st_size;
    if (!file_sha256_hex(path, info->sha, NULL)) {
        snprintf(info->problem, sizeof(info->problem), "読み取れません");
        return;
    }
    if (info->size < FIRM_MIN || info->size > FIRM_MAX) {
        snprintf(info->problem, sizeof(info->problem),
                 "サイズ異常 (%ld KB)", info->size / 1024);
        return;
    }
    FILE *f = fopen(path, "rb");
    char magic[4] = {0};
    bool magicOk = f && fread(magic, 1, 4, f) == 4 &&
                   memcmp(magic, "FIRM", 4) == 0;
    if (f) fclose(f);
    if (!magicOk) {
        snprintf(info->problem, sizeof(info->problem),
                 "boot.firmではありません (FIRMヘッダなし)");
        return;
    }
    info->valid = true;
}

static void inspect_ctrnand_firm(FirmInfo *info) {
    memset(info, 0, sizeof(*info));
    if (!ctrnand_firm_info(info->sha, &info->size)) {
        snprintf(info->problem, sizeof(info->problem), "ありません");
        return;
    }
    info->exists = true;
    info->valid = info->size >= FIRM_MIN && info->size <= FIRM_MAX;
    if (!info->valid)
        snprintf(info->problem, sizeof(info->problem),
                 "サイズ異常 (%ld KB)", info->size / 1024);
}

static void refresh_state(void) {
    mkdir_p(BASE_DIR "/luma");
    mkdir_p(BASE_DIR "/luma-plus");
    mkdir_p(BACKUP_DIR);
    inspect_sd_firm(SLOT_PLUS, &slotPlus);
    inspect_sd_firm(SLOT_LUMA, &slotLuma);
    inspect_sd_firm(SD_FIRM, &curSd);
    inspect_ctrnand_firm(&curNand);
}

// 現在ファイルがどちらのスロットと一致するか
typedef enum { CLS_NONE, CLS_PLUS, CLS_LUMA, CLS_BOTH, CLS_UNKNOWN } Cls;

static Cls classify(const FirmInfo *cur) {
    if (!cur->exists || !cur->sha[0]) return CLS_NONE;
    bool isPlus = slotPlus.exists && slotPlus.sha[0] &&
                  strcmp(cur->sha, slotPlus.sha) == 0;
    bool isLuma = slotLuma.exists && slotLuma.sha[0] &&
                  strcmp(cur->sha, slotLuma.sha) == 0;
    if (isPlus && isLuma) return CLS_BOTH;
    if (isPlus) return CLS_PLUS;
    if (isLuma) return CLS_LUMA;
    return CLS_UNKNOWN;
}

static const char *cls_name(Cls c) {
    switch (c) {
    case CLS_PLUS: return "Luma+";
    case CLS_LUMA: return "本家Luma";
    case CLS_BOTH: return "Luma+／本家Luma (両スロット同一)";
    case CLS_NONE: return "なし";
    default:       return "不明";
    }
}

static u32 cls_color(Cls c) {
    switch (c) {
    case CLS_PLUS: return COL_PURPLE;
    case CLS_LUMA: return COL_ACCENT;
    case CLS_BOTH: return COL_GREEN;
    case CLS_NONE: return COL_RED;
    default:       return COL_YELLOW;
    }
}

// ---------- 切り替え ----------
// 日時付きバックアップ先パスを作る(同名があれば連番)
static void backup_path(char *out, size_t outSize, const char *kind) {
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tmv);
    snprintf(out, outSize, BACKUP_DIR "/boot-%s-%s.firm", kind, stamp);
    for (int i = 2; exists(out) && i < 100; i++)
        snprintf(out, outSize, BACKUP_DIR "/boot-%s-%s-%d.firm",
                 kind, stamp, i);
}

// ロールバック: バックアップがあれば戻し、元々無ければ消す。
// 戻り値は両方成功したか。
static bool rollback(const char *sdBackup, bool sdHad,
                     const char *nandBackup, bool nandHad) {
    bool ok = true;
    char err[160];
    if (sdHad && sdBackup[0]) {
        long size = 0;
        u8 *data = read_file_mem(sdBackup, &size);
        if (!data || !write_sd_direct(SD_FIRM, data, size, err, sizeof(err)))
            ok = false;
        free(data);
    } else if (!sdHad) {
        unlink(SD_FIRM);
        unlink(SD_TMP);
        unlink(SD_BAK);
        sd_commit();
    }
    if (nandHad && nandBackup[0]) {
        long size = 0;
        u8 *data = read_file_mem(nandBackup, &size);
        if (!data || !write_ctrnand(data, size, err, sizeof(err)))
            ok = false;
        free(data);
    } else if (!nandHad) {
        if (!delete_ctrnand_firm()) ok = false;
    }
    return ok;
}

static void do_switch(bool toPlus) {
    const char *slotPath = toPlus ? SLOT_PLUS : SLOT_LUMA;
    const char *targetName = toPlus ? "Luma+" : "本家Luma";
    FirmInfo *slot = toPlus ? &slotPlus : &slotLuma;
    char err[200];

    refresh_state();
    rebootReady = false;
    if (slotPlus.valid && slotLuma.valid &&
        strcmp(slotPlus.sha, slotLuma.sha) == 0) {
        set_status("両スロットが同じファイルです。\n切り替えても変わりません。\nSELECTで両方取得し直してください");
        return;
    }
    if (!slot->exists) {
        set_status("%sのboot.firmが未配置です。\n%s\nに置いてからもう一度どうぞ",
                   targetName, slotPath + 6); // "sdmc:/" を外して表示
        return;
    }
    if (!slot->valid) {
        set_status("%sスロットのboot.firmが異常なため中止しました。\n理由: %s",
                   targetName, slot->problem);
        return;
    }

    long firmSize = 0;
    u8 *firm = read_file_mem(slotPath, &firmSize);
    if (!firm || firmSize < FIRM_MIN || firmSize > FIRM_MAX ||
        memcmp(firm, "FIRM", 4) != 0) {
        free(firm);
        set_status("%sスロットのboot.firmを読み取れませんでした。中止します",
                   targetName);
        return;
    }

    // 1) 現在のSD/CTRNAND boot.firmを日時付きバックアップ
    //    (バックアップできない場合は切り替えに入らない)
    char sdBackup[560] = "", nandBackup[560] = "";
    bool sdHad = curSd.exists;
    bool nandHad = curNand.exists;
    set_status("%sへ切り替え中…\n現在のboot.firmをバックアップしています", targetName);
    draw();
    if (sdHad) {
        long size = 0;
        u8 *old = read_file_mem(SD_FIRM, &size);
        backup_path(sdBackup, sizeof(sdBackup), "sd");
        bool ok = old && write_sd_atomic(sdBackup, old, size, err, sizeof(err));
        free(old);
        if (!ok) {
            free(firm);
            set_status("SDのboot.firmをバックアップできませんでした。中止します。\n%s", err);
            return;
        }
    }
    if (nandHad) {
        long size = 0;
        u8 *old = ctrnand_read_mem(&size);
        backup_path(nandBackup, sizeof(nandBackup), "ctrnand");
        bool ok = old && write_sd_atomic(nandBackup, old, size, err, sizeof(err));
        free(old);
        if (!ok) {
            free(firm);
            set_status("本体のboot.firmをバックアップできませんでした。中止します。\n%s", err);
            return;
        }
    }

    // 2) SDルートを置き換え(読み戻しSHA256検証つき)
    set_status("%sへ切り替え中…\nSDのboot.firmを置き換えています", targetName);
    draw();
    if (!write_sd_direct(SD_FIRM, firm, firmSize, err, sizeof(err))) {
        bool rb = rollback(sdBackup, sdHad, nandBackup, nandHad);
        free(firm);
        refresh_state();
        set_status("SDの置き換えに失敗しました。\n%s\n%s",
                   err,
                   rb ? "元のboot.firmへ戻しました"
                      : "ロールバックにも失敗しました。backupフォルダから手動で戻してください");
        return;
    }

    // 3) CTRNANDルートを置き換え(読み戻しSHA256検証つき)
    set_status("%sへ切り替え中…\n本体(CTRNAND)のboot.firmを置き換えています", targetName);
    draw();
    if (!write_ctrnand(firm, firmSize, err, sizeof(err))) {
        bool rb = rollback(sdBackup, sdHad, nandBackup, nandHad);
        free(firm);
        refresh_state();
        set_status("本体の置き換えに失敗しました。\n%s\n%s",
                   err,
                   rb ? "SD・本体とも元のboot.firmへ戻しました"
                      : "ロールバックにも失敗しました。backupフォルダから手動で戻してください");
        return;
    }
    free(firm);

    // 4) 最終確認: SD・本体ともスロットと一致するか
    refresh_state();
    Cls want = toPlus ? CLS_PLUS : CLS_LUMA;
    Cls sdCls = classify(&curSd);
    Cls nandCls = classify(&curNand);
    bool sdOk = sdCls == want || sdCls == CLS_BOTH;
    bool nandOk = nandCls == want || nandCls == CLS_BOTH;
    if (sdOk && nandOk) {
        rebootReady = true;
        set_status("%sへの切り替え完了！ (%.8s)\nSD・本体とも置き換えと検証が済みました。\nAボタンで今すぐ再起動します",
                   targetName, slot->sha);
    } else {
        set_status("置き換え後の判定が一致しません。\nSD: %s / 本体: %s\nbackupフォルダに元のファイルがあります",
                   cls_name(sdCls), cls_name(nandCls));
    }
}


// ---------- 最新版取得 (v1.1.0) ----------
// 公式Lumaは公式配布元(Luma3DS/Luma3DS)から、Luma+は
// d51youkun/LumaPlus から、その場でダウンロードしてスロットへ置く。
// 同梱・再配布はしない。GitHub APIのdigest(SHA256)で検証する。
#define API_PLUS "https://api.github.com/repos/d51youkun/LumaPlus/releases?per_page=100"
#define API_LUMA "https://api.github.com/repos/Luma3DS/Luma3DS/releases/latest"
#define TMP_DL   BASE_DIR "/download-tmp.bin"

typedef struct { char *data; size_t size, cap; } MemBuf;
static size_t mem_write(void *ptr, size_t size, size_t nmemb, void *ud) {
    MemBuf *m = ud; size_t add = size * nmemb;
    if (m->size + add + 1 > m->cap) {
        size_t ncap = (m->size + add + 1) * 2;
        char *nd = realloc(m->data, ncap);
        if (!nd) return 0;
        m->data = nd; m->cap = ncap;
    }
    memcpy(m->data + m->size, ptr, add);
    m->size += add; m->data[m->size] = '\0';
    return add;
}
typedef struct { FILE *out; mbedtls_sha256_context sha; } FileSink;
static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    FileSink *fs = ud; size_t add = size * nmemb;
    if (fwrite(ptr, 1, add, fs->out) != add) return 0;
    mbedtls_sha256_update(&fs->sha, ptr, add);
    return add;
}
static int dl_progress_cb(void *ud, curl_off_t total, curl_off_t now,
                          curl_off_t ut, curl_off_t un) {
    (void)ud; (void)ut; (void)un;
    if (total > 0) {
        dlProgress = (float)now / (float)total;
        snprintf(dlLabel, sizeof(dlLabel), "ダウンロード中… %lld / %lld KB (Bで中断)",
                 (long long)(now / 1024), (long long)(total / 1024));
        draw();
    }
    hidScanInput();
    return (hidKeysHeld() & KEY_B) ? 1 : 0;
}
static CURL *make_curl(const char *url) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LumaSwitcher/" APP_VERSION " (Nintendo 3DS)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    // 3DS標準ではCA検証できないためFBI同様に無効化し、SHA256 digestで検証
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    return curl;
}
static bool http_get_mem(const char *url, MemBuf *m, char *err, size_t errSize) {
    CURL *curl = make_curl(url);
    if (!curl) { snprintf(err, errSize, "通信の初期化に失敗しました"); return false; }
    struct curl_slist *headers =
        curl_slist_append(NULL, "Accept: application/vnd.github+json");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, m);
    CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK) {
        snprintf(err, errSize, "通信エラー: %s (Wi-Fiを確認)", curl_easy_strerror(rc));
        return false;
    }
    if (httpCode != 200 || !m->data) {
        snprintf(err, errSize, "GitHubから取得できませんでした (HTTP %ld)", httpCode);
        return false;
    }
    return true;
}
static bool download_to(const char *url, const char *dst, const char *sha256,
                        char *err, size_t errSize) {
    FILE *out = fopen(dst, "wb");
    if (!out) { snprintf(err, errSize, "SDへ書き込めませんでした"); return false; }
    FileSink sink; sink.out = out;
    mbedtls_sha256_init(&sink.sha);
    mbedtls_sha256_starts(&sink.sha, 0);
    CURL *curl = make_curl(url);
    if (!curl) { fclose(out); mbedtls_sha256_free(&sink.sha);
                 snprintf(err, errSize, "通信の初期化に失敗しました"); return false; }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, dl_progress_cb);
    dlProgress = 0.0f;
    snprintf(dlLabel, sizeof(dlLabel), "ダウンロード中… (Bで中断)");
    draw();
    CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);
    dlProgress = -1.0f;
    bool closeOk = fclose(out) == 0;
    if (rc != CURLE_OK || httpCode != 200 || !closeOk) {
        mbedtls_sha256_free(&sink.sha);
        unlink(dst);
        if (rc == CURLE_ABORTED_BY_CALLBACK)
            snprintf(err, errSize, "ダウンロードを中断しました");
        else if (rc != CURLE_OK)
            snprintf(err, errSize, "ダウンロード失敗: %s", curl_easy_strerror(rc));
        else
            snprintf(err, errSize, "ダウンロード失敗 (HTTP %ld)", httpCode);
        return false;
    }
    if (sha256 && sha256[0]) {
        u8 hash[32]; char hex[65];
        mbedtls_sha256_finish(&sink.sha, hash);
        for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", hash[i]);
        hex[64] = '\0';
        if (strcmp(hex, sha256) != 0) {
            mbedtls_sha256_free(&sink.sha);
            unlink(dst);
            snprintf(err, errSize, "SHA256検証に失敗しました。再試行してください");
            return false;
        }
    }
    mbedtls_sha256_free(&sink.sha);
    sd_commit();
    return true;
}
static int version_cmp3(const char *a, const char *b) {
    int av[3] = {0,0,0}, bv[3] = {0,0,0};
    sscanf(a, "%d.%d.%d", &av[0], &av[1], &av[2]);
    sscanf(b, "%d.%d.%d", &bv[0], &bv[1], &bv[2]);
    for (int i = 0; i < 3; i++)
        if (av[i] != bv[i]) return av[i] < bv[i] ? -1 : 1;
    return 0;
}
// リリースJSONから資産URL/digestを取り出す。wantFirm=trueなら
// boot.firm単体、falseなら.zip資産。tagOutにタグを入れる。
static bool pick_asset(json_t *release, bool wantFirm, char *url, size_t urlSize,
                       char *sha, size_t shaSize) {
    json_t *assets = json_object_get(release, "assets");
    size_t i; json_t *asset;
    json_array_foreach(assets, i, asset) {
        const char *name = json_string_value(json_object_get(asset, "name"));
        const char *u = json_string_value(json_object_get(asset, "browser_download_url"));
        if (!name || !u) continue;
        bool isFirm = strcmp(name, "boot.firm") == 0;
        size_t len = strlen(name);
        bool isZip = len > 4 && strcmp(name + len - 4, ".zip") == 0;
        if (wantFirm ? !isFirm : !isZip) continue;
        const char *digest = json_string_value(json_object_get(asset, "digest"));
        snprintf(url, urlSize, "%s", u);
        sha[0] = '\0';
        if (digest && strncmp(digest, "sha256:", 7) == 0)
            snprintf(sha, shaSize, "%s", digest + 7);
        return true;
    }
    return false;
}
// ZIP内のboot.firmを取り出してメモリへ。失敗時NULL。
static u8 *zip_extract_firm(const char *zipPath, long *sizeOut) {
    unzFile zip = unzOpen(zipPath);
    if (!zip) return NULL;
    u8 *data = NULL;
    int rc = unzGoToFirstFile(zip);
    while (rc == UNZ_OK) {
        char name[512];
        unz_file_info fi;
        if (unzGetCurrentFileInfo(zip, &fi, name, sizeof(name), NULL, 0, NULL, 0) != UNZ_OK)
            break;
        const char *base = strrchr(name, '/');
        base = base ? base + 1 : name;
        if (strcmp(base, "boot.firm") == 0 &&
            fi.uncompressed_size >= FIRM_MIN && fi.uncompressed_size <= FIRM_MAX) {
            if (unzOpenCurrentFile(zip) == UNZ_OK) {
                data = malloc(fi.uncompressed_size);
                if (data) {
                    int n = unzReadCurrentFile(zip, data, fi.uncompressed_size);
                    if (n == (int)fi.uncompressed_size) *sizeOut = n;
                    else { free(data); data = NULL; }
                }
                unzCloseCurrentFile(zip);
            }
            break;
        }
        rc = unzGoToNextFile(zip);
    }
    unzClose(zip);
    return data;
}
static bool fetch_latest(bool plus, char *err, size_t errSize,
                         char *tagOut, size_t tagSize) {
    const char *name = plus ? "Luma+" : "本家Luma";
    set_status("%sの最新版を確認中…", name);
    draw();
    MemBuf m = {0};
    if (!http_get_mem(plus ? API_PLUS : API_LUMA, &m, err, errSize)) {
        free(m.data); return false;
    }
    json_error_t jerr;
    json_t *root = json_loads(m.data, 0, &jerr);
    free(m.data);
    if (!root) { snprintf(err, errSize, "リリース情報の解析に失敗しました"); return false; }
    char url[1024] = "", sha[80] = "", tag[64] = "";
    if (plus) {
        // 本体タグ vX.Y.Z のうち最大版で boot.firm 資産があるもの
        size_t ri; json_t *rel;
        json_array_foreach(root, ri, rel) {
            if (json_is_true(json_object_get(rel, "draft"))) continue;
            if (json_is_true(json_object_get(rel, "prerelease"))) continue;
            const char *t = json_string_value(json_object_get(rel, "tag_name"));
            if (!t || t[0] != 'v') continue;
            int tv[3]; char extra;
            if (sscanf(t + 1, "%d.%d.%d%c", &tv[0], &tv[1], &tv[2], &extra) != 3) continue;
            if (tag[0] && version_cmp3(t + 1, tag + 1) <= 0) continue;
            char u[1024], sh[80];
            if (!pick_asset(rel, true, u, sizeof(u), sh, sizeof(sh))) continue;
            snprintf(tag, sizeof(tag), "%s", t);
            snprintf(url, sizeof(url), "%s", u);
            snprintf(sha, sizeof(sha), "%s", sh);
        }
    } else {
        const char *t = json_string_value(json_object_get(root, "tag_name"));
        if (t) snprintf(tag, sizeof(tag), "%s", t);
        pick_asset(root, false, url, sizeof(url), sha, sizeof(sha));
    }
    json_decref(root);
    if (!url[0]) {
        snprintf(err, errSize, "%sの最新リリースが見つかりませんでした", name);
        return false;
    }
    snprintf(tagOut, tagSize, "%s", tag);
    set_status("%s %s をダウンロード中…", name, tag);
    draw();
    unlink(TMP_DL);
    if (!download_to(url, TMP_DL, sha, err, errSize)) return false;
    long firmSize = 0;
    u8 *firm = NULL;
    if (plus) {
        firm = read_file_mem(TMP_DL, &firmSize);
    } else {
        firm = zip_extract_firm(TMP_DL, &firmSize);
        if (!firm) snprintf(err, errSize, "ZIP内にboot.firmが見つかりませんでした");
    }
    unlink(TMP_DL);
    if (!firm) {
        if (!err[0]) snprintf(err, errSize, "ダウンロードしたファイルを読めませんでした");
        return false;
    }
    if (firmSize < FIRM_MIN || firmSize > FIRM_MAX ||
        memcmp(firm, "FIRM", 4) != 0) {
        free(firm);
        snprintf(err, errSize, "boot.firmの検証(FIRMヘッダ/サイズ)に失敗しました");
        return false;
    }
    const char *slotPath = plus ? SLOT_PLUS : SLOT_LUMA;
    bool ok = write_sd_atomic(slotPath, firm, firmSize, err, errSize);
    free(firm);
    if (!ok) return false;
    // バージョン記録をスロット脇へ
    char verPath[560];
    snprintf(verPath, sizeof(verPath), "%s",
             plus ? BASE_DIR "/luma-plus/バージョン.txt"
                  : BASE_DIR "/luma/バージョン.txt");
    char verBuf[96];
    int vn = snprintf(verBuf, sizeof(verBuf), "%s %s\n", name, tag);
    char verr[128];
    write_sd_atomic(verPath, (const u8 *)verBuf, vn, verr, sizeof(verr));
    return true;
}
static void do_fetch(bool plus) {
    char err[220] = "", tag[64] = "";
    if (fetch_latest(plus, err, sizeof(err), tag, sizeof(tag))) {
        refresh_state();
        set_status("%s %s を取得してスロットへ配置しました。\n%sで切り替えできます",
                   plus ? "Luma+" : "本家Luma", tag,
                   plus ? "Aボタン" : "Yボタン");
    } else {
        refresh_state();
        set_status("%sの取得に失敗しました。\n%s",
                   plus ? "Luma+" : "本家Luma", err);
    }
}

// ---------- 描画 ----------
static void draw_slot_line(float y, const char *label, u32 labelColor,
                           const FirmInfo *slot, const char *place) {
    char line[256];
    draw_text(12, y, 0.52f, labelColor, label);
    if (!slot->exists) {
        draw_text(150, y, 0.52f, COL_RED, "未配置");
        snprintf(line, sizeof(line), "置き場所: %s", place);
        draw_text_fit(28, y + 20, 0.45f, COL_YELLOW, line, 360);
    } else if (!slot->valid) {
        draw_text_fit(150, y, 0.52f, COL_RED, slot->problem, 238);
        snprintf(line, sizeof(line), "置き場所: %s", place);
        draw_text_fit(28, y + 20, 0.45f, COL_GRAY, line, 360);
    } else {
        snprintf(line, sizeof(line), "配置済み %ld KB (%.8s)",
                 slot->size / 1024, slot->sha);
        draw_text_fit(150, y, 0.52f, COL_GREEN, line, 238);
        snprintf(line, sizeof(line), "%s", place);
        draw_text_fit(28, y + 20, 0.45f, COL_GRAY, line, 360);
    }
}

static void draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 6, 0.62f, COL_TEXT, "Luma Switcher");
    char ver[64];
    snprintf(ver, sizeof(ver), "v%s", APP_VERSION);
    draw_text(400 - 12 - text_width(0.45f, ver), 10, 0.45f, COL_GRAY, ver);

    // 現在判定(SD・本体別)
    char line[256];
    Cls sdCls = classify(&curSd);
    Cls nandCls = classify(&curNand);
    draw_text(12, 44, 0.55f, COL_TEXT, "現在:");
    snprintf(line, sizeof(line), "SD    : %s", cls_name(sdCls));
    draw_text_fit(76, 44, 0.55f, cls_color(sdCls), line, 312);
    if (curSd.exists) {
        snprintf(line, sizeof(line), "%ld KB (%.8s)",
                 curSd.size / 1024, curSd.sha);
        draw_text(400 - 12 - text_width(0.42f, line), 48, 0.42f, COL_GRAY, line);
    }
    snprintf(line, sizeof(line), "本体  : %s", cls_name(nandCls));
    draw_text_fit(76, 68, 0.55f, cls_color(nandCls), line, 312);
    if (curNand.exists) {
        snprintf(line, sizeof(line), "%ld KB (%.8s)",
                 curNand.size / 1024, curNand.sha);
        draw_text(400 - 12 - text_width(0.42f, line), 72, 0.42f, COL_GRAY, line);
    }
    if (sdCls == CLS_UNKNOWN || nandCls == CLS_UNKNOWN)
        draw_text(76, 92, 0.45f, COL_YELLOW,
                  "不明 = どちらのスロットとも一致しません");
    if (sdCls != nandCls && sdCls != CLS_NONE && nandCls != CLS_NONE &&
        sdCls != CLS_BOTH && nandCls != CLS_BOTH)
        draw_text(76, 92, 0.45f, COL_YELLOW, "SDと本体で違うboot.firmです");

    // スロット状態
    draw_slot_line(118, "Luma+", COL_PURPLE, &slotPlus,
                   "LumaSwitcher/luma-plus/boot.firm");
    draw_slot_line(162, "本家Luma", COL_ACCENT, &slotLuma,
                   "LumaSwitcher/luma/boot.firm");

    if (dlProgress >= 0.0f) {
        draw_text_fit(12, 206, 0.45f, COL_YELLOW, dlLabel, 376);
        C2D_DrawRectSolid(12, 226, 0.0f, 376, 8, COL_HEAD);
        C2D_DrawRectSolid(12, 226, 0.0f, 376 * dlProgress, 8, COL_ACCENT);
    } else
    draw_text_fit(12, 214, 0.42f, COL_GRAY,
                  "boot.firmファイルを差し替えるだけのツールです(偽装はしません)",
                  376);

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    float y = 10;
    for (int i = 0; i < statusCount; i++) {
        draw_text_fit(10, y, 0.5f, COL_YELLOW, statusLines[i], 300);
        y += 22;
    }
    if (y < 98) y = 98;
    draw_text(10, y, 0.52f, COL_PURPLE, "A: Luma+へ切り替え");
    draw_text(10, y + 26, 0.52f, COL_ACCENT, "Y: 本家Lumaへ切り替え");
    draw_text(10, y + 52, 0.5f, COL_TEXT, "X: 再判定    START: 終了");
    draw_text_fit(10, y + 74, 0.46f, COL_YELLOW,
                  "L: Luma+最新取得  R: 本家最新取得  SELECT: 両方", 300);
    draw_text_fit(10, 218, 0.42f, COL_GRAY,
                  "切り替え前に現在のファイルは backup/ へ保存されます", 300);

    C3D_FrameEnd(0);
}

static void draw_confirm(bool toPlus) {
    const char *targetName = toPlus ? "Luma+" : "本家Luma";
    FirmInfo *slot = toPlus ? &slotPlus : &slotLuma;
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 6, 0.62f, COL_TEXT, "切り替えの確認");

    char line[256];
    snprintf(line, sizeof(line), "%s へ切り替えますか？", targetName);
    draw_text_fit(12, 52, 0.62f, toPlus ? COL_PURPLE : COL_ACCENT, line, 376);
    if (slot->valid) {
        snprintf(line, sizeof(line), "使うファイル: %ld KB (%.8s)",
                 slot->size / 1024, slot->sha);
        draw_text_fit(12, 86, 0.5f, COL_GRAY, line, 376);
    }
    draw_text(12, 118, 0.52f, COL_TEXT, "SDと本体(CTRNAND)の両方の");
    draw_text(12, 142, 0.52f, COL_TEXT, "boot.firmを置き換えます。");
    draw_text(12, 172, 0.52f, COL_TEXT, "現在のファイルは日時付きで");
    draw_text(12, 196, 0.52f, COL_TEXT, "LumaSwitcher/backup/ へ保存します。");

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    draw_text(10, 30, 0.58f, COL_GREEN, "A: 切り替える");
    draw_text(10, 66, 0.58f, COL_RED, "B: やめる");
    draw_text_fit(10, 120, 0.48f, COL_GRAY,
                  "切り替え後は再起動で反映されます", 300);
    draw_text_fit(10, 146, 0.48f, COL_GRAY,
                  "失敗したら元のファイルへ自動で戻します", 300);

    C3D_FrameEnd(0);
}

int main(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(32768);

    u32 *socBuffer = memalign(0x1000, 0x100000);
    bool netOk = socBuffer && R_SUCCEEDED(socInit(socBuffer, 0x100000));
    curl_global_init(CURL_GLOBAL_DEFAULT);

    refresh_state();
    if (!netOk)
        set_status("通信を初期化できませんでした。\n切り替えはそのまま使えます");
    else if (!slotPlus.exists && !slotLuma.exists)
        set_status("スロットが両方とも未配置です。\nSDの LumaSwitcher/ の中に\nboot.firmを置いてください");
    else
        set_status("AでLuma+、Yで本家Lumaへ切り替え");

    int confirm = -1; // -1:通常 1:Luma+確認 0:本家確認
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();

        if (confirm >= 0) {
            if (down & KEY_A) {
                bool toPlus = confirm == 1;
                confirm = -1;
                do_switch(toPlus);
            } else if (down & (KEY_B | KEY_START)) {
                confirm = -1;
                set_status("切り替えをやめました");
            }
            if (confirm >= 0) draw_confirm(confirm == 1);
            else draw();
            continue;
        }

        if (down & KEY_START) break;
        if (rebootReady && (down & KEY_A)) {
            set_status("再起動します…");
            draw();
            sd_commit();
            if (R_SUCCEEDED(nsInit())) {
                NS_RebootSystem();
                nsExit();
            }
            set_status("自動再起動できませんでした。\n電源を切って入れ直してください");
            rebootReady = false;
            draw();
            continue;
        }
        if (down & KEY_A) {
            refresh_state();
            if (!slotPlus.exists)
                set_status("Luma+のboot.firmが未配置です。\nLumaSwitcher/luma-plus/boot.firm\nに置いてください");
            else if (!slotPlus.valid)
                set_status("Luma+スロットのboot.firmが異常です。\n理由: %s", slotPlus.problem);
            else
                confirm = 1;
        }
        if (down & KEY_Y) {
            rebootReady = false;
            refresh_state();
            if (!slotLuma.exists)
                set_status("本家Lumaのboot.firmが未配置です。\nLumaSwitcher/luma/boot.firm\nに置いてください");
            else if (!slotLuma.valid)
                set_status("本家Lumaスロットのboot.firmが異常です。\n理由: %s", slotLuma.problem);
            else
                confirm = 0;
        }
        if (down & KEY_X) {
            rebootReady = false;
            refresh_state();
            set_status("再判定しました");
        }
        if (down & KEY_L) { rebootReady = false; do_fetch(true); }
        if (down & KEY_R) { rebootReady = false; do_fetch(false); }
        if (down & KEY_SELECT) {
            rebootReady = false;
            char err[220] = "", tagP[64] = "", tagL[64] = "";
            bool okP = fetch_latest(true, err, sizeof(err), tagP, sizeof(tagP));
            char errP[220]; snprintf(errP, sizeof(errP), "%s", err);
            err[0] = '\0';
            bool okL = fetch_latest(false, err, sizeof(err), tagL, sizeof(tagL));
            refresh_state();
            if (okP && okL)
                set_status("両方取得しました。\nLuma+ %s / 本家Luma %s", tagP, tagL);
            else if (okP)
                set_status("Luma+ %s は取得済み。\n本家Luma失敗: %s", tagP, err);
            else if (okL)
                set_status("本家Luma %s は取得済み。\nLuma+失敗: %s", tagL, errP);
            else
                set_status("両方失敗しました。\nLuma+: %s\n本家: %s", errP, err);
        }

        if (confirm >= 0) draw_confirm(confirm == 1);
        else draw();
    }

    curl_global_cleanup();
    if (netOk) socExit();
    free(socBuffer);
    C2D_TextBufDelete(textBuf);
    C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
