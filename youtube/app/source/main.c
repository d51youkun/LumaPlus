// YouTube for Luma+ (3DS用自作YouTubeアプリ)
// 本家3DS YouTubeはサービス終了のため自作。検索/再生URLはInnertubeを
// 本体から直接取得し、失敗時は中継Worker(youtube-relay)へフォールバック。
// ログインはgoogle.com/device方式(QR+コード)、トークンはSDに保存。
// 再生: 240p H.264をMVDハードウェアデコード + Opus音声(libopus/ndsp)。
// 操作: 上下=選択 A=再生 Y=検索 X=ログイン/ログアウト L=登録チャンネル
//       R=急上昇 SELECT=ホーム START=終了 / 再生中 A=一時停止 B=戻る
// ライセンス: GPL-3.0-or-later
#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <opus/opus.h>
#include <neaacdec.h>
#include <zlib.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <malloc.h>
#include <time.h>

#define VERSION "1.0.0"
#define RELAY "https://youtube-relay.by-youhei.workers.dev"
#define YT_KEY "AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8"
#define MAX_VIDEOS 40
#define MAX_FORMATS 64

static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;
static char statusLine[256] = "";
static char listTitle[128] = "急上昇";

typedef struct { char id[24]; char title[256]; char author[128]; char length[32]; char views[64]; } Video;
static Video videos[MAX_VIDEOS];
static int videoCount = 0, sel = 0, scrollTop = 0;

static char accessToken[1024] = "";
static char refreshToken[1024] = "";
static bool loggedIn = false;

// ---------- 描画 ----------
static void draw_text(float x, float y, float s, u32 c, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text t; C2D_TextFontParse(&t, font, textBuf, str);
    C2D_TextOptimize(&t); C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, s, s, c);
}
#define COL_BG     C2D_Color32(0x0F,0x0F,0x0F,0xFF)
#define COL_HEAD   C2D_Color32(0x1F,0x1F,0x1F,0xFF)
#define COL_RED    C2D_Color32(0xFF,0x00,0x33,0xFF)
#define COL_TEXT   C2D_Color32(0xFF,0xFF,0xFF,0xFF)
#define COL_GRAY   C2D_Color32(0xAA,0xAA,0xAA,0xFF)
#define COL_SEL    C2D_Color32(0x33,0x33,0x33,0xFF)

static void trunc_utf8(char *dst, size_t dstsz, const char *src, int maxw) {
    size_t o = 0; int w = 0;
    while (*src && o + 5 < dstsz) {
        unsigned char c = *src;
        int len = (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
        int cw = (len == 1) ? 1 : 2;
        if (w + cw > maxw) break;
        memcpy(dst + o, src, len); o += len; src += len; w += cw;
    }
    dst[o] = 0;
}
static void draw_list(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG); C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 30, COL_HEAD);
    C2D_DrawRectSolid(8, 7, 0, 34, 16, COL_RED);
    draw_text(18, 5, 0.5f, COL_TEXT, "▶");
    draw_text(50, 5, 0.58f, COL_TEXT, "YouTube");
    draw_text(150, 7, 0.48f, COL_GRAY, listTitle);
    if (loggedIn) draw_text(330, 7, 0.44f, C2D_Color32(0x8A,0xE8,0x9A,0xFF), "ログイン中");
    int y = 36;
    for (int i = scrollTop; i < videoCount && y < 228; i++, y += 27) {
        if (i == sel) C2D_DrawRectSolid(0, y - 2, 0, 400, 26, COL_SEL);
        char t[200]; trunc_utf8(t, sizeof(t), videos[i].title, 52);
        draw_text(10, y, 0.5f, COL_TEXT, t);
        char sub[256]; char a[120]; trunc_utf8(a, sizeof(a), videos[i].author, 30);
        snprintf(sub, sizeof(sub), "%s  %s  %s", a, videos[i].length, videos[i].views);
        draw_text(10, y + 14, 0.4f, COL_GRAY, sub);
    }
    if (!videoCount) draw_text(10, 60, 0.52f, COL_GRAY, "動画がありません。Yで検索してください。");
    C2D_TargetClear(bottom, COL_BG); C2D_SceneBegin(bottom);
    if (videoCount) {
        char t[300]; trunc_utf8(t, sizeof(t), videos[sel].title, 44);
        draw_text(10, 8, 0.5f, COL_TEXT, t);
        draw_text(10, 34, 0.44f, COL_GRAY, videos[sel].author);
    }
    draw_text(10, 66, 0.47f, COL_GRAY, "A:再生  Y:検索  R:急上昇");
    draw_text(10, 88, 0.47f, COL_GRAY, "L:登録チャンネル  X:ログイン");
    draw_text(10, 110, 0.47f, COL_GRAY, "SELECT:ホーム  START:終了");
    if (statusLine[0]) {
        char s[300]; trunc_utf8(s, sizeof(s), statusLine, 46);
        draw_text(10, 150, 0.47f, C2D_Color32(0x7F,0xC8,0xFF,0xFF), s);
    }
    C3D_FrameEnd(0);
}
static void say(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap); va_end(ap);
    draw_list();
}

// ---------- HTTP ----------
typedef struct { char *data; size_t size, cap; } MemBuf;
static size_t mem_write(void *ptr, size_t sz, size_t nm, void *ud) {
    MemBuf *m = ud; size_t add = sz * nm;
    if (m->size + add > 16 * 1024 * 1024) return 0;
    if (m->size + add + 1 > m->cap) {
        size_t nc = (m->size + add + 1) * 2;
        char *nd = realloc(m->data, nc); if (!nd) return 0;
        m->data = nd; m->cap = nc;
    }
    memcpy(m->data + m->size, ptr, add); m->size += add; m->data[m->size] = 0;
    return add;
}
static void curl_common(CURL *curl) {
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 90L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    FILE *ca = fopen("sdmc:/config/ssl/cacert.pem", "rb");
    if (ca) { fclose(ca); curl_easy_setopt(curl, CURLOPT_CAINFO, "sdmc:/config/ssl/cacert.pem"); }
    else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }
}
// 戻り値: malloc済み本文 (失敗時NULL)。codeOutにHTTPコード。
static char *http_req(const char *url, const char *postBody, const char *auth, const char *ua, long *codeOut) {
    MemBuf m = {0};
    CURL *curl = curl_easy_init(); if (!curl) return NULL;
    curl_common(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, ua ? ua : "YouTube3DS/" VERSION);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    struct curl_slist *hdrs = NULL;
    if (postBody) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postBody);
        hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
    }
    if (auth && auth[0]) {
        char h[1200]; snprintf(h, sizeof(h), "Authorization: Bearer %s", auth);
        hdrs = curl_slist_append(hdrs, h);
    }
    if (hdrs) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    CURLcode rc = curl_easy_perform(curl);
    long code = 0; curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    if (codeOut) *codeOut = code;
    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK || !m.data) { free(m.data); return NULL; }
    return m.data;
}
static void url_encode(const char *in, char *out, size_t outsz) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 4 < outsz; i++) {
        unsigned char c = in[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = c;
        else o += snprintf(out + o, outsz - o, "%%%02X", c);
    }
    out[o] = 0;
}
static void json_escape(const char *in, char *out, size_t outsz) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 3 < outsz; i++) {
        unsigned char c = in[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = c; }
        else if (c < 0x20) o += snprintf(out + o, outsz - o, "\\u%04x", c);
        else out[o++] = c;
    }
    out[o] = 0;
}

// ---------- JSON最小パーサ ----------
static void utf8_encode(char **w, unsigned cp) {
    char *p = *w;
    if (cp < 0x80) *p++ = cp;
    else if (cp < 0x800) { *p++ = 0xC0 | (cp >> 6); *p++ = 0x80 | (cp & 63); }
    else if (cp < 0x10000) { *p++ = 0xE0 | (cp >> 12); *p++ = 0x80 | ((cp >> 6) & 63); *p++ = 0x80 | (cp & 63); }
    else { *p++ = 0xF0 | (cp >> 18); *p++ = 0x80 | ((cp >> 12) & 63); *p++ = 0x80 | ((cp >> 6) & 63); *p++ = 0x80 | (cp & 63); }
    *w = p;
}
// pは開始クォートを指す。デコードしてoutへ。終端クォートの次を返す。
static const char *json_parse_str(const char *p, char *out, size_t outsz) {
    if (!p || *p != '"') { if (outsz) out[0] = 0; return p; }
    p++; char *w = out, *end = out + outsz - 5;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'u' && isxdigit((unsigned char)p[1])) {
                unsigned cp = strtoul((char[]){p[1],p[2],p[3],p[4],0}, NULL, 16);
                p += 5;
                if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = strtoul((char[]){p[2],p[3],p[4],p[5],0}, NULL, 16);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
                }
                if (w < end) utf8_encode(&w, cp);
                continue;
            }
            char c = *p;
            if (w < end) *w++ = (c == 'n') ? '\n' : (c == 't') ? '\t' : c;
            p++; continue;
        }
        if (w < end) *w++ = *p;
        p++;
    }
    *w = 0;
    return (*p == '"') ? p + 1 : p;
}
// "key":"value" / "key": "value" を探す
static bool json_get_str(const char *json, const char *key, char *out, size_t outsz) {
    char pat[80]; snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == ':') q++;
        if (*q == '"') { json_parse_str(q, out, outsz); return true; }
        p += strlen(pat);
    }
    if (outsz) out[0] = 0;
    return false;
}
static long json_get_long(const char *json, const char *key, long dflt) {
    char pat[80]; snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return dflt;
    p += strlen(pat);
    while (*p == ' ' || *p == ':') p++;
    if (*p == '"') p++;
    return strtol(p, NULL, 10);
}

