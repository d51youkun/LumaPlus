// MK7 Modランチャー for Luma+
// マリオカート7向け自作Modランチャー/パック基盤。
// CTGP-7のコード・素材・コースデータは使わない。任天堂の著作物も同梱しない。
// ユーザーが自分で置いたModファイルをSDから読み込み、
// Luma+のゲームパッチ/LayeredFS/プラグイン配置へ適用する。
//
// Modの置き場所: sdmc:/MK7Mod/mods/<Mod名>/
//   romfs/...        LayeredFS差し替え(コース・音楽等はユーザー自身のファイル)
//   code.ips/.ups/.bps, exheader.bin, locale.txt
//   plugin/*.3gx     プラグイン
//   説明.txt / description.txt  (任意、1行目を表示)
// 適用先(両対応):
//   sdmc:/Luma+/タイトル別/<TID>/ と sdmc:/luma/titles/<TID>/
//   プラグイン: sdmc:/Luma+/プラグイン/<TID>/ と sdmc:/luma/plugins/<TID>/
// プロファイル: sdmc:/MK7Mod/profile1.txt 〜 profile3.txt (有効Mod名のリスト)
// 適用記録: sdmc:/MK7Mod/applied.txt / 元ファイル退避: sdmc:/MK7Mod/backup/
//
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>

#include <dirent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define APP_VERSION "1.0.0"
#define BASE_DIR "sdmc:/MK7Mod"
#define MODS_DIR BASE_DIR "/mods"
#define BACKUP_DIR BASE_DIR "/backup"
#define APPLIED_FILE BASE_DIR "/applied.txt"
#define MAX_MODS 128
#define MAX_PATH 768
#define LIST_VISIBLE 6

// マリオカート7 タイトルID (日本/北米/欧州)
static const struct { u64 tid; const char *region; } MK7[] = {
    { 0x0004000000030D00ULL, "日本版" },
    { 0x0004000000030800ULL, "北米版" },
    { 0x0004000000030700ULL, "欧州版" },
};
#define MK7_COUNT 3

typedef struct {
    char name[256];       // フォルダ名
    char desc[256];       // 説明.txt 1行目
    bool enabled;
    bool hasRomfs, hasCode, hasPlugin;
    int fileCount;
} Mod;

static Mod mods[MAX_MODS];
static int modCount = 0;
static int sel = 0, scroll = 0;
static int profile = 1; // 1..3
static char statusLine[512] = "";
static u64 gameTid = 0;
static const char *gameRegion = "";
static bool gameFound = false;

// ---------- UI基盤 ----------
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

static float text_width(float scale, const char *str) {
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&text, scale, scale, &w, &h);
    return w;
}

// 幅に収まるよう末尾を切る(UTF-8境界を守る)
static void draw_text_fit(float x, float y, float scale, u32 color, const char *str, float maxW) {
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

static void set_status(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap);
    va_end(ap);
}

// ---------- ファイル操作 ----------
static bool is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
static bool exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static void mkdir_p(const char *path) {
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 6; *p; p++) { // "sdmc:/" の後から
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

static bool copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    char dir[MAX_PATH];
    snprintf(dir, sizeof(dir), "%s", dst);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; mkdir_p(dir); }
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return false; }
    static unsigned char buf[64 * 1024];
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

static int count_files_rec(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[MAX_PATH];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (is_dir(path)) count += count_files_rec(path);
        else count++;
    }
    closedir(d);
    return count;
}

// ---------- プロファイル ----------
static void profile_path(char *out, size_t size) {
    snprintf(out, size, BASE_DIR "/profile%d.txt", profile);
}

static void save_profile(void) {
    mkdir_p(BASE_DIR);
    char path[MAX_PATH];
    profile_path(path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < modCount; i++)
        if (mods[i].enabled) fprintf(f, "%s\n", mods[i].name);
    fclose(f);
}

static void load_profile(void) {
    for (int i = 0; i < modCount; i++) mods[i].enabled = false;
    char path[MAX_PATH];
    profile_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) continue;
        for (int i = 0; i < modCount; i++)
            if (strcmp(mods[i].name, line) == 0) mods[i].enabled = true;
    }
    fclose(f);
}

