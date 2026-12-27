// Roblox (3DS用クライアント) v1.0.0 for Luma+
// iPad版RobloxのUI(ホーム/発見のタイルグリッド+下部ナビ)と
// Joy-Con操作(スティック/Dパッドでフォーカス移動、A決定、B戻る、
// L/Rでタブ切替)を基準にした閲覧専用クライアント。
// Roblox公式エンジンは3DSでは動作しないためゲーム自体は遊べない。
// ログインも安全な方式(公式デバイスコード等)がRobloxに無いため未実装で、
// パスワード/Cookieは一切入力・保存しない。公開APIのみ使用。
// 下画面: 検索時はシステムキーボード、それ以外はナビ+退出メニュー。
// 描画は表示中タイルのみ・文字列は事前整形し30fps以上を目標にする。
// ライセンス: GPL-3.0-or-later
#define _GNU_SOURCE
#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <ctype.h>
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
#define MAX_CATS 10
#define MAX_GAMES 48
#define MAX_USERS 25
#define COLS 4
#define ROWS_VISIBLE 3

typedef struct {
    long long universeId, rootPlaceId, playing, up, down;
    char name[128];
    char creator[64];
} Game;
typedef struct { char name[64]; Game games[MAX_GAMES]; int count; } Category;
typedef struct {
    long long id; int verified;
    char name[64], display[64];
} User;

static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;
static Category cats[MAX_CATS]; static int catCount = 0, catIdx = 0;
static Game searchGames[MAX_GAMES]; static int searchCount = 0;
static char searchQuery[128] = "";
static User users[MAX_USERS]; static int userCount = 0;
static char userQuery[128] = "";
static char myName[64] = "";          // ユーザー名のみ(ログインではない)
static int tab = 0;                   // 0ホーム 1発見 2検索 3ユーザー
static int screen = 0;                // 0一覧 1ゲーム詳細 2プロフィール 3案内
static int sel = 0, scrollRow = 0;
static char statusLine[256] = "";
static bool netReady = false, netFailed = false;
static u32 *socBuffer = NULL;
static char sessionId[64] = "00000000-0000-4000-8000-000000000001";

// ゲーム詳細
static Game detailGame;
static char detailDesc[4096] = "", detailCreator[128] = "", detailGenre[64] = "";
static char detailCreated[32] = "", detailUpdated[32] = "";
static long long detailVisits = 0, detailFav = 0; static int detailMax = 0, detailScroll = 0;
static char descLines[96][160]; static int descLineCount = 0;
// プロフィール
static User profUser;
static char profCreated[32] = "";
static long long profFriends = -1, profFollowers = -1, profFollowing = -1;
static int profBanned = 0;

#define COL_BG     C2D_Color32(0x19,0x1B,0x1E,0xFF)
#define COL_PANEL  C2D_Color32(0x23,0x26,0x2B,0xFF)
#define COL_TILE   C2D_Color32(0x2B,0x2F,0x36,0xFF)
#define COL_TEXT   C2D_Color32(0xFF,0xFF,0xFF,0xFF)
#define COL_GRAY   C2D_Color32(0xB8,0xBE,0xC6,0xFF)
#define COL_DIM    C2D_Color32(0x7A,0x81,0x8C,0xFF)
#define COL_ACCENT C2D_Color32(0x00,0xA2,0xFF,0xFF)
#define COL_GREEN  C2D_Color32(0x02,0xB7,0x57,0xFF)
#define COL_RED    C2D_Color32(0xE2,0x23,0x1A,0xFF)

static void draw_text(float x, float y, float s, u32 c, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text t; C2D_TextFontParse(&t, font, textBuf, str);
    C2D_TextOptimize(&t); C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, s, s, c);
}
// UTF-8の表示幅(全角=2)で切り詰めた文字列をoutへ
static void trunc_width(const char *in, int width, char *out, size_t outsz) {
    size_t o = 0; int w = 0; const unsigned char *p = (const unsigned char *)in;
    while (*p) {
        int len = (*p < 0x80) ? 1 : (*p < 0xE0) ? 2 : (*p < 0xF0) ? 3 : 4;
        int cw = (len == 1) ? 1 : 2;
        if (w + cw > width) break;
        if (o + len + 1 >= outsz) break;
        memcpy(out + o, p, len); o += len; w += cw; p += len;
    }
    out[o] = 0;
}
static void fmt_count(long long n, char *out, size_t sz) {
    if (n < 0) snprintf(out, sz, "-");
    else if (n >= 100000000LL) snprintf(out, sz, "%.1f億", n / 100000000.0);
    else if (n >= 10000) snprintf(out, sz, "%.1f万", n / 10000.0);
    else snprintf(out, sz, "%lld", n);
}
static const char *TAB_NAMES[4] = {"ホーム", "発見", "検索", "ユーザー"};

