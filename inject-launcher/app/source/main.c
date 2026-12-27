// 注入ランチャー (InjectLauncher) for Luma+
// 本体アプリへ注入される薄いランチャー。実体はSD版CIAで、起動時に
// 改造ストア(index.json)を確認し、未導入/旧版ならCIAをダウンロードして
// インストールしてからSD版を起動する。以後の更新はCIAを入れるだけ
// (改造ストア/FBIのQR/アプリストア)で済み、注入のやり直しは不要。
// オフラインでも導入済みならそのまま起動する。
//
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <jansson.h>
#include <mbedtls/sha256.h>

#include <malloc.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "launcher_config.h"
#include "embedded_cia.h"
#ifndef LAUNCHER_NAME
#define LAUNCHER_NAME "注入アプリ"
#endif
#ifndef STORE_ID
#define STORE_ID "cheatstore"
#endif
#ifndef TARGET_TID
#define TARGET_TID 0x000400000F802000ULL
#endif
#ifndef CIA_FILE
#define CIA_FILE "CheatStore.cia"
#endif

#define INDEX_URL "https://app-store.by-youhei.workers.dev/index.json"
#define USER_AGENT "InjectLauncher/1.3.0 (Nintendo 3DS; Luma+)"

static C3D_RenderTarget *top;
static C2D_Font font;
static C2D_TextBuf textBuf;
static char statusLines[8][256];
static int statusCount = 0;
static float progress = -1.0f;

#define COL_BG     C2D_Color32(0x14, 0x1B, 0x2E, 0xFF)
#define COL_HEAD   C2D_Color32(0x1D, 0x2A, 0x47, 0xFF)
#define COL_ACCENT C2D_Color32(0x7F, 0xC8, 0xFF, 0xFF)
#define COL_TEXT   C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define COL_GRAY   C2D_Color32(0xAA, 0xBB, 0xCC, 0xFF)
#define COL_RED    C2D_Color32(0xFF, 0x8A, 0x8A, 0xFF)

static void draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    C2D_Text t;
    C2D_TextFontParse(&t, font, textBuf, LAUNCHER_NAME);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, 12, 6, 0, 0.62f, 0.62f, COL_TEXT);
    for (int i = 0; i < statusCount; i++) {
        C2D_TextFontParse(&t, font, textBuf, statusLines[i]);
        C2D_TextOptimize(&t);
        C2D_DrawText(&t, C2D_WithColor, 12, 52 + i * 26, 0, 0.52f, 0.52f,
                     i == statusCount - 1 ? COL_ACCENT : COL_GRAY);
    }
    if (progress >= 0.0f) {
        C2D_DrawRectSolid(12, 52 + statusCount * 26 + 8, 0, 376, 14, COL_HEAD);
        C2D_DrawRectSolid(12, 52 + statusCount * 26 + 8, 0, 376 * progress, 14, COL_ACCENT);
    }
    C3D_FrameEnd(0);
}

static void say(const char *fmt, ...) {
    if (statusCount == 8) {
        memmove(statusLines, statusLines + 1, sizeof(statusLines) - sizeof(statusLines[0]));
        statusCount = 7;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(statusLines[statusCount], sizeof(statusLines[0]), fmt, ap);
    va_end(ap);
    statusCount++;
    draw();
}

// ---------- HTTP ----------
typedef struct { char *data; size_t size, cap; } MemBuf;

static size_t mem_write(void *ptr, size_t size, size_t nmemb, void *ud) {
    MemBuf *m = ud;
    size_t add = size * nmemb;
    if (m->size + add > 8 * 1024 * 1024) return 0;
    if (m->size + add + 1 > m->cap) {
        size_t ncap = (m->size + add + 1) * 2;
        char *nd = realloc(m->data, ncap);
        if (!nd) return 0;
        m->data = nd; m->cap = ncap;
    }
    memcpy(m->data + m->size, ptr, add);
    m->size += add;
    m->data[m->size] = '\0';
    return add;
}

typedef struct {
    FILE *fp;
    mbedtls_sha256_context sha;
    long long done;
} FileSink;

static size_t file_write(void *ptr, size_t size, size_t nmemb, void *ud) {
    FileSink *s = ud;
    size_t add = size * nmemb;
    if (fwrite(ptr, 1, add, s->fp) != add) return 0;
    mbedtls_sha256_update(&s->sha, ptr, add);
    s->done += add;
    return add;
}

static int progress_cb(void *ud, curl_off_t total, curl_off_t now,
                       curl_off_t ult, curl_off_t uln) {
    (void)ud; (void)ult; (void)uln;
    if (total > 0) progress = (float)now / (float)total;
    draw();
    return 0;
}

static CURL *make_curl(const char *url) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 180L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    // 証明書検証は無効化し、CIAはindex.jsonのSHA256で検証する(FBI等と同様)
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    return curl;
}

