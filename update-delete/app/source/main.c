// 本体更新を消す (使い捨てアプリ) for Luma+
// WiiUの更新削除アプリみたいに、1回実行して消す想定。
//  - システム更新の待機データ (NAND pending titles) を一覧表示→確認→削除
//  - ゲーム更新データ (0004000E, SD) も選んで削除できる
//  - 実行後に自分を削除できるボタン (X) 付き
// Luma+内蔵の「アップデートを消す」と同じAM経路。内蔵機能はそのまま残る。
// ゲーム本体 (00040000)、DLC (0004008C)、システム必須タイトルは対象外。
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define APP_VERSION "1.0.0"
#define OWN_TID 0x000400000F808000ULL
#define MAX_PENDING 128
#define MAX_TITLES 1024
#define MAX_UPDATES 256
#define LIST_VISIBLE 8

static u64 pendingIds[MAX_PENDING];
static AM_PendingTitleInfo pendingInfo[MAX_PENDING];
static u32 pendingNum = 0;
static u64 titleIds[MAX_TITLES];
static u64 updateIds[MAX_UPDATES];
static AM_TitleInfo updateInfo[MAX_UPDATES];
static char updateProduct[MAX_UPDATES][16];
static u32 updateNum = 0;

static bool amOk = false;
static char statusLine[512] = "";
static int mode = 0; // 0: メニュー 1: 待機データ 2: ゲーム更新 3: 確認
static int sel = 0, scroll = 0;
static int confirmKind = 0; // 0: 待機全部 1: ゲーム更新1件 2: 自分を削除
static char confirmMsg[512] = "";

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

static void refresh_lists(void) {
    pendingNum = 0;
    updateNum = 0;
    if (!amOk) return;
    u32 num = 0;
    if (R_SUCCEEDED(AM_GetNumPendingTitles(&num, MEDIATYPE_NAND)) && num > 0) {
        u32 want = num > MAX_PENDING ? MAX_PENDING : num;
        u32 read = 0;
        if (R_SUCCEEDED(AM_GetPendingTitleList(&read, pendingIds, want, MEDIATYPE_NAND))) {
            pendingNum = read;
            AM_GetPendingTitleInfo(pendingNum, MEDIATYPE_NAND, pendingIds, pendingInfo);
        }
    }
    u32 count = 0, read = 0;
    if (R_SUCCEEDED(AM_GetTitleCount(MEDIATYPE_SD, &count))) {
        if (count > MAX_TITLES) count = MAX_TITLES;
        if (R_SUCCEEDED(AM_GetTitleList(&read, MEDIATYPE_SD, count, titleIds))) {
            for (u32 i = 0; i < read && updateNum < MAX_UPDATES; i++)
                if ((u32)(titleIds[i] >> 32) == 0x0004000E)
                    updateIds[updateNum++] = titleIds[i];
            if (updateNum > 0) {
                AM_GetTitleInfo(MEDIATYPE_SD, updateNum, updateIds, updateInfo);
                for (u32 i = 0; i < updateNum; i++) {
                    memset(updateProduct[i], 0, 16);
                    AM_GetTitleProductCode(MEDIATYPE_SD, updateIds[i], updateProduct[i]);
                }
            }
        }
    }
}

static bool quitApp = false;

static void do_confirm(void) {
    if (!amOk) { set_status("AMを開けていません"); mode = 0; return; }
    if (confirmKind == 0) {
        u32 ok = 0; Result lastErr = 0;
        for (u32 i = 0; i < pendingNum; i++) {
            Result r = AM_DeletePendingTitle(MEDIATYPE_NAND, pendingIds[i]);
            if (R_SUCCEEDED(r)) ok++; else lastErr = r;
        }
        if (ok == pendingNum)
            set_status("待機データを%lu件消しました。再起動してください", ok);
        else
            set_status("%lu / %lu件消しました。失敗 0x%08lx", ok, pendingNum, lastErr);
        refresh_lists();
        mode = 0;
    } else if (confirmKind == 1) {
        Result r = AM_DeleteUserTitle(MEDIATYPE_SD, updateIds[sel]);
        if (R_SUCCEEDED(r)) set_status("ゲーム更新データを消しました。再起動してください");
        else set_status("失敗しました (0x%08lx)", r);
        refresh_lists();
        if (sel >= (int)updateNum && sel > 0) sel--;
        mode = updateNum > 0 ? 2 : 0;
    } else {
        // 自分を削除 (使い捨て)。実行中タイトルの削除はAMが拒否する場合がある。
        Result r = AM_DeleteUserTitle(MEDIATYPE_SD, OWN_TID);
        if (R_SUCCEEDED(r)) {
            set_status("このアプリを削除しました。終了します");
            quitApp = true;
        } else {
            set_status("自分を削除できませんでした (0x%08lx)。HOMEのデータ管理から消してください", r);
        }
        mode = 0;
    }
}

