// 機能無効化 for Luma+
// システム機能の無効化/有効化を切り替えるCIAアプリ。
// SDの Luma+/設定.ini (無ければ luma/config.ini) の [misc] キーを
// 読み書きする。変更は再起動後に反映される。
// 注入パックでは「ニンテンドー3DSサウンド」(日本版 0004001000020500)
// と置き換えて使う想定。通常のCIA/3dsxとしても起動できる。
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define APP_VERSION "1.0.0"
#define PATH_MAIN   "sdmc:/Luma+/設定.ini"
#define PATH_LEGACY "sdmc:/luma/config.ini"
#define MAX_INI     (128 * 1024)

typedef struct {
    const char *key;
    const char *label;
    const char *desc;
    int def;      // キーが無い場合の既定値
    int value;    // 現在値 (既定含む)
    bool present; // ファイルにキーが書かれているか
} Item;

static Item items[] = {
    { "disable_eshop",             "eShopを無効化",
      "eShopの起動を止める (Luma Switcher注入時はOFF必須)", 0, 0, false },
    { "block_update_notification", "ソフト更新のおしらせを受け取らない",
      "更新チェックの通信を止め、おしらせを出さない", 1, 1, false },
    { "auto_delete_system_update", "本体更新の待機データを自動で消す",
      "ダウンロード済みの本体更新待機データを自動削除", 1, 1, false },
    { "hide_health_and_safety",    "「安全に使用するために」を非表示",
      "HOME画面のアイコンを隠すだけ (削除はしない)", 0, 0, false },
};
#define NITEMS (int)(sizeof(items) / sizeof(items[0]))

static char iniPath[128] = PATH_MAIN;
static bool iniExists = false;
static bool dirty = false; // この起動中に変更したか
static int sel = 0;
static char statusLine[512] = "";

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

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static void set_status(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap);
    va_end(ap);
}

static void sd_commit(void) {
    FS_Archive archive;
    if (R_SUCCEEDED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC,
                                       fsMakePath(PATH_EMPTY, "")))) {
        FSUSER_ControlArchive(archive, ARCHIVE_ACTION_COMMIT_SAVE_DATA,
                              NULL, 0, NULL, 0);
        FSUSER_CloseArchive(archive);
    }
}

// ファイル全体を読む。無ければ NULL。
static char *read_file(const char *path, size_t *outLen) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len > MAX_INI) { fclose(f); return NULL; }
    char *buf = malloc(len + 2);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, len, f);
    fclose(f);
    buf[got] = '\0';
    if (outLen) *outLen = got;
    return buf;
}

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

// 1行が key = value 形式なら値を返す。違えば -1。
static int line_value(const char *line, const char *key) {
    while (*line == ' ' || *line == '\t') line++;
    if (*line == ';' || *line == '#' || *line == '[' || *line == '\0')
        return -1;
    size_t klen = strlen(key);
    if (strncmp(line, key, klen) != 0) return -1;
    const char *p = line + klen;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return -1;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '0') return 0;
    if (*p == '1') return 1;
    return -1;
}

static void parse_ini(const char *buf) {
    for (int i = 0; i < NITEMS; i++) {
        items[i].value = items[i].def;
        items[i].present = false;
    }
    if (!buf) return;
    const char *p = buf;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        char line[512];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        for (int i = 0; i < NITEMS; i++) {
            int v = line_value(line, items[i].key);
            if (v >= 0) { items[i].value = v; items[i].present = true; }
        }
        if (!eol) break;
        p = eol + 1;
    }
}

static void load_state(void) {
    if (file_exists(PATH_MAIN)) {
        snprintf(iniPath, sizeof(iniPath), "%s", PATH_MAIN);
        iniExists = true;
    } else if (file_exists(PATH_LEGACY)) {
        snprintf(iniPath, sizeof(iniPath), "%s", PATH_LEGACY);
        iniExists = true;
    } else {
        snprintf(iniPath, sizeof(iniPath), "%s", PATH_MAIN);
        iniExists = false;
    }
    char *buf = iniExists ? read_file(iniPath, NULL) : NULL;
    parse_ini(buf);
    free(buf);
}