// ---------- Mod走査 ----------
static void read_desc(Mod *m) {
    const char *names[] = { "説明.txt", "description.txt", "readme.txt", "README.txt" };
    for (int i = 0; i < 4; i++) {
        char path[MAX_PATH];
        snprintf(path, sizeof(path), MODS_DIR "/%s/%s", m->name, names[i]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (fgets(m->desc, sizeof(m->desc), f))
            m->desc[strcspn(m->desc, "\r\n")] = '\0';
        fclose(f);
        if (m->desc[0]) return;
    }
}

static int cmp_mod(const void *a, const void *b) {
    return strcmp(((const Mod *)a)->name, ((const Mod *)b)->name);
}

static void scan_mods(void) {
    modCount = 0;
    mkdir_p(MODS_DIR);
    DIR *d = opendir(MODS_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && modCount < MAX_MODS) {
        if (e->d_name[0] == '.') continue;
        char path[MAX_PATH];
        snprintf(path, sizeof(path), MODS_DIR "/%s", e->d_name);
        if (!is_dir(path)) continue;
        Mod *m = &mods[modCount];
        memset(m, 0, sizeof(*m));
        snprintf(m->name, sizeof(m->name), "%s", e->d_name);
        char sub[MAX_PATH];
        snprintf(sub, sizeof(sub), "%s/romfs", path);   m->hasRomfs = is_dir(sub);
        snprintf(sub, sizeof(sub), "%s/plugin", path);  m->hasPlugin = is_dir(sub);
        const char *codes[] = { "code.ips", "code.ups", "code.bps", "exheader.bin" };
        for (int i = 0; i < 4; i++) {
            snprintf(sub, sizeof(sub), "%s/%s", path, codes[i]);
            if (exists(sub)) m->hasCode = true;
        }
        m->fileCount = count_files_rec(path);
        read_desc(m);
        modCount++;
    }
    closedir(d);
    qsort(mods, modCount, sizeof(Mod), cmp_mod);
    load_profile();
    if (sel >= modCount) sel = modCount > 0 ? modCount - 1 : 0;
}

// 初回用サンプル(著作物なし、置き方の説明だけ)
static void ensure_sample(void) {
    if (exists(MODS_DIR)) return;
    mkdir_p(MODS_DIR "/サンプルMod/romfs");
    FILE *f = fopen(MODS_DIR "/サンプルMod/説明.txt", "w");
    if (f) {
        fprintf(f, "置き方のサンプルです。このフォルダは消してOK\n"
                   "romfs/ の中に差し替えたいファイルを、ゲーム内の\n"
                   "パスと同じ形で置いてください。\n"
                   "code.ips / exheader.bin / plugin/*.3gx も置けます。\n");
        fclose(f);
    }
    f = fopen(MODS_DIR "/サンプルMod/romfs/ここに差し替えファイルを置く.txt", "w");
    if (f) { fprintf(f, "sample\n"); fclose(f); }
}

// ---------- ゲーム検出 ----------
static void detect_game(void) {
    gameFound = false;
    gameTid = MK7[0].tid;
    gameRegion = MK7[0].region;
    if (R_FAILED(amInit())) return;
    static u64 titles[1024];
    const FS_MediaType medias[] = { MEDIATYPE_SD, MEDIATYPE_GAME_CARD, MEDIATYPE_NAND };
    for (int m = 0; m < 3 && !gameFound; m++) {
        u32 count = 0;
        if (R_FAILED(AM_GetTitleCount(medias[m], &count)) || count == 0) continue;
        if (count > 1024) count = 1024;
        u32 read = 0;
        if (R_FAILED(AM_GetTitleList(&read, medias[m], count, titles))) continue;
        for (int i = 0; i < MK7_COUNT && !gameFound; i++)
            for (u32 j = 0; j < read; j++)
                if (titles[j] == MK7[i].tid) {
                    gameTid = MK7[i].tid;
                    gameRegion = MK7[i].region;
                    gameFound = true;
                    break;
                }
    }
    amExit();
}

// ---------- 適用 ----------
static FILE *appliedFp = NULL;
static int appliedFiles = 0, conflictFiles = 0, failedFiles = 0;

// 適用先1ファイル: 元があれば退避(初回のみ)、コピー、記録
static void apply_one(const char *src, const char *dst) {
    if (exists(dst)) {
        conflictFiles++;
        // 退避先は適用先パスをそのまま写す(先頭 sdmc:/ を外す)
        char backup[MAX_PATH];
        snprintf(backup, sizeof(backup), BACKUP_DIR "/%s", dst + 6);
        if (!exists(backup)) copy_file(dst, backup);
    }
    if (copy_file(src, dst)) {
        appliedFiles++;
        if (appliedFp) fprintf(appliedFp, "%s\n", dst);
    } else {
        failedFiles++;
    }
}

static void apply_rec(const char *srcDir, const char *dstDir) {
    DIR *d = opendir(srcDir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char src[MAX_PATH], dst[MAX_PATH];
        snprintf(src, sizeof(src), "%s/%s", srcDir, e->d_name);
        snprintf(dst, sizeof(dst), "%s/%s", dstDir, e->d_name);
        if (is_dir(src)) apply_rec(src, dst);
        else apply_one(src, dst);
    }
    closedir(d);
}

// 前回適用分を消し、退避した元ファイルがあれば戻す
static int clear_applied(void) {
    FILE *f = fopen(APPLIED_FILE, "r");
    if (!f) return 0;
    int removed = 0;
    char line[MAX_PATH];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) continue;
        if (remove(line) == 0) removed++;
        char backup[MAX_PATH];
        snprintf(backup, sizeof(backup), BACKUP_DIR "/%s", line + 6);
        if (exists(backup)) {
            copy_file(backup, line);
            remove(backup);
        }
    }
    fclose(f);
    remove(APPLIED_FILE);
    return removed;
}

