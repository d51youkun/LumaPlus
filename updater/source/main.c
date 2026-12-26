// Luma+ Updater
// HOMEメニューからLuma+を最新リリースへ更新するアプリ。
// NANDタイトルとしてインストールされる想定(SDが空/交換されても残る)。
//
// 仕組み:
//  1. GitHub APIで最新リリースを確認し、現在のバージョン(SDの
//     Luma+/バージョン.txt、無ければ不明)と比較する。
//  2. 新版があれば配布ZIPをダウンロードし、SHA256(APIのdigest)を検証する。
//  3. 旧boot.firmを Luma+/バックアップ/ へ退避してから、ZIP内の
//     boot.firm・Luma+/配下・gm9/・boot.3dsx・config/・cia/ をSDへ展開する。
//     チート/ とユーザーデータは上書きしない。
//  4. CTRNAND側 /boot.firm (ルート。本家Luma3DS Updater方式) も同様に更新する。
//  rw/luma/ は設定置き場で、boot9strapはそこを読まない。
//  失敗時は旧boot.firmへロールバックする。
//  フォールバック(v1.0.8): Xボタンでboot.firm単体だけをダウンロードし、
//  SDルートの sdmc:/boot.firm を直接置換する(旧ファイルはバックアップ)。
//  本体側へはGodMode9でコピーする手順を画面に案内する。
//
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <jansson.h>
#include <mbedtls/sha256.h>
#include <minizip/unzip.h>

#include <dirent.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define UPDATER_VERSION "1.0.8"

// メインスレッドのスタックを拡大する(libctru既定32KBでは、
// curl/mbedtlsやZIP展開の深い呼び出しで溢れる。v1.0.2実機クラッシュ対策)。
u32 __stacksize__ = 512 * 1024;
// releases/latest は直近の updater-vX.Y.Z を返してしまうため、一覧から
// 本体タグ(vX.Y.Z)だけを選ぶ。
#define API_URL "https://api.github.com/repos/d51youkun/LumaPlus/releases?per_page=30"
#define USER_AGENT "LumaPlus-Updater/" UPDATER_VERSION " (Nintendo 3DS)"

#define SD_ROOT "sdmc:/"
#define VERSION_FILE SD_ROOT "Luma+/バージョン.txt"
#define BACKUP_DIR SD_ROOT "Luma+/バックアップ"
#define TMP_ZIP SD_ROOT "Luma+/バックアップ/update-tmp.zip"
#define TMP_FIRM SD_ROOT "boot.firm.tmp"

// ---------- UI ----------
static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;

static char logLines[16][160];
static int logCount = 0;
static char statusLine[160] = "";
static float progress = -1.0f; // 0..1, -1 = 非表示
static char progressLabel[96] = "";

static void ui_init(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(8192);
}

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.0f, scale, scale, color);
}

static void ui_draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, C2D_Color32(0x14, 0x1B, 0x2E, 0xFF));
    C2D_SceneBegin(top);
    draw_text(16, 12, 0.9f, C2D_Color32(0x7F, 0xC8, 0xFF, 0xFF), "Luma+ Updater");
    draw_text(300, 16, 0.5f, C2D_Color32(0xAA, 0xBB, 0xCC, 0xFF), "v" UPDATER_VERSION);
    float y = 52;
    for (int i = 0; i < logCount; i++) {
        draw_text(16, y, 0.55f, C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF), logLines[i]);
        y += 18;
    }
    if (progress >= 0.0f) {
        draw_text(16, 196, 0.55f, C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF), progressLabel);
        C2D_DrawRectSolid(16, 216, 0.0f, 368, 10, C2D_Color32(0x33, 0x3D, 0x55, 0xFF));
        C2D_DrawRectSolid(16, 216, 0.0f, 368 * progress, 10, C2D_Color32(0x3D, 0xA9, 0xFC, 0xFF));
    }
    C2D_TargetClear(bottom, C2D_Color32(0x0E, 0x13, 0x20, 0xFF));
    C2D_SceneBegin(bottom);
    // 下画面は最大 40文字程度で折り返し表示
    char buf[200];
    strncpy(buf, statusLine, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    float by = 16;
    char *p = buf;
    while (*p) {
        char save = 0;
        if (strlen(p) > 84) { save = p[84]; p[84] = '\0'; }
        draw_text(12, by, 0.55f, C2D_Color32(0xFF, 0xE0, 0x8A, 0xFF), p);
        by += 18;
        if (!save) break;
        p[84] = save;
        p += 84;
    }
    C3D_FrameEnd(0);
}

static void log_msg(const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (logCount >= 8) {
        memmove(logLines, logLines + 1, sizeof(logLines[0]) * 7);
        logCount = 7;
    }
    strncpy(logLines[logCount++], buf, sizeof(logLines[0]) - 1);
    ui_draw();
}

static void set_status(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap);
    va_end(ap);
    ui_draw();
}

static u32 wait_key(void) {
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down) return down;
        ui_draw();
    }
    return 0;
}