static void draw(void) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 7, 0.62f, COL_TEXT, "本体更新を消す");
    draw_text(330, 10, 0.45f, COL_GRAY, "v" APP_VERSION);

    char buf[512];
    if (mode == 3) {
        draw_text(12, 48, 0.55f, COL_YELLOW, "本当に消しますか？");
        draw_text(12, 78, 0.5f, COL_TEXT, confirmMsg);
        draw_text(12, 150, 0.5f, COL_GRAY, "消すと元に戻せません。");
        draw_text(12, 190, 0.55f, COL_ACCENT, "A: 消す    B: やめる");
    } else if (mode == 1) {
        snprintf(buf, sizeof(buf), "システム更新の待機データ: %lu件", pendingNum);
        draw_text(12, 44, 0.55f, COL_TEXT, buf);
        if (pendingNum == 0)
            draw_text(12, 80, 0.5f, COL_GREEN, "待機データがありません。");
        for (u32 i = 0; i < LIST_VISIBLE && i < pendingNum; i++) {
            snprintf(buf, sizeof(buf), "%016llX  v%u", pendingIds[i], pendingInfo[i].version);
            draw_text(16, 76 + i * 20, 0.48f, COL_TEXT, buf);
        }
        if (pendingNum > LIST_VISIBLE) {
            snprintf(buf, sizeof(buf), "...他 %lu件", pendingNum - LIST_VISIBLE);
            draw_text(16, 76 + LIST_VISIBLE * 20, 0.48f, COL_GRAY, buf);
        }
        draw_text(12, 212, 0.5f, COL_ACCENT, "A: 全部消す    B: 戻る");
    } else if (mode == 2) {
        draw_text(12, 44, 0.55f, COL_TEXT, "ゲームの更新データ");
        draw_text(12, 64, 0.45f, COL_GRAY, "ゲーム本体とセーブは消えません。");
        if (updateNum == 0)
            draw_text(12, 96, 0.5f, COL_GREEN, "更新データがありません。");
        for (int i = 0; i < LIST_VISIBLE && scroll + i < (int)updateNum; i++) {
            int idx = scroll + i;
            if (idx == sel) C2D_DrawRectSolid(8, 88 + i * 20 - 2, 0, 384, 20, COL_SEL);
            snprintf(buf, sizeof(buf), "%s %016llX v%u %lluKB",
                     idx == sel ? ">" : " ", updateIds[idx], updateInfo[idx].version,
                     (unsigned long long)(updateInfo[idx].size / 1024));
            draw_text(14, 88 + i * 20, 0.46f, idx == sel ? COL_YELLOW : COL_TEXT, buf);
            if (updateProduct[idx][0])
                draw_text(320, 88 + i * 20, 0.46f, COL_GRAY, updateProduct[idx]);
        }
        draw_text(12, 212, 0.5f, COL_ACCENT, "上下: 選択  A: 消す  B: 戻る");
    } else {
        snprintf(buf, sizeof(buf), "待機データ %lu件 / ゲーム更新 %lu件", pendingNum, updateNum);
        draw_text(12, 44, 0.55f, COL_TEXT, buf);
        static const char *items[] = {
            "システム更新の待機データを消す",
            "ゲームの更新データを消す",
        };
        for (int i = 0; i < 2; i++) {
            if (i == sel) C2D_DrawRectSolid(8, 78 + i * 26 - 2, 0, 384, 24, COL_SEL);
            snprintf(buf, sizeof(buf), "%s %s", i == sel ? ">" : " ", items[i]);
            draw_text(14, 78 + i * 26, 0.55f, i == sel ? COL_YELLOW : COL_TEXT, buf);
        }
        draw_text(12, 150, 0.45f, COL_GRAY, "使い捨てアプリです。終わったらXで自分を削除できます。");
        draw_text(12, 172, 0.45f, COL_GRAY, "システム必須タイトルは対象外です。");
        draw_text(12, 212, 0.5f, COL_ACCENT, "上下: 選択  A: 決定  X: 自分を削除  START: 終了");
    }

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    draw_text(10, 10, 0.48f, COL_GRAY, statusLine[0] ? statusLine : "Luma+内蔵機能はそのまま残ります");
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

    amOk = R_SUCCEEDED(amInit());
    if (!amOk) set_status("AMを開けませんでした");
    refresh_lists();

    while (aptMainLoop() && !quitApp) {
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();

        if (mode == 3) {
            if (down & KEY_A) do_confirm();
            else if (down & KEY_B) { mode = confirmKind == 1 ? 2 : (confirmKind == 0 ? 1 : 0); }
        } else if (mode == 1) {
            if (down & KEY_B) mode = 0;
            else if ((down & KEY_A) && pendingNum > 0) {
                confirmKind = 0;
                snprintf(confirmMsg, sizeof(confirmMsg),
                         "システム更新の待機データ %lu件を消します。\n更新をすすめる表示が消えます。", pendingNum);
                mode = 3;
            }
        } else if (mode == 2) {
            if (down & KEY_B) { mode = 0; sel = 0; }
            if ((repeat & KEY_DOWN) && sel + 1 < (int)updateNum) sel++;
            if ((repeat & KEY_UP) && sel > 0) sel--;
            if (sel < scroll) scroll = sel;
            if (sel >= scroll + LIST_VISIBLE) scroll = sel - LIST_VISIBLE + 1;
            if ((down & KEY_A) && updateNum > 0) {
                confirmKind = 1;
                snprintf(confirmMsg, sizeof(confirmMsg),
                         "%016llX v%u を消します。\nゲーム本体とセーブは消えません。",
                         updateIds[sel], updateInfo[sel].version);
                mode = 3;
            }
        } else {
            if (down & KEY_START) break;
            if ((repeat & KEY_DOWN) && sel < 1) sel++;
            if ((repeat & KEY_UP) && sel > 0) sel--;
            if (down & KEY_A) {
                refresh_lists();
                if (sel == 0) mode = 1;
                else { mode = 2; sel = 0; scroll = 0; }
            }
            if (down & KEY_X) {
                confirmKind = 2;
                snprintf(confirmMsg, sizeof(confirmMsg), "このアプリ自体を削除します。");
                mode = 3;
            }
            if (down & KEY_Y) { refresh_lists(); set_status("一覧を更新しました"); }
        }
        draw();
    }

    if (amOk) amExit();
    C2D_TextBufDelete(textBuf);
    C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
