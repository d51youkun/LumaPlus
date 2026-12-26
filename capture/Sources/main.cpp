// Luma+ screen capture plugin (default.3gx, all titles)
//
// Based on the Luma+ default plugin (cheat menu, SELECT) plus video
// recording: L + DPadDown + START toggles recording. Both screens are
// stacked (top 400x240 over bottom 320x240 centered) into a 400x480
// MJPEG AVI at 15 fps (no audio), saved to sdmc:/video/.
// Links against libctrpf (CTRPluginFramework, The Pixellizer Group).

#include <3ds.h>
#include "csvc.h"
#include <CTRPluginFramework.hpp>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "jpeg.hpp"

namespace CTRPluginFramework
{
    namespace
    {
        // ---------- NFC touchscreen patch (from Luma+ default plugin) ----------
        u32 *g_nfcPatchAddress = nullptr;
        u32  g_nfcOriginal     = 0;

        void ToggleNfcTouchscreenPatch(void)
        {
            if (g_nfcPatchAddress != nullptr && g_nfcOriginal != 0)
            {
                *g_nfcPatchAddress = g_nfcOriginal;
                return;
            }
            static const std::vector<u32> pattern =
            {
                0xE59F10C0, 0xE5840004, 0xE5841000, 0xE5DD0000,
                0xE5C40008, 0xE28DD03C, 0xE8BD80F0, 0xE5D51001,
                0xE1D400D4, 0xE3510003, 0x159F0034, 0x1A000003
            };
            Handle process = 0;
            if (R_FAILED(svcOpenProcess(&process, 16)))
                return;
            s64 textSize = 0, textAddr = 0;
            svcGetProcessInfo(&textSize, process, 0x10002);
            svcGetProcessInfo(&textAddr, process, 0x10005);
            if (R_SUCCEEDED(svcMapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x14000000,
                                                  process, static_cast<u32>(textAddr),
                                                  static_cast<u32>(textSize), static_cast<MapExFlags>(0))))
            {
                u32 *found = reinterpret_cast<u32 *>(
                    Utils::Search<u32>(0x14000000, static_cast<u32>(textSize), pattern));
                if (found != nullptr)
                {
                    g_nfcOriginal     = found[13];
                    g_nfcPatchAddress = reinterpret_cast<u32 *>(PA_FROM_VA(found + 13));
                    found[13]         = 0xE1A00000; // NOP
                }
                svcUnmapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x14000000,
                                        static_cast<u32>(textSize));
            }
            svcCloseHandle(process);
        }

        // ---------- Screen recording ----------
        constexpr int   kWidth = 400, kHeight = 480, kFps = 15;
        constexpr u32   kHotkey = Key::L | Key::DPadDown | Key::Start;

        struct Slot
        {
            u8  top[400 * 240 * 4];
            u8  bottom[320 * 240 * 4];
            u32 topStride, topFormat, botStride, botFormat;
            volatile int state; // 0 free, 1 filling, 2 ready, 3 encoding
            bool hasTop, hasBottom;
        };
        Slot *g_slots = nullptr;   // allocated on record start
        u8   *g_rgb = nullptr;

        volatile bool g_recording = false;
        volatile bool g_stopRequested = false;
        u32           g_frameCounter = 0;
        u32           g_lastToggleFrame = 0;
        FILE         *g_file = nullptr;
        std::string   g_fileName;
        u32           g_framesWritten = 0;
        u32           g_moviDataSize = 0; // bytes of chunks inside movi list
        std::vector<u32> g_index;        // offset,size pairs (offset rel. to movi data start - 4)
        Thread        g_thread = nullptr;
        LightEvent    g_wakeEvent;
        bool          g_eventReady = false;

        void PutU32(FILE *f, u32 v) { fwrite(&v, 4, 1, f); }
        void PutU16(FILE *f, u16 v) { fwrite(&v, 2, 1, f); }
        void PutTag(FILE *f, const char *t) { fwrite(t, 4, 1, f); }

        // Header size is fixed; totals patched on stop.
        // Layout offsets: RIFF size@4, avih totalFrames@48, strh length@140,
        // movi list size@216, movi data starts@224.
        void WriteAviHeader(FILE *f)
        {
            PutTag(f, "RIFF"); PutU32(f, 0); PutTag(f, "AVI ");
            PutTag(f, "LIST"); PutU32(f, 192); PutTag(f, "hdrl");
            PutTag(f, "avih"); PutU32(f, 56);
            PutU32(f, 1000000 / kFps);          // microsec per frame
            PutU32(f, 0);                       // max bytes/sec
            PutU32(f, 0);                       // padding
            PutU32(f, 0x10);                    // flags: has index
            PutU32(f, 0);                       // total frames (patch)
            PutU32(f, 0);                       // initial frames
            PutU32(f, 1);                       // streams
            PutU32(f, 0);                       // suggested buffer
            PutU32(f, kWidth); PutU32(f, kHeight);
            PutU32(f, 0); PutU32(f, 0); PutU32(f, 0); PutU32(f, 0);
            PutTag(f, "LIST"); PutU32(f, 116); PutTag(f, "strl");
            PutTag(f, "strh"); PutU32(f, 56);
            PutTag(f, "vids"); PutTag(f, "MJPG");
            PutU32(f, 0); PutU32(f, 0); PutU32(f, 0);
            PutU32(f, 1);                       // scale
            PutU32(f, kFps);                    // rate
            PutU32(f, 0);                       // start
            PutU32(f, 0);                       // length (patch)
            PutU32(f, 0);                       // suggested buffer
            PutU32(f, 0xFFFFFFFF);              // quality
            PutU32(f, 0);                       // sample size
            PutU16(f, 0); PutU16(f, 0); PutU16(f, kWidth); PutU16(f, kHeight);
            PutTag(f, "strf"); PutU32(f, 40);
            PutU32(f, 40); PutU32(f, kWidth); PutU32(f, kHeight);
            PutU16(f, 1); PutU16(f, 24);
            PutTag(f, "MJPG");
            PutU32(f, kWidth * kHeight * 3);
            PutU32(f, 0); PutU32(f, 0); PutU32(f, 0); PutU32(f, 0);
            PutTag(f, "LIST"); PutU32(f, 0); PutTag(f, "movi"); // size patched
        }

        void PatchU32(FILE *f, long offset, u32 v)
        {
            fseek(f, offset, SEEK_SET);
            fwrite(&v, 4, 1, f);
        }

        void ConvertScreen(const u8 *src, u32 stride, u32 format, int width,
                           int dstX, int dstY)
        {
            // Framebuffer is rotated: pixel(x,y) at src + x*stride + (239-y)*bpp
            for (int y = 0; y < 240; y++)
            {
                u8 *dst = g_rgb + ((dstY + y) * kWidth + dstX) * 3;
                const u8 *col = src + (239 - y) * ((format == 0) ? 4 : (format == 1) ? 3 : 2);
                for (int x = 0; x < width; x++, dst += 3)
                {
                    const u8 *p = col + x * stride;
                    switch (format)
                    {
                        case 0: dst[0] = p[3]; dst[1] = p[2]; dst[2] = p[1]; break; // RGBA8: A,B,G,R
                        case 1: dst[0] = p[2]; dst[1] = p[1]; dst[2] = p[0]; break; // BGR8
                        case 2: { u16 c = p[0] | (p[1] << 8);
                                  dst[0] = (c >> 8) & 0xF8; dst[1] = (c >> 3) & 0xFC; dst[2] = (c << 3) & 0xF8; } break;
                        case 3: { u16 c = p[0] | (p[1] << 8);
                                  dst[0] = (c >> 8) & 0xF8; dst[1] = (c >> 3) & 0xF8; dst[2] = (c << 2) & 0xF8; } break;
                        default: { u16 c = p[0] | (p[1] << 8);
                                  dst[0] = (c >> 8) & 0xF0; dst[1] = (c >> 4) & 0xF0; dst[2] = c & 0xF0; } break;
                    }
                }
            }
        }

        void EncoderThread(void *)
        {
            std::vector<u8> jpg;
            jpg.reserve(128 * 1024);
            while (!g_stopRequested)
            {
                Slot *slot = nullptr;
                for (int i = 0; i < 2; i++)
                    if (g_slots[i].state == 2) { slot = &g_slots[i]; break; }
                if (!slot)
                {
                    LightEvent_Wait(&g_wakeEvent);
                    LightEvent_Clear(&g_wakeEvent);
                    continue;
                }
                slot->state = 3;
                memset(g_rgb, 0, kWidth * kHeight * 3);
                ConvertScreen(slot->top, slot->topStride, slot->topFormat, 400, 0, 0);
                ConvertScreen(slot->bottom, slot->botStride, slot->botFormat, 320, 40, 240);
                slot->state = 0;
                slot->hasTop = slot->hasBottom = false;

                if (g_file && JpegEnc::Encode(g_rgb, kWidth, kHeight, 75, jpg))
                {
                    u32 chunkSize = (u32)jpg.size();
                    u32 padded = (chunkSize + 1) & ~1u;
                    g_index.push_back(g_moviDataSize + 4); // offset from 'movi' tag
                    g_index.push_back(chunkSize);
                    PutTag(g_file, "00dc");
                    PutU32(g_file, chunkSize);
                    fwrite(jpg.data(), 1, chunkSize, g_file);
                    if (padded != chunkSize) fputc(0, g_file);
                    g_moviDataSize += 8 + padded;
                    g_framesWritten++;
                }
            }
        }

        bool StartRecording(void)
        {
            Directory::Create("sdmc:/video");
            time_t t = time(nullptr);
            struct tm *tmv = localtime(&t);
            char name[96];
            for (int n = 0; n < 100; n++)
            {
                if (n == 0)
                    snprintf(name, sizeof(name), "sdmc:/video/rec_%04d%02d%02d_%02d%02d%02d.avi",
                             tmv->tm_year + 1900, tmv->tm_mon + 1, tmv->tm_mday,
                             tmv->tm_hour, tmv->tm_min, tmv->tm_sec);
                else
                    snprintf(name, sizeof(name), "sdmc:/video/rec_%04d%02d%02d_%02d%02d%02d_%d.avi",
                             tmv->tm_year + 1900, tmv->tm_mon + 1, tmv->tm_mday,
                             tmv->tm_hour, tmv->tm_min, tmv->tm_sec, n);
                FILE *probe = fopen(name, "rb");
                if (!probe) break;
                fclose(probe);
            }
            g_file = fopen(name, "wb");
            if (!g_file)
                return false;
            g_fileName = name;
            if (!g_slots) g_slots = new Slot[2];
            if (!g_rgb) g_rgb = new u8[kWidth * kHeight * 3];
            g_framesWritten = 0;
            g_moviDataSize = 0;
            g_index.clear();
            for (int i = 0; i < 2; i++)
            {
                g_slots[i].state = 0;
                g_slots[i].hasTop = g_slots[i].hasBottom = false;
            }
            WriteAviHeader(g_file);
            if (!g_eventReady)
            {
                LightEvent_Init(&g_wakeEvent, RESET_STICKY);
                g_eventReady = true;
            }
            g_stopRequested = false;
            g_thread = threadCreate(EncoderThread, nullptr, 64 * 1024, 0x30, -2, false);
            if (!g_thread)
            {
                fclose(g_file);
                g_file = nullptr;
                return false;
            }
            g_recording = true;
            return true;
        }

        void StopRecording(void)
        {
            g_recording = false;
            g_stopRequested = true;
            LightEvent_Signal(&g_wakeEvent);
            if (g_thread)
            {
                threadJoin(g_thread, U64_MAX);
                threadFree(g_thread);
                g_thread = nullptr;
            }
            if (g_file)
            {
                // idx1
                PutTag(g_file, "idx1");
                PutU32(g_file, g_framesWritten * 16);
                for (u32 i = 0; i < g_framesWritten; i++)
                {
                    PutTag(g_file, "00dc");
                    PutU32(g_file, 0x10); // keyframe
                    PutU32(g_file, g_index[i * 2]);
                    PutU32(g_file, g_index[i * 2 + 1]);
                }
                long fileSize = ftell(g_file);
                PatchU32(g_file, 4, (u32)fileSize - 8);          // RIFF size
                PatchU32(g_file, 48, g_framesWritten);           // avih total frames
                PatchU32(g_file, 140, g_framesWritten);          // strh length
                PatchU32(g_file, 216, g_moviDataSize + 4);       // movi list size
                fclose(g_file);
                g_file = nullptr;
            }
        }

        bool CaptureCallback(const Screen &screen)
        {
            if (screen.IsTop)
            {
                g_frameCounter++;
                if (Controller::IsKeysPressed(kHotkey) &&
                    g_frameCounter - g_lastToggleFrame > 30)
                {
                    g_lastToggleFrame = g_frameCounter;
                    if (g_recording)
                    {
                        StopRecording();
                        OSD::Notify("録画停止: " + g_fileName.substr(11));
                    }
                    else if (StartRecording())
                        OSD::Notify("録画開始 (L+下+STARTで停止)");
                    else
                        OSD::Notify("録画を開始できませんでした", Color::Red);
                }
            }

            if (g_recording && (g_frameCounter % 4) == 0)
            {
                // Find slot being filled or a free one
                Slot *slot = nullptr;
                for (int i = 0; i < 2; i++)
                    if (g_slots[i].state == 1) { slot = &g_slots[i]; break; }
                if (!slot)
                    for (int i = 0; i < 2; i++)
                        if (g_slots[i].state == 0) { slot = &g_slots[i]; slot->state = 1; break; }
                if (slot)
                {
                    if (screen.IsTop && !slot->hasTop)
                    {
                        memcpy(slot->top, (const void *)screen.LeftFramebuffer,
                               400 * screen.Stride > sizeof(slot->top) ? sizeof(slot->top) : 400 * screen.Stride);
                        slot->topStride = screen.Stride;
                        slot->topFormat = (u32)screen.Format & 7;
                        slot->hasTop = true;
                    }
                    else if (!screen.IsTop && !slot->hasBottom)
                    {
                        memcpy(slot->bottom, (const void *)screen.LeftFramebuffer,
                               320 * screen.Stride > sizeof(slot->bottom) ? sizeof(slot->bottom) : 320 * screen.Stride);
                        slot->botStride = screen.Stride;
                        slot->botFormat = (u32)screen.Format & 7;
                        slot->hasBottom = true;
                    }
                    if (slot->hasTop && slot->hasBottom)
                    {
                        slot->state = 2;
                        LightEvent_Signal(&g_wakeEvent);
                    }
                }
            }

            // REC indicator (drawn after copying, so it is not in the video)
            if (g_recording && screen.IsTop && ((g_frameCounter / 30) % 2) == 0)
            {
                screen.DrawRect(6, 6, 10, 10, Color::Red, true);
                screen.Draw("REC", 20, 6, Color::Red, Color::Black);
            }
            return false;
        }
    }

    void PatchProcess(FwkSettings &settings)
    {
        (void)settings;
        ToggleNfcTouchscreenPatch();
    }

    int main(void)
    {
        PluginMenu *menu = new PluginMenu(
            "アクションリプレイ", 1, 2, 0,
            "Luma+ 標準プラグイン 1.2.0 (画面録画入り)\n"
            "\n"
            "画面録画: L + 十字キー下 + START で開始、\n"
            "もう一度同じ入力で停止します。\n"
            "動画は SDカードの video フォルダに保存されます。\n"
            "(両画面・15fps・音声なし)\n"
            "\n"
            "チートコードは次の順で読み込まれます。\n"
            "1. /チート/<ゲーム名> <タイトルID>/ 内のtxt\n"
            "2. /チート/<タイトルID>.txt\n"
            "3. /cheats/<タイトルID>.txt\n"
            "4. プラグインデータ内の cheats.txt\n"
            "\n"
            "チートファイルはUTF-8で書いてください。\n"
            "\n"
            "Powered by CTRPluginFramework\n"
            "Copyright (c) The Pixellizer Group");

        OSD::Run(CaptureCallback);
        menu->SynchronizeWithFrame(true);
        menu->Run();
        return 0;
    }
}
