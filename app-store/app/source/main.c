// アプリストア (AppStore) for Luma+
// 洋平の自作アプリを3DSだけで探して、ダウンロード→インストールまで完結させる。
// ソース: https://app-store.by-youhei.workers.dev/index.json
// 主導線: 選ぶ → Aでダウンロード → そのままインストール(AM経由) → HOMEに出る
// 補助: Yで cia/ フォルダへ保存のみ。Xでアンインストール。
//
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <jansson.h>
#include <mbedtls/sha256.h>

#include <ctype.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define APP_VERSION "1.0.0"
#define OWN_TITLE_ID 0x000400000F804000ULL
#define BASE_URL "https://app-store.by-youhei.workers.dev/"
#define INDEX_URL BASE_URL "index.json"
#define USER_AGENT "AppStore/" APP_VERSION " (Nintendo 3DS; Luma+)"

#define CIA_DIR "sdmc:/cia"
#define MAX_INDEX_BYTES (8 * 1024 * 1024)
#define MAX_FILE_BYTES (512LL * 1024 * 1024)
#define LIST_VISIBLE 5

typedef struct {
    char id[128];
    char name[256];
    char description[1024];
    char version[64];
    char updated[64];
    char url[1024];
    char file[256];
    char sha256[80];
    char title_id[17];
    char kind[16];       // "cia" / "zip"
    long long size;
    int cia_version;     // TMDバージョン数値(不明なら-1)
    bool fromIndex;
    // 導入状態(AM実測)
    bool installed;
    int installed_version; // -1=不明/未導入
    FS_MediaType installed_media;
} App;

static App *apps = NULL;
static int appCount = 0, appCap = 0;
static int *filtered = NULL;
static int filteredCount = 0;

static char searchQuery[128] = "";
static char statusLine[320] = "";
static int sel = 0;
static int scroll = 0;
static bool inDetail = false;
static int detailScroll = 0;
static int detailTotalLines = 0;
static char detailLines[48][320];
static int detailLineCount = 0;

static float progress = -1.0f;
static char progressLabel[128] = "";
static char modalText[640] = "";
static bool modalActive = false;
static bool netOk = false;
static bool amOk = false;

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
#define COL_ORANGE C2D_Color32(0xFF, 0xB0, 0x6A, 0xFF)
#define COL_RED    C2D_Color32(0xFF, 0x8A, 0x8A, 0xFF)

static void ui_init(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(32768);
    hidSetRepeatParameters(20, 4);
}

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.0f, scale, scale, color);
}

static float text_width_n(const char *str, size_t len, float scale) {
    char buf[1280];
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, str, len);
    buf[len] = '\0';
    if (!buf[0]) return 0.0f;
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, buf);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&text, scale, scale, &w, &h);
    return w;
}

static int utf8_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

// maxWidthに収まるよう末尾を「…」で省略してdstへ
static void fit_text(char *dst, size_t dstSize, const char *src, float maxWidth, float scale) {
    size_t len = strlen(src);
    if (text_width_n(src, len, scale) <= maxWidth) {
        strncpy(dst, src, dstSize - 1);
        dst[dstSize - 1] = '\0';
        return;
    }
    float ellW = text_width_n("…", 3, scale);
    size_t lo = 0, hi = len; // lo: 収まる最大バイト数
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        // UTF-8境界へ寄せる
        while (mid > 0 && mid < len && (src[mid] & 0xC0) == 0x80) mid--;
        if (mid == lo) break;
        if (text_width_n(src, mid, scale) + ellW <= maxWidth) lo = mid;
        else hi = mid - 1;
    }
    if (lo + 4 > dstSize) lo = dstSize > 4 ? dstSize - 4 : 0;
    memcpy(dst, src, lo);
    memcpy(dst + lo, "…", 3);
    dst[lo + 3] = '\0';
}

// srcをmaxWidthで折り返し、lines[][]へ入れる。戻り値=行数
static int wrap_text(const char *src, float maxWidth, float scale,
                     char lines[][320], int maxLines) {
    int count = 0;
    const char *p = src;
    while (*p && count < maxLines) {
        // 明示改行まで
        const char *nl = strchr(p, '\n');
        size_t segLen = nl ? (size_t)(nl - p) : strlen(p);
        if (segLen == 0) {
            lines[count][0] = '\0';
            count++;
            p = nl + 1;
            continue;
        }
        if (text_width_n(p, segLen, scale) <= maxWidth) {
            size_t n = segLen < 319 ? segLen : 319;
            memcpy(lines[count], p, n);
            lines[count][n] = '\0';
            count++;
            p += segLen + (nl ? 1 : 0);
            continue;
        }
        // 収まる最大プレフィックスを二分探索
        size_t lo = 0, hi = segLen;
        while (lo < hi) {
            size_t mid = (lo + hi + 1) / 2;
            while (mid > 0 && mid < segLen && (p[mid] & 0xC0) == 0x80) mid--;
            if (mid == lo) break;
            if (text_width_n(p, mid, scale) <= maxWidth) lo = mid;
            else hi = mid - 1;
        }
        if (lo == 0) lo = utf8_len((unsigned char)*p); // 1文字は必ず進める
        // 空白で折れるならそこで折る(行の半分以上進んでいる場合のみ)
        size_t cut = lo;
        for (size_t i = lo; i > lo / 2 && i > 0; i--) {
            if (p[i - 1] == ' ') { cut = i - 1; break; }
        }
        size_t n = cut < 319 ? cut : 319;
        memcpy(lines[count], p, n);
        lines[count][n] = '\0';
        count++;
        p += cut;
        while (*p == ' ') p++;
    }
    return count;
}

