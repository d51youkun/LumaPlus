// Luma+ modification: see LUMAPLUS_CHANGES.md in the libctrpf root.
#include "types.h"
#include "CTRPluginFrameworkImpl/Graphics/Renderer.hpp"
#include "CTRPluginFrameworkImpl/Graphics/PrivColor.hpp"
#include "CTRPluginFrameworkImpl/System/Screen.hpp"
#include "font6x10Linux.h"
#include "CTRPluginFrameworkImpl/Graphics/Font.hpp" // Luma+: UTF-8 fallback

namespace CTRPluginFramework
{
    void Renderer::DrawPixel(int posX, int posY, const Color& color)
    {
        ScreenImpl  *screen = GetContext()->screen;

        PrivColor::ToFramebuffer(screen->GetLeftFrameBuffer(posX, posY), color);
    }

    void Renderer::ReadPixel(int posX, int posY, Color &colorOut)
    {
        ScreenImpl  *screen = GetContext()->screen;

        colorOut = PrivColor::FromFramebuffer(screen->GetLeftFrameBuffer(posX, posY));
    }

    // Draw Character without background
    void     Renderer::DrawCharacter(int c, int posX, int posY, const Color &fg)
    {
        ScreenImpl  *screen = GetContext()->screen;

        u32 stride = screen->GetStride();
        //u32 bpp = screen->GetBytesPerPixel();
        int posXX = posX - 10;
        int posYY = posY;

        c *= 10;
        const u8 *charInFont = font + c;

        for (int yy = 0; yy < 10; ++yy)
        {
            u8  charPos = *charInFont++;
            u8  *fb = screen->GetLeftFrameBuffer(posX, posY++);

            for (int xx = 6; xx > 0; --xx)
            {
                if ((charPos >> xx) & 1)
                    PrivColor::ToFramebuffer(fb, fg);
                fb += stride;
            }
        }

        if (screen->Is3DEnabled())
        {
            charInFont -= 10;
            for (int yy = 0; yy < 10; ++yy)
            {
                u8  charPos = *charInFont++;
                u8  *fb = screen->GetRightFrameBuffer(posXX, posYY++);

                for (int xx = 6; xx > 0; --xx)
                {
                    if ((charPos >> xx) & 1)
                        PrivColor::ToFramebuffer(fb, fg);
                    fb += stride;
                }
            }
        }
    }

    // Draw Character with background
    void     Renderer::DrawCharacter(int c, int posX, int posY, const Color &fg, const Color &bg)
    {
        ScreenImpl  *screen = GetContext()->screen;

        u32 stride = screen->GetStride();
        //u32 bpp = screen->GetBytesPerPixel();
        int posXX = posX - 10;
        int posYY = posY;

        c *= 10;
        const u8 *charInFont = font + c;

        for (int yy = 0; yy < 10; ++yy)
        {
            u8  charPos = *charInFont++;
            u8  *fb = screen->GetLeftFrameBuffer(posX, posY++);

            for (int xx = 6; xx > 0; --xx)
            {
                if ((charPos >> xx) & 1) {
                    PrivColor::ToFramebuffer(fb, fg);
                } else if (bg.a != 0) {
                    PrivColor::ToFramebuffer(fb, bg);
                }

                fb += stride;
            }
        }

        if (screen->Is3DEnabled())
        {
            charInFont -= 10;

            for (int yy = 0; yy < 10; ++yy)
            {
                u8  charPos = *charInFont++;
                u8  *fb = screen->GetRightFrameBuffer(posXX, posYY++);

                for (int xx = 6; xx > 0; --xx)
                {
                    if ((charPos >> xx) & 1) {
                        PrivColor::ToFramebuffer(fb, fg);
                    } else if (bg.a != 0) {
                        PrivColor::ToFramebuffer(fb, bg);
                    }
                    fb += stride;
                }
            }
        }
    }

