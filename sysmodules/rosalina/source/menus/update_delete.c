/*
*   This file is part of Luma3DS (Luma+ fork)
*   Copyright (C) 2026 Luma+ contributors
*
*   This program is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// Luma+ update deletion:
//  (a) downloaded system-update pending titles on NAND (the update nag),
//      deleted one by one with AM_DeletePendingTitle after confirmation;
//  (b) game update titles (0004000E) on SD, chosen from a list and
//      deleted with AM_DeleteUserTitle (which refuses system titles).
// Game bodies (00040000), DLC (0004008C) and system titles are never
// listed. Every deletion needs an explicit confirmation screen.

#include <3ds.h>
#include <string.h>
#include "menus/update_delete.h"
#include "draw.h"
#include "menu.h"
#include "fmt.h"

#define MAX_PENDING 128
#define MAX_TITLES  1024
#define MAX_UPDATES 256
#define PAGE_SIZE   12

static u64 pendingIds[MAX_PENDING];
static AM_PendingTitleInfo pendingInfo[MAX_PENDING];
static u64 titleIds[MAX_TITLES];
static u64 updateIds[MAX_UPDATES];
static AM_TitleInfo updateInfo[MAX_UPDATES];

static void drawScreen(const char *title)
{
    Draw_Lock();
    Draw_ClearFramebuffer();
    Draw_DrawString(10, 10, COLOR_TITLE, title);
}

static void flushScreen(void)
{
    Draw_FlushFramebuffer();
    Draw_Unlock();
}

static void showMessage(const char *title, const char *msg)
{
    do
    {
        drawScreen(title);
        Draw_DrawString(10, 30, COLOR_WHITE, msg);
        Draw_DrawString(10, 30 + 6 * SPACING_Y, COLOR_WHITE, "B: 戻る");
        flushScreen();
    }
    while(!(waitInput() & KEY_B) && !menuShouldExit);
}

// Returns true only when A is pressed on the confirmation screen.
static bool confirmDelete(const char *title, const char *msg)
{
    while(!menuShouldExit)
    {
        drawScreen(title);
        Draw_DrawString(10, 30, COLOR_WHITE, msg);
        Draw_DrawString(10, 30 + 6 * SPACING_Y, COLOR_YELLOW, "本当に消しますか？");
        Draw_DrawString(10, 30 + 7 * SPACING_Y, COLOR_WHITE, "消すと元に戻せません。");
        Draw_DrawString(10, 30 + 9 * SPACING_Y, COLOR_WHITE, "A: 消す    B: やめる");
        flushScreen();

        u32 pressed = waitInput();
        if(pressed & KEY_A) return true;
        if(pressed & KEY_B) return false;
    }
    return false;
}

static void deleteSystemUpdatePending(void)
{
    Result res = amInit();
    if(R_FAILED(res))
    {
        char buf[128];
        sprintf(buf, "AMを開けませんでした (0x%08lx)。", res);
        showMessage("システム更新の待機データ", buf);
        return;
    }

    u32 num = 0;
    res = AM_GetNumPendingTitles(&num, MEDIATYPE_NAND);
    if(R_SUCCEEDED(res) && num > 0)
    {
        u32 want = num > MAX_PENDING ? MAX_PENDING : num;
        u32 read = 0;
        res = AM_GetPendingTitleList(&read, pendingIds, want, MEDIATYPE_NAND);
        if(R_SUCCEEDED(res))
        {
            num = read;
            AM_GetPendingTitleInfo(num, MEDIATYPE_NAND, pendingIds, pendingInfo);
        }
    }

    if(R_FAILED(res))
    {
        char buf[128];
        sprintf(buf, "一覧を取得できませんでした (0x%08lx)。", res);
        amExit();
        showMessage("システム更新の待機データ", buf);
        return;
    }
    if(num == 0)
    {
        amExit();
        showMessage("システム更新の待機データ", "待機データがありません。");
        return;
    }

    // List screen
    while(!menuShouldExit)
    {
        drawScreen("システム更新の待機データ");
        Draw_DrawFormattedString(10, 30, COLOR_WHITE, "待機データ: %lu件", num);
        u32 show = num > PAGE_SIZE ? PAGE_SIZE : num;
        for(u32 i = 0; i < show; i++)
            Draw_DrawFormattedString(10, 30 + (i + 2) * SPACING_Y, COLOR_WHITE,
                "%016llX v%u", pendingIds[i], pendingInfo[i].version);
        if(num > show)
            Draw_DrawFormattedString(10, 30 + (show + 2) * SPACING_Y, COLOR_WHITE, "...他 %lu件", num - show);
        Draw_DrawString(10, 30 + (PAGE_SIZE + 4) * SPACING_Y, COLOR_WHITE, "A: 全部消す    B: 戻る");
        flushScreen();

        u32 pressed = waitInput();
        if(pressed & KEY_B) break;
        if(pressed & KEY_A)
        {
            char msg[160];
            sprintf(msg, "システム更新の待機データ %lu件を消します。\n更新をすすめる表示が消えます。", num);
            if(confirmDelete("システム更新の待機データ", msg))
            {
                u32 ok = 0;
                Result lastErr = 0;
                for(u32 i = 0; i < num; i++)
                {
                    Result r = AM_DeletePendingTitle(MEDIATYPE_NAND, pendingIds[i]);
                    if(R_SUCCEEDED(r)) ok++;
                    else lastErr = r;
                }
                char buf[192];
                if(ok == num)
                    sprintf(buf, "成功しました (%lu件)。\n再起動してください。", ok);
                else
                    sprintf(buf, "%lu / %lu件 消しました。\n失敗 (0x%08lx)。再起動してください。", ok, num, lastErr);
                amExit();
                showMessage("システム更新の待機データ", buf);
                return;
            }
        }
    }
    amExit();
}

static void deleteGameUpdates(void)
{
    Result res = amInit();
    if(R_FAILED(res))
    {
        char buf[128];
        sprintf(buf, "AMを開けませんでした (0x%08lx)。", res);
        showMessage("ゲームの更新データ", buf);
        return;
    }

    while(!menuShouldExit)
    {
        u32 count = 0;
        res = AM_GetTitleCount(MEDIATYPE_SD, &count);
        u32 read = 0;
        if(R_SUCCEEDED(res))
        {
            if(count > MAX_TITLES) count = MAX_TITLES;
            res = AM_GetTitleList(&read, MEDIATYPE_SD, count, titleIds);
        }
        if(R_FAILED(res))
        {
            char buf[128];
            sprintf(buf, "一覧を取得できませんでした (0x%08lx)。", res);
            amExit();
            showMessage("ゲームの更新データ", buf);
            return;
        }

        // Only game update titles (0004000E) are ever listed.
        u32 num = 0;
        for(u32 i = 0; i < read && num < MAX_UPDATES; i++)
        {
            if((u32)(titleIds[i] >> 32) == 0x0004000E)
                updateIds[num++] = titleIds[i];
        }
        if(num == 0)
        {
            amExit();
            showMessage("ゲームの更新データ", "更新データがありません。");
            return;
        }
        AM_GetTitleInfo(MEDIATYPE_SD, num, updateIds, updateInfo);

        u32 sel = 0;
        bool deleted = false;
        while(!menuShouldExit && !deleted)
        {
            drawScreen("ゲームの更新データ");
            Draw_DrawString(10, 30, COLOR_WHITE, "上下で選択 Aで削除 Bで戻る");
            Draw_DrawString(10, 30 + SPACING_Y, COLOR_WHITE, "ゲーム本体とセーブは消えません。");
            u32 start = sel >= PAGE_SIZE ? sel - PAGE_SIZE + 1 : 0;
            for(u32 i = 0; i < PAGE_SIZE && start + i < num; i++)
            {
                u32 idx = start + i;
                char product[16] = {0};
                AM_GetTitleProductCode(MEDIATYPE_SD, updateIds[idx], product);
                product[15] = 0;
                Draw_DrawFormattedString(10, 30 + (i + 3) * SPACING_Y,
                    idx == sel ? COLOR_YELLOW : COLOR_WHITE,
                    "%s %016llX v%u %lluKB", idx == sel ? ">" : " ",
                    updateIds[idx], updateInfo[idx].version,
                    (unsigned long long)(updateInfo[idx].size / 1024));
                if(product[0] != 0)
                    Draw_DrawFormattedString(240, 30 + (i + 3) * SPACING_Y, COLOR_WHITE, "%s", product);
            }
            Draw_DrawFormattedString(10, 30 + (PAGE_SIZE + 4) * SPACING_Y, COLOR_WHITE, "%lu / %lu件", sel + 1, num);
            flushScreen();

            u32 pressed = waitInput();
            if(pressed & KEY_B) { amExit(); return; }
            if((pressed & KEY_DOWN) && sel + 1 < num) sel++;
            if((pressed & KEY_UP) && sel > 0) sel--;
            if(pressed & KEY_A)
            {
                char msg[192];
                sprintf(msg, "%016llX v%u を消します。\nゲーム本体とセーブは消えません。",
                        updateIds[sel], updateInfo[sel].version);
                if(confirmDelete("ゲームの更新データ", msg))
                {
                    // AM_DeleteUserTitle refuses system titles: extra safety.
                    Result r = AM_DeleteUserTitle(MEDIATYPE_SD, updateIds[sel]);
                    char buf[160];
                    if(R_SUCCEEDED(r))
                        sprintf(buf, "成功しました。\n再起動してください。");
                    else
                        sprintf(buf, "失敗しました (0x%08lx)。", r);
                    showMessage("ゲームの更新データ", buf);
                    deleted = true; // refresh the list
                }
            }
        }
    }
    amExit();
}

void MiscellaneousMenu_DeleteUpdates(void)
{
    u32 sel = 0;
    static const char *items[] = {
        "システム更新の待機データを消す",
        "ゲームの更新データを消す",
    };

    while(!menuShouldExit)
    {
        drawScreen("アップデートを消す");
        for(u32 i = 0; i < 2; i++)
            Draw_DrawFormattedString(10, 30 + i * SPACING_Y,
                i == sel ? COLOR_YELLOW : COLOR_WHITE, "%s %s", i == sel ? ">" : " ", items[i]);
        Draw_DrawString(10, 30 + 4 * SPACING_Y, COLOR_WHITE, "システム必須タイトルは対象外です。");
        Draw_DrawString(10, 30 + 6 * SPACING_Y, COLOR_WHITE, "上下で選択 Aで決定 Bで戻る");
        flushScreen();

        u32 pressed = waitInput();
        if(pressed & KEY_B) break;
        if((pressed & KEY_DOWN) && sel < 1) sel++;
        if((pressed & KEY_UP) && sel > 0) sel--;
        if(pressed & KEY_A)
        {
            if(sel == 0) deleteSystemUpdatePending();
            else deleteGameUpdates();
        }
    }
}

// Luma+ 1.3.0: automatic deletion of system-update pending titles.
// Runs in its own low-priority thread: once shortly after boot (so an
// already-downloaded update nag is removed) and then periodically
// (in case something downloads pending titles again while running).
// Only NAND pending titles are touched, exactly like the manual menu
// above; installed titles, game bodies and saves are never deleted.
// Everything is best-effort and silent: any failure just retries on
// the next pass. Controlled by the AUTODELETEUPDATE config bit
// (default ON, see arm9 config parsing).
#include "MyThread.h"
#include "luma_config.h"

static MyThread autoDeleteThread;
static u8 CTR_ALIGN(0x1000) autoDeleteThreadStack[0x2000];

static u32 configBits(void)
{
    s64 out = 0;
    if (R_FAILED(svcGetSystemInfo(&out, 0x10000, 3)))
        return 0;
    return (u32)out;
}

static bool autoDeleteEnabled(void)
{
    // Luma+ 1.5.3: BLOCKUPDATENOTIFY no longer blocks nim (that froze
    // the boot); it enables this pending-title deletion instead.
    u32 bits = configBits();
    return ((bits >> AUTODELETEUPDATE) & 1) || ((bits >> BLOCKUPDATENOTIFY) & 1);
}

static bool blockNotifyEnabled(void)
{
    return (configBits() >> BLOCKUPDATENOTIFY) & 1;
}

static void autoDeletePendingOnce(void)
{
    if (R_FAILED(amInit()))
        return;

    u32 num = 0;
    if (R_SUCCEEDED(AM_GetNumPendingTitles(&num, MEDIATYPE_NAND)) && num > 0)
    {
        // Delete in batches until none are left (or a batch makes no
        // progress, to avoid spinning on a stubborn title).
        for (u32 pass = 0; pass < 16 && num > 0; pass++)
        {
            u32 want = num > MAX_PENDING ? MAX_PENDING : num;
            u32 read = 0;
            if (R_FAILED(AM_GetPendingTitleList(&read, pendingIds, want, MEDIATYPE_NAND)) || read == 0)
                break;
            u32 deleted = 0;
            for (u32 i = 0; i < read; i++)
                if (R_SUCCEEDED(AM_DeletePendingTitle(MEDIATYPE_NAND, pendingIds[i])))
                    deleted++;
            if (deleted == 0)
                break;
            num = 0;
            if (R_FAILED(AM_GetNumPendingTitles(&num, MEDIATYPE_NAND)))
                break;
        }
    }
    amExit();
}

static void autoDeleteThreadMain(void)
{
    // Wait for the system to settle after boot before touching AM.
    svcSleepThread(45LL * 1000 * 1000 * 1000); // Luma+ 1.5.3: keep AM work off the HOME boot path
    while (true)
    {
        if (autoDeleteEnabled())
            autoDeletePendingOnce();
        // Re-check every minute when the notice block is on (so a
        // freshly downloaded notice disappears quickly), else 5 min.
        svcSleepThread((blockNotifyEnabled() ? 60LL : 300LL) * 1000 * 1000 * 1000);
    }
}

void UpdateDelete_StartAutoDeleteThread(void)
{
    // Low priority, core 1: must never disturb games or the menu.
    (void)MyThread_Create(&autoDeleteThread, autoDeleteThreadMain,
                          autoDeleteThreadStack, sizeof(autoDeleteThreadStack), 0x30, 1);
}