// 中継JSON {"videos":[{id,title,author,length,views}]}
static int parse_relay_videos(const char *json) {
    videoCount = 0; sel = 0; scrollTop = 0;
    const char *p = json;
    while (videoCount < MAX_VIDEOS && (p = strstr(p, "\"id\"")) != NULL) {
        const char *q = p + 4;
        while (*q == ' ' || *q == ':') q++;
        if (*q != '"') { p += 4; continue; }
        Video *v = &videos[videoCount]; memset(v, 0, sizeof(*v));
        q = json_parse_str(q, v->id, sizeof(v->id));
        if (strlen(v->id) < 6) { p = q; continue; }
        // 同じオブジェクト内 (次の"id"まで) で各項目を探す
        const char *next = strstr(q, "\"id\"");
        size_t span = next ? (size_t)(next - q) : strlen(q);
        char *obj = strndup(q, span);
        json_get_str(obj, "title", v->title, sizeof(v->title));
        json_get_str(obj, "author", v->author, sizeof(v->author));
        json_get_str(obj, "length", v->length, sizeof(v->length));
        json_get_str(obj, "views", v->views, sizeof(v->views));
        free(obj);
        videoCount++; p = q;
    }
    return videoCount;
}
// Innertube応答から動画を拾う
static int parse_innertube_videos(const char *json) {
    videoCount = 0; sel = 0; scrollTop = 0;
    const char *p = json;
    while (videoCount < MAX_VIDEOS && (p = strstr(p, "\"videoId\"")) != NULL) {
        const char *q = p + 9;
        while (*q == ' ' || *q == ':') q++;
        if (*q != '"') { p += 9; continue; }
        char id[24]; q = json_parse_str(q, id, sizeof(id));
        if (strlen(id) < 6) { p = q; continue; }
        bool dup = false;
        for (int i = 0; i < videoCount; i++) if (!strcmp(videos[i].id, id)) dup = true;
        if (dup) { p = q; continue; }
        // 近傍 6000バイトからタイトル等
        char *obj = strndup(q, 6000);
        Video *v = &videos[videoCount]; memset(v, 0, sizeof(*v));
        snprintf(v->id, sizeof(v->id), "%s", id);
        // title: "title":{"runs":[{"text":"..."}]} または simpleText
        const char *t = strstr(obj, "\"title\"");
        if (t) {
            const char *runs = strstr(t, "\"text\"");
            const char *simple = strstr(t, "\"simpleText\"");
            const char *use = NULL;
            if (runs && (!simple || runs < simple)) use = runs;
            else if (simple) use = simple;
            if (use && use - t < 300) {
                const char *r = strchr(use, ':');
                if (r) { r++; while (*r == ' ') r++; if (*r == '"') json_parse_str(r, v->title, sizeof(v->title)); }
            }
        }
        const char *o = strstr(obj, "\"ownerText\"");
        if (!o) o = strstr(obj, "\"longBylineText\"");
        if (!o) o = strstr(obj, "\"shortBylineText\"");
        if (o) {
            const char *r = strstr(o, "\"text\"");
            if (r && r - o < 300) {
                r = strchr(r, ':');
                if (r) { r++; while (*r == ' ') r++; if (*r == '"') json_parse_str(r, v->author, sizeof(v->author)); }
            }
        }
        const char *l = strstr(obj, "\"lengthText\"");
        if (l) {
            const char *r = strstr(l, "\"simpleText\"");
            if (r && r - l < 200) {
                r = strchr(r, ':');
                if (r) { r++; while (*r == ' ') r++; if (*r == '"') json_parse_str(r, v->length, sizeof(v->length)); }
            }
        }
        free(obj);
        if (v->title[0]) videoCount++;
        p = q;
    }
    return videoCount;
}

// ---------- Innertube直接 / 中継 ----------
static const char *UA_ANDROID = "com.google.android.youtube/19.09.37 (Linux; U; Android 11) gzip";
static char *innertube(const char *endpoint, const char *bodyJson, const char *clientName,
                       const char *clientVersion, const char *ua, const char *auth) {
    char url[256];
    snprintf(url, sizeof(url), "https://www.youtube.com/youtubei/v1/%s?key=%s&prettyPrint=false", endpoint, YT_KEY);
    char *body = malloc(strlen(bodyJson) + 1024);
    snprintf(body, strlen(bodyJson) + 1024,
        "{\"context\":{\"client\":{\"clientName\":\"%s\",\"clientVersion\":\"%s\",\"hl\":\"ja\",\"gl\":\"JP\"}},%s}",
        clientName, clientVersion, bodyJson);
    long code = 0;
    char *res = http_req(url, body, auth, ua, &code);
    free(body);
    if (code != 200) { free(res); return NULL; }
    return res;
}
static bool load_piped(const char *path);
static bool load_search(const char *query) {
    char esc[1024]; json_escape(query, esc, sizeof(esc));
    char body[1400]; snprintf(body, sizeof(body), "\"query\":\"%s\"", esc);
    char *res = innertube("search", body, "ANDROID", "19.09.37", UA_ANDROID, NULL);
    if (res) { int n = parse_innertube_videos(res); free(res); if (n) return true; }
    char enc[1024]; url_encode(query, enc, sizeof(enc));
    char url[1400]; snprintf(url, sizeof(url), "%s/api/search?q=%s", RELAY, enc);
    res = http_req(url, NULL, NULL, NULL, NULL);
    if (res) { int n = parse_relay_videos(res); free(res); if (n) return true; }
    char ppath[1400];
    snprintf(ppath, sizeof(ppath), "/search?q=%s&filter=videos", enc);
    if (load_piped(ppath)) return true;
    videoCount = 0;
    return false;
}
static bool load_browse(const char *browseId, const char *relayPath) {
    char body[256]; snprintf(body, sizeof(body), "\"browseId\":\"%s\"", browseId);
    const char *auth = loggedIn ? accessToken : NULL;
    char *res = innertube("browse", body, "ANDROID", "19.09.37", UA_ANDROID, auth);
    if (res) { int n = parse_innertube_videos(res); free(res); if (n) return true; }
    if (relayPath) {
        char url[512]; snprintf(url, sizeof(url), "%s%s", RELAY, relayPath);
        // 中継へトークンを渡す (x-yt-token)。http_reqはAuthorization形式のため専用処理
        MemBuf m = {0};
        CURL *curl = curl_easy_init();
        if (curl) {
            curl_common(curl);
            curl_easy_setopt(curl, CURLOPT_URL, url);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
            struct curl_slist *hdrs = NULL;
            if (loggedIn) {
                char h[1200]; snprintf(h, sizeof(h), "x-yt-token: %s", accessToken);
                hdrs = curl_slist_append(hdrs, h);
                curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
            }
            curl_easy_perform(curl);
            if (hdrs) curl_slist_free_all(hdrs);
            curl_easy_cleanup(curl);
        }
        if (m.data) { int n = parse_relay_videos(m.data); free(m.data); if (n) return true; }
    }
    if (!strcmp(browseId, "FEtrending") && load_piped("/trending?region=JP")) return true;
    videoCount = 0;
    return false;
}