static void apply_mods(void) {
    char tidStr[17];
    snprintf(tidStr, sizeof(tidStr), "%016llX", (unsigned long long)gameTid);
    char titleDirs[2][MAX_PATH], pluginDirs[2][MAX_PATH];
    snprintf(titleDirs[0], MAX_PATH, "sdmc:/Luma+/タイトル別/%s", tidStr);
    snprintf(titleDirs[1], MAX_PATH, "sdmc:/luma/titles/%s", tidStr);
    snprintf(pluginDirs[0], MAX_PATH, "sdmc:/Luma+/プラグイン/%s", tidStr);
    snprintf(pluginDirs[1], MAX_PATH, "sdmc:/luma/plugins/%s", tidStr);

    clear_applied();
    mkdir_p(BASE_DIR);
    appliedFp = fopen(APPLIED_FILE, "w");
    appliedFiles = conflictFiles = failedFiles = 0;
    int enabledCount = 0;

    for (int i = 0; i < modCount; i++) {
        if (!mods[i].enabled) continue;
        enabledCount++;
        char modDir[MAX_PATH];
        snprintf(modDir, sizeof(modDir), MODS_DIR "/%s", mods[i].name);
        for (int k = 0; k < 2; k++) {
            char src[MAX_PATH], dst[MAX_PATH];
            snprintf(src, sizeof(src), "%s/romfs", modDir);
            if (is_dir(src)) {
                snprintf(dst, sizeof(dst), "%s/romfs", titleDirs[k]);
                apply_rec(src, dst);
            }
            const char *singles[] = { "code.ips", "code.ups", "code.bps",
                                      "exheader.bin", "locale.txt" };
            for (int s = 0; s < 5; s++) {
                snprintf(src, sizeof(src), "%s/%s", modDir, singles[s]);
                if (exists(src)) {
                    snprintf(dst, sizeof(dst), "%s/%s", titleDirs[k], singles[s]);
                    apply_one(src, dst);
                }
            }
            snprintf(src, sizeof(src), "%s/plugin", modDir);
            if (is_dir(src)) apply_rec(src, pluginDirs[k]);
        }
    }
    if (appliedFp) { fclose(appliedFp); appliedFp = NULL; }
    save_profile();
    if (enabledCount == 0)
        set_status("有効なModがありません。前回の適用は解除しました");
    else if (failedFiles > 0)
        set_status("適用: Mod%d個 / %dファイル (失敗%d)。Xで再適用できます",
                   enabledCount, appliedFiles, failedFiles);
    else
        set_status("適用完了: Mod%d個 / %dファイル。Yでマリオカート7を起動",
                   enabledCount, appliedFiles);
}

static void launch_game(void) {
    if (!gameFound) {
        set_status("マリオカート7が見つかりません。ソフトを入れてください");
        return;
    }
    apply_mods();
    if (R_FAILED(nsInit())) {
        set_status("起動サービスに接続できませんでした");
        return;
    }
    u32 procid = 0;
    Result r = NS_LaunchTitle(gameTid, 0, &procid);
    nsExit();
    if (R_FAILED(r))
        set_status("起動に失敗しました (0x%08lX)。HOMEから起動してもModは有効です",
                   (unsigned long)r);
    else
        set_status("マリオカート7を起動しました");
}