static void set_status(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap);
    va_end(ap);
}


// ---------- 前方宣言 ----------
static void ui_draw(void);
static bool valid_title_id(const char *s);
static bool contains_ci(const char *hay, const char *needle);
static bool has_update(const App *a);

static const App *selected_app(void) {
    if (filteredCount == 0 || sel < 0 || sel >= filteredCount) return NULL;
    return &apps[filtered[sel]];
}

static bool is_zip(const App *a) { return strcmp(a->kind, "zip") == 0; }

static bool has_update(const App *a) {
    if (!a->installed || is_zip(a)) return false;
    if (a->cia_version >= 0 && a->installed_version >= 0)
        return a->installed_version < a->cia_version;
    return false;
}

static void format_size(char *dst, size_t dstSize, long long size) {
    if (size <= 0) snprintf(dst, dstSize, "-");
    else if (size < 1024) snprintf(dst, dstSize, "%lld B", size);
    else if (size < 1024 * 1024) snprintf(dst, dstSize, "%.1f KB", size / 1024.0);
    else snprintf(dst, dstSize, "%.2f MB", size / 1048576.0);
}

static void draw_bottom_controls(void) {
    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    if (inDetail) {
        const App *a = selected_app();
        if (a && is_zip(a))
            draw_text(12, 10, 0.55f, COL_ACCENT, "A: ダウンロードして保存");
        else
            draw_text(12, 10, 0.55f, COL_ACCENT, "A: ダウンロードしてインストール");
        draw_text(12, 32, 0.55f, COL_TEXT, "Y: ciaフォルダへ保存のみ");
        draw_text(12, 54, 0.55f, COL_TEXT, "X: アンインストール  B: 一覧へ戻る");
        draw_text(12, 76, 0.55f, COL_GRAY, "十字キー上下: 説明  START: 終了");
    } else {
        draw_text(12, 10, 0.55f, COL_ACCENT, "十字キー: 選択    A: 詳細");
        draw_text(12, 32, 0.55f, COL_TEXT, "X: 検索    Y: 更新チェック(再取得)");
        draw_text(12, 54, 0.55f, COL_TEXT, "左右: ページ送り  SELECT: 検索解除");
        draw_text(12, 76, 0.55f, COL_GRAY, "START: 終了");
    }
    if (statusLine[0]) {
        static char lines[4][320];
        int n = wrap_text(statusLine, 296, 0.55f, lines, 4);
        float y = 112;
        for (int i = 0; i < n && y < 226; i++) {
            draw_text(12, y, 0.55f, COL_YELLOW, lines[i]);
            y += 19;
        }
    }
    if (progress >= 0.0f) {
        char fit[320];
        fit_text(fit, sizeof(fit), progressLabel, 296, 0.5f);
        draw_text(12, 196, 0.5f, COL_TEXT, fit);
        C2D_DrawRectSolid(12, 216, 0.0f, 296, 10, C2D_Color32(0x33, 0x3D, 0x55, 0xFF));
        float p = progress > 1.0f ? 1.0f : progress;
        C2D_DrawRectSolid(12, 216, 0.0f, 296 * p, 10, C2D_Color32(0x3D, 0xA9, 0xFC, 0xFF));
    }
}

static void draw_list(void) {
    C2D_DrawRectSolid(0, 0, 0.0f, 400, 38, COL_HEAD);
    draw_text(14, 7, 0.85f, COL_ACCENT, "アプリストア");
    char buf[256], fit[320];
    snprintf(buf, sizeof(buf), "v%s", APP_VERSION);
    draw_text(356, 12, 0.5f, COL_GRAY, buf);

    int upd = 0, ins = 0;
    for (int i = 0; i < appCount; i++) {
        if (has_update(&apps[i])) upd++;
        if (apps[i].installed) ins++;
    }
    if (searchQuery[0])
        snprintf(buf, sizeof(buf), "検索: 「%s」  %d件", searchQuery, filteredCount);
    else
        snprintf(buf, sizeof(buf), "全%d件  導入済み%d件  更新あり%d件",
                 appCount, ins, upd);
    fit_text(fit, sizeof(fit), buf, 372, 0.5f);
    draw_text(14, 42, 0.5f, COL_GRAY, fit);

    if (filteredCount == 0) {
        draw_text(14, 84, 0.6f, COL_TEXT,
                  appCount == 0 ? "アプリ一覧を取得できていません。"
                                : "条件に合うアプリがありません。");
        draw_text(14, 110, 0.55f, COL_GRAY,
                  appCount == 0 ? "Wi-Fiを確認して Y で再取得してください。"
                                : "SELECT で検索を解除できます。");
        return;
    }
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + LIST_VISIBLE) scroll = sel - LIST_VISIBLE + 1;
    float y = 64;
    for (int i = scroll; i < filteredCount && i < scroll + LIST_VISIBLE; i++) {
        const App *a = &apps[filtered[i]];
        bool selected = (i == sel);
        if (selected) {
            C2D_DrawRectSolid(6, y - 2, 0.0f, 388, 34, COL_SEL);
            C2D_DrawRectSolid(6, y - 2, 0.0f, 4, 34, COL_ACCENT);
        }
        const char *mark;
        u32 markCol;
        if (is_zip(a)) { mark = "[パック]"; markCol = COL_GRAY; }
        else if (!a->installed) { mark = "[未導入]"; markCol = COL_GRAY; }
        else if (has_update(a)) { mark = "[更新あり]"; markCol = COL_ORANGE; }
        else { mark = "[導入済]"; markCol = COL_GREEN; }
        draw_text(14, y, 0.55f, markCol, mark);
        fit_text(fit, sizeof(fit), a->name, 372 - 78, 0.55f);
        draw_text(92, y, 0.55f, COL_TEXT, fit);
        char date[16] = "", sz[32];
        strncpy(date, a->updated, 10);
        format_size(sz, sizeof(sz), a->size);
        snprintf(buf, sizeof(buf), "v%s  %s  %s",
                 a->version[0] ? a->version : "?", date, sz);
        fit_text(fit, sizeof(fit), buf, 372, 0.45f);
        draw_text(14, y + 17, 0.45f, COL_GRAY, fit);
        y += 35;
    }
    if (filteredCount > LIST_VISIBLE) {
        float trackH = 35.0f * LIST_VISIBLE;
        float thumbH = trackH * LIST_VISIBLE / filteredCount;
        float thumbY = 62 + (trackH - thumbH) * scroll / (filteredCount - LIST_VISIBLE);
        C2D_DrawRectSolid(394, 62, 0.0f, 3, trackH, C2D_Color32(0x33, 0x3D, 0x55, 0xFF));
        C2D_DrawRectSolid(394, thumbY, 0.0f, 3, thumbH, COL_ACCENT);
    }
}