// ---------- ファイル補助 ----------
static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static bool ensure_dir(const char *path) {
    // sdmc:/a/b/c 形式の親から順に作る。
    // "sdmc:" のようなルート自体が渡されたら何もしない
    // (以前は文字列終端の先を読んでいた)。
    if (strcmp(path, "sdmc:") == 0 || strcmp(path, SD_ROOT) == 0) return true;
    char buf[512];
    strncpy(buf, path, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    for (char *p = buf + 6; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(buf, 0777);
            *p = '/';
        }
    }
    mkdir(buf, 0777);
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    char dir[512];
    strncpy(dir, dst, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; ensure_dir(dir); }
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return false; }
    // 大きなバッファはスタックに置かない(32KB確保でスタックオーバーフローした)
    u8 *buf = malloc(32768);
    if (!buf) { fclose(in); fclose(out); return false; }
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, 32768, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    }
    if (ferror(in)) ok = false;
    free(buf);
    fclose(in);
    if (fclose(out) != 0) ok = false;
    return ok;
}

static bool write_file_atomic(const char *dst, const void *data, size_t size) {
    char tmp[560];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    char dir[512];
    strncpy(dir, dst, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; ensure_dir(dir); }
    FILE *out = fopen(tmp, "wb");
    if (!out) return false;
    bool ok = fwrite(data, 1, size, out) == size;
    if (fflush(out) != 0) ok = false;
    if (fclose(out) != 0) ok = false;
    if (!ok) { unlink(tmp); return false; }
    unlink(dst);
    if (rename(tmp, dst) != 0) { unlink(tmp); return false; }
    return true;
}

static void read_current_version(char *out, size_t outSize) {
    strncpy(out, "不明", outSize - 1);
    out[outSize - 1] = '\0';
    FILE *f = fopen(VERSION_FILE, "r");
    if (!f) return;
    char buf[64] = "";
    if (fgets(buf, sizeof(buf), f)) {
        buf[strcspn(buf, "\r\n")] = '\0';
        if (buf[0]) strncpy(out, buf, outSize - 1);
    }
    fclose(f);
}

// SDへの書き込みを確定させる。再起動直前に呼ばないと、
// 書き込みがキャッシュに残ったまま旧boot.firmで起動することがある。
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

// ファイルのSHA256(hex)を計算する。失敗時はfalse。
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
// 無ければfalse。診断表示と更新後の読み戻し検証用。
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

// 診断表示: SD/CTRNAND両方のboot.firmとバージョン記録の状態。
// 「更新したのに旧版で起動する」切り分け用。SDと本体でハッシュが
// 違えば、どちらから起動しているかで原因が分かる。
static void log_diagnostics(void) {
    char hex[65];
    long size = 0;
    if (file_sha256_hex(SD_ROOT "boot.firm", hex, &size))
        log_msg("診断 SD boot.firm: %ld KB (%.8s)", size / 1024, hex);
    else
        log_msg("診断 SD boot.firm: ありません");
    if (ctrnand_firm_info(hex, &size))
        log_msg("診断 本体 boot.firm: %ld KB (%.8s)", size / 1024, hex);
    else
        log_msg("診断 本体 boot.firm: ありません");
    char ver[32];
    read_current_version(ver, sizeof(ver));
    log_msg("診断 バージョン記録: %s", ver);
    // GodMode9ペイロードの配置確認(フォールバック手順で使う)
    if (file_exists(SD_ROOT "Luma+/ペイロード/GodMode9.firm"))
        log_msg("診断 GodMode9: Luma+/ペイロード/ にあります");
    else if (file_exists(SD_ROOT "luma/payloads/GodMode9.firm"))
        log_msg("診断 GodMode9: luma/payloads/ にあります");
    else
        log_msg("診断 GodMode9: ペイロードが見つかりません");
}

// 誤配置フォルダ(sdmc:/LumaPlus-X.Y.Z/)を再帰削除する。
// 旧版でトップフォルダを剥がさず展開された残骸の掃除用。
static void remove_tree(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) { unlink(path); return; }
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char child[640];
        snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        struct stat st;
        if (stat(child, &st) == 0 && S_ISDIR(st.st_mode))
            remove_tree(child);
        else
            unlink(child);
    }
    closedir(dir);
    rmdir(path);
}

static void cleanup_misplaced(void) {
    DIR *dir = opendir(SD_ROOT);
    if (!dir) return;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        // LumaPlus-X.Y.Z 形式のフォルダだけを対象にする
        int a, b, c;
        char extra;
        if (sscanf(ent->d_name, "LumaPlus-%d.%d.%d%c", &a, &b, &c, &extra) != 3)
            continue;
        char path[640];
        snprintf(path, sizeof(path), SD_ROOT "%s", ent->d_name);
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            log_msg("誤配置フォルダを削除: %s", ent->d_name);
            remove_tree(path);
        }
    }
    closedir(dir);
}

// "1.2.0" 形式の比較。a<b:-1 a==b:0 a>b:1、不明は -1 扱い
static int version_cmp(const char *a, const char *b) {
    int av[3] = {0, 0, 0}, bv[3] = {0, 0, 0};
    if (sscanf(a, "%d.%d.%d", &av[0], &av[1], &av[2]) < 1) return -1;
    if (sscanf(b, "%d.%d.%d", &bv[0], &bv[1], &bv[2]) < 1) return 1;
    for (int i = 0; i < 3; i++)
        if (av[i] != bv[i]) return av[i] < bv[i] ? -1 : 1;
    return 0;
}

// ---------- ネットワーク ----------
typedef struct {
    char *data;
    size_t size, cap;
} MemBuf;