static Game *cur_games(int *count) {
    if (tab == 2) { *count = searchCount; return searchGames; }
    if (catCount == 0) { *count = 0; return NULL; }
    int c = (tab == 0) ? 0 : catIdx;
    if (c >= catCount) c = catCount - 1;
    *count = cats[c].count; return cats[c].games;
}

static void draw_bottom(void) {
    C2D_TargetClear(bottom, COL_BG); C2D_SceneBegin(bottom);
    // iPad版の下部ナビ風メニュー(タッチ可)+退出
    for (int i = 0; i < 4; i++) {
        float x = 8 + i * 62;
        bool on = (tab == i && screen == 0);
        C2D_DrawRectSolid(x, 8, 0, 56, 44, on ? COL_PANEL : COL_BG);
        if (on) C2D_DrawRectSolid(x, 48, 0, 56, 4, COL_TEXT);
        draw_text(x + 6, 20, 0.5f, on ? COL_TEXT : COL_GRAY, TAB_NAMES[i]);
    }
    C2D_DrawRectSolid(262, 8, 0, 50, 44, COL_PANEL);
    draw_text(270, 20, 0.5f, COL_RED, "退出");
    char buf[256];
    if (myName[0]) snprintf(buf, sizeof(buf), "%s (ユーザー名のみ・未ログイン)", myName);
    else snprintf(buf, sizeof(buf), "ゲスト (未ログイン)");
    draw_text(10, 62, 0.46f, COL_GRAY, buf);
    draw_text(10, 86, 0.46f, COL_DIM, "スティック/十字:移動  A:決定  B:戻る");
    draw_text(10, 106, 0.46f, COL_DIM, "L/R:タブ  X:検索  Y:カテゴリ/設定");
    draw_text(10, 126, 0.46f, COL_DIM, "SELECT:ログインについて  START:退出");
    if (statusLine[0]) {
        char t[160]; trunc_width(statusLine, 52, t, sizeof(t));
        draw_text(10, 156, 0.48f, COL_ACCENT, t);
    }
    draw_text(10, 205, 0.42f, COL_DIM, "ゲームは遊べません(閲覧専用) v" VERSION);
}

static void draw_grid(void) {
    int count = 0; Game *games = cur_games(&count);
    char head[160], sub[160] = "";
    if (tab == 0) snprintf(head, sizeof(head), "ホーム");
    else if (tab == 1) snprintf(head, sizeof(head), "発見");
    else if (tab == 2) snprintf(head, sizeof(head), "検索");
    else snprintf(head, sizeof(head), "ユーザー");
    if (tab == 0 && catCount) snprintf(sub, sizeof(sub), "%s", cats[0].name);
    if (tab == 1 && catCount) snprintf(sub, sizeof(sub), "%s  (Y:切替 %d/%d)",
                                      cats[catIdx].name, catIdx + 1, catCount);
    if (tab == 2) snprintf(sub, sizeof(sub), searchQuery[0] ? "「%s」の結果 %d件" : "Xで検索キーボードを開く",
                           searchQuery, count);
    draw_text(12, 8, 0.68f, COL_TEXT, head);
    draw_text(110, 14, 0.46f, COL_GRAY, sub);
    if (tab == 3) { // ユーザー一覧(リスト)
        if (userCount == 0) {
            draw_text(12, 60, 0.52f, COL_GRAY, "X: ユーザー検索 (キーボード)");
            draw_text(12, 88, 0.52f, COL_GRAY, "Y: 自分のユーザー名を設定");
            draw_text(12, 116, 0.46f, COL_DIM, "ユーザー名だけではログインになりません");
            draw_text(12, 138, 0.46f, COL_DIM, "プロフィール表示にだけ使います");
            return;
        }
        int first = sel - 6; if (first < 0) first = 0;
        if (first + 7 > userCount) first = userCount > 7 ? userCount - 7 : 0;
        for (int i = first; i < userCount && i < first + 7; i++) {
            float y = 44 + (i - first) * 26;
            if (i == sel) C2D_DrawRectSolid(8, y - 3, 0, 384, 24, COL_PANEL);
            char line[192];
            snprintf(line, sizeof(line), "%s  @%s%s", users[i].display, users[i].name,
                     users[i].verified ? "  [認証済み]" : "");
            char t[160]; trunc_width(line, 56, t, sizeof(t));
            draw_text(16, y, 0.52f, i == sel ? COL_TEXT : COL_GRAY, t);
        }
        return;
    }
    if (count == 0) {
        draw_text(12, 60, 0.52f, COL_GRAY,
                  tab == 2 ? "まだ検索していません。Xを押してください" :
                             "読み込み中、または取得できませんでした");
        draw_text(12, 88, 0.46f, COL_DIM, "Rでタブ切替 / Xで検索できます");
        return;
    }
    // タイルグリッド(iPad版ホーム/発見風)。表示中の行だけ描く
    for (int r = 0; r < ROWS_VISIBLE; r++) {
        for (int c = 0; c < COLS; c++) {
            int i = (scrollRow + r) * COLS + c;
            if (i >= count) break;
            float x = 10 + c * 97, y = 40 + r * 66;
            bool on = (i == sel);
            if (on) C2D_DrawRectSolid(x - 3, y - 3, 0, 94, 64, COL_TEXT);
            C2D_DrawRectSolid(x, y, 0, 88, 58, COL_TILE);
            // タイル上部は色帯+頭文字(サムネイルの代わり、軽量)
            const u32 bands[6] = {
                C2D_Color32(0x00,0xA2,0xFF,0xFF), C2D_Color32(0x02,0xB7,0x57,0xFF),
                C2D_Color32(0xE2,0x23,0x1A,0xFF), C2D_Color32(0xF5,0xA6,0x23,0xFF),
                C2D_Color32(0x8B,0x5C,0xF6,0xFF), C2D_Color32(0x00,0xB8,0xA9,0xFF)};
            C2D_DrawRectSolid(x, y, 0, 88, 18, bands[(games[i].universeId & 0x7fffffff) % 6]);
            char pc[32], line[96];
            fmt_count(games[i].playing, pc, sizeof(pc));
            snprintf(line, sizeof(line), "プレイ中 %s", pc);
            draw_text(x + 5, y + 2, 0.42f, COL_TEXT, line);
            char name[96]; trunc_width(games[i].name, 15, name, sizeof(name));
            draw_text(x + 5, y + 21, 0.46f, COL_TEXT, name);
            // 名前の続き(2行目)
            const unsigned char *p = (const unsigned char *)games[i].name;
            int w = 0;
            while (*p && w < 15) {
                int len = (*p < 0x80) ? 1 : (*p < 0xE0) ? 2 : (*p < 0xF0) ? 3 : 4;
                w += (len == 1) ? 1 : 2; p += len;
            }
            if (*p) {
                char name2[96]; trunc_width((const char *)p, 15, name2, sizeof(name2));
                draw_text(x + 5, y + 38, 0.46f, COL_GRAY, name2);
            }
        }
    }
}