    // Luma+: DrawString uses the 6x10 ASCII font, which garbled any
    // non-ASCII byte. UTF-8 sequences (Japanese UI text, cheat names,
    // Japanese paths shown in the Action Replay screen, OSD messages)
    // are now drawn with the shared system font instead, like
    // DrawSysString does. ASCII rendering is unchanged. The system
    // glyph is 16px tall vs 10px here, so it is shifted up 3px to
    // roughly center it on the line; in tight 15px-high buttons it may
    // stick out by a pixel, which is still far more readable than
    // mojibake.
    static int  DrawUtf8Glyph(const char *&str, int posX, int posY, Color fg)
    {
        u8 *p = reinterpret_cast<u8 *>(const_cast<char *>(str));
        Glyph *glyph = Font::GetGlyph(p);
        str = reinterpret_cast<const char *>(p);
        if (glyph == nullptr)
            return (posX + 6);
        return (Renderer::DrawGlyph(glyph, posX, posY - 3, fg));
    }

    int    Renderer::DrawString(const char *str, int posX, int &posY, Color fg)
    {
        Color bak = fg;

        while (*str)
        {
            u8 c = *str++;

            if (c == 0x18)
            {
                fg = bak;
                continue;
            }
            if (c == 0x1B)
            {
                fg.r = *str++;
                fg.g = *str++;
                fg.b = *str++;
                continue;
            }
            if (c == 0xFF) ///< Lazy fix for 0x18 arrow symbol
                c = 0x18;
            if (c == 0xFE) ///< Lazy fix for 0x1B arrow symbol
                c = 0x1B;
            if (c >= 0x80) ///< Luma+: UTF-8 (Japanese) via system font
            {
                --str;
                posX = DrawUtf8Glyph(str, posX, posY, fg);
                continue;
            }
            DrawCharacter(c, posX, posY, fg);
            posX += 6;
        }
        posY += 10;
        return (posY);
    }

    int    Renderer::DrawString(const char *str, int posX, int &posY, Color fg, Color bg)
    {
        ScreenImpl  *screen = GetContext()->screen;

        u32 bpp = screen->GetBytesPerPixel();
        Color bak = fg;

        if (bg.a != 0) {
            for (int i = 0; i < 2; i++)
            {
                u8 *fb = screen->GetLeftFrameBuffer(posX + i, posY);
                for (int y = 0; y < 10; y++)
                {
                    PrivColor::ToFramebuffer(fb, bg);
                    fb -= bpp;
                }
            }

            if (screen->Is3DEnabled())
            {
                for (int i = 0; i < 2; i++)
                {
                    u8 *fb = screen->GetRightFrameBuffer(posX - 10 + i, posY);
                    for (int y = 0; y < 10; y++)
                    {
                        PrivColor::ToFramebuffer(fb, bg);
                        fb -= bpp;
                    }
                }
            }
        }

        posX += 2;
        while (*str)
        {
            u8 c = *str++;

            if (c == 0x18)
            {
                fg = bak;
                continue;
            }
            if (c == 0x1B)
            {
                fg.r = *str++;
                fg.g = *str++;
                fg.b = *str++;
                continue;
            }
            if (c == 0xFF) ///< Lazy fix for 0x18 arrow symbol
                c = 0x18;
            if (c == 0xFE) ///< Lazy fix for 0x1B arrow symbol
                c = 0x1B;
            if (c >= 0x80) ///< Luma+: UTF-8 (Japanese) via system font
            {
                --str;
                posX = DrawUtf8Glyph(str, posX, posY, fg);
                continue;
            }
            DrawCharacter(c, posX, posY, fg, bg);
            posX += 6;
        }
        posY += 10;
        return (posY);
    }

    u32     Renderer::LinuxFontSize(const char* str)
    {
        u32 size = 0;

        for (; *str; str++)
        {
            u8 c = static_cast<u8>(*str);
            if (c == 0x1B)
                str += 3;
            else if (c == 0x18)
                continue;
            else if (c >= 0x80) ///< Luma+: UTF-8 glyph advance, not 6px/byte
            {
                u8 *p = reinterpret_cast<u8 *>(const_cast<char *>(str));
                Glyph *glyph = Font::GetGlyph(p);
                size += glyph ? static_cast<u32>(glyph->xAdvance) : 14;
                str = reinterpret_cast<const char *>(p) - 1;
            }
            else
                size += 6;
        }

        return (size);
    }
}