// Piped JSON [{url:"/watch?v=ID",title,uploaderName,duration}]
static int parse_piped_videos(const char *json) {
    videoCount = 0; sel = 0; scrollTop = 0;
    const char *p = json;
    while (videoCount < MAX_VIDEOS && (p = strstr(p, "/watch?v=")) != NULL) {
        p += 9;
        Video *v = &videos[videoCount]; memset(v, 0, sizeof(*v));
        int n = 0;
        while (p[n] && (isalnum((unsigned char)p[n]) || p[n] == '-' || p[n] == '_') && n < 20) n++;
        if (n < 6) continue;
        memcpy(v->id, p, n); v->id[n] = 0;
        bool dup = false;
        for (int i = 0; i < videoCount; i++) if (!strcmp(videos[i].id, v->id)) dup = true;
        if (dup) continue;
        const char *next = strstr(p, "/watch?v=");
        size_t span = next ? (size_t)(next - p) : strlen(p);
        if (span > 4000) span = 4000;
        char *obj = strndup(p, span);
        json_get_str(obj, "title", v->title, sizeof(v->title));
        json_get_str(obj, "uploaderName", v->author, sizeof(v->author));
        long dur = json_get_long(obj, "duration", 0);
        if (dur > 0) snprintf(v->length, sizeof(v->length), "%ld:%02ld", dur / 60, dur % 60);
        free(obj);
        if (v->title[0]) videoCount++;
    }
    return videoCount;
}
static bool load_piped(const char *path) {
    char url[1024];
    snprintf(url, sizeof(url), "https://api.piped.private.coffee%s", path);
    char *res = http_req(url, NULL, NULL, NULL, NULL);
    if (!res) return false;
    int n = parse_piped_videos(res);
    free(res);
    return n > 0;
}

// ---------- トークン保存 ----------
static void save_tokens(void) {
    mkdir("sdmc:/YouTube", 0777);
    FILE *f = fopen("sdmc:/YouTube/token.txt", "w");
    if (f) { fprintf(f, "%s\n%s\n", accessToken, refreshToken); fclose(f); }
}
static void load_tokens(void) {
    FILE *f = fopen("sdmc:/YouTube/token.txt", "r");
    if (!f) return;
    if (fgets(accessToken, sizeof(accessToken), f)) accessToken[strcspn(accessToken, "\r\n")] = 0;
    if (fgets(refreshToken, sizeof(refreshToken), f)) refreshToken[strcspn(refreshToken, "\r\n")] = 0;
    fclose(f);
    loggedIn = refreshToken[0] != 0;
    if (loggedIn) {
        char enc[1600]; url_encode(refreshToken, enc, sizeof(enc));
        char url[2000]; snprintf(url, sizeof(url), "%s/api/login/refresh?refresh_token=%s", RELAY, enc);
        char *res = http_req(url, NULL, NULL, NULL, NULL);
        if (res) {
            char tok[1024];
            if (json_get_str(res, "access_token", tok, sizeof(tok)) && tok[0]) {
                snprintf(accessToken, sizeof(accessToken), "%s", tok);
                save_tokens();
            }
            free(res);
        }
    }
}

// ---------- QRコード (PNG取得して描画) ----------
static u8 *qrPixels = NULL; static int qrW = 0, qrH = 0;
static bool load_qr_png(const char *data) {
    free(qrPixels); qrPixels = NULL; qrW = qrH = 0;
    char enc[1024]; url_encode(data, enc, sizeof(enc));
    char url[1600];
    snprintf(url, sizeof(url),
        "https://api.qrserver.com/v1/create-qr-code/?size=200x200&margin=0&data=%s", enc);
    // バイナリ取得 (http_reqは文字列前提だがNUL含みでもsizeは別途必要) -> 専用
    MemBuf m = {0};
    CURL *curl = curl_easy_init(); if (!curl) return false;
    curl_common(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK || !m.data || m.size < 100) { free(m.data); return false; }
    u8 *png = (u8 *)m.data; size_t pngSize = m.size;
    if (memcmp(png, "\x89PNG", 4)) { free(m.data); return false; }
    int w = 0, h = 0, bitDepth = 0, colorType = 0;
    u8 palette[256][3]; int palCount = 0;
    u8 *idat = NULL; size_t idatSize = 0, idatCap = 0;
    size_t pos = 8;
    while (pos + 12 <= pngSize) {
        u32 len = (png[pos] << 24) | (png[pos+1] << 16) | (png[pos+2] << 8) | png[pos+3];
        const char *type = (const char *)png + pos + 4;
        u8 *chunk = png + pos + 8;
        if (pos + 12 + len > pngSize) break;
        if (!memcmp(type, "IHDR", 4) && len >= 13) {
            w = (chunk[0] << 24) | (chunk[1] << 16) | (chunk[2] << 8) | chunk[3];
            h = (chunk[4] << 24) | (chunk[5] << 16) | (chunk[6] << 8) | chunk[7];
            bitDepth = chunk[8]; colorType = chunk[9];
        } else if (!memcmp(type, "PLTE", 4)) {
            palCount = len / 3; if (palCount > 256) palCount = 256;
            memcpy(palette, chunk, palCount * 3);
        } else if (!memcmp(type, "IDAT", 4)) {
            if (idatSize + len > idatCap) { idatCap = (idatSize + len) * 2; idat = realloc(idat, idatCap); }
            memcpy(idat + idatSize, chunk, len); idatSize += len;
        } else if (!memcmp(type, "IEND", 4)) break;
        pos += 12 + len;
    }
    if (!w || !h || w > 512 || h > 512 || !idat) { free(idat); free(m.data); return false; }
    int channels = (colorType == 2) ? 3 : (colorType == 6) ? 4 : (colorType == 4) ? 2 : 1;
    int rowBits = w * channels * bitDepth;
    int rowBytes = (rowBits + 7) / 8;
    size_t rawSize = (size_t)(rowBytes + 1) * h;
    u8 *raw = malloc(rawSize);
    uLongf outLen = rawSize;
    if (!raw || uncompress(raw, &outLen, idat, idatSize) != Z_OK) {
        free(raw); free(idat); free(m.data); return false;
    }
    free(idat);
    // フィルタ解除
    u8 *img = malloc((size_t)rowBytes * h);
    int bpp = (channels * bitDepth + 7) / 8; if (bpp < 1) bpp = 1;
    for (int y = 0; y < h; y++) {
        u8 *src = raw + (size_t)y * (rowBytes + 1);
        u8 *dst = img + (size_t)y * rowBytes;
        u8 *prev = y ? img + (size_t)(y - 1) * rowBytes : NULL;
        int filter = src[0]; src++;
        for (int x = 0; x < rowBytes; x++) {
            int a = (x >= bpp) ? dst[x - bpp] : 0;
            int b = prev ? prev[x] : 0;
            int c = (prev && x >= bpp) ? prev[x - bpp] : 0;
            int v = src[x];
            switch (filter) {
                case 1: v += a; break;
                case 2: v += b; break;
                case 3: v += (a + b) / 2; break;
                case 4: {
                    int p = a + b - c;
                    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                    v += (pa <= pb && pa <= pc) ? a : (pb <= pc) ? b : c;
                    break;
                }
            }
            dst[x] = v & 0xFF;
        }
    }
    free(raw);
    qrPixels = malloc((size_t)w * h); qrW = w; qrH = h;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int lum = 255;
            if (colorType == 3) { // palette
                int idx;
                if (bitDepth == 8) idx = img[y * rowBytes + x];
                else if (bitDepth == 1) idx = (img[y * rowBytes + x / 8] >> (7 - x % 8)) & 1;
                else if (bitDepth == 2) idx = (img[y * rowBytes + x / 4] >> (6 - 2 * (x % 4))) & 3;
                else idx = (img[y * rowBytes + x / 2] >> (4 - 4 * (x % 2))) & 15;
                if (idx < palCount) lum = palette[idx][0];
            } else if (colorType == 0) {
                if (bitDepth == 8) lum = img[y * rowBytes + x];
                else if (bitDepth == 1) lum = ((img[y * rowBytes + x / 8] >> (7 - x % 8)) & 1) ? 255 : 0;
                else lum = img[y * rowBytes + x * channels];
            } else {
                lum = img[(y * w + x) * channels];
            }
            qrPixels[y * w + x] = (lum < 128) ? 1 : 0;
        }
    }
    free(img); free(m.data);
    return true;
}
static void draw_qr_screen(const char *userCode, const char *msg) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG); C2D_SceneBegin(top);
    draw_text(10, 6, 0.6f, COL_TEXT, "Googleログイン");
    draw_text(10, 34, 0.48f, COL_GRAY, "スマホでQRを読むか google.com/device を開いて");
    draw_text(10, 54, 0.48f, COL_GRAY, "下のコードを入力してください");
    if (qrPixels) {
        int size = 150, ox = 20, oy = 80;
        C2D_DrawRectSolid(ox - 6, oy - 6, 0, size + 12, size + 12, COL_TEXT);
        float scale = (float)size / qrW;
        for (int y = 0; y < qrH; y++)
            for (int x = 0; x < qrW; x++)
                if (qrPixels[y * qrW + x])
                    C2D_DrawRectSolid(ox + x * scale, oy + y * scale, 0, scale + 0.6f, scale + 0.6f, C2D_Color32(0,0,0,255));
    }
    draw_text(200, 100, 0.9f, COL_TEXT, userCode);
    draw_text(200, 150, 0.48f, COL_GRAY, "google.com/device");
    C2D_TargetClear(bottom, COL_BG); C2D_SceneBegin(bottom);
    draw_text(10, 10, 0.5f, COL_TEXT, msg);
    draw_text(10, 44, 0.47f, COL_GRAY, "B:キャンセル");
    C3D_FrameEnd(0);
}
static bool do_login(void) {
    say("ログイン開始中...");
    char url[512]; snprintf(url, sizeof(url), "%s/api/login/start", RELAY);
    char *res = http_req(url, NULL, NULL, NULL, NULL);
    if (!res) { say("ログイン開始に失敗しました"); return false; }
    char deviceCode[512] = "", userCode[64] = "", verifyUrl[256] = "";
    json_get_str(res, "device_code", deviceCode, sizeof(deviceCode));
    json_get_str(res, "user_code", userCode, sizeof(userCode));
    json_get_str(res, "verification_url", verifyUrl, sizeof(verifyUrl));
    long interval = json_get_long(res, "interval", 5);
    free(res);
    if (!deviceCode[0]) { say("コード取得に失敗しました"); return false; }
    char qrData[512];
    snprintf(qrData, sizeof(qrData), "https://www.google.com/device?user_code=%s", userCode);
    load_qr_png(qrData);
    char enc[1600]; url_encode(deviceCode, enc, sizeof(enc));
    for (int waited = 0; waited < 1800; waited += (int)interval) {
        draw_qr_screen(userCode, "承認待ち... スマホで許可してください");
        for (int i = 0; i < interval * 60; i++) {
            hidScanInput();
            if (hidKeysDown() & KEY_B) { say("ログインをキャンセルしました"); return false; }
            if (!aptMainLoop()) return false;
            gspWaitForVBlank();
        }
        char pollUrl[2200];
        snprintf(pollUrl, sizeof(pollUrl), "%s/api/login/poll?device_code=%s", RELAY, enc);
        res = http_req(pollUrl, NULL, NULL, NULL, NULL);
        if (!res) continue;
        char tok[1024] = "", rtok[1024] = "", err[128] = "";
        json_get_str(res, "access_token", tok, sizeof(tok));
        json_get_str(res, "refresh_token", rtok, sizeof(rtok));
        json_get_str(res, "error", err, sizeof(err));
        free(res);
        if (tok[0]) {
            snprintf(accessToken, sizeof(accessToken), "%s", tok);
            if (rtok[0]) snprintf(refreshToken, sizeof(refreshToken), "%s", rtok);
            loggedIn = true;
            save_tokens();
            say("ログインしました");
            return true;
        }
        if (err[0] && strcmp(err, "authorization_pending") && strcmp(err, "slow_down")) {
            say("ログイン失敗: %s", err);
            return false;
        }
    }
    say("ログインがタイムアウトしました");
    return false;
}
static void do_logout(void) {
    accessToken[0] = refreshToken[0] = 0; loggedIn = false;
    remove("sdmc:/YouTube/token.txt");
    say("ログアウトしました");
}