static size_t mem_write(void *ptr, size_t size, size_t nmemb, void *userdata) {
    MemBuf *m = userdata;
    size_t add = size * nmemb;
    if (m->size + add + 1 > m->cap) {
        size_t ncap = (m->size + add + 1) * 2;
        char *nd = realloc(m->data, ncap);
        if (!nd) return 0;
        m->data = nd;
        m->cap = ncap;
    }
    memcpy(m->data + m->size, ptr, add);
    m->size += add;
    m->data[m->size] = '\0';
    return add;
}

typedef struct {
    FILE *out;
    mbedtls_sha256_context sha;
} FileSink;

static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    FileSink *s = userdata;
    size_t add = size * nmemb;
    if (fwrite(ptr, 1, add, s->out) != add) return 0;
    mbedtls_sha256_update(&s->sha, ptr, add);
    return add;
}

static int progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
                       curl_off_t ultotal, curl_off_t ulnow) {
    (void)clientp; (void)ultotal; (void)ulnow;
    if (dltotal > 0) {
        progress = (float)dlnow / (float)dltotal;
        snprintf(progressLabel, sizeof(progressLabel),
                 "ダウンロード中... %lld / %lld KB",
                 (long long)(dlnow / 1024), (long long)(dltotal / 1024));
        ui_draw();
    }
    hidScanInput();
    return (hidKeysHeld() & KEY_B) ? 1 : 0; // Bで中断
}

static CURL *make_curl(const char *url) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    // 3DSにはGitHubのCAを検証する手段が標準で無いため、FBIと同様に
    // 証明書検証は無効化し、代わりにSHA256ダイジェストで完全性を検証する。
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    return curl;
}

typedef struct {
    char version[32];     // "1.2.0"
    char zipUrl[1024];
    char zipSha256[80];   // hex、無ければ空
    long long zipSize;
    char firmSha256[80];  // boot.firm単体資産のhex、無ければ空
    char firmUrl[1024];   // boot.firm単体資産のURL、無ければ空
    long long firmSize;
} ReleaseInfo;

static bool fetch_latest(ReleaseInfo *info, char *err, size_t errSize) {
    memset(info, 0, sizeof(*info));
    MemBuf m = {0};
    CURL *curl = make_curl(API_URL);
    if (!curl) { snprintf(err, errSize, "通信の初期化に失敗しました"); return false; }
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK) {
        snprintf(err, errSize, "通信エラー: %s (Wi-Fiを確認してください)", curl_easy_strerror(rc));
        free(m.data);
        return false;
    }
    if (httpCode != 200 || !m.data) {
        snprintf(err, errSize, "GitHubから取得できませんでした (HTTP %ld)", httpCode);
        free(m.data);
        return false;
    }
    json_error_t jerr;
    json_t *root = json_loads(m.data, 0, &jerr);
    free(m.data);
    if (!root || !json_is_array(root)) {
        if (root) json_decref(root);
        snprintf(err, errSize, "リリース情報の解析に失敗しました");
        return false;
    }

    // 本体タグ vX.Y.Z (updater- 等を除く) のうち最も新しい版で、
    // 配布ZIP資産を持つリリースを選ぶ。
    size_t ri;
    json_t *release;
    json_array_foreach(root, ri, release) {
        if (json_is_true(json_object_get(release, "draft"))) continue;
        if (json_is_true(json_object_get(release, "prerelease"))) continue;
        const char *tag = json_string_value(json_object_get(release, "tag_name"));
        if (!tag || (tag[0] != 'v' && tag[0] != 'V')) continue;
        int tv[3];
        char extra;
        if (sscanf(tag + 1, "%d.%d.%d%c", &tv[0], &tv[1], &tv[2], &extra) != 3) continue;
        if (info->version[0] && version_cmp(tag + 1, info->version) <= 0) continue;

        char zipUrl[1024] = "";
        char zipSha256[80] = "";
        char firmSha256[80] = "";
        char firmUrl[1024] = "";
        long long firmSize = 0;
        long long zipSize = 0;
        json_t *assets = json_object_get(release, "assets");
        size_t i;
        json_t *asset;
        json_array_foreach(assets, i, asset) {
            const char *name = json_string_value(json_object_get(asset, "name"));
            const char *url = json_string_value(json_object_get(asset, "browser_download_url"));
            if (!name || !url) continue;
            const char *digest = json_string_value(json_object_get(asset, "digest"));
            // boot.firm単体資産のハッシュは、バージョン記録が最新でも
            // 実物のboot.firmが旧版でないかの判定に使う(v1.0.6)。
            if (strcmp(name, "boot.firm") == 0) {
                if (digest && strncmp(digest, "sha256:", 7) == 0)
                    strncpy(firmSha256, digest + 7, sizeof(firmSha256) - 1);
                strncpy(firmUrl, url, sizeof(firmUrl) - 1);
                firmSize = json_integer_value(json_object_get(asset, "size"));
                continue;
            }
            size_t len = strlen(name);
            if (len < 4 || strcmp(name + len - 4, ".zip") != 0) continue;
            if (zipUrl[0]) continue;
            strncpy(zipUrl, url, sizeof(zipUrl) - 1);
            zipSize = json_integer_value(json_object_get(asset, "size"));
            if (digest && strncmp(digest, "sha256:", 7) == 0)
                strncpy(zipSha256, digest + 7, sizeof(zipSha256) - 1);
        }
        if (!zipUrl[0]) continue;
        strncpy(info->version, tag + 1, sizeof(info->version) - 1);
        strncpy(info->zipUrl, zipUrl, sizeof(info->zipUrl) - 1);
        strncpy(info->zipSha256, zipSha256, sizeof(info->zipSha256) - 1);
        strncpy(info->firmSha256, firmSha256, sizeof(info->firmSha256) - 1);
        strncpy(info->firmUrl, firmUrl, sizeof(info->firmUrl) - 1);
        info->firmSize = firmSize;
        info->zipSize = zipSize;
    }
    json_decref(root);
    if (!info->version[0] || !info->zipUrl[0]) {
        snprintf(err, errSize, "最新リリースが見つかりませんでした");
        return false;
    }
    return true;
}