static void draw_detail(void) {
    char t[192];
    trunc_width(detailGame.name, 44, t, sizeof(t));
    draw_text(12, 8, 0.62f, COL_TEXT, t);
    char pc[32], vs[32], fv[32], line[256];
    fmt_count(detailGame.playing, pc, sizeof(pc));
    fmt_count(detailVisits, vs, sizeof(vs));
    fmt_count(detailFav, fv, sizeof(fv));
    snprintf(line, sizeof(line), "プレイ中 %s / 訪問 %s / お気に入り %s", pc, vs, fv);
    draw_text(12, 38, 0.5f, COL_GREEN, line);
    long long tot = detailGame.up + detailGame.down;
    int rate = tot > 0 ? (int)(detailGame.up * 100 / tot) : 0;
    snprintf(line, sizeof(line), "評価 %d%%  最大人数 %d  ジャンル %s",
             rate, detailMax, detailGenre[0] ? detailGenre : "-");
    draw_text(12, 60, 0.5f, COL_GRAY, line);
    snprintf(line, sizeof(line), "作者 %s", detailCreator[0] ? detailCreator : "-");
    trunc_width(line, 56, t, sizeof(t)); draw_text(12, 82, 0.5f, COL_GRAY, t);
    snprintf(line, sizeof(line), "作成 %s  更新 %s", detailCreated, detailUpdated);
    draw_text(12, 104, 0.46f, COL_DIM, line);
    // プレイボタン(押しても遊べないことを明示)
    C2D_DrawRectSolid(12, 126, 0, 180, 30, COL_GREEN);
    draw_text(28, 132, 0.55f, COL_TEXT, "プレイ (不可)");
    draw_text(204, 134, 0.44f, COL_DIM, "3DSでは実行できません");
    int first = detailScroll;
    for (int i = 0; i < 4 && first + i < descLineCount; i++)
        draw_text(12, 164 + i * 18, 0.46f, COL_GRAY, descLines[first + i]);
    if (descLineCount > 4)
        draw_text(360, 218, 0.42f, COL_DIM, "上下:説明");
}