// 新規作成用テンプレート。Luma+が読める最小構成+新規設定の既定値。
static void build_template(char *out, size_t outSize) {
    snprintf(out, outSize,
        "; Luma+ 設定ファイル (機能無効化アプリで作成)\n"
        "\n[meta]\n"
        "config_version_major = 3\n"
        "config_version_minor = 16\n"
        "\n[boot]\n"
        "enable_game_patching = 1\n"
        "splash_position = off\n"
        "splash_duration_ms = 500\n"
        "app_launch_new_3ds_cpu = clock+l2\n"
        "\n[rosalina]\n"
        "plugin_loader_enabled = 1\n"
        "\n[misc]\n"
        "disable_eshop = %d\n"
        "hide_health_and_safety = %d\n"
        "auto_delete_system_update = %d\n"
        "block_update_notification = %d\n"
        "enable_screen_capture = 1\n",
        items[0].value, items[3].value, items[2].value, items[1].value);
}

// 既存内容を保ったまま key の行だけ書き換えた文字列を作る。
// キーが無ければ [misc] の直後へ、[misc] も無ければ末尾へ追加。
static char *edit_ini(const char *buf, const char *key, int value) {
    size_t cap = strlen(buf) + 256;
    char *out = malloc(cap);
    if (!out) return NULL;
    size_t used = 0;
    bool done = false, miscSeen = false;
    // キーが既にある場合はその行を書き換えるだけ。[misc]直後への
    // 挿入はキーが無い場合のみ(先に挿入すると重複して後勝ちになる)。
    bool keyExists = false;
    {
        const char *q = buf;
        while (*q && !keyExists) {
            const char *eol = strchr(q, '\n');
            size_t len = eol ? (size_t)(eol - q) : strlen(q);
            char line[512];
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            memcpy(line, q, len);
            line[len] = '\0';
            if (line_value(line, key) >= 0) keyExists = true;
            if (!eol) break;
            q = eol + 1;
        }
    }
    const char *p = buf;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) + 1 : strlen(p);
        char line[512];
        size_t llen = len < sizeof(line) ? len : sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        // セクション判定
        const char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        bool isMisc = strncmp(t, "[misc]", 6) == 0;
        if (!done && line_value(line, key) >= 0) {
            used += snprintf(out + used, cap - used, "%s = %d\n", key, value);
            done = true;
        } else {
            memcpy(out + used, p, len);
            used += len;
            out[used] = '\0';
            if (isMisc) miscSeen = true;
            if (!done && !keyExists && isMisc) {
                used += snprintf(out + used, cap - used, "%s = %d\n", key, value);
                done = true;
            }
        }
        p += len;
    }
    if (!done) {
        if (used > 0 && out[used - 1] != '\n')
            used += snprintf(out + used, cap - used, "\n");
        if (!miscSeen)
            used += snprintf(out + used, cap - used, "\n[misc]\n");
        used += snprintf(out + used, cap - used, "%s = %d\n", key, value);
    }
    out[used] = '\0';
    return out;
}

// tmpへ書いてrenameで置換。既存ファイルは .bak へ退避してから置換し、
// 成功したら .bak を残す(直前の状態に戻せるように)。
static bool write_atomic(const char *path, const char *data) {
    char tmp[160], bak[160], dir[128];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    snprintf(bak, sizeof(bak), "%s.bak", path);
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; mkdir(dir, 0777); }

    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    size_t len = strlen(data);
    bool ok = fwrite(data, 1, len, f) == len;
    if (fflush(f) != 0) ok = false;
    fclose(f);
    if (!ok) { remove(tmp); return false; }

    bool hadOld = file_exists(path);
    if (hadOld) {
        remove(bak);
        if (rename(path, bak) != 0) { remove(tmp); return false; }
    }
    if (rename(tmp, path) != 0) {
        if (hadOld) rename(bak, path);
        remove(tmp);
        return false;
    }
    sd_commit();
    return true;
}