static bool download_to(const char *url, const char *dst, const char *sha256,
                        char *err, size_t errSize) {
    char dir[512];
    strncpy(dir, dst, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; ensure_dir(dir); }
    FILE *out = fopen(dst, "wb");
    if (!out) {
        snprintf(err, errSize, "SDカードに書き込めません (SDが挿さっているか確認)");
        return false;
    }
    FileSink sink;
    sink.out = out;
    mbedtls_sha256_init(&sink.sha);
    mbedtls_sha256_starts(&sink.sha, 0);

    CURL *curl = make_curl(url);
    if (!curl) { fclose(out); snprintf(err, errSize, "通信の初期化に失敗しました"); return false; }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    progress = 0.0f;
    snprintf(progressLabel, sizeof(progressLabel), "ダウンロード中... (Bで中断)");
    ui_draw();
    CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);
    progress = -1.0f;
    bool closeOk = fclose(out) == 0;
    if (rc != CURLE_OK) {
        mbedtls_sha256_free(&sink.sha);
        unlink(dst);
        snprintf(err, errSize, rc == CURLE_ABORTED_BY_CALLBACK
                 ? "ダウンロードを中断しました"
                 : "ダウンロード失敗: %s", curl_easy_strerror(rc));
        return false;
    }
    if (httpCode != 200 || !closeOk) {
        mbedtls_sha256_free(&sink.sha);
        unlink(dst);
        snprintf(err, errSize, "ダウンロード失敗 (HTTP %ld)", httpCode);
        return false;
    }
    if (sha256 && sha256[0]) {
        u8 hash[32];
        mbedtls_sha256_finish(&sink.sha, hash);
        char hex[65];
        for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", hash[i]);
        if (strcmp(hex, sha256) != 0) {
            mbedtls_sha256_free(&sink.sha);
            unlink(dst);
            snprintf(err, errSize, "ファイルの検証(SHA256)に失敗しました。再試行してください");
            return false;
        }
        log_msg("SHA256検証: OK");
    }
    mbedtls_sha256_free(&sink.sha);
    return true;
}

static bool download_zip(const ReleaseInfo *info, char *err, size_t errSize) {
    ensure_dir(BACKUP_DIR);
    return download_to(info->zipUrl, TMP_ZIP, info->zipSha256, err, errSize);
}

// ---------- フォールバック: boot.firmだけSDルートへ ----------
// 最新リリースのboot.firm単体をダウンロードし、SDルートの
// sdmc:/boot.firm を直接置換する(別名保存しない)。旧ファイルは
// Luma+/バックアップ/ へ残す。本体(CTRNAND)へはGodMode9で入れる。
static bool download_firm_to_sd_root(const ReleaseInfo *info, const char *current,
                                     char *err, size_t errSize) {
    if (!info->firmUrl[0]) {
        snprintf(err, errSize, "このリリースにboot.firm単体がありません");
        return false;
    }
    unlink(TMP_FIRM);
    if (!download_to(info->firmUrl, TMP_FIRM, info->firmSha256, err, errSize))
        return false;
    // FIRMマジックとサイズを確認してから置換する
    FILE *f = fopen(TMP_FIRM, "rb");
    char magic[4] = {0};
    long size = 0;
    bool ok = false;
    if (f) {
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        ok = size >= 100 * 1024 && size <= 4 * 1024 * 1024 &&
             fread(magic, 1, 4, f) == 4 && memcmp(magic, "FIRM", 4) == 0;
        fclose(f);
    }
    if (!ok) {
        unlink(TMP_FIRM);
        snprintf(err, errSize, "ダウンロードしたboot.firmが壊れています");
        return false;
    }
    if (info->firmSize > 0 && size != info->firmSize) {
        unlink(TMP_FIRM);
        snprintf(err, errSize, "boot.firmのサイズが一致しません。再試行してください");
        return false;
    }
    // 旧SDルートboot.firmをバックアップ
    ensure_dir(BACKUP_DIR);
    char backupPath[256];
    snprintf(backupPath, sizeof(backupPath), BACKUP_DIR "/boot-%s-backup.firm", current);
    if (file_exists(SD_ROOT "boot.firm")) {
        if (copy_file(SD_ROOT "boot.firm", backupPath))
            log_msg("旧boot.firmをバックアップしました");
        else
            log_msg("警告: バックアップに失敗しました");
    }
    // SDルートのboot.firmを直接置換(.bak退避、失敗時は戻す)
    unlink(SD_ROOT "boot.firm.bak");
    bool hadOld = rename(SD_ROOT "boot.firm", SD_ROOT "boot.firm.bak") == 0;
    if (rename(TMP_FIRM, SD_ROOT "boot.firm") != 0) {
        if (hadOld) rename(SD_ROOT "boot.firm.bak", SD_ROOT "boot.firm");
        unlink(TMP_FIRM);
        snprintf(err, errSize, "SDルートのboot.firm置換に失敗しました");
        return false;
    }
    unlink(SD_ROOT "boot.firm.bak");
    sd_commit();
    // 読み戻して検証
    char hex[65];
    long checkSize = 0;
    if (!file_sha256_hex(SD_ROOT "boot.firm", hex, &checkSize) ||
        checkSize != size ||
        (info->firmSha256[0] && strcmp(hex, info->firmSha256) != 0)) {
        snprintf(err, errSize, "SDルートのboot.firm置換を確認できませんでした");
        return false;
    }
    log_msg("SDルートのboot.firmを置換しました (%ld KB)", checkSize / 1024);
    return true;
}

