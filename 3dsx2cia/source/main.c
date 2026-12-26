// 3dsx→CIA変換
// SD内の.3dsxファイルを選ぶと、CIAに変換して
// sdmc:/cia/<元の名前>.cia に保存するアプリ。
// 変換は本体上で完結する(convert.c参照)。
//
// ライセンス: GPL-3.0-or-later

#include <3ds.h>
#include <citro2d.h>

#include <dirent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "convert.h"

#define APP_VERSION "1.0.0"
#define OUT_DIR "sdmc:/cia"

u32 __stacksize__ = 512 * 1024;
u32 __ctru_heap_size = 32 * 1024 * 1024;

// ---------- UI ----------
static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;

static void ui_init(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(16384);
}

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.0f, scale, scale, color);
}

// 幅に収まるよう末尾を省略して描く(おおまかな文字数換算)
static void draw_text_fit(float x, float y, float scale, u32 color,
                          const char *str, int max_chars) {
    char buf[512];
    // UTF-8の文字数を数えて切り詰める
    int chars = 0;
    size_t i = 0;
    while (str[i] && chars < max_chars) {
        if ((str[i] & 0xc0) != 0x80) chars++;
        i++;
    }
    if (str[i]) {
        snprintf(buf, sizeof(buf), "%.*s...", (int)i, str);
    } else {
        snprintf(buf, sizeof(buf), "%s", str);
    }
    draw_text(x, y, scale, color, buf);
}

#define COL_BG     C2D_Color32(0x14, 0x1B, 0x2E, 0xFF)
#define COL_BG2    C2D_Color32(0x0E, 0x13, 0x20, 0xFF)
#define COL_TITLE  C2D_Color32(0x7F, 0xC8, 0xFF, 0xFF)
#define COL_WHITE  C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define COL_DIM    C2D_Color32(0xAA, 0xBB, 0xCC, 0xFF)
#define COL_ACCENT C2D_Color32(0x3D, 0xA9, 0xFC, 0xFF)
#define COL_WARN   C2D_Color32(0xFF, 0xE0, 0x8A, 0xFF)
#define COL_DIR    C2D_Color32(0x8A, 0xE0, 0xFF, 0xFF)
#define COL_SEL    C2D_Color32(0x24, 0x3A, 0x5E, 0xFF)

static void frame_begin(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    draw_text(16, 10, 0.85f, COL_TITLE, "3dsx→CIA変換");
    draw_text(330, 14, 0.5f, COL_DIM, "v" APP_VERSION);
}
static void frame_bottom(const char *status) {
    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    if (status) {
        // 下画面は折り返し表示(おおまかに42文字)
        char buf[512];
        snprintf(buf, sizeof(buf), "%s", status);
        float y = 14;
        char *p = buf;
        while (*p) {
            int chars = 0;
            size_t i = 0;
            while (p[i] && chars < 42 && p[i] != '\n') {
                if ((p[i] & 0xc0) != 0x80) chars++;
                i++;
            }
            char save = p[i];
            p[i] = '\0';
            draw_text(12, y, 0.55f, COL_WARN, p);
            y += 19;
            if (!save) break;
            p += i + (save == '\n' ? 1 : 0);
        }
    }
    C3D_FrameEnd(0);
}

static u32 wait_key(void) {
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down) return down;
        svcSleepThread(1000000);
    }
    return KEY_START;
}

// ---------- ファイルブラウザ ----------
#define MAX_ENTRIES 1024
typedef struct {
    char name[256];
    bool is_dir;
    uint32_t size;
} entry_t;

static entry_t entries[MAX_ENTRIES];
static int entry_count = 0;
static char cur_dir[512] = "sdmc:/";

static bool has_3dsx_ext(const char *name) {
    size_t n = strlen(name);
    return n > 5 && strcasecmp(name + n - 5, ".3dsx") == 0;
}

static int entry_cmp(const void *a, const void *b) {
    const entry_t *ea = a, *eb = b;
    if (ea->is_dir != eb->is_dir) return ea->is_dir ? -1 : 1;
    return strcasecmp(ea->name, eb->name);
}