// index.jsonから対象アプリのurl/sha256/cia_versionを取得
static char fetchError[128] = "";
static bool fetch_entry(char *url, size_t urlSize, char *sha, size_t shaSize,
                        int *ciaVersion, char *verStr, size_t verSize) {
    MemBuf m = {0};
    CURL *curl = make_curl(INDEX_URL);
    if (!curl) return false;
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK || code != 200 || !m.data) {
        snprintf(fetchError, sizeof(fetchError), "通信エラー %d / HTTP %ld", (int)rc, code);
        free(m.data); return false;
    }

    json_error_t jerr;
    json_t *root = json_loads(m.data, 0, &jerr);
    free(m.data);
    if (!root) { snprintf(fetchError, sizeof(fetchError), "一覧の解析に失敗"); return false; }
    bool ok = false;
    json_t *apps = json_object_get(root, "apps");
    if (json_is_array(apps)) {
        size_t i; json_t *item;
        json_array_foreach(apps, i, item) {
            const char *id = json_string_value(json_object_get(item, "id"));
            if (!id || strcmp(id, STORE_ID) != 0) continue;
            const char *u = json_string_value(json_object_get(item, "url"));
            const char *s = json_string_value(json_object_get(item, "sha256"));
            if (!u) break;
            snprintf(url, urlSize, "%s", u);
            snprintf(sha, shaSize, "%s", s ? s : "");
            if (strncmp(sha, "sha256:", 7) == 0)
                memmove(sha, sha + 7, strlen(sha + 7) + 1);
            json_t *cv = json_object_get(item, "cia_version");
            *ciaVersion = json_is_integer(cv) ? (int)json_integer_value(cv) : -1;
            const char *vs = json_string_value(json_object_get(item, "version"));
            snprintf(verStr, verSize, "%s", vs ? vs : "?");
            ok = true;
            break;
        }
    }
    json_decref(root);
    if (!ok) snprintf(fetchError, sizeof(fetchError), "ストアに %s がありません", STORE_ID);
    return ok;
}

static bool download_cia(const char *url, const char *dst, const char *expectSha) {
    mkdir("sdmc:/cia", 0777);
    FILE *fp = fopen(dst, "wb");
    if (!fp) return false;
    FileSink sink = {0};
    sink.fp = fp;
    mbedtls_sha256_init(&sink.sha);
    mbedtls_sha256_starts(&sink.sha, 0);
    CURL *curl = make_curl(url);
    if (!curl) { fclose(fp); mbedtls_sha256_free(&sink.sha); return false; }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    progress = 0.0f;
    CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    progress = -1.0f;
    fclose(fp);
    u8 hash[32];
    mbedtls_sha256_finish(&sink.sha, hash);
    mbedtls_sha256_free(&sink.sha);
    if (rc != CURLE_OK || code != 200 || sink.done == 0) return false;
    if (expectSha && expectSha[0]) {
        char hex[65];
        for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", hash[i]);
        if (strcmp(hex, expectSha) != 0) return false;
    }
    return true;
}