static void draw_detail(void) {
    const App *a = selected_app();
    C2D_DrawRectSolid(0, 0, 0.0f, 400, 38, COL_HEAD);
    char buf[512], fit[320];
    fit_text(fit, sizeof(fit), a ? a->name : "", 372, 0.8f);
    draw_text(14, 7, 0.8f, COL_ACCENT, fit);
    if (!a) return;

    char date[16] = "", sz[32];
    strncpy(date, a->updated, 10);
    format_size(sz, sizeof(sz), a->size);
    snprintf(buf, sizeof(buf), "バージョン v%s   更新日 %s   サイズ %s",
             a->version[0] ? a->version : "?", date[0] ? date : "-", sz);
    fit_text(fit, sizeof(fit), buf, 372, 0.5f);
    draw_text(14, 44, 0.5f, COL_GRAY, fit);
    if (a->title_id[0]) {
        snprintf(buf, sizeof(buf), "タイトルID: %s", a->title_id);
        draw_text(14, 62, 0.5f, COL_GRAY, buf);
    }
    if (is_zip(a))
        draw_text(14, 84, 0.55f, COL_GRAY,
                  "パック(ZIP)です。保存のみで、展開はSD側で行います");
    else if (a->installed && has_update(a))
        draw_text(14, 84, 0.55f, COL_ORANGE, "導入済み → 新しいバージョンがあります");
    else if (a->installed)
        draw_text(14, 84, 0.55f, COL_GREEN, "導入済み (最新)");
    else
        draw_text(14, 84, 0.55f, COL_GRAY, "未導入");

    float y = 112;
    int shown = 0;
    for (int i = detailScroll; i < detailLineCount && shown < 4; i++, shown++) {
        draw_text(14, y, 0.55f, COL_TEXT, detailLines[i]);
        y += 19;
    }
    if (detailLineCount > 4) {
        snprintf(buf, sizeof(buf), "説明 %d/%d行 (上下でスクロール)",
                 detailScroll + 1, detailLineCount);
        draw_text(14, 192, 0.45f, COL_GRAY, buf);
    }
    snprintf(buf, sizeof(buf), "保存先: %s/%s", CIA_DIR, a->file);
    fit_text(fit, sizeof(fit), buf, 372, 0.45f);
    draw_text(14, 222, 0.45f, COL_GRAY, fit);
}

static void ui_draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    if (inDetail) draw_detail();
    else draw_list();
    if (modalActive) {
        C2D_DrawRectSolid(30, 40, 0.0f, 340, 160, C2D_Color32(0x10, 0x16, 0x26, 0xF2));
        C2D_DrawRectSolid(30, 40, 0.0f, 340, 3, COL_ACCENT);
        static char lines[8][320];
        int n = wrap_text(modalText, 312, 0.55f, lines, 6);
        float y = 54;
        for (int i = 0; i < n; i++) {
            draw_text(44, y, 0.55f, COL_TEXT, lines[i]);
            y += 19;
        }
        draw_text(44, 168, 0.6f, COL_YELLOW, "A: はい    B: やめる");
    }
    draw_bottom_controls();
    C3D_FrameEnd(0);
}

// ---------- JSON補助 ----------
static void json_get_str(json_t *obj, const char *key, char *dst, size_t dstSize) {
    dst[0] = '\0';
    json_t *v = json_object_get(obj, key);
    if (json_is_string(v)) {
        strncpy(dst, json_string_value(v), dstSize - 1);
    } else if (json_is_integer(v)) {
        snprintf(dst, dstSize, "%lld", (long long)json_integer_value(v));
    } else if (json_is_real(v)) {
        snprintf(dst, dstSize, "%g", json_real_value(v));
    }
    dst[dstSize - 1] = '\0';
}

static long long json_get_ll(json_t *obj, const char *key) {
    json_t *v = json_object_get(obj, key);
    if (json_is_integer(v)) return json_integer_value(v);
    if (json_is_string(v)) return atoll(json_string_value(v));
    return 0;
}

// ---------- 導入状態(AM実測) ----------
static u64 parse_title_id(const char *s) {
    if (!valid_title_id(s)) return 0;
    return strtoull(s, NULL, 16);
}