static void log_godmode9_guide(void) {
    log_msg("本体へはGodMode9で入れてください:");
    log_msg("1. 電源を切り、STARTを押しながら電源ON");
    log_msg("2. GodMode9を選んで起動");
    log_msg("3. [0:] SDCARD の boot.firm でY (コピー)");
    log_msg("4. [1:] SYSNAND CTRNAND のルートでY");
    log_msg("   貼り付け→上書き。ロック解除は画面の指示通り");
    log_msg("5. STARTで再起動し、SELECT起動で表記確認");
}

// ---------- ZIP展開 ----------
// ZIP内は LumaPlus-X.Y.Z/ フォルダ1つ。その中身をSDルートへ展開する。
// ユーザーデータ(チート/)とREADME/licensesは上書きしない。
static bool should_extract(const char *rel) {
    if (strstr(rel, "..")) return false;
    if (strncmp(rel, "チート/", strlen("チート/")) == 0) return false;
    if (strcmp(rel, "README.md") == 0) return false;
    if (strncmp(rel, "licenses/", 9) == 0) return false;
    return true;
}

static bool extract_zip(const char *zipPath, char *err, size_t errSize, bool *firmUpdated,
                        char firmSha256[65], long *firmSize) {
    *firmUpdated = false;
    firmSha256[0] = '\0';
    *firmSize = 0;
    unzFile zip = unzOpen(zipPath);
    if (!zip) { snprintf(err, errSize, "ZIPを開けませんでした"); return false; }
    unz_global_info gi;
    if (unzGetGlobalInfo(zip, &gi) != UNZ_OK) {
        unzClose(zip);
        snprintf(err, errSize, "ZIPが壊れています");
        return false;
    }
    // 大きなバッファはヒープへ(スタックオーバーフロー対策)
    u8 *buf = malloc(32768);
    if (!buf) {
        unzClose(zip);
        snprintf(err, errSize, "メモリが足りません");
        return false;
    }
    bool firmStaged = false; // boot.firmは検証済みtmpへ退避し、最後に置換する
    int done = 0;
    int rc = unzGoToFirstFile(zip);
    while (rc == UNZ_OK) {
        char name[512];
        unz_file_info fi;
        if (unzGetCurrentFileInfo(zip, &fi, name, sizeof(name), NULL, 0, NULL, 0) != UNZ_OK) break;
        done++;
        progress = gi.number_entry ? (float)done / (float)gi.number_entry : -1.0f;
        snprintf(progressLabel, sizeof(progressLabel), "展開中... %d / %lu",
                 done, (unsigned long)gi.number_entry);

        // 先頭フォルダ(LumaPlus-X.Y.Z/)を取り除き、SDルート直下へ展開する。
        // トップフォルダが無いZIPはそのままのパスで展開する。
        const char *rel = name;
        if (strncmp(name, "LumaPlus-", 9) == 0) {
            const char *slash = strchr(name, '/');
            if (slash) rel = slash + 1;
        }
        bool isDir = name[0] && name[strlen(name) - 1] == '/';
        if (rel[0] && !isDir && should_extract(rel)) {
            char dst[640];
            snprintf(dst, sizeof(dst), SD_ROOT "%s", rel);
            // boot.firmは検証してから原子的に置換する
            bool isFirm = strcmp(rel, "boot.firm") == 0;
            char tmpDst[700];
            snprintf(tmpDst, sizeof(tmpDst), "%s.tmp", dst);
            char dir[640];
            strncpy(dir, dst, sizeof(dir) - 1);
            dir[sizeof(dir) - 1] = '\0';
            char *slash = strrchr(dir, '/');
            if (slash) { *slash = '\0'; ensure_dir(dir); }

            if (unzOpenCurrentFile(zip) != UNZ_OK) {
                free(buf);
                if (firmStaged) unlink(TMP_FIRM);
                unzClose(zip);
                progress = -1.0f;
                snprintf(err, errSize, "ZIPの展開に失敗しました (%s)", rel);
                return false;
            }
            FILE *out = fopen(tmpDst, "wb");
            if (!out) {
                unzCloseCurrentFile(zip);
                free(buf);
                if (firmStaged) unlink(TMP_FIRM);
                unzClose(zip);
                progress = -1.0f;
                snprintf(err, errSize, "SDへ書き込めません (%s)", rel);
                return false;
            }
            int n;
            bool ok = true;
            char magic[4] = {0};
            size_t total = 0;
            mbedtls_sha256_context firmSha;
            if (isFirm) {
                mbedtls_sha256_init(&firmSha);
                mbedtls_sha256_starts(&firmSha, 0);
            }
            while ((n = unzReadCurrentFile(zip, buf, 32768)) > 0) {
                if (total < 4) memcpy(magic + total, buf, 4 - total < (size_t)n ? 4 - total : (size_t)n);
                total += n;
                if (isFirm) mbedtls_sha256_update(&firmSha, buf, n);
                if (fwrite(buf, 1, n, out) != (size_t)n) { ok = false; break; }
            }
            if (n < 0) ok = false;
            unzCloseCurrentFile(zip);
            if (fflush(out) != 0) ok = false;
            if (fclose(out) != 0) ok = false;
            if (isFirm) {
                u8 hash[32];
                mbedtls_sha256_finish(&firmSha, hash);
                mbedtls_sha256_free(&firmSha);
                for (int i = 0; i < 32; i++)
                    sprintf(firmSha256 + i * 2, "%02x", hash[i]);
                firmSha256[64] = '\0';
                *firmSize = (long)total;
            }
            if (isFirm && (total < 100 * 1024 || memcmp(magic, "FIRM", 4) != 0)) ok = false;
            if (!ok) {
                unlink(tmpDst);
                free(buf);
                if (firmStaged) unlink(TMP_FIRM);
                unzClose(zip);
                progress = -1.0f;
                snprintf(err, errSize, "展開に失敗しました (%s)", rel);
                return false;
            }
            if (isFirm) {
                // boot.firmはまだ置換しない。全ファイル展開成功後に最後に置換する
                // (途中で失敗/クラッシュしても旧boot.firmが壊れない)。
                firmStaged = true;
            } else {
                unlink(dst);
                if (rename(tmpDst, dst) != 0) {
                    unlink(tmpDst);
                    free(buf);
                    if (firmStaged) unlink(TMP_FIRM);
                    unzClose(zip);
                    progress = -1.0f;
                    snprintf(err, errSize, "ファイルの置換に失敗しました (%s)", rel);
                    return false;
                }
            }
        } else if (rel[0] && isDir) {
            char dst[640];
            snprintf(dst, sizeof(dst), SD_ROOT "%s", rel);
            ensure_dir(dst);
        }
        ui_draw();
        rc = unzGoToNextFile(zip);
    }
    unzClose(zip);
    free(buf);
    progress = -1.0f;
    if (firmStaged) {
        // 旧boot.firmを.bakへ退避してから新boot.firmを置く。
        // 置換に失敗したら.bakから戻す(boot.firm不在のままにしない)。
        unlink(SD_ROOT "boot.firm.bak");
        bool hadOld = rename(SD_ROOT "boot.firm", SD_ROOT "boot.firm.bak") == 0;
        if (rename(TMP_FIRM, SD_ROOT "boot.firm") != 0) {
            if (hadOld) rename(SD_ROOT "boot.firm.bak", SD_ROOT "boot.firm");
            unlink(TMP_FIRM);
            snprintf(err, errSize, "boot.firmの置換に失敗しました");
            return false;
        }
        unlink(SD_ROOT "boot.firm.bak");
        // 置換後にSDルートのboot.firmを読み戻して検証する。
        // ここで一致しなければ「更新できた」とは言わない。
        sd_commit();
        char checkSha[65];
        long checkSize = 0;
        if (!file_sha256_hex(SD_ROOT "boot.firm", checkSha, &checkSize) ||
            checkSize != *firmSize || strcmp(checkSha, firmSha256) != 0) {
            snprintf(err, errSize, "boot.firmの置換を確認できませんでした。再試行してください");
            return false;
        }
        log_msg("boot.firm置換を確認しました (%ld KB)", checkSize / 1024);
        *firmUpdated = true;
    }
    return true;
}