static bool install_cia(const char *path) {
    FILE *in = fopen(path, "rb");
    if (!in) return false;
    fseek(in, 0, SEEK_END);
    long long total = ftell(in);
    fseek(in, 0, SEEK_SET);
    // FBIと同じく既存タイトルとチケットを消してから入れる(同版再導入可)
    AM_DeleteTitle(MEDIATYPE_SD, TARGET_TID);
    AM_DeleteTicket(TARGET_TID);
    AM_QueryAvailableExternalTitleDatabase(NULL);
    Handle handle = 0;
    Result res = AM_StartCiaInstall(MEDIATYPE_SD, &handle);
    if (R_FAILED(res)) { fclose(in); return false; }
    u8 *buf = malloc(256 * 1024);
    if (!buf) { AM_CancelCIAInstall(handle); fclose(in); return false; }
    long long done = 0;
    bool ok = true;
    progress = 0.0f;
    while (done < total) {
        size_t want = (size_t)((total - done) > 256 * 1024 ? 256 * 1024 : (total - done));
        size_t got = fread(buf, 1, want, in);
        if (got == 0) { ok = false; break; }
        u32 written = 0;
        res = FSFILE_Write(handle, &written, (u64)done, buf, (u32)got, 0);
        if (R_FAILED(res) || written != got) { ok = false; break; }
        done += got;
        progress = total > 0 ? (float)done / (float)total : 0.0f;
        draw();
    }
    free(buf);
    fclose(in);
    progress = -1.0f;
    if (!ok) { AM_CancelCIAInstall(handle); return false; }
    return R_SUCCEEDED(AM_FinishCiaInstall(handle));
}

static bool install_embedded(void) {
    // 埋め込みCIAをSDへ書き出してから導入する
    mkdir("sdmc:/cia", 0777);
    char dst[256];
    snprintf(dst, sizeof(dst), "sdmc:/cia/%s", CIA_FILE);
    FILE *fp = fopen(dst, "wb");
    if (!fp) return false;
    progress = 0.0f;
    size_t done = 0;
    bool ok = true;
    while (done < embedded_cia_len) {
        size_t want = embedded_cia_len - done > 256 * 1024
                          ? 256 * 1024 : embedded_cia_len - done;
        if (fwrite(embedded_cia + done, 1, want, fp) != want) { ok = false; break; }
        done += want;
        progress = (float)done / (float)embedded_cia_len;
        draw();
    }
    fclose(fp);
    progress = -1.0f;
    if (!ok) return false;
    return install_cia(dst);
}

static int installed_version(void) {
    AM_TitleInfo info;
    u64 tid = TARGET_TID;
    if (R_SUCCEEDED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &tid, &info)))
        return info.version;
    return -1;
}

static void fmt_ver(char *buf, size_t n, int v) {
    if (v < 0) snprintf(buf, n, "未導入");
    else snprintf(buf, n, "%d.%d.%d", v >> 10, (v >> 4) & 0x3F, v & 0xF);
}
static void wait_a(const char *msg) {
    say("%s", msg);
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & (KEY_A | KEY_START)) break;
        draw();
        gspWaitForVBlank();
    }
}

