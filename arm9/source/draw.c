/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2020 Aurora Wright, TuxSH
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
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

/*
*   Code to print to the screen by mid-kid @CakesFW
*   https://github.com/mid-kid/CakesForeveryWan
*/

#include "draw.h"
#include "memory.h"
#include "screen.h"
#include "utils.h"
#include "fs.h"
#include "fmt.h"
#include "font.h"
#include "font_jp.h"
#include "config.h"

bool loadSplash(void)
{
    // Luma+: Japanese names first, legacy splash*.bin via fileRead fallback
    static const char *topSplashFile = "起動画面.bin",
                      *bottomSplashFile = "起動画面_下.bin";

    bool isTopSplashValid = getFileSize(topSplashFile) == SCREEN_TOP_FBSIZE,
         isBottomSplashValid = getFileSize(bottomSplashFile) == SCREEN_BOTTOM_FBSIZE;

    //Don't delay boot nor init the screens if no splash images or invalid splash images are on the SD
    if(!isTopSplashValid && !isBottomSplashValid) return false;

    initScreens();

    if(isTopSplashValid) isTopSplashValid = fileRead(fbs[1].top_left, topSplashFile, SCREEN_TOP_FBSIZE) == SCREEN_TOP_FBSIZE;
    if(isBottomSplashValid) isBottomSplashValid = fileRead(fbs[1].bottom, bottomSplashFile, SCREEN_BOTTOM_FBSIZE) == SCREEN_BOTTOM_FBSIZE;

    if(!isTopSplashValid && !isBottomSplashValid) return false;

    swapFramebuffers(true);

    // Luma+ 1.3.0 boot speed: never hold the splash longer than
    // 500ms, whatever splash_duration_ms says (old default 3000).
    wait(configData.splashDurationMsec > 500 ? 500 : configData.splashDurationMsec);

    return true;
}

void drawCharacter(bool isTopScreen, u32 posX, u32 posY, u32 color, char character)
{
    u8 *select = isTopScreen ? fbs[0].top_left : fbs[0].bottom;

    for(u32 y = 0; y < 10; y++)
    {
        char charPos = font[(u8)character * 10 + y];

        for(u32 x = 0; x < 6; x++)
            if(((charPos >> (6 - x)) & 1) == 1)
            {
                u32 screenPos = ((posX + x) * SCREEN_HEIGHT * 3 + (SCREEN_HEIGHT - y - posY - 1) * 3);

                select[screenPos] = color >> 16;
                select[screenPos + 1] = color >> 8;
                select[screenPos + 2] = color;
            }
    }
}

// Luma+ Japanese text: UTF-8 decode + 12x10 wide glyphs (2 cells),
// same subset font and metrics as Rosalina. Unknown codepoints: tofu.
static void drawWideCharacter(bool isTopScreen, u32 posX, u32 posY, u32 color, u32 codepoint)
{
    u8 *select = isTopScreen ? fbs[0].top_left : fbs[0].bottom;

    const u8 *glyph = NULL;
    u32 lo = 0, hi = FONT_JP_COUNT;
    while(lo < hi)
    {
        u32 mid = (lo + hi) / 2;
        if(fontJpCodepoints[mid] < codepoint) lo = mid + 1;
        else if(fontJpCodepoints[mid] > codepoint) hi = mid;
        else { glyph = fontJpGlyphs[mid]; break; }
    }

    for(u32 y = 0; y < 10; y++)
        for(u32 x = 0; x < 12; x++)
        {
            bool on;
            if(glyph != NULL)
                on = (glyph[y * 2 + x / 8] >> (7 - x % 8)) & 1;
            else
                on = y == 0 || y == 9 || x == 0 || x == 11;
            if(on)
            {
                u32 screenPos = ((posX + x) * SCREEN_HEIGHT * 3 + (SCREEN_HEIGHT - y - posY - 1) * 3);
                select[screenPos] = color >> 16;
                select[screenPos + 1] = color >> 8;
                select[screenPos + 2] = color;
            }
        }
}

u32 drawString(bool isTopScreen, u32 posX, u32 posY, u32 color, const char *string)
{
    u32 maxCells = ((isTopScreen ? SCREEN_TOP_WIDTH : SCREEN_BOTTOM_WIDTH) - posX) / SPACING_X;
    for(u32 i = 0, line_i = 0; string[i] != 0; )
    {
        u8 c = (u8)string[i];
        if(c == '\n')
        {
            posY += SPACING_Y;
            line_i = 0;
            i++;
            continue;
        }
        if(c == '\t')
        {
            line_i += 2;
            i++;
            continue;
        }

        u32 codepoint = c, width = 1, advance = 1;
        if(c >= 0xC0 && c < 0xE0 && (string[i + 1] & 0xC0) == 0x80)
        {
            codepoint = ((c & 0x1F) << 6) | (string[i + 1] & 0x3F);
            width = 2; advance = 2;
        }
        else if(c >= 0xE0 && c < 0xF0 && (string[i + 1] & 0xC0) == 0x80 && (string[i + 2] & 0xC0) == 0x80)
        {
            codepoint = ((c & 0x0F) << 12) | ((string[i + 1] & 0x3F) << 6) | (string[i + 2] & 0x3F);
            width = 2; advance = 3;
        }
        else if(c >= 0xF0 && (string[i + 1] & 0xC0) == 0x80)
        {
            codepoint = 0xFFFD;
            width = 2;
            advance = 1;
            while((string[i + advance] & 0xC0) == 0x80) advance++;
        }
        else if(c >= 0x80)
        {
            codepoint = 0xFFFD;
            width = 1; advance = 1;
        }

        //Make sure we never get out of the screen
        if(line_i + width > maxCells)
        {
            posY += SPACING_Y;
            line_i = 1; //Little offset so we know the same string continues
            if(c == ' ') { i++; continue; }
        }

        if(width == 2)
            drawWideCharacter(isTopScreen, posX + line_i * SPACING_X, posY, color, codepoint);
        else
            drawCharacter(isTopScreen, posX + line_i * SPACING_X, posY, color, (char)c);

        line_i += width;
        i += advance;
    }

    return posY;
}

u32 drawFormattedString(bool isTopScreen, u32 posX, u32 posY, u32 color, const char *fmt, ...)
{
    char buf[DRAW_MAX_FORMATTED_STRING_SIZE + 1];
    va_list args;
    va_start(args, fmt);
    vsprintf(buf, fmt, args);
    va_end(args);

    return drawString(isTopScreen, posX, posY, color, buf);
}