// ---------- CTRNAND更新 ----------
static bool update_ctrnand(char *err, size_t errSize) {
    // SDの新しいboot.firmをメモリへ
    FILE *f = fopen(SD_ROOT "boot.firm", "rb");
    if (!f) { snprintf(err, errSize, "SDのboot.firmが読めません"); return false; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 100 * 1024 || size > 4 * 1024 * 1024) {
        fclose(f);
        snprintf(err, errSize, "boot.firmのサイズが異常です");
        return false;
    }
    u8 *data = malloc(size);
    if (!data || fread(data, 1, size, f) != (size_t)size) {
        free(data);
        fclose(f);
        snprintf(err, errSize, "boot.firmの読み込みに失敗しました");
        return false;
    }
    fclose(f);
    if (memcmp(data, "FIRM", 4) != 0) {
        free(data);
        snprintf(err, errSize, "boot.firmが壊れています");
        return false;
    }

    FS_Archive archive;
    Result res = FSUSER_OpenArchive(&archive, ARCHIVE_NAND_CTR_FS, fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(res)) {
        free(data);
        snprintf(err, errSize, "CTRNANDを開けませんでした (0x%08lX)", res);
        return false;
    }
    // 旧CTRNAND boot.firmをSDへバックアップ
    Handle oldHandle;
    res = FSUSER_OpenFile(&oldHandle, archive,
                          fsMakePath(PATH_ASCII, "/boot.firm"),
                          FS_OPEN_READ, 0);
    if (R_SUCCEEDED(res)) {
        u64 oldSize = 0;
        FSFILE_GetSize(oldHandle, &oldSize);
        if (oldSize > 0 && oldSize <= 4 * 1024 * 1024) {
            u8 *old = malloc(oldSize);
            u32 read = 0;
            if (old && R_SUCCEEDED(FSFILE_Read(oldHandle, &read, 0, old, oldSize)) && read == oldSize) {
                ensure_dir(BACKUP_DIR);
                write_file_atomic(BACKUP_DIR "/boot-ctrnand-backup.firm", old, oldSize);
            }
            free(old);
        }
        FSFILE_Close(oldHandle);
    }
    // 本家Luma3DS Updater (KunoichiZ/lumaupdate) と同じく、
    // CTRNANDルートの /boot.firm を直接置換する。
    // 一時ファイルへ書いてから置換
    FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/boot.firm.tmp"));
    Handle handle;
    res = FSUSER_OpenFile(&handle, archive,
                          fsMakePath(PATH_ASCII, "/boot.firm.tmp"),
                          FS_OPEN_CREATE | FS_OPEN_WRITE, 0);
    if (R_FAILED(res)) {
        FSUSER_CloseArchive(archive);
        free(data);
        snprintf(err, errSize, "CTRNANDへ書き込めませんでした (0x%08lX)", res);
        return false;
    }
    u32 written = 0;
    res = FSFILE_Write(handle, &written, 0, data, size, FS_WRITE_FLUSH);
    FSFILE_Close(handle);
    free(data);
    if (R_FAILED(res) || written != (u32)size) {
        FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/boot.firm.tmp"));
        FSUSER_CloseArchive(archive);
        snprintf(err, errSize, "CTRNANDへの書き込みに失敗しました (0x%08lX)", res);
        return false;
    }
    // 旧boot.firmを.bakへ退避してから置換し、失敗したら戻す
    FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/boot.firm.bak"));
    Result bakRes = FSUSER_RenameFile(archive,
                                      fsMakePath(PATH_ASCII, "/boot.firm"),
                                      archive,
                                      fsMakePath(PATH_ASCII, "/boot.firm.bak"));
    res = FSUSER_RenameFile(archive,
                            fsMakePath(PATH_ASCII, "/boot.firm.tmp"),
                            archive,
                            fsMakePath(PATH_ASCII, "/boot.firm"));
    if (R_FAILED(res) && R_SUCCEEDED(bakRes)) {
        FSUSER_RenameFile(archive,
                          fsMakePath(PATH_ASCII, "/boot.firm.bak"),
                          archive,
                          fsMakePath(PATH_ASCII, "/boot.firm"));
    }
    if (R_SUCCEEDED(res)) {
        FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/boot.firm.bak"));
        // v1.0.6まで誤って書いていた rw/luma/boot.firm を掃除する
        FSUSER_DeleteFile(archive, fsMakePath(PATH_ASCII, "/rw/luma/boot.firm"));
    }
    // 書き込みを確定させてから閉じる(確定しないと旧版で起動し得る)
    FSUSER_ControlArchive(archive, ARCHIVE_ACTION_COMMIT_SAVE_DATA,
                          NULL, 0, NULL, 0);
    FSUSER_CloseArchive(archive);
    if (R_FAILED(res)) {
        snprintf(err, errSize, "CTRNANDのboot.firm置換に失敗しました (0x%08lX)。SD側は更新済みです", res);
        return false;
    }
    // 読み戻してSD側boot.firmとサイズ+SHA256が一致するか検証する
    char sdHex[65], nandHex[65];
    long sdSize = 0, nandSize = 0;
    if (!file_sha256_hex(SD_ROOT "boot.firm", sdHex, &sdSize) ||
        !ctrnand_firm_info(nandHex, &nandSize) ||
        sdSize != nandSize || strcmp(sdHex, nandHex) != 0) {
        snprintf(err, errSize, "CTRNANDのboot.firm置換を確認できませんでした。再試行してください");
        return false;
    }
    log_msg("本体boot.firm置換を確認しました (%ld KB)", nandSize / 1024);
    return true;
}