int main(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(8192);

    // L+十字キー↑ジェスチャは通信初期化より前に、長めに受け付ける。
    // (以前は初期化後の0.7秒だけだったため、押しながら起動しても
    //  受付開始前に離してしまい全部の注入アプリで効かなかった)
    say("起動しています...");
    say("更新確認: L+十字キー↑を押して");
    bool forceUpdate = false;
    for (int i = 0; i < 90 && !forceUpdate; i++) {
        hidScanInput();
        u32 held = hidKeysHeld();
        if ((held & KEY_L) && (held & KEY_DUP)) forceUpdate = true;
        draw();
        gspWaitForVBlank();
    }
    if (forceUpdate) say("L+↑を受け付けました。更新確認します");
    // socInitのバッファは0x1000整列が必須。静的配列だと整列されず
    // socInitが失敗して、Wi-Fiがあっても取得できなかった(実機報告)。
    u32 *socBuf = memalign(0x1000, 0x100000);
    Result socRes = socBuf ? socInit(socBuf, 0x100000) : -1;
    bool netOk = R_SUCCEEDED(socRes);
    if (netOk) curl_global_init(CURL_GLOBAL_DEFAULT);
    Result amRes = amInit();
    bool amOk = R_SUCCEEDED(amRes);
    if (!netOk) say("通信初期化に失敗 (0x%08lX)", (unsigned long)socRes);
    if (!amOk) say("導入サービスに失敗 (0x%08lX)", (unsigned long)amRes);
    int instVer = amOk ? installed_version() : -1;
    bool updateFailed = false;

    // SD版CIAはランチャー内に埋め込み済み。未導入ならネット取得なしで
    // そのまま導入する(洋平指示: cia埋め込みにして)。
    if (amOk && instVer < 0) {
        say("埋め込みCIAから導入します...");
        if (install_embedded()) {
            instVer = installed_version();
            say("導入しました。");
        } else {
            say("埋め込みCIAの導入に失敗しました。");
            updateFailed = true;
        }
    }

    if (netOk && amOk && (forceUpdate || instVer < 0)) {
        char url[1024], sha[80], verStr[32] = "?";
        int ciaVer = -1;
        say("最新版を確認しています...");
        bool fetched = false;
        for (int attempt = 0; attempt < 3 && !fetched; attempt++) {
            if (attempt > 0) {
                say("再試行しています (%d/3)...", attempt + 1);
                svcSleepThread(1000 * 1000 * 1000LL);
            }
            fetched = fetch_entry(url, sizeof(url), sha, sizeof(sha), &ciaVer,
                                  verStr, sizeof(verStr));
        }
        if (fetched) {
            char ib[32], sb[32];
            fmt_ver(ib, sizeof(ib), instVer);
            fmt_ver(sb, sizeof(sb), ciaVer);
            say("入ってる版 %s / ストア版 %s (%s)", ib, verStr, sb);
            if (forceUpdate || instVer < 0 || (ciaVer >= 0 && instVer < ciaVer)) {
                char dst[256];
                snprintf(dst, sizeof(dst), "sdmc:/cia/%s", CIA_FILE);
                say(instVer < 0 ? "初回セットアップ中(CIAを取得)..."
                    : (ciaVer >= 0 && instVer < ciaVer)
                        ? "アップデートがありました。更新中..."
                        : "最新版を再インストール中...");
                if (download_cia(url, dst, sha) && install_cia(dst)) {
                    instVer = installed_version();
                    say("注入版をアップデートしました。");
                } else {
                    say("更新に失敗しました。");
                    updateFailed = true;
                }
            } else {
                say("最新版です。");
            }
        } else {
            say("確認できませんでした: %s", fetchError);
            updateFailed = true;
        }
    }

    // 取得できなくても、SDの cia/ にCIAがあればそこから導入する
    // (復旧パック・注入パック同梱CIAでオフラインでも初回セットアップ可)
    if (amOk && (instVer < 0 || forceUpdate) && (updateFailed || !netOk)) {
        char dst[256];
        snprintf(dst, sizeof(dst), "sdmc:/cia/%s", CIA_FILE);
        FILE *probe = fopen(dst, "rb");
        if (probe) {
            fclose(probe);
            say("SD内の %s から導入します...", CIA_FILE);
            if (install_cia(dst)) {
                instVer = installed_version();
                say("SD内CIAから導入しました。");
                updateFailed = false;
            } else {
                say("SD内CIAの導入に失敗しました。");
            }
        } else if (forceUpdate) {
            say("埋め込みCIAから再導入します...");
            if (install_embedded()) {
                instVer = installed_version();
                say("埋め込みCIAから導入しました。");
                updateFailed = false;
            }
        }
    }
    if (!netOk && amOk && instVer < 0) updateFailed = true;

    if (forceUpdate || updateFailed)
        wait_a("Aボタンで進む");
    if (instVer >= 0) {
        say("%sを起動します...", LAUNCHER_NAME);
        if (R_SUCCEEDED(nsInit())) {
            u32 procid = 0;
            Result r = NS_LaunchTitle(TARGET_TID, 0, &procid);
            nsExit();
            if (R_SUCCEEDED(r)) {
                // 起動先へ移るので自分は終了する
                if (amOk) amExit();
                if (netOk) socExit();
                C2D_Fini(); C3D_Fini(); gfxExit();
                return 0;
            }
            say("起動に失敗しました (0x%08lX)", (unsigned long)r);
        } else {
            say("起動サービスに接続できませんでした");
        }
    } else {
        say("SD版がまだ入っていません。");
        say("Wi-Fiに繋いでから、もう一度起動してください。");
        say("改造ストアからCIAを入れる形でもOKです。");
    }

    say("STARTで終了");
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        draw();
        gspWaitForVBlank();
    }
    if (amOk) amExit();
    if (netOk) socExit();
    C2D_Fini(); C3D_Fini(); gfxExit();
    return 0;
}