static void draw_profile(void) {
    char t[192], line[256];
    snprintf(line, sizeof(line), "%s%s", profUser.display,
             profUser.verified ? "  [認証済み]" : "");
    trunc_width(line, 44, t, sizeof(t));
    draw_text(12, 10, 0.68f, COL_TEXT, t);
    snprintf(line, sizeof(line), "@%s  ID %lld", profUser.name, profUser.id);
    draw_text(12, 44, 0.52f, COL_GRAY, line);
    char a[32], b[32], c[32];
    fmt_count(profFriends, a, sizeof(a));
    fmt_count(profFollowers, b, sizeof(b));
    fmt_count(profFollowing, c, sizeof(c));
    snprintf(line, sizeof(line), "友達 %s / フォロワー %s / フォロー中 %s", a, b, c);
    draw_text(12, 76, 0.54f, COL_TEXT, line);
    snprintf(line, sizeof(line), "アカウント作成 %s%s", profCreated,
             profBanned ? "  (停止中)" : "");
    draw_text(12, 106, 0.5f, COL_GRAY, line);
    draw_text(12, 150, 0.46f, COL_DIM, "公開プロフィールのみ表示しています");
    draw_text(12, 172, 0.46f, COL_DIM, "ログイン状態ではありません");
}

static void draw_info(void) {
    draw_text(12, 10, 0.65f, COL_TEXT, "ログインとプレイについて");
    static const char *lines[] = {
        "・このアプリは閲覧専用です。ゲーム自体は",
        "  3DSの性能・公式エンジン不在のため遊べません。",
        "・Robloxには外部アプリ用の安全なログイン方式",
        "  (公式デバイスコード/OAuth)がありません。",
        "  パスワードやCookieを入力させる形は危険なため、",
        "  ログインは実装していません。",
        "・ユーザー名だけ設定すると、自分の公開",
        "  プロフィールをホームに表示できます",
        "  (ログインではありません)。",
        "・検索・人気一覧・詳細・プロフィールは",
        "  Roblox公開APIで取得しています。",
        "",
        "B: 戻る",
    };
    for (int i = 0; i < 13; i++)
        draw_text(12, 48 + i * 15, 0.48f, COL_GRAY, lines[i]);
}

static void draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG); C2D_SceneBegin(top);
    if (screen == 1) draw_detail();
    else if (screen == 2) draw_profile();
    else if (screen == 3) draw_info();
    else draw_grid();
    draw_bottom();
    C3D_FrameEnd(0);
}
static void say(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap); va_end(ap); draw();
}