// ---------- メイン ----------
static u32 *socBuffer = NULL;

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    ui_init();
    log_msg("Luma+ Updater v%s", UPDATER_VERSION);

    char current[32];
    read_current_version(current, sizeof(current));
    log_msg("現在のLuma+: %s", current);
    log_diagnostics();

    socBuffer = memalign(0x1000, 0x100000);
    bool netOk = socBuffer && R_SUCCEEDED(socInit(socBuffer, 0x100000));
    if (!netOk) {
        set_status("ネットワーク初期化に失敗しました。Bボタンで終了");
        while (aptMainLoop() && !(wait_key() & KEY_B)) {}
        goto exit;
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);

    while (aptMainLoop()) {
        set_status("A: 自動更新  X: boot.firmだけSDルートへ  B: 終了");
        u32 key = wait_key();
        if (key & KEY_B) break;
        bool firmOnly = (key & KEY_X) != 0;
        if (!firmOnly && !(key & KEY_A)) continue;

        log_msg("最新リリースを確認中...");
        ReleaseInfo info;
        char err[256] = "";
        if (!fetch_latest(&info, err, sizeof(err))) {
            log_msg("エラー: %s", err);
            continue;
        }
        log_msg("最新版: Luma+ %s (%lld KB)", info.version, info.zipSize / 1024);
        if (firmOnly) {
            // フォールバック: boot.firmだけ落としてSDルートを置換し、
            // 本体へはGodMode9で入れる手順を案内する(v1.0.8)。
            set_status("boot.firmだけSDルートへ置換しますか?  A: する  B: やめる");
            key = wait_key();
            if (!(key & KEY_A)) continue;
            if (!download_firm_to_sd_root(&info, current, err, sizeof(err))) {
                log_msg("エラー: %s", err);
                continue;
            }
            char verBuf[64];
            snprintf(verBuf, sizeof(verBuf), "%s\n", info.version);
            write_file_atomic(VERSION_FILE, verBuf, strlen(verBuf));
            sd_commit();
            strncpy(current, info.version, sizeof(current) - 1);
            log_diagnostics();
            log_godmode9_guide();
            set_status("A: メニューへ戻る  B: 終了");
            key = wait_key();
            if (key & KEY_B) break;
            continue;
        }
        // バージョン記録だけでなく実物のboot.firm(SD/本体)も
        // リリース資産のハッシュと比較する。記録が最新でも実物が
        // 旧版なら「最新」とは判定しない(v1.0.6、洋平実機報告)。
        bool firmMismatch = false;
        if (info.firmSha256[0]) {
            char hex[65];
            long size = 0;
            if (!file_sha256_hex(SD_ROOT "boot.firm", hex, &size) ||
                strcmp(hex, info.firmSha256) != 0)
                firmMismatch = true;
            if (!ctrnand_firm_info(hex, &size) ||
                strcmp(hex, info.firmSha256) != 0)
                firmMismatch = true;
        }
        int cmp = version_cmp(current, info.version);
        if (cmp >= 0 && firmMismatch) {
            log_msg("バージョン記録は最新ですが、boot.firmが最新版と一致しません");
            log_msg("最新ではありません。再インストールできます");
        } else if (cmp >= 0) {
            // 最新でも常時、強制再インストールできる(v1.0.6)。
            log_msg("すでに最新です (Luma+ %s)", current);
            set_status("すでに最新です。A: 強制再インストール  B: 終了");
            key = wait_key();
            if (!(key & KEY_A)) continue;
            log_msg("強制再インストールします");
        }
        set_status("Luma+ %s へ更新しますか?  A: 更新する  B: やめる", info.version);
        key = wait_key();
        if (!(key & KEY_A)) continue;

        // 旧boot.firmバックアップ
        ensure_dir(BACKUP_DIR);
        char backupPath[256];
        snprintf(backupPath, sizeof(backupPath), BACKUP_DIR "/boot-%s-backup.firm", current);
        bool haveBackup = false;
        if (file_exists(SD_ROOT "boot.firm")) {
            haveBackup = copy_file(SD_ROOT "boot.firm", backupPath);
            log_msg(haveBackup ? "旧boot.firmをバックアップしました"
                               : "警告: バックアップに失敗しました");
        }

        if (!download_zip(&info, err, sizeof(err))) {
            log_msg("エラー: %s", err);
            continue;
        }
        log_msg("ダウンロード完了。展開しています...");
        cleanup_misplaced();
        bool firmUpdated = false;
        char firmSha256[65];
        long firmSize = 0;
        if (!extract_zip(TMP_ZIP, err, sizeof(err), &firmUpdated,
                         firmSha256, &firmSize)) {
            log_msg("エラー: %s", err);
            if (haveBackup && firmUpdated) {
                if (copy_file(backupPath, SD_ROOT "boot.firm"))
                    log_msg("旧boot.firmへ戻しました");
            }
            unlink(TMP_ZIP);
            continue;
        }
        unlink(TMP_ZIP);
        if (!firmUpdated) {
            log_msg("エラー: ZIP内にboot.firmがありませんでした");
            continue;
        }
        log_msg("SD側の更新が完了しました");

        // バージョン記録(書いた後に読み戻して確認する)
        char verBuf[64];
        snprintf(verBuf, sizeof(verBuf), "%s\n", info.version);
        if (!write_file_atomic(VERSION_FILE, verBuf, strlen(verBuf)))
            log_msg("警告: バージョン記録に失敗しました");
        sd_commit();
        char verifyVer[32];
        read_current_version(verifyVer, sizeof(verifyVer));
        if (strcmp(verifyVer, info.version) != 0)
            log_msg("警告: バージョン記録を確認できません (%s)", verifyVer);
        else
            log_msg("バージョン記録を確認しました: %s", verifyVer);
        strncpy(current, info.version, sizeof(current) - 1);
        cleanup_misplaced();

        // SDと本体(CTRNAND)の両方を必ず更新する。片方だけだと、
        // もう片方から起動したときに旧版のままになる(v1.0.4実機報告)。
        log_msg("本体側(CTRNAND)も更新します...");
        if (update_ctrnand(err, sizeof(err)))
            log_msg("CTRNANDの更新が完了しました");
        else
            log_msg("エラー: %s", err);
        sd_commit();
        log_diagnostics();
        log_msg("更新完了: Luma+ %s", info.version);
        log_msg("再起動してください");
        set_status("再起動すると新しいLuma+ %s になります。A: 再起動  B: 終了",
                   info.version);
        key = wait_key();
        if (key & KEY_A) {
            sd_commit();
            APT_HardwareResetAsync();
            svcSleepThread(1000 * 1000 * 1000LL);
        }
        break;
    }

    curl_global_cleanup();
    socExit();
exit:
    free(socBuffer);
    C2D_TextBufDelete(textBuf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