// ---------- ダウンロード ----------
typedef struct { FILE *f; const char *title; u64 total, done; bool cancel; int tick; } DlCtx;
static size_t dl_write(void *ptr, size_t sz, size_t nm, void *ud) {
    DlCtx *d = ud;
    size_t n = fwrite(ptr, sz, nm, d->f);
    d->done += sz * nm;
    if (++d->tick % 16 == 0) {
        hidScanInput();
        if (hidKeysDown() & KEY_B) { d->cancel = true; return 0; }
        char buf[256];
        if (d->total) snprintf(buf, sizeof(buf), "ダウンロード中 %llu%% (%llu/%llu KB) B:中止",
            (unsigned long long)(d->done * 100 / d->total),
            (unsigned long long)(d->done / 1024), (unsigned long long)(d->total / 1024));
        else snprintf(buf, sizeof(buf), "ダウンロード中 %llu KB B:中止",
            (unsigned long long)(d->done / 1024));
        snprintf(statusLine, sizeof(statusLine), "%s", buf);
        draw_list();
    }
    return n;
}
static bool download_file(const char *url, const char *path, u64 total) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    DlCtx d = { .f = f, .total = total, .done = 0, .cancel = false, .tick = 0 };
    CURL *curl = curl_easy_init();
    if (!curl) { fclose(f); return false; }
    curl_common(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "com.google.android.apps.youtube.vr.oculus/1.65.10");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, dl_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &d);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);
    CURLcode rc = curl_easy_perform(curl);
    long code = 0; curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    fclose(f);
    if (rc != CURLE_OK || code >= 400) { remove(path); return false; }
    return true;
}

// ---------- フォーマット取得 ----------
typedef struct { int itag, w, h; char mime[96]; char url[4096]; u64 len; } Format;
static Format formats[MAX_FORMATS];
static int formatCount = 0;
static int parse_formats(const char *json) {
    formatCount = 0;
    const char *p = json;
    while (formatCount < MAX_FORMATS && (p = strstr(p, "\"itag\"")) != NULL) {
        const char *next = strstr(p + 6, "\"itag\"");
        size_t span = next ? (size_t)(next - p) : strlen(p);
        if (span > 6000) span = 6000;
        char *obj = strndup(p, span);
        Format *f = &formats[formatCount]; memset(f, 0, sizeof(*f));
        f->itag = (int)json_get_long(obj, "itag", 0);
        f->w = (int)json_get_long(obj, "width", 0);
        if (!f->w) f->w = (int)json_get_long(obj, "w", 0);
        f->h = (int)json_get_long(obj, "height", 0);
        if (!f->h) f->h = (int)json_get_long(obj, "h", 0);
        json_get_str(obj, "mimeType", f->mime, sizeof(f->mime));
        if (!f->mime[0]) json_get_str(obj, "mime", f->mime, sizeof(f->mime));
        json_get_str(obj, "url", f->url, sizeof(f->url));
        char lenStr[32] = "";
        json_get_str(obj, "contentLength", lenStr, sizeof(lenStr));
        if (!lenStr[0]) json_get_str(obj, "len", lenStr, sizeof(lenStr));
        f->len = strtoull(lenStr, NULL, 10);
        free(obj);
        if (f->itag && f->url[0]) formatCount++;
        p += 6;
    }
    return formatCount;
}
static Format *pick_format(bool video) {
    Format *best = NULL;
    for (int i = 0; i < formatCount; i++) {
        Format *f = &formats[i];
        if (video) {
            if (!strstr(f->mime, "video/mp4") || !strstr(f->mime, "avc1")) continue;
            if (f->h == 0 || f->h > 360) continue;
            if (!best || f->h > best->h) best = f;
        } else {
            if (!strstr(f->mime, "audio/webm") || !strstr(f->mime, "opus")) continue;
            if (!best || f->itag == 249) best = f; // 249=低ビットレート優先
            if (best->itag == 249) break;
        }
    }
    return best;
}