// ---- ネットワーク ----
static bool ensure_net(void) {
    if (netReady) return true;
    if (netFailed) return false;
    socBuffer = (u32 *)memalign(0x1000, 0x100000);
    if (!socBuffer || R_FAILED(socInit(socBuffer, 0x100000))) { netFailed = true; return false; }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) { netFailed = true; return false; }
    netReady = true; return true;
}
typedef struct { char *data; size_t size, cap; } MemBuf;
static size_t mem_write(void *ptr, size_t sz, size_t nm, void *ud) {
    MemBuf *m = ud; size_t add = sz * nm;
    if (m->size + add > 2 * 1024 * 1024) return 0;
    if (m->size + add + 1 > m->cap) {
        size_t nc = (m->size + add + 1) * 2;
        char *nd = realloc(m->data, nc);
        if (!nd) return 0; m->data = nd; m->cap = nc;
    }
    memcpy(m->data + m->size, ptr, add); m->size += add; m->data[m->size] = 0;
    return add;
}
static char *http_get(const char *url) {
    if (!ensure_net()) return NULL;
    MemBuf m = {0};
    CURL *curl = curl_easy_init(); if (!curl) return NULL;
    struct curl_slist *hdr = NULL;
    hdr = curl_slist_append(hdr, "Accept: application/json");
    hdr = curl_slist_append(hdr, "Accept-Language: ja");
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Roblox3DS/" VERSION " (Nintendo 3DS)");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    FILE *ca = fopen("sdmc:/config/ssl/cacert.pem", "rb");
    if (ca) { fclose(ca); curl_easy_setopt(curl, CURLOPT_CAINFO, "sdmc:/config/ssl/cacert.pem"); }
    else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    CURLcode rc = curl_easy_perform(curl);
    long code = 0; curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(hdr); curl_easy_cleanup(curl);
    if (rc != CURLE_OK || code != 200 || !m.data) { free(m.data); return NULL; }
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

// ---- 最小JSON抽出 ----
static void utf8_put(char *out, size_t outsz, size_t *o, unsigned cp) {
    // 絵文字・記号は本体フォントに無いため落とす(豆腐回避)
    if (cp > 0xFFFF || (cp >= 0x2600 && cp <= 0x27BF) || cp == 0xFE0F || cp == 0x200D) return;
    char buf[4]; int n;
    if (cp < 0x80) { buf[0] = cp; n = 1; }
    else if (cp < 0x800) { buf[0] = 0xC0 | (cp >> 6); buf[1] = 0x80 | (cp & 63); n = 2; }
    else { buf[0] = 0xE0 | (cp >> 12); buf[1] = 0x80 | ((cp >> 6) & 63); buf[2] = 0x80 | (cp & 63); n = 3; }
    if (*o + n + 1 >= outsz) return;
    memcpy(out + *o, buf, n); *o += n;
}
// p は文字列値の開始('"')を指す。終端の次を返す
static const char *json_string(const char *p, char *out, size_t outsz) {
    size_t o = 0; out[0] = 0;
    if (!p || *p != '"') return p;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'u') {
                unsigned cp = (unsigned)strtoul(p + 1, NULL, 16); p += 5;
                if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = (unsigned)strtoul(p + 2, NULL, 16);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6;
                    }
                }
                utf8_put(out, outsz, &o, cp); continue;
            }
            char c = *p;
            if (c == 'n' || c == 'r' || c == 't') c = ' ';
            utf8_put(out, outsz, &o, (unsigned char)c); p++; continue;
        }
        // 生UTF-8: 絵文字・記号は落とす
        unsigned char c = *p;
        int len = (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
        unsigned cp = c & (len == 1 ? 0x7F : len == 2 ? 0x1F : len == 3 ? 0x0F : 0x07);
        for (int i = 1; i < len && p[i]; i++) cp = (cp << 6) | (p[i] & 63);
        utf8_put(out, outsz, &o, cp);
        p += len;
    }
    out[o] = 0;
    return *p == '"' ? p + 1 : p;
}
// [begin,end) 内で "key": の値を探す
static const char *json_find(const char *begin, const char *end, const char *key) {
    char pat[64]; snprintf(pat, sizeof(pat), "\"%s\":", key);
    size_t pl = strlen(pat);
    for (const char *p = begin; p + pl <= end; p++)
        if (!strncmp(p, pat, pl)) return p + pl;
    return NULL;
}
static long long json_ll(const char *begin, const char *end, const char *key, long long dflt) {
    const char *p = json_find(begin, end, key);
    if (!p) return dflt;
    while (*p == ' ') p++;
    if (!isdigit((unsigned char)*p) && *p != '-') return dflt;
    return strtoll(p, NULL, 10);
}
static void json_str(const char *begin, const char *end, const char *key,
                     char *out, size_t outsz) {
    out[0] = 0;
    const char *p = json_find(begin, end, key);
    if (!p) return;
    while (*p == ' ') p++;
    if (*p == '"') json_string(p, out, outsz);
}
// '{' に対応する '}' の次を返す(文字列内は無視)
static const char *obj_end(const char *p) {
    int depth = 0; bool inStr = false, esc = false;
    for (; *p; p++) {
        if (inStr) {
            if (esc) esc = false;
            else if (*p == '\\') esc = true;
            else if (*p == '"') inStr = false;
        } else if (*p == '"') inStr = true;
        else if (*p == '{') depth++;
        else if (*p == '}') { if (--depth == 0) return p + 1; }
    }
    return p;
}
static bool parse_game_obj(const char *b, const char *e, Game *g) {
    memset(g, 0, sizeof(*g));
    g->universeId = json_ll(b, e, "universeId", 0);
    if (!g->universeId) g->universeId = json_ll(b, e, "id", 0);
    g->rootPlaceId = json_ll(b, e, "rootPlaceId", 0);
    g->playing = json_ll(b, e, "playerCount", -1);
    if (g->playing < 0) g->playing = json_ll(b, e, "playing", 0);
    g->up = json_ll(b, e, "totalUpVotes", 0);
    g->down = json_ll(b, e, "totalDownVotes", 0);
    json_str(b, e, "name", g->name, sizeof(g->name));
    json_str(b, e, "creatorName", g->creator, sizeof(g->creator));
    return g->universeId != 0 && g->name[0];
}