static void scan_dir(void) {
    entry_count = 0;
    DIR *dir = opendir(cur_dir);
    if (!dir) return;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL && entry_count < MAX_ENTRIES) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char path[768];
        snprintf(path, sizeof(path), "%s%s", cur_dir, de->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        bool is_dir = S_ISDIR(st.st_mode);
        if (!is_dir && !has_3dsx_ext(de->d_name)) continue;
        entry_t *e = &entries[entry_count++];
        snprintf(e->name, sizeof(e->name), "%s", de->d_name);
        e->is_dir = is_dir;
        e->size = is_dir ? 0 : (uint32_t)st.st_size;
    }
    closedir(dir);
    qsort(entries, entry_count, sizeof(entry_t), entry_cmp);
}

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

// ---------- 変換 ----------
static int last_percent = -1;
static char progress_name[256];
static void progress_cb(void *user, int percent, const char *phase) {
    (void)user;
    if (percent == last_percent) return;
    last_percent = percent;
    frame_begin();
    char buf[320];
    snprintf(buf, sizeof(buf), "%s を変換中", progress_name);
    draw_text_fit(16, 60, 0.6f, COL_WHITE, buf, 34);
    draw_text(16, 96, 0.55f, COL_DIM, phase);
    C2D_DrawRectSolid(16, 140, 0.0f, 368, 14, C2D_Color32(0x33, 0x3D, 0x55, 0xFF));
    C2D_DrawRectSolid(16, 140, 0.0f, 368 * percent / 100.0f, 14, COL_ACCENT);
    snprintf(buf, sizeof(buf), "%d%%", percent);
    draw_text(16, 164, 0.6f, COL_WHITE, buf);
    frame_bottom("変換中です。そのまま待ってください。");
}

static void show_message(const char *title, const char *body, const char *status) {
    frame_begin();
    draw_text_fit(16, 60, 0.65f, COL_WHITE, title, 32);
    float y = 100;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", body);
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        draw_text_fit(16, y, 0.55f, COL_DIM, p, 38);
        y += 20;
        if (!nl) break;
        p = nl + 1;
    }
    frame_bottom(status);
}

// 選択した3dsxの確認→変換。戻り値: ブラウザへ戻る
static void convert_flow(const char *in_path) {
    conv_info info;
    char err[256] = "";
    if (conv_inspect(in_path, &info, err, sizeof(err)) != 0) {
        char body[512];
        snprintf(body, sizeof(body), "%s\n%s", in_path, err);
        show_message("変換できません", body, "A: 戻る");
        while (aptMainLoop()) {
            if (wait_key() & (KEY_A | KEY_B | KEY_START)) break;
        }
        return;
    }
    char out_path[512];
    snprintf(out_path, sizeof(out_path), "%s/%s.cia", OUT_DIR, info.name);
    bool exists = file_exists(out_path);

    frame_begin();
    char buf[640];
    snprintf(buf, sizeof(buf), "%s.3dsx", info.name);
    draw_text_fit(16, 56, 0.65f, COL_WHITE, buf, 32);
    snprintf(buf, sizeof(buf), "保存先: %s", out_path);
    draw_text_fit(16, 92, 0.55f, COL_DIM, buf, 38);
    snprintf(buf, sizeof(buf), "タイトルID: %016llX", (unsigned long long)info.title_id);
    draw_text(16, 116, 0.55f, COL_DIM, buf);
    snprintf(buf, sizeof(buf), "アイコン: %s / RomFS: %s",
             info.has_smdh ? "3dsx内蔵を使用" : "生成",
             info.has_romfs ? "あり" : "なし");
    draw_text(16, 140, 0.55f, COL_DIM, buf);
    if (exists)
        draw_text(16, 172, 0.6f, COL_WARN, "同名のCIAが既にあります。上書きしますか?");
    frame_bottom(exists ? "A: 上書きして変換  B: キャンセル"
                        : "A: 変換する  B: キャンセル");
    while (aptMainLoop()) {
        u32 k = wait_key();
        if (k & KEY_B) return;
        if (k & KEY_A) break;
        if (k & KEY_START) return;
    }

    mkdir(OUT_DIR, 0777);
    snprintf(progress_name, sizeof(progress_name), "%s", info.name);
    last_percent = -1;
    progress_cb(NULL, 0, "準備中");
    err[0] = '\0';
    int rc = conv_convert(in_path, out_path, progress_cb, NULL, err, sizeof(err));
    if (rc == 0) {
        char body[640];
        snprintf(body, sizeof(body),
                 "%s\n\nFBIでインストールすると\nHOMEから起動できます。",
                 out_path);
        show_message("変換できました", body, "A: 戻る");
    } else {
        char body[640];
        snprintf(body, sizeof(body), "%s\n%s", in_path, err[0] ? err : "不明なエラー");
        show_message("変換に失敗しました", body, "A: 戻る");
    }
    while (aptMainLoop()) {
        if (wait_key() & (KEY_A | KEY_B | KEY_START)) break;
    }
}