static void refresh_installed_one(App *a) {
    a->installed = false;
    a->installed_version = -1;
    a->installed_media = MEDIATYPE_SD;
    u64 tid = parse_title_id(a->title_id);
    if (!tid || !amOk || is_zip(a)) return;
    const FS_MediaType medias[2] = {MEDIATYPE_SD, MEDIATYPE_NAND};
    for (int i = 0; i < 2; i++) {
        AM_TitleInfo info;
        memset(&info, 0, sizeof(info));
        if (R_SUCCEEDED(AM_GetTitleInfo(medias[i], 1, &tid, &info)) &&
            info.titleID == tid) {
            a->installed = true;
            a->installed_version = info.version;
            a->installed_media = medias[i];
            return;
        }
    }
}

static void refresh_installed_all(void) {
    for (int i = 0; i < appCount; i++) refresh_installed_one(&apps[i]);
}

// ---------- 絞り込み ----------
static void apply_filter(const char *keepId) {
    free(filtered);
    filtered = malloc(sizeof(int) * (appCount > 0 ? appCount : 1));
    filteredCount = 0;
    for (int i = 0; i < appCount; i++) {
        App *a = &apps[i];
        if (contains_ci(a->name, searchQuery) ||
            contains_ci(a->description, searchQuery) ||
            contains_ci(a->title_id, searchQuery))
            filtered[filteredCount++] = i;
    }
    sel = 0;
    scroll = 0;
    if (keepId && keepId[0]) {
        for (int i = 0; i < filteredCount; i++)
            if (strcmp(apps[filtered[i]].id, keepId) == 0) { sel = i; break; }
    }
    if (sel >= filteredCount) sel = filteredCount > 0 ? filteredCount - 1 : 0;
}

static bool confirm_dialog(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(modalText, sizeof(modalText), fmt, ap);
    va_end(ap);
    modalActive = true;
    bool result = false;
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_A) { result = true; break; }
        if (down & (KEY_B | KEY_START)) { result = false; break; }
        ui_draw();
    }
    modalActive = false;
    ui_draw();
    return result;
}

// ---------- ファイル補助 ----------
static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static bool ensure_dir(const char *path) {
    char buf[700];
    strncpy(buf, path, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    for (char *p = buf + 6; *p; p++) { // "sdmc:/" の後ろから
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

static bool ensure_parent_dir(const char *path) {
    char dir[700];
    strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char *slash = strrchr(dir, '/');
    if (!slash) return true;
    *slash = '\0';
    return ensure_dir(dir);
}

static bool copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    ensure_parent_dir(dst);
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return false; }
    u8 buf[32768];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    }
    if (ferror(in)) ok = false;
    fclose(in);
    if (fclose(out) != 0) ok = false;
    return ok;
}

static bool write_file_atomic(const char *dst, const void *data, size_t size) {
    char tmp[760];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    ensure_parent_dir(dst);
    FILE *out = fopen(tmp, "wb");
    if (!out) return false;
    bool ok = fwrite(data, 1, size, out) == size;
    if (fclose(out) != 0) ok = false;
    if (!ok) { unlink(tmp); return false; }
    unlink(dst);
    if (rename(tmp, dst) != 0) { unlink(tmp); return false; }
    return true;
}

static void sha256_hex(const void *data, size_t size, char out[65]) {
    u8 hash[32];
    mbedtls_sha256(data, size, hash, 0);
    for (int i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", hash[i]);
    out[64] = '\0';
}

static bool sha256_file(const char *path, char out[65]) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    u8 buf[32768];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        mbedtls_sha256_update(&ctx, buf, n);
    bool ok = !ferror(f);
    fclose(f);
    u8 hash[32];
    mbedtls_sha256_finish(&ctx, hash);
    mbedtls_sha256_free(&ctx);
    for (int i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", hash[i]);
    out[64] = '\0';
    return ok;
}

static bool hex_equal_ci(const char *a, const char *b) {
    if (!a || !b || strlen(a) != strlen(b)) return false;
    for (size_t i = 0; a[i]; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}

// フォルダ名に使えない文字を置換し、長すぎる場合はUTF-8境界で切る
static void sanitize_folder(const char *src, char *dst, size_t dstSize) {
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 4 < dstSize && o < 90; ) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80) {
            char ch = (char)c;
            if (strchr("/\\:*?\"<>|", ch) || c < 0x20) ch = '_';
            dst[o++] = ch;
            i++;
        } else {
            int l = utf8_len(c);
            if (o + l >= dstSize) break;
            memcpy(dst + o, src + i, l);
            o += l;
            i += l;
        }
    }
    dst[o] = '\0';
    // 末尾の空白・ドットを除去
    while (o > 0 && (dst[o - 1] == ' ' || dst[o - 1] == '.')) dst[--o] = '\0';
    if (o == 0) strncpy(dst, "ゲーム", dstSize - 1);
}

static bool valid_title_id(const char *s) {
    if (!s || strlen(s) != 16) return false;
    for (int i = 0; i < 16; i++)
        if (!isxdigit((unsigned char)s[i])) return false;
    return true;
}

// "1.2.0"比較。数値で読めない場合は文字列比較
static int version_cmp(const char *a, const char *b) {
    int av[4] = {0, 0, 0, 0}, bv[4] = {0, 0, 0, 0};
    int an = sscanf(a, "%d.%d.%d.%d", &av[0], &av[1], &av[2], &av[3]);
    int bn = sscanf(b, "%d.%d.%d.%d", &bv[0], &bv[1], &bv[2], &bv[3]);
    if (an < 1 || bn < 1) return strcmp(a, b);
    for (int i = 0; i < 4; i++)
        if (av[i] != bv[i]) return av[i] < bv[i] ? -1 : 1;
    return 0;
}