// ---- 取得 ----
static bool fetch_explore(void) {
    say("人気ゲームを読み込み中...");
    char url[512];
    snprintf(url, sizeof(url),
        "https://apis.roblox.com/explore-api/v1/get-sorts?sessionId=%s&device=computer",
        sessionId);
    char *j = http_get(url);
    if (!j) { say("取得に失敗しました。通信を確認してください"); return false; }
    catCount = 0;
    const char *p = j, *jend = j + strlen(j);
    while (catCount < MAX_CATS) {
        const char *nm = json_find(p, jend, "sortDisplayName");
        if (!nm) break;
        while (*nm == ' ') nm++;
        char name[64] = "";
        const char *after = json_string(nm, name, sizeof(name));
        const char *nextSort = json_find(after, jend, "sortDisplayName");
        const char *gamesAt = json_find(after, nextSort ? nextSort : jend, "games");
        p = after;
        if (!gamesAt || !name[0]) continue;
        const char *q = strchr(gamesAt, '[');
        if (!q) continue;
        Category *cat = &cats[catCount];
        snprintf(cat->name, sizeof(cat->name), "%s", name);
        cat->count = 0;
        q++;
        while (*q && *q != ']' && cat->count < MAX_GAMES) {
            if (*q == '{') {
                const char *e = obj_end(q);
                Game g;
                if (parse_game_obj(q, e, &g)) cat->games[cat->count++] = g;
                q = e;
            } else q++;
        }
        if (cat->count > 0) catCount++;
        p = q;
    }
    free(j);
    if (catCount == 0) { say("ゲーム一覧を取得できませんでした"); return false; }
    say("%s など %dカテゴリ取得", cats[0].name, catCount);
    return true;
}
static bool fetch_search(const char *query) {
    say("「%s」を検索中...", query);
    char enc[384], url[1024];
    url_encode(query, enc, sizeof(enc));
    snprintf(url, sizeof(url),
        "https://apis.roblox.com/search-api/omni-search?searchQuery=%s&sessionId=%s&pageType=all",
        enc, sessionId);
    char *j = http_get(url);
    if (!j) { say("検索に失敗しました"); return false; }
    searchCount = 0;
    const char *p = j;
    while (searchCount < MAX_GAMES) {
        const char *u = json_find(p, j + strlen(j), "universeId");
        if (!u) break;
        // オブジェクト開始まで戻る
        const char *b = u;
        while (b > j && *b != '{') b--;
        const char *e = obj_end(b);
        Game g;
        if (parse_game_obj(b, e, &g)) {
            bool dup = false;
            for (int i = 0; i < searchCount; i++)
                if (searchGames[i].universeId == g.universeId) dup = true;
            if (!dup) searchGames[searchCount++] = g;
        }
        p = e;
    }
    free(j);
    snprintf(searchQuery, sizeof(searchQuery), "%s", query);
    say("検索結果 %d件", searchCount);
    return searchCount > 0;
}
static bool fetch_users(const char *query) {
    say("ユーザー「%s」を検索中...", query);
    char enc[384], url[1024];
    url_encode(query, enc, sizeof(enc));
    snprintf(url, sizeof(url),
        "https://users.roblox.com/v1/users/search?keyword=%s&limit=25", enc);
    char *j = http_get(url);
    if (!j) { say("ユーザー検索に失敗しました"); return false; }
    userCount = 0;
    const char *dataAt = json_find(j, j + strlen(j), "data");
    const char *p = dataAt ? strchr(dataAt, '[') : NULL;
    if (p) {
        p++;
        while (*p && *p != ']' && userCount < MAX_USERS) {
            if (*p == '{') {
                const char *e = obj_end(p);
                User *u = &users[userCount];
                memset(u, 0, sizeof(*u));
                u->id = json_ll(p, e, "id", 0);
                json_str(p, e, "name", u->name, sizeof(u->name));
                json_str(p, e, "displayName", u->display, sizeof(u->display));
                const char *v = json_find(p, e, "hasVerifiedBadge");
                u->verified = (v && strstr(v, "true") == v + strspn(v, " ")) ? 1 : 0;
                if (u->id && u->name[0]) {
                    if (!u->display[0]) snprintf(u->display, sizeof(u->display), "%s", u->name);
                    userCount++;
                }
                p = e;
            } else p++;
        }
    }
    free(j);
    snprintf(userQuery, sizeof(userQuery), "%s", query);
    say("ユーザー %d件", userCount);
    return userCount > 0;
}
static void wrap_desc(const char *s) {
    descLineCount = 0;
    while (*s && descLineCount < 96) {
        while (*s == ' ') s++;
        if (!*s) break;
        int w = 0; const unsigned char *p = (const unsigned char *)s;
        while (*p && w < 54) {
            int len = (*p < 0x80) ? 1 : (*p < 0xE0) ? 2 : (*p < 0xF0) ? 3 : 4;
            w += (len == 1) ? 1 : 2; p += len;
        }
        size_t n = (const char *)p - s;
        if (n >= sizeof(descLines[0])) n = sizeof(descLines[0]) - 1;
        memcpy(descLines[descLineCount], s, n);
        descLines[descLineCount][n] = 0;
        descLineCount++;
        s = (const char *)p;
    }
    if (descLineCount == 0) {
        snprintf(descLines[0], sizeof(descLines[0]), "(説明なし)");
        descLineCount = 1;
    }
}
static bool fetch_detail(Game *g) {
    say("詳細を読み込み中...");
    detailGame = *g; detailScroll = 0;
    detailDesc[0] = detailCreator[0] = detailGenre[0] = 0;
    detailCreated[0] = detailUpdated[0] = 0;
    detailVisits = detailFav = 0; detailMax = 0;
    char url[512];
    snprintf(url, sizeof(url), "https://games.roblox.com/v1/games?universeIds=%lld",
             g->universeId);
    char *j = http_get(url);
    if (!j) { say("詳細の取得に失敗しました"); return false; }
    const char *e = j + strlen(j);
    char name[128];
    json_str(j, e, "name", name, sizeof(name));
    if (name[0]) snprintf(detailGame.name, sizeof(detailGame.name), "%s", name);
    json_str(j, e, "description", detailDesc, sizeof(detailDesc));
    const char *cr = json_find(j, e, "creator");
    if (cr) {
        const char *cb = strchr(cr, '{');
        if (cb) json_str(cb, obj_end(cb), "name", detailCreator, sizeof(detailCreator));
    }
    json_str(j, e, "genre_l1", detailGenre, sizeof(detailGenre));
    char tmp[64];
    json_str(j, e, "created", tmp, sizeof(tmp));
    snprintf(detailCreated, sizeof(detailCreated), "%.10s", tmp);
    json_str(j, e, "updated", tmp, sizeof(tmp));
    snprintf(detailUpdated, sizeof(detailUpdated), "%.10s", tmp);
    detailGame.playing = json_ll(j, e, "playing", detailGame.playing);
    detailVisits = json_ll(j, e, "visits", 0);
    detailFav = json_ll(j, e, "favoritedCount", 0);
    detailMax = (int)json_ll(j, e, "maxPlayers", 0);
    free(j);
    wrap_desc(detailDesc);
    say("roblox.com/games/%lld", detailGame.rootPlaceId);
    return true;
}
static long long fetch_count(const char *url) {
    char *j = http_get(url);
    if (!j) return -1;
    long long v = json_ll(j, j + strlen(j), "count", -1);
    free(j); return v;
}
static bool fetch_profile(User *u) {
    say("プロフィールを読み込み中...");
    profUser = *u; profCreated[0] = 0; profBanned = 0;
    char url[512];
    snprintf(url, sizeof(url), "https://users.roblox.com/v1/users/%lld", u->id);
    char *j = http_get(url);
    if (!j) { say("プロフィールの取得に失敗しました"); return false; }
    const char *e = j + strlen(j);
    char tmp[64];
    json_str(j, e, "created", tmp, sizeof(tmp));
    snprintf(profCreated, sizeof(profCreated), "%.10s", tmp);
    json_str(j, e, "displayName", profUser.display, sizeof(profUser.display));
    const char *v = json_find(j, e, "isBanned");
    profBanned = (v && strstr(v, "true") == v + strspn(v, " ")) ? 1 : 0;
    free(j);
    snprintf(url, sizeof(url), "https://friends.roblox.com/v1/users/%lld/friends/count", u->id);
    profFriends = fetch_count(url);
    snprintf(url, sizeof(url), "https://friends.roblox.com/v1/users/%lld/followers/count", u->id);
    profFollowers = fetch_count(url);
    snprintf(url, sizeof(url), "https://friends.roblox.com/v1/users/%lld/followings/count", u->id);
    profFollowing = fetch_count(url);
    say("@%s のプロフィール", profUser.name);
    return true;
}