static void toggle(int idx) {
    int nv = items[idx].value ? 0 : 1;
    char *result = NULL;
    if (!iniExists) {
        items[idx].value = nv;
        char tmpl[1024];
        build_template(tmpl, sizeof(tmpl));
        result = strdup(tmpl);
    } else {
        char *buf = read_file(iniPath, NULL);
        if (!buf) {
            set_status("設定ファイルを読めませんでした");
            return;
        }
        result = edit_ini(buf, items[idx].key, nv);
        free(buf);
    }
    if (!result || !write_atomic(iniPath, result)) {
        free(result);
        load_state();
        set_status("保存に失敗しました。SDを確認してください");
        return;
    }
    free(result);
    iniExists = true;
    dirty = true;
    load_state();
    set_status("「%s」を%sにしました。再起動後に反映されます",
               items[idx].label, nv ? "ON" : "OFF");
}

static void draw(void) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 7, 0.62f, COL_TEXT, "機能無効化");
    draw_text(330, 10, 0.45f, COL_GRAY, "v" APP_VERSION);

    char buf[512];
    for (int i = 0; i < NITEMS; i++) {
        int y = 46 + i * 40;
        if (i == sel) C2D_DrawRectSolid(8, y - 3, 0, 384, 38, COL_SEL);
        snprintf(buf, sizeof(buf), "%s %s", i == sel ? ">" : " ", items[i].label);
        draw_text(14, y, 0.52f, i == sel ? COL_YELLOW : COL_TEXT, buf);
        snprintf(buf, sizeof(buf), "%s%s", items[i].value ? "ON" : "OFF",
                 items[i].present ? "" : " (既定)");
        draw_text(322, y, 0.52f, items[i].value ? COL_GREEN : COL_RED, buf);
        draw_text(30, y + 19, 0.40f, COL_GRAY, items[i].desc);
    }

    draw_text(12, 212, 0.5f, COL_ACCENT, "上下: 選択  A: ON/OFF切替  START: 終了");

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    draw_text(10, 8, 0.48f, COL_YELLOW, "変更は再起動後に反映されます");
    snprintf(buf, sizeof(buf), "設定ファイル: %s%s",
             iniPath + 6, iniExists ? "" : " (まだ無い・切替で新規作成)");
    draw_text(10, 34, 0.44f, COL_GRAY, buf);
    snprintf(buf, sizeof(buf), "キー: %s = %d", items[sel].key, items[sel].value);
    draw_text(10, 56, 0.44f, COL_GRAY, buf);
    if (dirty)
        draw_text(10, 82, 0.48f, COL_GREEN, "保存済み。再起動してください");
    draw_text(10, 112, 0.46f, COL_TEXT,
              statusLine[0] ? statusLine : "Aボタンで切り替えるとすぐ保存されます");
    draw_text(10, 170, 0.42f, COL_GRAY, "保存前の内容は 設定.ini.bak に残ります");
    draw_text(10, 192, 0.42f, COL_GRAY, "Y: 読み直し");
    C3D_FrameEnd(0);
    C2D_TextBufClear(textBuf);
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
    hidSetRepeatParameters(20, 4);

    load_state();
    if (!iniExists)
        set_status("設定ファイルがありません。切り替えると新規作成します");

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();
        if (down & KEY_START) break;
        if ((repeat & KEY_DOWN) && sel + 1 < NITEMS) sel++;
        if ((repeat & KEY_UP) && sel > 0) sel--;
        if (down & KEY_A) toggle(sel);
        if (down & KEY_Y) {
            load_state();
            set_status("設定ファイルを読み直しました");
        }
        draw();
    }

    C2D_TextBufDelete(textBuf);
    C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