static bool contains_ci(const char *hay, const char *needle) {
    if (!needle[0]) return true;
    size_t hn = strlen(hay), nn = strlen(needle);
    if (nn > hn) return false;
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t j = 0;
        while (j < nn &&
               tolower((unsigned char)hay[i + j]) == tolower((unsigned char)needle[j]))
            j++;
        if (j == nn) return true;
    }
    return false;
}

// ---------- ネットワーク ----------
typedef struct {
    char *data;
    size_t size, cap, maxSize;
    bool overflow;
} MemBuf;

static size_t mem_write(void *ptr, size_t size, size_t nmemb, void *userdata) {
    MemBuf *m = userdata;
    size_t add = size * nmemb;
    if (m->size + add > m->maxSize) { m->overflow = true; return 0; }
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

static int progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
                       curl_off_t ultotal, curl_off_t ulnow) {
    (void)clientp; (void)ultotal; (void)ulnow;
    if (dltotal > 0) {
        progress = (float)dlnow / (float)dltotal;
        snprintf(progressLabel, sizeof(progressLabel),
                 "ダウンロード中... %lld / %lld B (Bで中断)",
                 (long long)dlnow, (long long)dltotal);
    } else {
        progress = 0.0f;
        snprintf(progressLabel, sizeof(progressLabel),
                 "ダウンロード中... %lld B (Bで中断)", (long long)dlnow);
    }
    ui_draw();
    hidScanInput();
    return (hidKeysHeld() & KEY_B) ? 1 : 0;
}

static CURL *make_curl(const char *url) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    // 3DSにはCAを検証する手段が標準で無いため、FBI等と同様に証明書検証は
    // 無効化し、CIAはindex.jsonのSHA256で完全性を検証する。
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    return curl;
}

static bool http_get(const char *url, MemBuf *m, char *err, size_t errSize, bool showProgress) {
    CURL *curl = make_curl(url);
    if (!curl) { snprintf(err, errSize, "通信の初期化に失敗しました"); return false; }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, m);
    if (showProgress) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
        progress = 0.0f;
        snprintf(progressLabel, sizeof(progressLabel), "ダウンロード中... (Bで中断)");
        ui_draw();
    }
    CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);
    progress = -1.0f;
    if (m->overflow) {
        snprintf(err, errSize, "ファイルが大きすぎます");
        return false;
    }
    if (rc != CURLE_OK) {
        snprintf(err, errSize, rc == CURLE_ABORTED_BY_CALLBACK
                 ? "ダウンロードを中断しました"
                 : "通信エラー: %s (Wi-Fiを確認してください)", curl_easy_strerror(rc));
        return false;
    }
    if (httpCode != 200) {
        snprintf(err, errSize, "取得できませんでした (HTTP %ld)", httpCode);
        return false;
    }
    return true;
}


// ---------- 一覧取得 ----------
static bool fetch_index(char *err, size_t errSize) {
    MemBuf m = {0};
    m.maxSize = MAX_INDEX_BYTES;
    if (!http_get(INDEX_URL, &m, err, errSize, false)) {
        free(m.data);
        return false;
    }
    if (!m.data) { snprintf(err, errSize, "一覧が空でした"); return false; }
    json_error_t jerr;
    json_t *root = json_loads(m.data, 0, &jerr);
    free(m.data);
    if (!root) { snprintf(err, errSize, "一覧の解析に失敗しました"); return false; }
    json_t *arr = json_object_get(root, "apps");
    if (!json_is_array(arr)) {
        json_decref(root);
        snprintf(err, errSize, "一覧の形式が正しくありません");
        return false;
    }
    char keepId[128] = "";
    const App *cur = selected_app();
    if (cur) strncpy(keepId, cur->id, sizeof(keepId) - 1);
    appCount = 0;
    size_t i;
    json_t *item;
    json_array_foreach(arr, i, item) {
        if (!json_is_object(item)) continue;
        char id[128];
        json_get_str(item, "id", id, sizeof(id));
        if (!id[0]) continue;
        if (appCount >= appCap) {
            appCap = appCap ? appCap * 2 : 32;
            apps = realloc(apps, sizeof(App) * appCap);
            if (!apps) { appCount = 0; break; }
        }
        App *a = &apps[appCount];
        memset(a, 0, sizeof(*a));
        a->cia_version = -1;
        a->installed_version = -1;
        strncpy(a->id, id, sizeof(a->id) - 1);
        json_get_str(item, "name", a->name, sizeof(a->name));
        json_get_str(item, "description", a->description, sizeof(a->description));
        json_get_str(item, "version", a->version, sizeof(a->version));
        json_get_str(item, "updated", a->updated, sizeof(a->updated));
        json_get_str(item, "url", a->url, sizeof(a->url));
        json_get_str(item, "file", a->file, sizeof(a->file));
        json_get_str(item, "sha256", a->sha256, sizeof(a->sha256));
        if (strncmp(a->sha256, "sha256:", 7) == 0)
            memmove(a->sha256, a->sha256 + 7, strlen(a->sha256 + 7) + 1);
        json_get_str(item, "kind", a->kind, sizeof(a->kind));
        if (!a->kind[0]) strncpy(a->kind, "cia", sizeof(a->kind) - 1);
        char tid[64];
        json_get_str(item, "title_id", tid, sizeof(tid));
        if (valid_title_id(tid)) {
            for (int k = 0; k < 16; k++)
                a->title_id[k] = toupper((unsigned char)tid[k]);
            a->title_id[16] = '\0';
        }
        a->size = json_get_ll(item, "size");
        json_t *cv = json_object_get(item, "cia_version");
        if (json_is_integer(cv)) a->cia_version = (int)json_integer_value(cv);
        if (!a->name[0]) strncpy(a->name, a->id, sizeof(a->name) - 1);
        if (!a->file[0]) {
            // URL末尾からファイル名を取る
            const char *slash = strrchr(a->url, '/');
            strncpy(a->file, slash ? slash + 1 : a->id, sizeof(a->file) - 1);
        }
        a->fromIndex = true;
        appCount++;
    }
    json_decref(root);
    refresh_installed_all();
    apply_filter(keepId);
    return true;
}