// ---- 入力・保存 ----
static bool input_text(const char *hint, char *out, size_t outsz) {
    // 下画面がシステムキーボードになる(検索時)
    SwkbdState sw; swkbdInit(&sw, SWKBD_TYPE_NORMAL, 2, 100);
    swkbdSetHintText(&sw, hint);
    swkbdSetButton(&sw, SWKBD_BUTTON_LEFT, "キャンセル", false);
    swkbdSetButton(&sw, SWKBD_BUTTON_RIGHT, "検索", true);
    char buf[256] = "";
    SwkbdButton b = swkbdInputText(&sw, buf, sizeof(buf));
    if (b != SWKBD_BUTTON_RIGHT || !buf[0]) return false;
    snprintf(out, outsz, "%s", buf); return true;
}
static void save_myname(void) {
    mkdir("sdmc:/Roblox", 0777);
    FILE *f = fopen("sdmc:/Roblox/username.txt", "w");
    if (f) { fprintf(f, "%s\n", myName); fclose(f); }
}
static void load_myname(void) {
    FILE *f = fopen("sdmc:/Roblox/username.txt", "r"); if (!f) return;
    if (fgets(myName, sizeof(myName), f)) myName[strcspn(myName, "\r\n")] = 0;
    fclose(f);
}
static void reset_sel(void) { sel = 0; scrollRow = 0; }
static void move_sel(int dx, int dy) {
    if (tab == 3) {
        sel += dy;
        if (sel < 0) sel = 0;
        if (sel >= userCount) sel = userCount > 0 ? userCount - 1 : 0;
        return;
    }
    int count = 0; cur_games(&count);
    if (count == 0) return;
    sel += dx + dy * COLS;
    if (sel < 0) sel = 0;
    if (sel >= count) sel = count - 1;
    int row = sel / COLS;
    if (row < scrollRow) scrollRow = row;
    if (row >= scrollRow + ROWS_VISIBLE) scrollRow = row - ROWS_VISIBLE + 1;
}
static void do_search(void) {
    char q[128];
    if (tab == 3) {
        if (input_text("ユーザー名を検索", q, sizeof(q))) {
            reset_sel(); fetch_users(q);
        }
    } else {
        if (input_text("ゲームを検索", q, sizeof(q))) {
            tab = 2; reset_sel(); fetch_search(q);
        }
    }
}