// ---------- 描画 ----------
static void draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 6, 0.62f, COL_TEXT, "MK7 Modランチャー");
    char ver[64];
    snprintf(ver, sizeof(ver), "v%s", APP_VERSION);
    draw_text(400 - 12 - text_width(0.45f, ver), 10, 0.45f, COL_GRAY, ver);

    char line[512];
    snprintf(line, sizeof(line), "マリオカート7: %s (%016llX)",
             gameFound ? gameRegion : "見つかりません",
             (unsigned long long)gameTid);
    draw_text_fit(12, 42, 0.5f, gameFound ? COL_GREEN : COL_RED, line, 376);
    snprintf(line, sizeof(line), "プロファイル %d/3   Mod %d個", profile, modCount);
    draw_text(12, 64, 0.5f, COL_GRAY, line);

    if (modCount == 0) {
        draw_text(12, 100, 0.55f, COL_YELLOW, "Modがまだありません");
        draw_text(12, 128, 0.5f, COL_TEXT, "SDカードの MK7Mod/mods/ に");
        draw_text(12, 150, 0.5f, COL_TEXT, "Modフォルダを置いてください");
        draw_text(12, 178, 0.45f, COL_GRAY, "例: MK7Mod/mods/マイMod/romfs/...");
    } else {
        for (int i = 0; i < LIST_VISIBLE; i++) {
            int idx = scroll + i;
            if (idx >= modCount) break;
            float y = 92 + i * 24;
            if (idx == sel) C2D_DrawRectSolid(6, y - 2, 0, 388, 23, COL_SEL);
            draw_text(12, y, 0.52f, mods[idx].enabled ? COL_GREEN : COL_GRAY,
                      mods[idx].enabled ? "[有効]" : "[無効]");
            draw_text_fit(72, y, 0.52f, COL_TEXT, mods[idx].name, 240);
            char tags[64] = "";
            if (mods[idx].hasRomfs) strcat(tags, "romfs ");
            if (mods[idx].hasCode) strcat(tags, "code ");
            if (mods[idx].hasPlugin) strcat(tags, "plugin");
            draw_text(400 - 12 - text_width(0.42f, tags), y + 2, 0.42f, COL_ACCENT, tags);
        }
        if (modCount > LIST_VISIBLE) {
            snprintf(line, sizeof(line), "%d/%d", sel + 1, modCount);
            draw_text(400 - 12 - text_width(0.42f, line), 92 + LIST_VISIBLE * 24, 0.42f, COL_GRAY, line);
        }
    }

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    if (modCount > 0 && mods[sel].desc[0])
        draw_text_fit(10, 8, 0.48f, COL_YELLOW, mods[sel].desc, 300);
    draw_text_fit(10, 34, 0.48f, COL_ACCENT, statusLine, 300);
    draw_text(10, 74, 0.5f, COL_TEXT, "A: 有効/無効    X: 適用");
    draw_text(10, 98, 0.5f, COL_TEXT, "Y: 適用して起動");
    draw_text(10, 122, 0.5f, COL_TEXT, "L/R: プロファイル切替");
    draw_text(10, 146, 0.5f, COL_TEXT, "SELECT: 適用を全部解除");
    draw_text(10, 170, 0.5f, COL_GRAY, "START: 終了");
    draw_text(10, 202, 0.42f, COL_GRAY, "Luma+のゲームパッチをONにしてください");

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
    hidSetRepeatParameters(20, 4);

    ensure_sample();
    detect_game();
    scan_mods();
    set_status("Aで有効/無効、Yで適用して起動");

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();

        if (down & KEY_START) break;
        if ((repeat & KEY_DOWN) && sel + 1 < modCount) sel++;
        if ((repeat & KEY_UP) && sel > 0) sel--;
        if (sel < scroll) scroll = sel;
        if (sel >= scroll + LIST_VISIBLE) scroll = sel - LIST_VISIBLE + 1;

        if ((down & KEY_A) && modCount > 0) {
            mods[sel].enabled = !mods[sel].enabled;
            save_profile();
            set_status("「%s」を%sにしました (プロファイル%dに保存)",
                       mods[sel].name, mods[sel].enabled ? "有効" : "無効", profile);
        }
        if (down & KEY_X) apply_mods();
        if (down & KEY_Y) launch_game();
        if (down & KEY_L) {
            profile = profile > 1 ? profile - 1 : 3;
            load_profile();
            set_status("プロファイル%dに切り替えました", profile);
        }
        if (down & KEY_R) {
            profile = profile < 3 ? profile + 1 : 1;
            load_profile();
            set_status("プロファイル%dに切り替えました", profile);
        }
        if (down & KEY_SELECT) {
            int removed = clear_applied();
            set_status("適用を解除しました (%dファイル削除、元ファイルは復元)", removed);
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