// ---------- MP4 (H.264) 解析 ----------
typedef struct { u64 offset; u32 size; u32 dur; } Sample;
typedef struct {
    Sample *samples; int count;
    u32 timescale; int width, height;
    u8 *sps; int spsLen; u8 *pps; int ppsLen;
    int nalLenSize;
} Mp4Video;
static u32 rd32(const u8 *p) { return (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static u64 rd64(const u8 *p) { return ((u64)rd32(p) << 32) | rd32(p + 4); }
// ボックス走査: type一致で中身ポインタと長さを返す
static bool find_box(const u8 *buf, size_t size, const char *type, const u8 **out, size_t *outSize) {
    size_t pos = 0;
    while (pos + 8 <= size) {
        u64 len = rd32(buf + pos);
        size_t hdr = 8;
        if (len == 1) { if (pos + 16 > size) break; len = rd64(buf + pos + 8); hdr = 16; }
        else if (len == 0) len = size - pos;
        if (len < hdr || pos + len > size + 0) { if (pos + len > size) len = size - pos; }
        if (!memcmp(buf + pos + 4, type, 4)) {
            *out = buf + pos + hdr; *outSize = (size_t)len - hdr;
            return true;
        }
        if (len == 0) break;
        pos += (size_t)len;
    }
    return false;
}
static bool parse_mp4(const char *path, Mp4Video *v) {
    memset(v, 0, sizeof(*v)); v->nalLenSize = 4;
    FILE *f = fopen(path, "rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); long fileSize = ftell(f); fseek(f, 0, SEEK_SET);
    // moovを探す
    u8 *moov = NULL; size_t moovSize = 0;
    long pos = 0;
    while (pos + 8 <= fileSize) {
        u8 hdr[16]; fseek(f, pos, SEEK_SET);
        if (fread(hdr, 1, 8, f) != 8) break;
        u64 len = rd32(hdr); size_t hdrLen = 8;
        if (len == 1) { if (fread(hdr + 8, 1, 8, f) != 8) break; len = rd64(hdr + 8); hdrLen = 16; }
        else if (len == 0) len = fileSize - pos;
        if (len < hdrLen) break;
        if (!memcmp(hdr + 4, "moov", 4)) {
            moovSize = (size_t)len - hdrLen;
            moov = malloc(moovSize);
            fseek(f, pos + hdrLen, SEEK_SET);
            if (fread(moov, 1, moovSize, f) != moovSize) { free(moov); moov = NULL; }
            break;
        }
        pos += (long)len;
    }
    fclose(f);
    if (!moov) return false;
    // avc1を含むtrakを探す
    const u8 *trak = NULL; size_t trakSize = 0; size_t scan = 0;
    bool found = false;
    while (scan < moovSize) {
        const u8 *t; size_t ts;
        if (!find_box(moov + scan, moovSize - scan, "trak", &t, &ts)) break;
        // avc1があるか (簡易検索)
        bool hasAvc = false;
        for (size_t i = 0; i + 4 <= ts; i++) if (!memcmp(t + i, "avc1", 4)) { hasAvc = true; break; }
        if (hasAvc) { trak = t; trakSize = ts; found = true; break; }
        scan = (t - moov) + ts;
    }
    if (!found) { free(moov); return false; }
    const u8 *mdia; size_t mdiaSize;
    if (!find_box(trak, trakSize, "mdia", &mdia, &mdiaSize)) { free(moov); return false; }
    const u8 *mdhd; size_t mdhdSize;
    if (find_box(mdia, mdiaSize, "mdhd", &mdhd, &mdhdSize) && mdhdSize >= 20) {
        int ver = mdhd[0];
        v->timescale = rd32(mdhd + (ver == 1 ? 20 : 12));
    }
    if (!v->timescale) v->timescale = 90000;
    const u8 *minf; size_t minfSize;
    if (!find_box(mdia, mdiaSize, "minf", &minf, &minfSize)) { free(moov); return false; }
    const u8 *stbl; size_t stblSize;
    if (!find_box(minf, minfSize, "stbl", &stbl, &stblSize)) { free(moov); return false; }
    // stsd -> avc1 -> avcC, 幅高さ
    const u8 *stsd; size_t stsdSize;
    if (find_box(stbl, stblSize, "stsd", &stsd, &stsdSize)) {
        const u8 *avc1; size_t avc1Size;
        // stsd: version/flags(4)+entry_count(4) の後にエントリ
        if (stsdSize > 8 && find_box(stsd + 8, stsdSize - 8, "avc1", &avc1, &avc1Size)) {
            if (avc1Size >= 36) {
                v->width = (avc1[24] << 8) | avc1[25];
                v->height = (avc1[26] << 8) | avc1[27];
            }
            const u8 *avcC; size_t avcCSize;
            if (avc1Size > 78 && find_box(avc1 + 78, avc1Size - 78, "avcC", &avcC, &avcCSize) && avcCSize >= 7) {
                v->nalLenSize = (avcC[4] & 3) + 1;
                int numSps = avcC[5] & 31;
                size_t p = 6;
                for (int i = 0; i < numSps && p + 2 <= avcCSize; i++) {
                    int len = (avcC[p] << 8) | avcC[p + 1]; p += 2;
                    if (i == 0 && p + len <= avcCSize) {
                        v->sps = malloc(len); memcpy(v->sps, avcC + p, len); v->spsLen = len;
                    }
                    p += len;
                }
                if (p < avcCSize) {
                    int numPps = avcC[p++];
                    for (int i = 0; i < numPps && p + 2 <= avcCSize; i++) {
                        int len = (avcC[p] << 8) | avcC[p + 1]; p += 2;
                        if (i == 0 && p + len <= avcCSize) {
                            v->pps = malloc(len); memcpy(v->pps, avcC + p, len); v->ppsLen = len;
                        }
                        p += len;
                    }
                }
            }
        }
    }
    // stsz
    const u8 *stsz; size_t stszSize;
    if (!find_box(stbl, stblSize, "stsz", &stsz, &stszSize) || stszSize < 12) { free(moov); return false; }
    u32 sampleSize = rd32(stsz + 4);
    int count = rd32(stsz + 8);
    if (count <= 0 || count > 2000000) { free(moov); return false; }
    v->samples = calloc(count, sizeof(Sample)); v->count = count;
    for (int i = 0; i < count; i++)
        v->samples[i].size = sampleSize ? sampleSize : rd32(stsz + 12 + i * 4);
    // stts
    const u8 *stts; size_t sttsSize;
    if (find_box(stbl, stblSize, "stts", &stts, &sttsSize) && sttsSize >= 8) {
        int entries = rd32(stts + 4); int idx = 0;
        for (int e = 0; e < entries && 8 + e * 8 + 8 <= (int)sttsSize; e++) {
            int n = rd32(stts + 8 + e * 8); u32 dur = rd32(stts + 12 + e * 8);
            for (int i = 0; i < n && idx < count; i++) v->samples[idx++].dur = dur;
        }
    }
    for (int i = 0; i < count; i++) if (!v->samples[i].dur) v->samples[i].dur = v->timescale / 30;
    // stco/co64 + stsc -> オフセット
    const u8 *stco; size_t stcoSize; bool is64 = false;
    if (!find_box(stbl, stblSize, "stco", &stco, &stcoSize)) {
        if (!find_box(stbl, stblSize, "co64", &stco, &stcoSize)) { free(moov); return false; }
        is64 = true;
    }
    int chunkCount = rd32(stco + 4);
    const u8 *stsc; size_t stscSize;
    if (!find_box(stbl, stblSize, "stsc", &stsc, &stscSize)) { free(moov); return false; }
    int stscEntries = rd32(stsc + 4);
    int sampleIdx = 0;
    for (int chunk = 1; chunk <= chunkCount && sampleIdx < count; chunk++) {
        int perChunk = 1;
        for (int e = 0; e < stscEntries; e++) {
            int first = rd32(stsc + 8 + e * 12);
            if (first <= chunk) perChunk = rd32(stsc + 12 + e * 12);
        }
        u64 offset = is64 ? rd64(stco + 8 + (chunk - 1) * 8) : rd32(stco + 8 + (chunk - 1) * 4);
        for (int i = 0; i < perChunk && sampleIdx < count; i++) {
            v->samples[sampleIdx].offset = offset;
            offset += v->samples[sampleIdx].size;
            sampleIdx++;
        }
    }
    free(moov);
    return v->sps && v->pps && v->width > 0;
}
static void free_mp4(Mp4Video *v) { free(v->samples); free(v->sps); free(v->pps); memset(v, 0, sizeof(*v)); }


// MP4音声トラック (mp4a/AAC)
typedef struct {
    Sample *samples; int count; u32 timescale;
    u8 asc[64]; int ascLen;
} Mp4Audio;
static bool parse_mp4_audio(const char *path, Mp4Audio *a) {
    memset(a, 0, sizeof(*a));
    FILE *f = fopen(path, "rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); long fileSize = ftell(f);
    u8 *moov = NULL; size_t moovSize = 0; long pos = 0;
    while (pos + 8 <= fileSize) {
        u8 hdr[16]; fseek(f, pos, SEEK_SET);
        if (fread(hdr, 1, 8, f) != 8) break;
        u64 len = rd32(hdr); size_t hdrLen = 8;
        if (len == 1) { if (fread(hdr + 8, 1, 8, f) != 8) break; len = rd64(hdr + 8); hdrLen = 16; }
        else if (len == 0) len = fileSize - pos;
        if (len < hdrLen) break;
        if (!memcmp(hdr + 4, "moov", 4)) {
            moovSize = (size_t)len - hdrLen;
            moov = malloc(moovSize);
            fseek(f, pos + hdrLen, SEEK_SET);
            if (fread(moov, 1, moovSize, f) != moovSize) { free(moov); moov = NULL; }
            break;
        }
        pos += (long)len;
    }
    fclose(f);
    if (!moov) return false;
    const u8 *trak = NULL; size_t trakSize = 0, scan = 0; bool found = false;
    while (scan < moovSize) {
        const u8 *t; size_t ts;
        if (!find_box(moov + scan, moovSize - scan, "trak", &t, &ts)) break;
        bool has = false;
        for (size_t i = 0; i + 4 <= ts; i++) if (!memcmp(t + i, "mp4a", 4)) { has = true; break; }
        if (has) { trak = t; trakSize = ts; found = true; break; }
        scan = (t - moov) + ts;
    }
    if (!found) { free(moov); return false; }
    const u8 *mdia, *minf, *stbl; size_t mdiaSize, minfSize, stblSize;
    if (!find_box(trak, trakSize, "mdia", &mdia, &mdiaSize)) { free(moov); return false; }
    const u8 *mdhd; size_t mdhdSize;
    if (find_box(mdia, mdiaSize, "mdhd", &mdhd, &mdhdSize) && mdhdSize >= 20)
        a->timescale = rd32(mdhd + (mdhd[0] == 1 ? 20 : 12));
    if (!a->timescale) a->timescale = 44100;
    if (!find_box(mdia, mdiaSize, "minf", &minf, &minfSize) ||
        !find_box(minf, minfSize, "stbl", &stbl, &stblSize)) { free(moov); return false; }
    // esds から AudioSpecificConfig (tag 0x05)
    for (size_t i = 0; i + 4 < stblSize; i++) {
        if (!memcmp(stbl + i, "esds", 4)) {
            const u8 *e = stbl + i + 4; size_t remain = stblSize - i - 4;
            for (size_t j = 0; j + 2 < remain && j < 200; j++) {
                if (e[j] == 0x05) {
                    int len = e[j + 1];
                    if (len > 0 && len <= 64 && j + 2 + len <= remain) {
                        memcpy(a->asc, e + j + 2, len); a->ascLen = len;
                    }
                    break;
                }
            }
            break;
        }
    }
    const u8 *stsz; size_t stszSize;
    if (!find_box(stbl, stblSize, "stsz", &stsz, &stszSize) || stszSize < 12) { free(moov); return false; }
    u32 sampleSize = rd32(stsz + 4);
    int count = rd32(stsz + 8);
    if (count <= 0 || count > 2000000) { free(moov); return false; }
    a->samples = calloc(count, sizeof(Sample)); a->count = count;
    for (int i = 0; i < count; i++)
        a->samples[i].size = sampleSize ? sampleSize : rd32(stsz + 12 + i * 4);
    const u8 *stts; size_t sttsSize;
    if (find_box(stbl, sttsSize ? stblSize : stblSize, "stts", &stts, &sttsSize) && sttsSize >= 8) {
        int entries = rd32(stts + 4), idx = 0;
        for (int e = 0; e < entries && 8 + e * 8 + 8 <= (int)sttsSize; e++) {
            int n = rd32(stts + 8 + e * 8); u32 dur = rd32(stts + 12 + e * 8);
            for (int i = 0; i < n && idx < count; i++) a->samples[idx++].dur = dur;
        }
    }
    for (int i = 0; i < count; i++) if (!a->samples[i].dur) a->samples[i].dur = 1024;
    const u8 *stco; size_t stcoSize; bool is64 = false;
    if (!find_box(stbl, stblSize, "stco", &stco, &stcoSize)) {
        if (!find_box(stbl, stblSize, "co64", &stco, &stcoSize)) { free(moov); return false; }
        is64 = true;
    }
    int chunkCount = rd32(stco + 4);
    const u8 *stsc; size_t stscSize;
    if (!find_box(stbl, stblSize, "stsc", &stsc, &stscSize)) { free(moov); return false; }
    int stscEntries = rd32(stsc + 4), sampleIdx = 0;
    for (int chunk = 1; chunk <= chunkCount && sampleIdx < count; chunk++) {
        int perChunk = 1;
        for (int e = 0; e < stscEntries; e++)
            if ((int)rd32(stsc + 8 + e * 12) <= chunk) perChunk = rd32(stsc + 12 + e * 12);
        u64 offset = is64 ? rd64(stco + 8 + (chunk - 1) * 8) : rd32(stco + 8 + (chunk - 1) * 4);
        for (int i = 0; i < perChunk && sampleIdx < count; i++) {
            a->samples[sampleIdx].offset = offset;
            offset += a->samples[sampleIdx].size;
            sampleIdx++;
        }
    }
    free(moov);
    return a->ascLen > 0;
}

// ---------- WebM (Opus) 解析 ----------
typedef struct { u64 offset; u32 size; s64 timeMs; } AudioPacket;
typedef struct { AudioPacket *pkts; int count, cap; } WebmAudio;
static int ebml_id_len(u8 b) { for (int i = 0; i < 8; i++) if (b & (0x80 >> i)) return i + 1; return 0; }
static bool ebml_read_id(FILE *f, u32 *id) {
    int c = fgetc(f); if (c == EOF) return false;
    int len = ebml_id_len(c); if (!len || len > 4) return false;
    u32 v = c;
    for (int i = 1; i < len; i++) { int d = fgetc(f); if (d == EOF) return false; v = (v << 8) | d; }
    *id = v; return true;
}
static bool ebml_read_size(FILE *f, u64 *size, bool *unknown) {
    int c = fgetc(f); if (c == EOF) return false;
    int len = ebml_id_len(c); if (!len || len > 8) return false;
    u64 v = c & (0xFF >> len);
    bool allOnes = (v == (u64)(0xFF >> len));
    for (int i = 1; i < len; i++) {
        int d = fgetc(f); if (d == EOF) return false;
        v = (v << 8) | d;
        if (d != 0xFF) allOnes = false;
    }
    *unknown = allOnes;
    *size = v;
    return true;
}
static void webm_walk(FILE *f, u64 end, s64 clusterTime, WebmAudio *a, int depth) {
    if (depth > 6) return;
    while ((u64)ftell(f) < end) {
        u32 id; u64 size; bool unknown;
        if (!ebml_read_id(f, &id)) return;
        if (!ebml_read_size(f, &size, &unknown)) return;
        u64 dataStart = ftell(f);
        u64 elemEnd = unknown ? end : dataStart + size;
        if (elemEnd > end && !unknown) elemEnd = end;
        if (id == 0x18538067 || id == 0x1F43B675) { // Segment / Cluster
            webm_walk(f, elemEnd, id == 0x1F43B675 ? 0 : clusterTime, a, depth + 1);
            // Cluster内のTimestampは子走査で反映されないため、下の単純走査で補う
        } else if (id == 0xE7) { // Cluster Timestamp
            u64 v = 0;
            for (u64 i = 0; i < size && i < 8; i++) { int c = fgetc(f); if (c == EOF) break; v = (v << 8) | c; }
            clusterTime = v;
            // 同じClusterの残りをこの時刻で走査
            webm_walk(f, end, clusterTime, a, depth);
            return;
        } else if (id == 0xA3) { // SimpleBlock
            int c = fgetc(f);
            if (c != EOF) {
                int trackLen = ebml_id_len(c);
                int track = c & (0xFF >> trackLen);
                for (int i = 1; i < trackLen; i++) { int d = fgetc(f); track = (track << 8) | (d == EOF ? 0 : d); }
                int hi = fgetc(f), lo = fgetc(f), flags = fgetc(f);
                s16 rel = (s16)((hi << 8) | lo);
                (void)flags;
                u64 hdr = trackLen + 3;
                if (track == 1 && size > hdr) {
                    if (a->count >= a->cap) {
                        a->cap = a->cap ? a->cap * 2 : 4096;
                        a->pkts = realloc(a->pkts, a->cap * sizeof(AudioPacket));
                    }
                    a->pkts[a->count].offset = dataStart + hdr;
                    a->pkts[a->count].size = (u32)(size - hdr);
                    a->pkts[a->count].timeMs = clusterTime + rel;
                    a->count++;
                }
            }
            fseek(f, elemEnd, SEEK_SET);
        } else {
            fseek(f, elemEnd, SEEK_SET);
        }
        if ((u64)ftell(f) < elemEnd) fseek(f, elemEnd, SEEK_SET);
    }
}
static bool parse_webm(const char *path, WebmAudio *a) {
    memset(a, 0, sizeof(*a));
    FILE *f = fopen(path, "rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); u64 size = ftell(f); fseek(f, 0, SEEK_SET);
    webm_walk(f, size, 0, a, 0);
    fclose(f);
    return a->count > 0;
}

// ---------- 再生 ----------
static void init_ui(void) {
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE); C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(16384);
}
static void exit_ui(void) {
    C2D_TextBufDelete(textBuf); C2D_FontFree(font);
    C2D_Fini(); C3D_Fini();
}
#define AUDIO_BUFS 4
#define AUDIO_FRAMES 1024
static bool play_video(const char *videoPath, const char *audioPath, const char *title) {
    Mp4Video v; WebmAudio a; Mp4Audio ma;
    if (!parse_mp4(videoPath, &v)) { say("動画の解析に失敗しました"); return false; }
    bool aacMode = audioPath && strstr(audioPath, ".mp4") != NULL;
    bool hasAudio = audioPath && (aacMode ? parse_mp4_audio(audioPath, &ma)
                                           : parse_webm(audioPath, &a));
    FILE *vf = fopen(videoPath, "rb");
    FILE *af = hasAudio ? fopen(audioPath, "rb") : NULL;
    if (!vf) { free_mp4(&v); return false; }

    exit_ui();
    gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
    gfxSetDoubleBuffering(GFX_TOP, false);
    consoleInit(GFX_BOTTOM, NULL);
    printf("\x1b[2J\x1b[H%s\n\nA:一時停止/再開  B:戻る\n", title);

    bool mvdOk = R_SUCCEEDED(mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264,
                                         MVD_OUTPUT_RGB565, MVD_DEFAULT_WORKBUF_SIZE, NULL));
    int outW = 400;
    int outH = v.height * 400 / v.width;
    if (outH > 240) { outH = 240; outW = v.width * 240 / v.height; }
    outW &= ~15; outH &= ~15;
    if (outW < 16) outW = 16; if (outH < 16) outH = 16;
    void *outBuf = linearAlloc(outW * outH * 2 + 0x1000);
    void *inBuf = linearAlloc(1024 * 1024);
    MVDSTD_Config config;
    if (mvdOk && outBuf && inBuf)
        mvdstdGenerateDefaultConfig(&config, v.width, v.height, outW, outH,
                                    NULL, (u32 *)outBuf, NULL);
    else mvdOk = false;
    if (!mvdOk) printf("MVD初期化失敗 (New 3DS専用機能です)\n");

    // 音声 (AAC=FAAD2 / Opus=libopus)
    OpusDecoder *opus = NULL;
    NeAACDecHandle faad = NULL;
    unsigned long faadRate = 44100; unsigned char faadCh = 2;
    ndspWaveBuf waveBufs[AUDIO_BUFS];
    s16 *audioMem = NULL;
    bool audioOk = false;
    if (hasAudio && af && R_SUCCEEDED(ndspInit())) {
        bool decOk = false;
        if (aacMode) {
            faad = NeAACDecOpen();
            if (faad) {
                NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(faad);
                cfg->outputFormat = FAAD_FMT_16BIT;
                cfg->downMatrix = 1;
                NeAACDecSetConfiguration(faad, cfg);
                if (NeAACDecInit2(faad, ma.asc, ma.ascLen, &faadRate, &faadCh) >= 0)
                    decOk = true;
            }
        } else {
            int err = 0;
            opus = opus_decoder_create(48000, 2, &err);
            decOk = opus && !err;
            faadRate = 48000;
        }
        if (decOk) {
            audioMem = linearAlloc(AUDIO_BUFS * AUDIO_FRAMES * 2 * sizeof(s16));
            ndspSetOutputMode(NDSP_OUTPUT_STEREO);
            ndspChnReset(0);
            ndspChnSetInterp(0, NDSP_INTERP_POLYPHASE);
            ndspChnSetRate(0, (float)faadRate);
            ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
            float mix[12] = {0}; mix[0] = mix[1] = 1.0f;
            ndspChnSetMix(0, mix);
            memset(waveBufs, 0, sizeof(waveBufs));
            for (int i = 0; i < AUDIO_BUFS; i++) {
                waveBufs[i].data_vaddr = audioMem + i * AUDIO_FRAMES * 2;
                waveBufs[i].status = NDSP_WBUF_DONE;
            }
            audioOk = true;
        }
    }
    if (hasAudio && !audioOk) printf("音声初期化失敗 (dspfirm.cdc確認) 映像のみ再生\n");

    // SPS/PPS投入
    if (mvdOk) {
        u8 *p = inBuf;
        *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 1; memcpy(p, v.sps, v.spsLen); p += v.spsLen;
        *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 1; memcpy(p, v.pps, v.ppsLen); p += v.ppsLen;
        GSPGPU_FlushDataCache(inBuf, p - (u8 *)inBuf);
        mvdstdProcessVideoFrame(inBuf, p - (u8 *)inBuf, 0, NULL);
    }

    u64 startTick = svcGetSystemTick();
    u64 pauseAccum = 0, pauseStart = 0;
    bool paused = false, quit = false;
    int frame = 0, audioIdx = 0;
    double frameTime = 0; // 秒
    u8 *sampleBuf = malloc(1024 * 1024);
    while (aptMainLoop() && !quit && frame < v.count) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_B) break;
        if (down & KEY_A) {
            paused = !paused;
            if (paused) { pauseStart = svcGetSystemTick(); ndspChnSetPaused(0, true); }
            else { pauseAccum += svcGetSystemTick() - pauseStart; ndspChnSetPaused(0, false); }
            printf("\r%s          ", paused ? "一時停止中" : "再生中    ");
        }
        if (paused) { gspWaitForVBlank(); continue; }
        double now = (double)(svcGetSystemTick() - startTick - pauseAccum) / SYSCLOCK_ARM11;
        // 音声を先行投入
        if (audioOk) {
            for (int b = 0; b < AUDIO_BUFS; b++) {
                if (waveBufs[b].status != NDSP_WBUF_DONE) continue;
                int total = aacMode ? ma.count : a.count;
                if (audioIdx >= total) break;
                double pktTime;
                u64 pktOffset; u32 pktSize;
                if (aacMode) {
                    // 累積時間は概算: サンプル番号*1024/timescale
                    pktTime = (double)audioIdx * 1024.0 / ma.timescale;
                    pktOffset = ma.samples[audioIdx].offset;
                    pktSize = ma.samples[audioIdx].size;
                } else {
                    pktTime = a.pkts[audioIdx].timeMs / 1000.0;
                    pktOffset = a.pkts[audioIdx].offset;
                    pktSize = a.pkts[audioIdx].size;
                }
                if (pktTime > now + 0.5) break;
                u8 pkt[16384];
                if (pktSize > sizeof(pkt)) { audioIdx++; continue; }
                fseek(af, (long)pktOffset, SEEK_SET);
                if (fread(pkt, 1, pktSize, af) != pktSize) { audioIdx++; continue; }
                int decoded = 0;
                if (aacMode) {
                    NeAACDecFrameInfo info;
                    void *out = NeAACDecDecode(faad, &info, pkt, pktSize);
                    audioIdx++;
                    if (!out || info.error || info.samples == 0) continue;
                    int frames = info.samples / (info.channels ? info.channels : 2);
                    if (frames > AUDIO_FRAMES) frames = AUDIO_FRAMES;
                    s16 *dst = waveBufs[b].data_vaddr;
                    s16 *src = out;
                    if (info.channels == 1) {
                        for (int i = 0; i < frames; i++) { dst[i*2] = src[i]; dst[i*2+1] = src[i]; }
                    } else {
                        memcpy(dst, src, frames * 2 * sizeof(s16));
                    }
                    decoded = frames;
                } else {
                    decoded = opus_decode(opus, pkt, pktSize,
                        (opus_int16 *)waveBufs[b].data_vaddr, AUDIO_FRAMES, 0);
                    audioIdx++;
                    if (decoded <= 0) continue;
                }
                waveBufs[b].nsamples = decoded;
                DSP_FlushDataCache(waveBufs[b].data_vaddr, decoded * 2 * sizeof(s16));
                ndspChnWaveBufAdd(0, &waveBufs[b]);
            }
        }
        if (now < frameTime) { gspWaitForVBlank(); continue; }
        // フレーム取得・デコード
        Sample *s = &v.samples[frame];
        frameTime += (double)s->dur / v.timescale;
        frame++;
        if (!mvdOk || s->size > 900 * 1024) continue;
        fseek(vf, (long)s->offset, SEEK_SET);
        if (fread(sampleBuf, 1, s->size, vf) != s->size) continue;
        // length-prefixed -> AnnexB
        u8 *p = inBuf; size_t pos = 0;
        while (pos + v.nalLenSize <= s->size) {
            u32 nalLen = 0;
            for (int i = 0; i < v.nalLenSize; i++) nalLen = (nalLen << 8) | sampleBuf[pos + i];
            pos += v.nalLenSize;
            if (nalLen == 0 || pos + nalLen > s->size) break;
            if ((size_t)(p - (u8 *)inBuf) + 4 + nalLen > 1024 * 1024) break;
            *p++ = 0; *p++ = 0; *p++ = 0; *p++ = 1;
            memcpy(p, sampleBuf + pos, nalLen); p += nalLen;
            pos += nalLen;
        }
        GSPGPU_FlushDataCache(inBuf, p - (u8 *)inBuf);
        Result r = mvdstdProcessVideoFrame(inBuf, p - (u8 *)inBuf, 0, NULL);
        if (r == MVD_STATUS_FRAMEREADY || r == MVD_STATUS_OK) {
            if (R_SUCCEEDED(mvdstdRenderVideoFrame(&config, true))) {
                GSPGPU_InvalidateDataCache(outBuf, outW * outH * 2);
                u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
                int ox = (400 - outW) / 2, oy = (240 - outH) / 2;
                const u16 *src = outBuf;
                for (int x = 0; x < outW; x++)
                    for (int y = 0; y < outH; y++)
                        fb[(ox + x) * 240 + (239 - (oy + y))] = src[y * outW + x];
                gfxFlushBuffers();
                gfxSwapBuffers();
            }
        }
        if (frame % 30 == 0) {
            double total = 0;
            printf("\r%d:%02d / フレーム %d/%d   ", (int)now / 60, (int)now % 60, frame, v.count);
            (void)total;
        }
    }
    free(sampleBuf);
    if (audioOk) { ndspChnReset(0); ndspExit(); }
    if (opus) opus_decoder_destroy(opus);
    if (faad) NeAACDecClose(faad);
    if (audioMem) linearFree(audioMem);
    if (mvdOk) mvdstdExit();
    if (outBuf) linearFree(outBuf);
    if (inBuf) linearFree(inBuf);
    fclose(vf); if (af) fclose(af);
    free_mp4(&v); free(a.pkts); free(ma.samples);
    gfxSetScreenFormat(GFX_TOP, GSP_BGR8_OES);
    gfxSetDoubleBuffering(GFX_TOP, true);
    init_ui();
    return true;
}
static bool play_selected(void) {
    if (!videoCount) return false;
    Video *v = &videos[sel];
    say("再生情報を取得中...");
    mkdir("sdmc:/YouTube", 0777);
    mkdir("sdmc:/YouTube/cache", 0777);
    char videoPath[256], audioPath[256];
    snprintf(videoPath, sizeof(videoPath), "sdmc:/YouTube/cache/%s.mp4", v->id);
    snprintf(audioPath, sizeof(audioPath), "sdmc:/YouTube/cache/%s.webm", v->id);
    char title[256]; snprintf(title, sizeof(title), "%s", v->title);
    struct stat st;
    // 1) Piped経由 itag18 (映像+AAC音声入りMP4、全編ダウンロード可)
    {
        char url[512];
        snprintf(url, sizeof(url), "https://api.piped.private.coffee/streams/%s", v->id);
        char *res = http_req(url, NULL, NULL, NULL, NULL);
        if (res) {
            // itag 18 の url を探す
            const char *p = res; char streamUrl[4096] = "";
            while ((p = strstr(p, "\"itag\"")) != NULL) {
                long itag = json_get_long(p, "itag", 0);
                if (itag == 18) { json_get_str(p, "url", streamUrl, sizeof(streamUrl)); break; }
                p += 6;
            }
            free(res);
            if (streamUrl[0]) {
                bool needDl = stat(videoPath, &st) != 0 || st.st_size < 1024 * 1024;
                if (needDl) {
                    say("ダウンロード中 (360p)...");
                    if (!download_file(streamUrl, videoPath, 0)) {
                        say("ダウンロード失敗、別経路を試します");
                        goto adaptive;
                    }
                }
                bool ok = play_video(videoPath, videoPath, title);
                say(ok ? "再生終了" : "再生失敗");
                return ok;
            }
        }
    }
adaptive:
    // 2) Innertube/中継 adaptive (avc映像 + opus音声)
    formatCount = 0;
    {
        char body[256]; snprintf(body, sizeof(body), "\"videoId\":\"%s\"", v->id);
        char *res = innertube("player", body, "ANDROID_VR", "1.65.10",
            "com.google.android.apps.youtube.vr.oculus/1.65.10 (Linux; U; Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip", NULL);
        if (res) { parse_formats(res); free(res); }
        if (!pick_format(true)) {
            char url[512]; snprintf(url, sizeof(url), "%s/api/video?id=%s", RELAY, v->id);
            res = http_req(url, NULL, NULL, NULL, NULL);
            if (res) { parse_formats(res); free(res); }
        }
    }
    {
        Format *vf = pick_format(true);
        Format *af = pick_format(false);
        if (!vf) { say("再生できる形式がありません"); return false; }
        char vpath2[256];
        snprintf(vpath2, sizeof(vpath2), "sdmc:/YouTube/cache/%s-v.mp4", v->id);
        if (stat(vpath2, &st) != 0 || (vf->len && (u64)st.st_size != vf->len)) {
            say("映像をダウンロード中 (%dp)...", vf->h);
            if (!download_file(vf->url, vpath2, vf->len)) {
                say("映像ダウンロード失敗"); return false;
            }
        }
        bool hasAudio = false;
        if (af) {
            if (stat(audioPath, &st) != 0 || (af->len && (u64)st.st_size != af->len)) {
                say("音声をダウンロード中...");
                hasAudio = download_file(af->url, audioPath, af->len);
            } else hasAudio = true;
        }
        bool ok = play_video(vpath2, hasAudio ? audioPath : NULL, title);
        say(ok ? "再生終了" : "再生失敗");
        return ok;
    }
}

// ---------- メイン ----------
static bool input_text(const char *hint, char *out, size_t outsz) {
    SwkbdState sw; swkbdInit(&sw, SWKBD_TYPE_NORMAL, 2, 256);
    swkbdSetHintText(&sw, hint);
    swkbdSetButton(&sw, SWKBD_BUTTON_LEFT, "キャンセル", false);
    swkbdSetButton(&sw, SWKBD_BUTTON_RIGHT, "検索", true);
    char buf[512] = "";
    SwkbdButton b = swkbdInputText(&sw, buf, sizeof(buf));
    if (b != SWKBD_BUTTON_RIGHT || !buf[0]) return false;
    snprintf(out, outsz, "%s", buf);
    return true;
}
int main(void) {
    gfxInitDefault();
    init_ui();
    socInit((u32 *)memalign(0x1000, 0x100000), 0x100000);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    mkdir("sdmc:/YouTube", 0777);
    say("読み込み中...");
    load_tokens();
    snprintf(listTitle, sizeof(listTitle), "急上昇");
    if (!load_browse("FEtrending", "/api/trending"))
        say("取得失敗。Yで検索してください");
    else
        say(loggedIn ? "ログイン中" : "Xでログインできます");
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_START) break;
        if (down & KEY_DDOWN && sel < videoCount - 1) {
            sel++; if (sel >= scrollTop + 7) scrollTop = sel - 6;
        }
        if (down & KEY_DUP && sel > 0) {
            sel--; if (sel < scrollTop) scrollTop = sel;
        }
        if (down & KEY_A) play_selected();
        if (down & KEY_Y) {
            char q[256];
            if (input_text("検索キーワード", q, sizeof(q))) {
                snprintf(listTitle, sizeof(listTitle), "検索: %s", q);
                say("検索中...");
                if (!load_search(q)) say("検索結果がありません");
                else statusLine[0] = 0;
            }
        }
        if (down & KEY_R) {
            snprintf(listTitle, sizeof(listTitle), "急上昇");
            say("読み込み中...");
            if (!load_browse("FEtrending", "/api/trending")) say("取得失敗");
            else statusLine[0] = 0;
        }
        if (down & KEY_SELECT) {
            snprintf(listTitle, sizeof(listTitle), "ホーム");
            say("読み込み中...");
            if (!load_browse("FEwhat_to_watch", "/api/home")) say("取得失敗");
            else statusLine[0] = 0;
        }
        if (down & KEY_L) {
            if (!loggedIn) say("先にXでログインしてください");
            else {
                snprintf(listTitle, sizeof(listTitle), "登録チャンネル");
                say("読み込み中...");
                if (!load_browse("FEsubscriptions", "/api/subs")) say("取得失敗");
                else statusLine[0] = 0;
            }
        }
        if (down & KEY_X) {
            if (loggedIn) do_logout();
            else do_login();
        }
        draw_list();
    }
    curl_global_cleanup(); socExit();
    exit_ui(); gfxExit();
    return 0;
}