static void refresh_index(void) {
    if (!netOk) {
        set_status("ネットワークが使えません。Wi-Fiを確認してください。");
        ui_draw();
        return;
    }
    set_status("アプリ一覧を取得中...");
    ui_draw();
    char err[256] = "";
    if (fetch_index(err, sizeof(err))) {
        int upd = 0;
        for (int i = 0; i < appCount; i++)
            if (has_update(&apps[i])) upd++;
        if (upd > 0)
            set_status("一覧を更新しました。全%d件、更新あり%d件です。", appCount, upd);
        else
            set_status("一覧を更新しました。全%d件、更新はありません。", appCount);
    } else {
        set_status("エラー: %s", err);
    }
    ui_draw();
}

// ---------- ダウンロード(SDへストリーム保存+SHA256) ----------
typedef struct {
    FILE *out;
    mbedtls_sha256_context sha;
    long long written;
    bool ioError;
    bool overflow;
} FileSink;

static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    FileSink *s = userdata;
    size_t add = size * nmemb;
    if (s->written + (long long)add > MAX_FILE_BYTES) {
        s->overflow = true;
        return 0;
    }
    if (fwrite(ptr, 1, add, s->out) != add) {
        s->ioError = true;
        return 0;
    }
    mbedtls_sha256_update(&s->sha, ptr, add);
    s->written += add;
    return add;
}

// 成功時 dstPath に保存済み。失敗時は部分ファイルを消す。
static bool download_to_file(const App *a, const char *dstPath,
                             char *err, size_t errSize) {
    ensure_dir(CIA_DIR);
    char partPath[760];
    snprintf(partPath, sizeof(partPath), "%s.part", dstPath);
    FILE *out = fopen(partPath, "wb");
    if (!out) {
        snprintf(err, errSize, "SDカードへ書き込めませんでした");
        return false;
    }
    FileSink sink;
    memset(&sink, 0, sizeof(sink));
    sink.out = out;
    mbedtls_sha256_init(&sink.sha);
    mbedtls_sha256_starts(&sink.sha, 0);

    CURL *curl = make_curl(a->url);
    if (!curl) {
        fclose(out);
        unlink(partPath);
        mbedtls_sha256_free(&sink.sha);
        snprintf(err, errSize, "通信の初期化に失敗しました");
        return false;
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L); // 大きいファイル用に無制限(Bで中断可)
    progress = 0.0f;
    snprintf(progressLabel, sizeof(progressLabel), "ダウンロード中... (Bで中断)");
    ui_draw();
    CURLcode rc = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);
    progress = -1.0f;
    bool closeOk = fclose(out) == 0;
    u8 hash[32];
    mbedtls_sha256_finish(&sink.sha, hash);
    mbedtls_sha256_free(&sink.sha);

    if (sink.overflow) {
        unlink(partPath);
        snprintf(err, errSize, "ファイルが大きすぎます");
        return false;
    }
    if (sink.ioError || !closeOk) {
        unlink(partPath);
        snprintf(err, errSize, "SDカードへの書き込みに失敗しました(空き容量を確認)");
        return false;
    }
    if (rc != CURLE_OK) {
        unlink(partPath);
        snprintf(err, errSize, rc == CURLE_ABORTED_BY_CALLBACK
                 ? "ダウンロードを中断しました"
                 : "通信エラー: %s (Wi-Fiを確認してください)", curl_easy_strerror(rc));
        return false;
    }
    if (httpCode != 200) {
        unlink(partPath);
        snprintf(err, errSize, "取得できませんでした (HTTP %ld)", httpCode);
        return false;
    }
    if (a->size > 0 && sink.written != a->size) {
        unlink(partPath);
        snprintf(err, errSize, "サイズが合いません(%lld / %lld B)",
                 sink.written, a->size);
        return false;
    }
    if (a->sha256[0]) {
        char hex[65];
        for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", hash[i]);
        hex[64] = '\0';
        if (!hex_equal_ci(hex, a->sha256)) {
            unlink(partPath);
            snprintf(err, errSize, "SHA256検証に失敗しました。保存しませんでした");
            return false;
        }
    }
    unlink(dstPath);
    if (rename(partPath, dstPath) != 0) {
        unlink(partPath);
        snprintf(err, errSize, "保存の確定に失敗しました");
        return false;
    }
    return true;
}

// ---------- CIAインストール(AM経由、FBIと同じ方式) ----------
static FS_MediaType title_destination(u64 titleId) {
    u16 platform = (u16)((titleId >> 48) & 0xFFFF);
    u16 category = (u16)((titleId >> 32) & 0xFFFF);
    u8 variation = (u8)(titleId & 0xFF);
    return platform == 0x0003 ||
           (platform == 0x0004 &&
            ((category & 0x8011) != 0 || (category == 0x0000 && variation == 0x02)))
               ? MEDIATYPE_NAND
               : MEDIATYPE_SD;
}