int main(void) {
    ui_init();
    scan_dir();
    int sel = 0, scroll = 0;
    const int page = 11;

    while (aptMainLoop()) {
        frame_begin();
        draw_text_fit(16, 40, 0.55f, COL_DIM, cur_dir, 38);
        if (entry_count == 0) {
            draw_text(16, 80, 0.6f, COL_WHITE, "3dsxファイルがありません");
        }
        for (int i = 0; i < page && scroll + i < entry_count; i++) {
            int idx = scroll + i;
            float y = 66 + i * 16;
            if (idx == sel)
                C2D_DrawRectSolid(10, y - 2, 0.0f, 380, 16, COL_SEL);
            char buf[320];
            if (entries[idx].is_dir)
                snprintf(buf, sizeof(buf), "[%s]", entries[idx].name);
            else
                snprintf(buf, sizeof(buf), "%s  (%u KB)", entries[idx].name,
                         (entries[idx].size + 1023) / 1024);
            draw_text_fit(16, y, 0.52f,
                          entries[idx].is_dir ? COL_DIR : COL_WHITE, buf, 40);
        }
        frame_bottom("上下: 選択  A: 開く/変換  B: 戻る\nL/R: ページ  START: 終了");

        hidScanInput();
        u32 down = hidKeysDown();
        u32 held = hidKeysHeld();
        static int repeat = 0;
        if (down & KEY_START) break;
        if (down & KEY_DOWN || (held & KEY_DOWN && ++repeat > 18)) {
            if (sel < entry_count - 1) sel++;
            repeat = down & KEY_DOWN ? 0 : repeat - 3;
        } else if (down & KEY_UP || (held & KEY_UP && ++repeat > 18)) {
            if (sel > 0) sel--;
            repeat = down & KEY_UP ? 0 : repeat - 3;
        } else if (!(held & (KEY_UP | KEY_DOWN))) {
            repeat = 0;
        }
        if (down & KEY_R) {
            sel += page;
            if (sel >= entry_count) sel = entry_count ? entry_count - 1 : 0;
        }
        if (down & KEY_L) {
            sel -= page;
            if (sel < 0) sel = 0;
        }
        if (sel < scroll) scroll = sel;
        if (sel >= scroll + page) scroll = sel - page + 1;

        if ((down & KEY_A) && entry_count > 0) {
            char path[768];
            snprintf(path, sizeof(path), "%s%s", cur_dir, entries[sel].name);
            if (entries[sel].is_dir) {
                snprintf(cur_dir, sizeof(cur_dir), "%s/", path);
                scan_dir();
                sel = 0; scroll = 0;
            } else {
                convert_flow(path);
                scan_dir();
                if (sel >= entry_count) sel = entry_count ? entry_count - 1 : 0;
            }
        }
        if (down & KEY_B) {
            if (strcmp(cur_dir, "sdmc:/") != 0) {
                // 親フォルダへ
                char *end = cur_dir + strlen(cur_dir) - 1;
                if (*end == '/') *end = '\0';
                char *slash = strrchr(cur_dir, '/');
                if (slash) slash[1] = '\0';
                scan_dir();
                sel = 0; scroll = 0;
            }
        }
    }

    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