int main(void) {
    gfxInitDefault(); C3D_Init(C3D_DEFAULT_CMDBUF_SIZE); C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(32768);
    srand((unsigned)time(NULL));
    snprintf(sessionId, sizeof(sessionId), "%08x-0000-4000-8000-%012x",
             (unsigned)rand(), (unsigned)rand());
    load_myname();
    draw(); // 先に画面を出してから通信(固まって見えないように)
    fetch_explore();
    int holdFrames = 0;
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        if (down & KEY_START) break;
        // 下画面タッチ(ナビ+退出)
        if (down & KEY_TOUCH) {
            touchPosition tp; hidTouchRead(&tp);
            if (tp.py >= 8 && tp.py <= 52) {
                if (tp.px >= 262 && tp.px <= 312) break; // 退出
                for (int i = 0; i < 4; i++) {
                    float x = 8 + i * 62;
                    if (tp.px >= x && tp.px <= x + 56) {
                        tab = i; screen = 0; reset_sel();
                    }
                }
            }
        }
        // スティック/Dパッド移動(Joy-Con風、長押しリピート)
        int dx = 0, dy = 0;
        u32 dirKeys = KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT |
                      KEY_CPAD_UP | KEY_CPAD_DOWN | KEY_CPAD_LEFT | KEY_CPAD_RIGHT |
                      KEY_CSTICK_UP | KEY_CSTICK_DOWN;
        bool repeat = false;
        if (held & dirKeys) {
            holdFrames++;
            repeat = (down & dirKeys) || (holdFrames > 18 && holdFrames % 6 == 0);
        } else holdFrames = 0;
        if (repeat && screen == 0) {
            if (held & (KEY_DLEFT | KEY_CPAD_LEFT)) dx = -1;
            if (held & (KEY_DRIGHT | KEY_CPAD_RIGHT)) dx = 1;
            if (held & (KEY_DUP | KEY_CPAD_UP)) dy = -1;
            if (held & (KEY_DDOWN | KEY_CPAD_DOWN)) dy = 1;
            move_sel(dx, dy);
        }
        if (screen == 1 && repeat) { // 詳細の説明スクロール
            if (held & (KEY_DDOWN | KEY_CPAD_DOWN | KEY_CSTICK_DOWN))
                if (detailScroll < descLineCount - 4) detailScroll++;
            if (held & (KEY_DUP | KEY_CPAD_UP | KEY_CSTICK_UP))
                if (detailScroll > 0) detailScroll--;
        }
        if (down & (KEY_L | KEY_R)) { // Joy-ConのL/Rでタブ切替
            tab = (tab + ((down & KEY_R) ? 1 : 3)) % 4;
            screen = 0; reset_sel();
        }
        if (down & KEY_SELECT) screen = (screen == 3) ? 0 : 3;
        if (down & KEY_B) {
            if (screen != 0) screen = 0;
            else if (tab != 0) { tab = 0; reset_sel(); }
        }
        if (down & KEY_X && screen == 0) do_search();
        if (down & KEY_Y && screen == 0) {
            if (tab == 1 && catCount > 0) { // 発見: カテゴリ切替
                catIdx = (catIdx + 1) % catCount; reset_sel();
                say("%s", cats[catIdx].name);
            } else if (tab == 3) { // 自分のユーザー名を設定
                char q[64];
                if (input_text("自分のユーザー名(ログインではありません)", q, sizeof(q))) {
                    snprintf(myName, sizeof(myName), "%s", q);
                    save_myname();
                    fetch_users(q);
                    if (userCount > 0 && fetch_profile(&users[0])) screen = 2;
                }
            } else if (tab == 0) { // ホーム: 再読み込み
                fetch_explore(); reset_sel();
            }
        }
        if (down & KEY_A) {
            if (screen == 1) {
                say("3DSではゲームを実行できません(閲覧専用)");
            } else if (screen == 0 && tab == 3) {
                if (userCount > 0 && fetch_profile(&users[sel])) screen = 2;
                else if (userCount == 0) do_search();
            } else if (screen == 0) {
                int count = 0; Game *games = cur_games(&count);
                if (count > 0 && sel < count) {
                    if (fetch_detail(&games[sel])) screen = 1;
                } else if (tab == 2) do_search();
            }
        }
        draw();
    }
    if (netReady) { curl_global_cleanup(); socExit(); }
    C2D_TextBufDelete(textBuf); C2D_FontFree(font);
    C2D_Fini(); C3D_Fini(); gfxExit();
    return 0;
}