static bool install_cia_file(const App *a, const char *ciaPath,
                             char *err, size_t errSize) {
    if (!amOk) {
        snprintf(err, errSize, "インストール機能(am)を初期化できませんでした");
        return false;
    }
    u64 tid = parse_title_id(a->title_id);
    FILE *in = fopen(ciaPath, "rb");
    if (!in) {
        snprintf(err, errSize, "CIAファイルを開けませんでした");
        return false;
    }
    fseek(in, 0, SEEK_END);
    long long total = ftell(in);
    fseek(in, 0, SEEK_SET);

    FS_MediaType dest = tid ? title_destination(tid) : MEDIATYPE_SD;
    bool isSelf = (tid == OWN_TITLE_ID);
    if (tid && !isSelf) {
        // FBIと同じく、既存タイトルとチケットを消してから入れる
        // (同版の再インストールでも「既に存在します」で弾かれない)
        AM_DeleteTitle(dest, tid);
        AM_DeleteTicket(tid);
        if (dest == MEDIATYPE_SD)
            AM_QueryAvailableExternalTitleDatabase(NULL);
    }

    Handle handle = 0;
    Result res;
    if (isSelf) {
        res = AM_StartCiaInstallOverwrite(&handle, dest);
        if (R_FAILED(res)) res = AM_StartCiaInstall(dest, &handle);
    } else {
        res = AM_StartCiaInstall(dest, &handle);
    }
    if (R_FAILED(res)) {
        fclose(in);
        snprintf(err, errSize, "インストール開始に失敗しました (0x%08lX)",
                 (unsigned long)res);
        return false;
    }

    u8 *buf = malloc(256 * 1024);
    if (!buf) {
        AM_CancelCIAInstall(handle);
        fclose(in);
        snprintf(err, errSize, "メモリが足りません");
        return false;
    }
    long long done = 0;
    bool ok = true;
    progress = 0.0f;
    while (done < total) {
        size_t want = (size_t)((total - done) > 256 * 1024 ? 256 * 1024
                                                            : (total - done));
        size_t got = fread(buf, 1, want, in);
        if (got == 0) { ok = false; break; }
        u32 written = 0;
        res = FSFILE_Write(handle, &written, (u64)done, buf, (u32)got, 0);
        if (R_FAILED(res) || written != got) { ok = false; break; }
        done += got;
        progress = total > 0 ? (float)done / (float)total : 0.0f;
        snprintf(progressLabel, sizeof(progressLabel),
                 "インストール中... %lld / %lld B", done, total);
        ui_draw();
    }
    free(buf);
    fclose(in);
    progress = -1.0f;
    if (!ok) {
        AM_CancelCIAInstall(handle);
        snprintf(err, errSize, "インストール書き込みに失敗しました (0x%08lX)",
                 (unsigned long)res);
        return false;
    }
    res = AM_FinishCiaInstall(handle);
    if (R_FAILED(res)) {
        snprintf(err, errSize, "インストール確定に失敗しました (0x%08lX)",
                 (unsigned long)res);
        return false;
    }
    return true;
}

// ---------- 操作: インストール / 保存のみ / アンインストール ----------
static void app_cia_path(const App *a, char *dst, size_t dstSize) {
    char safe[256];
    sanitize_folder(a->file, safe, sizeof(safe));
    // sanitizeで拡張子のドットが消えた場合に備え、元ファイル名を優先する
    const char *name = a->file;
    for (const char *p = a->file; *p; p++)
        if (strchr("/\\:*?\"<>|", *p)) { name = safe; break; }
    snprintf(dst, dstSize, CIA_DIR "/%s", name);
}

static void do_install(const App *aIn) {
    App a = *aIn;
    if (is_zip(&a)) {
        // パックはインストール対象外。保存のみに回す
        if (!confirm_dialog("これはパック(ZIP)です。インストールはできず、"
                            "ciaフォルダへ保存のみ行います。続けますか?"))
            return;
        // fallthrough to save
    } else {
        if (a.installed && !has_update(&a)) {
            if (!confirm_dialog("導入済み(最新)です。再インストールしますか?"))
                return;
        } else if (a.installed) {
            if (!confirm_dialog("v%s へ更新してインストールしますか?", a.version))
                return;
        } else {
            if (!confirm_dialog("「%s」v%s をダウンロードして"
                                "インストールしますか?", a.name, a.version))
                return;
        }
    }
    if (!netOk) {
        set_status("ネットワークが使えません。Wi-Fiを確認してください。");
        return;
    }
    if (!a.sha256[0]) {
        if (!confirm_dialog("SHA256が無いため検証できません。続けますか?"))
            return;
    }
    char path[700], err[256] = "";
    app_cia_path(&a, path, sizeof(path));
    set_status("「%s」をダウンロード中...", a.name);
    ui_draw();
    if (!download_to_file(&a, path, err, sizeof(err))) {
        set_status("エラー: %s", err);
        return;
    }
    if (is_zip(&a)) {
        set_status("保存完了: %s\nSDの中身を展開して使ってください。", path);
        return;
    }
    set_status("「%s」をインストール中...", a.name);
    ui_draw();
    if (!install_cia_file(&a, path, err, sizeof(err))) {
        set_status("エラー: %s\nCIAは %s に保存済みです。", err, path);
        return;
    }
    // 導入状態を実測し直す
    for (int i = 0; i < appCount; i++)
        if (strcmp(apps[i].id, a.id) == 0) refresh_installed_one(&apps[i]);
    if (parse_title_id(a.title_id) == OWN_TITLE_ID)
        set_status("インストール完了: %s v%s\nアプリストア自体の更新です。"
                   "一度終了してHOMEから開き直してください。", a.name, a.version);
    else
        set_status("インストール完了: %s v%s\nHOME画面にアイコンが出ます"
                   "(出ない場合は再起動)。", a.name, a.version);
}

