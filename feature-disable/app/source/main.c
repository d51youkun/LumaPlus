// 機能無効化 for Luma+
// v1.1.0: Luma+側で無効化機能(eShop無効化/ソフト更新遮断/
// 待機データ自動削除/「安全に使用するために」非表示)を全て削除したため、
// 切り替えられる項目はもう無い。効かない項目をメニューに出さない方針で、
// 項目一覧は空にし、その旨だけを表示する。設定ファイルには触らない。
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>

#include <stdbool.h>

#define APP_VERSION "1.1.0"

static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;

#define COL_BG     C2D_Color32(0x14, 0x1B, 0x2E, 0xFF)
#define COL_BG2    C2D_Color32(0x0E, 0x13, 0x20, 0xFF)
#define COL_HEAD   C2D_Color32(0x1D, 0x2A, 0x47, 0xFF)
#define COL_ACCENT C2D_Color32(0x7F, 0xC8, 0xFF, 0xFF)
#define COL_TEXT   C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define COL_GRAY   C2D_Color32(0xAA, 0xBB, 0xCC, 0xFF)
#define COL_YELLOW C2D_Color32(0xFF, 0xE0, 0x8A, 0xFF)

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static void draw(void) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 7, 0.62f, COL_TEXT, "機能無効化");
    draw_text(330, 10, 0.45f, COL_GRAY, "v" APP_VERSION);

    draw_text(12, 56, 0.56f, COL_YELLOW, "切り替えられる項目はありません");
    draw_text(12, 92, 0.48f, COL_TEXT,
              "eShop無効化・ソフト更新のおしらせ遮断・");
    draw_text(12, 116, 0.48f, COL_TEXT,
              "待機データ自動削除・「安全に使用するために」");
    draw_text(12, 140, 0.48f, COL_TEXT,
              "非表示は、Luma+側から削除されました。");
    draw_text(12, 176, 0.48f, COL_GRAY,
              "効かない項目はメニューに出しません。");
    draw_text(12, 212, 0.5f, COL_ACCENT, "START / B: 終了");

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    draw_text(10, 8, 0.48f, COL_GRAY, "設定ファイルには触りません");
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
    textBuf = C2D_TextBufNew(8192);

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & (KEY_START | KEY_B)) break;
        draw();
    }

    C2D_TextBufDelete(textBuf);
    C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