static void do_save_only(const App *aIn) {
    App a = *aIn;
    if (!netOk) {
        set_status("ネットワークが使えません。Wi-Fiを確認してください。");
        return;
    }
    char path[700], err[256] = "";
    app_cia_path(&a, path, sizeof(path));
    if (file_exists(path)) {
        if (!confirm_dialog("保存先に既存ファイルがあります。上書きしますか?\n%s", path))
            return;
    }
    set_status("「%s」をダウンロード中...", a.name);
    ui_draw();
    if (!download_to_file(&a, path, err, sizeof(err))) {
        set_status("エラー: %s", err);
        return;
    }
    set_status("保存完了: %s", path);
}

static void do_uninstall(const App *aIn) {
    App a = *aIn;
    u64 tid = parse_title_id(a.title_id);
    if (is_zip(&a) || !tid) {
        set_status("これはアンインストール対象ではありません。");
        return;
    }
    if (tid == OWN_TITLE_ID) {
        set_status("アプリストア自体はここでは消せません。");
        return;
    }
    if (!a.installed) {
        set_status("このアプリは導入されていません。");
        return;
    }
    if (!amOk) {
        set_status("エラー: インストール機能(am)を初期化できませんでした。");
        return;
    }
    if (!confirm_dialog("「%s」をアンインストールしますか?\n"
                        "セーブデータも消える場合があります。", a.name))
        return;
    Result res = AM_DeleteTitle(a.installed_media, tid);
    if (R_FAILED(res)) res = AM_DeleteUserTitle(a.installed_media, tid);
    AM_DeleteTicket(tid);
    for (int i = 0; i < appCount; i++)
        if (strcmp(apps[i].id, a.id) == 0) refresh_installed_one(&apps[i]);
    if (R_FAILED(res))
        set_status("エラー: アンインストールに失敗しました (0x%08lX)",
                   (unsigned long)res);
    else
        set_status("アンインストール完了: %s", a.name);
}

// ---------- 検索 ----------
static void do_search(void) {
    SwkbdState swkbd;
    char buf[128] = "";
    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, 64);
    swkbdSetHintText(&swkbd, "アプリ名で検索");
    swkbdSetButton(&swkbd, SWKBD_BUTTON_LEFT, "キャンセル", false);
    swkbdSetButton(&swkbd, SWKBD_BUTTON_RIGHT, "検索", true);
    if (searchQuery[0]) swkbdSetInitialText(&swkbd, searchQuery);
    SwkbdButton button = swkbdInputText(&swkbd, buf, sizeof(buf));
    if (button == SWKBD_BUTTON_RIGHT) {
        strncpy(searchQuery, buf, sizeof(searchQuery) - 1);
        searchQuery[sizeof(searchQuery) - 1] = '\0';
        apply_filter(NULL);
        if (searchQuery[0])
            set_status("検索「%s」: %d件", searchQuery, filteredCount);
        else
            set_status("検索を解除しました。全%d件です。", filteredCount);
    }
    ui_draw();
}

static void open_detail(void) {
    const App *a = selected_app();
    if (!a) return;
    inDetail = true;
    detailScroll = 0;
    const char *desc = a->description[0] ? a->description : "(説明はありません)";
    detailLineCount = wrap_text(desc, 372, 0.55f, detailLines, 48);
    detailTotalLines = detailLineCount;
}

// ---------- メイン ----------
static u32 *socBuffer = NULL;

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    ui_init();
    amOk = R_SUCCEEDED(amInit());
    apply_filter(NULL);
    set_status("アプリ一覧を取得中...");
    ui_draw();

    socBuffer = memalign(0x1000, 0x100000);
    netOk = socBuffer && R_SUCCEEDED(socInit(socBuffer, 0x100000));
    if (netOk) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        refresh_index();
    } else {
        set_status("ネットワーク初期化に失敗しました。Wi-Fiを確認してください。");
        ui_draw();
    }

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();
        if (down & KEY_START) break;

        if (inDetail) {
            const App *a = selected_app();
            if (down & KEY_B) {
                inDetail = false;
            } else if ((down & KEY_A) && a) {
                do_install(a);
            } else if ((down & KEY_Y) && a) {
                do_save_only(a);
            } else if ((down & KEY_X) && a) {
                do_uninstall(a);
            } else if (repeat & KEY_UP) {
                if (detailScroll > 0) detailScroll--;
            } else if (repeat & KEY_DOWN) {
                int maxScroll = detailTotalLines - 4;
                if (maxScroll < 0) maxScroll = 0;
                if (detailScroll < maxScroll) detailScroll++;
            }
        } else {
            if (repeat & KEY_UP) {
                if (sel > 0) sel--;
            } else if (repeat & KEY_DOWN) {
                if (sel < filteredCount - 1) sel++;
            } else if (repeat & KEY_LEFT) {
                sel -= LIST_VISIBLE;
                if (sel < 0) sel = 0;
            } else if (repeat & KEY_RIGHT) {
                sel += LIST_VISIBLE;
                if (sel > filteredCount - 1) sel = filteredCount > 0 ? filteredCount - 1 : 0;
            } else if ((down & KEY_A) && filteredCount > 0) {
                open_detail();
            } else if (down & KEY_X) {
                do_search();
            } else if (down & KEY_Y) {
                refresh_index();
            } else if (down & KEY_SELECT) {
                if (searchQuery[0]) {
                    searchQuery[0] = '\0';
                    apply_filter(NULL);
                    set_status("検索を解除しました。全%d件です。", filteredCount);
                }
            }
        }
        ui_draw();
    }

    if (netOk) {
        curl_global_cleanup();
        socExit();
    }
    if (amOk) amExit();
    free(socBuffer);
    free(filtered);
    free(apps);
    C2D_TextBufDelete(textBuf);
    if (font) C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
